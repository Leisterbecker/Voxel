#include "audio/Acoustics.hpp"

#include "audio/SoundBank.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vox::audio {

namespace {
constexpr double INF = std::numeric_limits<double>::infinity();

double axisT(double cell, double origin, double dir, int step) {
    if (dir == 0.0) return INF;
    return (cell + (step > 0 ? 1.0 : 0.0) - origin) / dir;
}
} // namespace

Acoustics::Acoustics(const SoundBank& bank, const MaterialRegistry& materials, float voxelSize, const AcousticsSettings& s)
    : bank_(bank), materials_(materials), voxelSize_(voxelSize), s_(s) {
    // Fibonacci sphere: evenly spread probe directions.
    const int n = std::max(8, s_.probeRays);
    const float golden = 3.14159265f * (3.0f - std::sqrt(5.0f));
    for (int i = 0; i < n; ++i) {
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float a = golden * static_cast<float>(i);
        directions_.emplace_back(std::cos(a) * r, y, std::sin(a) * r);
    }
    results_.resize(directions_.size());
    snowAbsorption_ = bank_.category(bank_.categoryIndex("snow")).absorption;
}

// Voxel DDA over level-0 voxels. Empty (uniform air) chunks and bricks are crossed in one step: the ray jumps to
// the box exit and the exited axis gets its new cell explicitly (no epsilon nudge, see D11).
// visit(cell, material, tEnter, tExit) returns false to stop.
template <typename Visit>
void Acoustics::walk(const World& world, dvec3 origin, dvec3 dir, double maxT, bool, Visit&& visit) const {
    dir = glm::normalize(dir);
    i64vec3 cell = floorToVoxel(origin);
    const i64vec3 step(dir.x > 0 ? 1 : -1, dir.y > 0 ? 1 : -1, dir.z > 0 ? 1 : -1);
    const dvec3 tDelta(dir.x != 0 ? std::abs(1.0 / dir.x) : INF, dir.y != 0 ? std::abs(1.0 / dir.y) : INF,
                       dir.z != 0 ? std::abs(1.0 / dir.z) : INF);
    dvec3 tMax;
    auto resetTMax = [&] {
        for (int a = 0; a < 3; ++a) tMax[a] = axisT(static_cast<double>(cell[a]), origin[a], dir[a], static_cast<int>(step[a]));
    };
    resetTMax();
    double t = 0.0;
    i64vec3 cachedKey(std::numeric_limits<i64>::min());
    const Chunk* chunk = nullptr;
    MaterialId uniform = AIR;
    bool loaded = false;
    int guard = 0;
    while (t <= maxT && guard++ < 100000) {
        const i64vec3 key = floorDiv(cell, static_cast<i64>(CHUNK_SIZE));
        if (key != cachedKey) {
            chunk = world.chunk0(key, uniform, loaded);
            cachedKey = key;
        }
        i64vec3 boxMin(0);
        i64 boxSize = 0;
        MaterialId m = AIR;
        const i64vec3 local = cell - key * static_cast<i64>(CHUNK_SIZE);
        if (!loaded || (!chunk && uniform == AIR)) {
            boxMin = key * static_cast<i64>(CHUNK_SIZE);
            boxSize = CHUNK_SIZE;
        } else if (!chunk) {
            m = uniform;
        } else {
            const ivec3 l(local);
            const int b = brickIndex(l.x >> 3, l.y >> 3, l.z >> 3);
            if (!chunk->isBrickDense(b) && chunk->brickUniform(b) == AIR) {
                boxMin = key * static_cast<i64>(CHUNK_SIZE) + i64vec3(l.x & ~7, l.y & ~7, l.z & ~7);
                boxSize = BRICK_SIZE;
            } else {
                m = chunk->get(l.x, l.y, l.z);
            }
        }
        if (boxSize > 0) {
            // Jump to the exit of the empty box.
            double tExit = INF;
            int axis = 0;
            for (int a = 0; a < 3; ++a) {
                if (dir[a] == 0.0) continue;
                const double face = static_cast<double>(dir[a] > 0 ? boxMin[a] + boxSize : boxMin[a]);
                const double ta = (face - origin[a]) / dir[a];
                if (ta < tExit) {
                    tExit = ta;
                    axis = a;
                }
            }
            if (tExit > maxT) return;
            t = std::max(t, tExit);
            const dvec3 p = origin + dir * t;
            for (int a = 0; a < 3; ++a) cell[a] = static_cast<i64>(std::floor(p[a]));
            cell[axis] = dir[axis] > 0 ? boxMin[axis] + boxSize : boxMin[axis] - 1;
            resetTMax();
            continue;
        }
        const int axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2) : (tMax.y < tMax.z ? 1 : 2);
        const double tNext = std::min(tMax[axis], maxT);
        if (m != AIR && !visit(cell, m, t, tNext, axis)) return;
        t = tMax[axis];
        tMax[axis] += tDelta[axis];
        cell[axis] += step[axis];
    }
}

