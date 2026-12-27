#include "world/WorldMap.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace vox {

namespace {

struct LayerInfo {
    const char* id;
    const char* label;
};
constexpr LayerInfo LAYERS[] = {
    {"biomes", "Biome"},         {"height", "Hoehe"},         {"temperature", "Temperatur"},
    {"humidity", "Feuchte"},     {"underground", "Untergrundbiome"}, {"caves", "Hoehlen-Querschnitt"},
    {"moisture", "Bodenfeuchte"}, {"soil", "Boden"},           {"aspect", "Exposition"},
    {"region", "Landschaftsraeume"}, {"stands", "Waldbestaende"},     {"rock", "Gestein"},
    {"position", "Lage am Hang"},
};

struct Stop {
    float t;
    vec3 c;
};

vec3 ramp(const Stop* stops, int n, float t) {
    if (t <= stops[0].t) return stops[0].c;
    for (int i = 1; i < n; ++i)
        if (t <= stops[i].t) return glm::mix(stops[i - 1].c, stops[i].c, (t - stops[i - 1].t) / (stops[i].t - stops[i - 1].t));
    return stops[n - 1].c;
}

// Height above sea level in meters.
// Planet heights (A3): lowland to the highest ranges; the hillshade and contour lines carry the local relief.
constexpr Stop HEIGHT_STOPS[] = {{0.0f, {0.24f, 0.46f, 0.22f}},    {200.0f, {0.36f, 0.58f, 0.28f}},
                                 {300.0f, {0.55f, 0.70f, 0.34f}},  {380.0f, {0.78f, 0.78f, 0.44f}},
                                 {480.0f, {0.84f, 0.68f, 0.40f}},  {700.0f, {0.70f, 0.50f, 0.32f}},
                                 {1500.0f, {0.55f, 0.40f, 0.32f}}, {2500.0f, {0.74f, 0.74f, 0.74f}},
                                 {4000.0f, {1.0f, 1.0f, 1.0f}}};
constexpr Stop TEMP_STOPS[] = {{0.0f, {0.20f, 0.32f, 0.90f}}, {0.5f, {0.95f, 0.93f, 0.70f}}, {1.0f, {0.88f, 0.20f, 0.10f}}};
constexpr Stop HUMID_STOPS[] = {{0.0f, {0.78f, 0.56f, 0.30f}}, {0.5f, {0.55f, 0.80f, 0.45f}}, {1.0f, {0.15f, 0.40f, 0.85f}}};

// Site conditions (D-G5).
constexpr Stop MOIST_STOPS[] = {{0.0f, {0.85f, 0.70f, 0.40f}}, {0.4f, {0.70f, 0.78f, 0.45f}}, {0.7f, {0.30f, 0.62f, 0.45f}},
                                {1.0f, {0.10f, 0.30f, 0.70f}}};
const vec3 SOIL_COLORS[] = {{0.55f, 0.42f, 0.28f}, {0.92f, 0.82f, 0.52f}, {0.55f, 0.55f, 0.58f}, {0.25f, 0.18f, 0.12f}};
constexpr Stop POSITION_STOPS[] = {{-1.0f, {0.15f, 0.4f, 0.9f}}, {0.0f, {0.85f, 0.85f, 0.80f}}, {1.0f, {0.95f, 0.35f, 0.2f}}}; // D-G50
constexpr Stop ASPECT_STOPS[] = {{-1.0f, {0.95f, 0.65f, 0.25f}}, {0.0f, {0.85f, 0.85f, 0.80f}}, {1.0f, {0.25f, 0.40f, 0.75f}}};

const vec3 WATER_SHALLOW{0.25f, 0.55f, 0.75f}, WATER_DEEP{0.05f, 0.18f, 0.40f};
const vec3 VILLAGE{0.80f, 0.62f, 0.42f}, PATH{0.62f, 0.50f, 0.36f};
// Ground features (WorldGenerator column flags), colors as in the original --map.
const vec3 WALLOW{0.22f, 0.16f, 0.10f}, MUD{0.30f, 0.22f, 0.14f}, COBBLE{0.55f, 0.53f, 0.50f}, OLDPATH{0.62f, 0.52f, 0.38f},
    TRAIL{0.55f, 0.42f, 0.28f};

vec3 groundColor(vec3 c, u8 ground) {
    if (ground & 128) return WALLOW;
    if (ground & 64) return glm::mix(c, MUD, 0.7f);
    if (ground & 32) return COBBLE;
    if (ground & 16) return glm::mix(c, OLDPATH, 0.6f);
    if (ground & 4) return glm::mix(c, TRAIL, 0.7f);
    return c;
}
const vec3 ROCK{0.13f, 0.13f, 0.14f};

float contourInterval(double metersPerPixel) {
    if (metersPerPixel < 1.0) return 10.0f;
    if (metersPerPixel < 4.0) return 20.0f;
    if (metersPerPixel < 16.0) return 50.0f;
    return 100.0f;
}

vec3 gray(vec3 c) { return vec3((c.r + c.g + c.b) / 3.0f); }

vec3 liquidColor(const WorldGenerator& gen, const UndergroundBiome& u) {
    const vec3 lin = gen.materials().get(u.liquid).color;
    return glm::pow(glm::clamp(lin, 0.0f, 1.0f), vec3(1.0f / 2.2f)); // approximate sRGB
}

} // namespace

