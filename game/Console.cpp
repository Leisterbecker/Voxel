#include "Console.hpp"

#include "core/Paths.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>

namespace game {

using namespace vox;

namespace {

constexpr size_t MAX_LINES = 4000;

bool parseBool(const std::string& s, bool& out) {
    std::string l = s;
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (l == "1" || l == "true" || l == "on" || l == "ja") return out = true, true;
    if (l == "0" || l == "false" || l == "off" || l == "nein") return out = false, true;
    return false;
}

bool parseFloat(const std::string& s, float& out) {
    try {
        size_t used = 0;
        out = std::stof(s, &used);
        return used == s.size();
    } catch (...) {
        return false;
    }
}

std::string commonPrefix(const std::vector<std::string>& v) {
    if (v.empty()) return {};
    std::string p = v[0];
    for (const auto& s : v) {
        size_t i = 0;
        while (i < p.size() && i < s.size() && p[i] == s[i]) ++i;
        p.resize(i);
    }
    return p;
}

} // namespace

Console::Console() {
    listener_ = log::addListener([this](log::Level level, double, std::string_view msg) {
        std::lock_guard lock(linesMutex_);
        lines_.push_back({level, std::string(msg)});
        while (lines_.size() > MAX_LINES) lines_.pop_front();
        scrollToBottom_ = true;
    });
    addBuiltins();
}

Console::~Console() { log::removeListener(listener_); }

void Console::addCommand(const std::string& name, const std::string& usage, const std::string& help, Handler fn,
                         Completer completer) {
    commands_[name] = {usage, help, std::move(fn), std::move(completer)};
}

void Console::addVar(const std::string& name, const std::string& help, std::function<std::string()> get,
                     std::function<bool(const std::string&)> set) {
    vars_[name] = {help, std::move(get), std::move(set)};
}

void Console::bindFloat(const std::string& name, const std::string& help, float& value, float min, float max,
                        std::function<void()> onChange) {
    addVar(
        name, std::format("{} ({:g} .. {:g})", help, min, max), [&value] { return std::format("{:g}", value); },
        [&value, min, max, onChange](const std::string& s) {
            float v;
            if (!parseFloat(s, v)) return false;
            value = std::clamp(v, min, max);
            if (onChange) onChange();
            return true;
        });
}

void Console::bindBool(const std::string& name, const std::string& help, bool& value, std::function<void()> onChange) {
    addVar(
        name, help + " (0/1)", [&value] { return std::string(value ? "1" : "0"); },
        [&value, onChange](const std::string& s) {
            if (!parseBool(s, value)) return false;
            if (onChange) onChange();
            return true;
        });
}

void Console::bindInt(const std::string& name, const std::string& help, int& value, int min, int max,
                      std::function<void()> onChange) {
    addVar(
        name, std::format("{} ({} .. {})", help, min, max), [&value] { return std::to_string(value); },
        [&value, min, max, onChange](const std::string& s) {
            int v = 0;
            const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
            if (r.ec != std::errc() || r.ptr != s.data() + s.size()) return false;
            value = std::clamp(v, min, max);
            if (onChange) onChange();
            return true;
        });
}

const Console::Var* Console::findVar(const std::string& name) const {
    auto it = vars_.find(name);
    return it == vars_.end() ? nullptr : &it->second;
}

std::vector<std::string> Console::splitCommands(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    for (char c : line) {
        if (c == '"') quoted = !quoted;
        if (c == ';' && !quoted) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

Console::Args Console::tokenize(const std::string& command) {
    Args out;
    std::string cur;
    bool quoted = false, any = false;
    for (char c : command) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
            if (any) out.push_back(cur);
            cur.clear();
            any = false;
        } else {
            cur += c;
            any = true;
        }
    }
    if (any) out.push_back(cur);
    return out;
}

void Console::execute(const std::string& line) {
    for (const std::string& cmd : splitCommands(line)) {
        if (tokenize(cmd).empty()) continue;
        if (running_) inserted_.push_back(cmd);
        else queue_.push_back(cmd);
    }
    if (!running_) pump();
}

void Console::waitFor(std::function<bool()> done, std::string what, double timeoutSeconds) {
    waitUntil_ = std::move(done);
    waitWhat_ = std::move(what);
    waitStart_ = std::chrono::steady_clock::now();
    waitTimeout_ = timeoutSeconds;
}

void Console::update() {
    ++frame_;
    pump();
}

void Console::pump() {
    while (true) {
        if (waitUntil_) {
            const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - waitStart_).count();
            if (waitUntil_()) {
                if (waited > 0.5) log::info("{}: fertig nach {:.1f} s", waitWhat_, waited);
            } else if (waited > waitTimeout_) {
                log::error("{}: Zeitlimit {:.0f} s ueberschritten, Skript laeuft weiter", waitWhat_, waitTimeout_);
                ++timeouts_;
            } else {
                return;
            }
            waitUntil_ = {};
        }
        if (queue_.empty()) return;
        const std::string cmd = queue_.front();
        queue_.pop_front();
        log::info("> {}", cmd.substr(cmd.find_first_not_of(" \t")));
        running_ = true;
        runOne(tokenize(cmd));
        running_ = false;
        queue_.insert(queue_.begin(), inserted_.begin(), inserted_.end());
        inserted_.clear();
    }
}

