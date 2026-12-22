// SpecGram offline tests: yyjson parsing, filters, FSM, keyboards,
// envelope handling and per-chat dispatcher ordering. No network needed.
#include "specgram.hpp"

#ifdef SPECG_RAM_HAS_SPS
#  include "specgram_sps.hpp"
#  include "specgram_sps_host.h"
#  include "sps/sps.h"
#endif

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failures;                                               \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

using namespace specgram;

static const char* kSampleMessage = R"JSON({
  "message_id": 42,
  "from": {"id": 100, "is_bot": false, "first_name": "Ostap", "username": "ostap"},
  "chat": {"id": 100, "first_name": "Ostap", "type": "private"},
  "date": 1700000000,
  "text": "/start hello world",
  "entities": [{"offset": 0, "length": 6, "type": "bot_command"}]
})JSON";

static const char* kPhotoMessage = R"JSON({
  "message_id": 43,
  "from": {"id": 100, "is_bot": false, "first_name": "Ostap"},
  "chat": {"id": 100, "type": "private"},
  "date": 1700000001,
  "photo": [
    {"file_id": "small", "file_unique_id": "u1", "width": 90, "height": 90, "file_size": 100},
    {"file_id": "big", "file_unique_id": "u2", "width": 800, "height": 800, "file_size": 900}
  ]
})JSON";

static Update make_update(const char* message_json, int64_t update_id) {
    std::string text = "{\"update_id\": " + std::to_string(update_id) +
                       ", \"message\": " + message_json + "}";
    Json parsed = Json::parse(text);
    CHECK(parsed.valid());
    return Update::from_json(parsed);
}

static void test_json_and_types() {
    Json parsed = Json::parse(kSampleMessage);
    CHECK(parsed.valid());
    CHECK(parsed.get("message_id").as_int() == 42);
    CHECK(parsed.get("from").get("username").as_string() == "ostap");

    Message m = Message::from_json(parsed);
    CHECK(m.message_id == 42);
    CHECK(m.chat && m.chat->id == 100 && m.chat->type == "private");
    CHECK(m.from && m.from->username == "ostap");
    CHECK(m.entities.size() == 1 && m.entities[0].type == "bot_command");
    CHECK(m.command_name() == "start");
    CHECK((m.command_args() == std::vector<std::string>{"hello", "world"}));
    CHECK(m.is_command("start"));

    Json photo_json = Json::parse(kPhotoMessage);
    Message photo = Message::from_json(photo_json);
    CHECK(photo.photo && photo.photo->file_id == "big");   // largest size wins

    Update update = make_update(kSampleMessage, 7);
    CHECK(update.update_id == 7);
    CHECK(update.chat_id() == 100);
    CHECK(update.from_id() == 100);
    CHECK(update.kind() == "message");

    Json built = JsonBuilder().set("chat_id", (int64_t)5).set("text", "hi \"there\"").build();
    CHECK(built.get("chat_id").as_int() == 5);
    CHECK(built.get("text").as_string() == "hi \"there\"");
    CHECK(built.dump().find("\"chat_id\":5") != std::string::npos);
}

static void test_envelope() {
    Result<Json> ok = parse_api_envelope(R"({"ok":true,"result":{"id":1}})", 200);
    CHECK(ok && ok.value.get("id").as_int() == 1);

    Result<Json> limited = parse_api_envelope(
        R"({"ok":false,"error_code":429,"description":"Too Many Requests","parameters":{"retry_after":7}})",
        429);
    CHECK(!limited);
    CHECK(limited.error.code == 429);
    CHECK(limited.error.retry_after == 7);
    CHECK(limited.error.to_string().find("429") != std::string::npos);

    Result<Json> broken = parse_api_envelope("not json", 0);
    CHECK(!broken && broken.error.network);
}

static void test_keyboards() {
    InlineKeyboardMarkup kb;
    kb.add(InlineKeyboardButton::callback("Yes", "yes"));
    kb.row({InlineKeyboardButton::callback("A", "a"),
            InlineKeyboardButton::link("Site", "https://example.com")});
    Json json = kb.to_json();
    std::string dump = json.dump();
    CHECK(dump.find("\"inline_keyboard\"") != std::string::npos);
    CHECK(dump.find("\"callback_data\":\"yes\"") != std::string::npos);
    CHECK(dump.find("\"url\":\"https://example.com\"") != std::string::npos);
    CHECK(json.get("inline_keyboard").at(0).at(0).get("text").as_string() == "Yes");

    ReplyKeyboardMarkup reply;
    reply.resize_keyboard = true;
    reply.add("Hello");
    CHECK(reply.to_json().dump().find("\"resize_keyboard\":true") != std::string::npos);

    CHECK(ReplyKeyboardRemove{}.to_json().get("remove_keyboard").as_bool());
    CHECK(ForceReply{}.to_json().get("force_reply").as_bool());
}

