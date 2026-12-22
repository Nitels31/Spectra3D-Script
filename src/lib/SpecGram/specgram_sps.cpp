// SpecGram SPScript binding.
//
// telebot copied, underscores turned into dots, async through Tasks:
//
//   var bot = SpecGram(token)
//   bot.message.handler(["start"], def(message) { message.reply("Hi!") })
//   bot.callback.handler(def(cb) { cb.answer("done") })
//   var t = bot.send.message(chat_id, "text", kb)
//   t.then(def(task) { if (!task.ok) log(task.error) })
//   bot.polling.start()              // non-blocking: the host keeps the process alive
//
// All script callbacks are serialized on one mutex: the SPS VM is
// single-threaded, so handlers from the worker pool run one at a time
// (network calls stay fully async through curl_multi).
#include "specgram_sps.hpp"

extern "C" {
#include "internal/api_internal.h"   // C headers: keep C linkage for the SPS core symbols
}
#include "../../../third_party/yyjson/src/yyjson.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>
#include <utility>

namespace {

using specgram::Attachment;
using specgram::Bot;
using specgram::Json;
using specgram::JsonBuilder;

// ---------------------------------------------------------------------------
//  State and holders
// ---------------------------------------------------------------------------

// Per-user local data: each record has its own id and its own set of values.
// Records are kept in memory and saved to one local JSON file (by default
// specgram_data.json in the bot folder).
struct LocalDb {
    std::mutex mutex;
    bool loaded = false;
    std::string path;
    std::map<std::string, std::map<std::string, Json>> records;
    int64_t next_id = 1;
};
struct LocalHolder {
    std::shared_ptr<LocalDb> db;
    std::string id;
};

struct State {
    SpsContext*   ctx = nullptr;
    std::atomic<bool> alive{true};     // false as soon as the context is being freed
    bool          installed = false;   // classes created (on `import specgram`)
    SpsValue      error_fn{};          // bot.onError(fn) target, for script errors
    bool          has_error_fn = false;
    std::mutex    script_mutex;
    std::vector<std::shared_ptr<Bot>> bots;
    // specgram.restart("1h"): steady_clock deadline in nanoseconds, 0 = off
    std::atomic<long long> restart_at_ns{0};
    // specgram.local(...): local per-id records
    std::atomic<int64_t> next_local_id{1};
    std::mutex local_dbs_mutex;
    std::map<std::string, std::shared_ptr<LocalDb>> local_dbs;

    SpsHostClass* cls_bot = nullptr;
    SpsHostClass* cls_telebot = nullptr;
    SpsHostClass* cls_message = nullptr;
    SpsHostClass* cls_user = nullptr;
    SpsHostClass* cls_chat = nullptr;
    SpsHostClass* cls_callback = nullptr;
    SpsHostClass* cls_inline_query = nullptr;
    SpsHostClass* cls_task = nullptr;
    SpsHostClass* cls_router = nullptr;
    SpsHostClass* cls_inline_keyboard = nullptr;
    SpsHostClass* cls_inline_keyboard2 = nullptr;
    SpsHostClass* cls_reply_keyboard = nullptr;
    SpsHostClass* cls_reply_keyboard2 = nullptr;
    SpsHostClass* cls_file = nullptr;
    SpsHostClass* cls_photo = nullptr;
    SpsHostClass* cls_document = nullptr;
    SpsHostClass* cls_audio = nullptr;
    SpsHostClass* cls_video = nullptr;
    SpsHostClass* cls_voice = nullptr;
    SpsHostClass* cls_animation = nullptr;
    SpsHostClass* cls_sticker = nullptr;
    SpsHostClass* cls_location = nullptr;
    SpsHostClass* cls_contact = nullptr;
    SpsHostClass* cls_poll = nullptr;
    SpsHostClass* cls_ctx = nullptr;
    SpsHostClass* cls_message_api = nullptr;
    SpsHostClass* cls_callback_api = nullptr;
    SpsHostClass* cls_inline_api = nullptr;
    SpsHostClass* cls_send_api = nullptr;
    SpsHostClass* cls_edit_api = nullptr;
    SpsHostClass* cls_delete_api = nullptr;
    SpsHostClass* cls_forward_api = nullptr;
    SpsHostClass* cls_copy_api = nullptr;
    SpsHostClass* cls_pin_api = nullptr;
    SpsHostClass* cls_get_api = nullptr;
    SpsHostClass* cls_set_api = nullptr;
    SpsHostClass* cls_webhook_api = nullptr;
    SpsHostClass* cls_polling_api = nullptr;
    SpsHostClass* cls_answer_api = nullptr;
    SpsHostClass* cls_file_api = nullptr;
    SpsHostClass* cls_include_api = nullptr;
    SpsHostClass* cls_leave_api = nullptr;
    SpsHostClass* cls_ban_api = nullptr;
    SpsHostClass* cls_unban_api = nullptr;
    SpsHostClass* cls_restrict_api = nullptr;
    SpsHostClass* cls_promote_api = nullptr;
    SpsHostClass* cls_http_api = nullptr;
    SpsHostClass* cls_specgram_api = nullptr;
    SpsHostClass* cls_local = nullptr;
};

// ---------------------------------------------------------------------------
//  Per-context state
// ---------------------------------------------------------------------------
// Each SpsContext gets its own State. `g` below resolves to the State bound
// to the current thread; worker callbacks bind the state they captured when
// the handler was registered. This removes the old process-wide singleton.
namespace {
std::mutex                                      g_states_mutex;
std::map<SpsContext*, std::shared_ptr<State>>    g_states;
std::shared_ptr<State>                           g_primary;
thread_local std::shared_ptr<State>              t_state;

std::shared_ptr<State> state_for(SpsContext* ctx, bool create = false) {
    if (!ctx) return {};
    std::lock_guard<std::mutex> lock(g_states_mutex);
    auto it = g_states.find(ctx);
    if (it != g_states.end()) return it->second;
    if (!create) return {};
    auto st = std::make_shared<State>();
    st->ctx = ctx;
    g_states[ctx] = st;
    g_primary = st;
    return st;
}
std::shared_ptr<State> primary_state() {
    std::lock_guard<std::mutex> lock(g_states_mutex);
    return g_primary;
}
void bind_state(std::shared_ptr<State> st) { t_state = std::move(st); }
std::shared_ptr<State> current_state_ptr() { return t_state; }
State* current_state() { return t_state.get(); }

// Restores the previous binding when a callback returns.
struct StateBinding {
    std::shared_ptr<State> previous;
    explicit StateBinding(std::shared_ptr<State> st) : previous(t_state) {
        t_state = std::move(st);
    }
    ~StateBinding() { t_state = previous; }
};
} // namespace

// Keeps the existing `g->field` / `if (g)` code working with a per-thread
// current context instead of a global singleton.
#define g current_state()

// True while a worker thread is executing a script callback (handler,
// middleware or .then). Blocking .wait() there can stall the pool.
thread_local bool g_in_script_callback = false;

struct BotHolder { std::shared_ptr<Bot> bot; };
struct HostRef {
    specgram::HandlerHost* host = nullptr;
    std::shared_ptr<Bot>   bot;
    std::shared_ptr<specgram::Router> router;
};
struct ProxyHolder { HostRef ref; };
struct MessageHolder {
    specgram::Message message;
    std::shared_ptr<Bot> bot;
    std::string fsm_key;
};
struct UserHolder { specgram::User user; };
struct ChatHolder { specgram::Chat chat; };
struct CallbackHolder {
    specgram::CallbackQuery query;
    std::shared_ptr<Bot> bot;
};
struct InlineHolder { specgram::InlineQuery query; };
struct FileHolder {
    specgram::FileObject file;
    std::shared_ptr<Bot> bot;
};
struct RawHolder { Json raw; };
struct RouterHolder { std::shared_ptr<specgram::Router> router; };
struct InlineKeyboardHolder { specgram::InlineKeyboardMarkup markup; };
struct ReplyKeyboardHolder { specgram::ReplyKeyboardMarkup markup; };
struct CtxHolder {
    std::shared_ptr<Bot> bot;
    std::string kind;
    std::string fsm_key;
    std::string state;
    int64_t chat_id = 0;
    int64_t from_id = 0;
    std::optional<specgram::Message> message;
};

struct TaskHolder {
    std::function<bool()> is_done;
    std::function<bool()> is_ok;
    std::function<std::string()> error_text;
    std::function<SpsValue()> result_now;       // nil until done
    std::function<SpsValue()> result_blocking;  // waits, then converts
    std::function<void(std::function<void()>)> when_done;
};
struct TaskBox { std::shared_ptr<TaskHolder> holder; };

template <typename T>
void free_delete(void* data) { delete static_cast<T*>(data); }

// ---------------------------------------------------------------------------
//  Small helpers
// ---------------------------------------------------------------------------

std::string text_of(SpsContext* ctx, SpsValue value) {
    const char* text = sps_value_to_text(ctx, value);
    return text ? std::string(text) : std::string();
}

// sps_string() does not copy: it keeps the pointer. This helper copies the
// text into a VM string right away, so temporaries are safe.
SpsValue make_text(const std::string& text) {
    // A late callback may outlive its context; never allocate in a dead VM.
    if (!g || !g->alive || !g->ctx || !g->ctx->vm) return sps_nil();
    ObjString* str = string_new(g->ctx->vm, text.data(), (uint32_t)text.size());
    return sps_internal_to_api(value_obj(&str->obj));
}
SpsValue make_text(const char* text) {
    return make_text(std::string(text ? text : ""));
}

SpsValue m_arg(const SpsValue* args, int argc, int real_index) {
    int at = real_index + 1;   // args[0] is the receiver for methods
    if (at < 0 || at >= argc) return sps_nil();
    return args[at];
}

bool m_has(const SpsValue* args, int argc, int real_index) {
    return real_index + 1 < argc;
}

std::string m_text(SpsContext* ctx, const SpsValue* args, int argc, int real_index) {
    return text_of(ctx, m_arg(args, argc, real_index));
}
int64_t m_int(const SpsValue* args, int argc, int real_index) {
    return sps_value_to_int(m_arg(args, argc, real_index));
}
double m_float(const SpsValue* args, int argc, int real_index) {
    return sps_value_to_float(m_arg(args, argc, real_index));
}

template <typename T>
T* holder_of(SpsValue value) {
    return static_cast<T*>(sps_value_to_userdata(value));
}

BotHolder* bot_holder_of(const SpsValue* args) { return holder_of<BotHolder>(args[0]); }
ProxyHolder* proxy_of(const SpsValue* args) { return holder_of<ProxyHolder>(args[0]); }

bool is_bot_receiver(SpsValue value) {
    SpsHostClass* klass = sps_value_to_host_class(value);
    return klass && (klass == g->cls_bot || klass == g->cls_telebot);
}

// The receiver is a Bot (bot.stop()) or a dot-proxy (bot.send.message(...)).
HostRef host_ref_of(SpsValue receiver) {
    HostRef ref;
    if (is_bot_receiver(receiver)) {
        auto* holder = holder_of<BotHolder>(receiver);
        if (holder) {
            ref.bot = holder->bot;
            ref.host = holder->bot.get();
        }
        return ref;
    }
    if (auto* proxy = holder_of<ProxyHolder>(receiver)) ref = proxy->ref;
    return ref;
}

std::shared_ptr<Bot> bot_of(const SpsValue* args) {
    return host_ref_of(args[0]).bot;
}

void script_call_locked(std::shared_ptr<State> st, SpsValue fn,
                        int argc, const SpsValue* argv) {
    StateBinding binding(std::move(st));
    if (!g || !g->alive) return;   // the context was freed while we were queued
    SpsValue result;
    // Protection: a runtime error in one handler must not block the next
    // ones. Clear the stale error flag before every script call.
    if (g->ctx && g->ctx->vm) g->ctx->vm->has_error = false;
    bool ok = false;
    const bool was_in_callback = g_in_script_callback;
    g_in_script_callback = true;
    try {
        ok = sps_call(g->ctx, fn, argc, argv, &result);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[SpecGram] script handler crashed: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "[SpecGram] script handler crashed\n");
    }
    g_in_script_callback = was_in_callback;
    if (!ok) {
        const char* message = sps_context_last_error(g->ctx);
        if (!message || !message[0]) message = "script error";
        std::fprintf(stderr, "[SpecGram] script handler failed: %s\n", message);
        if (g->ctx && g->ctx->vm) {
            g->ctx->vm->has_error = false;
            g->ctx->vm->exit_code = 0; // a handler error must not stop the bot
        }
        // Route script errors to the bot.onError handler too (guarded
        // against recursion if the error handler itself fails).
        static thread_local bool in_error_call = false;
        if (g->has_error_fn && !in_error_call) {
            in_error_call = true;
            SpsValue arg = make_text(message);
            script_call_locked(current_state_ptr(), g->error_fn, 1, &arg);
            in_error_call = false;
        }
    }
}

// ---------------------------------------------------------------------------
//  JSON <-> SPS values
// ---------------------------------------------------------------------------

Value json_to_value(VM* vm, const Json& json) {
    if (!json.valid() || json.is_null()) return value_nil();
    if (json.is_bool()) return value_bool(json.as_bool(false));
    if (json.is_string()) {
        std::string s = json.as_string();
        return value_obj(&string_new(vm, s.data(), (uint32_t)s.size())->obj);
    }
    if (json.handle() && yyjson_is_sint(json.handle()))
        return value_int(yyjson_get_sint(json.handle()));
    if (json.handle() && yyjson_is_uint(json.handle()))
        return value_int((int64_t)yyjson_get_uint(json.handle()));
    if (json.is_number()) return value_float(json.as_double(0.0));
    if (json.is_array()) {
        ObjList* list = list_new(vm);
        json.for_each_array([&](const Json& item) { list_push(vm, list, json_to_value(vm, item)); });
        return value_obj(&list->obj);
    }
    ObjDict* dict = dict_new(vm);
    json.for_each_object([&](const std::string& key, const Json& item) {
        dict_set(vm, dict, value_obj(&string_new_cstr(vm, key.c_str())->obj), json_to_value(vm, item));
    });
    return value_obj(&dict->obj);
}

