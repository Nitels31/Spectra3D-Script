// SpecGram inline keyboard bot in Spectra3D Script (.sps). telebot-style API.
//
// Run:  specgram_sps_bot examples_sps/keyboard.sps

import specgram
var bot = TeleBot(getenv("TELEGRAM_BOT_TOKEN"))

bot.message_handler(commands=["start"], func=def(message) {
    var kb = InlineKeyboardMarkup()
    kb.add("Dice", "dice")
    kb.add("Time", "time")
    kb.addUrl("Telegram", "https://telegram.org")

    // send_message(chat_id, text, markup) - the call is async, result is a Task
    var task = bot.send_message(message.chat.id, "Pick a button:", kb)
    task.then(def(done) {
        if !done.ok {
            print("send failed:", done.error)
        }
    })
})

bot.callback_query_handler(func=def(cb) {
    bot.answer_callback_query(cb.id, "pressed: " + cb.data)
    if cb.data == "dice" {
        bot.send_dice(cb.message.chat.id)
    } else {
        cb.message.edit("You pressed: " + cb.data)
    }
})

bot.polling()
print("keyboard bot started")
