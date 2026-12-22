// SpecGram echo bot in Spectra3D Script (.sps). telebot-style API.
//
// Run:  specgram_sps_bot examples_sps/echo.sps
// Token comes from the TELEGRAM_BOT_TOKEN environment variable (or .env).
//
//   @bot.message_handler(commands=["start"])   ->  bot.message_handler(commands=["start"], func=def(message) {...})
//   bot.reply_to(message, "hi")                ->  bot.reply_to(message, "hi")
//   bot.polling()                              ->  bot.polling()

import specgram
var bot = TeleBot(getenv("TELEGRAM_BOT_TOKEN"))

bot.message_handler(commands=["start", "help"], func=def(message) {
    bot.reply_to(message, "Hello from SpecGram! I echo everything you send.")
})

bot.message_handler(func=def(message) {
    if message.text != "" {
        message.reply(message.text)
    }
})

bot.onError(def(error) {
    print("SpecGram error:", error)
})

bot.polling()
print("echo bot started")