SpsValue json_to_sps(SpsContext* ctx, const Json& json) {
    return sps_internal_to_api(json_to_value(ctx->vm, json));
}

bool dict_field(SpsContext* ctx, SpsValue dict, const char* key, SpsValue* out) {
    if (dict.type != SPS_DICT) return false;
    Value internal = sps_internal_from_api(ctx, dict);
    ObjDict* d = (ObjDict*)internal.as.obj;
    Value found;
    if (!dict_get(d, value_obj(&string_new_cstr(ctx->vm, key)->obj), &found)) return false;
    *out = sps_internal_to_api(found);
    return true;
}

std::vector<SpsValue> list_items(SpsContext* ctx, SpsValue value) {
    std::vector<SpsValue> out;
    if (value.type != SPS_LIST) return out;
    Value internal = sps_internal_from_api(ctx, value);
    ObjList* list = (ObjList*)internal.as.obj;
    for (uint32_t i = 0; i < list->count; ++i) out.push_back(sps_internal_to_api(list->items[i]));
    return out;
}

std::vector<std::string> string_list_of(SpsContext* ctx, SpsValue value) {
    std::vector<std::string> out;
    if (value.type == SPS_LIST) {
        for (auto& item : list_items(ctx, value)) out.push_back(text_of(ctx, item));
    } else if (value.type == SPS_STRING) {
        out.push_back(sps_value_to_string(value));
    }
    return out;
}

Json sps_to_json(SpsContext* ctx, SpsValue value);

// The host class must match before the userdata pointer is cast: casting a
// ReplyKeyboardHolder to InlineKeyboardHolder (or any other object) is UB.
Json inline_keyboard_holder_json(SpsValue value) {
    SpsHostClass* klass = sps_value_to_host_class(value);
    if (!klass) return Json();
    if (klass == g->cls_inline_keyboard || klass == g->cls_inline_keyboard2) {
        auto* h = holder_of<InlineKeyboardHolder>(value);
        return h ? h->markup.to_json() : Json();
    }
    if (klass == g->cls_reply_keyboard || klass == g->cls_reply_keyboard2) {
        auto* h = holder_of<ReplyKeyboardHolder>(value);
        return h ? h->markup.to_json() : Json();
    }
    return Json();
}

Json sps_to_json(SpsContext* ctx, SpsValue value) {
    Value internal = sps_internal_from_api(ctx, value);
    switch (internal.type) {
    case VAL_NIL: return Json::parse("null");
    case VAL_BOOL: return JsonBuilder().set("v", internal.as.boolean).build().get("v");
    case VAL_INT: return JsonBuilder().set("v", internal.as.integer).build().get("v");
    case VAL_FLOAT:
    case VAL_FLOAT32: return JsonBuilder().set("v", internal.as.number).build().get("v");
    case VAL_STRING: {
        ObjString* s = (ObjString*)internal.as.obj;
        return JsonBuilder().set("v", std::string(s->chars, s->len)).build().get("v");
    }
    case VAL_LIST: {
        ObjList* list = (ObjList*)internal.as.obj;
        JsonBuilder arr = JsonBuilder::array();
        for (uint32_t i = 0; i < list->count; ++i)
            arr.push(sps_to_json(ctx, sps_internal_to_api(list->items[i])));
        return arr.build();
    }
    case VAL_DICT: {
        ObjDict* dict = (ObjDict*)internal.as.obj;
        JsonBuilder obj;
        for (uint32_t i = 0; i < dict->capacity; ++i) {
            DictEntry& entry = dict->entries[i];
            if (entry.state != 1) continue;
            ObjString* key = string_from_value(ctx->vm, entry.key);
            obj.set(std::string(key->chars, key->len),
                    sps_to_json(ctx, sps_internal_to_api(entry.value)));
        }
        return obj.build();
    }
    case VAL_BYTES: {
        ObjBytes* bytes = (ObjBytes*)internal.as.obj;
        return JsonBuilder().set("v", std::string((const char*)bytes->data, bytes->len)).build().get("v");
    }
    case VAL_USERDATA: {
        Json keyboard = inline_keyboard_holder_json(value);
        if (keyboard.valid()) return keyboard;
        if (auto* h = holder_of<MessageHolder>(value)) return h->message.raw;
        if (auto* h = holder_of<CallbackHolder>(value)) return h->query.raw;
        if (auto* h = holder_of<UserHolder>(value)) return h->user.raw;
        if (auto* h = holder_of<ChatHolder>(value)) return h->chat.raw;
        if (auto* h = holder_of<FileHolder>(value)) return h->file.raw;
        if (auto* h = holder_of<RawHolder>(value)) return h->raw;
        return Json::parse("null");
    }
    default: return Json::parse("null");
    }
}

// ["Yes", "yes"] | {"text": "Go", "url": "..."} -> one button JSON.
Json button_from_sps(SpsContext* ctx, SpsValue item) {
    JsonBuilder b;
    if (item.type == SPS_LIST) {
        auto parts = list_items(ctx, item);
        if (!parts.empty()) b.set("text", text_of(ctx, parts[0]));
        if (parts.size() > 1) {
            std::string second = text_of(ctx, parts[1]);
            if (second.rfind("http", 0) == 0) b.set("url", second);
            else b.set("callback_data", second);
        }
        return b.build();
    }
    if (item.type == SPS_DICT) {
        SpsValue field;
        if (dict_field(ctx, item, "text", &field)) b.set("text", text_of(ctx, field));
        if (dict_field(ctx, item, "data", &field)) b.set("callback_data", text_of(ctx, field));
        if (dict_field(ctx, item, "url", &field)) b.set("url", text_of(ctx, field));
        return b.build();
    }
    b.set("text", text_of(ctx, item)).set("callback_data", text_of(ctx, item));
    return b.build();
}

Json inline_markup_from_list(SpsContext* ctx, SpsValue value) {
    JsonBuilder rows = JsonBuilder::array();
    for (auto& row : list_items(ctx, value)) {
        JsonBuilder row_json = JsonBuilder::array();
        if (row.type == SPS_LIST) {
            auto parts = list_items(ctx, row);
            const bool flat_pair = parts.size() == 2 &&
                (parts[0].type == SPS_STRING || parts[0].type == SPS_INT) &&
                (parts[1].type == SPS_STRING);
            if (flat_pair) {
                row_json.push(button_from_sps(ctx, row));
            } else {
                for (auto& btn : parts) row_json.push(button_from_sps(ctx, btn));
            }
        } else {
            row_json.push(button_from_sps(ctx, row));
        }
        rows.push(row_json.build());
    }
    return JsonBuilder().set("inline_keyboard", rows.build()).build();
}

// Extra send.* argument: dict merges into params, a keyboard/list becomes
// reply_markup, a string becomes parse_mode.
Json extra_from_sps(SpsContext* ctx, SpsValue value) {
    if (value.type == SPS_NIL) return Json::parse("{}");
    if (value.type == SPS_STRING)
        return JsonBuilder().set("parse_mode", sps_value_to_string(value)).build();
    if (value.type == SPS_DICT) return sps_to_json(ctx, value);
    if (value.type == SPS_LIST)
        return JsonBuilder().set("reply_markup", inline_markup_from_list(ctx, value)).build();
    Json keyboard = inline_keyboard_holder_json(value);
    if (keyboard.valid())
        return JsonBuilder().set("reply_markup", keyboard).build();
    Json converted = sps_to_json(ctx, value);
    if (converted.valid() && converted.is_object()) return converted;
    return Json::parse("{}");
}

Attachment attachment_from_sps(SpsContext* ctx, SpsValue value, const std::string& filename = "") {
    Value internal = sps_internal_from_api(ctx, value);
    if (internal.type == VAL_BYTES) {
        ObjBytes* bytes = (ObjBytes*)internal.as.obj;
        return Attachment::from_bytes(
            std::string((const char*)bytes->data, bytes->len),
            filename.empty() ? std::string("upload.bin") : filename);
    }
    if (auto* h = holder_of<FileHolder>(value)) return Attachment::file_id(h->file.file_id);
    std::string text = text_of(ctx, value);
    if (value.type == SPS_DICT) {
        SpsValue field;
        if (dict_field(ctx, value, "path", &field)) return Attachment::path(text_of(ctx, field));
        if (dict_field(ctx, value, "file_id", &field)) return Attachment::file_id(text_of(ctx, field));
        if (dict_field(ctx, value, "url", &field)) return Attachment::url(text_of(ctx, field));
        if (dict_field(ctx, value, "bytes", &field)) {
            std::string name = filename.empty() ? std::string("upload.bin") : filename;
            SpsValue named;
            if (dict_field(ctx, value, "filename", &named)) name = text_of(ctx, named);
            return Attachment::from_bytes(text_of(ctx, field), name);
        }
    }
    std::ifstream probe(text, std::ios::binary);
    const bool looks_like_path = probe.good() ||
        text.find('/') != std::string::npos || text.find('\\') != std::string::npos;
    if (looks_like_path) return Attachment::path(text);
    return Attachment::file_id(text);
}

// ---------------------------------------------------------------------------
//  Value makers (call with script_mutex held, or from the script thread)
// ---------------------------------------------------------------------------

SpsValue make_user_value(const specgram::User& user) {
    return sps_host_class_new_object(g->cls_user, new UserHolder{user});
}
SpsValue make_chat_value(const specgram::Chat& chat) {
    return sps_host_class_new_object(g->cls_chat, new ChatHolder{chat});
}
SpsValue make_raw_value(SpsHostClass* klass, const Json& raw) {
    return sps_host_class_new_object(klass, new RawHolder{raw});
}

std::string fsm_key_of(const specgram::Message& m) {
    return std::to_string(m.chat_id_value()) + ":" + std::to_string(m.from_id_value());
}

SpsValue make_message_value(const specgram::Message& message, std::shared_ptr<Bot> bot) {
    specgram::Message copy = message;
    if (bot && copy.bot_.expired()) copy.bot_ = bot;
    auto* holder = new MessageHolder{copy, bot, fsm_key_of(copy)};
    return sps_host_class_new_object(g->cls_message, holder);
}

SpsValue make_callback_value(const specgram::CallbackQuery& query, std::shared_ptr<Bot> bot) {
    specgram::CallbackQuery copy = query;
    if (bot && copy.bot_.expired()) copy.bot_ = bot;
    return sps_host_class_new_object(g->cls_callback, new CallbackHolder{copy, bot});
}

SpsValue make_file_value(const specgram::FileObject& file, std::shared_ptr<Bot> bot) {
    return sps_host_class_new_object(g->cls_file, new FileHolder{file, bot});
}

// ---------------------------------------------------------------------------
//  Task values
// ---------------------------------------------------------------------------

SpsValue make_task_value(std::shared_ptr<TaskHolder> holder) {
    return sps_host_class_new_object(g->cls_task, new TaskBox{std::move(holder)});
}

template <typename T, typename Convert>
SpsValue make_typed_task(specgram::Task<specgram::Result<T>> task, Convert convert) {
    auto holder = std::make_shared<TaskHolder>();
    holder->is_done = [task] { return task.done(); };
    holder->is_ok = [task] { return task.done() && task.get().ok; };
    holder->error_text = [task] {
        return task.done() && !task.get().ok ? task.get().error.to_string() : std::string();
    };
    holder->result_now = [task, convert]() -> SpsValue {
        if (!task.done()) return sps_nil();
        auto result = task.get();
        return result.ok ? convert(result.value) : sps_nil();
    };
    holder->result_blocking = [task, convert]() -> SpsValue {
        auto result = task.get();
        return result.ok ? convert(result.value) : sps_nil();
    };
    holder->when_done = [task](std::function<void()> job) {
        task.then([job](const specgram::Result<T>&) { job(); });
    };
    return make_task_value(holder);
}

SpsValue failing_task(const std::string& message) {
    auto holder = std::make_shared<TaskHolder>();
    holder->is_done = [] { return true; };
    holder->is_ok = [] { return false; };
    holder->error_text = [message] { return message; };
    holder->result_now = [] { return sps_nil(); };
    holder->result_blocking = [] { return sps_nil(); };
    holder->when_done = [](std::function<void()> job) {
        // Never call the script callback inline: task_then() can be invoked
        // from a handler that already holds script_mutex (self-deadlock).
        std::thread(std::move(job)).detach();
    };
    return make_task_value(holder);
}

SpsValue task_for_json(specgram::Task<specgram::Result<Json>> task) {
    return make_typed_task<Json>(task, [](const Json& j) { return json_to_sps(g->ctx, j); });
}

SpsValue task_for_bool(specgram::Task<specgram::Result<bool>> task) {
    return make_typed_task<bool>(task, [](bool v) { return sps_bool(v); });
}

SpsValue task_for_string(specgram::Task<specgram::Result<std::string>> task) {
    return make_typed_task<std::string>(task,
        [](const std::string& s) { return make_text(s.c_str()); });
}

SpsValue task_for_message(specgram::Task<specgram::Result<specgram::Message>> task,
                          std::shared_ptr<Bot> bot) {
    return make_typed_task<specgram::Message>(task,
        [bot](const specgram::Message& m) { return make_message_value(m, bot); });
}

// ---------------------------------------------------------------------------
//  Handler registration (telebot spec -> core filters)
// ---------------------------------------------------------------------------

