// SpecGram webhook bot in Spectra3D Script (.sps). telebot-style API.
//
// Run behind HTTPS (reverse proxy or a tunnel to this port):
//   specgram_sps_bot examples_sps/webhook.sps
//
// Telegram must reach https://YOUR_HOST/webhook - point it at this server
// once with bot.set_webhook("https://YOUR_HOST/webhook", "secret-from-env").

import specgram
var bot = TeleBot(getenv("TELEGRAM_BOT_TOKEN"))

bot.message_handler(commands=["start"], func=def(message) {
    bot.reply_to(message, "Hello via webhook!")
})

bot.webhook.start(8443, "/webhook", getenv("TELEGRAM_WEBHOOK_SECRET"))
print("webhook bot started on :8443/webhook")
