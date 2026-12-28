#pragma once
// Hurricanes (D-W54): born over warm seas in late summer, carried west by the trade winds, then towards the pole and back
// east; they grow over warm water and die over land or cold water. A storm is hundreds of kilometers wide and takes about
// a day to pass: high swell and veils of cirrus first, then squally rain bands, the gale around the eye, the calm eye with
// blue sky inside its wall of clouds, and the same once more with the wind turned round.
// The tracks are a pure function of the seed, the planet map and the time, so the forecast (D-W53) knows them too.
// The clouds and the wall of the eye are drawn by shaders/hurricane.glsl, which mirrors `Shape`.
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

#include <map>
#include <string>
#include <vector>

namespace vox {

class PlanetMap;

class Hurricanes {
public:
    struct Params {
        float strength = 1.0f;          // 0 = off
        int perYear = 260;              // seeds of storms a year on the whole planet; only those over warm sea grow
        vec2 sea{22.0f, 26.0f};         // °C of the warmest season: a storm can live, reaches its full strength
        float speed = 5.0f;             // m/s of the storm itself in the trade winds
        float growHours = 18.0f, landHours = 9.0f, coldHours = 22.0f; // growing, dying
        float wind = 40.0f;             // m/s in the wall of the eye of the strongest
        vec2 eye{34000.0f, 20000.0f};   // m from the middle to the strongest wind: weak storm, strongest storm
        float reach = 420000.0f;        // m: the clouds of the storm end here
        float pressure = 85.0f;         // hPa lower in the middle of the strongest
        std::vector<std::string> names;
        // Storm surge (D-W55): m per hPa below normal, m of a wind of 40 m/s straight onto the coast; what every gale does and
        // nobody notices; how fast the sea follows, how long the sand lies on the land.
        struct Surge {
            float pressure = 0.012f, wind = 5.4f, calm = 0.4f, lagHours = 1.3f, sandDays = 3.0f;
        } surge;
        void load(const nlohmann::json& j);
    } params;

    struct Storm {
        std::string name;
        double start = 0.0;            // game time (h) of the first node
        std::vector<dvec2> path;       // planet meters, one node per hour, not wrapped
        std::vector<float> strength;   // 0..1
        float spin = 1.0f;             // 1 counterclockwise from above (north of the equator), -1 clockwise
        float peak = 0.0f;
        double end() const { return start + static_cast<double>(path.empty() ? 0 : path.size() - 1); }
    };
    // Seen from a place on the world: the storm that matters most there.
    struct Here {
        const std::string* name = nullptr; // null: none within reach
        dvec2 eye{0.0};          // world m (x, z)
        float distance = 0.0f;   // m to its middle
        float radius = 1.0f;     // m from the middle to the strongest wind
        float strength = 0.0f;   // 0..1
        float spin = 1.0f;
        float turn = 0.0f;       // rad: the rain bands have turned
        vec2 moving{0.0f};       // m/s
        explicit operator bool() const { return name != nullptr; }
    };
    // What it makes of the weather there (0..1 unless noted).
    struct Shape {
        float wind = 0.0f;       // m/s around the middle
        float shield = 0.0f;     // closed clouds
        float cirrus = 0.0f;
        float eye = 0.0f;        // in the clear middle
        float wall = 0.0f, band = 0.0f; // in the wall around it, in a rain band
        float drop = 0.0f;       // hPa
        float swell = 0.0f;      // m/s of wind whose waves run ahead of it
    };

    void setPlanet(const PlanetMap* planet, dvec2 origin, double north, int seed); // planet m of world (0, 0), +-1 (z axis)
    void setCalendar(float daysPerYear) { if (daysPerYear != daysPerYear_) daysPerYear_ = daysPerYear, years_.clear(); }
    const std::vector<Storm>& year(int y); // sorted by start
    void clear() { years_.clear(); }

    Here at(dvec2 world, double t);
    Shape shape(const Here& h, dvec2 world) const;
    void apply(AtmosphereState& s, dvec2 world, double t);
    float pressure(dvec2 world, double t, float region); // hPa at sea level, `region`: without it

    // Storm surge (D-W55), m the sea rises at the coast there in this wind (m/s, where it blows to) and pressure (hPa).
    float surge(dvec2 world, vec2 wind, float pressure) const;

    // Tests: a storm whose middle is `distance` m away towards `bearing` (degrees, 0 = north, 90 = east) and comes closer.
    void force(dvec2 world, double t, float distance, float bearing, float strength, bool hold, bool south);
    void end() { forced_ = false; }
    bool forced() const { return forced_; }
    dvec2 worldOf(const Storm& s, size_t node, dvec2 near) const; // the nearest copy (the planet is a torus)

private:
    Storm grow(dvec2 at, double t, u32 seed) const;
    dvec2 toWorld(dvec2 planet) const { return {planet.x - origin_.x, (planet.y - origin_.y) * north_}; }

    const PlanetMap* planet_ = nullptr;
    dvec2 origin_{0.0};
    double north_ = 1.0;
    u32 seed_ = 1;
    float daysPerYear_ = 40.0f;
    std::map<int, std::vector<Storm>> years_;
    bool forced_ = false, hold_ = false;
    dvec2 forcedAt_{0.0};
    vec2 forcedMove_{0.0f};
    double forcedTime_ = 0.0;
    float forcedStrength_ = 1.0f, forcedSpin_ = 1.0f;
    std::string forcedName_ = "Test";
};

} // namespace vox
