#include "JsonTextEdit.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <algorithm>
#include <stdexcept>

namespace game {

using namespace vox;

namespace {

// Reference tokens of a JSON pointer ("/a/b~1c" -> "a", "b/c").
std::vector<std::string> pointerTokens(const nlohmann::json::json_pointer& ptr) {
    std::vector<std::string> out;
    const std::string s = ptr.to_string();
    size_t pos = 0;
    while (pos < s.size()) {
        const size_t next = s.find('/', pos + 1);
        std::string t = s.substr(pos + 1, next == std::string::npos ? std::string::npos : next - pos - 1);
        for (size_t i = 0; (i = t.find('~', i)) != std::string::npos; ++i) t.replace(i, 2, t[i + 1] == '1' ? "/" : "~");
        out.push_back(std::move(t));
        pos = next == std::string::npos ? s.size() : next;
    }
    return out;
}

void appendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Walks JSON text with comments; positions are byte offsets into the original text.
class Scanner {
public:
    explicit Scanner(const std::string& text) : t_(text) {}

    struct Missing {
        size_t open = 0;        // '{' of the parent object
        size_t lastEnd = 0;     // end of the last member's value (0 = empty object)
        size_t firstKey = 0;    // start of the first member's key
        std::string key;
    };
    struct Result {
        bool found = false;
        size_t begin = 0, end = 0; // value span if found
        Missing missing;
    };

    Result locate(size_t pos, const std::vector<std::string>& tokens, size_t i) {
        skipWs(pos);
        if (i == tokens.size()) return {true, pos, skipValue(pos), {}};
        if (at(pos) == '{') {
            const size_t open = pos++;
            size_t match = std::string::npos, lastEnd = 0, firstKey = 0;
            for (bool first = true;; first = false) {
                skipWs(pos);
                if (at(pos) == '}') break;
                if (first) firstKey = pos;
                const std::string key = readString(pos);
                skipWs(pos);
                expect(pos, ':');
                skipWs(pos);
                if (key == tokens[i]) match = pos; // the parser keeps the last of repeated keys
                lastEnd = skipValue(pos);
                pos = lastEnd;
                skipWs(pos);
                if (at(pos) == ',') ++pos;
                else if (at(pos) != '}') fail(pos, "',' oder '}' erwartet");
            }
            if (match != std::string::npos) return locate(match, tokens, i + 1);
            if (i + 1 == tokens.size()) {
                Result r;
                r.missing = {open, lastEnd, firstKey, tokens[i]};
                return r;
            }
            throw std::runtime_error("'" + tokens[i] + "' fehlt in der Datei");
        }
        if (at(pos) == '[') {
            size_t index = 0;
            try {
                index = std::stoul(tokens[i]);
            } catch (...) {
                throw std::runtime_error("'" + tokens[i] + "' ist kein Listenindex");
            }
            ++pos;
            for (size_t n = 0;; ++n) {
                skipWs(pos);
                if (at(pos) == ']') break;
                if (n == index) return locate(pos, tokens, i + 1);
                pos = skipValue(pos);
                skipWs(pos);
                if (at(pos) == ',') ++pos;
                else if (at(pos) != ']') fail(pos, "',' oder ']' erwartet");
            }
            throw std::runtime_error("Index " + tokens[i] + " fehlt in der Datei");
        }
        throw std::runtime_error("'" + tokens[i] + "': übergeordneter Wert ist weder Objekt noch Liste");
    }