void Console::runOne(const Args& args) {
    auto it = commands_.find(args[0]);
    if (it != commands_.end()) {
        try {
            it->second.fn(args);
        } catch (const std::exception& e) {
            log::error("{}: {}", args[0], e.what());
        }
        return;
    }
    // A bare variable name prints it, "name value" sets it.
    if (findVar(args[0])) {
        Args a = {args.size() > 1 ? "set" : "get"};
        a.insert(a.end(), args.begin(), args.end());
        runOne(a);
        return;
    }
    log::warn("Unbekannter Befehl: {} (help listet alle)", args[0]);
}

void Console::addBuiltins() {
    auto varNames = [this] {
        std::vector<std::string> v;
        for (const auto& [n, _] : vars_) v.push_back(n);
        return v;
    };
    addCommand("help", "help [befehl]", "Befehle auflisten oder einen erklaeren", [this](const Args& a) {
        if (a.size() > 1) {
            if (auto it = commands_.find(a[1]); it != commands_.end())
                log::info("{}  -  {}", it->second.usage, it->second.help);
            else if (const Var* v = findVar(a[1])) log::info("{} = {}  -  {}", a[1], v->get(), v->help);
            else log::warn("Unbekannt: {}", a[1]);
            return;
        }
        for (const auto& [name, c] : commands_) log::info("{:34} {}", c.usage, c.help);
        log::info("Variablen: cvars [filter]; Konsole: ^ oder F4, Tab ergaenzt, Pfeiltasten = Verlauf");
    });
    addCommand("cvars", "cvars [filter]", "Variablen mit Wert auflisten", [this](const Args& a) {
        for (const auto& [name, v] : vars_)
            if (a.size() < 2 || name.find(a[1]) != std::string::npos)
                log::info("{:28} = {:10} {}{}", name, v.get(), v.help, v.set ? "" : " [nur lesen]");
    });
    addCommand(
        "get", "get <var>", "Variable anzeigen",
        [this](const Args& a) {
            if (a.size() < 2) throw std::runtime_error("get <var>");
            const Var* v = findVar(a[1]);
            if (!v) throw std::runtime_error("Unbekannte Variable " + a[1]);
            log::info("{} = {}", a[1], v->get());
        },
        varNames);
    addCommand(
        "set", "set <var|pfad> <wert>",
        "Variable setzen; sonst settings.*/worldgen.* als Laufzeit-Patch (baut die Welt neu)",
        [this](const Args& a) {
            if (a.size() < 3) throw std::runtime_error("set <var> <wert>");
            std::string value = a[2];
            for (size_t i = 3; i < a.size(); ++i) value += " " + a[i];
            if (const Var* v = findVar(a[1])) {
                if (!v->set) throw std::runtime_error(a[1] + " ist nur lesbar");
                if (!v->set(value)) throw std::runtime_error("Ungueltiger Wert fuer " + a[1] + ": " + value);
                log::info("{} = {}", a[1], v->get());
                return;
            }
            if (fallbackSet && fallbackSet(a[1], value)) return;
            throw std::runtime_error("Unbekannte Variable " + a[1] + " (cvars listet alle)");
        },
        varNames);
    addCommand(
        "toggle", "toggle <var>", "Bool-Variable umschalten",
        [this](const Args& a) {
            if (a.size() < 2) throw std::runtime_error("toggle <var>");
            const Var* v = findVar(a[1]);
            bool b = false;
            if (!v || !v->set || !parseBool(v->get(), b)) throw std::runtime_error(a[1] + " ist keine Bool-Variable");
            v->set(b ? "0" : "1");
            log::info("{} = {}", a[1], v->get());
        },
        varNames);
    addCommand("clear", "clear", "Konsole leeren", [this](const Args&) {
        std::lock_guard lock(linesMutex_);
        lines_.clear();
    });
    addCommand("echo", "echo <text>", "Text ausgeben", [](const Args& a) {
        std::string s;
        for (size_t i = 1; i < a.size(); ++i) s += (i > 1 ? " " : "") + a[i];
        log::info("{}", s);
    });
    addCommand("wait", "wait <sekunden>", "Skript: warten", [this](const Args& a) {
        if (a.size() < 2) throw std::runtime_error("wait <sekunden>");
        const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(std::stod(a[1]));
        waitFor([until] { return std::chrono::steady_clock::now() >= until; }, "wait", std::stod(a[1]) + 1.0);
    });
    addCommand("waitframes", "waitframes <n>", "Skript: n Frames warten", [this](const Args& a) {
        if (a.size() < 2) throw std::runtime_error("waitframes <n>");
        const u64 until = frame_ + std::stoull(a[1]);
        waitFor([this, until] { return frame_ >= until; }, "waitframes");
    });
    addCommand("stop", "stop", "Skript abbrechen (Warteschlange leeren)", [this](const Args&) {
        queue_.clear();
        inserted_.clear();
        waitUntil_ = {};
    });
    addCommand("exec", "exec <datei>", "Befehle aus einer Datei ausfuehren (eine Zeile je Befehl, # Kommentar)",
               [this](const Args& a) {
                   if (a.size() < 2) throw std::runtime_error("exec <datei>");
                   std::ifstream in(a[1]);
                   if (!in) throw std::runtime_error("Kann " + a[1] + " nicht oeffnen");
                   std::string line;
                   while (std::getline(in, line))
                       if (!line.empty() && line[0] != '#') execute(line);
               });
}

