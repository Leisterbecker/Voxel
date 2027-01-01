#pragma once
// Data of the underwater area (D-U1, docs/UNDERWATER.md), loaded from assets/underwater.json by
// WorldGenerator::loadUnderwater (Underwater.cpp). Everything below the water surface of rivers, lakes and the sea:
// shape of the bed, bed materials by depth and lake character, aquatic flora.
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <string>
#include <vector>

namespace vox {

struct UnderwaterDef {
    // --- Shape of the bed (D-U2). Depths in voxels, scales in voxels.
    float keepTop = 10.0f;        // the top of the water column stays as worldgen made it (reed belt, shallows)
    float shelfMin = 10.0f, shelfMax = 22.0f; // depth range below keepTop that the flat shelf (Schaar) covers
    float shelfScale = 1500.0f;   // noise scale of the shelf width
    float shelfSlope = 0.3f;      // the shelf is this much flatter than the hydrology's profile
    float dropSlope = 1.8f;       // the drop-off (Halde) is this much steeper, until the original depth is reached
    float moundAmp = 0.0f, moundScale = 80.0f; // gentle mounds on the deep floor
    float poolDepth = 0.0f, poolScale = 250.0f, poolThreshold = 0.2f; // river pools (Kolke)

    // --- Lake characters (D-U3): a lake's bed, flora and finds follow one of these.
    struct Band {
        float depth = 1e30f;           // voxels: this band reaches down to here (below the surface)
        MaterialId top = AIR, alt = AIR, sub = AIR;
        float mix = 0.0f;              // share of `alt` in the top layer (speckles)
    };
    struct Patch {                     // material patches on the bed (chara lawns, leaf litter, shell beds)
        MaterialId material = AIR;
        vec2 depth{0.0f, 1e30f};       // voxels
        float share = 0.1f, scale = 40.0f; // share of the area in the depth window; noise scale in voxels
        float threshold = 0.0f;
        u64 seed = 0;
    };
    struct Character {
        std::string name, label;
        float weight = 1.0f;
        vec3 altitude{1e30f, 1e30f, 1.0f}; // above x..y (voxels) the weight is multiplied by up to z
        std::vector<Band> bands;
        std::vector<Patch> patches;
        std::vector<int> biomes;       // surface biomes (and their micro-biomes) whose water always has this character
        float steep = 1.0f;            // bed slope above which the drop-off shows `steepMat`
        MaterialId steepMat = AIR;
        // Sea floor shape (D-U5): rock reefs raised from the floor, sand ripples and dunes.
        float reef = 0.0f, reefScale = 400.0f;          // voxels: height of reef ridges, their spacing
        float ripple = 0.0f, rippleLen = 12.0f, rippleDepth = 300.0f; // ripples only above rippleDepth (voxels)
        float dune = 0.0f, duneLen = 250.0f;
        float mottle = 0.0f, mottleScale = 30.0f; // lumpy small relief (D-U19): breaks the voxel steps of wide flat floors
        // Warm sea (D-U7): water temperature window (deg C at sea level, soft by `tempFade`), steep-slope fallback.
        float tempMin = -1e30f, tempMax = 1e30f, tempFade = 1.5f;
        bool onSteep = false;           // steep sea floor takes the onSteep character with the largest weight
        // Deep sea (D-U10): window of the bed depth below sea level (voxels, soft by `depthFade`), and characters that
        // only occur on mid-ocean ridges (diverging plate borders of the planet map).
        float depthMin = -1e30f, depthMax = 1e30f, depthFade = 300.0f;
        bool ridgeOnly = false;
        // Polar sea (D-U12): furrows ploughed by grounded icebergs (long grooves, voxels deep, along a slowly turning
        // direction).
        float scour = 0.0f, scourScale = 300.0f, scourWidth = 0.1f;
        // Lava fingers (D-U33): ridges running down the slope out to sea (direction from the planet map), voxels.
        float finger = 0.0f, fingerSpacing = 400.0f, fingerWidth = 0.35f, fingerShare = 0.5f, fingerScale = 6000.0f;
        float fingerYouth = 0.0f; // fingers only where the volcanic land is young (volcanicYouth above this, D-U35); 0 = everywhere
        // Current channels on the shelf (D-U34): tidal currents run along the coast and scour channels into the sand, with shell
        // banks (Schillbaenke) on their rims, sand waves between them and current ripples across the flow. Voxels.
        float chanDepth = 0.0f, chanSpacing = 1600.0f, chanWidth = 0.3f, chanStretch = 8.0f, chanFlat = 0.4f;
        float waveHeight = 0.0f, waveLen = 160.0f, waveSkew = 0.75f; // sand waves between the channels (asymmetric)
        float curRipple = 0.0f, curRippleLen = 8.0f;                 // current ripples, crests across the flow
        float bankHeight = 0.0f, bankShare = 0.5f, bankLen = 600.0f;  // shell banks along the rims
        MaterialId chanTop = AIR, chanAlt = AIR, bankTop = AIR, bankAlt = AIR;
        float chanMix = 0.0f, bankMix = 0.0f;
        // Stronger in front of river mouths (D-U36): the tidal current of a mouth reaches `mouthReach` times its brackish plume
        // (at most `mouthMax`, voxels); there the channel field takes up to `mouthShare` more of the bed, from `mouthMinDepth`
        // (voxels) on, its channels are deeper and wider by the factors and turn towards the river's flow (`mouthTurn`). Only
        // the larger rivers: strength rises from `mouthRiverMin` to `mouthRiverFull` half width.
        float mouthReach = 0.0f, mouthMax = 60000.0f, mouthShare = 0.0f, mouthMinDepth = 0.0f;
        float mouthDepth = 0.0f, mouthWidth = 0.0f, mouthTurn = 0.0f;
        float mouthRiverMin = 0.0f, mouthRiverFull = 1.0f; // river half widths (voxels): no current below, full strength above
        // Squeezed in narrow waters (D-U38): where two coasts (planet map with the shore warp) are at most `straitMax` apart across
        // and the water runs on at both ends for `straitOpen` times that width, the channel field takes up to `straitShare` more of
        // the bed, reaches from `straitMinDepth` down to `straitMaxDepth` (voxels), its channels are deeper and wider by the factors
        // and turn onto the strait's axis (`straitTurn`). Full strength at `straitFull` width and narrower (voxels).
        float straitMax = 0.0f, straitFull = 0.0f, straitOpen = 2.0f, straitShare = 0.0f, straitMinDepth = 0.0f, straitMaxDepth = 0.0f;
        float straitDepth = 0.0f, straitWidth = 0.0f, straitTurn = 0.0f;
        // Fringing reef (Saumriff): the bed shallower than `fringeEdge` is built up to a reef flat at `fringeCrest`
        // (a shallow moat behind the crest), dropping at `fringeWall` times the slope back to the old bed; grooves
        // (ridged noise) cut sand channels into the edge. Voxels.
        float fringeCrest = 0.0f, fringeEdge = 0.0f, fringeJitter = 0.0f, fringeJitterScale = 300.0f;
        float fringeMoat = 0.0f, fringeWall = 4.0f, fringeRough = 0.0f;
        float grooveScale = 200.0f, grooveWidth = 0.0f, grooveCut = 0.0f;
        // Patch reefs (Fleckenriffe, Korallenköpfe): flat-topped knolls of `patchHeight` where a noise field is above
        // the share threshold; their tops and sides take `patchTop`/`patchAlt` (`patchMix`).
        float patchHeight = 0.0f, patchScale = 150.0f, patchThreshold = 1.0f;
        MaterialId patchTop = AIR, patchAlt = AIR;
        float patchMix = 0.0f;
        u64 seed = 0;
    };
    std::vector<Character> characters;
    float characterScale = 6000.0f;    // voxels
    std::vector<Character> sea;        // sea floor characters (D-U5): rocky reef, sand, mixed ground
    float seaScale = 15000.0f;         // voxels
    int riverMouth = -1;               // character of the muddy sea off a great river (D-G47)
    float seaSteep = 1e30f;            // slope above which the sea floor is always rocky (the onSteep character)
    bool bedSlopeFlora = true;         // sea flora chooses by the steepness of the finished bed, not the coarse terrain (D-U25)
    float seaTempDefault = 10.0f;      // deg C: water temperature without the planet map (D-U7)
    float ridgeKm = 40.0f;             // km: width of a mid-ocean ridge zone around diverging plate borders (D-U10)
    // Submarine canyons (D-U14): valleys cut into the continental slope, running downslope (along the gradient of the
    // coast distance of the planet map), from heads at the shelf edge to their mouths on the rise. Voxels.
    struct Canyons {
        bool enabled = false;
        vec2 depth{1400.0f, 26000.0f};   // bed depth of the heads and of the mouths
        vec2 fade{2500.0f, 6000.0f};     // cut ramps in below the head and out above the mouth over this
        float minCoastKm = 8.0f;         // not in fjords and straits near the coast
        float maxCoastKm = 120.0f;       // only on the slope off a coast (faded out from 75 %)
        float share = 0.65f, regionScale = 1.2e6f; // share of the slopes with canyons, patch size
        float spacing = 1.4e5f;          // noise scale across the slope (≈ distance of neighbouring canyons)
        float stretch = 6.0f;            // along the slope the noise is this much longer
        float width = 15000.0f;          // half width at the rim
        float floorShare = 0.18f;        // flat floor as share of the half width
        float cut = 3500.0f;             // deepest cut below the slope
        float meander = 9000.0f, meanderScale = 70000.0f; // sideways swing of the course
        // Gullies: a finer, shallower set of the same kind on the upper slope.
        float gullyCut = 600.0f, gullySpacing = 30000.0f, gullyWidth = 2500.0f, gullyFoot = 9000.0f;
        // Debris fans (D-U21): below the mouth the canyon's load spreads as a raised lobe along its line, widening with
        // the distance; it starts where the cut fades out. 0 height = none.
        float fanHeight = 0.0f, fanDepth = 9000.0f, fanSpread = 3.0f;
    };
    Canyons canyons;
    // Coral walls (D-U24): steep sea bed (mostly canyon walls) inside the depth and temperature window of `character`
    // takes it in patches (`share` of a noise field of `scale` voxels) instead of the bare onSteep rock.
    struct CoralWalls {
        int character = -1;
        float share = 0.0f, scale = 4000.0f;
    };
    CoralWalls coralWalls;
    // Overlays (D-U27 seagrass meadows, D-U28 maerl): sea bed whose character is one of `replace` (bit mask over sea
    // characters) takes `character` in patches (`share` of a noise field of `scale` voxels) between `minDepth` and `maxDepth`
    // (soft edges `depthFade`, voxels) and inside the character's temperature window. Overlays leave the shares of all other
    // characters as they were; the first that claims a spot wins.
    struct Overlay {
        int character = -1;
        u64 replace = 0;
        float share = 0.0f, scale = 6000.0f, minDepth = -1e30f, maxDepth = 120.0f, depthFade = 30.0f;
        u64 seed = 0;
        std::vector<u8> rock; // per rock type of the rock map (D-G32): 1 = here; empty = over any rock (D-U32)
    };
    std::vector<Overlay> overlays;
    // River mouths (D-U23): a brackish character in a plume in front of every river that reaches the sea; the plume
    // reaches `reach` + `perWidth` x the river's half width, `stretch` times as far out along the flow as across it.
    struct Estuary {
        bool enabled = false;
        int character = -1;
        float reach = 3000.0f, perWidth = 30.0f, maxReach = 25000.0f; // voxels; perWidth: per voxel of half width
        float stretch = 1.8f, back = 0.5f;      // along the flow out to sea / back towards the land
        float minHalfWidth = 30.0f;             // voxels: smaller streams make no brackish water
        float maxDepth = 250.0f, depthFade = 50.0f; // voxels
        float edge = 0.12f, edgeScale = 600.0f;  // ragged border: noise amplitude (of 0..1 strength), scale (voxels)
        u64 epoch = 0;                          // unique per load: key of the per-thread mouth cache
    };
    Estuary estuary;
    // Seamount fine form (D-U15) on the planet map's submerged peaks: where the planet elevation stands above every point
    // of a ring around it. Flank gullies (downslope from the summit), parasitic cones with craters, flat tops of old
    // seamounts (guyots), rough lava. Voxels unless noted.
    struct Seamounts {
        bool enabled = false;
        float ringKm = 25.0f;                   // ring the peak must rise above
        vec2 rise{100.0f, 500.0f};              // m above the highest ring point: mask from 0 to 1
        vec2 depth{2500.0f, 4000.0f};           // the fine form fades in from x to y below the sea
        float minCoastKm = 12.0f;               // not around islands
        float gullyCut = 700.0f, gullySpacing = 25000.0f, gullyWidth = 2500.0f, gullyStretch = 5.0f, gullyFloor = 0.25f;
        float coneCell = 25000.0f, coneChance = 0.35f;
        vec2 coneRadius{2000.0f, 6000.0f}, coneHeight{500.0f, 1800.0f};
        float craterShare = 0.4f, craterDepth = 0.35f;
        float guyotShare = 0.4f, guyotScale = 6.0e5f, guyotEdge = 300.0f;
        vec2 guyotDepth{4000.0f, 14000.0f};     // depth range of the planed tops
        float rough = 30.0f, roughScale = 600.0f;
        // Summits (D-U17): the upper part of a seamount takes its own sea character; rubble tongues on the lower flanks.
        int summitCharacter = -1;
        vec2 summitRise{250.0f, 600.0f};        // m above the highest ring point: 0..1
        vec2 summitDepth{1500.0f, 30000.0f};    // bed depth window
        float apronHeight = 0.0f, apronScale = 12000.0f;
    };
    Seamounts seamounts;
    // Reef systems of warm seas (D-U16): barrier reefs along the coasts (a reef line at a distance from the shore, passes,
    // a lagoon behind) and atolls on warm seamounts (a reef ring on a contour of the seamount, a lagoon inside, a steep wall
    // outside). The crest stays just below the untouched top. Voxels unless noted.
    struct Reefs {
        bool enabled = false;
        vec2 temperature{21.0f, 23.0f};         // deg C: reefs fade in between
        float crest = 15.0f, rough = 4.0f;      // crest depth below the surface, its roughness
        int reefCharacter = -1, lagoonCharacter = -1; // sea characters on the crest / in the lagoon
        // Barrier reefs
        float barrierShare = 0.6f, barrierRegion = 1.5e6f;
        vec2 barrierKm{2.5f, 9.0f};             // km off the coast (warped like the coast), varying along it
        float barrierScale = 3.0e5f, barrierWiggleKm = 0.3f, barrierWiggleScale = 40000.0f;
        float barrierWidth = 2500.0f;           // half width of the flat crest
        float backSlope = 0.15f, wallSlope = 1.2f; // depth per distance behind (lagoon side) and in front of the crest
        vec2 barrierBase{350.0f, 700.0f};       // no reef where the bed is deeper than this (fades out)
        float passScale = 30000.0f, passShare = 0.12f;
        // Atolls
        float atollShare = 0.6f, atollScale = 6.0e5f;
        float atollRise = 800.0f;               // m: the ring follows this rise above the mean of the seamount's ring (D-U15)
        float atollWidth = 3500.0f;             // half width of the ring's crest
        vec2 lagoonDepth{250.0f, 500.0f};
        float atollWall = 1.5f, atollBack = 0.4f;
    };
    Reefs reefs;
    // Blue holes (D-U18, UnderwaterHoles.cpp): round shafts in shallow warm sea floors, at most one per cell. Rim, funnel,
    // vertical wall and floor are a height field; the caves area adds the hollows below. Voxels unless noted.
    struct BlueHoles {
        bool enabled = false;
        double cell = 40000.0;
        float chance = 0.5f;
        int tries = 6;                          // hashed candidates per cell, the first that fits wins
        vec2 temperature{22.0f, 24.0f};         // deg C: holes fade in between
        vec2 bed{20.0f, 250.0f};                // shaped bed depth at the center (lagoons, reef flats, shallow banks)
        vec2 radius{150.0f, 1500.0f};
        float radiusPow = 2.0f;                 // > 1: small holes are more common
        vec2 depth{600.0f, 2000.0f};            // floor below sea level
        float minShaft = 0.6f;                  // the shaft is at least this times its diameter deep
        float ringMax = 400.0f;                 // around the hole (1.5 radii) the bed must be sea no deeper than this
        float funnel = 0.1f, funnelDrop = 50.0f; // funnel inside the outline (share of the radius) and its drop
        float lip = 12.0f, lipWidth = 0.15f;    // raised rim outside the outline
        float lobes = 0.12f;                    // outline swings in and out by this share of the radius
        float rough = 5.0f, roughScale = 25.0f; // ragged wall
        float floorRough = 15.0f;
        float mound = 0.15f, moundRadius = 0.6f; // debris mound: share of the shaft depth, share of the radius
        float inner = 0.5f;                     // the hole's character starts this far into the funnel
        int character = -1;                     // sea character of the shaft
        float reach = 0.0f;                     // largest distance from a center that a hole changes (computed)
        // Karst holes (D-U20): cooler coastal sea on karst rock (limestone, chalk, dolomite of the rock map), checked in
        // a cell only when it has no warm hole. Smaller, with a bare rock rim; never reach further than warm holes.
        struct Karst {
            bool enabled = false;
            float chance = 0.4f;
            std::vector<u8> rock;               // per rock type: 1 = karst
            float coastKm = 10.0f;              // planet coast distance at most
            vec2 bed{30.0f, 400.0f}, radius{100.0f, 800.0f}, depth{300.0f, 1200.0f};
            float radiusPow = 2.0f, ringMax = 600.0f;
            float funnel = 0.15f, funnelDrop = 30.0f, lip = 3.0f, lobes = 0.2f, mound = 0.2f;
            int character = -1;
        };
        Karst karst;
    };
    BlueHoles blueHoles;
    // Gas vents of the methane seeps (D-U31, UnderwaterSeeps.cpp): points the rendering area lets bubbles rise from.
    // One hashed candidate per cell; it is a vent where the floor is the seep character, well inside it. Voxels unless noted.
    struct SeepVents {
        bool enabled = false;
        int character = -1;      // sea character of the seeps
        double cell = 60.0;      // grid of candidates
        float share = 0.35f;     // of the cells that carry a vent
        float inside = 0.3f;     // at least this far inside the seep character (0 border … 1 well inside)
        vec2 rate{1.0f, 4.0f};   // bubbles per second of one vent (strong vents are rare)
    };
    SeepVents seepVents;
    // Result of WorldGenerator::reefSite: what a reef system makes of a column of the warm sea.
    struct ReefSite {
        float target = 1e30f;                   // voxels below the surface the bed is raised to (1e30 = nothing)
        int character = -1;                     // sea character override (crest / lagoon), -1 = none
    };
    Character river;                   // rivers and streams (bands by depth)
    Character greatRiver;              // sandy beds of the great rivers (D-G47): biomes with "sandyRiver"
    float riverDepthJitter = 3.0f;     // voxels of noise on band borders

