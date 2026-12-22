// =============================================================================
//  SpecGram - async Telegram Bot API library for Spectra3D Script (.sps)
// =============================================================================
//
//  A C++17 library in the spirit of pyTelegramBotAPI (telebot), rebuilt for
//  high load: curl_multi transport, a worker pool with per-chat ordering,
//  automatic 429 retry and rate limiting. All JSON goes through yyjson
//  (third_party/yyjson). No exceptions cross the API: every call returns a
//  Result<T>, async calls return a Task<T> (a copyable std::shared_future).
//
//      specgram::Bot bot("123456:ABC...");          // or TELEGRAM_BOT_TOKEN env
//      bot.on_command("start", [](specgram::Bot& b, specgram::Message& m) {
//          b.send_message_async(m.chat->id, "Hello!").then([](auto& r) {
//              if (!r) fprintf(stderr, "%s\n", r.error.to_string().c_str());
//          });
//      });
//      bot.polling();   // blocks, call from the main thread
//
//  The SPScript binding (specgram_sps.hpp) exposes the same API to .sps
//  scripts with telebot dot syntax:
//      var bot = SpecGram(token)
//      bot.message.handler(["start"], def(message) { message.reply("Hello!") })
//      bot.polling.start()
//
// =============================================================================
#ifndef SPECG_RAM_HPP
#define SPECG_RAM_HPP

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

struct yyjson_doc;
struct yyjson_val;

namespace specgram {

// ---------------------------------------------------------------------------
//  Errors and results (no exceptions across the API)
// ---------------------------------------------------------------------------

struct Error {
    int         code = 0;          // Telegram error_code, 0 = transport/local
    int         http_status = 0;
    int         retry_after = 0;   // seconds, from parameters.retry_after
    bool        network = false;   // no answer from Telegram at all
    std::string description;

    bool empty() const { return code == 0 && description.empty() && !network; }
    std::string to_string() const;
};

template <typename T>
struct Result {
    bool   ok = false;
    T      value{};
    Error  error;

    explicit operator bool() const { return ok; }
    static Result success(T v) { Result r; r.ok = true; r.value = std::move(v); return r; }
    static Result failure(Error e) { Result r; r.error = std::move(e); return r; }
    T value_or(T fallback) const { return ok ? value : std::move(fallback); }
};

// A copyable future. Async Bot API calls return Task<Result<T>> from typed
// wrappers and Task<Result<Json>> from call_async(); the payload is a Result.
template <typename T>
class Task {
public:
    Task() = default;
    Task(std::shared_future<T> future,
         std::function<void(std::function<void()>)> poster)
        : future_(std::move(future)), poster_(std::move(poster)) {}

    bool valid() const { return future_.valid(); }
    bool done() const {
        return future_.valid() &&
               future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    // Blocks until the call finishes. This is the sync twin of every async API.
    // An empty/invalid task yields a default value instead of throwing through
    // the API (the library promises no exceptions cross the boundary).
    T get() const { return future_.valid() ? future_.get() : T{}; }
    T wait() const { return get(); }

    // Runs fn on the bot worker pool once the result is ready.
    template <typename Fn>
    void then(Fn&& fn) const {
        auto fut = future_;
        auto job = [fut, fn = std::forward<Fn>(fn)]() mutable { fn(fut.get()); };
        if (poster_) poster_(std::move(job));
        else std::thread(std::move(job)).detach();
    }

private:
    std::shared_future<T>                          future_;
    std::function<void(std::function<void()>)>     poster_;
};

// ---------------------------------------------------------------------------
//  JSON over yyjson
// ---------------------------------------------------------------------------

// An immutable parsed JSON value. Owns its yyjson document (shared between
// copies and children), so Message/Update objects can keep raw access cheap.
class Json {
public:
    Json() = default;

    static Json parse(const std::string& text);
    static Json parse(const char* text) { return parse(std::string(text ? text : "")); }
    static Json from_document(std::shared_ptr<yyjson_doc> doc, yyjson_val* value);

    bool valid() const { return value_ != nullptr; }
    explicit operator bool() const { return valid(); }
    bool is_object() const;
    bool is_array() const;
    bool is_string() const;
    bool is_number() const;
    bool is_bool() const;
    bool is_null() const { return !valid() || is_null_value(); }

    Json get(const char* key) const;
    Json operator[](const char* key) const { return get(key); }
    Json at(std::size_t index) const;
    bool has(const char* key) const { return get(key).valid(); }
    std::size_t size() const;

    std::string as_string(const std::string& fallback = "") const;
    int64_t     as_int(int64_t fallback = 0) const;
    double      as_double(double fallback = 0.0) const;
    bool        as_bool(bool fallback = false) const;

    std::string dump() const;
    std::string dump_pretty() const;

    yyjson_val* handle() const { return value_; }
    yyjson_doc* document() const { return doc_.get(); }