const char* mapLayerId(MapLayer layer) { return LAYERS[static_cast<int>(layer)].id; }
const char* mapLayerLabel(MapLayer layer) { return LAYERS[static_cast<int>(layer)].label; }

std::optional<MapLayer> parseMapLayer(const std::string& id) {
    for (int i = 0; i < static_cast<int>(MapLayer::Count); ++i)
        if (id == LAYERS[i].id) return static_cast<MapLayer>(i);
    return std::nullopt;
}

bool mapLayerUsesDepth(MapLayer layer) { return layer == MapLayer::Underground || layer == MapLayer::Caves; }

u64 MapLayerParams::key() const {
    u64 k = static_cast<u64>(layer) | (static_cast<u64>(contours) << 8);
    if (mapLayerUsesDepth(layer)) {
        k |= static_cast<u64>(absolute) << 9;
        const i64 q = static_cast<i64>(std::lround((absolute ? y : depth) * 2.0f));
        k = hash2(static_cast<i64>(k), q, 0x3A9);
    }
    return k;
}

void renderMapTile(const WorldGenerator& gen, const MapLayerParams& params, i64 x0, i64 z0, int size, int step,
                   u32* rgba) {
    const int n = size + 1; // one extra row/column for slopes and contour edges
    thread_local std::vector<MapSample> samples;
    samples.resize(static_cast<size_t>(n) * n);
    gen.sampleSurfaceGrid(x0, z0, n, n, step, samples.data());

    const float vs = gen.voxelSize();
    const float sea = gen.seaLevelVoxels();
    const double mpp = static_cast<double>(step) * vs;
    const float interval = contourInterval(mpp);
    const vec3 light = glm::normalize(vec3(-1.0f, 1.6f, -1.0f));

    // Depth layers: classify the section point of every pixel.
    thread_local std::vector<CaveSample> caves;
    if (mapLayerUsesDepth(params.layer)) {
        const int count = size * size;
        thread_local std::vector<double> xs, ys, zs;
        thread_local std::vector<float> hs;
        thread_local std::vector<BiomeId> bs;
        thread_local std::vector<float> ws;
        xs.resize(count), ys.resize(count), zs.resize(count), hs.resize(count), bs.resize(count), ws.resize(count);
        caves.resize(count);
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                const MapSample& s = samples[i + j * n];
                const int k = i + j * size;
                xs[k] = static_cast<double>(x0 + i64(i) * step) + 0.5;
                zs[k] = static_cast<double>(z0 + i64(j) * step) + 0.5;
                ys[k] = params.absolute ? params.y / vs : s.height - params.depth / vs;
                hs[k] = s.height;
                bs[k] = s.biome;
                ws[k] = s.water;
            }
        gen.sampleCaves(count, xs.data(), ys.data(), zs.data(), hs.data(), bs.data(), caves.data(), ws.data());
    }

    for (int j = 0; j < size; ++j)
        for (int i = 0; i < size; ++i) {
            const MapSample& s = samples[i + j * n];
            const MapSample& sx = samples[i + 1 + j * n];
            const MapSample& sz = samples[i + (j + 1) * n];
            const float dx = (sx.height - s.height) * vs, dz = (sz.height - s.height) * vs;
            const vec3 normal = glm::normalize(vec3(-dx, static_cast<float>(mpp), -dz));
            const float lambert = std::max(0.0f, glm::dot(normal, light));
            const bool water = s.height < s.water; // sea, or a lake/river above sea level
            const float depthM = (s.water - s.height) * vs;
            const float hm = (s.height - sea) * vs;
            const bool biomeEdge = s.biome != sx.biome || s.biome != sz.biome;
            auto band = [&](float h) { return static_cast<i64>(std::floor((h - sea) * vs / interval)); };
            const bool contour = params.contours && !water &&
                                 (band(s.height) != band(sx.height) || band(s.height) != band(sz.height));
            const vec3 waterColor = glm::mix(WATER_SHALLOW, WATER_DEEP, std::min(1.0f, depthM / 12.0f));

            vec3 c;
            switch (params.layer) {
            case MapLayer::Biomes:
            case MapLayer::Count: {
                c = gen.surfaceBiome(s.biome).mapColor;
                if (s.flags & MapSample::VILLAGE) c = glm::mix(c, VILLAGE, 0.5f);
                if (s.flags & MapSample::CHASM) c = vec3(0.03f, 0.03f, 0.05f); // D-H11
                c = groundColor(c, s.ground);
                if (s.flags & MapSample::PATH) c = PATH;
                c *= 0.45f + 0.75f * lambert;
                if (water) c = waterColor;
                if (contour) c *= 0.78f;
                break;
            }
            case MapLayer::Height: {
                c = water ? waterColor : ramp(HEIGHT_STOPS, 9, hm);
                c *= 0.6f + 0.5f * lambert;
                if (contour) c *= 0.7f;
                break;
            }
            case MapLayer::Temperature:
            case MapLayer::Humidity: {
                c = params.layer == MapLayer::Temperature ? ramp(TEMP_STOPS, 3, s.temperature) : ramp(HUMID_STOPS, 3, s.humidity);
                c *= 0.7f + 0.35f * lambert;
                if (water) c = glm::mix(c, waterColor, 0.55f);
                if (biomeEdge) c *= 0.8f; // biome borders show where the climate thresholds are
                break;
            }
            case MapLayer::Moisture:
            case MapLayer::Soil:
            case MapLayer::Position:
            case MapLayer::Aspect: {
                c = params.layer == MapLayer::Moisture ? ramp(MOIST_STOPS, 4, s.moisture)
                    : params.layer == MapLayer::Soil   ? SOIL_COLORS[std::min<int>(s.soil, 3)]
                                                       : params.layer == MapLayer::Position ? ramp(POSITION_STOPS, 3, s.position)
                                                       : ramp(ASPECT_STOPS, 3, s.north);
                c *= 0.6f + 0.5f * lambert;
                if (water) c = waterColor;
                if (contour) c *= 0.85f;
                break;
            }
            case MapLayer::Region: { // landscape regions (D-G23): type colors, blended in the transitions
                const LandscapeMap* lm = gen.landscapes();
                auto typeColor = [&](u8 t) { return lm && t != 255 ? lm->type(t).mapColor : vec3(0.6f); };
                c = typeColor(s.land);
                if (s.land2 != 255) c = glm::mix(typeColor(s.land2), c, s.landW);
                c *= 0.6f + 0.5f * lambert;
                if (water) c = glm::mix(c, waterColor, 0.6f);
                // Border between two regions of different character.
                if ((s.region != sx.region && s.land != sx.land) || (s.region != sz.region && s.land != sz.land)) c *= 0.45f;
                break;
            }
            case MapLayer::Stands: { // forest stands (D-G31); open land pale
                c = s.stand != 255 ? gen.standTypes()[s.stand].mapColor : vec3(0.72f, 0.72f, 0.6f);
                c *= 0.6f + 0.5f * lambert;
                if (water) c = waterColor;
                break;
            }
            case MapLayer::Rock: { // rock provinces (D-G32), strong hillshade: the relief style belongs to the rock
                const LandscapeMap* lm = gen.rocks();
                c = lm && s.rock != 255 ? lm->type(s.rock).mapColor : vec3(0.6f);
                c *= 0.35f + 0.85f * lambert;
                if (water) c = waterColor;
                break;
            }
            case MapLayer::Underground:
            case MapLayer::Caves: {
                const CaveSample& cs = caves[i + j * size];
                const UndergroundBiome& u = gen.undergroundBiomeInfo(cs.underground);
                if (cs.state == CaveSample::OPEN_AIR || cs.state == CaveSample::OPEN_WATER) {
                    // Section lies above the terrain: faint surface for orientation.
                    c = cs.state == CaveSample::OPEN_WATER ? waterColor : gray(gen.surfaceBiome(s.biome).mapColor);
                    c *= 0.30f + 0.15f * lambert;
                } else if (cs.state == CaveSample::LIQUID) {
                    c = liquidColor(gen, u);
                } else if (params.layer == MapLayer::Underground) {
                    c = u.mapColor * (cs.state == CaveSample::AIR ? 1.0f : 0.6f);
                } else {
                    c = cs.state == CaveSample::AIR ? glm::mix(u.mapColor, vec3(1.0f), 0.15f) : glm::mix(ROCK, u.mapColor, 0.12f);
                }
                break;
            }
            }
            rgba[i + j * size] = packRgba(c);
        }
}

