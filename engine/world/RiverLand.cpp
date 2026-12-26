// Which land lies along the great rivers and on flat shores (D-G47): sand banks in the bends, willow woods on the banks,
// reed or papyrus in the fresh part of a delta, salt marsh or mangroves where the tide comes in. The climate zones
// (planet.biomes.zones) swap these biomes for their relatives of other climates. Settings: worldgen.json "riverLand".
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>

using glm::smoothstep;

namespace vox {

float WorldGenerator::marshCoast(double x, double z, const Raw& r) const {
    if (riverLand_.marshShare <= 0.0f || r.rock.flats <= 0.0f || r.fjord > 0.2f || std::abs(r.coast) > 4.0f) return 0.0f;
    // Sheltered stretches of coasts with tidal flats, some kilometers long.
    const float n = vnoiseTurned(x, z, 7500.0f / voxelSize_, 0x3A51) + 0.3f * vnoiseTurned(x, z, 2100.0f / voxelSize_, 0x3A52);
    const float t = shareThreshold(riverLand_.marshShare);
    return std::min(1.6f * r.rock.flats, 1.0f) * smoothstep(t - 0.1f, t + 0.2f, n);
}

int WorldGenerator::riverLandBiome(double x, double z, float h, float water, const Raw& r, const GreatRivers::Site* s, int biome) const {
    const RiverLand& p = riverLand_;
    if (p.marsh < 0) return -1;
    const float mpv = 1.0f / voxelSize_;
    const float up = (h - seaLevel_) * voxelSize_; // m above the sea
    if (!s) {
        if (up < -0.7f || up > 1.6f || r.coast > 2.5f) return -1;
        return marshCoast(x, z, r) > 0.45f && up < 0.95f + 0.4f * vnoise(x, z, 45.0f * mpv, 0x3A53) ? p.marsh : -1;
    }
    if (std::find(p.frozen.begin(), p.frozen.end(), biome) != p.frozen.end()) return -1; // bare ice and rock keep their own banks
    const float off = s->dist - s->half; // m from the edge of the water
    const float ragged = vnoise(x, z, 34.0f * mpv, 0x3A54);
    if (s->kind == GreatRivers::Channel && s->half > 9.0f && off > -s->half) { // sand and gravel, dry most of the year
        const float above = (h - std::max(water, seaLevel_ + s->level * mpv)) * voxelSize_;
        const float width = 0.5f * s->half * std::max(s->inner, 0.0f) + (off < 0.0f ? s->half : 0.0f);
        if (off < width * (0.8f + 0.3f * ragged) && above > -0.4f && above < 1.1f + 0.35f * ragged && s->brine < 0.6f) return p.bar;
    }
    if (s->plain < 0.5f && s->fan < 0.5f) return -1;
    const float bank = s->kind == GreatRivers::None ? 1e9f : off;
    if (s->tidal > 0.5f && up < 2.4f && up > -1.3f) {
        const float brine = s->brine + 0.22f * vnoise(x, z, 520.0f * mpv, 0x3A55) + 0.08f * vnoise(x, z, 70.0f * mpv, 0x3A56);
        if (brine > 0.5f) return up < 1.35f + 0.35f * ragged ? p.marsh : -1; // the bars stay beach and dunes
        if (s->fan > 0.5f || brine > 0.25f) {
            if (up < 0.72f + 0.28f * vnoise(x, z, 130.0f * mpv, 0x3A57)) return p.delta;
            return bank < 90.0f + 60.0f * ragged ? p.bank : floodplainBiome_;
        }
    }
    // Willow and poplar stand where the flood comes every year, oak and elm further back.
    const float belt = std::clamp(1.1f * s->half, 25.0f, 170.0f) * (0.85f + 0.75f * vnoise(x, z, 420.0f * mpv, 0x3A58) + 0.2f * ragged);
    if (s->kind != GreatRivers::Oxbow ? bank < belt : bank < 16.0f + 9.0f * ragged) return p.bank;
    return -1;
}

} // namespace vox
