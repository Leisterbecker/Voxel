#pragma once
// The night sky over the days (D-W41): the moon waxes and wanes with the calendar, and shooting stars cross the sky, a
// few in any night, many when the planet passes one of its meteor streams. The stars themselves, the Milky Way and the
// drawing are in shaders/nightsky.glsl.
#include "core/Hash.hpp"
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace vox {

struct NightSkyParams {
    float moonDays = 8.0f;      // from new moon to new moon, 0 = the moon keeps its phase
    float moonStartDay = 12.0f; // game day on which it has the phase of "moonPhase" (the start of the game)
    float milkyWay = 1.0f;      // brightness, 0 = off
    float starlight = 0.04f;    // on the ground in a moonless night (radiance of the sky)
    float meteors = 1.0f;       // factor on all rates below, 0 = off
    float sporadic = 1.0f;      // shooting stars per minute (real time) in any clear night
    struct Stream {
        std::string name;
        float phase = 0.0f, width = 0.03f; // of the year: its best night, half as many this far away
        float rate = 10.0f;                // per minute in its best night
        float declination = 40.0f, ascension = 45.0f; // degrees: where in the sky they seem to come from
    };
    std::vector<Stream> streams;
    void load(const nlohmann::json& j);

    float moonPhase(float start, double hours) const { return moon(start, hours).phase; } // 0 new, 0.5 full, for game time in hours

    // Eclipses (D-W57). The moon's path is tilted: as a rule it passes above or below the sun at new moon and above or below the
    // shadow of the planet at full moon. At some it runs straight through, and lingers there. When is fixed for all time.
    struct Eclipses {
        bool on = true;
        vec2 solar{0.21f, 0.22f}, lunar{0.24f, 0.16f}; // share of the new and full moons with a total, a partial one
        float shiftHours = 2.5f;                       // around the calendar's hour of the new or full moon
        float tilt = 8.0f;                             // degrees the moon keeps away from sun and shadow otherwise
    } eclipses;
    enum class Eclipse : u8 { None, Partial, Total };
    struct Moon {
        float phase = 0.0f;
        float latitude = 0.0f; // degrees above the path of the sun
    };
    Moon moon(float start, double hours) const;
    // A fixed phase (scripts, the slider): no eclipse, the moon passes aside.
    Moon aside(float phase) const;
    // `half`: counts new (even) and full (odd) moons.
    Eclipse eclipseAt(int half) const;
    double eclipseTime(float start, int half) const; // game time (h) of its middle
    int halfMoon(float start, double hours) const;   // the nearest of them
    // Degrees between sun and moon (moon and shadow) `hours` from the middle.
    static float eclipseWay(float hours) { // slow in the middle, at the usual pace from 3.5 hours on
        const float h = hours < -3.5f ? -3.5f : hours > 3.5f ? 3.5f : hours;
        return 0.7f * h + 0.05f * h * h * h + 1.67f * (hours - h);
    }
    static const char* moonName(float phase);         // German, for the console
    // The stream active at a time of the year (null = none) and its rate now.
    const Stream* stream(float yearPhase, float* rate = nullptr) const;
};

class Meteors {
public:
    struct Trail {
        vec3 from{0.0f, 1.0f, 0.0f}, to{0.0f, 1.0f, 0.0f}; // directions in the sky, first light and end
        float progress = 0.0f;   // 0..1 head on its way, up to 2: the train fades
        float brightness = 0.0f; // 0 = none
    };
    // `night`: 0..1 dark enough; `axis`, `turn`: the turn of the stars (Sky), so that a stream comes out of its place.
    void update(float dt, const NightSkyParams& p, float night, float yearPhase, vec3 axis, float turn);
    // One around a direction, for tests and pictures; `hold` stops it halfway.
    void spawn(vec3 around, bool hold);
    const Trail& trail() const { return trail_; }

private:
    void start(vec3 from, vec3 to, float brightness);
    Trail trail_;
    float life_ = 0.7f;
    bool hold_ = false;
    Rng rng_{0x57A2ull};
};

} // namespace vox
