#include "core/Log.hpp"

#include <chrono>
#include <cstdio>
#include <mutex>

namespace vox::log {

namespace {
std::mutex g_mutex;
const auto g_start = std::chrono::steady_clock::now();
} // namespace

void write(Level level, std::string_view message) {
    static constexpr const char* names[] = {"debug", "info ", "WARN ", "ERROR"};
    const double t =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
    std::lock_guard lock(g_mutex);
    FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "[%8.3f] %s %.*s\n", t, names[static_cast<int>(level)],
                 static_cast<int>(message.size()), message.data());
    std::fflush(out);
}

} // namespace vox::log
