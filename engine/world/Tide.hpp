#pragma once
// Tides (D-W56): the sea rises and falls twice in a lunar day, highest range at full and new moon (spring tide), lowest at half
// moon (neap tide). Range and lag behind the moon differ from coast to coast; far inland nothing of it is left.
// A pure function of place, hour and moon. High water stays close to the normal level, the ebb goes further: the plants of the
// land keep dry, and the shallows fall dry.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

class PlanetMap;

class Tides {
public:
    struct Params {
        float strength = 1.0f;   // 0 = off
        vec2 range{0.45f, 1.1f}; // m up and down from the middle at spring tide: weakest, strongest coast
        float shift = 0.4f;      // so far (share of the range) the middle lies below the normal level
        float neap = 0.5f;       // share of the range at half moon
        float lagHours = 11.0f;  // the moon goes ahead by up to this
        vec2 inlandKm{12.0f, 30.0f}; // fades out this far from the coast
        void load(const nlohmann::json& j);
    } params;

    void setPlanet(const PlanetMap* planet, dvec2 origin, double north); // planet m of world (0, 0), +-1 (z axis)

    float range(dvec2 world) const; // m at spring tide there
    // m above (< 0: below) the normal level of the sea. `hour`: time of day, `moon`: 0 new, 0.5 full.
    float at(dvec2 world, float hour, float moon) const;

private:
    dvec2 share(dvec2 world) const; // place on the planet, 0..1
    const PlanetMap* planet_ = nullptr;
    dvec2 origin_{0.0};
    double north_ = 1.0;
};

} // namespace vox