    template <typename Fn>
    void for_each_object(Fn&& fn) const;   // fn(std::string key, Json value)
    template <typename Fn>
    void for_each_array(Fn&& fn) const;    // fn(Json value)

private:
    bool is_null_value() const;
    void for_each_object_impl(const std::function<void(const std::string&, const Json&)>& fn) const;
    void for_each_array_impl(const std::function<void(const Json&)>& fn) const;
    std::shared_ptr<yyjson_doc> doc_;
    yyjson_val*                 value_ = nullptr;
};

// Fluent builder for request parameters. Every fragment is produced by
// yyjson itself; build() re-parses the assembled text with yyjson, so a
// broken fragment can never reach the wire.
class JsonBuilder {
public:
    JsonBuilder() = default;
    static JsonBuilder array() { JsonBuilder b; b.array_ = true; b.items_.push_back(""); return b; }

    JsonBuilder& set(const std::string& key, const std::string& value);
    JsonBuilder& set(const std::string& key, const char* value);
    JsonBuilder& set(const std::string& key, int64_t value);
    JsonBuilder& set(const std::string& key, int value) { return set(key, (int64_t)value); }
    JsonBuilder& set(const std::string& key, double value);
    JsonBuilder& set(const std::string& key, bool value);
    JsonBuilder& set(const std::string& key, const Json& value);
    JsonBuilder& set_null(const std::string& key);

    JsonBuilder& push(const std::string& value);
    JsonBuilder& push(int64_t value);
    JsonBuilder& push(bool value);
    JsonBuilder& push(const Json& value);

    Json        build() const;
    std::string str() const;

private:
    JsonBuilder& put(const std::string& key, std::string fragment);
    bool                     array_ = false;
    std::vector<std::pair<std::string, std::string>> entries_;
    std::vector<std::string> items_;
};

// Parses a Telegram {"ok":..., "result":...} envelope. Used by the client
// and exposed for tests/embedding.
Result<Json> parse_api_envelope(const std::string& body, long http_status);

// ---------------------------------------------------------------------------
//  Typed objects (fields + raw JSON)
// ---------------------------------------------------------------------------

struct User {
    int64_t     id = 0;
    bool        is_bot = false;
    std::string first_name;
    std::string last_name;
    std::string username;
    std::string language_code;
    bool        is_premium = false;
    Json        raw;
    static User from_json(const Json& json);
};

struct Chat {
    int64_t     id = 0;
    std::string type;          // private | group | supergroup | channel
    std::string title;
    std::string username;
    std::string first_name;
    std::string last_name;
    bool        is_forum = false;
    Json        raw;
    static Chat from_json(const Json& json);
};

struct MessageEntity {
    std::string type;
    int         offset = 0;
    int         length = 0;
    std::string url;
    std::string language;
    std::string custom_emoji_id;
    Json        raw;
    static MessageEntity from_json(const Json& json);
};

struct PhotoSize {
    std::string file_id;
    std::string file_unique_id;
    int         width = 0;
    int         height = 0;
    int64_t     file_size = 0;
    Json        raw;
    static PhotoSize from_json(const Json& json);
};

struct FileObject {
    std::string file_id;
    std::string file_unique_id;
    int64_t     file_size = 0;
    std::string file_path;
    Json        raw;
    static FileObject from_json(const Json& json);
};

struct Document {
    std::string file_id;
    std::string file_unique_id;
    std::string file_name;
    std::string mime_type;
    int64_t     file_size = 0;
    Json        raw;
    static Document from_json(const Json& json);
};

struct Audio {
    std::string file_id;
    std::string file_unique_id;
    int         duration = 0;
    std::string title;
    std::string performer;
    std::string file_name;
    std::string mime_type;
    int64_t     file_size = 0;
    Json        raw;
    static Audio from_json(const Json& json);
};

struct Video {
    std::string file_id;
    std::string file_unique_id;
    int         width = 0;
    int         height = 0;
    int         duration = 0;
    std::string file_name;
    std::string mime_type;
    int64_t     file_size = 0;
    Json        raw;
    static Video from_json(const Json& json);
};

struct Voice {
    std::string file_id;
    std::string file_unique_id;
    int         duration = 0;
    std::string mime_type;
    int64_t     file_size = 0;
    Json        raw;
    static Voice from_json(const Json& json);
};

struct Animation {
    std::string file_id;
    std::string file_unique_id;
    int         width = 0;
    int         height = 0;
    int         duration = 0;
    std::string file_name;
    std::string mime_type;
    int64_t     file_size = 0;
    Json        raw;
    static Animation from_json(const Json& json);
};

struct Sticker {
    std::string file_id;
    std::string file_unique_id;
    int         width = 0;
    int         height = 0;
    bool        is_animated = false;
    bool        is_video = false;
    std::string emoji;
    Json        raw;
    static Sticker from_json(const Json& json);
};

struct Location {
    double latitude = 0.0;
    double longitude = 0.0;
    Json   raw;
    static Location from_json(const Json& json);
};

struct Contact {
    std::string phone_number;
    std::string first_name;
    std::string last_name;
    int64_t     user_id = 0;
    Json        raw;
    static Contact from_json(const Json& json);
};

struct PollOption {
    std::string text;
    int         voter_count = 0;
};

struct Poll {
    std::string              id;
    std::string              question;
    std::vector<PollOption>  options;
    bool                     is_closed = false;
    bool                     is_anonymous = false;
    std::string              type;
    bool                     allows_multiple_answers = false;
    int                      correct_option_id = -1;
    Json                     raw;
    static Poll from_json(const Json& json);
};

struct ChatMember {
    std::string status;   // creator | administrator | member | restricted | left | kicked
    std::optional<User> user;
    int64_t             until_date = 0;
    Json                raw;
    static ChatMember from_json(const Json& json);
};

class Bot;

struct Message {
    int64_t                          message_id = 0;
    std::optional<User>              from;
    std::optional<Chat>              chat;
    int64_t                          date = 0;
    std::string                      text;
    std::string                      caption;
    std::vector<MessageEntity>       entities;
    std::optional<PhotoSize>         photo;      // largest size
    std::optional<Document>          document;
    std::optional<Audio>             audio;
    std::optional<Video>             video;
    std::optional<Voice>             voice;
    std::optional<Animation>         animation;
    std::optional<Sticker>           sticker;
    std::optional<Location>          location;
    std::optional<Contact>           contact;
    std::optional<Poll>              poll;
    std::shared_ptr<Message>         reply_to_message;
    Json                             raw;
    std::weak_ptr<Bot>               bot_;       // set by the dispatcher

