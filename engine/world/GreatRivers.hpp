#pragma once
// Great rivers (D-G47): streams of 100 m3/s and more that cross whole countries.
//
// The network - which cells they pass and how much water they carry - comes from the planet map (PlanetMap::rivers()).
// This class turns each river into real ground: a course without the grid's corners, a water surface that only falls, a
// flood plain cut into the hills (narrow gorges where it breaks through high ground), a meandering channel with sand
// banks, islands, cut-off loops, and a mouth: a delta with several arms, or a funnel the tide keeps open.
//
// A river is worked out when somebody first asks for a place near it, from its cells and the terrain of the generator
// (`Ground`), and then only read; the answer never depends on who asked first. All lengths here are meters, heights
// are meters above the sea, positions are planet coordinates.
#include "core/Types.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace vox {

class PlanetMap;

class GreatRivers {
public:
    using Ground = std::function<float(dvec2 p)>; // terrain without the great rivers
    static constexpr float DRY = -1e30f;

    GreatRivers(const nlohmann::json& def, std::shared_ptr<const PlanetMap> planet, int seed, Ground ground);
    ~GreatRivers();

    bool enabled() const { return enabled_; }

    enum Kind : u8 { None, Channel, Oxbow, Arm }; // arm = distributary of a delta
    struct Site {
        float ground = 0.0f;   // height with the river
        float level = DRY;     // water surface where the place belongs to a channel
        float dist = 1e9f;     // to the centre line of the nearest channel
        float half = 0.0f;     // half its width
        float inner = 0.0f;    // -1 outside of a bend .. 1 inside (sand banks)
        Kind kind = None;
        float plain = 0.0f;    // 1 on the flood plain, 0 up the valley side
        float fan = 0.0f;      // 1 inside a delta
        float tidal = 0.0f;    // 1 where the river stands at the level of the sea
        float brine = 0.0f;    // 0..1 how much the sea has its say: salt water comes in with the tide
        float discharge = 0.0f; // m3/s
    };
    // False (site untouched) away from every great river. `h` = ground without it. `minHalf`: channels are at least this
    // wide (views that sample coarsely).
    bool at(dvec2 p, float h, Site& out, float minHalf = 0.0f) const;
    // Only the water surface (Site::level), DRY off the channels.
    float levelAt(dvec2 p, float minHalf = 0.0f) const;
    // Current (m/s, x/z) of the river at a place in or beside a channel (D-W52); 0 in cut-off loops and away from it.
    vec2 currentAt(dvec2 p, float stage) const;
    // Sea off a mouth: muddy and half fresh, no place for corals.
    bool muddyAt(dvec2 p) const;
    // Nothing of a great river within the box around p (cheap; false = maybe).
    bool farFrom(dvec2 p, double reach) const;

    struct Mouth {
        dvec2 pos;       // planet meters, where the river reaches the sea or the larger river
        dvec2 head;
        float discharge, lengthKm;
        bool delta, sea;
    };
    std::vector<Mouth> mouths() const; // works out every river: tools only

private:
    struct River;
    const River& river(int id) const;
    void build(River& r, int id) const;
    const std::vector<int>* riversAt(dvec2 p) const;
    struct Near; // the channel a place belongs to
    bool nearestChannel(dvec2 p, const std::vector<int>& list, float minHalf, Near& out) const;
    dvec2 local(dvec2 p, dvec2 origin) const; // shortest way around the torus

    bool enabled_ = false;
    std::shared_ptr<const PlanetMap> planet_;
    Ground ground_;
    u64 seed_ = 0;
    // worldgen.json "greatRivers"
    float widthScale_ = 5.2f;     // channel width = scale * sqrt(discharge)
    float depthScale_ = 0.42f;    // depth = scale * discharge^0.38
    vec2 plainWidth_{9.0f, 22.0f}; // half width of the flood plain in half channel widths
    float deltaShare_ = 0.65f;    // of the rivers that reach a flat, shallow coast
    std::vector<std::unique_ptr<River>> rivers_;
    std::vector<int> cellIndex_;            // per planet cell: index into lists_, -1 = none
    std::vector<std::vector<int>> lists_;
};

} // namespace vox
