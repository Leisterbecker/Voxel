#pragma once
// Phenology (D-W17): the state of the vegetation over the year (leaf-out, autumn color, leaf fall, grass, blossom)
// and the leaf litter on the ground, as a pure function of the climate, the year phase and the altitude.
//
// The climate is the seasonal mean temperature of the weather simulation (meanTemperature - seasonAmplitude *
// cos(2 pi phase), minus lapseRate * altitude). Degree-days are counted in "climate days" (a game year counts as
// `climateDays` real days), so thresholds are the usual ones of real phenology models:
//   warmth sum GDD = degree-days above `gddBase` since midwinter -> leaf-out, grass greening, blossom;
//   chill sum  CDD = degree-days below `cddBase` since midsummer -> autumn color, leaf fall, grass dormancy.
// Weather memory enters only where it cannot flip the season back and forth: drought (dry, warm days) browns the
// grass. Altitude replaces the place until the planet map provides a local climate (docs/ideas/planet-klima.md).
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

struct PhenologyParams {
    // Climate (copied from the weather simulation).
    float meanTemp = 9.0f, seasonAmp = 10.0f, lapse = 0.0065f;
    float climateDays = 365.0f; // real days one game year stands for (degree-day thresholds)

    float gddBase = 5.0f;                          // °C
    float leafStart = 150.0f, leafFull = 400.0f;   // GDD: buds break .. full leaf
    float grassStart = 40.0f, grassFull = 200.0f;  // GDD: grass greens up
    float bloomStart = 200.0f, bloomPeak = 320.0f, bloomEnd = 600.0f; // GDD: blossom window
    float cddBase = 13.0f;                         // °C
    float colorStart = 20.0f, colorFull = 230.0f;  // CDD: autumn color
    float fallStart = 170.0f, fallFull = 420.0f;   // CDD: leaves drop
    float dormantStart = 120.0f, dormantFull = 400.0f; // CDD: grass goes dormant
    float winterBrown = 0.6f;                      // how brown dormant grass gets (0..1)
    float litterDecayYears = 0.45f;                // e-folding time of the leaf litter on the ground
    float litterDepth = 0.05f;                     // m of litter one full fresh leaf fall leaves (under a canopy)

    // Altitude bands for the GPU (Atmosphere block) and the per-tree spread in altitude (m).
    float bandBase = 0.0f, bandStep = 150.0f, jitterMeters = 60.0f;

    void load(const nlohmann::json& j); // `phenology` section of weather.json (climate is set separately)
};

struct Phenology {
    float leafOut = 0.0f;   // 0..1 leaves grown (spring)
    float autumn = 0.0f;    // 0..1 autumn coloring
    float leafCover = 0.0f; // 0..1 leaves on deciduous trees (grown and not yet fallen)
    float bloom = 0.0f;     // 0..1 blossom (spring flowers, fruit trees)
    float grassDry = 0.0f;  // 0..1 brown grass (winter dormancy, drought)
    float litter = 0.0f;    // 0..~1.3 leaf litter under deciduous trees (1 = one full fresh leaf fall)
    float litterAge = 0.0f; // mean age of the litter (years): it darkens and settles
    float gdd = 0.0f, cdd = 0.0f; // degree-day sums (for display)

    float litterDepth(const PhenologyParams& p) const { return litter * p.litterDepth; }
};

// Phenology at `yearPhase` (0 = midwinter, 0.5 midsummer) and `altitude` (m); `drought` 0..1 from the weather memory.
Phenology phenologyAt(const PhenologyParams& p, float yearPhase, float altitude, float drought = 0.0f);

// Altitude bands uploaded to the GPU (D-W17): band i at bandBase + i * bandStep.
struct PhenologyProfile {
    static constexpr int SIZE = 8;
    Phenology bands[SIZE];
};
PhenologyProfile phenologyProfile(const PhenologyParams& p, float yearPhase, float drought);

} // namespace vox