    static Message from_json(const Json& json, std::weak_ptr<Bot> bot = {});

    int64_t chat_id_value() const { return chat ? chat->id : 0; }
    int64_t from_id_value() const { return from ? from->id : 0; }

    // "/start hello world" -> "start"; "" for non-commands.
    std::string command_name() const;
    std::vector<std::string> command_args() const;
    bool is_command(const std::string& name) const { return command_name() == name; }

    // telebot-style convenience: needs the bot that dispatched the message.
    Task<Result<Message>> reply(const std::string& text, Json extra = Json()) const;
    Task<Result<Message>> edit(const std::string& text, Json extra = Json()) const;
};

struct CallbackQuery {
    std::string           id;
    std::optional<User>   from;
    std::optional<Message> message;
    std::string           chat_instance;
    std::string           data;
    std::string           game_short_name;
    Json                  raw;
    std::weak_ptr<Bot>    bot_;
    static CallbackQuery from_json(const Json& json, std::weak_ptr<Bot> bot = {});
    Task<Result<bool>> answer(const std::string& text = "",
                              bool show_alert = false,
                              const std::string& url = "",
                              int cache_time = 0) const;
};

struct InlineQuery {
    std::string        id;
    std::optional<User> from;
    std::string        query;
    std::string        offset;
    std::string        chat_type;
    Json               raw;
    static InlineQuery from_json(const Json& json);
};

struct ChosenInlineResult {
    std::string        result_id;
    std::optional<User> from;
    std::string        query;
    Json               raw;
    static ChosenInlineResult from_json(const Json& json);
};

struct ShippingQuery {
    std::string         id;
    std::optional<User> from;
    Json                raw;
    static ShippingQuery from_json(const Json& json);
};

struct PreCheckoutQuery {
    std::string         id;
    std::optional<User> from;
    std::string         invoice_payload;
    Json                raw;
    static PreCheckoutQuery from_json(const Json& json);
};

struct PollAnswer {
    std::string        poll_id;
    std::optional<User> user;
    std::vector<int>   option_ids;
    Json               raw;
    static PollAnswer from_json(const Json& json);
};

struct ChatMemberUpdated {
    std::optional<Chat> chat;
    std::optional<User> from;
    int64_t             date = 0;
    std::string         old_status;
    std::string         new_status;
    Json                raw;
    static ChatMemberUpdated from_json(const Json& json);
};

struct Update {
    int64_t                        update_id = 0;
    std::optional<Message>         message;
    std::optional<Message>         edited_message;
    std::optional<Message>         channel_post;
    std::optional<Message>         edited_channel_post;
    std::optional<CallbackQuery>   callback_query;
    std::optional<InlineQuery>     inline_query;
    std::optional<ChosenInlineResult> chosen_inline_result;
    std::optional<ShippingQuery>   shipping_query;
    std::optional<PreCheckoutQuery> pre_checkout_query;
    std::optional<Poll>            poll;
    std::optional<PollAnswer>      poll_answer;
    std::optional<ChatMemberUpdated> chat_member;
    std::optional<ChatMemberUpdated> my_chat_member;
    Json                           raw;

    static Update from_json(const Json& json, std::weak_ptr<Bot> bot = {});
    int64_t chat_id() const;
    int64_t from_id() const;
    std::string kind() const;   // "message", "callback_query", ...
};

// ---------------------------------------------------------------------------
//  Uploads and keyboards
// ---------------------------------------------------------------------------

struct Attachment {
    enum class Kind { FileId, Path, Bytes, Url };
    Kind        kind = Kind::FileId;
    std::string value;      // file_id, path or url
    std::string bytes;      // binary payload for Kind::Bytes
    std::string filename;   // multipart file name (Bytes / Path base name)