void register_message_handler(HostRef ref, const std::vector<SpsValue>& args) {
    SpsValue fn = sps_nil();
    SpsValue spec = sps_nil();
    for (auto& arg : args) {
        if (arg.type == SPS_FUNCTION && fn.type == SPS_NIL) fn = arg;
        else if (spec.type == SPS_NIL) spec = arg;
    }
    if (fn.type != SPS_FUNCTION) return;

    specgram::Filter filter;
    std::string state;
    auto combine = [&](specgram::Filter f) {
        filter = filter.test ? (filter & f) : f;
    };
    const char* content_types[] = {"photo", "video", "document", "audio", "voice",
                                   "animation", "sticker", "location", "contact", "poll"};
    auto apply_word = [&](const std::string& word) {
        if (word == "private" || word == "group" || word == "supergroup" || word == "channel")
            combine(specgram::filters::chat_type(word));
        else if (word == "text") combine(specgram::filters::text());
        else if (std::find(std::begin(content_types), std::end(content_types), word) != std::end(content_types))
            combine(specgram::filters::content_type(word));
        else state = word;
    };
    if (spec.type == SPS_LIST) {
        combine(specgram::filters::commands(string_list_of(g->ctx, spec)));
    } else if (spec.type == SPS_STRING) {
        apply_word(sps_value_to_string(spec));
    } else if (spec.type == SPS_DICT) {
        SpsValue field;
        if (dict_field(g->ctx, spec, "commands", &field))
            combine(specgram::filters::commands(string_list_of(g->ctx, field)));
        if (dict_field(g->ctx, spec, "chat", &field)) apply_word(text_of(g->ctx, field));
        if (dict_field(g->ctx, spec, "content", &field))
            combine(specgram::filters::content_type(text_of(g->ctx, field)));
        if (dict_field(g->ctx, spec, "regexp", &field))
            combine(specgram::filters::regexp(text_of(g->ctx, field)));
        if (dict_field(g->ctx, spec, "from", &field))
            combine(specgram::filters::from_user(sps_value_to_int(field)));
        if (dict_field(g->ctx, spec, "state", &field)) state = text_of(g->ctx, field);
    }

    auto st = current_state_ptr();
    auto handler = [fn, ref, st](Bot& bot, specgram::Message& message) {
        StateBinding binding(st);
        auto self = bot.weak_from_this().lock();
        if (!self) self = ref.bot;
        std::lock_guard<std::mutex> lock(g->script_mutex);
        SpsValue value = make_message_value(message, self);
        script_call_locked(st, fn, 1, &value);
    };
    auto generic = [handler](Bot& b, specgram::Update& u, specgram::HandlerContext&) {
        if (u.message) handler(b, *u.message);
    };
    if (ref.host) {
        if (state.empty()) ref.host->on_message(filter, generic);
        else ref.host->on_message_in_state(state, filter, generic);
    }
}

void register_callback_handler(HostRef ref, const std::vector<SpsValue>& args) {
    SpsValue fn = sps_nil();
    SpsValue spec = sps_nil();
    for (auto& arg : args) {
        if (arg.type == SPS_FUNCTION && fn.type == SPS_NIL) fn = arg;
        else if (spec.type == SPS_NIL) spec = arg;
    }
    if (fn.type != SPS_FUNCTION || !ref.host) return;
    auto st = current_state_ptr();
    auto handler = [fn, ref, st](Bot& bot, specgram::CallbackQuery& query) {
        StateBinding binding(st);
        auto self = bot.weak_from_this().lock();
        if (!self) self = ref.bot;
        std::lock_guard<std::mutex> lock(g->script_mutex);
        SpsValue value = make_callback_value(query, self);
        script_call_locked(st, fn, 1, &value);
    };
    specgram::Filter filter;
    if (spec.type == SPS_STRING) {
        std::string prefix = sps_value_to_string(spec);
        filter = specgram::Filter{[prefix](const specgram::Update& u, const specgram::HandlerContext&) {
            return u.callback_query && u.callback_query->data.rfind(prefix, 0) == 0;
        }};
    } else if (spec.type == SPS_DICT) {
        SpsValue field;
        std::string prefix;
        int64_t from = 0;
        if (dict_field(g->ctx, spec, "data", &field)) prefix = text_of(g->ctx, field);
        if (dict_field(g->ctx, spec, "from", &field)) from = sps_value_to_int(field);
        filter = specgram::Filter{[prefix, from](const specgram::Update& u, const specgram::HandlerContext&) {
            if (!u.callback_query) return false;
            if (!prefix.empty() && u.callback_query->data.rfind(prefix, 0) != 0) return false;
            if (from != 0 && u.from_id() != from) return false;
            return true;
        }};
    }
    ref.host->on_callback_query(filter, handler);
}

void register_inline_handler(HostRef ref, const std::vector<SpsValue>& args) {
    SpsValue fn = sps_nil();
    for (auto& arg : args) if (arg.type == SPS_FUNCTION) { fn = arg; break; }
    if (fn.type != SPS_FUNCTION || !ref.host) return;
    auto st = current_state_ptr();
    ref.host->on_inline_query([fn, ref, st](Bot& bot, specgram::InlineQuery& query) {
        (void)bot; (void)ref;
        StateBinding binding(st);
        std::lock_guard<std::mutex> lock(g->script_mutex);
        SpsValue value = sps_host_class_new_object(g->cls_inline_query, new InlineHolder{query});
        script_call_locked(st, fn, 1, &value);
    });
}

// ---------------------------------------------------------------------------
//  telebot-style methods on the bot itself
// ---------------------------------------------------------------------------
//
//   bot.message_handler(commands=["start"], func=def(message) { ... })
//   bot.callback_query_handler(func=def(cb) { ... })
//   bot.polling()
//
// SPS passes keyword values in source order and drops the names, so the
// arguments are recognised by their type: a function is the handler, a list
// or a string is the commands filter, a dict is the full filter spec.

SpsValue bot_message_handler(SpsContext*, int argc, const SpsValue* args, void*) {
    HostRef ref = host_ref_of(args[0]);
    std::vector<SpsValue> real;
    for (int i = 1; i < argc; ++i) real.push_back(args[i]);
    register_message_handler(ref, real);
    return sps_nil();
}

SpsValue bot_callback_query_handler(SpsContext*, int argc, const SpsValue* args, void*) {
    HostRef ref = host_ref_of(args[0]);
    std::vector<SpsValue> real;
    for (int i = 1; i < argc; ++i) real.push_back(args[i]);
    register_callback_handler(ref, real);
    return sps_nil();
}

SpsValue bot_inline_handler(SpsContext*, int argc, const SpsValue* args, void*) {
    HostRef ref = host_ref_of(args[0]);
    std::vector<SpsValue> real;
    for (int i = 1; i < argc; ++i) real.push_back(args[i]);
    register_inline_handler(ref, real);
    return sps_nil();
}

// ---------------------------------------------------------------------------
//  Proxy makers
// ---------------------------------------------------------------------------

SpsValue make_proxy(SpsHostClass* klass, HostRef ref) {
    return sps_host_class_new_object(klass, new ProxyHolder{std::move(ref)});
}

// ---------------------------------------------------------------------------
//  Bot class: proxies and methods
// ---------------------------------------------------------------------------

SpsValue bot_get_message(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_message_api, ref);
}
SpsValue bot_get_callback(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_callback_api, ref);
}
SpsValue bot_get_inline(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_inline_api, ref);
}
SpsValue bot_get_send(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_send_api, ref);
}
SpsValue bot_get_edit(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_edit_api, ref);
}
SpsValue bot_get_delete(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_delete_api, ref);
}
SpsValue bot_get_forward(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_forward_api, ref);
}
SpsValue bot_get_copy(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_copy_api, ref);
}
SpsValue bot_get_pin(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_pin_api, ref);
}
SpsValue bot_get_get(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_get_api, ref);
}
SpsValue bot_get_set(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_set_api, ref);
}
SpsValue bot_get_webhook(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_webhook_api, ref);
}
SpsValue bot_get_polling(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_polling_api, ref);
}
SpsValue bot_get_answer(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_answer_api, ref);
}
SpsValue bot_get_fileapi(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_file_api, ref);
}
SpsValue bot_get_include(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_include_api, ref);
}
SpsValue bot_get_leave(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_leave_api, ref);
}
SpsValue bot_get_ban(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_ban_api, ref);
}
SpsValue bot_get_unban(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_unban_api, ref);
}
SpsValue bot_get_restrict(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_restrict_api, ref);
}
SpsValue bot_get_promote(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_promote_api, ref);
}
SpsValue bot_get_http(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.bot = holder_of<BotHolder>(object)->bot;
    ref.host = ref.bot.get();
    return make_proxy(g->cls_http_api, ref);
}

SpsValue bot_get_token(SpsContext*, SpsValue object, void*) {
    return make_text(holder_of<BotHolder>(object)->bot->token().c_str());
}
SpsValue bot_get_running(SpsContext*, SpsValue object, void*) {
    return sps_bool(holder_of<BotHolder>(object)->bot->is_running());
}

SpsValue bot_constructor(SpsContext* ctx, int argc, const SpsValue* args, void* user) {
    SpsHostClass* self_class = static_cast<SpsHostClass*>(user);
    specgram::Options options;
    if (argc > 0 && args[0].type == SPS_DICT) {
        SpsValue field;
        if (dict_field(ctx, args[0], "token", &field)) options.token = text_of(ctx, field);
        if (dict_field(ctx, args[0], "proxy", &field)) options.proxy = text_of(ctx, field);
        if (dict_field(ctx, args[0], "base_url", &field)) options.base_url = text_of(ctx, field);
        if (dict_field(ctx, args[0], "workers", &field)) options.workers = (int)sps_value_to_int(field);
        if (dict_field(ctx, args[0], "poll_timeout", &field)) options.poll_timeout = (int)sps_value_to_int(field);
        if (dict_field(ctx, args[0], "rate_limit", &field)) options.rate_limit = sps_value_to_bool(field);
        if (dict_field(ctx, args[0], "webhook_host", &field)) options.webhook_host = text_of(ctx, field);
        if (dict_field(ctx, args[0], "webhook_port", &field)) options.webhook_port = (int)sps_value_to_int(field);
        if (dict_field(ctx, args[0], "webhook_path", &field)) options.webhook_path = text_of(ctx, field);
        if (dict_field(ctx, args[0], "webhook_secret", &field)) options.webhook_secret = text_of(ctx, field);
    } else if (argc > 0 && args[0].type == SPS_STRING) {
        options.token = sps_value_to_string(args[0]);
    }
    auto bot = std::make_shared<Bot>(options);
    bot->set_logger([](const std::string& line) {
        std::fprintf(stderr, "[SpecGram] %s\n", line.c_str());
    });
    {
        std::lock_guard<std::mutex> lock(g->script_mutex);
        g->bots.push_back(bot);
    }
    return sps_host_class_new_object(self_class ? self_class : g->cls_bot, new BotHolder{bot});
}

SpsValue bot_start(SpsContext*, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    return bot ? sps_bool(bot->start_polling()) : sps_bool(false);
}
SpsValue bot_stop(SpsContext*, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (bot) {
        bot->stop();
        std::lock_guard<std::mutex> lock(g->script_mutex);
        g->bots.erase(std::remove(g->bots.begin(), g->bots.end(), bot), g->bots.end());
    }
    return sps_nil();
}
SpsValue bot_use(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    (void)ctx;
    auto bot = bot_of(args);
    SpsValue fn = m_arg(args, argc, 0);
    if (!bot || fn.type != SPS_FUNCTION) return sps_nil();
    auto st = current_state_ptr();
    bot->use([fn, st](specgram::HandlerContext& handler_ctx, std::function<void()> next) {
        StateBinding binding(st);
        bool stopped = false;
        {
            std::lock_guard<std::mutex> lock(g->script_mutex);
            auto* holder = new CtxHolder();
            holder->bot = handler_ctx.bot().weak_from_this().lock();
            holder->kind = handler_ctx.update().kind();
            holder->fsm_key = handler_ctx.key_;
            holder->state = handler_ctx.state_;
            holder->chat_id = handler_ctx.chat_id();
            holder->from_id = handler_ctx.from_id();
            if (handler_ctx.message()) holder->message = *handler_ctx.message();
            SpsValue ctx_value = sps_host_class_new_object(g->cls_ctx, holder);
            SpsValue result = sps_nil();
            g->ctx->vm->has_error = false;
            if (!sps_call(g->ctx, fn, 1, &ctx_value, &result)) {
                std::fprintf(stderr, "[SpecGram] middleware failed: %s\n", sps_context_last_error(g->ctx));
                g->ctx->vm->has_error = false;
                g->ctx->vm->exit_code = 0;
            } else {
                stopped = result.type == SPS_BOOL && !result.as.boolean;
            }
        }
        // next() runs the handler, which locks script_mutex itself - it
        // must be called after releasing the lock above, or it deadlocks.
        if (!stopped) next();
    });
    return sps_nil();
}
SpsValue bot_whitelist(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return sps_nil();
    std::vector<int64_t> ids;
    for (auto& item : list_items(ctx, m_arg(args, argc, 0))) ids.push_back(sps_value_to_int(item));
    bot->use(specgram::middleware::only_from(ids));
    return sps_nil();
}
SpsValue bot_on_error(SpsContext*, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    SpsValue fn = m_arg(args, argc, 0);
    if (!bot || fn.type != SPS_FUNCTION) return sps_nil();
    g->error_fn = fn;
    g->has_error_fn = true;
    auto st = current_state_ptr();
    bot->set_on_error([fn, st](const specgram::Error& error) {
        StateBinding binding(st);
        std::lock_guard<std::mutex> lock(g->script_mutex);
        SpsValue message = make_text(error.to_string().c_str());
        script_call_locked(st, fn, 1, &message);
    });
    return sps_nil();
}
SpsValue bot_call(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::string method = m_text(ctx, args, argc, 0);
    Json params = m_has(args, argc, 1) ? sps_to_json(ctx, m_arg(args, argc, 1)) : Json::parse("{}");
    return task_for_json(bot->call_async(method, params));
}
SpsValue bot_reply(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    auto* holder = holder_of<MessageHolder>(m_arg(args, argc, 0));
    if (!holder) return failing_task("bot.replyTo needs a message");
    std::string text = m_text(ctx, args, argc, 1);
    Json extra = m_has(args, argc, 2) ? extra_from_sps(ctx, m_arg(args, argc, 2)) : Json::parse("{}");
    return task_for_message(holder->message.reply(text, std::move(extra)), bot);
}
SpsValue bot_process_update(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return sps_bool(false);
    return sps_bool(bot->process_update_json(m_text(ctx, args, argc, 0)));
}
SpsValue bot_download(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->download_file_to_async(
        m_text(ctx, args, argc, 0), m_text(ctx, args, argc, 1)));
}

// ---------------------------------------------------------------------------
//  Handler proxies
// ---------------------------------------------------------------------------

