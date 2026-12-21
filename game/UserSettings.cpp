#include "UserSettings.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <fstream>

namespace game {

using namespace vox;

UserSettings::UserSettings(bool enabled) : enabled_(enabled), file_(paths::assetRoot().parent_path() / "user" / "settings.json") {
    if (!enabled_ || !std::filesystem::exists(file_)) return;
    try {
        data_ = nlohmann::json::parse(paths::readText(file_), nullptr, true, true);
        if (!data_.is_object()) data_ = nlohmann::json::object();
        log::info("Persoenliche Einstellungen aus {}", file_.string());
    } catch (const std::exception& e) {
        log::warn("Persoenliche Einstellungen {} unlesbar, werden neu geschrieben: {}", file_.string(), e.what());
        data_ = nlohmann::json::object();
    }
}

const nlohmann::json* UserSettings::section(const std::string& name) const {
    const auto it = data_.find(name);
    return it != data_.end() && it->is_object() ? &*it : nullptr;
}

void UserSettings::store(const std::string& name, const nlohmann::json& value) {
    if (!enabled_ || (data_.contains(name) && data_[name] == value)) return;
    data_[name] = value;
    try {
        std::filesystem::create_directories(file_.parent_path());
        // Write a temporary file and rename it, so a crash never leaves a half-written file.
        const std::filesystem::path tmp = file_.string() + ".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out << data_.dump(2) << '\n';
            if (!out) throw std::runtime_error("Schreiben fehlgeschlagen");
        }
        std::filesystem::rename(tmp, file_);
    } catch (const std::exception& e) {
        log::warn("Persoenliche Einstellungen {} nicht gespeichert: {}", file_.string(), e.what());
        enabled_ = false; // do not retry every second
    }
}

} // namespace game
