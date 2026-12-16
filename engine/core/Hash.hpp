#pragma once
// Deterministic hashing used for all procedural randomness.
// Everything placed in the world derives from (seed, coordinates), so any chunk can be
// generated independently and in any order with identical results.
#include "core/Types.hpp"

namespace vox {

constexpr u64 splitmix64(u64 x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

constexpr u64 hashCombine(u64 a, u64 b) { return splitmix64(a ^ (b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2))); }

constexpr u64 hash3(i64 x, i64 y, i64 z, u64 seed) {
    u64 h = splitmix64(seed);
    h = hashCombine(h, static_cast<u64>(x));
    h = hashCombine(h, static_cast<u64>(y));
    h = hashCombine(h, static_cast<u64>(z));
    return h;
}
constexpr u64 hash2(i64 x, i64 z, u64 seed) { return hash3(x, 0x5bd1e995, z, seed); }

// Uniform float in [0, 1) from a hash.
// Uses the top 24 bits. To get several values from one hash use hashCombine(h, k), never h >> k.
constexpr float hashToFloat(u64 h) { return static_cast<float>(h >> 40) * (1.0f / 16777216.0f); }

// Small deterministic random stream (PCG-ish) for procedural model generation.
class Rng {
public:
    explicit Rng(u64 seed) : state_(splitmix64(seed)) {}
    u64 next() {
        state_ = splitmix64(state_);
        return state_;
    }
    float uniform() { return hashToFloat(next()); }
    float range(float a, float b) { return a + (b - a) * uniform(); }
    int rangeInt(int a, int bInclusive) {
        return a + static_cast<int>(next() % static_cast<u64>(bInclusive - a + 1));
    }
    bool chance(float p) { return uniform() < p; }

private:
    u64 state_;
};

} // namespace vox