SpsValue message_api_handler(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    (void)ctx;
    std::vector<SpsValue> real;
    for (int i = 1; i < argc; ++i) real.push_back(args[i]);
    register_message_handler(proxy_of(args)->ref, real);
    return sps_nil();
}
SpsValue callback_api_handler(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    (void)ctx;
    std::vector<SpsValue> real;
    for (int i = 1; i < argc; ++i) real.push_back(args[i]);
    register_callback_handler(proxy_of(args)->ref, real);
    return sps_nil();
}
SpsValue inline_api_handler(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    (void)ctx;
    std::vector<SpsValue> real;
    for (int i = 1; i < argc; ++i) real.push_back(args[i]);
    register_inline_handler(proxy_of(args)->ref, real);
    return sps_nil();
}

// ---------------------------------------------------------------------------
//  Send proxies
// ---------------------------------------------------------------------------

int64_t chat_arg(SpsContext* ctx, const SpsValue* args, int argc, int index) {
    SpsValue value = m_arg(args, argc, index);
    if (value.type == SPS_STRING) {
        Json parsed = Json::parse(sps_value_to_string(value));
        (void)parsed;
        // String chat ids (@channel) are handled by callers that pass text; here int only.
        return sps_value_to_int(value);
    }
    if (auto* holder = holder_of<MessageHolder>(value))
        return holder->message.chat_id_value();
    (void)ctx;
    return sps_value_to_int(value);
}

SpsValue send_message(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    SpsValue chat_value = m_arg(args, argc, 0);
    std::string text = m_text(ctx, args, argc, 1);
    Json extra = m_has(args, argc, 2) ? extra_from_sps(ctx, m_arg(args, argc, 2)) : Json::parse("{}");
    if (chat_value.type == SPS_STRING)
        return task_for_message(bot->send_message_async(sps_value_to_string(chat_value), text, extra), bot);
    return task_for_message(bot->send_message_async(chat_arg(ctx, args, argc, 0), text, extra), bot);
}

SpsValue media_send(SpsContext* ctx, int argc, const SpsValue* args, void* user) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    const char* method = static_cast<const char*>(user);
    Attachment attachment = attachment_from_sps(ctx, m_arg(args, argc, 1));
    std::string caption = m_has(args, argc, 2) && m_arg(args, argc, 2).type == SPS_STRING
        ? m_text(ctx, args, argc, 2) : std::string();
    int extra_index = caption.empty() && m_has(args, argc, 2) ? 2 : 3;
    Json extra = m_has(args, argc, extra_index) ? extra_from_sps(ctx, m_arg(args, argc, extra_index))
                                                : Json::parse("{}");
    int64_t chat = chat_arg(ctx, args, argc, 0);
    specgram::Task<specgram::Result<specgram::Message>> task;
    if (std::strcmp(method, "sendPhoto") == 0) task = bot->send_photo_async(chat, attachment, caption, extra);
    else if (std::strcmp(method, "sendDocument") == 0) task = bot->send_document_async(chat, attachment, caption, extra);
    else if (std::strcmp(method, "sendAudio") == 0) task = bot->send_audio_async(chat, attachment, extra);
    else if (std::strcmp(method, "sendVideo") == 0) task = bot->send_video_async(chat, attachment, extra);
    else if (std::strcmp(method, "sendVoice") == 0) task = bot->send_voice_async(chat, attachment, extra);
    else if (std::strcmp(method, "sendAnimation") == 0) task = bot->send_animation_async(chat, attachment, extra);
    else task = bot->send_sticker_async(chat, attachment, extra);
    return task_for_message(task, bot);
}

SpsValue send_location(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->send_location_async(
        chat_arg(ctx, args, argc, 0), m_float(args, argc, 1), m_float(args, argc, 2), extra), bot);
}
SpsValue send_poll(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->send_poll_async(
        chat_arg(ctx, args, argc, 0), m_text(ctx, args, argc, 1),
        string_list_of(ctx, m_arg(args, argc, 2)), extra), bot);
}
SpsValue send_dice(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 1) ? extra_from_sps(ctx, m_arg(args, argc, 1)) : Json::parse("{}");
    return task_for_message(bot->send_dice_async(chat_arg(ctx, args, argc, 0), extra), bot);
}
SpsValue send_action(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::string action = m_has(args, argc, 1) && m_arg(args, argc, 1).type == SPS_STRING
        ? m_text(ctx, args, argc, 1) : std::string("typing");
    return task_for_bool(bot->send_chat_action_async(chat_arg(ctx, args, argc, 0), action));
}

// ---------------------------------------------------------------------------
//  Edit / delete / forward / copy / pin proxies
// ---------------------------------------------------------------------------

SpsValue edit_text(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->edit_message_text_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), m_text(ctx, args, argc, 2), extra), bot);
}
SpsValue edit_caption(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->edit_message_caption_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), m_text(ctx, args, argc, 2), extra), bot);
}
// telebot order: edit_message_text(text, chat_id, message_id, ...)
SpsValue bot_edit_message_text(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::string text = m_text(ctx, args, argc, 0);
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->edit_message_text_async(
        chat_arg(ctx, args, argc, 1), m_int(args, argc, 2), text, extra), bot);
}
SpsValue bot_edit_message_caption(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::string text = m_text(ctx, args, argc, 0);
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->edit_message_caption_async(
        chat_arg(ctx, args, argc, 1), m_int(args, argc, 2), text, extra), bot);
}
SpsValue edit_media(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_message(bot->edit_message_media_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1),
        sps_to_json(ctx, m_arg(args, argc, 2))), bot);
}
SpsValue edit_markup(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json markup = extra_from_sps(ctx, m_arg(args, argc, 2)).get("reply_markup");
    if (!markup.valid()) markup = sps_to_json(ctx, m_arg(args, argc, 2));
    return task_for_message(bot->edit_message_reply_markup_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), markup), bot);
}
SpsValue delete_message(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->delete_message_async(chat_arg(ctx, args, argc, 0), m_int(args, argc, 1)));
}
SpsValue delete_messages(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::vector<int64_t> ids;
    for (auto& item : list_items(ctx, m_arg(args, argc, 1))) ids.push_back(sps_value_to_int(item));
    return task_for_bool(bot->delete_messages_async(chat_arg(ctx, args, argc, 0), ids));
}
SpsValue forward_message(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->forward_message_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), m_int(args, argc, 2), extra), bot);
}
SpsValue copy_message(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 3) ? extra_from_sps(ctx, m_arg(args, argc, 3)) : Json::parse("{}");
    return task_for_message(bot->copy_message_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), m_int(args, argc, 2), extra), bot);
}
SpsValue pin_message(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->pin_chat_message_async(chat_arg(ctx, args, argc, 0), m_int(args, argc, 1)));
}
SpsValue unpin_message(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->unpin_chat_message_async(chat_arg(ctx, args, argc, 0)));
}
SpsValue answer_callback(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::string text = m_has(args, argc, 1) ? m_text(ctx, args, argc, 1) : std::string();
    bool show_alert = m_has(args, argc, 2) ? sps_value_to_bool(m_arg(args, argc, 2)) : false;
    return task_for_bool(bot->answer_callback_query_async(m_text(ctx, args, argc, 0), text, show_alert));
}
SpsValue answer_inline(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::vector<Json> results;
    for (auto& item : list_items(ctx, m_arg(args, argc, 1))) results.push_back(sps_to_json(ctx, item));
    return task_for_bool(bot->answer_inline_query_async(m_text(ctx, args, argc, 0), results));
}
SpsValue leave_chat(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->leave_chat_async(chat_arg(ctx, args, argc, 0)));
}
SpsValue ban_member(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 2) ? sps_to_json(ctx, m_arg(args, argc, 2)) : Json::parse("{}");
    return task_for_bool(bot->ban_chat_member_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), extra));
}
SpsValue unban_member(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    Json extra = m_has(args, argc, 2) ? sps_to_json(ctx, m_arg(args, argc, 2)) : Json::parse("{}");
    return task_for_bool(bot->unban_chat_member_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1), extra));
}
SpsValue restrict_member(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->restrict_chat_member_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1),
        sps_to_json(ctx, m_arg(args, argc, 2))));
}
SpsValue promote_member(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->promote_chat_member_async(
        chat_arg(ctx, args, argc, 0), m_int(args, argc, 1),
        sps_to_json(ctx, m_arg(args, argc, 2))));
}

// ---------------------------------------------------------------------------
//  Get / set / webhook / polling proxies
// ---------------------------------------------------------------------------

SpsValue get_me(SpsContext*, int, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return make_typed_task<specgram::User>(bot->get_me_async(),
        [](const specgram::User& u) { return make_user_value(u); });
}
SpsValue get_updates(SpsContext*, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    int64_t offset = m_has(args, argc, 0) ? m_int(args, argc, 0) : 0;
    int timeout = m_has(args, argc, 1) ? (int)m_int(args, argc, 1) : 0;
    return make_typed_task<std::vector<specgram::Update>>(bot->get_updates_async(offset, timeout),
        [](const std::vector<specgram::Update>& updates) {
            SpsValue list = sps_value_list(g->ctx, 0, nullptr);
            for (const auto& u : updates)
                sps_value_list_append(g->ctx, list, json_to_sps(g->ctx, u.raw));
            return list;
        });
}
SpsValue get_file(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return make_typed_task<specgram::FileObject>(bot->get_file_async(m_text(ctx, args, argc, 0)),
        [bot](const specgram::FileObject& f) { return make_file_value(f, bot); });
}
SpsValue get_chat(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return make_typed_task<specgram::Chat>(bot->get_chat_async(chat_arg(ctx, args, argc, 0)),
        [](const specgram::Chat& c) { return make_chat_value(c); });
}
SpsValue get_chat_member(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return make_typed_task<specgram::ChatMember>(
        bot->get_chat_member_async(chat_arg(ctx, args, argc, 0), m_int(args, argc, 1)),
        [](const specgram::ChatMember& m) { return json_to_sps(g->ctx, m.raw); });
}
SpsValue get_member_count(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return make_typed_task<int64_t>(bot->get_chat_members_count_async(chat_arg(ctx, args, argc, 0)),
        [](int64_t v) { return sps_int(v); });
}
SpsValue get_administrators(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return make_typed_task<std::vector<specgram::ChatMember>>(
        bot->get_chat_administrators_async(chat_arg(ctx, args, argc, 0)),
        [](const std::vector<specgram::ChatMember>& members) {
            SpsValue list = sps_value_list(g->ctx, 0, nullptr);
            for (const auto& m : members) sps_value_list_append(g->ctx, list, json_to_sps(g->ctx, m.raw));
            return list;
        });
}
SpsValue get_webhook_info(SpsContext*, int, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_json(bot->get_webhook_info_async());
}
SpsValue set_webhook(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    std::string secret = m_has(args, argc, 1) ? m_text(ctx, args, argc, 1) : std::string();
    return task_for_bool(bot->set_webhook_async(m_text(ctx, args, argc, 0), secret));
}
SpsValue set_chat_title(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->set_chat_title_async(chat_arg(ctx, args, argc, 0), m_text(ctx, args, argc, 1)));
}
SpsValue set_chat_description(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->set_chat_description_async(chat_arg(ctx, args, argc, 0), m_text(ctx, args, argc, 1)));
}
SpsValue set_chat_photo(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->set_chat_photo_async(
        chat_arg(ctx, args, argc, 0), attachment_from_sps(ctx, m_arg(args, argc, 1))));
}
SpsValue polling_start(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto bot = bot_of(args);
    return bot ? sps_bool(bot->start_polling()) : sps_bool(false);
}
SpsValue polling_stop(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto bot = bot_of(args);
    if (bot) bot->stop_polling();
    return sps_nil();
}
SpsValue webhook_start(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return sps_bool(false);
    int port = m_has(args, argc, 0) ? (int)m_int(args, argc, 0) : bot->options().webhook_port;
    std::string path = m_has(args, argc, 1) ? m_text(ctx, args, argc, 1) : bot->options().webhook_path;
    std::string secret = m_has(args, argc, 2) ? m_text(ctx, args, argc, 2) : bot->options().webhook_secret;
    bot->set_webhook_endpoint(bot->options().webhook_host, port, path, secret);
    return sps_bool(bot->start_webhook());
}
SpsValue webhook_stop(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto bot = bot_of(args);
    if (bot) bot->stop_webhook();
    return sps_nil();
}
SpsValue webhook_delete(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    bool drop = m_has(args, argc, 0) && sps_value_to_bool(m_arg(args, argc, 0));
    return task_for_bool(bot->delete_webhook_async(drop));
}
SpsValue file_download(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_bool(bot->download_file_to_async(
        m_text(ctx, args, argc, 0), m_text(ctx, args, argc, 1)));
}
SpsValue http_get(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    return task_for_string(bot->raw_request_async(m_text(ctx, args, argc, 0)));
}
SpsValue http_post(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    if (!bot) return failing_task("no bot");
    SpsValue body_value = m_arg(args, argc, 1);
    std::string body = body_value.type == SPS_STRING
        ? sps_value_to_string(body_value)
        : sps_to_json(ctx, body_value).dump();
    return task_for_string(bot->raw_request_async(m_text(ctx, args, argc, 0), body));
}
SpsValue include_router(SpsContext*, int argc, const SpsValue* args, void*) {
    auto bot = bot_of(args);
    auto* holder = holder_of<RouterHolder>(m_arg(args, argc, 0));
    if (bot && holder && holder->router) bot->include_router(*holder->router);
    return sps_nil();
}

// ---------------------------------------------------------------------------
//  Message / CallbackQuery / User / Chat / File objects
// ---------------------------------------------------------------------------

