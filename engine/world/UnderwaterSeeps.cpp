// Gas vents of the methane seeps (D-U31). Data in assets/underwater.json → "sea.seepVents".
//
// underwater owns where gas leaves the sea floor of a methane seep (D-U30); the rendering area lets the bubbles rise
// (game/Bubbles, D-R23), reading the vents from `seepVentsNear`. One hashed candidate point per cell of `cell` m; it is a
// vent when the cell is drawn (`share`) and the floor there is the seep character, at least `inside` into it. A pure
// function of the seed, cheap enough to ask for a few dozen meters around the camera whenever it moves.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"

#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

void WorldGenerator::loadSeepVents(const nlohmann::json& sea) {
    auto& v = uw_.seepVents;
    v = UnderwaterDef::SeepVents{};
    if (!sea.contains("seepVents")) return;
    const auto& j = sea["seepVents"];
    v.enabled = j.value("enabled", true);
    v.cell = j.value("cell", 6.0) / voxelSize_;
    v.share = j.value("share", v.share);
    v.inside = j.value("inside", v.inside);
    if (j.contains("rate")) v.rate = vec2(j["rate"][0].get<float>(), j["rate"][1].get<float>());
    const std::string name = j.value("character", std::string("methanquelle"));
    for (size_t i = 0; i < uw_.sea.size(); ++i)
        if (uw_.sea[i].name == name) v.character = static_cast<int>(i);
    if (v.character < 0) throw std::runtime_error("underwater.json: sea.seepVents: unknown sea character " + name);
}

void WorldGenerator::seepVentsNear(dvec2 center, double radius, std::vector<SeepVent>& out) const {
    const auto& v = uw_.seepVents;
    if (!v.enabled || v.character < 0) return;
    const i64 x0 = static_cast<i64>(std::floor((center.x - radius) / v.cell)), x1 = static_cast<i64>(std::floor((center.x + radius) / v.cell));
    const i64 z0 = static_cast<i64>(std::floor((center.y - radius) / v.cell)), z1 = static_cast<i64>(std::floor((center.y + radius) / v.cell));
    for (i64 cz = z0; cz <= z1; ++cz)
        for (i64 cx = x0; cx <= x1; ++cx) {
            const u64 h = hash3(cx, 0, cz, 0x5EE9F);
            if (static_cast<float>(h & 0xffff) / 65536.0f >= v.share) continue;
            const double x = (static_cast<double>(cx) + 0.1 + 0.8 * static_cast<double>(hashCombine(h, 1) & 0xffff) / 65536.0) * v.cell;
            const double z = (static_cast<double>(cz) + 0.1 + 0.8 * static_cast<double>(hashCombine(h, 2) & 0xffff) / 65536.0) * v.cell;
            if (glm::length(dvec2(x, z) - center) > radius) continue;
            const ClimateInfo c = climateAt(x, z);
            if (c.waterKind != 0 || c.height >= seaLevel_) continue; // the sea only
            float inside = 0.0f;
            if (seaCharacter(x, z, 0.0f, seaLevel_ - c.height, &inside) != v.character || inside < v.inside) continue;
            const float u = static_cast<float>(hashCombine(h, 3) & 0xffff) / 65536.0f;
            out.push_back({dvec3(x, c.height, z), v.rate.x + (v.rate.y - v.rate.x) * u * u * u, hashCombine(h, 4)});
        }
}

} // namespace vox
