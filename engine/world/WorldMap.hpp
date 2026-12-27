#pragma once
// Top-down map rendering of the generated world, shared by the in-game map and `--map`.
//
// Pure CPU function of the generator: a tile is size*size pixels, pixel (i, j) shows level-0 voxel
// (x0 + i*step, z0 + j*step). Thread-safe, so tiles can be rendered in parallel jobs.
#include "world/WorldGenerator.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vox {

enum class MapLayer : int { Biomes, Height, Temperature, Humidity, Underground, Caves, Moisture, Soil, Aspect, Region, Stands, Rock, Position, Count };

const char* mapLayerId(MapLayer layer);    // "biomes", "height", ... (command line, JSON)
const char* mapLayerLabel(MapLayer layer); // German UI label
std::optional<MapLayer> parseMapLayer(const std::string& id);
bool mapLayerUsesDepth(MapLayer layer);    // Underground, Caves

struct MapLayerParams {
    MapLayer layer = MapLayer::Biomes;
    bool absolute = false; // depth layers: horizontal section at absolute height `y` instead of `depth` below the surface
    float depth = 25.0f;   // meters below the surface
    float y = 0.0f;        // meters (absolute height)
    bool contours = true;

    // Identifies the rendered content (for caches). Depth values are quantized to 0.5 m.
    u64 key() const;
};

// Renders one tile as RGBA8 (sRGB, alpha 255), row-major, `size` pixels per row.
// x0 and z0 must be multiples of step.
void renderMapTile(const WorldGenerator& gen, const MapLayerParams& params, i64 x0, i64 z0, int size, int step,
                   u32* rgba);

// Everything the map knows about one column (and the section point of depth layers), for tooltips.
struct MapProbe {
    MapSample surface;
    CaveSample cave;
    double sectionY = 0; // level-0 voxels, height of the depth-layer section at this column
};
MapProbe probeMap(const WorldGenerator& gen, const MapLayerParams& params, double x, double z);

// Legend entries of a layer: colors (sRGB) and labels.
struct MapLegendEntry {
    vec3 color;
    std::string label;
};
std::vector<MapLegendEntry> mapLegend(const WorldGenerator& gen, const MapLayerParams& params);

inline u32 packRgba(vec3 srgb, float alpha = 1.0f) {
    auto c = [](float v) { return static_cast<u32>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return c(srgb.r) | (c(srgb.g) << 8) | (c(srgb.b) << 16) | (c(alpha) << 24);
}

} // namespace vox