Acoustics::Hit Acoustics::cast(const World& world, dvec3 origin, dvec3 dir, double maxVoxels) const {
    Hit h;
    const dvec3 d = glm::normalize(dir);
    int lastAxis = -1;
    walk(world, origin, d, maxVoxels, true, [&](i64vec3 cell, MaterialId m, double t0, double t1, int nextAxis) {
        (void)nextAxis;
        if (materials_.isPlant(m)) {
            h.foliage += static_cast<float>((t1 - t0) * voxelSize_);
            return true;
        }
        h.hit = true;
        h.distance = t0;
        h.material = m;
        h.voxel = cell;
        // Face normal: the axis on which the ray entered this voxel.
        const dvec3 p = origin + d * t0 - dvec3(cell);
        float best = 1e9f;
        for (int a = 0; a < 3; ++a) {
            const double distLo = std::abs(p[a]), distHi = std::abs(p[a] - 1.0);
            if (distLo < best && d[a] > 0) {
                best = static_cast<float>(distLo);
                lastAxis = a;
            }
            if (distHi < best && d[a] < 0) {
                best = static_cast<float>(distHi);
                lastAxis = a;
            }
        }
        if (lastAxis >= 0) h.normal[lastAxis] = d[lastAxis] > 0 ? -1 : 1;
        return false;
    });
    return h;
}

float Acoustics::transmissionDb(const World& world, dvec3 a, dvec3 b) const {
    const dvec3 delta = b - a;
    const double len = glm::length(delta);
    if (len < 1e-6) return 0.0f;
    // Leave out the last 0.3 m: sources sit on surfaces (feet, ceilings), their own surface does not occlude them.
    const double maxT = len - 0.3 / voxelSize_;
    if (maxT <= 0.0) return 0.0f;
    float db = 0.0f;
    const float cap = 120.0f;
    walk(world, a, delta / len, maxT, false, [&](i64vec3, MaterialId m, double t0, double t1, int) {
        const double meters = (t1 - t0) * voxelSize_;
        const float perMeter = materials_.isPlant(m) ? bank_.plantTransmission() : bank_.categoryOf(m).transmission;
        db += static_cast<float>(meters * perMeter);
        return db < cap;
    });
    return std::min(db, cap);
}

void Acoustics::occlusionToFilter(float lossDb, float maxDb, float& gain, float& lowpassHz) {
    const float l = std::clamp(lossDb, 0.0f, maxDb);
    gain = std::pow(10.0f, -l * 0.7f / 20.0f);
    lowpassHz = std::clamp(20000.0f * std::pow(10.0f, -l * 1.5f / 20.0f), 250.0f, 20000.0f);
}

