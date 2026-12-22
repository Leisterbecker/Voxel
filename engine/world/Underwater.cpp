// Below the water surface (D-U1, docs/UNDERWATER.md): bed of rivers, lakes and the sea. Part of WorldGenerator, data in
// assets/underwater.json. worldgen decides where water is and how high it stands (planet map, hydrology); this file
// shapes and dresses what lies below the surface.
#include "world/WorldGenerator.hpp"

#include <array>
#include <nlohmann/json.hpp>
#include <string>

namespace vox {

void WorldGenerator::loadUnderwater(const nlohmann::json& uw) {
    const auto bed = uw.at("bed");
    riverbedMat_ = mats_.id(bed.at("river").get<std::string>());
    lakebedMat_ = mats_.id(bed.at("lake").get<std::string>());
    // Bed below the sea and other water per surface biome; micro-biomes (patches) take their biome's bed unless named.
    const MaterialId fallback = mats_.id(bed.at("default").get<std::string>());
    const auto byBiome = bed.value("biomes", nlohmann::json::object());
    for (const auto& [name, mat] : byBiome.items()) {
        bool known = false;
        for (const SurfaceBiome& s : surface_) known |= s.name == name;
        if (!known) throw std::runtime_error("underwater.json: unknown biome " + name);
    }
    for (SurfaceBiome& s : surface_) {
        const std::string& own = s.name;
        const std::string* key = byBiome.contains(own) ? &own : (s.parent >= 0 ? &surface_[s.parent].name : nullptr);
        s.underwater = key && byBiome.contains(*key) ? mats_.id(byBiome[*key].get<std::string>()) : fallback;
    }

    // Water as a medium (D-R19).
    const auto& media = uw.at("media");
    const auto medium = [&](const std::string& name) {
        const auto& t = media.at("types");
        if (!t.contains(name)) throw std::runtime_error("underwater.json: unknown medium " + name);
        const auto rgb = [&](const char* key) {
            const auto v = t[name].at(key).get<std::array<float, 3>>();
            return glm::max(vec3(v[0], v[1], v[2]), vec3(1e-4f));
        };
        return WaterMedium{rgb("absorb"), rgb("scatter")};
    };
    mediumByKind_[0] = medium(media.at("sea").get<std::string>());
    mediumByKind_[1] = medium(media.at("river").get<std::string>());
    mediumByKind_[2] = medium(media.at("lake").get<std::string>());
    mediumByBiome_.assign(surface_.size(), std::nullopt);
    const auto special = media.value("biomes", nlohmann::json::object());
    for (const auto& [name, type] : special.items()) {
        bool known = false;
        for (size_t i = 0; i < surface_.size(); ++i) {
            const SurfaceBiome& s = surface_[i];
            const bool own = s.name == name;
            known |= own;
            const bool inherits = s.parent >= 0 && surface_[s.parent].name == name && !special.contains(s.name);
            if (own || inherits) mediumByBiome_[i] = medium(type.get<std::string>());
        }
        if (!known) throw std::runtime_error("underwater.json: unknown biome " + name);
    }
}

WorldGenerator::WaterColumn WorldGenerator::waterAt(double x, double z) const {
    const ClimateInfo c = climateAt(x, z);
    WaterColumn w{c.height, c.water, mediumByKind_[std::min<int>(c.waterKind, 2)]};
    if (c.waterKind == 0) return w; // the sea is the same along all coasts
    for (const int biome : {c.surfaceBiome, c.biome}) // special biomes (bog, shore) first, then the climate
        if (biome >= 0 && mediumByBiome_[biome]) {
            w.medium = *mediumByBiome_[biome];
            break;
        }
    return w;
}

} // namespace vox