void Console::setOpen(bool open) {
    open_ = open;
    if (open) focusInput_ = true;
}

void Console::complete(std::string& input, int& cursor) {
    const std::string before = input.substr(0, cursor);
    const Args args = tokenize(before);
    const bool newWord = before.empty() || std::isspace(static_cast<unsigned char>(before.back()));
    const std::string word = newWord || args.empty() ? std::string() : args.back();
    const size_t argIndex = args.size() - (newWord || args.empty() ? 0 : 1);

    std::vector<std::string> pool;
    if (argIndex == 0) {
        for (const auto& [n, _] : commands_) pool.push_back(n);
        for (const auto& [n, _] : vars_) pool.push_back(n);
    } else if (auto it = commands_.find(args[0]); it != commands_.end() && it->second.completer && argIndex == 1) {
        pool = it->second.completer();
    } else if (argIndex == 1 && findVar(args[0])) {
        return;
    }
    std::vector<std::string> matches;
    for (const auto& c : pool)
        if (c.compare(0, word.size(), word) == 0) matches.push_back(c);
    std::sort(matches.begin(), matches.end());
    matches.erase(std::unique(matches.begin(), matches.end()), matches.end());
    if (matches.empty()) return;
    std::string completion = matches.size() == 1 ? matches[0] + " " : commonPrefix(matches);
    if (matches.size() > 1 && completion.size() <= word.size()) {
        std::string list;
        for (size_t i = 0; i < matches.size() && i < 40; ++i) list += matches[i] + "  ";
        log::info("{}", list);
    }
    input = before.substr(0, before.size() - word.size()) + completion + input.substr(cursor);
    cursor = static_cast<int>(before.size() - word.size() + completion.size());
}