    // Indentation (spaces/tabs) of the line containing pos.
    std::string indentOf(size_t pos) const {
        const size_t ls = lineStart(pos);
        size_t e = ls;
        while (e < t_.size() && (t_[e] == ' ' || t_[e] == '\t')) ++e;
        return t_.substr(ls, e - ls);
    }
    size_t lineStart(size_t pos) const {
        const size_t nl = pos == 0 ? std::string::npos : t_.rfind('\n', pos - 1);
        return nl == std::string::npos ? 0 : nl + 1;
    }

private:
    char at(size_t pos) const { return pos < t_.size() ? t_[pos] : '\0'; }
    [[noreturn]] void fail(size_t pos, const char* what) const {
        size_t line = 1 + static_cast<size_t>(std::count(t_.begin(), t_.begin() + static_cast<long>(std::min(pos, t_.size())), '\n'));
        throw std::runtime_error(std::string(what) + " in Zeile " + std::to_string(line));
    }
    void expect(size_t& pos, char c) {
        if (at(pos) != c) fail(pos, c == ':' ? "':' erwartet" : "Zeichen erwartet");
        ++pos;
    }
    void skipWs(size_t& pos) const {
        while (pos < t_.size()) {
            const char c = t_[pos];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos;
            else if (c == '/' && at(pos + 1) == '/') {
                const size_t nl = t_.find('\n', pos);
                pos = nl == std::string::npos ? t_.size() : nl + 1;
            } else if (c == '/' && at(pos + 1) == '*') {
                const size_t e = t_.find("*/", pos + 2);
                if (e == std::string::npos) fail(pos, "Kommentar nicht geschlossen");
                pos = e + 2;
            } else break;
        }
    }
    std::string readString(size_t& pos) {
        if (at(pos) != '"') fail(pos, "'\"' erwartet");
        std::string out;
        for (++pos; pos < t_.size() && t_[pos] != '"'; ++pos) {
            if (t_[pos] != '\\') {
                out += t_[pos];
                continue;
            }
            const char e = at(++pos);
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u':
                appendUtf8(out, static_cast<unsigned>(std::stoul(t_.substr(pos + 1, 4), nullptr, 16)));
                pos += 4;
                break;
            default: out += e;
            }
        }
        if (pos >= t_.size()) fail(pos, "Zeichenkette nicht geschlossen");
        ++pos;
        return out;
    }
    size_t skipValue(size_t pos) {
        const char c = at(pos);
        if (c == '"') {
            readString(pos);
            return pos;
        }
        if (c == '{' || c == '[') {
            const char close = c == '{' ? '}' : ']';
            ++pos;
            for (;;) {
                skipWs(pos);
                if (at(pos) == close) return pos + 1;
                if (c == '{') {
                    readString(pos);
                    skipWs(pos);
                    expect(pos, ':');
                    skipWs(pos);
                }
                pos = skipValue(pos);
                skipWs(pos);
                if (at(pos) == ',') ++pos;
                else if (at(pos) != close) fail(pos, "',' oder Klammer erwartet");
            }
        }
        const size_t start = pos;
        while (pos < t_.size() && std::string_view(",}] \t\r\n/").find(t_[pos]) == std::string_view::npos) ++pos;
        if (pos == start) fail(pos, "Wert erwartet");
        return pos;
    }

    const std::string& t_;
};

bool containerOnLines(const nlohmann::json& v) {
    for (const auto& e : v)
        if (e.is_structured() && !e.empty()) return true;
    return false;
}

} // namespace

std::string formatJsonValue(const nlohmann::json& value, const std::string& indent) {
    if (!value.is_structured()) return value.dump();
    const bool object = value.is_object();
    if (value.empty()) return object ? "{}" : "[]";
    std::string out;
    if (!containerOnLines(value)) {
        out = object ? "{ " : "[";
        bool first = true;
        for (auto it = value.begin(); it != value.end(); ++it, first = false) {
            if (!first) out += ", ";
            if (object) out += nlohmann::json(it.key()).dump() + ": ";
            out += it->dump();
        }
        return out + (object ? " }" : "]");
    }
    const std::string inner = indent + "  ";
    out = object ? "{\n" : "[\n";
    bool first = true;
    for (auto it = value.begin(); it != value.end(); ++it, first = false) {
        if (!first) out += ",\n";
        out += inner;
        if (object) out += nlohmann::json(it.key()).dump() + ": ";
        out += formatJsonValue(*it, inner);
    }
    return out + "\n" + indent + (object ? "}" : "]");
}

JsonTextEdit jsonEditFor(const std::string& text, const nlohmann::json::json_pointer& ptr, const nlohmann::json& value) {
    Scanner s(text);
    const auto tokens = pointerTokens(ptr);
    if (tokens.empty()) throw std::runtime_error("ganze Datei ersetzen geht nicht");
    const Scanner::Result r = s.locate(0, tokens, 0);
    if (r.found) {
        const std::string old = text.substr(r.begin, r.end - r.begin);
        // Same value (e.g. 0.40 vs 0.4): keep the original spelling.
        try {
            if (nlohmann::json::parse(old, nullptr, true, true) == value) return {r.begin, r.end, old};
        } catch (...) {
        }
        return {r.begin, r.end, formatJsonValue(value, s.indentOf(r.begin))};
    }
    const Scanner::Missing& m = r.missing;
    const std::string member = nlohmann::json(m.key).dump() + ": ";
    if (m.lastEnd == 0) // empty object
        return {m.open + 1, m.open + 1, " " + member + formatJsonValue(value, s.indentOf(m.open)) + " "};
    const std::string indent = s.indentOf(m.firstKey);
    const bool sameLine = s.lineStart(m.firstKey) == s.lineStart(m.open);
    const std::string sep = sameLine ? ", " : ",\n" + indent;
    return {m.lastEnd, m.lastEnd, sep + member + formatJsonValue(value, indent)};
}