    // --- Aquatic flora (D-U4): candidates of the vegetation layers that fall into water.
    struct Flora {
        int structure = -1;
        int layer = 0;
        vec2 depth{0.0f, 1e30f};       // voxels
        float fade = 3.0f;             // voxels: weight fades in/out at the window edges
        u64 where = 0;                 // bits 0..15: lake characters, 16..61: sea characters, 62: great rivers, 63: rivers
        float density = 0.1f;
        float clusterScale = 0.0f, clump = 0.0f; // voxels; groups and gaps like vegetation clusters
        float steepMax = 1e30f;        // only on gentler bed
        float steepMin = -1.0f;        // D-U25: only on steeper bed (steepness of the finished bed, e.g. canyon walls)
        int reef = 0;                  // D-U7: +1 only on patch reefs, -1 only beside them (sand), 0 anywhere
        float tempMax = 1e30f;         // D-U13: only where the sea temperature is at most this (deg C), e.g. drift ice
        float tempMin = -1e30f;        // D-U27: only where the sea temperature is at least this (deg C)
        u8 zones = 0;                  // D-U37: current channels (D-U34) only: bit 0 sand, 1 channel floor, 2 shell bank; 0 = anywhere
        u64 seed = 0;
    };
    std::vector<Flora> flora;
    std::vector<u8> alongFlow;         // per structure index: model's +x points downstream
    std::vector<u8> submerged;         // per structure index: stamped only into water (cut at the surface)
    std::vector<std::string> findLabel; // per structure index: label of a find (wreck, ruin), "" for plain flora (D-U6)
    static constexpr u64 RIVER = 1ull << 63, GREAT_RIVER = 1ull << 62;
    static constexpr u32 SEA_SHIFT = 16, MAX_SEA = 46; // sea characters take bits 16..61 of Flora::where

    // --- Sunken portal shrines (D-U9, portal shrines D-P5): at most one per planet cell of `cellKm`, on the shelf.
    struct Shrines {
        bool enabled = false;
        int cellsPerAxis = 20;                 // planet size / cell, so cells tile the torus and names repeat with it
        double cell = 0.0;                     // voxels
        vec2 planetDepth{-40.0f, -8.0f};       // m: candidates where the planet map is this deep (shelf)
        vec2 depth{60.0f, 600.0f};             // voxels: the real bed must lie this deep below sea level
        int candidates = 24;                   // hashed tries per cell
        std::vector<std::string> first, second; // name parts: "Schrein der " + first + second
        std::string prefix = "Schrein der ";
        int structures[2][3] = {{-1, -1, -1}, {-1, -1, -1}}; // [cool/warm][sockets - 1]
        float warmFrom = 20.0f;                // deg C sea temperature for the warm (coral) shrine
        int chest = -1;                        // structure of the chest that holds a stone for a neighbour's shrine
        u64 permA = 1, permB = 0;              // name permutation over the cells
    };
    Shrines shrines;
};

} // namespace vox
