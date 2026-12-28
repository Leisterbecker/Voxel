#include <algorithm>
#include "world/Materials.hpp"

#include "core/Log.hpp"

#include <cmath>
#include <format>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

namespace {
float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
} // namespace

vec3 srgbHexToLinear(const std::string& hex) {
    std::string h = hex[0] == '#' ? hex.substr(1) : hex;
    if (h.size() != 6) throw std::runtime_error("Invalid color: " + hex);
    const unsigned v = std::stoul(h, nullptr, 16);
    return {srgbToLinear(((v >> 16) & 0xFF) / 255.0f), srgbToLinear(((v >> 8) & 0xFF) / 255.0f),
            srgbToLinear((v & 0xFF) / 255.0f)};
}

MaterialRegistry::MaterialRegistry() {
    MaterialDef air;
    air.name = "air";
    air.flags = 0;
    defs_.push_back(air);
    flags_.push_back(0);
    byName_["air"] = AIR;
}

void MaterialRegistry::loadFromJson(const nlohmann::json& j) {
    for (const auto& m : j.at("materials")) {
        MaterialDef def;
        def.name = m.at("name").get<std::string>();
        def.color = srgbHexToLinear(m.at("color").get<std::string>());
        def.variation = m.value("variation", def.variation);
        def.emissive = m.value("emissive", 0.0f);
        def.nightGlow = m.value("nightGlow", 0.0f);
        def.tint = m.value("tint", def.tint);
        def.sway = m.value("sway", 0.0f);
        def.acoustic = m.value("acoustic", std::string());
        def.flags = 0;
        const std::string type = m.value("type", "solid");
        if (type == "solid") def.flags |= MAT_SOLID;
        else if (type == "clear") def.flags |= MAT_SOLID | MAT_CLEAR; // D-H34
        else if (type == "liquid") def.flags |= MAT_LIQUID;
        else if (type == "plant") def.flags |= MAT_PLANT;
        else throw std::runtime_error("Unknown material type: " + type);
        if (def.emissive > 0.0f) def.flags |= MAT_EMISSIVE;
        if (m.value("blades", false)) def.flags |= MAT_BLADES;
        if (m.value("bark", false)) def.flags |= MAT_BARK;
        if (m.value("closes", false)) def.flags |= MAT_CLOSES;
        if (const std::string anim = m.value("animate", std::string()); anim == "fall") def.flags |= MAT_FALL;
        else if (anim == "foam") def.flags |= MAT_FOAM;
        else if (anim == "lava") def.flags |= MAT_MOLTEN;
        else if (anim == "lavafall") def.flags |= MAT_MOLTEN | MAT_FALL;
        else if (!anim.empty()) throw std::runtime_error("Unknown material animation: " + anim);
        if (const std::string fr = m.value("freeze", std::string()); fr == "still") def.flags |= MAT_FREEZES;
        else if (fr == "flow") def.flags |= MAT_FLOWS;
        else if (fr == "icicle") def.flags |= MAT_ICICLE;
        else if (!fr.empty()) throw std::runtime_error("Unknown freeze type: " + fr);
        if (m.contains("season")) {
            // A named curve from "seasons" or inline keys [[phase, "#hex" | "base"], ...] (D-R11).
            // A named curve may give a reference color: its key colors are then scaled by the brightness of this
            // material relative to the reference, so light and dark variants of a species stay apart.
            const nlohmann::json* keys = &m["season"];
            const nlohmann::json* foliage = m.contains("foliage") ? &m["foliage"] : nullptr;
            const nlohmann::json* dry = m.contains("dry") ? &m["dry"] : nullptr;
            float scale = 1.0f;
            if (keys->is_string()) {
                const std::string curve = keys->get<std::string>();
                if (!j.contains("seasons") || !j["seasons"].contains(curve))
                    throw std::runtime_error("Unknown season curve: " + curve + " (material " + def.name + ")");
                const auto& c = j["seasons"][curve];
                keys = &c.at("keys");
                if (!foliage && c.contains("foliage")) foliage = &c["foliage"];
                if (!dry && c.contains("dry")) dry = &c["dry"];
                if (c.contains("ref")) {
                    auto lum = [](vec3 v) { return 0.2126f * v.r + 0.7152f * v.g + 0.0722f * v.b; };
                    scale = lum(def.color) / std::max(lum(srgbHexToLinear(c["ref"].get<std::string>())), 1e-4f);
                }
            }
            for (const auto& k : *keys) {
                const std::string c = k.at(1).get<std::string>();
                def.season.push_back({k.at(0).get<float>(), c == "base" ? def.color : srgbHexToLinear(c) * scale});
            }
            if (def.season.size() > 4) throw std::runtime_error("More than 4 season keys: " + def.name);
            std::sort(def.season.begin(), def.season.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            if (foliage) {
                // Deciduous leaves (D-R12): [leaf-out start, leaf-out end, leaf fall start, leaf fall end] as phases.
                if (!foliage->is_array() || foliage->size() != 4)
                    throw std::runtime_error("foliage needs 4 phases: " + def.name);
                for (int k = 0; k < 4; ++k) def.foliage[k] = foliage->at(k).get<float>();
                if (!(def.foliage.x <= def.foliage.y && def.foliage.y <= def.foliage.z && def.foliage.z <= def.foliage.w))
                    throw std::runtime_error("foliage phases must ascend: " + def.name);
                def.flags |= MAT_DECIDUOUS;
            }
            // Grass (D-R14): the color of dry, resting grass, scaled like the keys.
            if (dry) def.dry = vec4(srgbHexToLinear(dry->get<std::string>()) * scale, 1.0f);
        }
        if (m.contains("blossom")) {
            const auto& b = m["blossom"];
            const float share = std::clamp(b.value("share", 0.6f), 0.0f, 0.99f), plants = std::clamp(b.value("plants", 1.0f), 0.0f, 1.0f);
            def.blossom = vec4(srgbHexToLinear(b.at("color").get<std::string>()), share + std::round(plants * 100.0f));
        }
        if (m.value("acoustic", std::string()) == "foliage" && (def.flags & MAT_PLANT) == 0) def.flags |= MAT_FOLIAGE;
        if (byName_.contains(def.name)) throw std::runtime_error("Duplicate material: " + def.name);
        if (defs_.size() >= 0xFFFF) throw std::runtime_error("Too many materials");
        byName_[def.name] = static_cast<MaterialId>(defs_.size());
        flags_.push_back(def.flags);
        defs_.push_back(std::move(def));
    }
    log::info("Loaded {} materials", defs_.size() - 1);
}

MaterialId MaterialRegistry::id(const std::string& name) const {
    auto it = byName_.find(name);
    if (it == byName_.end()) throw std::runtime_error("Unknown material: " + name);
    return it->second;
}

MaterialId MaterialRegistry::find(const std::string& name) const {
    auto it = byName_.find(name);
    return it == byName_.end() ? AIR : it->second;
}

MaterialId MaterialRegistry::addColorMaterial(const std::string& baseName, vec3 linearColor) {
    // Quantize so identical palette colors share one material.
    const int r = static_cast<int>(std::round(linearColor.r * 1023.0f));
    const int g = static_cast<int>(std::round(linearColor.g * 1023.0f));
    const int b = static_cast<int>(std::round(linearColor.b * 1023.0f));
    const std::string key = std::format("{}#{}_{}_{}", baseName, r, g, b);
    if (auto it = byName_.find(key); it != byName_.end()) return it->second;
    MaterialDef def = defs_[id(baseName)];
    def.name = key;
    def.color = linearColor;
    byName_[key] = static_cast<MaterialId>(defs_.size());
    flags_.push_back(def.flags);
    defs_.push_back(std::move(def));
    return static_cast<MaterialId>(defs_.size() - 1);
}

std::vector<GpuSeason> MaterialRegistry::seasonData() const {
    std::vector<GpuSeason> out(defs_.size());
    for (size_t i = 0; i < defs_.size(); ++i) {
        for (int k = 0; k < 4; ++k) {
            const auto& s = defs_[i].season;
            out[i].key[k] = k < static_cast<int>(s.size()) ? vec4(s[k].second, s[k].first) : vec4(0.0f, 0.0f, 0.0f, -1.0f);
        }
        out[i].foliage = (defs_[i].flags & MAT_DECIDUOUS) != 0 ? defs_[i].foliage : vec4(-1.0f);
        out[i].dry = defs_[i].dry;
        out[i].blossom = defs_[i].blossom;
    }
    return out;
}

float foliageAmount(vec4 w, float p) {
    if (w.x < 0.0f) return 1.0f;
    p -= std::floor(p);
    auto ramp = [](float a, float b, float x) { return b > a ? std::clamp((x - a) / (b - a), 0.0f, 1.0f) : (x >= a ? 1.0f : 0.0f); };
    return ramp(w.x, w.y, p) * (1.0f - ramp(w.z, w.w, p));
}

std::vector<GpuMaterial> MaterialRegistry::gpuData() const {
    std::vector<GpuMaterial> out;
    out.reserve(defs_.size());
    for (const auto& d : defs_)
        // A trace of emission marks materials that can glow at night, so their light boxes are collected by day too.
        out.push_back({vec4(d.color, d.variation),
                       vec4(d.nightGlow > 0.0f ? 1e-5f : d.emissive, static_cast<float>(d.flags & MAT_CLEAR ? d.flags | MAT_LIQUID : d.flags), d.tint, d.sway)});
    return out;
}

} // namespace vox
