// SpecGram FSM dialog in Spectra3D Script (.sps): /start -> name -> age.
//
// Run:  specgram_sps_bot examples_sps/fsm.sps
//
// State lives per chat+user in the bot. message.setState()/clearState() write
// it; handlers with {"state": "..."} only fire while that state is active
// (and win over stateless handlers).

import specgram
var bot = TeleBot(getenv("TELEGRAM_BOT_TOKEN"))

bot.message_handler(commands=["start"], func=def(message) {
    message.setState("name")
    bot.reply_to(message, "Your name?")
})

bot.message_handler({"state": "name"}, func=def(message) {
    message.setState("age")
    bot.reply_to(message, "Nice to meet you, " + message.text + "! How old are you?")
})

bot.message_handler({"state": "age"}, func=def(message) {
    var age = message.text
    message.clearState()
    bot.reply_to(message, "Done! Age = " + age + ". Send /start to restart.")
})

bot.polling()
print("fsm bot started")