    static Attachment file_id(std::string id) { Attachment a; a.kind = Kind::FileId; a.value = std::move(id); return a; }
    static Attachment path(std::string p) { Attachment a; a.kind = Kind::Path; a.value = std::move(p); return a; }
    static Attachment from_bytes(std::string data, std::string name) {
        Attachment a; a.kind = Kind::Bytes; a.bytes = std::move(data); a.filename = std::move(name); return a;
    }
    static Attachment url(std::string u) { Attachment a; a.kind = Kind::Url; a.value = std::move(u); return a; }
    bool needs_upload() const { return kind == Kind::Path || kind == Kind::Bytes; }
};

struct InlineKeyboardButton {
    std::string text;
    std::string callback_data;
    std::string url;
    std::string web_app_url;
    bool        pay = false;
    Json to_json() const;
    static InlineKeyboardButton callback(std::string text_, std::string data) {
        InlineKeyboardButton b; b.text = std::move(text_); b.callback_data = std::move(data); return b;
    }
    static InlineKeyboardButton link(std::string text_, std::string url_) {
        InlineKeyboardButton b; b.text = std::move(text_); b.url = std::move(url_); return b;
    }
};

struct InlineKeyboardMarkup {
    std::vector<std::vector<InlineKeyboardButton>> rows;
    InlineKeyboardMarkup& add(InlineKeyboardButton button) { rows.push_back({std::move(button)}); return *this; }
    InlineKeyboardMarkup& row(std::vector<InlineKeyboardButton> buttons) { rows.push_back(std::move(buttons)); return *this; }
    Json to_json() const;
};

struct KeyboardButton {
    std::string text;
    bool        request_contact = false;
    bool        request_location = false;
    Json to_json() const;
};

struct ReplyKeyboardMarkup {
    std::vector<std::vector<KeyboardButton>> rows;
    bool        resize_keyboard = false;
    bool        one_time_keyboard = false;
    std::string input_field_placeholder;
    ReplyKeyboardMarkup& add(std::string text) { rows.push_back({KeyboardButton{std::move(text)}}); return *this; }
    ReplyKeyboardMarkup& row(std::vector<KeyboardButton> buttons) { rows.push_back(std::move(buttons)); return *this; }
    Json to_json() const;
};

struct ReplyKeyboardRemove {
    bool selective = false;
    Json to_json() const;
};

struct ForceReply {
    bool        selective = false;
    std::string input_field_placeholder;
    Json to_json() const;
};

// ---------------------------------------------------------------------------
//  Filters, FSM, handler context
// ---------------------------------------------------------------------------

class FsmStorage {
public:
    virtual ~FsmStorage() = default;
    virtual std::optional<std::string> get(const std::string& key) const = 0;
    virtual void set(const std::string& key, std::string state) = 0;
    virtual void clear(const std::string& key) = 0;
};

class MemoryFsmStorage : public FsmStorage {
public:
    std::optional<std::string> get(const std::string& key) const override;
    void set(const std::string& key, std::string state) override;
    void clear(const std::string& key) override;
private:
    mutable std::mutex                         mutex_;
    std::unordered_map<std::string, std::string> states_;
};

class HandlerContext {
public:
    Bot&    bot();
    Update& update();
    Message* message();                    // nullptr when the update has none
    std::string state() const { return state_; }
    bool has_state() const { return !state_.empty(); }
    void set_state(std::string state);
    void clear_state();
    int64_t chat_id() const;
    int64_t from_id() const;

    Bot*       bot_ptr_ = nullptr;
    Update*    update_ptr_ = nullptr;
    FsmStorage* storage_ = nullptr;
    std::string key_;
    std::string state_;
};

struct Filter {
    std::function<bool(const Update&, const HandlerContext&)> test;
    bool matches(const Update& u, const HandlerContext& ctx) const {
        return !test || test(u, ctx);
    }
    Filter operator&(const Filter& other) const {
        auto a = test, b = other.test;
        return Filter{[a, b](const Update& u, const HandlerContext& c) {
            return (!a || a(u, c)) && (!b || b(u, c));
        }};
    }
    Filter operator|(const Filter& other) const {
        auto a = test, b = other.test;
        return Filter{[a, b](const Update& u, const HandlerContext& c) {
            return (!a || a(u, c)) || (b && b(u, c));
        }};
    }
    Filter operator~() const {
        auto a = test;
        return Filter{[a](const Update& u, const HandlerContext& c) { return !(a && a(u, c)); }};
    }
};

namespace filters {
Filter command(const std::string& name);
Filter commands(std::vector<std::string> names);
Filter text();
Filter regexp(std::string pattern);
Filter chat_type(std::string type);          // private | group | supergroup | channel
Filter content_type(std::string type);       // photo | video | document | text | sticker ...
Filter from_user(int64_t user_id);
Filter state_is(std::string state);
Filter any_message();
} // namespace filters

// ---------------------------------------------------------------------------
//  Handlers and routers
// ---------------------------------------------------------------------------

using GenericHandler  = std::function<void(Bot&, Update&, HandlerContext&)>;
using MessageHandler  = std::function<void(Bot&, Message&)>;
using CallbackHandler = std::function<void(Bot&, CallbackQuery&)>;
using Middleware      = std::function<void(HandlerContext&, std::function<void()> next)>;

enum class HandlerKind {
    Message, EditedMessage, ChannelPost, EditedChannelPost, CallbackQuery,
    InlineQuery, ChosenInlineResult, ShippingQuery, PreCheckoutQuery,
    Poll, PollAnswer, ChatMember, MyChatMember, ChatJoinRequest, Custom
};

struct HandlerEntry {
    HandlerKind    kind = HandlerKind::Message;
    Filter         filter;
    std::string    state;        // empty = any state; matched first when set
    GenericHandler handler;
};

class HandlerHost {
public:
    virtual ~HandlerHost() = default;

