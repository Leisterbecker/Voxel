#pragma once
// Planet map (D-G17, docs/ideas/planet-klima.md section A): a coarse grid over the whole toroidal planet, computed once
// from the seed and then only read. The world generator will take its base elevation (and later climate) from it;
// generator functions stay pure because the map is an input like the structure library.
//
// Geometry: the planet is a torus of `sizeKm` x `sizeKm`. x is longitude (wraps around), z is one full meridian:
// equator -> north pole -> equator (far side) -> south pole -> equator. sin(latitude) runs linearly with z (triangle
// wave), so the area per latitude band matches a sphere (polar areas ~8 %, not ~26 %).
//
// Relief from a simplified plate tectonics: weighted Voronoi plates with warped borders, continental or oceanic, each
// with a velocity. Converging plates raise mountain belts with a wide rise behind them (foreland -> hills -> plateau ->
// main ridge), ocean/ocean convergence gives island arcs, ocean under continent a trench, diverging plates rifts or
// mid-ocean ridges; hotspots leave island chains. Old orogens are lower and rounder. The continental crust is a soft
// field (blurred plates + noise), so coasts are frayed, with shelves, inland seas and peninsulas.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace vox {

class PlanetMap {
public:
    // `def` = worldgen.json "planet". Builds the map (a few seconds on 4 cores at 2 km cells).
    PlanetMap(const nlohmann::json& def, int seed);

    bool enabled() const { return enabled_; }
    int width() const { return w_; }
    int height() const { return h_; }
    double cellMeters() const { return cell_; }
    double sizeMeters() const { return static_cast<double>(w_) * cell_; }

    // Grid access (cells wrap).
    float elevation(int i, int j) const { return elev_[index(i, j)]; } // meters above sea level
    float crust(int i, int j) const { return crust_[index(i, j)]; }    // 0 oceanic .. 1 continental (land above landLevel)
    int plate(int i, int j) const { return plate_[index(i, j)]; }
    float landLevel() const { return landLevel_; }
    // Boundary under/near a cell: signed convergence of the nearest plate border (-1 diverging .. 1 converging) and the
    // distance to it in km.
    float boundaryConvergence(int i, int j) const { return conv_[index(i, j)]; }
    float boundaryDistanceKm(int i, int j) const { return bdist_[index(i, j)]; }
    int plateCount() const { return static_cast<int>(plates_.size()); }
    bool plateContinental(int p) const { return plates_[p].continental; }

    // Latitude in degrees (-90..90) of grid row j, or of a planet z coordinate in meters.
    double latitudeOfRow(double j) const;
    double latitude(double zMeters) const { return latitudeOfRow(zMeters / cell_); }

    // Start region: grid cell around 50 degrees in temperate hill country; world (0, 0) will map to its centre.
    ivec2 startCell() const { return start_; }

    // Bicubic elevation at planet coordinates in meters (wraps). For the world generator (A3) and maps.
    float elevationAt(double xMeters, double zMeters) const;

    // Distance to the coastline in km, bilinear: > 0 at sea, < 0 on land (D-G34).
    float coastDistanceKm(double xMeters, double zMeters) const;

    // 0..1, bilinear (D-G38): fjord coast (steep, drowned valleys) and archipelago waters (many small islets).
    float fjordAt(double xMeters, double zMeters) const { return share(fjord_, xMeters, zMeters); }
    float islesAt(double xMeters, double zMeters) const { return share(isles_, xMeters, zMeters); }

