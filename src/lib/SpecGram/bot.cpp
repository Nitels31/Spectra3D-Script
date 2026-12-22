// SpecGram Bot: dispatch, polling, webhook, typed Bot API wrappers.
#include "specgram.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <regex>
#include <sstream>

#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <sys/socket.h>
#  include <sys/time.h>
#  include <unistd.h>
#endif

namespace specgram {

namespace {

std::string env_token() {
    const char* value = std::getenv("TELEGRAM_BOT_TOKEN");
    return value ? std::string(value) : std::string();
}

std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

template <typename T>
Task<Result<T>> ready_task(Result<T> value) {
    auto promise = std::make_shared<std::promise<Result<T>>>();
    promise->set_value(std::move(value));
    return Task<Result<T>>(promise->get_future().share(), nullptr);
}

template <typename T>
Error no_bot_error() {
    Error e;
    e.description = "message is not attached to a Bot (create the Bot with make_shared)";
    (void)sizeof(T);
    return e;
}

// Maps a Json task to a typed task through the worker pool poster.
template <typename T, typename Fn>
Task<Result<T>> map_json_task(Task<Result<Json>> task,
                              std::function<void(std::function<void()>)> poster,
                              Fn&& fn, std::function<bool()> alive = {}) {
    auto promise = std::make_shared<std::promise<Result<T>>>();
    std::shared_future<Result<T>> future = promise->get_future().share();
    task.then([promise, fn, alive](const Result<Json>& r) mutable {
        if (alive && !alive()) {
            Error e;
            e.description = "bot destroyed before the result arrived";
            promise->set_value(Result<T>::failure(e));
            return;
        }
        if (r.ok) promise->set_value(Result<T>::success(fn(r.value)));
        else promise->set_value(Result<T>::failure(r.error));
    });
    return Task<Result<T>>(future, std::move(poster));
}

} // namespace

// ---------------------------------------------------------------------------
//  HandlerContext / FSM
// ---------------------------------------------------------------------------

Bot& HandlerContext::bot() { return *bot_ptr_; }
Update& HandlerContext::update() { return *update_ptr_; }

Message* HandlerContext::message() {
    if (!update_ptr_) return nullptr;
    if (update_ptr_->message) return &*update_ptr_->message;
    if (update_ptr_->edited_message) return &*update_ptr_->edited_message;
    if (update_ptr_->channel_post) return &*update_ptr_->channel_post;
    if (update_ptr_->edited_channel_post) return &*update_ptr_->edited_channel_post;
    if (update_ptr_->callback_query && update_ptr_->callback_query->message)
        return &*update_ptr_->callback_query->message;
    return nullptr;
}

void HandlerContext::set_state(std::string state) {
    state_ = state;
    if (storage_) storage_->set(key_, state);
}
void HandlerContext::clear_state() {
    state_.clear();
    if (storage_) storage_->clear(key_);
}
int64_t HandlerContext::chat_id() const { return update_ptr_ ? update_ptr_->chat_id() : 0; }
int64_t HandlerContext::from_id() const { return update_ptr_ ? update_ptr_->from_id() : 0; }

std::optional<std::string> MemoryFsmStorage::get(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = states_.find(key);
    if (it == states_.end()) return std::nullopt;
    return it->second;
}
void MemoryFsmStorage::set(const std::string& key, std::string state) {
    std::lock_guard<std::mutex> lock(mutex_);
    states_[key] = std::move(state);
}
void MemoryFsmStorage::clear(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.erase(key);
}

// ---------------------------------------------------------------------------
//  Filters
// ---------------------------------------------------------------------------

namespace filters {

Filter command(const std::string& name) {
    std::string wanted = (!name.empty() && name[0] == '/') ? name.substr(1) : name;
    return Filter{[wanted](const Update& u, const HandlerContext&) {
        return u.message && u.message->command_name() == wanted;
    }};
}

Filter commands(std::vector<std::string> names) {
    for (auto& n : names) if (!n.empty() && n[0] == '/') n = n.substr(1);
    return Filter{[names](const Update& u, const HandlerContext&) {
        if (!u.message) return false;
        const std::string cmd = u.message->command_name();
        return std::find(names.begin(), names.end(), cmd) != names.end();
    }};
}

Filter text() {
    return Filter{[](const Update& u, const HandlerContext&) {
        return u.message && !u.message->text.empty();
    }};
}

Filter regexp(std::string pattern) {
    return Filter{[pattern](const Update& u, const HandlerContext&) {
        const Message* m = u.message ? &*u.message : nullptr;
        if (!m) return false;
        const std::string& hay = !m->text.empty() ? m->text : m->caption;
        try {
            thread_local std::map<std::string, std::regex> cache;
            auto it = cache.find(pattern);
            if (it == cache.end()) it = cache.emplace(pattern, std::regex(pattern)).first;
            return std::regex_search(hay, it->second);
        } catch (const std::regex_error&) {
            return false;
        }
    }};
}

Filter chat_type(std::string type) {
    return Filter{[type](const Update& u, const HandlerContext&) {
        const Message* m = u.message ? &*u.message
            : u.edited_message ? &*u.edited_message
            : u.channel_post ? &*u.channel_post : nullptr;
        if (!m && u.callback_query && u.callback_query->message)
            m = &*u.callback_query->message;
        return m && m->chat && m->chat->type == type;
    }};
}

Filter content_type(std::string type) {
    return Filter{[type](const Update& u, const HandlerContext&) {
        if (!u.message) return false;
        const Message& m = *u.message;
        if (type == "text") return !m.text.empty();
        if (type == "photo") return m.photo.has_value();
        if (type == "document") return m.document.has_value();
        if (type == "audio") return m.audio.has_value();
        if (type == "video") return m.video.has_value();
        if (type == "voice") return m.voice.has_value();
        if (type == "animation") return m.animation.has_value();
        if (type == "sticker") return m.sticker.has_value();
        if (type == "location") return m.location.has_value();
        if (type == "contact") return m.contact.has_value();
        if (type == "poll") return m.poll.has_value();
        return false;
    }};
}

Filter from_user(int64_t user_id) {
    return Filter{[user_id](const Update& u, const HandlerContext&) {
        return u.from_id() == user_id;
    }};
}

Filter state_is(std::string state) {
    return Filter{[state](const Update&, const HandlerContext& ctx) {
        return ctx.has_state() && ctx.state() == state;
    }};
}

Filter any_message() {
    return Filter{[](const Update& u, const HandlerContext&) { return u.message.has_value(); }};
}

} // namespace filters

// ---------------------------------------------------------------------------
//  HandlerHost registrations
// ---------------------------------------------------------------------------

namespace {

GenericHandler wrap_message(MessageHandler handler) {
    return [handler](Bot& bot, Update& u, HandlerContext&) {
        if (u.message) handler(bot, *u.message);
    };
}

HandlerKind kind_of(const Update& u) {
    if (u.message) return HandlerKind::Message;
    if (u.edited_message) return HandlerKind::EditedMessage;
    if (u.channel_post) return HandlerKind::ChannelPost;
    if (u.edited_channel_post) return HandlerKind::EditedChannelPost;
    if (u.callback_query) return HandlerKind::CallbackQuery;
    if (u.inline_query) return HandlerKind::InlineQuery;
    if (u.chosen_inline_result) return HandlerKind::ChosenInlineResult;
    if (u.shipping_query) return HandlerKind::ShippingQuery;
    if (u.pre_checkout_query) return HandlerKind::PreCheckoutQuery;
    if (u.poll) return HandlerKind::Poll;
    if (u.poll_answer) return HandlerKind::PollAnswer;
    if (u.chat_member) return HandlerKind::ChatMember;
    if (u.my_chat_member) return HandlerKind::MyChatMember;
    return HandlerKind::Custom;
}

} // namespace

HandlerHost& HandlerHost::on_message(Filter filter, GenericHandler handler) {
    add_handler(HandlerEntry{HandlerKind::Message, std::move(filter), "", std::move(handler)});
    return *this;
}
HandlerHost& HandlerHost::on_message(Filter filter, MessageHandler handler) {
    return on_message(std::move(filter), wrap_message(std::move(handler)));
}
HandlerHost& HandlerHost::on_message(MessageHandler handler) {
    return on_message(Filter{}, wrap_message(std::move(handler)));
}
HandlerHost& HandlerHost::on_message(GenericHandler handler) {
    return on_message(Filter{}, std::move(handler));
}
HandlerHost& HandlerHost::on_command(const std::string& name, MessageHandler handler) {
    return on_message(filters::command(name), wrap_message(std::move(handler)));
}
HandlerHost& HandlerHost::on_command(const std::string& name, GenericHandler handler) {
    return on_message(filters::command(name), std::move(handler));
}
HandlerHost& HandlerHost::on_command(std::vector<std::string> names, MessageHandler handler) {
    return on_message(filters::commands(std::move(names)), wrap_message(std::move(handler)));
}
HandlerHost& HandlerHost::on_message_in_state(std::string state, MessageHandler handler) {
    auto entry_filter = filters::any_message();
    add_handler(HandlerEntry{HandlerKind::Message, entry_filter, state, wrap_message(std::move(handler))});
    return *this;
}
HandlerHost& HandlerHost::on_message_in_state(std::string state, Filter filter, GenericHandler handler) {
    add_handler(HandlerEntry{HandlerKind::Message, std::move(filter), std::move(state), std::move(handler)});
    return *this;
}

HandlerHost& HandlerHost::on_edited_message(MessageHandler handler) {
    add_handler(HandlerEntry{HandlerKind::EditedMessage, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.edited_message) handler(b, *u.edited_message);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_channel_post(MessageHandler handler) {
    add_handler(HandlerEntry{HandlerKind::ChannelPost, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.channel_post) handler(b, *u.channel_post);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_edited_channel_post(MessageHandler handler) {
    add_handler(HandlerEntry{HandlerKind::EditedChannelPost, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.edited_channel_post) handler(b, *u.edited_channel_post);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_callback_query(CallbackHandler handler) {
    return on_callback_query(Filter{}, std::move(handler));
}
HandlerHost& HandlerHost::on_callback_query(Filter filter, CallbackHandler handler) {
    add_handler(HandlerEntry{HandlerKind::CallbackQuery, std::move(filter), "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.callback_query) handler(b, *u.callback_query);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_inline_query(std::function<void(Bot&, InlineQuery&)> handler) {
    add_handler(HandlerEntry{HandlerKind::InlineQuery, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.inline_query) handler(b, *u.inline_query);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_chosen_inline_result(std::function<void(Bot&, ChosenInlineResult&)> handler) {
    add_handler(HandlerEntry{HandlerKind::ChosenInlineResult, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.chosen_inline_result) handler(b, *u.chosen_inline_result);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_shipping_query(std::function<void(Bot&, ShippingQuery&)> handler) {
    add_handler(HandlerEntry{HandlerKind::ShippingQuery, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.shipping_query) handler(b, *u.shipping_query);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_pre_checkout_query(std::function<void(Bot&, PreCheckoutQuery&)> handler) {
    add_handler(HandlerEntry{HandlerKind::PreCheckoutQuery, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.pre_checkout_query) handler(b, *u.pre_checkout_query);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_poll(std::function<void(Bot&, Poll&)> handler) {
    add_handler(HandlerEntry{HandlerKind::Poll, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.poll) handler(b, *u.poll);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_poll_answer(std::function<void(Bot&, PollAnswer&)> handler) {
    add_handler(HandlerEntry{HandlerKind::PollAnswer, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.poll_answer) handler(b, *u.poll_answer);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_chat_member(std::function<void(Bot&, ChatMemberUpdated&)> handler) {
    add_handler(HandlerEntry{HandlerKind::ChatMember, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.chat_member) handler(b, *u.chat_member);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_my_chat_member(std::function<void(Bot&, ChatMemberUpdated&)> handler) {
    add_handler(HandlerEntry{HandlerKind::MyChatMember, Filter{}, "",
        [handler = std::move(handler)](Bot& b, Update& u, HandlerContext&) {
            if (u.my_chat_member) handler(b, *u.my_chat_member);
        }});
    return *this;
}
HandlerHost& HandlerHost::on_chat_join_request(GenericHandler handler) {
    add_handler(HandlerEntry{HandlerKind::ChatJoinRequest, Filter{}, "", std::move(handler)});
    return *this;
}

// ---------------------------------------------------------------------------
//  Bot construction
// ---------------------------------------------------------------------------

Bot::Bot(Options options)
    : options_(std::move(options))
    , pool_(std::make_unique<detail::ThreadPool>(options_.workers > 0 ? options_.workers : 1))
    , storage_(std::make_shared<MemoryFsmStorage>()) {
    if (options_.token.empty()) options_.token = env_token();
    http_.retry_decider = [](const detail::HttpResponse& response, detail::HttpRequest& retry_req) {
        auto now = std::chrono::steady_clock::now();
        if (!response.transport_ok) {
            int shift = retry_req.attempt < 5 ? retry_req.attempt : 5;
            retry_req.not_before = now + std::chrono::milliseconds(300 << shift);
            return true;
        }
        Result<Json> parsed = parse_api_envelope(response.body, response.status);
        if (parsed.ok) return false;
        if (parsed.error.code == 429) {
            int delay = parsed.error.retry_after > 0 ? parsed.error.retry_after : 1;
            retry_req.not_before = now + std::chrono::seconds(delay);
            return true;
        }
        if (response.status >= 500) {
            int shift = retry_req.attempt < 4 ? retry_req.attempt : 4;
            retry_req.not_before = now + std::chrono::milliseconds(500 << shift);
            return true;
        }
        return false;
    };
    http_.start();
}

Bot::Bot(std::string token) : Bot([&] {
    Options options;
    options.token = std::move(token);
    return options;
}()) {}
Bot::Bot() : Bot(Options{}) {}

Bot::~Bot() {
    stop();
    if (pool_) pool_->stop();
}

std::function<void(std::function<void()>)> Bot::poster() const {
    std::weak_ptr<const Bot> weak = weak_from_this();
    return [weak](std::function<void()> job) {
        if (auto self = weak.lock()) {
            if (self->pool_) {
                self->pool_->post(std::move(job));
                return;
            }
        }
        std::thread(std::move(job)).detach();
    };
}

void Bot::report_error(const Error& error) {
    log("SpecGram error: " + error.to_string());
    if (on_error_) {
        try { on_error_(error); } catch (...) {}
    }
}

Bot& Bot::use(Middleware middleware) {
    std::lock_guard<std::mutex> lock(middlewares_mutex_);
    middlewares_.push_back(std::move(middleware));
    return *this;
}

Bot& Bot::include_router(Router&& router) {
    for (auto& entry : router.take_handlers()) add_handler(std::move(entry));
    return *this;
}
Bot& Bot::include_router(const Router& router) {
    for (auto& entry : router.handlers()) add_handler(entry);
    return *this;
}

namespace middleware {

Middleware logging() {
    return [](HandlerContext& ctx, std::function<void()> next) {
        ctx.bot().log("update " + std::to_string(ctx.update().update_id) +
                      " kind=" + ctx.update().kind() +
                      " chat=" + std::to_string(ctx.chat_id()));
        next();
    };
}

Middleware only_from(std::vector<int64_t> user_ids) {
    return [user_ids](HandlerContext& ctx, std::function<void()> next) {
        const int64_t id = ctx.from_id();
        for (int64_t allowed : user_ids) if (id == allowed) { next(); return; }
        if (id == 0) { next(); return; }
    };
}

} // namespace middleware

// ---------------------------------------------------------------------------
//  Rate limiting + generic call
// ---------------------------------------------------------------------------

std::chrono::steady_clock::time_point Bot::reserve_slot(const std::string& chat_key) {
    auto now = std::chrono::steady_clock::now();
    if (!options_.rate_limit) return now;
    std::lock_guard<std::mutex> lock(limiter_mutex_);
    // A long-running bot sees many chats: drop expired keys so the map does
    // not grow without bound.
    if (chat_next_.size() > 4096) {
        for (auto it = chat_next_.begin(); it != chat_next_.end();) {
            if (it->second < now) it = chat_next_.erase(it);
            else ++it;
        }
    }
    auto slot = std::max(now, global_next_);
    if (!chat_key.empty()) slot = std::max(slot, chat_next_[chat_key]);
    global_next_ = slot + std::chrono::milliseconds(34);   // ~30/s global
    if (!chat_key.empty())
        chat_next_[chat_key] = slot + std::chrono::milliseconds(1000);  // 1/s per chat
    return slot;
}

namespace {

std::string chat_key_of(const Json& params) {
    Json chat = params.get("chat_id");
    if (!chat.valid()) return "";
    if (chat.is_string()) return "s:" + chat.as_string();
    return "i:" + std::to_string(chat.as_int(0));
}

void merge_into_builder(JsonBuilder& builder, const Json& extra) {
    if (!extra.valid() || !extra.is_object()) return;
    extra.for_each_object([&](const std::string& key, const Json& value) {
        builder.set(key, value);
    });
}

Json with_extra(JsonBuilder& builder, const Json& extra) {
    merge_into_builder(builder, extra);
    return builder.build();
}

std::string json_field_text(const Json& value) {
    if (value.is_string()) return value.as_string();
    return value.dump();
}

} // namespace

Task<Result<Json>> Bot::call_async(const std::string& method, Json params) {
    detail::HttpRequest request;
    request.url = options_.base_url + "/bot" + options_.token + "/" + method;
    request.body = params.valid() ? params.dump() : std::string("{}");
    request.proxy = options_.proxy;
    request.max_retries = options_.max_retries;
    request.timeout_sec = method == "getUpdates"
        ? (long)(options_.poll_timeout + 20)
        : 90;
    {
        Json timeout = params.get("timeout");
        if (timeout.valid()) request.timeout_sec = (long)timeout.as_int(options_.poll_timeout) + 20;
    }
    request.not_before = reserve_slot(chat_key_of(params));

    auto promise = std::make_shared<std::promise<Result<Json>>>();
    std::shared_future<Result<Json>> future = promise->get_future().share();
    request.on_done = [promise](Result<detail::HttpResponse> http_result) {
        if (!http_result.ok) {
            promise->set_value(Result<Json>::failure(http_result.error));
            return;
        }
        promise->set_value(parse_api_envelope(http_result.value.body, http_result.value.status));
    };
    http_.submit(std::move(request));
    return Task<Result<Json>>(future, poster());
}

Task<Result<Json>> Bot::call_async(const std::string& method, const JsonBuilder& params) {
    return call_async(method, params.build());
}

Task<Result<Json>> Bot::call_with_attachment(const std::string& method, int64_t chat_id,
                                             const std::string& field, const Attachment& attachment,
                                             const std::string& caption, Json extra) {
    if (!attachment.needs_upload()) {
        JsonBuilder b;
        b.set("chat_id", chat_id);
        b.set(field, attachment.value);
        if (!caption.empty()) b.set("caption", caption);
        return call_async(method, with_extra(b, extra));
    }
    detail::HttpRequest request;
    request.url = options_.base_url + "/bot" + options_.token + "/" + method;
    request.proxy = options_.proxy;
    request.timeout_sec = 180;
    request.max_retries = options_.max_retries;
    request.multipart = true;
    request.fields.push_back({"chat_id", std::to_string(chat_id)});
    if (!caption.empty()) request.fields.push_back({"caption", caption});
    if (extra.valid() && extra.is_object()) {
        extra.for_each_object([&](const std::string& key, const Json& value) {
            request.fields.push_back({key, json_field_text(value)});
        });
    }
    detail::UploadPart part;
    part.name = field;
    part.filename = attachment.filename;
    if (attachment.kind == Attachment::Kind::Path) {
        part.is_file_path = true;
        part.data = attachment.value;
        if (part.filename.empty()) {
            std::size_t slash = attachment.value.find_last_of("/\\");
            part.filename = slash == std::string::npos ? attachment.value : attachment.value.substr(slash + 1);
        }
    } else {
        part.data = attachment.bytes;
        if (part.filename.empty()) part.filename = "upload.bin";
    }
    request.parts.push_back(part);
    request.not_before = reserve_slot("i:" + std::to_string(chat_id));

    auto promise = std::make_shared<std::promise<Result<Json>>>();
    std::shared_future<Result<Json>> future = promise->get_future().share();
    request.on_done = [promise](Result<detail::HttpResponse> http_result) {
        if (!http_result.ok) promise->set_value(Result<Json>::failure(http_result.error));
        else promise->set_value(parse_api_envelope(http_result.value.body, http_result.value.status));
    };
    http_.submit(std::move(request));
    return Task<Result<Json>>(future, poster());
}

Task<Result<std::string>> Bot::raw_request_async(const std::string& url, const std::string& body) {
    detail::HttpRequest request;
    request.url = url;
    request.body = body;
    request.proxy = options_.proxy;
    request.timeout_sec = 120;
    request.max_retries = 0;
    auto promise = std::make_shared<std::promise<Result<std::string>>>();
    std::shared_future<Result<std::string>> future = promise->get_future().share();
    request.on_done = [promise](Result<detail::HttpResponse> http_result) {
        if (!http_result.ok) {
            promise->set_value(Result<std::string>::failure(http_result.error));
            return;
        }
        if (http_result.value.status != 200) {
            Error e;
            e.http_status = (int)http_result.value.status;
            e.description = "HTTP " + std::to_string(http_result.value.status) + ": " +
                            http_result.value.body.substr(0, 200);
            promise->set_value(Result<std::string>::failure(e));
            return;
        }
        promise->set_value(Result<std::string>::success(http_result.value.body));
    };
    http_.submit(std::move(request));
    return Task<Result<std::string>>(future, poster());
}

Task<Result<std::string>> Bot::download_raw_async(const std::string& url) {
    return raw_request_async(url);
}

// ---------------------------------------------------------------------------
//  Typed wrappers
// ---------------------------------------------------------------------------

#define SPEC_MAP(task_expr, Type, ...) \
    map_json_task<Type>((task_expr), poster(), \
        [this](const Json& json) -> Type { return (__VA_ARGS__); }, \
        [weak = std::weak_ptr<const Bot>(weak_from_this())] { return !weak.expired(); })

Task<Result<User>> Bot::get_me_async() {
    return SPEC_MAP(call_async("getMe"), User, User::from_json(json));
}

Task<Result<Message>> Bot::send_message_async(int64_t chat_id, const std::string& text, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("text", text);
    return SPEC_MAP(call_async("sendMessage", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_message_async(const std::string& chat_id, const std::string& text, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("text", text);
    return SPEC_MAP(call_async("sendMessage", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}

Task<Result<Message>> Bot::send_photo_async(int64_t chat_id, Attachment photo, const std::string& caption, Json extra) {
    return SPEC_MAP(call_with_attachment("sendPhoto", chat_id, "photo", photo, caption, extra), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_document_async(int64_t chat_id, Attachment document, const std::string& caption, Json extra) {
    return SPEC_MAP(call_with_attachment("sendDocument", chat_id, "document", document, caption, extra), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_audio_async(int64_t chat_id, Attachment audio, Json extra) {
    return SPEC_MAP(call_with_attachment("sendAudio", chat_id, "audio", audio, "", extra), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_video_async(int64_t chat_id, Attachment video, Json extra) {
    return SPEC_MAP(call_with_attachment("sendVideo", chat_id, "video", video, "", extra), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_voice_async(int64_t chat_id, Attachment voice, Json extra) {
    return SPEC_MAP(call_with_attachment("sendVoice", chat_id, "voice", voice, "", extra), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_animation_async(int64_t chat_id, Attachment animation, Json extra) {
    return SPEC_MAP(call_with_attachment("sendAnimation", chat_id, "animation", animation, "", extra), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::send_sticker_async(int64_t chat_id, Attachment sticker, Json extra) {
    return SPEC_MAP(call_with_attachment("sendSticker", chat_id, "sticker", sticker, "", extra), Message,
                    Message::from_json(json, weak_from_this()));
}

Task<Result<Message>> Bot::send_location_async(int64_t chat_id, double latitude, double longitude, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("latitude", latitude).set("longitude", longitude);
    return SPEC_MAP(call_async("sendLocation", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}

Task<Result<Message>> Bot::send_poll_async(int64_t chat_id, const std::string& question,
                                           std::vector<std::string> options, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("question", question);
    JsonBuilder opts = JsonBuilder::array();
    for (const auto& o : options) opts.push(o);
    b.set("options", opts.build());
    return SPEC_MAP(call_async("sendPoll", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}

Task<Result<Message>> Bot::send_dice_async(int64_t chat_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id);
    return SPEC_MAP(call_async("sendDice", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}

Task<Result<bool>> Bot::send_chat_action_async(int64_t chat_id, const std::string& action, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("action", action);
    return SPEC_MAP(call_async("sendChatAction", with_extra(b, extra)), bool, true);
}

Task<Result<Message>> Bot::edit_message_text_async(int64_t chat_id, int64_t message_id,
                                                   const std::string& text, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("message_id", message_id).set("text", text);
    return SPEC_MAP(call_async("editMessageText", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::edit_message_caption_async(int64_t chat_id, int64_t message_id,
                                                      const std::string& caption, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("message_id", message_id).set("caption", caption);
    return SPEC_MAP(call_async("editMessageCaption", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::edit_message_media_async(int64_t chat_id, int64_t message_id, Json media, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("message_id", message_id).set("media", media);
    return SPEC_MAP(call_async("editMessageMedia", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::edit_message_reply_markup_async(int64_t chat_id, int64_t message_id, Json reply_markup, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("message_id", message_id);
    if (reply_markup.valid()) b.set("reply_markup", reply_markup);
    return SPEC_MAP(call_async("editMessageReplyMarkup", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<bool>> Bot::delete_message_async(int64_t chat_id, int64_t message_id) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("message_id", message_id);
    return SPEC_MAP(call_async("deleteMessage", b.build()), bool, true);
}
Task<Result<bool>> Bot::delete_messages_async(int64_t chat_id, const std::vector<int64_t>& message_ids) {
    JsonBuilder b;
    b.set("chat_id", chat_id);
    JsonBuilder ids = JsonBuilder::array();
    for (int64_t id : message_ids) ids.push(id);
    b.set("message_ids", ids.build());
    return SPEC_MAP(call_async("deleteMessages", b.build()), bool, true);
}
Task<Result<Message>> Bot::forward_message_async(int64_t to_chat_id, int64_t from_chat_id, int64_t message_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", to_chat_id).set("from_chat_id", from_chat_id).set("message_id", message_id);
    return SPEC_MAP(call_async("forwardMessage", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<Message>> Bot::copy_message_async(int64_t to_chat_id, int64_t from_chat_id, int64_t message_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", to_chat_id).set("from_chat_id", from_chat_id).set("message_id", message_id);
    return SPEC_MAP(call_async("copyMessage", with_extra(b, extra)), Message,
                    Message::from_json(json, weak_from_this()));
}
Task<Result<bool>> Bot::pin_chat_message_async(int64_t chat_id, int64_t message_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("message_id", message_id);
    return SPEC_MAP(call_async("pinChatMessage", with_extra(b, extra)), bool, true);
}
Task<Result<bool>> Bot::unpin_chat_message_async(int64_t chat_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id);
    return SPEC_MAP(call_async("unpinChatMessage", with_extra(b, extra)), bool, true);
}

Task<Result<bool>> Bot::answer_callback_query_async(const std::string& callback_query_id,
                                                    const std::string& text, bool show_alert,
                                                    const std::string& url, int cache_time) {
    JsonBuilder b;
    b.set("callback_query_id", callback_query_id);
    if (!text.empty()) b.set("text", text);
    if (show_alert) b.set("show_alert", true);
    if (!url.empty()) b.set("url", url);
    if (cache_time != 0) b.set("cache_time", cache_time);
    return SPEC_MAP(call_async("answerCallbackQuery", b.build()), bool, true);
}

Task<Result<bool>> Bot::answer_inline_query_async(const std::string& inline_query_id,
                                                  std::vector<Json> results, Json extra) {
    JsonBuilder b;
    b.set("inline_query_id", inline_query_id);
    JsonBuilder arr = JsonBuilder::array();
    for (const auto& r : results) arr.push(r);
    b.set("results", arr.build());
    return SPEC_MAP(call_async("answerInlineQuery", with_extra(b, extra)), bool, true);
}

Task<Result<FileObject>> Bot::get_file_async(const std::string& file_id) {
    JsonBuilder b;
    b.set("file_id", file_id);
    return SPEC_MAP(call_async("getFile", b.build()), FileObject, FileObject::from_json(json));
}

Task<Result<std::string>> Bot::download_file_async(const std::string& file_id) {
    auto promise = std::make_shared<std::promise<Result<std::string>>>();
    std::shared_future<Result<std::string>> future = promise->get_future().share();
    auto task_poster = poster();
    get_file_async(file_id).then([this, promise](const Result<FileObject>& r) {
        if (!r.ok) { promise->set_value(Result<std::string>::failure(r.error)); return; }
        std::string url = options_.base_url + "/file/bot" + options_.token + "/" + r.value.file_path;
        download_raw_async(url).then([promise](const Result<std::string>& dr) mutable {
            promise->set_value(dr.ok ? Result<std::string>::success(dr.value)
                                     : Result<std::string>::failure(dr.error));
        });
    });
    return Task<Result<std::string>>(future, task_poster);
}

Task<Result<bool>> Bot::download_file_to_async(const std::string& file_id, const std::string& path) {
    auto promise = std::make_shared<std::promise<Result<bool>>>();
    std::shared_future<Result<bool>> future = promise->get_future().share();
    download_file_async(file_id).then([promise, path](const Result<std::string>& r) mutable {
        if (!r.ok) { promise->set_value(Result<bool>::failure(r.error)); return; }
        std::ofstream out(path, std::ios::binary);
        if (!out) {
            Error e; e.description = "cannot open file for writing: " + path;
            promise->set_value(Result<bool>::failure(e));
            return;
        }
        out.write(r.value.data(), (std::streamsize)r.value.size());
        promise->set_value(Result<bool>::success(out.good()));
    });
    return Task<Result<bool>>(future, poster());
}

Task<Result<std::vector<Update>>> Bot::get_updates_async(int64_t offset, int timeout,
                                                         std::vector<std::string> allowed_updates) {
    JsonBuilder b;
    b.set("offset", offset);
    b.set("timeout", timeout);
    if (!allowed_updates.empty()) {
        JsonBuilder arr = JsonBuilder::array();
        for (const auto& a : allowed_updates) arr.push(a);
        b.set("allowed_updates", arr.build());
    }
    return SPEC_MAP(call_async("getUpdates", b.build()), std::vector<Update>,
        [&json, this] {
            std::vector<Update> out;
            json.for_each_array([&](const Json& item) {
                out.push_back(Update::from_json(item, weak_from_this()));
            });
            return out;
        }());
}

Task<Result<bool>> Bot::set_webhook_async(const std::string& url, const std::string& secret_token, Json extra) {
    JsonBuilder b;
    b.set("url", url);
    if (!secret_token.empty()) b.set("secret_token", secret_token);
    return SPEC_MAP(call_async("setWebhook", with_extra(b, extra)), bool, true);
}
Task<Result<bool>> Bot::delete_webhook_async(bool drop_pending_updates) {
    JsonBuilder b;
    b.set("drop_pending_updates", drop_pending_updates);
    return SPEC_MAP(call_async("deleteWebhook", b.build()), bool, true);
}
Task<Result<Json>> Bot::get_webhook_info_async() {
    return call_async("getWebhookInfo");
}

Task<Result<bool>> Bot::leave_chat_async(int64_t chat_id) {
    return SPEC_MAP(call_async("leaveChat", JsonBuilder().set("chat_id", chat_id).build()), bool, true);
}
Task<Result<bool>> Bot::ban_chat_member_async(int64_t chat_id, int64_t user_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("user_id", user_id);
    return SPEC_MAP(call_async("banChatMember", with_extra(b, extra)), bool, true);
}
Task<Result<bool>> Bot::unban_chat_member_async(int64_t chat_id, int64_t user_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("user_id", user_id);
    return SPEC_MAP(call_async("unbanChatMember", with_extra(b, extra)), bool, true);
}
Task<Result<bool>> Bot::restrict_chat_member_async(int64_t chat_id, int64_t user_id, Json permissions, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("user_id", user_id).set("permissions", permissions);
    return SPEC_MAP(call_async("restrictChatMember", with_extra(b, extra)), bool, true);
}
Task<Result<bool>> Bot::promote_chat_member_async(int64_t chat_id, int64_t user_id, Json privileges) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("user_id", user_id);
    merge_into_builder(b, privileges);
    return SPEC_MAP(call_async("promoteChatMember", b.build()), bool, true);
}
Task<Result<Chat>> Bot::get_chat_async(int64_t chat_id) {
    return SPEC_MAP(call_async("getChat", JsonBuilder().set("chat_id", chat_id).build()), Chat,
                    Chat::from_json(json));
}
Task<Result<ChatMember>> Bot::get_chat_member_async(int64_t chat_id, int64_t user_id) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("user_id", user_id);
    return SPEC_MAP(call_async("getChatMember", b.build()), ChatMember, ChatMember::from_json(json));
}
Task<Result<int64_t>> Bot::get_chat_members_count_async(int64_t chat_id) {
    return SPEC_MAP(call_async("getChatMemberCount", JsonBuilder().set("chat_id", chat_id).build()), int64_t,
                    json.as_int(0));
}
Task<Result<std::vector<ChatMember>>> Bot::get_chat_administrators_async(int64_t chat_id) {
    return SPEC_MAP(call_async("getChatAdministrators", JsonBuilder().set("chat_id", chat_id).build()),
                    std::vector<ChatMember>,
        [&json] {
            std::vector<ChatMember> out;
            json.for_each_array([&](const Json& item) { out.push_back(ChatMember::from_json(item)); });
            return out;
        }());
}
Task<Result<std::string>> Bot::export_chat_invite_link_async(int64_t chat_id) {
    return SPEC_MAP(call_async("exportChatInviteLink", JsonBuilder().set("chat_id", chat_id).build()), std::string,
                    json.as_string());
}
Task<Result<std::string>> Bot::create_chat_invite_link_async(int64_t chat_id, Json extra) {
    JsonBuilder b;
    b.set("chat_id", chat_id);
    return SPEC_MAP(call_async("createChatInviteLink", with_extra(b, extra)), std::string, json.as_string());
}
Task<Result<bool>> Bot::revoke_chat_invite_link_async(int64_t chat_id, const std::string& invite_link) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("invite_link", invite_link);
    return SPEC_MAP(call_async("revokeChatInviteLink", b.build()), bool, true);
}
Task<Result<bool>> Bot::set_chat_title_async(int64_t chat_id, const std::string& title) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("title", title);
    return SPEC_MAP(call_async("setChatTitle", b.build()), bool, true);
}
Task<Result<bool>> Bot::set_chat_description_async(int64_t chat_id, const std::string& description) {
    JsonBuilder b;
    b.set("chat_id", chat_id).set("description", description);
    return SPEC_MAP(call_async("setChatDescription", b.build()), bool, true);
}
Task<Result<bool>> Bot::set_chat_photo_async(int64_t chat_id, Attachment photo) {
    return SPEC_MAP(call_with_attachment("setChatPhoto", chat_id, "photo", photo, "", Json()), bool, true);
}
Task<Result<bool>> Bot::delete_chat_photo_async(int64_t chat_id) {
    return SPEC_MAP(call_async("deleteChatPhoto", JsonBuilder().set("chat_id", chat_id).build()), bool, true);
}

#undef SPEC_MAP

// ---------------------------------------------------------------------------
//  Message / CallbackQuery convenience (bot attached by the dispatcher)
// ---------------------------------------------------------------------------

Task<Result<Message>> Message::reply(const std::string& text, Json extra) const {
    auto bot = bot_.lock();
    if (!bot) return ready_task<Message>(Result<Message>::failure(no_bot_error<Message>()));
    // True telebot reply_to semantics: quote the original message unless
    // the caller picked a different reply target in extra.
    if (!extra.valid() || !extra.get("reply_to_message_id").valid()) {
        JsonBuilder params;
        merge_into_builder(params, extra);
        params.set("reply_to_message_id", message_id);
        extra = params.build();
    }
    return bot->send_message_async(chat_id_value(), text, std::move(extra));
}

Task<Result<Message>> Message::edit(const std::string& text, Json extra) const {
    auto bot = bot_.lock();
    if (!bot) return ready_task<Message>(Result<Message>::failure(no_bot_error<Message>()));
    return bot->edit_message_text_async(chat_id_value(), message_id, text, std::move(extra));
}

Task<Result<bool>> CallbackQuery::answer(const std::string& text, bool show_alert,
                                         const std::string& url, int cache_time) const {
    auto bot = bot_.lock();
    if (!bot) return ready_task<bool>(Result<bool>::failure(no_bot_error<bool>()));
    return bot->answer_callback_query_async(id, text, show_alert, url, cache_time);
}

// ---------------------------------------------------------------------------
//  Dispatch
// ---------------------------------------------------------------------------

bool Bot::process_update_json(const std::string& json_text) {
    Json json = Json::parse(json_text);
    if (!json.valid()) return false;
    Update update = Update::from_json(json, weak_from_this());
    dispatch(std::move(update));
    return true;
}

void Bot::process_update(Update update) { dispatch(std::move(update)); }

void Bot::dispatch(Update update) {
    HandlerKind kind = kind_of(update);
    int64_t chat = update.chat_id();
    int64_t from = update.from_id();
    std::string key = std::to_string(chat) + ":" + std::to_string(from);
    // Copy the tables under their locks so registration can never race a
    // dispatch on a worker thread.
    std::vector<HandlerEntry> entries = handlers();
    std::vector<Middleware> middlewares;
    {
        std::lock_guard<std::mutex> lock(middlewares_mutex_);
        middlewares = middlewares_;
    }
    FsmStorage* storage = storage_.get();
    pool_->submit("chat:" + std::to_string(chat), [this, entries, middlewares, storage, key, kind, update]() mutable {
        HandlerContext ctx;
        ctx.bot_ptr_ = this;
        ctx.update_ptr_ = &update;
        ctx.storage_ = storage;
        ctx.key_ = key;
        if (storage) {
            auto current = storage->get(key);
            if (current) ctx.state_ = *current;
        }

        const HandlerEntry* chosen = nullptr;
        // Pass 1: handlers that explicitly require the current FSM state.
        // Pass 2: stateless handlers. Registration order inside each pass.
        for (int pass = 0; pass < 2 && !chosen; ++pass) {
            for (const auto& entry : entries) {
                if (entry.kind != kind) continue;
                const bool state_handler = !entry.state.empty();
                if (pass == 0 && !(state_handler && entry.state == ctx.state_)) continue;
                if (pass == 1 && state_handler) continue;
                if (!entry.filter.matches(update, ctx)) continue;
                chosen = &entry;
                break;
            }
        }
        if (!chosen || !chosen->handler) return;

        std::function<void(std::size_t)> run = [&](std::size_t index) {
            if (index >= middlewares.size()) {
                chosen->handler(*this, update, ctx);
                return;
            }
            middlewares[index](ctx, [&] { run(index + 1); });
        };
        try {
            run(0);
        } catch (const std::exception& e) {
            Error error;
            error.description = std::string("handler exception: ") + e.what();
            report_error(error);
        } catch (...) {
            Error error;
            error.description = "handler exception: unknown";
            report_error(error);
        }
    });
}

// ---------------------------------------------------------------------------
//  Polling
// ---------------------------------------------------------------------------

bool Bot::start_polling() {
    if (polling_) return false;
    stopping_ = false;
    polling_ = true;
    http_.start();
    poll_thread_ = std::thread([this] { poll_loop(); });
    return true;
}

void Bot::stop_polling() {
    const bool was = polling_.exchange(false);
    if (!was && poll_thread_.joinable()) { /* join below anyway */ }
    if (poll_thread_.joinable() &&
        poll_thread_.get_id() != std::this_thread::get_id())
        poll_thread_.join();
}

void Bot::polling() {
    if (!start_polling()) return;
    while (polling_) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stop_polling();
}

void Bot::poll_loop() {
    int backoff_ms = 1000;
    while (polling_ && !stopping_) {
        JsonBuilder b;
        b.set("offset", offset_);
        b.set("timeout", options_.poll_timeout);
        if (!options_.allowed_updates.empty()) {
            JsonBuilder arr = JsonBuilder::array();
            for (const auto& a : options_.allowed_updates) arr.push(a);
            b.set("allowed_updates", arr.build());
        }
        Json params = b.build();

        detail::HttpRequest request;
        request.url = options_.base_url + "/bot" + options_.token + "/getUpdates";
        request.body = params.dump();
        request.proxy = options_.proxy;
        request.max_retries = options_.max_retries;
        request.timeout_sec = options_.poll_timeout + 20;
        request.not_before = reserve_slot("");

        auto future = http_.submit(std::move(request));
        Result<detail::HttpResponse> http_result;
        try { http_result = future.get(); }
        catch (...) { break; }
        if (stopping_ || !polling_) break;
        if (!http_result.ok) {
            report_error(http_result.error);
            std::this_thread::sleep_for(std::chrono::milliseconds(backoff_ms));
            backoff_ms = std::min(backoff_ms * 2, 30000);
            continue;
        }
        Result<Json> parsed = parse_api_envelope(http_result.value.body, http_result.value.status);
        if (!parsed.ok) {
            report_error(parsed.error);
            int delay = parsed.error.code == 409 ? 5000 : backoff_ms;
            if (parsed.error.retry_after > 0) delay = parsed.error.retry_after * 1000;
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            backoff_ms = std::min(backoff_ms * 2, 30000);
            continue;
        }
        backoff_ms = 1000;
        parsed.value.for_each_array([&](const Json& item) {
            Update update = Update::from_json(item, weak_from_this());
            offset_ = update.update_id + 1;
            dispatch(std::move(update));
        });
    }
    polling_ = false;
}

// ---------------------------------------------------------------------------
//  Webhook (portable sockets: Winsock on Windows, POSIX elsewhere)
// ---------------------------------------------------------------------------

namespace {

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle invalid_socket_value = INVALID_SOCKET;
#else
using SocketHandle = int;
constexpr SocketHandle invalid_socket_value = -1;
#endif

void socket_close(SocketHandle s) {
#ifdef _WIN32
    closesocket(s);
#else
    ::shutdown(s, SHUT_RDWR);
    ::close(s);
#endif
}

std::string header_value(const std::string& headers, const std::string& name) {
    std::string haystack = lower(headers);
    std::string needle = lower(name) + ":";
    std::size_t pos = haystack.find(needle);
    if (pos == std::string::npos) return "";
    std::size_t begin = pos + needle.size();
    std::size_t end = headers.find("\r\n", begin);
    if (end == std::string::npos) end = headers.size();
    return trim(headers.substr(begin, end - begin));
}

} // namespace

void Bot::set_webhook_endpoint(std::string host, int port, std::string path, std::string secret) {
    options_.webhook_host = std::move(host);
    options_.webhook_port = port;
    options_.webhook_path = std::move(path);
    options_.webhook_secret = std::move(secret);
}

bool Bot::start_webhook() {
    if (webhook_) return false;
    stopping_ = false;
    webhook_ = true;
    http_.start();
    webhook_thread_ = std::thread([this] { webhook_loop(); });
    return true;
}

void Bot::stop_webhook() {
    webhook_ = false;
    if (listen_socket_ >= 0) {
        socket_close(static_cast<SocketHandle>(listen_socket_));
        listen_socket_ = -1;
    }
    if (webhook_thread_.joinable() &&
        webhook_thread_.get_id() != std::this_thread::get_id())
        webhook_thread_.join();
}

void Bot::webhook_loop() {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    SocketHandle listener = invalid_socket_value;
    {
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_flags = AI_PASSIVE;
        addrinfo* result = nullptr;
        std::string port = std::to_string(options_.webhook_port);
        if (getaddrinfo(options_.webhook_host.c_str(), port.c_str(), &hints, &result) != 0 || !result) {
            Error e; e.description = "webhook: getaddrinfo failed for " + options_.webhook_host;
            report_error(e);
            webhook_ = false;
            return;
        }
        listener = static_cast<SocketHandle>(socket(result->ai_family, result->ai_socktype, result->ai_protocol));
        if (listener != invalid_socket_value) {
            int reuse = 1;
            setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
            if (bind(listener, result->ai_addr, (int)result->ai_addrlen) != 0 || listen(listener, 16) != 0) {
                socket_close(listener);
                listener = invalid_socket_value;
            }
        }
        freeaddrinfo(result);
    }
    if (listener == invalid_socket_value) {
        Error e; e.description = "webhook: cannot listen on " + options_.webhook_host + ":" + std::to_string(options_.webhook_port);
        report_error(e);
        webhook_ = false;
        return;
    }
    listen_socket_ = static_cast<intptr_t>(listener);
    log("SpecGram webhook listening on " + options_.webhook_host + ":" +
        std::to_string(options_.webhook_port) + options_.webhook_path);

    while (webhook_ && !stopping_) {
        sockaddr_storage peer{};
        socklen_t peer_len = sizeof(peer);
        SocketHandle client = accept(listener, reinterpret_cast<sockaddr*>(&peer), &peer_len);
        if (client == invalid_socket_value) break;
        handle_webhook_connection(static_cast<intptr_t>(client));
        socket_close(client);
    }
    listen_socket_ = -1;
    webhook_ = false;
#ifdef _WIN32
    WSACleanup();
#endif
}

bool Bot::handle_webhook_connection(intptr_t client_socket) {
    SocketHandle client = static_cast<SocketHandle>(client_socket);
    // A stalled client must never block the single webhook thread forever.
#ifdef _WIN32
    DWORD recv_timeout_ms = 3000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&recv_timeout_ms), sizeof(recv_timeout_ms));
#else
    struct timeval recv_timeout{3, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &recv_timeout, sizeof(recv_timeout));
#endif
    auto respond = [&](int code, const char* text) {
        std::string response = "HTTP/1.1 " + std::to_string(code) + " " + text +
            "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send(client, response.c_str(), (int)response.size(), 0);
    };

    std::string data;
    char buffer[4096];
    std::size_t header_end = std::string::npos;
    long content_length = -1;   // -1 = no valid/known Content-Length
    while (data.size() < 65536) {
        int received = static_cast<int>(recv(client, buffer, sizeof(buffer), 0));
        if (received <= 0) break;
        data.append(buffer, (std::size_t)received);
        header_end = data.find("\r\n\r\n");
        if (header_end != std::string::npos) {
            std::string headers = data.substr(0, header_end);
            std::string length_text = header_value(headers, "Content-Length");
            if (!length_text.empty()) {
                char* end = nullptr;
                long parsed = std::strtol(length_text.c_str(), &end, 10);
                if (!end || *end != '\0' || parsed < 0 || parsed > 65536) {
                    respond(400, "Bad Request");
                    return false;
                }
                content_length = parsed;
            }
            std::size_t have = data.size() - (header_end + 4);
            if (content_length >= 0 && (long)have >= content_length) break;
        }
    }
    if (header_end == std::string::npos) { respond(400, "Bad Request"); return false; }
    if (content_length >= 0 && data.size() - (header_end + 4) < (std::size_t)content_length) {
        respond(400, "Bad Request");
        return false;
    }

    std::string headers = data.substr(0, header_end);
    std::string first_line = headers.substr(0, headers.find("\r\n"));
    std::istringstream line_stream(first_line);
    std::string method, path;
    line_stream >> method >> path;
    std::size_t query = path.find('?');
    if (query != std::string::npos) path = path.substr(0, query);
    if (method != "POST" || path != options_.webhook_path) { respond(404, "Not Found"); return false; }
    if (!options_.webhook_secret.empty()) {
        std::string secret = header_value(headers, "X-Telegram-Bot-Api-Secret-Token");
        if (secret != options_.webhook_secret) { respond(403, "Forbidden"); return false; }
    }
    std::string body = content_length >= 0
        ? data.substr(header_end + 4, (std::size_t)content_length)
        : data.substr(header_end + 4);
    respond(200, "OK");
    process_update_json(body);
    return true;
}

void Bot::wait() {
    while (is_running()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void Bot::wait_idle() {
    if (pool_) pool_->drain();
}

void Bot::stop() {
    stopping_ = true;
    // Wake the poll loop first (its pending future completes with an error),
    // then join the threads. Reversing this order would deadlock.
    http_.stop();
    stop_polling();
    stop_webhook();
}

} // namespace specgram