SpsValue message_reply(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("message is not attached to a bot");
    std::string text = m_text(ctx, args, argc, 0);
    Json extra = m_has(args, argc, 1) ? extra_from_sps(ctx, m_arg(args, argc, 1)) : Json::parse("{}");
    return task_for_message(holder->message.reply(text, std::move(extra)), holder->bot);
}
SpsValue message_edit(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("message is not attached to a bot");
    Json extra = m_has(args, argc, 1) ? extra_from_sps(ctx, m_arg(args, argc, 1)) : Json::parse("{}");
    return task_for_message(holder->bot->edit_message_text_async(
        holder->message.chat_id_value(), holder->message.message_id,
        m_text(ctx, args, argc, 0), extra), holder->bot);
}
SpsValue message_delete(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("message is not attached to a bot");
    return task_for_bool(holder->bot->delete_message_async(
        holder->message.chat_id_value(), holder->message.message_id));
}
SpsValue message_forward(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("message is not attached to a bot");
    return task_for_message(holder->bot->forward_message_async(
        chat_arg(ctx, args, argc, 0), holder->message.chat_id_value(),
        holder->message.message_id), holder->bot);
}
SpsValue message_pin(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("message is not attached to a bot");
    return task_for_bool(holder->bot->pin_chat_message_async(
        holder->message.chat_id_value(), holder->message.message_id));
}
SpsValue message_state(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return make_text("");
    auto current = holder->bot->fsm_storage().get(holder->fsm_key);
    return make_text(current ? current->c_str() : "");
}
SpsValue message_set_state(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (!holder || !holder->bot) return sps_nil();
    holder->bot->fsm_storage().set(holder->fsm_key, m_text(ctx, args, argc, 0));
    return sps_nil();
}
SpsValue message_clear_state(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto* holder = holder_of<MessageHolder>(args[0]);
    if (holder && holder->bot) holder->bot->fsm_storage().clear(holder->fsm_key);
    return sps_nil();
}

SpsValue msg_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<MessageHolder>(object);
    const char* field = static_cast<const char*>(user);
    const specgram::Message& m = holder->message;
    if (std::strcmp(field, "id") == 0) return sps_int(m.message_id);
    if (std::strcmp(field, "text") == 0) return make_text(m.text.c_str());
    if (std::strcmp(field, "caption") == 0) return make_text(m.caption.c_str());
    if (std::strcmp(field, "date") == 0) return sps_int(m.date);
    if (std::strcmp(field, "chatId") == 0) return sps_int(m.chat_id_value());
    if (std::strcmp(field, "fromId") == 0) return sps_int(m.from_id_value());
    if (std::strcmp(field, "command") == 0) return make_text(m.command_name().c_str());
    if (std::strcmp(field, "args") == 0) {
        auto items = m.command_args();
        std::vector<SpsValue> values;
        for (auto& item : items) values.push_back(make_text(item));
        return sps_value_list(g->ctx, (int)values.size(), values.empty() ? nullptr : values.data());
    }
    if (std::strcmp(field, "entities") == 0)
        return json_to_sps(g->ctx, m.raw.get("entities"));
    return sps_nil();
}

SpsValue msg_get_chat(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.chat) return sps_nil();
    return make_chat_value(*holder->message.chat);
}
SpsValue msg_get_from(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.from) return sps_nil();
    return make_user_value(*holder->message.from);
}
SpsValue msg_get_reply_to(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.reply_to_message) return sps_nil();
    return make_message_value(*holder->message.reply_to_message, holder->bot);
}
SpsValue msg_get_photo(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.photo) return sps_nil();
    return make_raw_value(g->cls_photo, holder->message.photo->raw);
}
SpsValue msg_get_document(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.document) return sps_nil();
    return make_raw_value(g->cls_document, holder->message.document->raw);
}
SpsValue msg_get_sticker(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.sticker) return sps_nil();
    return make_raw_value(g->cls_sticker, holder->message.sticker->raw);
}
SpsValue msg_get_location(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.location) return sps_nil();
    return make_raw_value(g->cls_location, holder->message.location->raw);
}
SpsValue msg_get_contact(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<MessageHolder>(object);
    if (!holder || !holder->message.contact) return sps_nil();
    return make_raw_value(g->cls_contact, holder->message.contact->raw);
}

SpsValue user_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<UserHolder>(object);
    const char* field = static_cast<const char*>(user);
    const specgram::User& u = holder->user;
    if (std::strcmp(field, "id") == 0) return sps_int(u.id);
    if (std::strcmp(field, "isBot") == 0) return sps_bool(u.is_bot);
    if (std::strcmp(field, "firstName") == 0) return make_text(u.first_name.c_str());
    if (std::strcmp(field, "lastName") == 0) return make_text(u.last_name.c_str());
    if (std::strcmp(field, "username") == 0) return make_text(u.username.c_str());
    if (std::strcmp(field, "languageCode") == 0) return make_text(u.language_code.c_str());
    if (std::strcmp(field, "isPremium") == 0) return sps_bool(u.is_premium);
    return sps_nil();
}

SpsValue chat_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<ChatHolder>(object);
    const char* field = static_cast<const char*>(user);
    const specgram::Chat& c = holder->chat;
    if (std::strcmp(field, "id") == 0) return sps_int(c.id);
    if (std::strcmp(field, "type") == 0) return make_text(c.type.c_str());
    if (std::strcmp(field, "title") == 0) return make_text(c.title.c_str());
    if (std::strcmp(field, "username") == 0) return make_text(c.username.c_str());
    if (std::strcmp(field, "firstName") == 0) return make_text(c.first_name.c_str());
    if (std::strcmp(field, "lastName") == 0) return make_text(c.last_name.c_str());
    if (std::strcmp(field, "isForum") == 0) return sps_bool(c.is_forum);
    return sps_nil();
}

SpsValue callback_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<CallbackHolder>(object);
    const char* field = static_cast<const char*>(user);
    if (std::strcmp(field, "id") == 0) return make_text(holder->query.id.c_str());
    if (std::strcmp(field, "data") == 0) return make_text(holder->query.data.c_str());
    if (std::strcmp(field, "chatInstance") == 0) return make_text(holder->query.chat_instance.c_str());
    if (std::strcmp(field, "gameShortName") == 0) return make_text(holder->query.game_short_name.c_str());
    if (std::strcmp(field, "from") == 0)
        return holder->query.from ? make_user_value(*holder->query.from) : sps_nil();
    if (std::strcmp(field, "message") == 0)
        return holder->query.message ? make_message_value(*holder->query.message, holder->bot) : sps_nil();
    return sps_nil();
}

SpsValue callback_answer(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<CallbackHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("callback is not attached to a bot");
    std::string text = m_has(args, argc, 0) ? m_text(ctx, args, argc, 0) : std::string();
    bool show_alert = m_has(args, argc, 1) ? sps_value_to_bool(m_arg(args, argc, 1)) : false;
    return task_for_bool(holder->bot->answer_callback_query_async(
        holder->query.id, text, show_alert));
}

SpsValue inline_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<InlineHolder>(object);
    const char* field = static_cast<const char*>(user);
    if (std::strcmp(field, "id") == 0) return make_text(holder->query.id.c_str());
    if (std::strcmp(field, "query") == 0) return make_text(holder->query.query.c_str());
    if (std::strcmp(field, "offset") == 0) return make_text(holder->query.offset.c_str());
    if (std::strcmp(field, "chatType") == 0) return make_text(holder->query.chat_type.c_str());
    if (std::strcmp(field, "from") == 0)
        return holder->query.from ? make_user_value(*holder->query.from) : sps_nil();
    return sps_nil();
}

SpsValue file_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<FileHolder>(object);
    const char* field = static_cast<const char*>(user);
    if (std::strcmp(field, "fileId") == 0) return make_text(holder->file.file_id.c_str());
    if (std::strcmp(field, "fileUniqueId") == 0) return make_text(holder->file.file_unique_id.c_str());
    if (std::strcmp(field, "fileSize") == 0) return sps_int(holder->file.file_size);
    if (std::strcmp(field, "filePath") == 0) return make_text(holder->file.file_path.c_str());
    return sps_nil();
}

SpsValue file_object_download(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<FileHolder>(args[0]);
    if (!holder || !holder->bot) return failing_task("file is not attached to a bot");
    return task_for_bool(holder->bot->download_file_to_async(
        holder->file.file_id, m_text(ctx, args, argc, 0)));
}

SpsValue raw_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<RawHolder>(object);
    const char* field = static_cast<const char*>(user);
    return json_to_sps(g->ctx, holder->raw.get(field));
}

// ---------------------------------------------------------------------------
//  Task object
// ---------------------------------------------------------------------------

SpsValue task_get_done(SpsContext*, SpsValue object, void*) {
    auto* box = holder_of<TaskBox>(object);
    return sps_bool(box && box->holder->is_done());
}
SpsValue task_get_ok(SpsContext*, SpsValue object, void*) {
    auto* box = holder_of<TaskBox>(object);
    return sps_bool(box && box->holder->is_ok());
}
SpsValue task_get_error(SpsContext*, SpsValue object, void*) {
    auto* box = holder_of<TaskBox>(object);
    if (!box || !box->holder->is_done() || box->holder->is_ok()) return sps_nil();
    return make_text(box->holder->error_text().c_str());
}
SpsValue task_get_result(SpsContext*, SpsValue object, void*) {
    auto* box = holder_of<TaskBox>(object);
    if (!box) return sps_nil();
    return box->holder->result_now();
}
SpsValue task_wait(SpsContext*, int, const SpsValue* args, void*) {
    auto* box = holder_of<TaskBox>(args[0]);
    if (!box) return sps_nil();
    if (g_in_script_callback && !box->holder->is_done()) {
        // The result is produced on the same worker pool; blocking here would
        // deadlock when workers=1 and would stall other chats otherwise.
        std::fprintf(stderr,
                     "[SpecGram] .wait() inside a handler cannot block; use .then()\n");
        return sps_nil();
    }
    return box->holder->result_blocking();
}
SpsValue task_then(SpsContext*, int argc, const SpsValue* args, void*) {
    auto* box = holder_of<TaskBox>(args[0]);
    SpsValue fn = m_arg(args, argc, 0);
    if (!box || fn.type != SPS_FUNCTION) return sps_nil();
    auto holder = box->holder;
    auto st = current_state_ptr();
    holder->when_done([holder, fn, st] {
        StateBinding binding(st);
        std::lock_guard<std::mutex> lock(g->script_mutex);
        SpsValue value = make_task_value(holder);
        script_call_locked(st, fn, 1, &value);
    });
    return args[0];
}
SpsValue task_catch(SpsContext*, int argc, const SpsValue* args, void*) {
    auto* box = holder_of<TaskBox>(args[0]);
    SpsValue fn = m_arg(args, argc, 0);
    if (!box || fn.type != SPS_FUNCTION) return sps_nil();
    auto holder = box->holder;
    auto st = current_state_ptr();
    holder->when_done([holder, fn, st] {
        StateBinding binding(st);
        if (holder->is_ok()) return;
        std::lock_guard<std::mutex> lock(g->script_mutex);
        SpsValue value = make_task_value(holder);
        script_call_locked(st, fn, 1, &value);
    });
    return args[0];
}

// ---------------------------------------------------------------------------
//  Router, keyboards, handler context object
// ---------------------------------------------------------------------------

SpsValue router_constructor(SpsContext*, int, const SpsValue*, void*) {
    return sps_host_class_new_object(g->cls_router,
        new RouterHolder{std::make_shared<specgram::Router>()});
}
SpsValue router_get_message(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.router = holder_of<RouterHolder>(object)->router;
    ref.host = ref.router.get();
    return make_proxy(g->cls_message_api, ref);
}
SpsValue router_get_callback(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.router = holder_of<RouterHolder>(object)->router;
    ref.host = ref.router.get();
    return make_proxy(g->cls_callback_api, ref);
}
SpsValue router_get_inline(SpsContext*, SpsValue object, void*) {
    HostRef ref;
    ref.router = holder_of<RouterHolder>(object)->router;
    ref.host = ref.router.get();
    return make_proxy(g->cls_inline_api, ref);
}

SpsValue inline_keyboard_constructor(SpsContext*, int, const SpsValue*, void*) {
    return sps_host_class_new_object(g->cls_inline_keyboard, new InlineKeyboardHolder());
}
void inline_add_button(InlineKeyboardHolder* holder, SpsContext* ctx, SpsValue text_value,
                       SpsValue data_value, bool is_url) {
    specgram::InlineKeyboardButton button;
    button.text = text_of(ctx, text_value);
    if (is_url) button.url = text_of(ctx, data_value);
    else button.callback_data = text_of(ctx, data_value);
    holder->markup.add(std::move(button));
}
SpsValue inline_keyboard_add(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<InlineKeyboardHolder>(args[0]);
    if (holder) inline_add_button(holder, ctx, m_arg(args, argc, 0), m_arg(args, argc, 1), false);
    return args[0];
}
SpsValue inline_keyboard_add_url(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<InlineKeyboardHolder>(args[0]);
    if (holder) inline_add_button(holder, ctx, m_arg(args, argc, 0), m_arg(args, argc, 1), true);
    return args[0];
}
SpsValue inline_keyboard_row(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<InlineKeyboardHolder>(args[0]);
    if (!holder) return args[0];
    std::vector<specgram::InlineKeyboardButton> row;
    for (auto& item : list_items(ctx, m_arg(args, argc, 0))) {
        Json button_json = button_from_sps(ctx, item);
        specgram::InlineKeyboardButton button;
        button.text = button_json.get("text").as_string();
        button.callback_data = button_json.get("callback_data").as_string();
        button.url = button_json.get("url").as_string();
        row.push_back(std::move(button));
    }
    holder->markup.row(std::move(row));
    return args[0];
}
SpsValue inline_keyboard_json(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<InlineKeyboardHolder>(object);
    return holder ? json_to_sps(g->ctx, holder->markup.to_json()) : sps_nil();
}

SpsValue reply_keyboard_constructor(SpsContext*, int, const SpsValue*, void*) {
    return sps_host_class_new_object(g->cls_reply_keyboard, new ReplyKeyboardHolder());
}
SpsValue reply_keyboard_add(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(args[0]);
    if (holder) holder->markup.add(m_text(ctx, args, argc, 0));
    return args[0];
}
SpsValue reply_keyboard_row(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(args[0]);
    if (!holder) return args[0];
    std::vector<specgram::KeyboardButton> row;
    for (auto& text : string_list_of(ctx, m_arg(args, argc, 0)))
        row.push_back(specgram::KeyboardButton{std::move(text)});
    holder->markup.row(std::move(row));
    return args[0];
}
SpsValue reply_keyboard_get_resize(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(object);
    return sps_bool(holder && holder->markup.resize_keyboard);
}
void reply_keyboard_set_resize(SpsContext*, SpsValue object, SpsValue value, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(object);
    if (holder) holder->markup.resize_keyboard = sps_value_to_bool(value);
}
SpsValue reply_keyboard_get_one_time(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(object);
    return sps_bool(holder && holder->markup.one_time_keyboard);
}
void reply_keyboard_set_one_time(SpsContext*, SpsValue object, SpsValue value, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(object);
    if (holder) holder->markup.one_time_keyboard = sps_value_to_bool(value);
}
SpsValue reply_keyboard_json(SpsContext*, SpsValue object, void*) {
    auto* holder = holder_of<ReplyKeyboardHolder>(object);
    return holder ? json_to_sps(g->ctx, holder->markup.to_json()) : sps_nil();
}

