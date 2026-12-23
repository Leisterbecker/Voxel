#pragma once
// Where a lightning bolt attaches (D-W35): the leader that comes down over a place jumps to the highest thing nearby -
// a summit or ridge, and on it the tallest tree or building.
#include "core/Types.hpp"

#include <functional>
#include <vector>

namespace vox {

struct StrikeSite {
    dvec3 position{0.0}; // world m, the point the bolt ends at
    float ground = 0.0f; // altitude (m) of the ground there
    bool object = false; // a tree, tower ... (not the bare ground)
};

struct StrikeTerrain {
    struct Object {
        dvec3 base{0.0};     // world m
        float height = 0.0f; // m
    };
    std::function<void(float* out, dvec2 corner, int n, float spacing)> heights; // coarse ground (m)
    std::function<float(double x, double z)> exact;                             // exact ground or water (m)
    std::function<std::vector<Object>(dvec2 corner, float size)> objects;       // in a square (m)
};

// `near`: the observer will see the details; otherwise the coarse ground is enough. Reads terrain: call it from a job.
StrikeSite findStrikeSite(dvec2 leader, bool near, const StrikeTerrain& terrain);

} // namespace vox
