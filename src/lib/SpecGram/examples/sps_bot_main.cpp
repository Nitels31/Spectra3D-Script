// SpecGram host runner for .sps bots.
//
//   specgram_sps_bot path/to/bot.sps
//
// The script registers handlers and calls bot.polling() (telebot style) or
// bot.polling.start() (or bot.webhook.start(...)). The SpecGram library is
// linked statically (libspecgram.a); this host only keeps the process alive
// while a bot is active and stops everything on Ctrl+C.
#include "specgram_sps.hpp"
#include "specgram_sps_host.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {
std::atomic<bool> g_interrupted{false};
void on_signal(int) { g_interrupted = true; }
void on_error(SpsContext*, const char* message, const char* stack, void*) {
    std::fprintf(stderr, "[sps] %s\n", message ? message : "?");
    if (stack && stack[0]) std::fprintf(stderr, "%s\n", stack);
}

std::string trim(const std::string& s) {
    std::size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    std::size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Minimal .env loader (KEY=VALUE lines, '#' comments, optional quotes):
// the Python bots this ports used python-dotenv, scripts here use getenv().
void load_dotenv_file(const char* path) {
    std::ifstream in(path);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        if (key.empty() || std::getenv(key.c_str())) continue;
#ifdef _WIN32
        _putenv_s(key.c_str(), value.c_str());
#else
        setenv(key.c_str(), value.c_str(), 0);
#endif
    }
}
} // namespace

int main(int argc, char** argv) {
    const char* script_arg = argc > 1 ? argv[1] : "bot.sps";

    // Run from the script's own folder: relative Assets/, log/ and .env
    // beside the script work no matter where the runner was launched.
    std::error_code ec;
    std::filesystem::path script_path = std::filesystem::absolute(script_arg, ec);
    if (!ec && script_path.has_parent_path())
        std::filesystem::current_path(script_path.parent_path(), ec);
    load_dotenv_file(".env");
    const std::string script_storage = script_path.string();
    const char* script = script_storage.c_str();

    std::signal(SIGINT, on_signal);
#ifdef _WIN32
    std::signal(SIGBREAK, on_signal);
#endif

    // The loop restarts the bot script in a fresh context when the timer set
    // by specgram.restart("<time>") expires (soft restart, same process).
    for (;;) {
        SpsContext* context = sps_context_new();
        if (!context) {
            std::fprintf(stderr, "cannot create the SPS context\n");
            return 1;
        }
        sps_context_set_error_handler(context, on_error, nullptr);
        specgram_sps_register(context);

        if (!sps_context_exec_file(context, script)) {
            std::fprintf(stderr, "script failed: %s\n", sps_context_last_error(context));
            sps_context_free(context);
            return 1;
        }

        // Keep the process alive while any bot exists. bot.stop() removes the
        // bot (a test script can end early); Ctrl+C stops everything.
        bool warned_idle = false;
        bool restart = false;
        while (!g_interrupted && !specgram_sps_bots().empty()) {
            if (specgram_sps_restart_due()) { restart = true; break; }
            if (!specgram_sps_any_running() && !warned_idle) {
                warned_idle = true;
                std::fprintf(stderr, "[SpecGram] the bot is idle: call bot.polling() at the end of the script\n");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (restart) std::fprintf(stderr, "\n[SpecGram] restarting the bot...\n");
        else if (g_interrupted) std::fprintf(stderr, "\n[SpecGram] stopping...\n");

        for (auto& bot : specgram_sps_bots()) bot->stop();
        // No handler or .then callback may touch the VM after this point.
        for (auto& bot : specgram_sps_bots()) bot->wait_idle();
        g_interrupted = false;
        specgram_sps_unregister(context);
        sps_context_free(context);
        if (!restart) break;
    }
    return 0;
}