SpsValue ctx_field_get(SpsContext*, SpsValue object, void* user) {
    auto* holder = holder_of<CtxHolder>(object);
    const char* field = static_cast<const char*>(user);
    if (std::strcmp(field, "kind") == 0) return make_text(holder->kind.c_str());
    if (std::strcmp(field, "chatId") == 0) return sps_int(holder->chat_id);
    if (std::strcmp(field, "fromId") == 0) return sps_int(holder->from_id);
    if (std::strcmp(field, "state") == 0) {
        if (holder->bot) {
            auto current = holder->bot->fsm_storage().get(holder->fsm_key);
            return make_text(current ? current->c_str() : "");
        }
        return make_text(holder->state.c_str());
    }
    if (std::strcmp(field, "message") == 0)
        return holder->message ? make_message_value(*holder->message, holder->bot) : sps_nil();
    return sps_nil();
}
SpsValue ctx_set_state(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    auto* holder = holder_of<CtxHolder>(args[0]);
    if (holder && holder->bot)
        holder->bot->fsm_storage().set(holder->fsm_key, m_text(ctx, args, argc, 0));
    return sps_nil();
}
SpsValue ctx_clear_state(SpsContext*, int argc, const SpsValue* args, void*) {
    (void)argc;
    auto* holder = holder_of<CtxHolder>(args[0]);
    if (holder && holder->bot) holder->bot->fsm_storage().clear(holder->fsm_key);
    return sps_nil();
}

// ---------------------------------------------------------------------------
//  specgram.restart("<time>")
// ---------------------------------------------------------------------------
// Static method of the host class "specgram".
// Syntax:  specgram.restart("<unit>", <time>)  where unit is ms / s / m / h
//          e.g. specgram.restart("m", 20), specgram.restart("h", 1.5)
// The old one-string form specgram.restart("20m") is still accepted.
// The allowed range is 20 minutes .. 2 weeks; out-of-range values are clamped
// with a warning. Invalid input is reported and ignored (no crash).
SpsValue specgram_restart(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    // args[0] is the class receiver (static method)
    auto normalize = [](std::string s) {
        std::size_t a = 0, b = s.size();
        while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
        std::string out;
        out.reserve(b - a);
        for (std::size_t i = a; i < b; ++i) out.push_back((char)std::tolower((unsigned char)s[i]));
        return out;
    };
    auto parse_unit = [&](SpsValue value, double* unit_ms) -> bool {
        if (value.type != SPS_STRING) return false;
        std::string unit = normalize(text_of(ctx, value));
        if (unit == "ms") { *unit_ms = 1.0; return true; }
        if (unit == "s") { *unit_ms = 1000.0; return true; }
        if (unit == "m") { *unit_ms = 60.0 * 1000.0; return true; }
        if (unit == "h") { *unit_ms = 60.0 * 60.0 * 1000.0; return true; }
        return false;
    };
    auto parse_number = [&](SpsValue value, double* number) -> bool {
        if (value.type == SPS_INT) {
            *number = (double)value.as.integer;
            return *number > 0.0;
        }
        if (value.type == SPS_FLOAT) {
            *number = value.as.number;
            return std::isfinite(*number) && *number > 0.0;
        }
        if (value.type != SPS_STRING) return false;
        std::string raw = text_of(ctx, value);
        std::size_t a = 0, b = raw.size();
        while (a < b && (raw[a] == ' ' || raw[a] == '\t')) ++a;
        while (b > a && (raw[b - 1] == ' ' || raw[b - 1] == '\t')) --b;
        std::string part = raw.substr(a, b - a);
        if (part.empty()) return false;
        char* end = nullptr;
        double parsed = std::strtod(part.c_str(), &end);
        if (!end || end == part.c_str() || *end != '\0') return false;
        if (!std::isfinite(parsed) || parsed <= 0.0) return false;
        *number = parsed;
        return true;
    };

    double value = 0.0;
    double unit_ms = 0.0;
    std::string text;
    if (argc >= 3) {
        // specgram.restart("m", 20) - or the reversed form ("20", "m")
        if (parse_unit(args[1], &unit_ms) && parse_number(args[2], &value)) {
            text = text_of(ctx, args[2]) + normalize(text_of(ctx, args[1]));
        } else if (parse_unit(args[2], &unit_ms) && parse_number(args[1], &value)) {
            text = text_of(ctx, args[1]) + normalize(text_of(ctx, args[2]));
        } else {
            std::fprintf(stderr,
                "[SpecGram] restart: bad arguments (usage: specgram.restart(\"m\", 20), unit: ms, s, m or h)\n");
            return sps_bool(false);
        }
    } else if (argc == 2 && args[1].type == SPS_STRING) {
        // one-string forms: specgram.restart(s"20") (parsed as "s20"),
        // specgram.restart("s20") or specgram.restart("20s")
        text = normalize(text_of(ctx, args[1]));
        std::string number;
        bool matched = true;
        if (text.size() > 2 && text.back() == 's' &&
            text.compare(text.size() - 2, 2, "ms") == 0) {
            unit_ms = 1.0; number = text.substr(0, text.size() - 2);
        } else if (!text.empty() && text.back() == 's') {
            unit_ms = 1000.0; number = text.substr(0, text.size() - 1);
        } else if (!text.empty() && text.back() == 'm') {
            unit_ms = 60.0 * 1000.0; number = text.substr(0, text.size() - 1);
        } else if (!text.empty() && text.back() == 'h') {
            unit_ms = 60.0 * 60.0 * 1000.0; number = text.substr(0, text.size() - 1);
        } else if (text.size() > 2 && text.compare(0, 2, "ms") == 0) {
            unit_ms = 1.0; number = text.substr(2);
        } else if (!text.empty() && text[0] == 's') {
            unit_ms = 1000.0; number = text.substr(1);
        } else if (!text.empty() && text[0] == 'm') {
            unit_ms = 60.0 * 1000.0; number = text.substr(1);
        } else if (!text.empty() && text[0] == 'h') {
            unit_ms = 60.0 * 60.0 * 1000.0; number = text.substr(1);
        } else {
            matched = false;
        }
        while (!number.empty() && (number.front() == ' ' || number.front() == '\t')) number.erase(0, 1);
        char* end = nullptr;
        double parsed = (!matched || number.empty()) ? 0.0 : std::strtod(number.c_str(), &end);
        if (!matched || number.empty() || !end || end == number.c_str() || *end != '\0' ||
            !std::isfinite(parsed) || parsed <= 0.0) {
            std::fprintf(stderr,
                "[SpecGram] restart: bad time '%s' (usage: specgram.restart(s\"20\"))\n",
                text.c_str());
            return sps_bool(false);
        }
        value = parsed;
    } else {
        std::fprintf(stderr,
            "[SpecGram] restart: usage specgram.restart(\"m\", 20), unit: ms, s, m or h\n");
        return sps_bool(false);
    }

    const double min_ms = 20.0 * 60.0 * 1000.0;              // 20 minutes
    const double max_ms = 14.0 * 24.0 * 60.0 * 60.0 * 1000.0; // 2 weeks
    double ms = value * unit_ms;
    if (!std::isfinite(ms) || ms > max_ms) {
        std::fprintf(stderr, "[SpecGram] restart: '%s' is too long, using 2 weeks\n", text.c_str());
        ms = max_ms;
    } else if (ms < min_ms) {
        std::fprintf(stderr, "[SpecGram] restart: '%s' is too short, using 20 minutes\n", text.c_str());
        ms = min_ms;
    }

    auto now = std::chrono::steady_clock::now().time_since_epoch();
    long long now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    long long delay_ns = (long long)(ms * 1000000.0);
    if (g) g->restart_at_ns.store(now_ns + delay_ns);
    std::fprintf(stderr, "[SpecGram] restart scheduled: %s\n", text.c_str());
    return sps_bool(true);
}

// ---------------------------------------------------------------------------
//  specgram.local(id, file) / specgram.newId()
// ---------------------------------------------------------------------------

std::string local_db_serialize(LocalDb& db) {
    JsonBuilder root;
    for (auto& entry : db.records) {
        JsonBuilder record;
        for (auto& field : entry.second) record.set(field.first, field.second);
        root.set(entry.first, record.build());
    }
    return root.build().dump();
}

void local_db_load(LocalDb& db) {
    if (db.loaded) return;
    db.loaded = true;
    std::ifstream in(db.path, std::ios::binary);
    if (!in) return;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.empty()) return;
    Json root = Json::parse(text);
    if (!root.valid() || !root.is_object()) return;
    root.for_each_object([&](const std::string& id, const Json& record) {
        if (!record.is_object()) return;
        std::map<std::string, Json> fields;
        record.for_each_object([&](const std::string& key, const Json& value) {
            fields[key] = value;
        });
        db.records[id] = std::move(fields);
        char* end = nullptr;
        long long number = std::strtoll(id.c_str(), &end, 10);
        if (end && *end == '\0' && number >= db.next_id) db.next_id = number + 1;
    });
}

void local_db_save(LocalDb& db) {
    // Write to a temp file first: a crash during truncate would otherwise
    // destroy the whole store.
    const std::string tmp = db.path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::fprintf(stderr, "[SpecGram] local: cannot write '%s'\n", tmp.c_str());
            return;
        }
        out << local_db_serialize(db);
        out.flush();
        if (!out.good()) {
            std::fprintf(stderr, "[SpecGram] local: write failed for '%s'\n", tmp.c_str());
            return;
        }
    }
    std::error_code ec;
    std::filesystem::remove(db.path, ec);
    ec.clear();
    std::filesystem::rename(tmp, db.path, ec);
    if (ec) std::fprintf(stderr, "[SpecGram] local: cannot save '%s': %s\n",
                        db.path.c_str(), ec.message().c_str());
}

std::shared_ptr<LocalDb> local_db_for(const std::string& path) {
    std::lock_guard<std::mutex> lock(g->local_dbs_mutex);
    auto it = g->local_dbs.find(path);
    if (it != g->local_dbs.end()) return it->second;
    auto db = std::make_shared<LocalDb>();
    db->path = path;
    g->local_dbs[path] = db;
    return db;
}

LocalHolder* local_holder_of(SpsValue value) {
    SpsHostClass* klass = sps_value_to_host_class(value);
    if (!klass || klass != g->cls_local) return nullptr;
    return holder_of<LocalHolder>(value);
}

// specgram.newId() -> a new unique id (integer).
SpsValue specgram_new_id(SpsContext*, int, const SpsValue*, void*) {
    return sps_int(g->next_local_id++);
}

// specgram.local(id = nil, file = nil) -> LocalData record for that id.
// With no id a new id is created. The record keeps its own values; every
// change is saved to the local JSON file (specgram_data.json by default).
SpsValue specgram_local(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    std::string path = "specgram_data.json";
    if (argc >= 3 && args[2].type == SPS_STRING) {
        std::string custom = text_of(ctx, args[2]);
        if (!custom.empty()) path = custom;
    }
    auto db = local_db_for(path);
    std::lock_guard<std::mutex> lock(db->mutex);
    local_db_load(*db);

    std::string id;
    bool new_record = false;
    if (argc < 2 || args[1].type == SPS_NIL) {
        id = std::to_string(db->next_id++);
        new_record = true;
    } else if (args[1].type == SPS_INT) {
        id = std::to_string(args[1].as.integer);
    } else if (args[1].type == SPS_FLOAT) {
        id = std::to_string((long long)args[1].as.number);
    } else if (args[1].type == SPS_STRING) {
        id = text_of(ctx, args[1]);
        if (id.empty()) {
            std::fprintf(stderr, "[SpecGram] local: empty id\n");
            return sps_nil();
        }
    } else {
        std::fprintf(stderr, "[SpecGram] local: id must be an int or a string\n");
        return sps_nil();
    }
    {
        char* end = nullptr;
        long long number = std::strtoll(id.c_str(), &end, 10);
        if (end && end != id.c_str() && *end == '\0' && number >= db->next_id)
            db->next_id = number + 1;
    }
    if (!db->records.count(id)) {
        db->records[id] = {};
        new_record = true;
    }
    if (new_record) local_db_save(*db);
    return sps_host_class_new_object(g->cls_local, new LocalHolder{db, id});
}

SpsValue local_get_id(SpsContext* ctx, SpsValue object, void*) {
    LocalHolder* holder = local_holder_of(object);
    if (!holder) return sps_nil();
    char* end = nullptr;
    long long number = std::strtoll(holder->id.c_str(), &end, 10);
    if (end && end != holder->id.c_str() && *end == '\0') return sps_int(number);
    return make_text(holder->id);
}

SpsValue local_set(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_bool(false);
    std::string key = m_text(ctx, args, argc, 0);
    SpsValue value = m_has(args, argc, 1) ? m_arg(args, argc, 1) : sps_nil();
    std::lock_guard<std::mutex> lock(holder->db->mutex);
    local_db_load(*holder->db);
    holder->db->records[holder->id][key] = sps_to_json(ctx, value);
    local_db_save(*holder->db);
    return sps_bool(true);
}

SpsValue local_get(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return m_has(args, argc, 1) ? m_arg(args, argc, 1) : sps_nil();
    std::string key = m_text(ctx, args, argc, 0);
    std::lock_guard<std::mutex> lock(holder->db->mutex);
    local_db_load(*holder->db);
    auto rec = holder->db->records.find(holder->id);
    if (rec != holder->db->records.end()) {
        auto field = rec->second.find(key);
        if (field != rec->second.end()) return json_to_sps(ctx, field->second);
    }
    return m_has(args, argc, 1) ? m_arg(args, argc, 1) : sps_nil();
}