    HandlerHost& on_message(Filter filter, GenericHandler handler);
    HandlerHost& on_message(Filter filter, MessageHandler handler);
    HandlerHost& on_message(MessageHandler handler);
    HandlerHost& on_message(GenericHandler handler);
    HandlerHost& on_command(const std::string& name, MessageHandler handler);
    HandlerHost& on_command(const std::string& name, GenericHandler handler);
    HandlerHost& on_command(std::vector<std::string> names, MessageHandler handler);

    HandlerHost& on_edited_message(MessageHandler handler);
    HandlerHost& on_channel_post(MessageHandler handler);
    HandlerHost& on_edited_channel_post(MessageHandler handler);
    HandlerHost& on_callback_query(CallbackHandler handler);
    HandlerHost& on_callback_query(Filter filter, CallbackHandler handler);
    HandlerHost& on_inline_query(std::function<void(Bot&, InlineQuery&)> handler);
    HandlerHost& on_chosen_inline_result(std::function<void(Bot&, ChosenInlineResult&)> handler);
    HandlerHost& on_shipping_query(std::function<void(Bot&, ShippingQuery&)> handler);
    HandlerHost& on_pre_checkout_query(std::function<void(Bot&, PreCheckoutQuery&)> handler);
    HandlerHost& on_poll(std::function<void(Bot&, Poll&)> handler);
    HandlerHost& on_poll_answer(std::function<void(Bot&, PollAnswer&)> handler);
    HandlerHost& on_chat_member(std::function<void(Bot&, ChatMemberUpdated&)> handler);
    HandlerHost& on_my_chat_member(std::function<void(Bot&, ChatMemberUpdated&)> handler);
    HandlerHost& on_chat_join_request(GenericHandler handler);

    // telebot-spelled aliases
    HandlerHost& message_handler(Filter filter, GenericHandler handler) { return on_message(std::move(filter), std::move(handler)); }
    HandlerHost& message_handler(MessageHandler handler) { return on_message(std::move(handler)); }
    HandlerHost& callback_query_handler(CallbackHandler handler) { return on_callback_query(std::move(handler)); }
    HandlerHost& edited_message_handler(MessageHandler handler) { return on_edited_message(std::move(handler)); }
    HandlerHost& channel_post_handler(MessageHandler handler) { return on_channel_post(std::move(handler)); }
    HandlerHost& inline_query_handler(std::function<void(Bot&, InlineQuery&)> h) { return on_inline_query(std::move(h)); }

    // Register with an FSM state requirement (state handlers win over generic ones).
    HandlerHost& on_message_in_state(std::string state, MessageHandler handler);
    HandlerHost& on_message_in_state(std::string state, Filter filter, GenericHandler handler);

    // Returns a snapshot: registration may happen on a script thread while a
    // dispatch is copying the table on a worker.
    std::vector<HandlerEntry> handlers() const {
        std::lock_guard<std::mutex> lock(handlers_mutex_);
        return handlers_;
    }

protected:
    void add_handler(HandlerEntry entry) {
        std::lock_guard<std::mutex> lock(handlers_mutex_);
        handlers_.push_back(std::move(entry));
    }
    std::vector<HandlerEntry>          handlers_;
    mutable std::mutex                 handlers_mutex_;
};

class Router : public HandlerHost {
public:
    std::vector<HandlerEntry> take_handlers() {
        std::lock_guard<std::mutex> lock(handlers_mutex_);
        std::vector<HandlerEntry> out = std::move(handlers_);
        handlers_.clear();
        return out;
    }
};

// ---------------------------------------------------------------------------
//  Transport (curl_multi) and worker pool details
// ---------------------------------------------------------------------------

namespace detail {

struct UploadPart {
    std::string name;
    std::string filename;
    std::string data;          // in-memory (Bytes) or file path (is_file_path)
    bool        is_file_path = false;
};

struct HttpResponse {
    long        status = 0;
    std::string body;
    std::string transport_error;
    bool        transport_ok = false;
};

struct HttpRequest {
    std::string url;
    std::string body;                                  // JSON body (non-multipart)
    bool        multipart = false;
    std::vector<std::pair<std::string, std::string>> fields;
    std::vector<UploadPart>                          parts;
    long        timeout_sec = 60;
    std::string proxy;
    std::chrono::steady_clock::time_point not_before{};
    int         attempt = 0;
    int         max_retries = 3;
    // Called once, in the transport thread, when the request finally
    // finishes (after retries). Must be fast: no blocking, no slow work.
    std::function<void(Result<HttpResponse>)> on_done;
};

// One thread pumps every transfer through a single CURLM handle. Requests
// are futures; 429/5xx retries re-enter the queue with a due time instead
// of sleeping a worker thread.
class CurlMultiClient {
public:
    CurlMultiClient();
    ~CurlMultiClient();
    CurlMultiClient(const CurlMultiClient&) = delete;
    CurlMultiClient& operator=(const CurlMultiClient&) = delete;