MapProbe probeMap(const WorldGenerator& gen, const MapLayerParams& params, double x, double z) {
    MapProbe p;
    const i64 ix = static_cast<i64>(std::floor(x)), iz = static_cast<i64>(std::floor(z));
    gen.sampleSurfaceGrid(ix, iz, 1, 1, 1, &p.surface);
    const float vs = gen.voxelSize();
    p.sectionY = params.absolute ? params.y / vs : p.surface.height - params.depth / vs;
    const double px = ix + 0.5, pz = iz + 0.5;
    gen.sampleCaves(1, &px, &p.sectionY, &pz, &p.surface.height, &p.surface.biome, &p.cave, &p.surface.water);
    return p;
}

std::vector<MapLegendEntry> mapLegend(const WorldGenerator& gen, const MapLayerParams& params) {
    std::vector<MapLegendEntry> out;
    switch (params.layer) {
    case MapLayer::Biomes:
    case MapLayer::Count:
        for (int i = 0; i < gen.surfaceBiomeCount(); ++i)
            out.push_back({gen.surfaceBiome(i).mapColor, gen.surfaceBiome(i).label});
        out.push_back({WATER_SHALLOW, "Wasser"});
        out.push_back({glm::mix(vec3(0.47f, 0.7f, 0.33f), VILLAGE, 0.5f), "Dorf"});
        out.push_back({PATH, "Dorfweg"});
        out.push_back({TRAIL, "Trampelpfad"});
        out.push_back({OLDPATH, "alter Weg"});
        out.push_back({COBBLE, "Kopfsteinrest"});
        out.push_back({MUD, "Schlamm"});
        out.push_back({WALLOW, "Suhle"});
        break;
    case MapLayer::Height:
        out.push_back({WATER_DEEP, "unter Wasser"});
        for (const Stop& s : HEIGHT_STOPS) out.push_back({s.c, std::to_string(static_cast<int>(s.t)) + " m"});
        break;
    case MapLayer::Temperature:
        out = {{TEMP_STOPS[0].c, "kalt (0)"}, {TEMP_STOPS[1].c, "mild (0,5)"}, {TEMP_STOPS[2].c, "heiss (1)"}};
        out.push_back({vec3(0.3f), "Biomgrenze"});
        break;
    case MapLayer::Humidity:
        out = {{HUMID_STOPS[0].c, "trocken (0)"}, {HUMID_STOPS[1].c, "mittel (0,5)"}, {HUMID_STOPS[2].c, "nass (1)"}};
        out.push_back({vec3(0.3f), "Biomgrenze"});
        break;
    case MapLayer::Moisture:
        out = {{MOIST_STOPS[0].c, "trocken (0)"}, {MOIST_STOPS[1].c, "frisch (0,4)"}, {MOIST_STOPS[2].c, "feucht (0,7)"},
               {MOIST_STOPS[3].c, "nass (1)"}};
        break;
    case MapLayer::Soil:
        out = {{SOIL_COLORS[0], "Lehm"}, {SOIL_COLORS[1], "Sand"}, {SOIL_COLORS[2], "Fels, flachgruendig"}, {SOIL_COLORS[3], "Torf"}};
        break;
    case MapLayer::Position:
        out = {{POSITION_STOPS[2].c, "Kuppe, Grat"}, {POSITION_STOPS[1].c, "Hang, Ebene"}, {POSITION_STOPS[0].c, "Hangfuss, Senke"}};
        break;
    case MapLayer::Aspect:
        out = {{ASPECT_STOPS[0].c, "Suedhang"}, {ASPECT_STOPS[1].c, "eben / Ost-West"}, {ASPECT_STOPS[2].c, "Nordhang"}};
        break;
    case MapLayer::Region:
        if (const LandscapeMap* lm = gen.landscapes())
            for (int i = 0; i < lm->typeCount(); ++i) out.push_back({lm->type(i).mapColor, lm->type(i).label});
        else
            out.push_back({vec3(0.6f), "keine Landschaftsraeume (nur mit Planetenkarte)"});
        out.push_back({vec3(0.25f), "Grenze zweier Raeume"});
        break;
    case MapLayer::Stands:
        for (const auto& st : gen.standTypes()) out.push_back({st.mapColor, st.label});
        out.push_back({vec3(0.72f, 0.72f, 0.6f), "kein Wald"});
        break;
    case MapLayer::Rock:
        if (const LandscapeMap* lm = gen.rocks())
            for (int i = 0; i < lm->typeCount(); ++i) out.push_back({lm->type(i).mapColor, lm->type(i).label});
        else
            out.push_back({vec3(0.6f), "keine Gesteinskarte (nur mit Planetenkarte)"});
        break;
    case MapLayer::Underground:
    case MapLayer::Caves:
        for (int i = 0; i < gen.undergroundBiomeCount(); ++i) {
            const UndergroundBiome& u = gen.undergroundBiomeInfo(i);
            out.push_back({u.mapColor, u.label});
            if (u.liquid != AIR) out.push_back({liquidColor(gen, u), "  " + gen.materials().get(u.liquid).name});
        }
        if (params.layer == MapLayer::Caves) out.push_back({ROCK, "Fels"});
        else out.push_back({vec3(0.3f), "dunkel = Fels, hell = Hoehle"});
        out.push_back({vec3(0.2f), "ueber der Oberflaeche"});
        break;
    }
    return out;
}

} // namespace vox
