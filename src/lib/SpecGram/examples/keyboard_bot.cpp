// SpecGram example: inline keyboard menu + FSM dialog (name -> age).
//
//   specgram_keyboard_bot 123456:ABC...     (or TELEGRAM_BOT_TOKEN env)
#include "specgram.hpp"

#include <cstdio>
#include <iostream>
#include <memory>
#include <string>

int main(int argc, char** argv) {
    specgram::Options options;
    if (argc > 1) options.token = argv[1];

    auto bot = std::make_shared<specgram::Bot>(options);
    bot->set_logger([](const std::string& line) {
        std::fprintf(stderr, "[menu-bot] %s\n", line.c_str());
    });
    bot->use(specgram::middleware::logging());

    // /start opens a menu with an inline keyboard.
    bot->on_command("start", [](specgram::Bot& b, specgram::Message& m) {
        specgram::InlineKeyboardMarkup kb;
        kb.add(specgram::InlineKeyboardButton::callback("My name?", "ask_name"));
        kb.row({specgram::InlineKeyboardButton::callback("Dice", "dice"),
                specgram::InlineKeyboardButton::link("Telegram", "https://telegram.org")});
        b.send_message_async(m.chat->id, "Menu:", [&] {
            return specgram::JsonBuilder().set("reply_markup", kb.to_json()).build();
        }());
    });

    bot->on_callback_query([](specgram::Bot& b, specgram::CallbackQuery& cb) {
        cb.answer();
        if (!cb.message) return;
        const int64_t chat = cb.message->chat_id_value();
        if (cb.data == "ask_name") {
            b.send_message_async(chat, "What is your name?");
        } else if (cb.data == "dice") {
            b.send_dice_async(chat);
        }
    });

    // FSM: /name starts the dialog, the next two messages fill it in.
    specgram::GenericHandler start_dialog = [](specgram::Bot& b, specgram::Update& u,
                                               specgram::HandlerContext& ctx) {
        ctx.set_state("name");
        b.send_message_async(ctx.chat_id(), "Your name?");
        (void)u;
    };
    bot->on_command("name", start_dialog);

    specgram::GenericHandler got_name = [](specgram::Bot& b, specgram::Update& u,
                                           specgram::HandlerContext& ctx) {
        ctx.set_state("age");
        b.send_message_async(ctx.chat_id(), "Nice to meet you, " + u.message->text + "! Age?");
    };
    bot->on_message_in_state("name", specgram::Filter{}, got_name);

    specgram::GenericHandler got_age = [](specgram::Bot& b, specgram::Update& u,
                                          specgram::HandlerContext& ctx) {
        const std::string age = u.message ? u.message->text : "";
        ctx.clear_state();
        b.send_message_async(ctx.chat_id(), "Done! Age = " + age + ". Send /name to restart.");
    };
    bot->on_message_in_state("age", specgram::Filter{}, got_age);

    std::cout << "SpecGram menu bot is polling (Ctrl+C to stop)\n";
    bot->polling();
    return 0;
}