    // --- Climate (D-G18), per cell at the cell's elevation.
    float temperature(int i, int j) const { return temp_[index(i, j)]; }   // annual mean, deg C
    float seasonality(int i, int j) const { return tamp_[index(i, j)]; }   // half the annual range (warmest - mean), deg C
    float precipitation(int i, int j) const { return precip_[index(i, j)]; } // mm per year
    float continentality(int i, int j) const { return cont_[index(i, j)]; }  // 0 maritime .. 1 deep inland (downwind)
    // Prevailing wind at a latitude: +1 from the west (westerlies), -1 from the east (trade winds, polar easterlies).
    static int windFromWest(double latitude);
    struct ClimateSample {
        float tempMean = 10, tempAmp = 8, precip = 800, continentality = 0.5;
        double latitude = 50;
        float elevation = 0; // land elevation (m, >= 0) the temperature refers to (bilinear like the climate)
    };
    // Temperature decrease with height (deg C per m, worldgen.json planet.climate.lapseRate): A3 corrects the cell
    // temperature to the local height, tempMean - lapseRate * (h - elevation).
    float lapseRate() const { return lapse_; }
    // Bilinear climate at planet coordinates (meters); temperature at the cell elevation (A3 corrects to the local height).
    ClimateSample climateAt(double xMeters, double zMeters) const;
    // Coarse climate class for maps (Koeppen-like): index into climateClassNames/Colors.
    static int climateClass(float tempMean, float tempAmp, float precip);
    static const char* climateClassName(int c); // German label
    static vec3 climateClassColor(int c);
    static constexpr int CLIMATE_CLASSES = 10;

    // Great rivers (D-G47, PlanetRivers.cpp): the drainage of the whole planet at the resolution of the cells, streams of
    // `rivers.minDischarge` and more. A river runs from its source cell to the first sea cell or to a cell of the
    // larger river it joins (`parent`, listed before it).
    struct River {
        std::vector<int> cells;       // index i + j * width, source .. mouth
        std::vector<float> discharge; // m3/s, per cell
        int parent = -1;
    };
    const std::vector<River>& rivers() const { return rivers_; }

    // Map images: "height" (hypsometric tints + hillshade, latitude lines), "plates" (plates and their borders:
    // red converging, blue diverging), "crust", "temperature" (annual mean), "precipitation", "climate" (classes), "snow" (share of the year with frost, sea ice). RGBA8 rows of `size` x `size * height / width` pixels.
    std::vector<u32> render(const std::string& layer, int size, int* outHeight) const;

    struct Stats {
        float landShare = 0, maxElevation = 0, minElevation = 0, above2000 = 0, above4000 = 0;
        double buildSeconds = 0;
    };
    const Stats& stats() const { return stats_; }

private:
    struct Plate {
        dvec2 seed;   // cells
        double weight; // power-diagram weight (cells^2): bigger plates
        vec2 velocity; // cells per "time", |v| <= 1
        bool continental;
    };
    size_t index(int i, int j) const {
        i %= w_, j %= h_;
        if (i < 0) i += w_;
        if (j < 0) j += h_;
        return static_cast<size_t>(i) + static_cast<size_t>(j) * w_;
    }
    dvec2 wrapDelta(dvec2 d) const; // shortest torus difference (cells)

    bool enabled_ = false;
    int w_ = 0, h_ = 0;
    double cell_ = 2000.0; // meters
    float landLevel_ = 0.5f;
    float lapse_ = 0.0065f;
    ivec2 start_{0};
    std::vector<Plate> plates_;
    std::vector<u8> plate_;
    std::vector<float> elev_, crust_, conv_, bdist_;
    std::vector<float> coast_; // km to the coast, > 0 at sea (D-G34)
    std::vector<u8> fjord_, isles_; // 0..255 (D-G38), empty without the feature
    std::vector<float> coastDistances() const;
    float share(const std::vector<u8>& f, double xMeters, double zMeters) const;
    void carveFjords(const nlohmann::json& def, int seed);
    void raiseIslands(const nlohmann::json& def, int seed); // archipelagos and volcanic chains (D-G38)
    std::vector<float> temp_, tamp_, precip_, cont_; // climate (D-G18)
    void buildClimate(const nlohmann::json& def, int seed);
    std::vector<River> rivers_;
    void buildRivers(const nlohmann::json& def);
    Stats stats_;
};

} // namespace vox