SpsValue local_has(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_bool(false);
    std::string key = m_text(ctx, args, argc, 0);
    std::lock_guard<std::mutex> lock(holder->db->mutex);
    local_db_load(*holder->db);
    auto rec = holder->db->records.find(holder->id);
    return sps_bool(rec != holder->db->records.end() && rec->second.count(key) > 0);
}

SpsValue local_remove(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_bool(false);
    std::string key = m_text(ctx, args, argc, 0);
    std::lock_guard<std::mutex> lock(holder->db->mutex);
    local_db_load(*holder->db);
    auto rec = holder->db->records.find(holder->id);
    bool removed = rec != holder->db->records.end() && rec->second.erase(key) > 0;
    if (removed) local_db_save(*holder->db);
    return sps_bool(removed);
}

SpsValue local_clear(SpsContext*, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_nil();
    std::lock_guard<std::mutex> lock(holder->db->mutex);
    local_db_load(*holder->db);
    holder->db->records[holder->id].clear();
    local_db_save(*holder->db);
    return sps_nil();
}

SpsValue local_keys(SpsContext*, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_nil();
    ObjList* list = list_new(g->ctx->vm);
    {
        std::lock_guard<std::mutex> lock(holder->db->mutex);
        local_db_load(*holder->db);
        auto rec = holder->db->records.find(holder->id);
        if (rec != holder->db->records.end()) {
            for (auto& field : rec->second) {
                ObjString* text = string_new(g->ctx->vm, field.first.data(), (uint32_t)field.first.size());
                list_push(g->ctx->vm, list, value_obj(&text->obj));
            }
        }
    }
    return sps_internal_to_api(value_obj(&list->obj));
}

SpsValue local_all(SpsContext* ctx, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_nil();
    JsonBuilder copy;
    {
        std::lock_guard<std::mutex> lock(holder->db->mutex);
        local_db_load(*holder->db);
        auto rec = holder->db->records.find(holder->id);
        if (rec != holder->db->records.end()) {
            for (auto& field : rec->second) copy.set(field.first, field.second);
        }
    }
    return json_to_sps(ctx, copy.build());
}

SpsValue local_save(SpsContext*, int argc, const SpsValue* args, void*) {
    LocalHolder* holder = local_holder_of(args[0]);
    if (!holder) return sps_bool(false);
    std::lock_guard<std::mutex> lock(holder->db->mutex);
    local_db_save(*holder->db);
    return sps_bool(true);
}

// ---------------------------------------------------------------------------
//  Registration
// ---------------------------------------------------------------------------

void reg(SpsHostClass* klass, const char* name, SpsNativeFn fn, void* user = nullptr) {
    sps_host_class_method(klass, name, fn, user);
}
void reg_prop(SpsHostClass* klass, const char* name, SpsPropertyGetter getter,
              void* user = nullptr) {
    sps_host_class_property(klass, name, getter, nullptr, user);
}

template <typename T>
SpsHostClass* make_class(const char* name) {
    SpsHostClass* klass = sps_host_class_new(g->ctx, name);
    sps_host_class_set_free(klass, &free_delete<T>);
    return klass;
}

} // namespace

static void specgram_sps_install(SpsContext* context) {
    auto st = state_for(context, true);
    bind_state(st);
    if (st->installed) return;
    st->ctx = context;

    auto register_bot_api = [&](SpsHostClass* klass) {
    sps_host_class_constructor(klass, bot_constructor, klass);
    reg_prop(klass, "message", bot_get_message);
    reg_prop(klass, "callback", bot_get_callback);
    reg_prop(klass, "inline", bot_get_inline);
    reg_prop(klass, "send", bot_get_send);
    reg_prop(klass, "edit", bot_get_edit);
    reg_prop(klass, "delete", bot_get_delete);
    reg_prop(klass, "forward", bot_get_forward);
    reg_prop(klass, "copy", bot_get_copy);
    reg_prop(klass, "pin", bot_get_pin);
    reg_prop(klass, "get", bot_get_get);
    reg_prop(klass, "set", bot_get_set);
    reg_prop(klass, "webhook", bot_get_webhook);
    reg_prop(klass, "polling", bot_get_polling);
    reg_prop(klass, "answer", bot_get_answer);
    reg_prop(klass, "file", bot_get_fileapi);
    reg_prop(klass, "include", bot_get_include);
    reg_prop(klass, "leave", bot_get_leave);
    reg_prop(klass, "ban", bot_get_ban);
    reg_prop(klass, "unban", bot_get_unban);
    reg_prop(klass, "restrict", bot_get_restrict);
    reg_prop(klass, "promote", bot_get_promote);
    reg_prop(klass, "http", bot_get_http);
    reg_prop(klass, "token", bot_get_token);
    reg_prop(klass, "running", bot_get_running);
    reg(klass, "start", bot_start);
    reg(klass, "stop", bot_stop);
    reg(klass, "use", bot_use);
    reg(klass, "whitelist", bot_whitelist);
    reg(klass, "onError", bot_on_error);
    reg(klass, "call", bot_call);
    reg(klass, "reply", bot_reply);
    reg(klass, "download", bot_download);
    reg(klass, "processUpdate", bot_process_update);

    // telebot-style API: bot.message_handler(...), bot.polling(), bot.send_message(...)
    reg(klass, "message_handler", bot_message_handler);
    reg(klass, "callback_query_handler", bot_callback_query_handler);
    reg(klass, "inline_handler", bot_inline_handler);
    reg(klass, "reply_to", bot_reply);
    reg(klass, "send_message", send_message);
    reg(klass, "send_photo", media_send, (void*)"sendPhoto");
    reg(klass, "send_document", media_send, (void*)"sendDocument");
    reg(klass, "send_audio", media_send, (void*)"sendAudio");
    reg(klass, "send_video", media_send, (void*)"sendVideo");
    reg(klass, "send_voice", media_send, (void*)"sendVoice");
    reg(klass, "send_animation", media_send, (void*)"sendAnimation");
    reg(klass, "send_sticker", media_send, (void*)"sendSticker");
    reg(klass, "send_location", send_location);
    reg(klass, "send_poll", send_poll);
    reg(klass, "send_dice", send_dice);
    reg(klass, "send_chat_action", send_action);
    reg(klass, "edit_message_text", bot_edit_message_text);
    reg(klass, "edit_message_caption", bot_edit_message_caption);
    reg(klass, "edit_message_reply_markup", edit_markup);
    reg(klass, "delete_message", delete_message);
    reg(klass, "forward_message", forward_message);
    reg(klass, "copy_message", copy_message);
    reg(klass, "pin_chat_message", pin_message);
    reg(klass, "unpin_chat_message", unpin_message);
    reg(klass, "answer_callback_query", answer_callback);
    reg(klass, "get_me", get_me);
    reg(klass, "get_updates", get_updates);
    reg(klass, "get_file", get_file);
    reg(klass, "get_chat", get_chat);
    reg(klass, "get_chat_member", get_chat_member);
    reg(klass, "get_chat_members_count", get_member_count);
    reg(klass, "get_chat_member_count", get_member_count);
    reg(klass, "get_chat_administrators", get_administrators);
    reg(klass, "get_webhook_info", get_webhook_info);
    reg(klass, "set_webhook", set_webhook);
    reg(klass, "delete_webhook", webhook_delete);
    reg(klass, "set_chat_title", set_chat_title);
    reg(klass, "set_chat_description", set_chat_description);
    reg(klass, "set_chat_photo", set_chat_photo);
    reg(klass, "ban_chat_member", ban_member);
    reg(klass, "unban_chat_member", unban_member);
    reg(klass, "restrict_chat_member", restrict_member);
    reg(klass, "promote_chat_member", promote_member);
    reg(klass, "leave_chat", leave_chat);
    reg(klass, "download_file", bot_download);
    reg(klass, "polling", polling_start);
    reg(klass, "infinity_polling", polling_start);
    reg(klass, "stop_polling", polling_stop);
    };

    g->cls_bot = make_class<BotHolder>("SpecGram");
    register_bot_api(g->cls_bot);
    // telebot class name alias
    g->cls_telebot = make_class<BotHolder>("TeleBot");
    register_bot_api(g->cls_telebot);

    g->cls_message = make_class<MessageHolder>("Message");
    reg_prop(g->cls_message, "id", msg_field_get, (void*)"id");
    reg_prop(g->cls_message, "text", msg_field_get, (void*)"text");
    reg_prop(g->cls_message, "caption", msg_field_get, (void*)"caption");
    reg_prop(g->cls_message, "date", msg_field_get, (void*)"date");
    reg_prop(g->cls_message, "chatId", msg_field_get, (void*)"chatId");
    reg_prop(g->cls_message, "fromId", msg_field_get, (void*)"fromId");
    reg_prop(g->cls_message, "command", msg_field_get, (void*)"command");
    reg_prop(g->cls_message, "args", msg_field_get, (void*)"args");
    reg_prop(g->cls_message, "entities", msg_field_get, (void*)"entities");
    reg_prop(g->cls_message, "chat", msg_get_chat);
    reg_prop(g->cls_message, "from", msg_get_from);
    reg_prop(g->cls_message, "replyToMessage", msg_get_reply_to);
    reg_prop(g->cls_message, "photo", msg_get_photo);
    reg_prop(g->cls_message, "document", msg_get_document);
    reg_prop(g->cls_message, "sticker", msg_get_sticker);
    reg_prop(g->cls_message, "location", msg_get_location);
    reg_prop(g->cls_message, "contact", msg_get_contact);
    reg(g->cls_message, "reply", message_reply);
    reg(g->cls_message, "edit", message_edit);
    reg(g->cls_message, "delete", message_delete);
    reg(g->cls_message, "forward", message_forward);
    reg(g->cls_message, "pin", message_pin);
    reg(g->cls_message, "state", message_state);
    reg(g->cls_message, "setState", message_set_state);
    reg(g->cls_message, "clearState", message_clear_state);

    g->cls_user = make_class<UserHolder>("User");
    reg_prop(g->cls_user, "id", user_field_get, (void*)"id");
    reg_prop(g->cls_user, "isBot", user_field_get, (void*)"isBot");
    reg_prop(g->cls_user, "firstName", user_field_get, (void*)"firstName");
    reg_prop(g->cls_user, "lastName", user_field_get, (void*)"lastName");
    reg_prop(g->cls_user, "username", user_field_get, (void*)"username");
    reg_prop(g->cls_user, "languageCode", user_field_get, (void*)"languageCode");
    reg_prop(g->cls_user, "isPremium", user_field_get, (void*)"isPremium");

    g->cls_chat = make_class<ChatHolder>("Chat");
    reg_prop(g->cls_chat, "id", chat_field_get, (void*)"id");
    reg_prop(g->cls_chat, "type", chat_field_get, (void*)"type");
    reg_prop(g->cls_chat, "title", chat_field_get, (void*)"title");
    reg_prop(g->cls_chat, "username", chat_field_get, (void*)"username");
    reg_prop(g->cls_chat, "firstName", chat_field_get, (void*)"firstName");
    reg_prop(g->cls_chat, "lastName", chat_field_get, (void*)"lastName");
    reg_prop(g->cls_chat, "isForum", chat_field_get, (void*)"isForum");

    g->cls_callback = make_class<CallbackHolder>("CallbackQuery");
    reg_prop(g->cls_callback, "id", callback_field_get, (void*)"id");
    reg_prop(g->cls_callback, "data", callback_field_get, (void*)"data");
    reg_prop(g->cls_callback, "chatInstance", callback_field_get, (void*)"chatInstance");
    reg_prop(g->cls_callback, "gameShortName", callback_field_get, (void*)"gameShortName");
    reg_prop(g->cls_callback, "from", callback_field_get, (void*)"from");
    reg_prop(g->cls_callback, "message", callback_field_get, (void*)"message");
    reg(g->cls_callback, "answer", callback_answer);

    g->cls_inline_query = make_class<InlineHolder>("InlineQuery");
    reg_prop(g->cls_inline_query, "id", inline_field_get, (void*)"id");
    reg_prop(g->cls_inline_query, "query", inline_field_get, (void*)"query");
    reg_prop(g->cls_inline_query, "offset", inline_field_get, (void*)"offset");
    reg_prop(g->cls_inline_query, "chatType", inline_field_get, (void*)"chatType");
    reg_prop(g->cls_inline_query, "from", inline_field_get, (void*)"from");

    g->cls_file = make_class<FileHolder>("File");
    reg_prop(g->cls_file, "fileId", file_field_get, (void*)"fileId");
    reg_prop(g->cls_file, "fileUniqueId", file_field_get, (void*)"fileUniqueId");
    reg_prop(g->cls_file, "fileSize", file_field_get, (void*)"fileSize");
    reg_prop(g->cls_file, "filePath", file_field_get, (void*)"filePath");
    reg(g->cls_file, "download", file_object_download);

    auto media_class = [&](const char* name, std::initializer_list<const char*> fields) {
        SpsHostClass* klass = make_class<RawHolder>(name);
        for (const char* field : fields) reg_prop(klass, field, raw_field_get, (void*)field);
        return klass;
    };
    g->cls_photo = media_class("PhotoSize", {"file_id", "file_unique_id", "width", "height", "file_size"});
    g->cls_document = media_class("Document", {"file_id", "file_unique_id", "file_name", "mime_type", "file_size"});
    g->cls_audio = media_class("Audio", {"file_id", "file_unique_id", "duration", "title", "performer", "file_name", "mime_type", "file_size"});
    g->cls_video = media_class("Video", {"file_id", "file_unique_id", "width", "height", "duration", "file_name", "mime_type", "file_size"});
    g->cls_voice = media_class("Voice", {"file_id", "file_unique_id", "duration", "mime_type", "file_size"});
    g->cls_animation = media_class("Animation", {"file_id", "file_unique_id", "width", "height", "duration", "file_name", "mime_type", "file_size"});
    g->cls_sticker = media_class("Sticker", {"file_id", "file_unique_id", "width", "height", "is_animated", "is_video", "emoji"});
    g->cls_location = media_class("Location", {"latitude", "longitude"});
    g->cls_contact = media_class("Contact", {"phone_number", "first_name", "last_name", "user_id"});
    g->cls_poll = media_class("Poll", {"id", "question", "is_closed", "is_anonymous", "type", "allows_multiple_answers", "correct_option_id", "options"});

    g->cls_task = make_class<TaskBox>("Task");
    reg_prop(g->cls_task, "done", task_get_done);
    reg_prop(g->cls_task, "ok", task_get_ok);
    reg_prop(g->cls_task, "error", task_get_error);
    reg_prop(g->cls_task, "result", task_get_result);
    reg(g->cls_task, "wait", task_wait);
    reg(g->cls_task, "then", task_then);
    reg(g->cls_task, "catch", task_catch);

    g->cls_router = make_class<RouterHolder>("Router");
    sps_host_class_constructor(g->cls_router, router_constructor, nullptr);
    reg_prop(g->cls_router, "message", router_get_message);
    reg_prop(g->cls_router, "callback", router_get_callback);
    reg_prop(g->cls_router, "inline", router_get_inline);

    auto register_inline_keyboard = [&](SpsHostClass* klass) {
        sps_host_class_constructor(klass, inline_keyboard_constructor, nullptr);
        reg(klass, "add", inline_keyboard_add);
        reg(klass, "addUrl", inline_keyboard_add_url);
        reg(klass, "row", inline_keyboard_row);
        reg_prop(klass, "json", inline_keyboard_json);
    };
    g->cls_inline_keyboard = make_class<InlineKeyboardHolder>("InlineKeyboard");
    register_inline_keyboard(g->cls_inline_keyboard);
    // telebot.types.InlineKeyboardMarkup name alias
    g->cls_inline_keyboard2 = make_class<InlineKeyboardHolder>("InlineKeyboardMarkup");
    register_inline_keyboard(g->cls_inline_keyboard2);

    auto register_reply_keyboard = [&](SpsHostClass* klass) {
        sps_host_class_constructor(klass, reply_keyboard_constructor, nullptr);
        reg(klass, "add", reply_keyboard_add);
        reg(klass, "row", reply_keyboard_row);
        sps_host_class_property(klass, "resize", reply_keyboard_get_resize,
                                reply_keyboard_set_resize, nullptr);
        sps_host_class_property(klass, "oneTime", reply_keyboard_get_one_time,
                                reply_keyboard_set_one_time, nullptr);
        reg_prop(klass, "json", reply_keyboard_json);
    };
    g->cls_reply_keyboard = make_class<ReplyKeyboardHolder>("ReplyKeyboard");
    register_reply_keyboard(g->cls_reply_keyboard);
    // telebot.types.ReplyKeyboardMarkup name alias
    g->cls_reply_keyboard2 = make_class<ReplyKeyboardHolder>("ReplyKeyboardMarkup");
    register_reply_keyboard(g->cls_reply_keyboard2);

    g->cls_ctx = make_class<CtxHolder>("SpecGramContext");
    reg_prop(g->cls_ctx, "kind", ctx_field_get, (void*)"kind");
    reg_prop(g->cls_ctx, "chatId", ctx_field_get, (void*)"chatId");
    reg_prop(g->cls_ctx, "fromId", ctx_field_get, (void*)"fromId");
    reg_prop(g->cls_ctx, "state", ctx_field_get, (void*)"state");
    reg_prop(g->cls_ctx, "message", ctx_field_get, (void*)"message");
    reg(g->cls_ctx, "setState", ctx_set_state);
    reg(g->cls_ctx, "clearState", ctx_clear_state);

    g->cls_message_api = make_class<ProxyHolder>("SpecGramMessageApi");
    reg(g->cls_message_api, "handler", message_api_handler);
    g->cls_callback_api = make_class<ProxyHolder>("SpecGramCallbackApi");
    reg(g->cls_callback_api, "handler", callback_api_handler);
    g->cls_inline_api = make_class<ProxyHolder>("SpecGramInlineApi");
    reg(g->cls_inline_api, "handler", inline_api_handler);

    g->cls_send_api = make_class<ProxyHolder>("SpecGramSendApi");
    reg(g->cls_send_api, "message", send_message);
    reg(g->cls_send_api, "photo", media_send, (void*)"sendPhoto");
    reg(g->cls_send_api, "document", media_send, (void*)"sendDocument");
    reg(g->cls_send_api, "audio", media_send, (void*)"sendAudio");
    reg(g->cls_send_api, "video", media_send, (void*)"sendVideo");
    reg(g->cls_send_api, "voice", media_send, (void*)"sendVoice");
    reg(g->cls_send_api, "animation", media_send, (void*)"sendAnimation");
    reg(g->cls_send_api, "sticker", media_send, (void*)"sendSticker");
    reg(g->cls_send_api, "location", send_location);
    reg(g->cls_send_api, "poll", send_poll);
    reg(g->cls_send_api, "dice", send_dice);
    reg(g->cls_send_api, "action", send_action);

    g->cls_edit_api = make_class<ProxyHolder>("SpecGramEditApi");
    reg(g->cls_edit_api, "text", edit_text);
    reg(g->cls_edit_api, "caption", edit_caption);
    reg(g->cls_edit_api, "media", edit_media);
    reg(g->cls_edit_api, "markup", edit_markup);

    g->cls_delete_api = make_class<ProxyHolder>("SpecGramDeleteApi");
    reg(g->cls_delete_api, "message", delete_message);
    reg(g->cls_delete_api, "messages", delete_messages);

    g->cls_forward_api = make_class<ProxyHolder>("SpecGramForwardApi");
    reg(g->cls_forward_api, "message", forward_message);
    g->cls_copy_api = make_class<ProxyHolder>("SpecGramCopyApi");
    reg(g->cls_copy_api, "message", copy_message);
    g->cls_pin_api = make_class<ProxyHolder>("SpecGramPinApi");
    reg(g->cls_pin_api, "message", pin_message);
    reg(g->cls_pin_api, "unpin", unpin_message);

    g->cls_get_api = make_class<ProxyHolder>("SpecGramGetApi");
    reg(g->cls_get_api, "me", get_me);
    reg(g->cls_get_api, "updates", get_updates);
    reg(g->cls_get_api, "file", get_file);
    reg(g->cls_get_api, "chat", get_chat);
    reg(g->cls_get_api, "chatMember", get_chat_member);
    reg(g->cls_get_api, "memberCount", get_member_count);
    reg(g->cls_get_api, "administrators", get_administrators);
    reg(g->cls_get_api, "webhookInfo", get_webhook_info);

    g->cls_set_api = make_class<ProxyHolder>("SpecGramSetApi");
    reg(g->cls_set_api, "webhook", set_webhook);
    reg(g->cls_set_api, "chatTitle", set_chat_title);
    reg(g->cls_set_api, "chatDescription", set_chat_description);
    reg(g->cls_set_api, "chatPhoto", set_chat_photo);

    g->cls_webhook_api = make_class<ProxyHolder>("SpecGramWebhookApi");
    reg(g->cls_webhook_api, "start", webhook_start);
    reg(g->cls_webhook_api, "stop", webhook_stop);
    reg(g->cls_webhook_api, "set", set_webhook);
    reg(g->cls_webhook_api, "delete", webhook_delete);

    g->cls_polling_api = make_class<ProxyHolder>("SpecGramPollingApi");
    reg(g->cls_polling_api, "start", polling_start);
    reg(g->cls_polling_api, "stop", polling_stop);

    g->cls_answer_api = make_class<ProxyHolder>("SpecGramAnswerApi");
    reg(g->cls_answer_api, "callback", answer_callback);
    reg(g->cls_answer_api, "inline", answer_inline);

    g->cls_file_api = make_class<ProxyHolder>("SpecGramFileApi");
    reg(g->cls_file_api, "get", get_file);
    reg(g->cls_file_api, "download", file_download);

    g->cls_include_api = make_class<ProxyHolder>("SpecGramIncludeApi");
    reg(g->cls_include_api, "router", include_router);

    g->cls_leave_api = make_class<ProxyHolder>("SpecGramLeaveApi");
    reg(g->cls_leave_api, "chat", leave_chat);
    g->cls_ban_api = make_class<ProxyHolder>("SpecGramBanApi");
    reg(g->cls_ban_api, "member", ban_member);
    g->cls_unban_api = make_class<ProxyHolder>("SpecGramUnbanApi");
    reg(g->cls_unban_api, "member", unban_member);
    g->cls_restrict_api = make_class<ProxyHolder>("SpecGramRestrictApi");
    reg(g->cls_restrict_api, "member", restrict_member);
    g->cls_promote_api = make_class<ProxyHolder>("SpecGramPromoteApi");
    reg(g->cls_promote_api, "member", promote_member);

    g->cls_http_api = make_class<ProxyHolder>("SpecGramHttpApi");
    reg(g->cls_http_api, "get", http_get);
    reg(g->cls_http_api, "post", http_post);

    // specgram.restart("1h") - the module-level host namespace
    g->cls_specgram_api = make_class<BotHolder>("specgram");
    reg(g->cls_specgram_api, "restart", specgram_restart);
    reg(g->cls_specgram_api, "newId", specgram_new_id);
    reg(g->cls_specgram_api, "local", specgram_local);

    // per-user local data record (specgram.local(...))
    g->cls_local = make_class<LocalHolder>("LocalData");
    reg_prop(g->cls_local, "id", local_get_id);
    reg(g->cls_local, "set", local_set);
    reg(g->cls_local, "get", local_get);
    reg(g->cls_local, "has", local_has);
    reg(g->cls_local, "remove", local_remove);
    reg(g->cls_local, "clear", local_clear);
    reg(g->cls_local, "keys", local_keys);
    reg(g->cls_local, "all", local_all);
    reg(g->cls_local, "save", local_save);
    g->installed = true;
}

