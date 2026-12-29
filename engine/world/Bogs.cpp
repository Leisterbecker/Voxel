// Kinds of mires (D-G48): the hydrology says where the ground is wet (silted basins, moors on gentle ground, valley floors);
// climate and region decide which mire grows there, and each kind has its own shape.
//   raised bog   a dome of peat moss above its surroundings, pools in rings around the crown, a wet moat at the foot
//   string bog   aapa mire of the north: low ridges along the contour lines, strips of water behind each of them
//   palsa mire   mounds of frozen peat with torn flanks, thaw pools between them
//   fen          level, fed by ground water: sedges, reed, alder carr
//   blanket bog  peat over whole hills in cool wet climates near the sea, cut by gullies down to the bare peat
// Pools keep D-G3 (no water above lower dry ground) by construction: the ground is stepped along the contours of one
// smooth height, a pool lies on its step behind a ridge that is higher than its water, the next step begins above it.
// Settings: worldgen.json "bogs", biomes: micro-biomes of the wetland.
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

using glm::smoothstep;

namespace vox {

void WorldGenerator::loadBogs(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex) {
    BogParams& p = bogs_;
    p.enabled = planet_ && def.value("enabled", false) && wetlandBiome_ >= 0;
    if (!p.enabled) return;
    const auto biome = [&](const char* key) { return biomeIndex(def.at("biomes").at(key).get<std::string>()); };
    p.raised = biome("raised"), p.string = biome("string"), p.palsa = biome("palsa"), p.fen = biome("fen"), p.carr = biome("carr");
    p.blanket = biome("blanket"), p.gully = biome("gully");
    const auto v2 = [&](const char* key, vec2 d) { return def.contains(key) ? vec2(def[key][0].get<float>(), def[key][1].get<float>()) : d; };
    const auto extra = [&](const char* key) { return def["biomes"].contains(key) ? biome(key) : p.fen; }; // D-G58
    p.reed = extra("reed"), p.sedge = extra("sedge"), p.sawSedge = extra("sawSedge"), p.brownMoss = extra("brownMoss"), p.moorGrass = extra("moorGrass");
    p.willow = extra("willow"), p.iris = extra("iris"), p.orchid = extra("orchid");
    if (def["biomes"].contains("island")) p.island = biome("island");
    p.raisedHumidity = def.value("raisedHumidity", p.raisedHumidity);
    p.stringMean = def.value("stringMean", p.stringMean), p.palsaMean = def.value("palsaMean", p.palsaMean);
    p.dome = v2("dome", p.dome), p.mound = v2("mound", p.mound), p.gullyDepth = v2("gullyDepth", p.gullyDepth);
}

bool WorldGenerator::bogForm(const Raw& r, double x, double z, const Hydrology::Sample& hs, float h, BogForm& out) const {
    const BogParams& p = bogs_;
    out = {wetlandBiome_, h, -1e30f};
    const float inside = hs.wetInside * voxelSize_; // m from the edge
    if (!p.enabled || hs.wet <= 0.45f || hs.ground <= -1e29f || inside < 7.0f) return false; // small wet spots stay plain wetland
    const float mpv = 1.0f / voxelSize_;
    const auto n = [&](float scale, u64 seed) { return vnoiseTurned(x, z, scale * mpv, seed); };

    // --- Kind: one per region of some kilometers, forms fade out where it changes --------------------------------------
    const float region = n(6500.0f, 0xB060) + 0.3f * n(1700.0f, 0xB061);
    const float mean = r.tSea - lapseVox_ * std::max(hs.ground, 0.0f);
    const float humidity = r.precip / (20.0f * std::max(mean, 0.0f) + 200.0f);
    float cold = (p.stringMean + 1.6f * region - mean) / 1.5f, frozen = (p.palsaMean + 1.6f * region - mean) / 1.5f;
    float rainy = (humidity - p.raisedHumidity - 1.0f * region) / 0.3f;
    FenSite fen; // a basin with ground water (D-G58): peat moss domes only in the heart of some of them
    const bool basin = fenAt(x, z, fen) && std::abs(hs.ground - fen.floor) * voxelSize_ < 15.0f; // the hydrology may have raised the whole basin
    if (basin) {
        const float heart = fen.fen->radius > 500.0f ? 2.0f * (n(1500.0f, 0xB077) - 0.6f) - 2.5f * (1.0f - smoothstep(80.0f, 196.0f, inside + 25.0f * n(170.0f, 0xB076))) : -1.0f;
        rainy = glm::mix(rainy, std::min(rainy, heart), fen.in), cold = glm::mix(cold, std::min(cold, -1.0f), fen.in);
    }
    enum { Fen, Raised, String, Palsa } kind = Fen;
    float sure = 1.0f; // 0 at the border to another kind
    if (frozen > 0.0f) kind = Palsa, sure = frozen;
    else if (cold > 0.0f) kind = String, sure = std::min(cold, -frozen);
    else {
        kind = rainy > 0.0f ? Raised : Fen;
        sure = std::min(std::abs(rainy), -cold);
    }
    sure = smoothstep(0.0f, 0.6f, sure);

    const float slope = glm::length(hs.gradient);
    const bool open = hs.water <= -1e29f && hs.river <= 0.0f; // not in the bed or on the bank of other water
    float w = smoothstep(7.0f, 24.0f, inside) * (1.0f - std::min(3.0f * hs.river, 1.0f));
    const float base = hs.ground * voxelSize_; // m, the ground without its small bumps

    // Ground stepped along the contours of `height` (m): on each step a ridge, then lawn or a pool (`where` > 0 = depth 0..1).
    // Away from the pools (`where` < -0.12) the ground is the smooth height itself.
    const auto stepped = [&](float height, float step, float share, float ridge, float where, float deepest, float& water) {
        const float k = std::floor(height / step), f = height / step - k;
        const float level = (k + 0.55f) * step;
        float g = std::max(height, level + 0.07f);
        if (f < share) g += ridge * std::sin(3.14159f * f / share);
        g = glm::mix(height, g, smoothstep(-0.4f, -0.12f, where));
        const float depth = std::clamp(4.0f * where, 0.0f, 1.0f) * deepest * std::min(6.0f * (f - share), 1.0f) * std::min(9.0f * (0.97f - f), 1.0f);
        if (depth > 0.12f) water = level, g = level - depth;
        return g;
    };
    float height = base, ground = base, water = -1e30f;
    const float tuft = 0.5f * n(2.6f, 0xB062) + 0.5f * n(1.3f, 0xB063);
    switch (kind) {
    case Raised: {
        out.biome = p.raised;
        const float crown = smoothstep(12.0f, 95.0f, inside);
        const float dome = glm::mix(p.dome.x, p.dome.y, std::clamp(0.5f + 0.5f * n(900.0f, 0xB064), 0.0f, 1.0f));
        height += sure * crown * (dome + 0.7f * n(80.0f, 0xB065) + 0.24f * n(26.0f, 0xB066));
        const float where = n(105.0f, 0xB067) + 0.55f * n(21.0f, 0xB068) - 0.3f - 1.5f * (1.0f - smoothstep(45.0f, 75.0f, inside)) - 20.0f * std::max(slope - 0.05f, 0.0f) - 2.0f * (1.0f - sure);
        ground = stepped(height, 0.24f, 0.36f, 0.14f, open ? where : -1.0f, 1.7f, water);
        if (water <= -1e29f) ground += 0.26f * std::max(tuft, 0.0f) * crown;
        if (inside < 17.0f + 6.0f * n(30.0f, 0xB075)) out.biome = p.carr, ground -= 0.25f * sure * w; // the wet moat at the foot
        break;
    }
    case String: {
        out.biome = p.string;
        height += (0.3f * n(64.0f, 0xB069) + 0.09f * n(19.0f, 0xB06A)) * w;
        const float where = n(150.0f, 0xB06B) + 0.45f * n(27.0f, 0xB06C) + 0.1f - 1.5f * (1.0f - smoothstep(20.0f, 38.0f, inside)) - 16.0f * std::max(slope - 0.045f, 0.0f) - 2.0f * (1.0f - sure);
        ground = stepped(height, 0.3f, 0.38f, 0.42f, open ? where : -1.0f, 0.8f, water);
        if (water <= -1e29f) ground += 0.15f * std::max(tuft, 0.0f);
        break;
    }
    case Palsa: {
        out.biome = p.palsa;
        const float m = n(47.0f, 0xB06D) + 0.42f * n(17.0f, 0xB06E);
        height += 0.2f * n(70.0f, 0xB06F) * w;
        const float where = -1.6f * m - 0.3f - 1.5f * (1.0f - smoothstep(20.0f, 38.0f, inside)) - 16.0f * std::max(slope - 0.05f, 0.0f) - 2.0f * (1.0f - sure);
        ground = stepped(height, 0.42f, 0.24f, 0.16f, open ? where : -1.0f, 1.1f, water);
        if (water <= -1e29f) {
            const float tall = glm::mix(p.mound.x, p.mound.y, std::clamp(0.5f + 0.6f * n(260.0f, 0xB070), 0.0f, 1.0f));
            ground += sure * w * tall * (smoothstep(0.14f, 0.3f, m) + 0.18f * smoothstep(0.3f, 0.75f, m)) * (1.0f + 0.1f * n(5.0f, 0xB071)) + 0.12f * std::max(tuft, 0.0f);
        }
        break;
    }
    case Fen: {
        if (basin && fen.in > 0.2f) {
            float reedy;
            out.biome = fenBiome(x, z, fen, inside, &reedy);
            // Broad shallow hollows with open water: shares of a level floor, further in than the belt of the margin.
            w *= smoothstep(3.0f, 12.0f, hs.waterDist * voxelSize_); // the banks of brooks stay as the hydrology built them
            const float reach = std::clamp(0.12f * fen.fen->radius, 14.0f, 45.0f);
            const float where = n(150.0f, 0xB078) + 0.4f * n(36.0f, 0xB079) + 0.12f * n(9.0f, 0xB07A) - 0.52f + 0.27f * smoothstep(0.0f, 0.35f, reedy) -
                                1.5f * (1.0f - smoothstep(reach, reach + 20.0f, inside)) - 30.0f * std::max(slope - 0.02f, 0.0f) - 2.0f * (1.0f - sure);
            height += 0.1f * n(33.0f, 0xB07B) * w;
            ground = stepped(height, 0.34f, 0.2f, 0.12f, open ? where : -1.0f, 1.5f, water);
            // The shores belong to reed and sedges. No biome may decide where the water ends: its border would cut the pool open (D-G3).
            if (where > -0.16f && (out.biome == p.carr || out.biome == p.willow || out.biome == p.moorGrass)) out.biome = reedy > 0.1f ? p.reed : p.sedge;
            if (water <= -1e29f) ground += (out.biome == p.sedge || out.biome == p.moorGrass ? 0.26f : 0.12f) * std::max(tuft, 0.0f);
            break;
        }
        out.biome = n(210.0f, 0xB072) + 0.35f * n(60.0f, 0xB073) > 0.22f ? p.carr : p.fen;
        ground += 0.1f * n(28.0f, 0xB074) + 0.14f * std::max(tuft, 0.0f);
        break;
    }
    }
    if (water > -1e29f && w > 0.95f) {
        out.water = water * mpv, out.height = ground * mpv;
    } else {
        if (water > -1e29f) ground = water + 0.08f; // too close to the border for open water
        out.height = glm::mix(h, ground * mpv, w);
    }
    return true;
}

void WorldGenerator::blanketGullies(double x, double z, float slope, float& h, int& biome) const {
    const BogParams& p = bogs_;
    if (!p.enabled || rootBiome(biome) != p.blanket || slope > 0.45f) return;
    const float mpv = 1.0f / voxelSize_;
    const auto n = [&](float scale, u64 seed) { return vnoiseTurned(x, z, scale * mpv, seed); };
    const float where = smoothstep(-0.25f, 0.1f, n(170.0f, 0xB080)) * (1.0f - smoothstep(0.3f, 0.45f, slope)); // torn stretches between whole ones
    if (where > 0.0f) {
        const float c = std::abs(n(31.0f, 0xB081) + 0.45f * n(11.0f, 0xB082) + 0.12f * n(3.6f, 0xB083));
        const float cut = where * (1.0f - smoothstep(0.09f, 0.22f, c));
        if (cut > 0.0f) {
            h -= glm::mix(p.gullyDepth.x, p.gullyDepth.y, std::clamp(0.5f + 0.6f * n(90.0f, 0xB084), 0.0f, 1.0f)) * cut * mpv;
            if (cut > 0.2f) biome = p.gully;
            return;
        }
    }
    h += 0.2f * std::max(0.5f * n(2.6f, 0xB085) + 0.5f * n(1.3f, 0xB086), 0.0f) * mpv;
}

} // namespace vox