    void start();
    void stop();
    std::future<Result<HttpResponse>> submit(HttpRequest request);

    // Decides whether a finished request is re-queued (429 retry_after etc.).
    std::function<bool(const HttpResponse&, HttpRequest&)> retry_decider;

    struct Job;
private:
    void loop();
    void wake();
    std::thread                         thread_;
    std::atomic<bool>                   running_{false};
    std::mutex                          mutex_;
    std::condition_variable             cv_;
    bool                                wake_flag_ = false;
    std::deque<std::shared_ptr<Job>>    queue_;
    void*                               multi_ = nullptr;   // CURLM*
    std::map<void*, std::shared_ptr<Job>> active_;
    std::vector<std::shared_ptr<Job>>   delayed_;
};

// Worker pool with a FIFO queue per chat: updates of one chat run strictly
// in order, different chats run in parallel on different workers.
class ThreadPool {
public:
    explicit ThreadPool(int workers);
    ~ThreadPool();
    void submit(std::string chat_key, std::function<void()> job);
    void post(std::function<void()> job) { submit("", std::move(job)); }
    void stop();
    // Waits until every submitted job has finished (and none is queued).
    void drain();

private:
    void worker_loop();
    void pump_key(const std::string& key);
    int                                      worker_count_ = 1;
    std::vector<std::thread>                 threads_;
    std::mutex                               mutex_;
    std::condition_variable                  cv_;
    bool                                     stopping_ = false;
    std::map<std::string, std::deque<std::function<void()>>> queues_;
    std::map<std::string, bool>              busy_;
    std::deque<std::function<void()>>        ready_;
    int64_t                                  pending_ = 0;
};

} // namespace detail

// ---------------------------------------------------------------------------
//  Bot
// ---------------------------------------------------------------------------

struct Options {
    std::string token;                 // empty -> TELEGRAM_BOT_TOKEN env
    std::string base_url = "https://api.telegram.org";
    std::string proxy;                 // curl proxy syntax, e.g. socks5://127.0.0.1:1080
    int         workers = 4;           // update handler threads
    int         poll_timeout = 30;     // getUpdates long-poll seconds
    int         max_retries = 4;       // 429 / 5xx re-queues per request
    bool        rate_limit = true;     // ~30 msg/s global, 1 msg/s per chat
    std::string webhook_host = "0.0.0.0";
    int         webhook_port = 8443;
    std::string webhook_path = "/webhook";
    std::string webhook_secret;        // X-Telegram-Bot-Api-Secret-Token value
    std::vector<std::string> allowed_updates;   // empty = all
};

class Bot : public HandlerHost, public std::enable_shared_from_this<Bot> {
public:
    explicit Bot(Options options);
    explicit Bot(std::string token);
    Bot();
    ~Bot() override;

    Bot(const Bot&) = delete;
    Bot& operator=(const Bot&) = delete;

    const std::string& token() const { return options_.token; }
    const Options& options() const { return options_; }

    void set_on_error(std::function<void(const Error&)> fn) { on_error_ = std::move(fn); }
    void set_logger(std::function<void(const std::string&)> fn) { logger_ = std::move(fn); }
    void log(const std::string& line) const { if (logger_) logger_(line); }
    void report_error(const Error& error);

    void set_fsm_storage(std::shared_ptr<FsmStorage> storage) { storage_ = std::move(storage); }
    FsmStorage& fsm_storage() { return *storage_; }

    Bot& use(Middleware middleware);
    Bot& include_router(Router&& router);
    Bot& include_router(const Router& router);

    // --- generic Bot API: 100% of methods, including the long tail ---
    Task<Result<Json>> call_async(const std::string& method, Json params = Json());
    Task<Result<Json>> call_async(const std::string& method, const JsonBuilder& params);
    Result<Json> call(const std::string& method, Json params = Json()) {
        return call_async(method, std::move(params)).get();
    }

    // --- polling and webhook ---
    bool start_polling();
    void stop_polling();
    void polling();                    // start_polling + wait (main thread)
    bool start_webhook();
    void stop_webhook();
    void set_webhook_endpoint(std::string host, int port, std::string path, std::string secret = "");
    void wait();
    // Waits until all dispatched updates and callbacks have finished.
    // Call before releasing resources the handlers might touch (e.g. the
    // SPS context in the binding, or a runner shutting down).
    void wait_idle();
    void stop();
    bool is_running() const { return polling_ || webhook_; }
    bool is_polling() const { return polling_; }
    bool is_webhook() const { return webhook_; }