static void test_filters_and_fsm() {
    HandlerContext ctx;
    Update start = make_update(kSampleMessage, 1);
    CHECK(filters::command("start").matches(start, ctx));
    CHECK(filters::command("/start").matches(start, ctx));
    CHECK(!filters::command("help").matches(start, ctx));
    CHECK(filters::chat_type("private").matches(start, ctx));
    CHECK(!filters::chat_type("group").matches(start, ctx));
    CHECK(filters::text().matches(start, ctx));
    CHECK(filters::regexp("^/start").matches(start, ctx));
    CHECK(filters::from_user(100).matches(start, ctx));
    CHECK(!filters::from_user(200).matches(start, ctx));
    CHECK((filters::command("start") & filters::chat_type("private")).matches(start, ctx));
    CHECK((~filters::chat_type("group")).matches(start, ctx));

    Update photo = make_update(kPhotoMessage, 2);
    CHECK(filters::content_type("photo").matches(photo, ctx));
    CHECK(!filters::content_type("video").matches(photo, ctx));

    MemoryFsmStorage storage;
    storage.set("100:100", "name");
    CHECK(storage.get("100:100") && *storage.get("100:100") == "name");
    storage.clear("100:100");
    CHECK(!storage.get("100:100"));
}

static bool wait_until(const std::function<bool()>& pred, int timeout_ms = 8000) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return pred();
}

static void test_dispatch_order_and_state() {
    auto bot = std::make_shared<Bot>("test-token");
    bot->stop();  // stop the transport thread; the pool restarts below on demand

    std::mutex mutex;
    std::vector<std::string> seen;
    auto record = [&](const std::string& item) {
        std::lock_guard<std::mutex> lock(mutex);
        seen.push_back(item);
    };

    // First message sleeps longest: per-chat ordering must still keep the
    // start command ahead of "second" instead of finishing it first.
    bot->on_message([&](Bot&, Message& m) {
        if (m.text.rfind("/start", 0) == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        record(m.text);
    });

    bot->process_update_json("{\"update_id\": 1, \"message\": " + std::string(kSampleMessage) + "}");
    {
        std::string second = "{\"update_id\": 2, \"message\": {\"message_id\": 44,"
            "\"from\": {\"id\": 100, \"first_name\": \"Ostap\"},"
            "\"chat\": {\"id\": 100, \"type\": \"private\"}, \"date\": 1700000002,"
            "\"text\": \"second\"}}";
        bot->process_update_json(second);
    }
    CHECK(wait_until([&] {
        std::lock_guard<std::mutex> lock(mutex);
        return seen.size() >= 2;
    }));
    {
        std::lock_guard<std::mutex> lock(mutex);
        CHECK(seen.size() == 2 && seen[0].rfind("/start", 0) == 0 && seen[1] == "second");
    }

    // FSM through a state handler.
    std::mutex fsm_mutex;
    std::vector<std::string> fsm_seen;
    auto bot2 = std::make_shared<Bot>("test-token-2");
    int middleware_calls = 0;
    bot2->use([&](HandlerContext&, std::function<void()> next) {
        ++middleware_calls;
        next();
    });
    bot2->on_command("start", GenericHandler(
        [&](Bot&, Update&, HandlerContext& ctx) { ctx.set_state("name"); }));
    bot2->on_message_in_state("name", Filter{}, GenericHandler(
        [&](Bot&, Update& u, HandlerContext& ctx) {
            std::lock_guard<std::mutex> lock(fsm_mutex);
            fsm_seen.push_back("state:" + u.message->text);
            ctx.clear_state();
        }));
    bot2->process_update_json("{\"update_id\": 1, \"message\": " + std::string(kSampleMessage) + "}");
    bot2->process_update_json("{\"update_id\": 2, \"message\": {\"message_id\": 45,"
                              "\"from\": {\"id\": 100, \"first_name\": \"Ostap\"},"
                              "\"chat\": {\"id\": 100, \"type\": \"private\"}, "
                              "\"date\": 1700000003, \"text\": \"Ostap\"}}");
    CHECK(wait_until([&] {
        std::lock_guard<std::mutex> lock(fsm_mutex);
        return !fsm_seen.empty();
    }));
    {
        std::lock_guard<std::mutex> lock(fsm_mutex);
        CHECK(fsm_seen.size() == 1 && fsm_seen[0] == "state:Ostap");
    }
    CHECK(middleware_calls >= 2);
    bot2->stop();
}

#ifdef SPECG_RAM_HAS_SPS
static void test_two_contexts() {
    SpsContext* a = sps_context_new();
    SpsContext* b = sps_context_new();
    if (!a || !b) { CHECK(a && b); return; }
    specgram_sps_register(a);
    specgram_sps_register(b);

    specgram_sps_bind(a);
    CHECK(sps_context_exec(a, "import specgram\nvar x = 1\n", "ctx_a"));
    specgram_sps_bind(b);
    CHECK(sps_context_exec(b, "import specgram\nvar x = 2\n", "ctx_b"));
    // Returning to the first context must use its own state, not the last
    // imported one (the old process-wide singleton broke this).
    specgram_sps_bind(a);
    CHECK(sps_context_exec(a, "import specgram\nvar bot = SpecGram(\"t\")\n", "ctx_a2"));

    specgram_sps_shutdown();
    specgram_sps_unregister(a);
    specgram_sps_unregister(b);
    sps_context_free(a);
    sps_context_free(b);
}
#endif

int main() {
    test_json_and_types();
    test_envelope();
    test_keyboards();
    test_filters_and_fsm();
    test_dispatch_order_and_state();
#ifdef SPECG_RAM_HAS_SPS
    test_two_contexts();
#endif
    std::printf("SpecGram: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
