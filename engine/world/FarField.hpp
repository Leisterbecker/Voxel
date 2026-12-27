#pragma once
// The land beyond the voxels (D-R27): nested rings of terrain heights and surface materials around the observer, drawn as a
// height field where rays leave the coarsest level of the clipmap (shaders/farfield.comp). Each ring is a pure function
// of the generator, read in a background job.
#include "core/Types.hpp"

#include <array>
#include <functional>
#include <future>
#include <memory>
#include <vector>

namespace vox {

class WorldGenerator;

// One sample of WorldGenerator::farGrid: terrain without rivers, small lakes and places. Heights in level-0 voxels.
struct FarSample {
    float height = 0.0f;     // ground, or the water surface where `ground` is a liquid
    float trees = 0.0f;      // m: how high the woods stand here
    u16 ground = 0, other = 0; // materials, `share` of the second (0..1)
    float share = 0.0f;
    bool dunes = false;      // in a sand sea
};

struct FarRing {
    static constexpr int N = 256;    // samples along an edge; must match farfield.glsl
    static constexpr int MIPS = 7;   // maxima over 2^1 .. 2^7 cells
    static constexpr int WORDS = 2 * N * N + 21844; // samples, then the maxima
    i64vec2 corner{0};               // sample (0, 0), world voxels (x/z)
    float spacing = 0.0f;            // m
    float highest = 0.0f;            // m above world zero
    bool dunes = false;              // some of it wanders (D-G51) ...
    float sandShift = 0.0f;          // ... and had come so far (m)
    // Per sample: height (float bits, m above world zero, with the woods), materials (12 bits each), share of the
    // second (7 bits), bit 31: the second are the crowns of trees. Then the maxima of the heights, level by level.
    std::vector<u32> words;

    static std::shared_ptr<const FarRing> build(const WorldGenerator& gen, i64vec2 corner, int step);
};

class FarField {
public:
    static constexpr int RINGS = 5;            // must match common.glsl
    static constexpr float SPACING = 32.0f;    // m between the samples of the finest ring, doubles per ring
    static constexpr int SNAP = 16;            // cells: corners lie on multiples of this
    static constexpr float DUNE_STEP = 6.0f;   // m the dunes may be ahead of a ring that still shows their shape (spacing below 100 m)
    static constexpr int SHIFT = 24;           // cells the observer may leave the middle before the ring is read again

    bool enabled = true;
    using SubmitFn = std::function<void(std::function<void()>)>;
    // Follows the observer (world voxels, x/z); reads at most one ring at a time through `submit`, the finest first.
    void update(dvec2 observer, const WorldGenerator& gen, const SubmitFn& submit);
    void reset();                              // new terrain; waits for a running job (it reads the old one)
    bool complete() const { return complete_; } // every ring lies around the observer (or the field is off)
    const std::array<std::shared_ptr<const FarRing>, RINGS>& rings() const { return rings_; }
    ~FarField() { reset(); }

private:
    std::array<std::shared_ptr<const FarRing>, RINGS> rings_;
    std::future<std::shared_ptr<const FarRing>> pending_;
    int pendingRing_ = 0;
    bool complete_ = false;
};

} // namespace vox
