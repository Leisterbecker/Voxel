// Below the water surface (D-U1, docs/UNDERWATER.md): bed of rivers, lakes and the sea. Part of WorldGenerator, data in
// assets/underwater.json. worldgen decides where water is and how high it stands (planet map, hydrology); this file
// shapes and dresses what lies below the surface.
#include "world/WorldGenerator.hpp"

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
}

} // namespace vox