void Acoustics::probe(const World& world, dvec3 listener, float dt, float snowCover) {
    const float k = 1.0f - std::exp(-dt / std::max(s_.smoothing, 0.01f));
    auto mix = [&](float& a, float b) { a += (b - a) * k; };
    if (materials_.isWater(world.voxel(floorToVoxel(listener)))) {
        // Head under water: no air room to probe. Short, dark, dense reverb; AudioSystem muffles all sounds.
        state_.underwater = true;
        state_.label = "unter Wasser";
        mix(state_.reverbTime, 0.8f);
        mix(state_.reverbWet, 0.5f);
        mix(state_.reverbSize, 0.15f);
        mix(state_.damping, 0.9f);
        return;
    }
    state_.underwater = false;
    const double range = s_.probeRange / voxelSize_;
    const int n = static_cast<int>(directions_.size());
    // Rotate the direction set a little each cycle so fixed directions do not alias with the voxel grid.
    const float rot = static_cast<float>(cycle_) * 0.618f;
    const float cr = std::cos(rot), sr = std::sin(rot);
    for (int k = 0; k < s_.raysPerUpdate; ++k) {
        const vec3 d0 = directions_[next_];
        const vec3 d(d0.x * cr - d0.z * sr, d0.y, d0.x * sr + d0.z * cr);
        const Hit h = cast(world, listener, dvec3(d), range);
        RayResult& r = results_[next_];
        r.hit = h.hit;
        r.distance = h.hit ? static_cast<float>(h.distance * voxelSize_) : s_.probeRange;
        r.absorption = h.hit ? bank_.absorptionOf(h.material) : 1.0f;
        r.foliage = h.hit && (materials_.isPlant(h.material) || bank_.categoryOf(h.material).name == "foliage");
        // Ground the snow can lie on (D-S8): a top face reached from above with nothing over it up to 40 m (no roof, no
        // crown; the same rule as the footsteps and the precipitation map). Kept per ray, so the cover can change freely.
        r.snowy = false;
        if (h.hit && h.normal.y > 0 && d.y < -0.1f && !materials_.isWater(h.material) && !r.foliage)
            r.snowy = !cast(world, dvec3(h.voxel) + dvec3(0.5, 1.5, 0.5), dvec3(0, 1, 0), 40.0 / voxelSize_).hit;
        if (++next_ >= n) {
            next_ = 0;
            cycle_++;
            haveTarget_ = true;
        }
    }
    if (!haveTarget_) return;

    // Summarize the last full set of rays.
    int horiz = 0, horizHit = 0, up = 0, upOpen = 0, hits = 0, foliage = 0, snowy = 0;
    const float cover = std::clamp(snowCover, 0.0f, 1.0f);
    float distSum = 0.0f, absSum = 0.0f;
    for (int i = 0; i < n; ++i) {
        const RayResult& r = results_[i];
        const float y = directions_[i].y;
        if (y > -0.25f) {
            horiz++;
            horizHit += r.hit ? 1 : 0;
        }
        if (y > 0.35f) {
            up++;
            upOpen += r.hit ? 0 : 1;
        }
        if (r.hit) {
            hits++;
            distSum += r.distance;
            absSum += r.snowy ? r.absorption + (std::max(r.absorption, snowAbsorption_) - r.absorption) * cover : r.absorption;
            foliage += r.foliage ? 1 : 0;
            snowy += r.snowy ? 1 : 0;
        }
    }
    AcousticState t;
    t.enclosure = horiz ? static_cast<float>(horizHit) / horiz : 0.0f;
    t.skyOpen = up ? static_cast<float>(upOpen) / up : 1.0f;
    const float hitAll = static_cast<float>(hits) / n;
    t.meanDistance = hits ? std::max(distSum / hits, 0.5f) : s_.probeRange;
    t.absorption = hits ? absSum / hits : 1.0f;
    const float foliageShare = hits ? static_cast<float>(foliage) / hits : 0.0f;
    t.snow = hits ? cover * static_cast<float>(snowy) / hits : 0.0f;
    // Sabine-like estimate for a sphere of the mean hit distance; open directions absorb everything.
    const float aEff = std::max(hitAll * t.absorption + (1.0f - hitAll), 0.02f);
    // Rough, irregular rock scatters and loses more than the flat-wall formula assumes: cap by room size
    // (≈1 s for a 3 m passage, ≈3.5 s for a 15 m hall).
    t.reverbTime = std::clamp(0.161f * (t.meanDistance / 3.0f) / aEff, 0.15f, std::min(0.4f + t.meanDistance * 0.2f, 8.0f));
    t.reverbWet = std::clamp(0.05f + 0.75f * std::pow(t.enclosure, 1.5f) * (1.0f - 0.5f * t.skyOpen), 0.0f, 0.8f);
    t.reverbSize = std::clamp(t.meanDistance / 25.0f, 0.05f, 1.0f);
    // Snow swallows the highs of the reflections first: a dull, short tail (D-S8).
    t.damping = std::clamp(0.15f + t.absorption * 0.7f + foliageShare * 0.2f + t.snow * 0.25f, 0.0f, 0.95f);
    if (foliageShare > 0.35f && t.enclosure > 0.25f) t.label = t.skyOpen < 0.3f ? "dichter Wald" : "Wald";
    else if (t.skyOpen < 0.15f && t.enclosure > 0.85f) t.label = t.meanDistance < 4.0f ? "Innenraum/Gang" : "Hoehle/Halle";
    else if (t.enclosure > 0.45f && t.skyOpen > 0.4f) t.label = "Schlucht";
    else if (t.enclosure > 0.45f) t.label = "ueberdacht";
    else t.label = "offen";
    target_ = t;

    if (state_.meanDistance == 0.0f) state_ = target_; // first result
    mix(state_.enclosure, target_.enclosure);
    mix(state_.skyOpen, target_.skyOpen);
    mix(state_.meanDistance, target_.meanDistance);
    mix(state_.absorption, target_.absorption);
    mix(state_.reverbTime, target_.reverbTime);
    mix(state_.reverbWet, target_.reverbWet);
    mix(state_.reverbSize, target_.reverbSize);
    mix(state_.damping, target_.damping);
    mix(state_.snow, target_.snow);
    state_.label = target_.label;
}

} // namespace vox::audio
