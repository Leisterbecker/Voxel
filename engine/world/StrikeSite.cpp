#include "world/StrikeSite.hpp"

namespace vox {

StrikeSite findStrikeSite(dvec2 leader, bool near, const StrikeTerrain& t) {
    // High ground within 200 m. A leader does not travel far sideways: distance counts against height.
    constexpr int N = 11;
    constexpr float STEP = 40.0f, SIDEWAYS = 0.25f;
    float h[N * N];
    const dvec2 corner = leader - dvec2(0.5 * (N - 1) * STEP);
    t.heights(h, corner, N, STEP);
    dvec2 best = leader;
    float score = -1e9f, ground = 0.0f;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const dvec2 p = corner + dvec2(i, j) * static_cast<double>(STEP);
            const float s = h[i + j * N] - SIDEWAYS * static_cast<float>(glm::length(p - leader));
            if (s > score) score = s, best = p, ground = h[i + j * N];
        }
    StrikeSite site{dvec3(best.x, ground, best.y), ground, false};
    if (!near) return site;
    // The tallest thing up there.
    constexpr float REACH = 40.0f;
    site.ground = t.exact(best.x, best.y);
    site.position.y = site.ground;
    float top = site.ground;
    for (const StrikeTerrain::Object& o : t.objects(best - dvec2(REACH), 2.0f * REACH)) {
        const dvec2 p(o.base.x, o.base.z);
        const float y = static_cast<float>(o.base.y) + o.height - SIDEWAYS * static_cast<float>(glm::length(p - best));
        if (o.height < 3.0f || y <= top) continue;
        top = y;
        site = {o.base + dvec3(0.0, o.height, 0.0), static_cast<float>(o.base.y), true};
    }
    return site;
}

} // namespace vox