// Called by the compiler at `import specgram` time (see compiler.c).
extern "C" Value specgram_init_native(VM* vm, int argc, Value* args, void* user) {
    (void)vm; (void)argc; (void)args;
    specgram_sps_install(static_cast<SpsContext*>(user));
    return value_nil();
}

// The host calls this once before running a script. It only registers the
// "specgram_init" native: the classes appear when (and only when) the
// script writes `import specgram` (or `lazy import specgram`).
void specgram_sps_register(SpsContext* context) {
    specgram_sps_bind(context);
    vm_register_native(context->vm, "specgram_init", specgram_init_native, context);
}

void specgram_sps_bind(SpsContext* context) {
    bind_state(state_for(context, true));
}

#include "internal/api_internal.h"
#include "specgram_sps_host.h"

// Registers the module on a VM owned by another host (e.g. spsc.exe).
// The context wraps the existing VM and owns only its scratch strings.
extern "C" void* specgram_sps_register_vm(void* vm_ptr) {
    VM* vm = static_cast<VM*>(vm_ptr);
    if (!vm) return nullptr;
    SpsContext* ctx = static_cast<SpsContext*>(calloc(1, sizeof(SpsContext)));
    if (!ctx) return nullptr;
    ctx->vm = vm;
    for (int i = 0; i < SPS_SCRATCH_COUNT; i++) {
        ctx->scratch[i] = static_cast<ObjString*>(malloc(sizeof(ObjString) + SPS_SCRATCH_SIZE));
        if (!ctx->scratch[i]) {
            for (int j = 0; j < i; j++) free(ctx->scratch[j]);
            free(ctx);
            return nullptr;
        }
        memset(ctx->scratch[i], 0, sizeof(ObjString));
        ctx->scratch[i]->obj.type = OBJ_STRING;
        ctx->scratch[i]->len = SPS_SCRATCH_SIZE - 1;
    }
    auto st = state_for(ctx, true);
    bind_state(st);
    vm_register_native(vm, "specgram_init", specgram_init_native, ctx);
    return ctx;
}

namespace {
// Stops the state's bots and waits for handlers before the VM is released.
void shutdown_state(const std::shared_ptr<State>& st) {
    if (!st) return;
    std::vector<std::shared_ptr<Bot>> bots;
    {
        std::lock_guard<std::mutex> lock(st->script_mutex);
        bots = st->bots;
        st->error_fn = sps_nil();   // prevent callbacks into a dying VM
        st->has_error_fn = false;
    }
    for (auto& bot : bots) bot->stop();
    for (auto& bot : bots) bot->wait_idle();
}

void forget_state(SpsContext* ctx) {
    auto st = state_for(ctx);
    if (st) st->alive = false;   // late callbacks become no-ops
    shutdown_state(st);
    {
        std::lock_guard<std::mutex> lock(g_states_mutex);
        g_states.erase(ctx);
        if (g_primary == st) {
            g_primary.reset();
            for (auto& entry : g_states) { g_primary = entry.second; break; }
        }
    }
    if (t_state == st) t_state.reset();
}
} // namespace

void specgram_sps_unregister(SpsContext* context) { forget_state(context); }

extern "C" void specgram_sps_unregister_vm(void* handle) {
    SpsContext* ctx = static_cast<SpsContext*>(handle);
    forget_state(ctx);
    if (!ctx) return;
    for (int i = 0; i < SPS_SCRATCH_COUNT; i++) free(ctx->scratch[i]);
    free(ctx);
}

extern "C" int specgram_sps_has_bots(void) {
    return !specgram_sps_bots().empty();
}

extern "C" void specgram_sps_shutdown(void) {
    std::vector<std::shared_ptr<State>> states;
    {
        std::lock_guard<std::mutex> lock(g_states_mutex);
        for (auto& entry : g_states) states.push_back(entry.second);
    }
    for (auto& st : states) shutdown_state(st);
    bind_state(primary_state());
}

extern "C" int specgram_sps_restart_due(void) {
    auto st = primary_state();
    bind_state(st);
    if (!st) return 0;
    long long at = st->restart_at_ns.load();
    if (at <= 0) return 0;
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    long long now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    if (now_ns < at) return 0;
    st->restart_at_ns.store(0);
    return 1;
}

std::vector<std::shared_ptr<specgram::Bot>> specgram_sps_bots() {
    auto st = primary_state();
    bind_state(st);
    if (!st) return {};
    std::lock_guard<std::mutex> lock(st->script_mutex);
    return st->bots;
}

bool specgram_sps_any_running() {
    auto bots = specgram_sps_bots();
    for (const auto& bot : bots) if (bot->is_running()) return true;
    return false;
}