    // Feed one update (JSON text) through filters/middleware/handlers.
    // Used by polling, webhook, tests and embeddings.
    bool process_update_json(const std::string& json_text);
    void process_update(Update update);

    // --- typed API: async (Task) + sync (blocking) twins ---
    Task<Result<User>>   get_me_async();
    Result<User>         get_me() { return get_me_async().get(); }

    Task<Result<Message>> send_message_async(int64_t chat_id, const std::string& text, Json extra = Json());
    Task<Result<Message>> send_message_async(const std::string& chat_id, const std::string& text, Json extra = Json());
    Result<Message> send_message(int64_t chat_id, const std::string& text, Json extra = Json()) {
        return send_message_async(chat_id, text, std::move(extra)).get();
    }
    Result<Message> send_message(const std::string& chat_id, const std::string& text, Json extra = Json()) {
        return send_message_async(chat_id, text, std::move(extra)).get();
    }

    Task<Result<Message>> send_photo_async(int64_t chat_id, Attachment photo, const std::string& caption = "", Json extra = Json());
    Result<Message> send_photo(int64_t chat_id, Attachment photo, const std::string& caption = "", Json extra = Json()) {
        return send_photo_async(chat_id, std::move(photo), caption, std::move(extra)).get();
    }
    Task<Result<Message>> send_document_async(int64_t chat_id, Attachment document, const std::string& caption = "", Json extra = Json());
    Result<Message> send_document(int64_t chat_id, Attachment document, const std::string& caption = "", Json extra = Json()) {
        return send_document_async(chat_id, std::move(document), caption, std::move(extra)).get();
    }
    Task<Result<Message>> send_audio_async(int64_t chat_id, Attachment audio, Json extra = Json());
    Task<Result<Message>> send_video_async(int64_t chat_id, Attachment video, Json extra = Json());
    Task<Result<Message>> send_voice_async(int64_t chat_id, Attachment voice, Json extra = Json());
    Task<Result<Message>> send_animation_async(int64_t chat_id, Attachment animation, Json extra = Json());
    Task<Result<Message>> send_sticker_async(int64_t chat_id, Attachment sticker, Json extra = Json());
    Task<Result<Message>> send_location_async(int64_t chat_id, double latitude, double longitude, Json extra = Json());
    Task<Result<Message>> send_poll_async(int64_t chat_id, const std::string& question,
                                          std::vector<std::string> options, Json extra = Json());
    Task<Result<Message>> send_dice_async(int64_t chat_id, Json extra = Json());
    Task<Result<bool>>    send_chat_action_async(int64_t chat_id, const std::string& action = "typing", Json extra = Json());

    Task<Result<Message>> edit_message_text_async(int64_t chat_id, int64_t message_id,
                                                  const std::string& text, Json extra = Json());
    Result<Message> edit_message_text(int64_t chat_id, int64_t message_id, const std::string& text, Json extra = Json()) {
        return edit_message_text_async(chat_id, message_id, text, std::move(extra)).get();
    }
    Task<Result<Message>> edit_message_caption_async(int64_t chat_id, int64_t message_id,
                                                     const std::string& caption, Json extra = Json());
    Task<Result<Message>> edit_message_media_async(int64_t chat_id, int64_t message_id, Json media, Json extra = Json());
    Task<Result<Message>> edit_message_reply_markup_async(int64_t chat_id, int64_t message_id, Json reply_markup, Json extra = Json());
    Task<Result<bool>>    delete_message_async(int64_t chat_id, int64_t message_id);
    Task<Result<bool>>    delete_messages_async(int64_t chat_id, const std::vector<int64_t>& message_ids);
    Result<bool> delete_message(int64_t chat_id, int64_t message_id) {
        return delete_message_async(chat_id, message_id).get();
    }
    Task<Result<Message>> forward_message_async(int64_t to_chat_id, int64_t from_chat_id, int64_t message_id, Json extra = Json());
    Task<Result<Message>> copy_message_async(int64_t to_chat_id, int64_t from_chat_id, int64_t message_id, Json extra = Json());
    Task<Result<bool>>    pin_chat_message_async(int64_t chat_id, int64_t message_id, Json extra = Json());
    Task<Result<bool>>    unpin_chat_message_async(int64_t chat_id, Json extra = Json());

    Task<Result<bool>> answer_callback_query_async(const std::string& callback_query_id,
                                                   const std::string& text = "", bool show_alert = false,
                                                   const std::string& url = "", int cache_time = 0);
    Task<Result<bool>> answer_inline_query_async(const std::string& inline_query_id,
                                                 std::vector<Json> results, Json extra = Json());

    Task<Result<FileObject>> get_file_async(const std::string& file_id);
    Result<FileObject> get_file(const std::string& file_id) { return get_file_async(file_id).get(); }
    Task<Result<std::string>> download_file_async(const std::string& file_id);
    Task<Result<bool>>        download_file_to_async(const std::string& file_id, const std::string& path);
    Result<std::string> download_file(const std::string& file_id) { return download_file_async(file_id).get(); }

