#pragma once
// Debug console: commands and variables (cvars), log view, history and Tab completion.
//
// Lines may hold several commands separated by ';'. Arguments are split at whitespace, "quotes" group.
// Command output goes through the log, so it also appears on stdout (automated runs, --exec).
#include "core/Log.hpp"

#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace game {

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

    void execute(const std::string& line, bool echo = true);
    const Var* findVar(const std::string& name) const;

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
};

} // namespace game
