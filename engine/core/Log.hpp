#pragma once
#include <format>
#include <functional>
#include <string_view>

namespace vox::log {

enum class Level { Debug, Info, Warn, Error };

void write(Level level, std::string_view message);

// Listeners receive every message (any thread, called under the log lock: keep them short).
using Listener = std::function<void(Level level, double seconds, std::string_view message)>;
int addListener(Listener listener);
void removeListener(int id);

template <typename... Args>
void debug(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Debug, std::format(fmt, std::forward<Args>(args)...));
}
template <typename... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Info, std::format(fmt, std::forward<Args>(args)...));
}
template <typename... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Warn, std::format(fmt, std::forward<Args>(args)...));
}
template <typename... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Error, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace vox::log
