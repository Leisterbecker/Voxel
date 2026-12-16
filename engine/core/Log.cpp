#include "core/Log.hpp"

#include <chrono>
#include <cstdio>
#include <mutex>
#include <utility>
#include <vector>

namespace vox::log {

namespace {
std::mutex g_mutex;
const auto g_start = std::chrono::steady_clock::now();
std::vector<std::pair<int, Listener>> g_listeners;
int g_nextListener = 0;
} // namespace

int addListener(Listener listener) {
    std::lock_guard lock(g_mutex);
    g_listeners.emplace_back(++g_nextListener, std::move(listener));
    return g_nextListener;
}

void removeListener(int id) {
    std::lock_guard lock(g_mutex);
    std::erase_if(g_listeners, [id](const auto& l) { return l.first == id; });
}

void write(Level level, std::string_view message) {
    static constexpr const char* names[] = {"debug", "info ", "WARN ", "ERROR"};
    const double t =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
    std::lock_guard lock(g_mutex);
    FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "[%8.3f] %s %.*s\n", t, names[static_cast<int>(level)],
                 static_cast<int>(message.size()), message.data());
    std::fflush(out);
    for (const auto& [id, listener] : g_listeners) listener(level, t, message);
}

} // namespace vox::log
