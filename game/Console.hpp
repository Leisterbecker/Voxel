#pragma once
// Debug console: commands and variables (cvars), log view, history and Tab completion.
//
// Lines may hold several commands separated by ';'. Arguments are split at whitespace, "quotes" group.
// Command output goes through the log, so it also appears on stdout (automated runs, --exec).
//
// Commands run from a queue, so scripts can wait: a command may call waitFor(condition), and the
// following commands run once the condition holds (checked every frame in update()). Commands queued
// while a command runs (e.g. by `exec`) run next, before the rest of the queue.
#include "core/Log.hpp"
#include "core/Types.hpp"

#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace game {

using vox::u64;

class Console {
public:
    using Args = std::vector<std::string>; // args[0] is the command name
    using Handler = std::function<void(const Args&)>;
    using Completer = std::function<std::vector<std::string>()>; // candidates for the last argument

    struct Var {
        std::string help;
        std::function<std::string()> get;
        std::function<bool(const std::string&)> set; // false: invalid value; empty: read-only
    };

    Console();
    ~Console();
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;

    void addCommand(const std::string& name, const std::string& usage, const std::string& help, Handler fn,
                    Completer completer = {});
    void addVar(const std::string& name, const std::string& help, std::function<std::string()> get,
                std::function<bool(const std::string&)> set = {});
    void bindFloat(const std::string& name, const std::string& help, float& value, float min, float max,
                   std::function<void()> onChange = {});
    void bindBool(const std::string& name, const std::string& help, bool& value, std::function<void()> onChange = {});
    void bindInt(const std::string& name, const std::string& help, int& value, int min, int max,
                 std::function<void()> onChange = {});
    // Called by `set` for names that are not cvars (e.g. settings/worldgen patches). Returns false if unknown.
    std::function<bool(const std::string& name, const std::string& value)> fallbackSet;

    // Queues the commands of `line` and runs them until one waits.
    void execute(const std::string& line);
    // Runs queued commands whose wait condition is met. Call once per frame.
    void update();
    // Blocks the queue until `done` returns true (or the timeout passes, which is logged as an error).
    void waitFor(std::function<bool()> done, std::string what, double timeoutSeconds = 600.0);
    bool busy() const { return !queue_.empty() || static_cast<bool>(waitUntil_); }
    u64 frame() const { return frame_; }
    int timeouts() const { return timeouts_; } // waits that hit their time limit
    const Var* findVar(const std::string& name) const;

    // Typed commands, oldest first (arrow keys); kept between runs as a personal setting (D-T8).
    const std::vector<std::string>& history() const { return history_; }
    void setHistory(std::vector<std::string> history) { history_ = std::move(history); historyPos_ = -1; }

    bool isOpen() const { return open_; }
    void setOpen(bool open);
    void draw();

    static Args tokenize(const std::string& command);
    static std::vector<std::string> splitCommands(const std::string& line);

private:
    struct Command {
        std::string usage, help;
        Handler fn;
        Completer completer;
    };
    struct Line {
        vox::log::Level level;
        std::string text;
    };
    void runOne(const Args& args);
    void pump();
    void complete(std::string& input, int& cursor);
    void addBuiltins();

    std::map<std::string, Command> commands_;
    std::map<std::string, Var> vars_;

    std::mutex linesMutex_;
    std::deque<Line> lines_;
    int listener_ = 0;
    bool scrollToBottom_ = true;

    bool open_ = false;
    bool focusInput_ = false;
    char input_[512] = {};
    std::vector<std::string> history_;
    int historyPos_ = -1;
    std::vector<std::string> lastCandidates_;

    std::deque<std::string> queue_;
    std::vector<std::string> inserted_; // queued by the running command
    bool running_ = false;
    std::function<bool()> waitUntil_;
    std::string waitWhat_;
    std::chrono::steady_clock::time_point waitStart_{};
    double waitTimeout_ = 0;
    u64 frame_ = 0;
    int timeouts_ = 0;
};

} // namespace game
