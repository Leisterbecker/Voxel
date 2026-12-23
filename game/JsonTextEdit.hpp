#pragma once
// Edits single values in JSON text in place (D-T9): formatting, line and block comments and "//" fields stay as
// they are, only the characters of the edited value change. Used to write console patches (`set datei.pfad wert`)
// back into the asset files. Accepts the same comments as the asset loader (nlohmann::json with ignore_comments).
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace game {

struct JsonTextEdit {
    size_t begin = 0, end = 0; // replaced byte range of the original text
    std::string replacement;
};

// The edit that sets `ptr` to `value`: replaces an existing value (the last one if a key repeats, as the parser
// keeps the last), or appends a missing member to an existing parent object. Throws std::runtime_error if the
// parent does not exist or the text is not valid JSON on the way.
JsonTextEdit jsonEditFor(const std::string& text, const nlohmann::json::json_pointer& ptr, const nlohmann::json& value);
// Applies edits (non-overlapping, any order).
std::string applyJsonEdits(const std::string& text, std::vector<JsonTextEdit> edits);
// Human-readable diff of the edits: per edit the 1-based line, old and new lines ("- " / "+ ").
std::string describeJsonEdits(const std::string& text, std::vector<JsonTextEdit> edits, const std::string& fileName);
// Formats a value like hand-written JSON: ", " and ": " separators; objects and arrays that contain objects or
// arrays on several lines, indented below `indent`.
std::string formatJsonValue(const nlohmann::json& value, const std::string& indent);

// Self-test over the given files (`--json-edit-test`): every leaf set to itself must give identical text, every
// number set to another value must change exactly that value. Returns the number of failures (logged).
int runJsonEditTest(const std::vector<std::string>& files);

} // namespace game