    Task<Result<std::vector<Update>>> get_updates_async(int64_t offset = 0, int timeout = 0,
                                                        std::vector<std::string> allowed_updates = {});
    Task<Result<bool>> set_webhook_async(const std::string& url, const std::string& secret_token = "", Json extra = Json());
    Task<Result<bool>> delete_webhook_async(bool drop_pending_updates = false);
    Task<Result<Json>> get_webhook_info_async();
    Result<Json> set_webhook(const std::string& url, const std::string& secret_token = "", Json extra = Json()) {
        auto r = set_webhook_async(url, secret_token, std::move(extra)).get();
        return r ? Result<Json>::success(Json::parse("{}")) : Result<Json>::failure(r.error);
    }

    Task<Result<bool>>  leave_chat_async(int64_t chat_id);
    Task<Result<bool>>  ban_chat_member_async(int64_t chat_id, int64_t user_id, Json extra = Json());
    Task<Result<bool>>  unban_chat_member_async(int64_t chat_id, int64_t user_id, Json extra = Json());
    Task<Result<bool>>  restrict_chat_member_async(int64_t chat_id, int64_t user_id, Json permissions, Json extra = Json());
    Task<Result<bool>>  promote_chat_member_async(int64_t chat_id, int64_t user_id, Json privileges);
    Task<Result<Chat>>  get_chat_async(int64_t chat_id);
    Task<Result<ChatMember>> get_chat_member_async(int64_t chat_id, int64_t user_id);
    Task<Result<int64_t>> get_chat_members_count_async(int64_t chat_id);
    Task<Result<std::vector<ChatMember>>> get_chat_administrators_async(int64_t chat_id);
    Task<Result<std::string>> export_chat_invite_link_async(int64_t chat_id);
    Task<Result<std::string>> create_chat_invite_link_async(int64_t chat_id, Json extra = Json());
    Task<Result<bool>>        revoke_chat_invite_link_async(int64_t chat_id, const std::string& invite_link);
    Task<Result<bool>>        set_chat_title_async(int64_t chat_id, const std::string& title);
    Task<Result<bool>>        set_chat_description_async(int64_t chat_id, const std::string& description);
    Task<Result<bool>>        set_chat_photo_async(int64_t chat_id, Attachment photo);
    Task<Result<bool>>        delete_chat_photo_async(int64_t chat_id);

    // raw GET for file downloads (also used with a Local Bot API base_url)
    Task<Result<std::string>> download_raw_async(const std::string& url);

    // Generic HTTP through the same curl_multi transport (proxy options
    // apply). Empty body = GET, otherwise a JSON POST. This is how a bot
    // talks to other APIs (Gemini, OpenAI-compatible endpoints, ...) from
    // inside a handler: call .get() for the sync twin, or .then() to stay
    // fully async.
    Task<Result<std::string>> raw_request_async(const std::string& url, const std::string& body = "");

private:
    friend struct Message;
    friend struct CallbackQuery;
    // Poster that never dereferences a destroyed Bot: falls back to a
    // detached worker when the bot is already gone.
    std::function<void(std::function<void()>)> poster() const;
    Task<Result<Json>> call_with_attachment(const std::string& method, int64_t chat_id,
                                            const std::string& field, const Attachment& attachment,
                                            const std::string& caption, Json extra);
    std::chrono::steady_clock::time_point reserve_slot(const std::string& chat_key);
    void dispatch(Update update);
    void poll_loop();
    void webhook_loop();
    bool handle_webhook_connection(intptr_t client_socket);

    Options                                      options_;
    detail::CurlMultiClient                      http_;
    std::unique_ptr<detail::ThreadPool>          pool_;
    std::shared_ptr<FsmStorage>                  storage_;
    std::vector<Middleware>                      middlewares_;
    mutable std::mutex                           middlewares_mutex_;
    std::function<void(const Error&)>            on_error_;
    std::function<void(const std::string&)>      logger_;

    std::atomic<bool>                            polling_{false};
    std::atomic<bool>                            webhook_{false};
    std::atomic<bool>                            stopping_{false};
    std::thread                                  poll_thread_;
    std::thread                                  webhook_thread_;
    intptr_t                                     listen_socket_ = -1;

    std::mutex                                   limiter_mutex_;
    std::map<std::string, std::chrono::steady_clock::time_point> chat_next_;
    std::chrono::steady_clock::time_point        global_next_{};
    int64_t                                        offset_ = 0;
};

// Built-in middleware factories.
namespace middleware {
Middleware logging();
Middleware only_from(std::vector<int64_t> user_ids);
} // namespace middleware

const char* version();

} // namespace specgram

template <typename Fn>
void specgram::Json::for_each_object(Fn&& fn) const {
    if (!valid()) return;
    // Implemented in json.cpp via a type-erased trampoline to keep yyjson
    // iterator details out of user translation units.
    for_each_object_impl([&](const std::string& key, const Json& value) { fn(key, value); });
}

template <typename Fn>
void specgram::Json::for_each_array(Fn&& fn) const {
    if (!valid()) return;
    for_each_array_impl([&](const Json& value) { fn(value); });
}

#endif /* SPECG_RAM_HPP */
