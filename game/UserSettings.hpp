#pragma once
// Personal settings that survive a restart (D-T8): user/settings.json next to assets/, not in git, one JSON object per
// section ("map", ...). Only interactive runs read and write it, so scripts, scenes and screenshots stay reproducible.
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

namespace game {

class UserSettings {
public:
    // enabled = false: nothing is read or written (automated runs).
    explicit UserSettings(bool enabled);

    bool enabled() const { return enabled_; }
    const std::filesystem::path& file() const { return file_; }
    // The stored section, or null if there is none.
    const nlohmann::json* section(const std::string& name) const;
    // Stores a section and writes the file if the value changed.
    void store(const std::string& name, const nlohmann::json& value);

private:
    bool enabled_;
    std::filesystem::path file_;
    nlohmann::json data_ = nlohmann::json::object();
};

} // namespace game
