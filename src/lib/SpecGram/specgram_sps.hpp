// SpecGram SPScript binding: telebot syntax with dots, async Tasks.
//
//   import specgram
//   var bot = SpecGram(getenv("TELEGRAM_BOT_TOKEN"))
//   bot.message.handler(["start"], def(message) { message.reply("Hello!") })
//   bot.callback.handler(def(cb) { cb.answer("ok") })
//   bot.polling.start()
//
// Registration is one call from the host (see examples/sps_bot_main.cpp):
//   specgram_sps_register(context);
//   sps_context_exec_file(context, "bot.sps");
//   // then keep the process alive while a bot is polling/webhooking
#ifndef SPECG_RAM_SPS_HPP
#define SPECG_RAM_SPS_HPP

#include "specgram.hpp"
#include "sps/sps.h"

#include <memory>
#include <vector>

namespace specgram {
class Bot;
}

// Prepares the context for `import specgram`: registers the specgram_init
// native the compiler calls on import. The SpecGram classes (SpecGram,
// Router, InlineKeyboard, ReplyKeyboard, Task, Message, ...) appear only
// after a script actually imports the module.
void specgram_sps_register(SpsContext* context);
// Binds this context as the active one on the calling thread. Call before
// sps_context_exec*/sps_context_exec_file when several contexts share a thread.
void specgram_sps_bind(SpsContext* context);
// Drops the state of this context (stops its bots) before the VM is freed.
void specgram_sps_unregister(SpsContext* context);

// Bots created by scripts through SpecGram(...). The host runner uses this
// to keep the process alive after the script's top level has finished.
std::vector<std::shared_ptr<specgram::Bot>> specgram_sps_bots();
bool specgram_sps_any_running();

#endif /* SPECG_RAM_SPS_HPP */