void Console::draw() {
    if (!open_) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (focusInput_) ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, std::max(200.0f, io.DisplaySize.y * 0.45f)), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.96f);
    ImGui::Begin("Konsole (^ / F4)", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings);
    const float footer = ImGui::GetFrameHeightWithSpacing();
    ImGui::BeginChild("##lines", ImVec2(0, -footer), false, ImGuiWindowFlags_HorizontalScrollbar);
    {
        std::lock_guard lock(linesMutex_);
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(lines_.size()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const Line& l = lines_[i];
                ImVec4 color(0.85f, 0.85f, 0.85f, 1.0f);
                if (l.level == log::Level::Warn) color = ImVec4(1.0f, 0.8f, 0.3f, 1.0f);
                else if (l.level == log::Level::Error) color = ImVec4(1.0f, 0.4f, 0.35f, 1.0f);
                else if (l.text.starts_with("> ")) color = ImVec4(0.55f, 0.8f, 1.0f, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, color);
                ImGui::TextUnformatted(l.text.c_str());
                ImGui::PopStyleColor();
            }
        if (scrollToBottom_) ImGui::SetScrollHereY(1.0f);
        scrollToBottom_ = false;
    }
    ImGui::EndChild();

    ImGui::SetNextItemWidth(-1);
    if (focusInput_) {
        ImGui::SetKeyboardFocusHere();
        focusInput_ = false;
    }
    auto callback = [](ImGuiInputTextCallbackData* data) -> int {
        auto* self = static_cast<Console*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
            std::string text(data->Buf, data->BufTextLen);
            int cursor = data->CursorPos;
            self->complete(text, cursor);
            data->DeleteChars(0, data->BufTextLen);
            data->InsertChars(0, text.c_str());
            data->CursorPos = std::min(cursor, data->BufTextLen);
        } else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory && !self->history_.empty()) {
            const int n = static_cast<int>(self->history_.size());
            int& pos = self->historyPos_;
            if (data->EventKey == ImGuiKey_UpArrow) pos = pos < 0 ? n - 1 : std::max(0, pos - 1);
            else if (data->EventKey == ImGuiKey_DownArrow) pos = pos < 0 || pos + 1 >= n ? -1 : pos + 1;
            data->DeleteChars(0, data->BufTextLen);
            if (pos >= 0) data->InsertChars(0, self->history_[pos].c_str());
        } else if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
            // '^' toggles the console; keep it (and the dead-key residue) out of the input.
            if (data->EventChar == '^' || data->EventChar == '`') return 1;
        }
        return 0;
    };
    if (ImGui::InputText("##input", input_, sizeof(input_),
                         ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCompletion |
                             ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCharFilter,
                         callback, this)) {
        const std::string line = input_;
        input_[0] = 0;
        if (!line.empty()) {
            if (history_.empty() || history_.back() != line) history_.push_back(line);
            historyPos_ = -1;
            execute(line);
        }
        ImGui::SetKeyboardFocusHere(-1);
    }
    ImGui::End();
}

} // namespace game
