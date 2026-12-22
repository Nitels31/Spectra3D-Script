// SpecGram example: echo bot with /start, async answers, inline callback.
//
//   specgram_echo_bot 123456:ABC...        (or TELEGRAM_BOT_TOKEN env)
#include "specgram.hpp"

#include <cstdio>
#include <iostream>
#include <memory>
#include <string>

int main(int argc, char** argv) {
    specgram::Options options;
    if (argc > 1) options.token = argv[1];
    options.workers = 4;

    auto bot = std::make_shared<specgram::Bot>(options);
    bot->set_logger([](const std::string& line) {
        std::fprintf(stderr, "[echo-bot] %s\n", line.c_str());
    });
    bot->set_on_error([](const specgram::Error& error) {
        std::fprintf(stderr, "[echo-bot] error: %s\n", error.to_string().c_str());
    });

    bot->on_command("start", [](specgram::Bot& b, specgram::Message& m) {
        // Async: returns immediately, the answer is sent by the transport.
        b.send_message_async(m.chat->id,
                             "Hello! I echo everything. Try /ping or press a button.")
            .then([](const specgram::Result<specgram::Message>& r) {
                if (!r) std::fprintf(stderr, "send failed: %s\n", r.error.to_string().c_str());
            });
    });
    bot->on_command("ping", [](specgram::Bot&, specgram::Message& m) {
        m.reply("pong");
    });

    // Echo everything else that is plain text.
    bot->on_message(specgram::filters::text() & specgram::filters::chat_type("private"),
                    [](specgram::Bot&, specgram::Message& m) {
                        m.reply("You said: " + m.text);
                    });

    bot->on_callback_query([](specgram::Bot& b, specgram::CallbackQuery& cb) {
        cb.answer("pressed: " + cb.data);
        if (cb.message) cb.message->edit("Button pressed: " + cb.data);
        (void)b;
    });

    std::cout << "SpecGram echo bot is polling (Ctrl+C to stop)\n";
    bot->polling();
    return 0;
}