std::string applyJsonEdits(const std::string& text, std::vector<JsonTextEdit> edits) {
    std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.begin > b.begin; });
    std::string out = text;
    for (const JsonTextEdit& e : edits) out.replace(e.begin, e.end - e.begin, e.replacement);
    return out;
}

std::string describeJsonEdits(const std::string& text, std::vector<JsonTextEdit> edits, const std::string& fileName) {
    std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.begin < b.begin; });
    std::string out;
    const auto lines = [](const std::string& block, const char* prefix) {
        std::string r;
        size_t pos = 0;
        while (pos <= block.size()) {
            const size_t nl = block.find('\n', pos);
            r += prefix + block.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos) + "\n";
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        return r;
    };
    for (const JsonTextEdit& e : edits) {
        if (text.compare(e.begin, e.end - e.begin, e.replacement) == 0) continue; // unchanged
        const size_t nl = e.begin == 0 ? std::string::npos : text.rfind('\n', e.begin - 1);
        const size_t ls = nl == std::string::npos ? 0 : nl + 1;
        size_t le = text.find('\n', e.end);
        if (le == std::string::npos) le = text.size();
        const size_t line = 1 + static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<long>(ls), '\n'));
        out += fileName + ":" + std::to_string(line) + "\n";
        out += lines(text.substr(ls, le - ls), "- ");
        out += lines(text.substr(ls, e.begin - ls) + e.replacement + text.substr(e.end, le - e.end), "+ ");
    }
    return out;
}

int runJsonEditTest(const std::vector<std::string>& files) {
    int failures = 0;
    for (const std::string& name : files) {
        const std::string text = paths::readText(paths::asset(name));
        const nlohmann::json doc = nlohmann::json::parse(text, nullptr, true, true);
        std::vector<std::pair<nlohmann::json::json_pointer, nlohmann::json>> leaves;
        const auto walk = [&](auto&& self, const nlohmann::json& v, const nlohmann::json::json_pointer& p) -> void {
            if (!v.is_structured() || v.empty()) {
                leaves.emplace_back(p, v);
                return;
            }
            if (v.is_object())
                for (auto it = v.begin(); it != v.end(); ++it) self(self, *it, p / it.key());
            else
                for (size_t i = 0; i < v.size(); ++i) self(self, v[i], p / i);
        };
        walk(walk, doc, nlohmann::json::json_pointer());
        int same = 0, changed = 0;
        const auto check = [&](const nlohmann::json::json_pointer& p, const nlohmann::json& value, bool expectSame) {
            try {
                const std::string out = applyJsonEdits(text, {jsonEditFor(text, p, value)});
                if (expectSame) {
                    if (out != text) throw std::runtime_error("Text verändert");
                    ++same;
                    return;
                }
                nlohmann::json want = doc;
                want[p] = value;
                if (nlohmann::json::parse(out, nullptr, true, true) != want) throw std::runtime_error("falsches Ergebnis");
                ++changed;
            } catch (const std::exception& e) {
                if (++failures <= 20) log::error("{}{}: {}", name, p.to_string(), e.what());
            }
        };
        // Every leaf unchanged (cheap); changes on a spread subset (each costs a copy and a parse of the file).
        const size_t stride = std::max<size_t>(1, leaves.size() / 800);
        for (size_t i = 0; i < leaves.size(); ++i) {
            const auto& [p, v] = leaves[i];
            check(p, v, true);
            if (i % stride != 0) continue;
            if (v.is_number_integer()) check(p, v.get<long long>() + 7, false);
            else if (v.is_number()) check(p, v.get<double>() * 1.5 + 0.25, false);
            else if (v.is_string()) check(p, v.get<std::string>() + " x", false);
            else if (v.is_boolean()) check(p, !v.get<bool>(), false);
        }
        // A missing member is appended to its object (the parent of the first object leaf).
        for (const auto& [p, v] : leaves) {
            if (p.empty() || !doc.at(p.parent_pointer()).is_object()) continue;
            check(p.parent_pointer() / "neuerTestwert", nlohmann::json{{"a", 1}, {"b", {1, 2}}}, false);
            break;
        }
        log::info("{}: {} Werte unverändert, {} geändert geprüft", name, same, changed);
    }
    log::info("JSON-Edit-Test: {}", failures ? std::to_string(failures) + " Fehler" : std::string("alles korrekt"));
    return failures;
}

} // namespace game
