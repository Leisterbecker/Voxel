#pragma once
// Wandering dunes (D-G51): how far the dunes of the sand seas have moved along the prevailing wind. Sand flies only in strong
// wind and then with its cube, so calm days hardly count and a sandstorm moves the dunes as far as days do. One number
// for the whole world; WorldGenerator turns it into ground.
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

struct DuneMotion {
    float perDay = 0.6f;               // m per game day of ordinary desert wind, 0 = the dunes stand still
    float from = 3.5f, usual = 5.2f;   // m/s: sand begins to fly; wind that moves the dunes `perDay`
    float most = 25.0f;                // times `perDay` at most
    float step = 0.3f;                 // m: the ground is made again after so much
    double distance = 0.0;             // m so far

    void load(const nlohmann::json& j) {
        perDay = j.value("perDay", perDay);
        if (j.contains("wind")) from = j["wind"].at(0).get<float>(), usual = j["wind"].at(1).get<float>();
        most = j.value("most", most);
    }
    float rate(float wind) const { // times `perDay`
        const auto cube = [](float v) { return v * v * v; };
        return wind <= from ? 0.0f : std::min((cube(wind) - cube(from)) / std::max(cube(usual) - cube(from), 1.0f), most);
    }
    // Days that are skipped (weather day, the slider) pass with ordinary wind, backwards too.
    void skip(float days) { distance += static_cast<double>(perDay) * days; }
    void advance(float gameHours, float wind) { distance += static_cast<double>(perDay) * gameHours / 24.0 * rate(wind); }
    // How far the ground should have moved: a multiple of `step`.
    float shift() const { return static_cast<float>(std::floor(distance / step + 1e-4)) * step; }
};

} // namespace vox
