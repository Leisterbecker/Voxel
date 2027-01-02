#pragma once
// Procedural world generator.
//
// Everything is a pure function of (seed, position): any chunk at any level of detail can
// be generated independently, in parallel and in any order. Coarse levels sample the same
// functions at a coarser step, so distant terrain matches near terrain.
//
// Pipeline per chunk:
//   1. Column data (cached per 32x32 column): height, surface biome, slope, rivers, paths,
//      plus the list of structures (trees, houses, ruins...) touching that column.
//   2. Terrain fill: surface / subsurface / rock strata, water below sea level.
//   3. Caves (3D noise: large caverns + tunnels), painted by underground biome.
//   4. Small details: grass blades, flowers, crystals, stalactites, mushrooms, vines.
//   5. Structure stamping from the pre-baked StructureLibrary.
#include "world/CaveGenesis.hpp"
#include "world/Chasm.hpp"
#include "world/Chunk.hpp"
#include "world/GreatRivers.hpp"
#include "world/Hydrology.hpp"
#include "world/Landscape.hpp"
#include "world/Materials.hpp"
#include "world/Catacombs.hpp"
#include "world/CaveChambers.hpp"
#include "world/SeaCaves.hpp"
#include "world/Mines.hpp"
#include "world/Ores.hpp"
#include "world/Wonders.hpp"
#include "world/Noise.hpp"
#include "world/Planet.hpp"
#include "world/Underwater.hpp"
#include "world/TreeFall.hpp"
#include "world/Windthrow.hpp"
#include "world/Site.hpp"
#include "world/Structures.hpp"

#include <array>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox {

struct SurfaceBiome {
    std::string name;
    std::string label; // display name (UI), defaults to name
    int priority = 0;
    vec2 temperature{-10, 10}, humidity{-10, 10}, elevation{-1e9f, 1e9f};
    bool climateRestricted = false;
    MaterialId surface = AIR, subsurface = AIR, underwater = AIR /* underwater.json */, cliff = AIR, path = AIR;
    float cliffSlope = 1.5f; // slope (rise per voxel) above which the cliff material shows ("cliffSlope", D-G24)
    float subsurfaceDepth = 0.6f; // meters
    std::vector<MaterialId> strata;
    bool sandyRiver = false; // rivers here flow over sand and silt (D-G47)
    bool ownRock = false; // keeps its strata on every rock (D-G32), e.g. badlands
    int beds = -1;        // its own layers, laid like those of the rock provinces ("beds", D-G49)
    float strataThickness = 2.0f; // meters
    float grassDensity = 0.0f;
    int grassMaxHeight = 4; // voxels
    // Ground features (D26): footpath and old-path networks (multipliers on the path width, 0 = none), mud share.
    float trails = 0.0f, oldPaths = 0.0f, mud = 0.0f;
    std::string rootTree = "-"; // tree over a cave mouth between its roots, "" none, "-" the usual old oak (D-G43)
    vec2 standMean{12.0f, 1e6f}; // climate biomes: annual mean (deg C) and height (m) where their stands count (D-G45)
    float standAbove = -1e6f;
    int akin = -1;           // counts as this biome for places, villages, banks and caves ("akin", D-G42)
    bool canopy = false;     // forest-like (D-G8): borders to open biomes form forest edges
    float gameTrails = 0.0f; // width multiplier of animal trails to water (D-G7), default 1 where trails > 0
    MaterialId trailMat = AIR, oldPathMat = AIR, cobbleMat = AIR, mudMat = AIR, mudWetMat = AIR;
    float grassTallShare = 0.0f; // rough share of the area covered by tall-grass patches
    int grassTallHeight = 0;     // voxels, tallest blade inside such a patch
    MaterialId grassSeed = AIR;  // optional seed-head tip on tall blades
    std::vector<MaterialId> grass;
    // A closed stand of reed, saw sedge or willows (D-G58): stems per voxel column with one outline on every level of
    // detail. Structures of the floor layer end after two levels, a sea of reed must reach the horizon.
    struct Thicket {
        std::vector<MaterialId> materials;
        MaterialId head = AIR;    // panicles, near levels only
        vec2 height{0.0f};        // voxels
        float density = 0.0f;     // share of the columns with a stem on level 0
        float share = 1.0f;       // rough share of the ground inside the stand, the rest are gaps
        float scale = 100.0f;     // of the gaps, voxels
        float wade = 0.0f;        // deepest water it stands in, voxels
        int fromLevel = 0;
    } thicket;
    float flowerDensity = 0.0f;
    std::vector<MaterialId> flowers;
    MaterialId flowerStem = AIR;
    struct Vegetation {
        int layer;
        int structure;
        float density;
        float clusterScale = 0.0f; // voxels; groups and gaps of this size (0 = evenly scattered)
        float clump = 0.0f;        // 0..1 strength of the grouping (mean density stays the same)
        u64 seed = 0;
        bool clearing = true; // thinned in clearings / thickened at their edges (layer role)
        SiteRule site;        // biome-specific site preference of this entry (D-G8), on top of the structure's
        bool standTree = false; // canopy tree that a forest stand replaces by its own species mix (D-G31)
    };
    std::vector<Vegetation> vegetation;
    // Landscape variety (D-G4). Clearings: forest gaps where large trees are missing, bushes and young trees thicken
    // at their edges, and the grass under the closed canopy is thinner.
    float clearingScale = 0.0f, clearingThreshold = 1.0f, clearingEdgeBoost = 0.0f, canopyGrass = 1.0f;
    // Grass density varies in patches (0 = even carpet).
    float grassVariation = 0.0f, grassVariationScale = 120.0f;
    // Flowers grow in clumps of mostly one color (0 = evenly scattered).
    float flowerClump = 0.0f;
    // Ground patches: another surface material (moss, bare earth, leaf litter) in blobs, with less grass.
    struct GroundPatch {
        MaterialId material = AIR;
        float scale = 0.0f;     // voxels
        float threshold = 1.0f; // noise level above which the patch exists (from its share)
        float grass = 0.0f;     // grass density factor inside
        float share = 0.0f;     // of the ground (stands scale it, D-G31)
        u64 seed = 0;
        SiteRule where;         // only on matching sites (D-G5, JSON "site"); thins the patch elsewhere
    };
    std::vector<GroundPatch> groundPatches;
    // Micro-biomes: patches of a variant biome inside this one (D-G4). `parent` links a variant to its biome.
    struct Patch {
        int biome = -1;
        float scale = 0.0f, threshold = 1.0f;
        float share = 0.0f; // of the area (landscape types scale it, D-G23)
        float flat = 0.0f;  // only on ground up to this slope (salt flats, clay pans, D-G49), 0 = anywhere
        // Where on the hill it lies (D-G50, "place"): soft windows [lo, hi, soft]; share then counts inside of them.
        bool placed = false;
        vec3 position{-2, 2, 0.15f}, north{-2, 2, 0.2f}, slope{-1, 9, 0.05f};
        // Rare ones ("rare"): only inside a second, much wider noise, so several patches lie together and then none for kilometres.
        float rareScale = 0.0f, rareThreshold = 2.0f;
        float steep = 0.0f; // more of it on steep ground (added to the noise): places that were never logged (D-G31)
        u64 seed = 0;
    };
    std::vector<Patch> patches;
    int parent = -1;
    int variantOf = -1;      // biome or micro-biome it was derived from (D-G53)
    // "wetland" / "shore": never chosen by climate; set from hydrology (silted basins, water edges) where the
    // climate biome is listed in `from`.
    std::string special;
    std::vector<int> specialFrom;
    // Terrain shaping, blended by climate membership.
    float heightOffset = 0.0f, terraceStep = 0.0f, terraceStrength = 0.0f;
    vec3 mapColor{0.5f}; // sRGB 0..1, for maps ("mapColor" in biomes.json, else the surface material color)
};

// Shape that grows on cave floors, ceilings or walls (D-H4, D-H5, CaveFeatures.cpp), caves.json "features".
struct CaveFeature {
    enum class Type {
        Stalactite, Stalagmite, Column, Curtain, Straws, Terrace, Rubble, Crystals, Basalt, Mushrooms, Roots, Fern,
        Shelf, Flow, Vines, Cushion, Web, Glowworms, Bones, Skeleton, Tuft, Lantern, Vent, Geode, Pool,
        Dune, Eggs, Comb, Beard, Lianas, Rose, Curl, Bubble, Ropes, Snag, Feather, Hoodoo
    } type;
    enum Surface : u8 { FLOOR = 0, CEILING = 1, WALL = 2 } surface = FLOOR;
    std::array<MaterialId, 3> materials{AIR, AIR, AIR}; // main, second colour, detail (depends on the type)
    vec2 size{10.0f};    // voxels: smallest and largest (length, height or radius)
    float chance = 0.0f; // per anchor of its grid
    bool inWater = false; // grows on the bed of a lake (D-H14)
};

// Look of the bare rock in an underground biome (D-H4): layers, veins and patches on the visible faces.
struct CaveRock {
    std::vector<MaterialId> layers; // walls and ceilings in warped bands; empty = `wall`/`ceiling`
    float thickness = 10.0f;        // voxels per band
    struct Patch {
        // Spots and streaks (running down walls) from noise, veins as thin lines, speckles as single dots; cracks and
        // pebbles from cells (their borders, some of their bodies); band = old water line at a height of the room.
        enum class Pattern : u8 { Spots, Vein, Speckle, Streak, Cracks, Pebbles, Band } pattern;
        MaterialId material;
        float threshold; // on noise -1..1 (spots, streaks), else share or width
        float scale;     // 1 / voxels
        u8 faces;        // 1 floor, 2 wall, 4 ceiling
        vec2 level{0.0f}; // band: from, to (voxels relative to the room's centre)
    };
    std::vector<Patch> patches;
};

// Character of one cave room (D-H5): which rock, growth and centrepiece a chamber of a biome has.
struct CaveRoom {
    std::string name, label;
    float weight = 1.0f;
    MaterialId wall = AIR, floor = AIR, ceiling = AIR;
    CaveRock rock;
    std::vector<CaveFeature> features[2][3]; // [small, large grid][floor, ceiling, wall]
    std::vector<CaveFeature> centre;         // one of them in the middle of the room (chance each)
    vec2 density{0.7f, 1.25f};               // factor on all chances, one value per room
};

// Caves of the sea (D-H23, caves.json "seaCaves"), lengths in voxels.
struct SeaCaveLook { // underwater biome of a hall and the passages to it
    struct Find {
        int structure;
        float chance;
        bool onShore;
    };
    CaveRoom room;
    float weight = 1.0f, mouth = 0.0f; // as a room, as the way in
    bool heat = false;                 // belongs to the lava belt
    u8 kinds = 0;                      // bits of SeaCave::Kind
    vec2 depth{0.0f}, temperature{0.0f}; // m below the sea, deg C of the sea at its surface
    std::vector<Find> finds;
};
struct SeaCaveSettings {
    i64 cell = 0; // 0 = none
    float grotto = 0.0f, cliff = 0.0f, pit = 0.0f, dome = 0.0f, shrine = 0.0f, camp = 0.0f;
    float coastRise = 0.0f, bedRise = 0.0f, heatNear = 0.0f; // heatNear in m
    std::array<std::string, 4> labels;
    HideoutSettings hideout; // D-H24
    std::vector<SeaCaveLook> looks;
    MaterialId block, blockDark, bronze, pearl, shell, rune, plank, cloth, lamp, ash, bone, iron;
};

// Depth layer of the underground (D-H2, caves.json "layers"): from `top` m below the surface down to the next layer.
struct CaveLayer {
    std::string name, label;
    float top = 0.0f;       // m below the surface (boundaries are warped)
    float threshold = 0.0f; // added to caves.cheeseThreshold (< 0: more cave space)
    float tunnel = 1.0f;    // factor on caves.tunnelWidth
    float large = 0.0f;     // 0..1 share of the large-scale cavern noise (halls)
    float largeNorm = 1.0f; // 1 / sqrt((1 - large)^2 + large^2), keeps the spread of the mixed noise
};

// Glowing crystals on the ceiling of a large hall, like a night sky (D-H7, caves.json "forms.skies"): in a winding band and
// in clusters, with darkness between them. Only some halls have one.
struct CaveSky {
    struct Growth {
        CaveFeature feature;
        float hue; // 0..1: the part of the sky where it grows (colours drift over the ceiling), < 0 = everywhere
    };
    std::string name, label;
    float weight = 1.0f;
    std::unordered_map<int, float> biomes; // underground biome -> factor on the weight
    float band = 0.5f;                     // 0 = clusters only .. 1 = band only
    float bandWidth = 90.0f;               // voxels
    float scatter = 0.05f;                 // density between the clusters
    float density = 2.0f;                  // factor on all chances
    std::vector<Growth> growth[2];         // [small, large grid]
};

// Placed cave with a shape of its own (D-H6, CaveForms.cpp). Lengths in level-0 voxels.
struct CaveForm {
    enum class Type : u8 {
        None, Canyon, LavaTube, Shaft, Cavern, Maze, Bedding, Terraces, Helix, Keyhole, Cathedral, Bubbles, Needles,
        Collapse, Fissures, Hidden, Gallery, Spiral, // the last two link other forms
        RootHall, LakeHall, ForgeHall, // of a wonder (D-H18, D-H19, D-H33)
        Lookout // from a passage to a window high in the wall of a hall (D-H38)
    } type = Type::None;
    const std::string* label = nullptr;
    dvec3 origin{0.0};            // middle of the floor (links: one end)
    dvec3 to{0.0}, port{0.0};     // links: the other end; forms: where links arrive
    dvec3 lo{0.0}, hi{0.0};       // bounding box
    float a = 0, w = 0, h = 0;    // half length or radius, half width, height
    vec2 dir{1.0f, 0.0f};         // direction of its long axis
    std::array<float, 4> k{};     // random numbers 0..1, their use depends on the type
    u64 seed = 0;
    bool links = false;           // links may lead to it
    bool stream = false;          // lava tube with a stream of lava along its floor (D-H10), canyon with a river (D-H14)
    const CaveSky* sky = nullptr; // D-H7
    float deck = 0.0f;            // > 0: canyon of a dwarven bridge (D-H17), its height above the floor
    int axis = -1;                // passage of the net (D-H6): to the next cell in 0 = x, 1 = z, 2 = y
    CaveGenesis::Kind genesis = CaveGenesis::Kind::None; // passage: what made it (D-H37)
    bool storey = false;          // it runs level on a storey: at `level` above its origin, after ramps this long at both ends
    float level = 0.0f;
    vec2 ramp{0.0f};
    std::array<CaveBeat, 4> beats{}; // narrow places and rooms along a passage (D-H38)
    int beatCount = 0;
    bool wonder = false;          // belongs to a wonder: port, to = caves at both ends, passages always lead there
};

// Kind of placed cave, caves.json "forms".
struct CaveFormType {
    CaveForm::Type type = CaveForm::Type::None;
    std::string label;
    vec2 size{0.0f}, width{0.0f}, height{0.0f}; // smallest and largest (voxels)
    std::vector<float> layerWeight;             // per CaveLayer
    std::unordered_map<int, float> biomes;      // underground biome -> factor on the weight
    float sky = 0.0f;                           // chance of a glowing sky (D-H7)
};

struct UndergroundBiome {
    std::string name;
    std::string label; // display name (UI), defaults to name
    std::vector<float> layerWeight; // per CaveLayer: chance of this biome in a region (0 = not in that layer)
    // Factor on it per climate class of the surface above (PlanetMap::climateClass, D-H8), down to the lava belt.
    std::array<float, PlanetMap::CLIMATE_CLASSES> climate = [] { std::array<float, PlanetMap::CLIMATE_CLASSES> a; a.fill(1.0f); return a; }();
    float window = 1.0f;            // factor in and around cold windows (D-H9)
    bool windowOnly = false;        // occurs nowhere else
    float caveBias = 0.0f;          // > 0: larger caverns
    MaterialId liquid = AIR;
    std::vector<CaveRoom> rooms;    // characters of its chambers (D-H5), at least one
    int roomGrid = 0;               // 0 = small rooms (narrow caves near the surface), 1 = large ones (deep halls)
    std::unordered_map<int, float> surfaceAffinity; // surface biome index -> weight factor 1 + value (shallow only)
    float affinityDepth = 40.0f;                    // affinity fades out over this depth (m)
    vec3 mapColor{0.5f};                            // sRGB 0..1 ("mapColor", else the floor/wall material color)
    // Haze in its air (D-H39): only the light of what glows down there makes it visible.
    struct Air {
        float density = 0.012f;          // 1/m
        vec3 tint{1.0f};                 // linear
        float glow = 1.0f;               // brightness of the light in it
        float banks = 0.4f, size = 14.0f; // share of it in drifting banks, their size (m)
        float drift = 0.15f;             // m/s
    } air;
    float seepage = 0.3f; // 0..1, water seeping through the rock (drips from cave ceilings)
};

// Surface data of one map sample (see WorldGenerator::sampleSurfaceGrid).
struct MapSample {
    enum Flags : u8 { VILLAGE = 1, PATH = 2, RIVER = 4, CHASM = 8 };
    float height = 0;      // level-0 voxels
    float water = 0;       // water surface (voxels): sea level or a river/lake above it
    float temperature = 0; // 0..1
    float humidity = 0;    // 0..1
    BiomeId biome = 0;
    u8 flags = 0;
    u8 ground = 0;         // ground feature bits (WorldGenerator column flags: trail 4, old path 16, cobble 32, mud 64, wallow 128)
    // Site conditions (D-G5)
    float moisture = 0;    // 0..1
    float north = 0;       // -1 south-facing .. 1 north-facing
    float position = 0;    // -1 foot .. 1 crest (D-G50)
    u8 soil = 0;           // Soil
    // Landscape region (D-G23): strongest and second type (255 = none), weight of the strongest, region id.
    u8 land = 255, land2 = 255;
    float landW = 1.0f;
    u32 region = 0;
    u8 rock = 255;         // rock province (D-G32), 255 = none
    u8 stand = 255;        // forest stand type (D-G31), 255 = none
};

// What a point below (or above) the surface is made of, without decorations and structures.
dvec3 galleryFloor(const CaveForm& gallery, float e); // middle of the floor of a gallery at e = 0..1 of its length (CaveForms.cpp)

struct CaveSample {
    enum State : u8 { ROCK, AIR, LIQUID, OPEN_AIR, OPEN_WATER }; // OPEN_*: above the terrain surface
    State state = ROCK;
    u8 underground = 0; // underground biome index (valid below the surface)
};

struct Placement {
    int structure = 0;
    int variant = 0;
    int rotation = 0;   // 90° steps around Y
    i64vec3 anchor{0};  // level-0 voxel coords
    bool dry = false;   // in the desert: nothing green grows on it (D-G43)
    u8 moss = 0;        // 0..255 moss strength on bark/stone facing north (D-G6), from the site moisture
    std::array<u8, 3> hang{}; // 0..255 share of each kind of hanging growth (D-H12, worldgen.json "hanging")
    WaterStage stage;   // floats: moves with the water (D-W51)
    float afloat = 0.0f; // m of water below it, 0 = stands on the ground
};

// Trace or small place in a cave (CavePlaces.cpp, D-H13), caves.json "places".
struct CavePattern {
    std::vector<std::string> rows; // top row first; '1'..'3' = colour, anything else = bare rock
    int width = 0;
};
struct CavePlaceKind {
    std::string name, label;
    float weight = 1.0f;
    bool mark = false, wall = false;            // way mark (second grid); stands at a wall
    vec2 depth{0.0f};                           // voxels below the surface
    float radius = 12.0f, room = 20.0f;         // level ground and headroom it needs (voxels)
    std::vector<float> biomes;                  // factor per underground biome
    bool flood = false;                         // only where water once ran through a passage (D-H37)
    struct Part {
        std::vector<int> structures;
        ivec2 count{1, 1};
        vec2 distance{0.0f};                    // from the middle (at the wall: along it)
        float chance = 1.0f;
        bool wall = false;                      // with its back to the wall
    };
    std::vector<Part> parts;
    std::vector<int> patterns;                  // picture on the wall (or floor): a few of these side by side
    std::array<MaterialId, 3> paint{AIR, AIR, AIR};
    ivec2 pictures{1, 1}, pixel{1, 1};
    vec2 height{6.0f, 12.0f};
    float pictureChance = 1.0f;
    bool onFloor = false;
    // What became of it (D-H29, CavePlaceStates.cpp): weight per state.
    enum State : u8 { LEFT, FRESH, OVERGROWN, BURIED, FLOODED, STATES };
    std::array<float, STATES> states{1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
};
struct PlaceState {
    std::string label, frozenLabel;
    std::vector<float> biomes;               // factor per underground biome
    std::vector<std::pair<int, int>> swap;   // structures replaced (fire pit -> burning fire)
    std::vector<int> frozen;                 // biomes where water is ice
    MaterialId ice = AIR, bed = AIR;         // bed = silt on the ground of the water
};
struct PlaceGrowth { // per underground biome: how it takes a place back
    std::string label;                       // empty = it does not
    std::vector<MaterialId> skin;            // on everything that lies open
    float share = 0.5f;
    MaterialId drift = AIR;                  // sand or ash blown over it
    std::vector<CaveFeature> features;       // sprout around the things
    ivec2 count{3, 7};
    std::vector<MaterialId> blocks;          // of a rock fall (default: the rock around)
    MaterialId floor = AIR;                  // ground of the rooms
    CaveFeature rubble;
};
// Trails to the wonders (D-H30), mines, catacombs and smugglers (D-H31), CaveTrails.cpp: signs along the ways that lead
// there. Lengths in voxels.
struct CaveTrails {
    enum Goal : u8 { MINE = 4, CATACOMB, SMUGGLERS, SHRINE, FORGE, GOALS }; // after the first four kinds of Wonder
    struct Sign {
        std::vector<int> structures;  // one per style of the wonder
        float weight = 1.0f;
        vec2 near{1.0f};              // factor on it: far .. close to the wonder
        float side = 0.6f;            // off the middle of the passage, in half widths
    };
    struct Look {
        CavePlaceKind kind, arrow;
        std::vector<Sign> signs;
        std::vector<std::string> styles; // names of the styles, if they have some (ore of a mine)
        float reach = 0.0f;           // way along the passages (smugglers: over the land), 0 = none
        int arms = 3;
    };
    float reach = 0.0f;               // the longest of them
    vec2 spacing{160.0f, 420.0f};     // between two signs: at the wonder .. at the far end
    std::array<Look, GOALS> looks;    // per Wonder::Kind, then per Goal
};
struct CavePlaceInfo {
    std::string kind, label;
    dvec3 position;  // on the floor
    vec3 normal;     // of the wall, 0 = none
    dvec3 wall;
    bool mark = false;
    CavePlaceKind::State state = CavePlaceKind::LEFT;
    std::string stateLabel;
};

// Cave entrance (D-G1): a tunnel/shaft from the surface down into the cave layer, carved after everything else.
// Nodes are relative to `origin` (level-0 voxels): xyz + radius (w).
struct CaveEntrance {
    enum class Type { Hillside, Sinkhole, Roots, Mine, SeaCave, Ponor, Swallet, LakeGrotto, Siphon };
    bool valid = false;
    Type type = Type::Hillside;
    dvec3 origin{0.0};
    std::vector<vec4> nodes;
    dvec3 lo{0.0}, hi{0.0}; // absolute bounding box (voxels)
    bool flatFloor = true;   // tunnels get a flat floor; shafts don't
    bool square = false;     // mine: square profile with timber frames
    u64 seed = 0;
    std::string name;
    bool hasTree = false;
    Placement tree;          // root cave: the old tree growing over the opening
    // Water entrances (D-H3, WaterCaves.cpp): basins in flow order, each a set of capsules with one water level. A
    // basin ends at its lip; the water drops from there into the next one. Coordinates relative to `origin`, whose
    // y is the surface of the stream or lake outside. Empty for dry entrances (carved from `nodes`).
    struct Basin {
        struct Capsule {
            vec3 a, b;
            float ra, rb;
        };
        std::vector<Capsule> parts;
        float level = -1e30f; // water surface, -inf = dry passage
        bool lip = false;     // ends at the vertical plane through lipPos, facing lipDir
        vec2 lipPos{0.0f}, lipDir{0.0f};
        float lipHalf = 0.0f; // half width of the falling water
    };
    std::vector<Basin> basins;
};

struct PointOfInterest {
    std::string kind; // "village", structure id, ...
    std::string name;
    dvec3 position;   // level-0 voxel coords (ground level)
};

struct FarSample; // FarField.hpp

class WorldGenerator {
public:
    // `caves` = assets/caves.json (cave parameters, entrances, cave noise, underground biomes).
    // `underwater` = assets/underwater.json (everything below the water surface, D-U1).
    WorldGenerator(const nlohmann::json& worldgen, const nlohmann::json& biomes, const nlohmann::json& caves,
                   const nlohmann::json& underwater, const MaterialRegistry& materials, const StructureLibrary& structures, float voxelSize, int levels);
    ~WorldGenerator();

    struct Result {
        std::unique_ptr<Chunk> chunk; // null if the chunk is uniform
        MaterialId uniform = AIR;
        // Wandering dunes (D-G51): how far (voxels) the dunes had moved when the chunk was made, and how far above or below
        // their surface it lies; < 0 = no dunes here, the chunk never changes.
        float sandShift = 0.0f, sandGap = -1.0f;
        WaterState water;        // it was made with (D-W51)
        bool waterMoves = false; // it shows a river or lake, or ground a flood can reach
        bool seaMoves = false;   // the same for the sea (D-W55)
        u32 storm = 0;           // version of the storm damage it shows (D-W58)
    };
    Result generate(int level, i64vec3 chunkCoord) const;

    // Wandering dunes (D-G51): the dunes of the sand seas have moved this far (m) along the prevailing wind. The ground is a
    // function of the seed and this one number; places and everything found once per cell belong to a shift of 0.
    // Thread-safe. World::sandMoved() refreshes the loaded chunks.
    void setSandShift(float meters) { sandShift_ = dunes_.enabled ? meters / voxelSize_ : 0.0f; }
    float sandShift() const { return sandShift_.load() * voxelSize_; }
    // High and low water (D-W51, WaterStage.hpp): m above the normal level of the rivers. Everything else stays a pure
    // function of seed and place. Thread-safe. World::waterMoved() refreshes the loaded chunks.
    // `mark`: how high the last flood stood; up to there silt lies on the ground until it is 0 again.
    void setWaterStage(float meters, float mark = 0.0f) {
        waterStage_ = std::clamp(meters, WaterStage::LOW, WaterStage::HIGH), waterMark_ = std::clamp(mark, 0.0f, WaterStage::HIGH);
    }
    float waterStage() const { return waterStage_.load(); }
    float waterMark() const { return waterMark_.load(); }
    // Storm surge (D-W55) and tide (D-W56): m the sea stands above its level (< 0: low tide), and how high the last one reached; refreshed by World::waterMoved().
    void setSeaRise(float meters, float mark = 0.0f) {
        seaRise_ = std::clamp(meters, WaterStage::EBB, WaterStage::SURGE), seaMark_ = std::clamp(mark, 0.0f, WaterStage::SURGE);
    }
    float seaRise() const { return seaRise_.load(); }
    float seaMark() const { return seaMark_.load(); }
    WaterState waterState() const { return {waterStage_, waterMark_, seaRise_, seaMark_}; }
    // Storm damage (D-W58, Windthrow.hpp): thread-safe; World::remake() refreshes the chunks stormChanges() names.
    std::shared_ptr<const StormDamage> storm() const {
        std::lock_guard lock(stormMutex_);
        return storm_;
    }
    void setStorm(std::shared_ptr<const StormDamage> s) {
        std::lock_guard lock(stormMutex_);
        storm_ = std::move(s);
    }
    static constexpr int STORM_LEVELS = 4; // levels that show it; further away all trees stand
    // Chunks per level that differ between two states, within `reach` voxels of each level around a place. Slow (seconds): from a job.
    std::array<std::vector<i64vec3>, STORM_LEVELS> stormChanges(const StormDamage& from, const StormDamage& to, dvec2 center, const std::array<double, STORM_LEVELS>& reach) const;
    struct StormWreck {
        dvec3 at{0.0};     // voxels, on the ground
        int structure = -1; // of the tree, or the driftwood
        const char* kind = "";
        float length = 0;  // m
        dvec3 top{0.0};    // where the far end lies
    };
    std::vector<StormWreck> stormWrecksNear(dvec3 center, double radiusVoxels) const; // tests, console
    // A tree the newest storm spared because the player was near: to fall before their eyes (D-W59). Slow (tens of ms): from a job.
    struct TreeFallAsk {
        dvec3 player{0.0};          // voxels
        vec2 view{0.0f, -1.0f};
        double near = 60.0, far = 1000.0; // voxels: so far it stays away from the player; search radius
        u64 seed = 0;
        float foliage = 1.0f;       // 0..1 leaves on deciduous trees
        size_t mostWords = 0, mostParts = 0; // room for its model; larger trees are cut coarser
        std::shared_ptr<const std::unordered_set<u64>> guards; // as StormBlow::guards
    };
    std::shared_ptr<TreeFall> nextTreeFall(const StormDamage& s, const TreeFallAsk& ask) const;
    // The trees a growing lane takes from one state to the next that are best to see fall (D-W61), at most `most`. The room of
    // `ask` is for all of them together; far ones are cut coarser from the start. Slow: for jobs.
    std::vector<std::shared_ptr<TreeFall>> laneTreeFalls(const StormDamage& from, const StormDamage& to, TreeFallAsk ask, int most) const;
    float seaNow() const { return seaLevel_ + seaRise_ / voxelSize_; } // voxels
    WaterStage waterStageAt(double x, double z) const;
    // Current of rivers and brooks (D-W52): m/s towards x/z at a place (voxels) with the water as high as it stands now. Says
    // nothing about whether water is there. Pure otherwise, thread-safe, a few microseconds.
    vec2 currentAt(double x, double z) const;
    // Water running through caves (D-H40): the passages and canyons that carry it around `p`, copies, safe to keep for a job.
    std::vector<CaveForm> caveBrooksNear(dvec3 p, double reach, double height) const;
    CaveFlow caveFlow(const CaveForm& c, double x, double z) const;      // off = 1e6: not beside this one
    vec2 caveCurrentAt(const std::vector<CaveForm>& brooks, dvec3 p) const; // of the nearest storey, fades out beside the bed (for a map)
    bool brookSpot(const CaveForm& c, float at, dvec3& p, CaveFlow& f) const; // middle of the water `at` voxels along it (canyon: from its middle)
    vec2 caveCurrentAt(dvec3 p) const;                                    // m/s in the water at p
    // 0..1: share of dunes that move at a position (0 outside sand seas and around places), a hint for the game.
    float movingSand(double x, double z) const;
    bool movesDunes() const { return dunes_.enabled; }
    float duneWindAngle() const { return dunes_.windAngle; } // radians, towards +x, +z

    struct SurfaceInfo {
        float height = 0;     // level-0 voxels
        int biome = 0;
        bool inVillage = false;
        u8 ground = 0;        // ColumnFlags of ground features (trails, old paths, mud)
        float water = 0;      // water surface (voxels): sea level or the river/lake surface, whichever is higher
        float river = 0;      // 0..1 river channel/bank influence
    };
    SurfaceInfo surfaceAt(double x, double z, bool withSpots = true) const; // withSpots false: without the small spots (D-G44), for caves

    // Water as a medium for the renderer (D-R19, underwater.json -> media): light absorbed and scattered per meter.
    struct WaterMedium {
        vec3 absorb{0.35f, 0.09f, 0.12f}, scatter{0.12f, 0.16f, 0.12f};
    };
    struct WaterColumn {
        float height = 0, water = 0; // ground and water surface (voxels); no water where water <= height
        WaterMedium medium;
    };
    // eyeY (voxels): the deep sea goes dark with the eye's depth (at most the bed's, D-U11/D-U16); without it, with the bed's.
    WaterColumn waterAt(double x, double z, double eyeY = 1e30) const;

    // Inspector query (D-G2) for debugging tools: everything the generator knows about one position.
    // Pure and thread-safe like generate(); costs a few noise samples (no chunk generation).
    struct Probe {
        double surfaceY = 0;          // m, terrain surface of the column
        double waterY = 0;            // m, water surface (sea level or the river/lake surface above it)
        std::string surfaceBiome;     // biome actually used (incl. special biomes "shore", "wetland")
        std::string climateBiome;     // biome chosen by climate and elevation alone
        float temperature = 0, humidity = 0; // 0..1
        float river = 0;              // 0..1 river channel/bank influence
        std::string waterKind;        // "", "sea", "river", "lake"
        std::string spot;             // small spot (D-G44): German label, "" = none
        std::string ground;           // "", "trail", "old path", "cobbles", "mud", "wallow"
        bool inVillage = false;
        double depth = 0;             // m below the surface at the queried height (negative above it)
        std::string undergroundBiome; // at the queried point if it is at least caves.minDepth below the surface
        std::string caveEntrance;     // name of a cave entrance whose volume contains the point, else ""
        std::string caveLayer;        // depth layer label (D-H2) below caves.minDepth
        std::string caveForm;         // placed cave form (D-H6) that contains the point, else ""
        std::string chasm;            // zone of the chasm (D-H11), else ""
        std::string ore;              // ore deposit (D-H25) that contains the point, else ""
        std::string cavePlace;        // trace or small place within a few metres (D-H13), else ""
        std::string caveRoom;         // character of the cave room (D-H5) below caves.minDepth
        SiteInfo site;                // site conditions of the column (D-G5)
        std::string rock;             // rock provinces here (D-G32), "" without the planet map
        std::string landscape;        // landscape region and its character mix (D-G23), "" without the planet map
        std::string stand;            // forest stand (D-G31), "" outside forests
    };
    Probe probe(dvec3 posVoxels) const;
    const std::string& biomeName(int index) const { return surface_[index].name; }
    int parentBiome(int index) const { return rootBiome(index); } // micro-biomes: the biome they belong to
    std::vector<PointOfInterest> pointsOfInterest(dvec3 center, double radiusVoxels) const;
    // Kinds pointsOfInterest() can return as (kind, label), for search lists (D-T7): the POI definitions of
    // worldgen.json, then village, spring, waterfall, mesa and cave.
    std::vector<std::pair<std::string, std::string>> pointOfInterestKinds() const;
    dvec3 findSpawn() const;
    // Game trails (D-G7): polylines (level-0 voxel coords, x/z) of animal trails from the land down to water that touch
    // the square around `center`. For fauna paths (drinking places) and maps. Pure, thread-safe.
    std::vector<std::vector<vec2>> gameTrailsNear(dvec3 center, double radiusVoxels) const;
    // Table mountains (D-G11) in the box (voxels): centre x/z and plateau height y. Pure, thread-safe.
    std::vector<dvec3> mesasNear(double x0, double z0, double x1, double z1) const;
    // Waterfalls (D-G13) whose lip lies within `radiusVoxels` of `center`: for rendering (moving water, spray), sound
    // (roar) and maps. Lip = top centre of the fall (voxels), drop and width in voxels, dir = flow direction (x/z).
    struct Waterfall {
        dvec3 lip{0.0};
        float drop = 0, width = 0;
        vec2 dir{0.0f};
        bool underground = false; // in the cave of a sinking stream (D-H3)
    };
    // `halls`: also those in flooded cave halls (D-H14). Their search looks at every cell of the volume: only for small radii.
    std::vector<Waterfall> waterfallsNear(dvec3 center, double radiusVoxels, bool halls = true) const;
    // What moves in the wind (Structure::sway > 0) and what stands still in a square of size x size cells of `cell`
    // voxels from `min` (world voxels, x/z), for the renderer (D-R18). Reads the columns of level 1, builds missing
    // ones, so call it from a job. Thread-safe. Lengths in voxels.
    struct SwayingPlant {
        i64vec3 base{0};
        float height = 0, radius = 0;
        float flex = 0;  // 0: a rigid structure (house, rock) that must not be dragged along by the tree next to it
        int trunk = -1;  // height above base at which the anchor column is solid (is it still standing?), -1: unknown
    };
    struct SwayField {
        std::vector<SwayingPlant> plants;
        std::vector<float> ground; // size x size
    };
    SwayField swayField(i64vec2 min, int size, double cell) const;
    // Structure queries for the inspector and the structure browser (D-T10). Pure, thread-safe.
    // structuresAt: every placement whose model box contains the level-0 voxel, with the model voxel there (AIR =
    // inside the box but not part of the model); solid hits first.
    struct StructureHit {
        Placement placement;
        ivec3 local{0};       // model coordinates (finest mip)
        MaterialId material = AIR;
    };
    std::vector<StructureHit> structuresAt(i64vec3 voxel) const;
    // Placements anchored within `radiusVoxels` (horizontal) of `center`, from the columns of `level` (1 = trees, rocks
    // and places; 0 also has the small ground cover). Columns not in the cache are built without caching them, so a
    // wide search does not push out what the streaming needs.
    // Small spots of the biomes (D-G44): what lies at a position (German label, "" = nothing) and around it.
    struct SpotInfo {
        std::string name, label;
        dvec2 center; // voxels
        float radius; // voxels
    };
    std::string spotLabelAt(double x, double z) const;
    std::vector<SpotInfo> spotsNear(double x, double z, double radiusVoxels) const;
    std::vector<Placement> placementsNear(dvec3 center, double radiusVoxels, int level = 1) const;
    const StructureLibrary& structureLibrary() const { return structures_; }
    // Cave entrances (D-G1, D-H3) whose extent touches the square around `center`; pointers stay valid as long as the
    // generator. Pure, thread-safe.
    void caveEntrancesNear(dvec3 c, double r, std::vector<const CaveEntrance*>& out) const {
        entrancesNear(c.x - r, c.z - r, c.x + r, c.z + r, out);
    }
    // Karst springs (D-G14) within `radiusVoxels`: centre (x, water level, z), pot radius and depth (voxels). For
    // places with meaning (point 7), sounds and maps.
    struct Spring {
        dvec3 center{0.0};
        float radius = 0, depth = 0;
    };
    std::vector<Spring> springsNear(dvec3 center, double radiusVoxels) const;
    // Large lakes of the regional water map (D-G25); null without it (no planet map or hydrology.regional disabled).
    const RegionalWater* regionalWater() const { return hydro_ ? hydro_->regional() : nullptr; }
    // Broad ground heights (m) for the weather (D-W23): n x n samples from the world corner (m) with `spacing` (m).
    // The coarse base terrain of the regional water map: no hills, rivers or detail; pure, thread-safe.
    void broadHeights(float* out, dvec2 corner, int n, float spacing) const;
    // Surface heights (ground or water, m) as broadHeights, but of the finished terrain with rivers and lakes (D-W24).
    void surfaceHeights(float* out, dvec2 corner, int n, float spacing) const;
    // Terrain and surface materials for the land beyond the voxels (D-R27, FarField.cpp): n x n samples from (x0, z0), `step`
    // voxels apart. Like the finished terrain but without the fine hydrology, so any distance costs the same. Pure, thread-safe.
    void farGrid(i64 x0, i64 z0, int n, int step, FarSample* out) const;
    // Depth of the sea floor (m below the sea level, land < 0), likewise without the fine hydrology
    // and so without river mouths and blue holes (D-R33).
    void seaDepths(float* out, i64 x0, i64 z0, int n, int step) const;
    // Masonry that rises out of the sea between such a point and the next one: bit 0 in +x, bit 1 in +z (D-G56). `out` starts as 0.
    void seaWalls(u8* out, i64 x0, i64 z0, int n, int step) const;
    float voxelSize() const { return voxelSize_; }
    const Hydrology& hydrology() const { return *hydro_; }
    float seaLevelVoxels() const { return seaLevel_; }
    // Planet map (A3, D-G19): null while worldgen.json planet.enabled is false. World (0, 0) lies in the middle of the
    // start cell; world -z is north. planetPosition maps level-0 voxel coords to planet meters.
    const PlanetMap* planet() const { return planet_.get(); }
    // Landscape regions (D-G23): null without the planet map or with biomes.json "landscapes" disabled.
    const LandscapeMap* landscapes() const { return land_.get(); }
    // Rock provinces (D-G32): the map (null without planet map) and the rock at a position (-1 = none).
    const LandscapeMap* rocks() const { return rockMap_.get(); }
    int rockTypeAt(double x, double z) const;
    LandMix rockMix(double x, double z) const; // provinces blended over their wide borders
    LandMix landscapeAt(double x, double z) const; // level-0 voxel coords; n = 0 without regions
    dvec2 planetPosition(double x, double z) const {
        return {planetOrigin_.x + x * voxelSize_, planetOrigin_.y + planetNorth_ * z * voxelSize_};
    }
    dvec2 worldPosition(dvec2 p) const { // the inverse
        return {(p.x - planetOrigin_.x) / voxelSize_, (p.y - planetOrigin_.y) / (planetNorth_ * voxelSize_)};
    }
    // Great rivers (D-G47), null without them; the river at a position (nullptr-like false = none near).
    const GreatRivers* greatRivers() const { return greatRivers_.get(); }
    // Altitude (m) the climate of the weather simulation refers to (its "sea level" climate holds there): the regional
    // ground of the start area minus the old lowland base, 0 without the planet map. Until weather reads the local
    // climate (planet-klima.md C), snow line, phenology bands and cloud base are shifted by this datum.
    float climateDatum() const { return climateDatum_; }
    int seed() const { return seed_; }

    // --- Map and debug queries (pure, thread-safe) ---
    // nx*nz samples at level-0 voxel coords (x0 + i*step, z0 + j*step); x0 and z0 must be multiples of step.
    // Output index i + j*nx. Same results as the chunk generator (height incl. village flattening).
    void sampleSurfaceGrid(i64 x0, i64 z0, int nx, int nz, int step, MapSample* out) const;
    // Classifies `count` points (level-0 voxel coords) whose column has the given surface height and biome.
    // Cave noise is sampled exactly here, while chunks interpolate it, so borders can differ by a voxel or two.
    void sampleCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                     const BiomeId* surfaceBiome, CaveSample* out, const float* waterLevel = nullptr) const;
    int surfaceBiomeCount() const { return static_cast<int>(surface_.size()); }
    const SurfaceBiome& surfaceBiome(int i) const { return surface_[i]; }
    int undergroundBiomeCount() const { return static_cast<int>(underground_.size()); }
    const UndergroundBiome& undergroundBiomeInfo(int i) const { return underground_[i]; }
    const MaterialRegistry& materials() const { return mats_; }

    // Point queries for other systems (audio; later weather and fauna). Pure and thread-safe like generate().
    struct ClimateInfo {
        float temperature = 0.5f, humidity = 0.5f; // 0..1
        float river = 0.0f;                        // 0..1 river channel influence
        float height = 0.0f;                       // terrain surface, level-0 voxels (settled)
        float caveGround = 0.0f;                   // the same without the way the dunes have gone (D-G51): depth of caves
        float water = 0.0f;                        // water surface (voxels): sea level or river/lake surface
        u8 waterKind = 0;                          // 0 none/sea, 1 river, 2 lake/pond/bog pool
        int biome = 0;                             // climate biome (selectBiome)
        int surfaceBiome = 0;                      // biome used for the surface, incl. "shore"/"wetland" (D27)
    };
    ClimateInfo climateAt(double x, double z, bool withSpots = true) const;
    // Site conditions (D-G5): moisture, soil, aspect, drainage, distance to water. For vegetation rules, maps and
    // other systems (fauna, fog in hollows, sounds).
    SiteInfo siteAt(double x, double z) const;
    // Underground biome at a level-0 voxel position, -1 above the cave zone (less than caveMinDepth below the surface).
    int undergroundBiomeAt(dvec3 p) const;
    // Depth layer (index into caveLayers()) at a level-0 voxel position, -1 above the cave zone (D-H2).
    int caveLayerAt(dvec3 p) const;
    // Character of the cave room (D-H5) that owns a level-0 voxel position; `center` = the room's middle. Null above
    // the cave zone.
    const CaveRoom* caveRoomAt(dvec3 p, dvec3* center = nullptr) const;
    // Placed cave form (D-H6) whose air contains the position, null if none; all forms touching a box.
    const CaveForm* caveFormAt(dvec3 p) const;
    // The gigantic holes in the surface (D-H11).
    const Chasms& chasms() const { return chasms_; }
    void formsNear(dvec3 lo, dvec3 hi, std::vector<const CaveForm*>& out) const;
    // Lava belt (D-H9): depth of its top below the surface and its thickness (m) in a column; its cold windows in a box.
    vec2 beltAt(double x, double z) const;
    void windowsNear(dvec3 lo, dvec3 hi, std::vector<const CaveForm*>& out) const;
    // Lava falling from a cave ceiling into a lake (D-H10), for sound and rendering.
    struct LavaFall {
        dvec3 foot{0.0};             // on the lake
        float height = 0.0f, width = 0.0f, turn = 0.0f; // voxels, direction of its width; height 0 = none
        u64 seed = 0;
        MaterialId pool = AIR; // lava, or water from the ceiling of a flooded hall (D-H14)
    };
    std::vector<LavaFall> lavaFallsNear(dvec3 center, double radiusVoxels) const;
    // PlanetMap::climateClass of the surface at a position (D-H8), -1 at sea or without the planet map.
    int climateClassAt(double x, double z) const;
    // Centrepieces of the cave rooms around a position (giant column, skeleton, geode, basin ...).
    struct CaveSight {
        dvec3 pos;            // level-0 voxels: foot (or the point it hangs from)
        std::string biome;
        const CaveRoom* room;
        float size;           // voxels
        bool hangs;
    };
    void caveSightsNear(dvec3 center, double r, std::vector<CaveSight>& out) const;
    // Traces and small places in caves (D-H13).
    void cavePlacesNear(dvec3 center, double radius, std::vector<CavePlaceInfo>& out) const;
    // Trails to places near `center` (D-H30, D-H31): their signs from the far ends inwards; `normal` points the way.
    struct TrailInfo {
        std::string label;
        dvec3 goal{0.0};
        int doors = 0; // ways in that the caves could lead to
        std::vector<CavePlaceInfo> signs;
    };
    void trailsNear(dvec3 center, double radius, std::vector<TrailInfo>& out) const;
    // Wonders (D-H17): large named places under the earth; name of the one at a position, empty outside.
    void wondersNear(dvec3 center, double radius, std::vector<WonderInfo>& out) const;
    std::string wonderLabelAt(dvec3 p) const;
    std::vector<std::pair<std::string, std::string>> wonderKinds() const; // name, label; the order is that of Wonder::Kind
    // Mines behind the old adits (D-H15); label of the part of a mine at a position, empty outside.
    void minesNear(dvec3 center, double radius, std::vector<MineInfo>& out) const;
    std::string mineLabelAt(dvec3 p) const;
    // Catacombs below chapel ruins (Catacombs.cpp, D-H21).
    void catacombsNear(dvec3 center, double radius, std::vector<CatacombInfo>& out) const;
    std::string catacombLabelAt(dvec3 p) const;
    // Caves of the sea (SeaCaves.cpp, D-H23): behind blue holes, in cliffs and below the sea bed.
    void seaCavesNear(dvec3 center, double radius, std::vector<SeaCaveInfo>& out) const;
    std::string seaCaveLabelAt(dvec3 p) const;
    std::vector<std::pair<std::string, std::string>> seaCaveKinds() const; // name, label; the order is that of SeaCave::Kind, then the smugglers
    // Chambers beside the passages (CaveChambers.cpp, D-H34): treasuries, mushroom gardens, tombs of ice.
    void chambersNear(dvec3 center, dvec3 radius, std::vector<ChamberInfo>& out) const;
    // What can be heard in the chambers of a box (D-H36). Thread-safe; the first query of an area takes a while, ask in a job.
    void chamberVoicesNear(dvec3 center, dvec3 radius, std::vector<ChamberVoice>& out) const;
    std::string chamberLabelAt(dvec3 p) const;
    std::vector<std::pair<std::string, std::string>> chamberKinds() const; // name, label; the order is that of CaveChamber::type
    dvec2 chamberCell() const { return dvec2(static_cast<double>(chambers_.cell.x) * netSize_.x, static_cast<double>(chambers_.cell.y) * netSize_.y); }
    // Drowned harbour towns (SunkenTown.cpp, D-G56) whose land gate lies in the box (voxels).
    struct TownInfo {
        dvec3 position{0.0}; // voxels, on the beach before the land gate
        std::string label;
        dvec2 out{0.0};      // towards the sea
    };
    std::vector<TownInfo> sunkenTownsNear(double x0, double z0, double x1, double z1) const;
    std::string sunkenTownLabel() const { return towns_.on ? towns_.label : std::string(); }
    // Ore deposits (Ores.cpp, D-H25) in a box around a position (voxels); label of the one at a position, empty outside.
    void oresNear(dvec3 center, dvec3 radius, std::vector<OreInfo>& out) const;
    std::string oreLabelAt(dvec3 p) const;
    double oreHeight(int kind, double x, double z) const; // where to look for a kind bound to the lava belt, NaN = anywhere
    std::vector<std::pair<std::string, std::string>> oreKinds() const; // name, label; the order of OreInfo::kind
    float catacombAir(const Catacomb& c, dvec3 p, const Catacomb::Part** part = nullptr) const; // > 0 inside
    float mineAir(const Mine& m, dvec3 p, const Mine::Part** part = nullptr) const; // voxels, > 0 inside the workings
    const std::vector<CaveLayer>& caveLayers() const { return caveLayers_; }
    const std::vector<UndergroundBiome>& undergroundBiomes() const { return underground_; }
    const UndergroundBiome& undergroundBiomeDef(int index) const { return underground_[index]; }

private:
    // Relief style of the rock (D-G32, Geology.cpp), blended over the province borders. Neutral = the plain relief.
    struct RockRelief {
        float rugged = 0.0f; // added ruggedness: hard rock stands out as a low mountain range where soft land lies flat
        float height = 1.0f; // factor on the upland relief
        float hills = 1.0f;  // factor on the local hills
        float crest = 1.0f;  // factor on the share of sharp crests
        float valley = 1.0f; // factor on the width of the valley floors
        float dome = 0.0f;   // 0..1 convex slopes: rounded domes, valleys cut in between
        float wall = 0.0f;   // share of the relief that rises in one wall (plateau scarps, rock faces)
        float bench = 0.0f;  // 0..1 stepped slopes along hard layers
        float towers = 0.0f; // m, jagged towers on top of the walls
        float soilRock = 0.0f, soilSand = 0.0f, moisture = 0.0f; // shifts of the site conditions (D-G5)
        float volcanoes = 0.0f, drumlins = 0.0f, sinkholes = 0.0f, city = 0.0f;  // amount of single landforms (D-G33)
        float seaCliff = 0.0f, dunes = 0.0f, flats = 0.0f, skerries = 0.0f;     // coast (D-G34): m, 0..1, 0..1, 0..1
        float gullies = 0.0f, domes = 0.0f, pillars = 0.0f, buttes = 0.0f, gorges = 0.0f; // forms of the badlands (D-G49), 0..1
        float inselbergs = 0.0f, monoliths = 0.0f; // D-G54, 0..1
        static RockRelief zero() { return {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; }
        void add(const RockRelief& o, float w) {
            rugged += w * o.rugged, height += w * o.height, hills += w * o.hills, crest += w * o.crest, valley += w * o.valley;
            dome += w * o.dome, wall += w * o.wall, bench += w * o.bench, towers += w * o.towers;
            soilRock += w * o.soilRock, soilSand += w * o.soilSand, moisture += w * o.moisture;
            volcanoes += w * o.volcanoes, drumlins += w * o.drumlins, sinkholes += w * o.sinkholes, city += w * o.city;
            seaCliff += w * o.seaCliff, dunes += w * o.dunes, flats += w * o.flats, skerries += w * o.skerries;
            inselbergs += w * o.inselbergs, monoliths += w * o.monoliths;
            gullies += w * o.gullies, domes += w * o.domes, pillars += w * o.pillars, buttes += w * o.buttes, gorges += w * o.gorges;
        }
    };
    struct Raw {
        float cont, hills, mmask, mount, river, temp, humid, detail, strata;
        float planet = 0.0f; // planet map elevation (voxels, A3), 0 without the map
        // Climate of the planet map (A3b, D-G20): annual mean at sea level (deg C), half the annual range. temp/humid
        // above then hold the climate mapped onto the noise axes (applyClimate).
        float tSea = 0.0f, tAmp = 0.0f, precip = 0.0f;
        LandMix land;              // landscape types here (D-G23), n = 0 without regions
        double x = 0.0, z = 0.0;   // position (level-0 voxels), for the landscape's biome swaps
        float massif = 0.0f, ridge = 0.0f, upland = 0.0f; // relief noise (D-G24), 0 without the planet map
        float coast = -1e6f;                              // km to the coast, > 0 at sea (D-G34)
        float fjord = 0.0f, isles = 0.0f;                 // 0..1 fjord coast, archipelago waters (D-G38)
        RockRelief rock;                                  // relief style of the rock (D-G32)
    };
    struct PlanetSample {
        float elevation = 0.0f; // voxels
        float tSea = 0.0f, tAmp = 0.0f, precip = 0.0f;
        LandMix land;           // exact per sample, not interpolated
        double x = 0.0, z = 0.0; // position (level-0 voxels)
        float massif = 0.0f, ridge = 0.0f, upland = 0.0f; // relief noise (D-G24), exact per sample
        float coast = -1e6f, fjord = 0.0f, isles = 0.0f;
        RockRelief rock;
    };
    struct Composed {
        float height;    // voxels, final
        float rawHeight; // voxels, before settlement flattening
        int biome;
        float river;     // 0..1 river influence
        float strata;
        float water = -1e30f; // river/lake surface (voxels) at this column, -inf if none (sea is separate)
        WaterStage stage;     // D-W51
        float lift = 0.0f;    // voxels a table mountain raises this column (D-G11): biomes see the height without it
        float regional = 0.0f; // part of lift from the planet map's regional rise (D-G19); height windows of places
                               // (pointsOfInterest min/maxHeight) are measured above it
        float fallTop = -1e30f, fallDist = 1e9f, foam = 0.0f; // waterfall curtain and pool foam (D-G13)
        float spring = 0.0f;                                  // karst spring pot and rim (D-G14)
        float crag = 0.0f;    // voxels: height of a rock tower, < 0 depth of a sinkhole (D-G33)
        float greatPlain = 0.0f, brine = 0.0f; // great rivers (D-G47): on the flood plain; salt water
        u8 waterKind = 0;     // 0 none/sea, 1 river, 2 lake/pond/bog pool
        // Hydrology context for site conditions (D-G5)
        float flow = 0.0f, wet = 0.0f, waterDist = 1e9f, scree = 0.0f; // waterDist in voxels
        float position = 0.0f; // 1 crest .. -1 foot (D-G50)
        u8 face = 0;           // RockFace of an inselberg (D-G54)
        vec2 gradient{0.0f};
        bool dunes = false;      // in a sand sea, and
        float sandMoved = 0.0f;  // voxels the wandering dunes stand higher here than where they began (D-G51)
        float still = 0.0f;      // rawHeight with the dunes where they began, to the last bit (only with `dunes`)
    };
    struct House {
        dvec2 pos;
        dvec2 door;
        int rotation;
        int variant;
    };
    struct Village {
        bool valid = false;
        dvec2 center{0};
        float baseHeight = 0; // voxels
        float radius = 0;     // voxels
        u64 seed = 0;
        std::vector<House> houses;
        std::vector<std::pair<dvec2, dvec2>> paths;
        std::vector<std::pair<dvec2, int>> lamps; // position, rotation
        std::string name;
    };
    // Levelled ground under a built place (D-G15): terrain inside `radius` is pulled to `height`, blended out over
    // `blend`; grass grows with factor `grass` on it.
    struct Pad {
        dvec2 center{0.0};
        float height = 0, radius = 0, blend = 0, grass = 1.0f;
        float relief = 0;     // voxels: small mounds on it
        bool natural = false; // uneven outline, slopes instead of a step (D-G36)
        bool level = true;    // false: only the drift, the ground stays as it is
        float drift = 0;      // voxels: sand blown up against the place, highest in its lee (D-G43)
    };
    // Point of interest: a single landmark (tower, rock arch) or a field of several members (erratics, rock needles,
    // D-G10). Every member reserves its own circle, so a field does not clear the forest it lies in.
    struct Poi {
        bool valid = false;
        int type = 0; // index into poiDefs_
        dvec3 center{0.0};                  // voxels, ground at the center of the field
        std::vector<Placement> members;
        std::vector<float> reserveRadius;   // voxels, per member
        float extent = 0;                   // voxels: max distance of a member's reserve circle from the center
        std::vector<Pad> pads;              // levelled ground under built places (D-G15), see PoiDef::pad
        // Embedding into the surroundings (D-G36): stones and rubble around the place, the track that leads there.
        std::vector<Placement> apron;
        std::vector<std::pair<dvec2, dvec2>> paths;
    };
    struct PoiDef {
        std::string kind;               // name for queries (pointsOfInterest), defaults to the first structure id
        std::string label;              // display name (map, tp), defaults to kind
        std::vector<int> structures;    // chosen per member (repeat an id to weight it)
        double cellSize; // voxels
        float chance;
        std::vector<int> biomes;
        float sandPad = 0;      // voxels: radius of the sand drift at a place without a pad (D-G43)
        std::vector<int> notIn; // never here, although a kindred biome is listed (D-G42)
        std::vector<int> rocks;     // only on these rocks (D-G33), empty = everywhere
        bool needsRock = false;
        float minHeight, maxHeight; // voxels
        float reserve;              // voxels
        int maxLevel;
        ivec2 count{1, 1};          // members of a field
        float spread = 0;           // voxels: radius of a field
        int groups = 1;             // clusters inside a field (0 = count / 6 + 1)
        vec2 slope{-1.0f, 1e9f};    // allowed coarse slope (rise per distance) at the center
        SiteRule site;              // chance factor from the site at the center (D-G5)
        bool footprint = false;     // anchor at the lowest ground under the structure (large models on slopes)
        // Built places (D-G15): levelled pad under the model (voxels; 0 = none), its soft rim and grass on it.
        float pad = 0, padBlend = 0, padGrass = 1.0f;
        int face = 0;               // model front (-Z) faces: 0 random, 1 downhill, 2 open land, 3 what `seek` found
        // Places that look for their spot (D-G35): from the random point in the cell to the highest ground, to the bank
        // of a stream, to the edge of a track or to the gentlest dry ground (`seekGap` = its radius) within `seekRadius`; no such spot = no place.
        enum class Seek { None, Summit, Stream, Track, Flat, Wall } seek = Seek::None;
        double seekRadius = 0;      // voxels
        float seekGap = 0;          // voxels between the anchor and the bank / track
        float aligned = 0;          // wall: only where it runs along an axis (cosine of the angle)
        vec2 joint{0.0f};           // wall: half size of the model (voxels, across and along its front), the wall ends there (D-G55)
        u64 salt = 0;               // seed of the type; places added in the middle of the list bring their own, the others keep theirs
        float prominence = 0;       // summit: voxels above the mean ground at `seekRadius`
        vec2 elevation{-1e9f, 1e9f}; // voxels above the sea at the anchor (high pastures)
        bool planetOnly = false;    // only in the planet world (the old world keeps its places)
        double apart = 0;           // voxels between this place and the outer edge of places of the types before it
        // Embedding (D-G36), planet world only. Vegetation keeps `clear` voxels (canopy, understory, floor) from the solid
        // parts of the model instead of from its bounding circle; `apron` pieces lie around it.
        vec3 clear{0.0f};
        float relief = 0;           // voxels: small mounds on the pad
        double path = 0;            // voxels: a track leads from the front to the next track within this distance
        struct Apron {
            int structure = -1;
            ivec2 count{0, 0};
            vec2 distance{0.0f};    // voxels from the solid parts of the model
        };
        std::vector<Apron> apron;
        bool lane = false;          // members stand on both sides of a lane (deserted village)
        double laneSpacing = 0, laneSetback = 0; // voxels
        int centerpiece = -1;       // structure in the middle of the lane or field
        double reach = 0;           // voxels: farthest effect from the random point in the cell
        int shrine = 0;             // 1 portal shrine, 2 find spot of a portal stone (D-G39): planned, not random
        struct Span {               // rows of bays across a valley or a river (D-G40, LargeRuins.cpp); voxels
            bool on = false, bridge = false;
            double bay = 0;                       // from pier to pier
            ivec2 bays{0};                        // aqueduct: fewest and most piers
            dvec2 height{0.0}, width{0.0};        // aqueduct: deck above the stream; bridge: width of the water
            std::vector<int> bays_, stumps;       // structures by reach of the pier, whole and fallen
            std::vector<double> heights;
            int ramp = -1, rubble = -1;
            double drop = 0;                      // of one ramp
        } span;
        int turned = -1;            // fixed rotation (find spots look towards the shrine they lead to)
    };
    // Portal shrines on land (D-G39, PortalShrines.cpp).
    struct ShrineStyle {
        std::string name;
        vec2 temperature{0.0f}, precipitation{0.0f}, elevation{0.0f}; // deg C, mm, m
        std::array<int, 3> gates{};  // structures with 1-3 sockets
        int stonePlace = -1;         // find spot of the stone that leads here
        float floor = 0.6f, exit = 5.0f; // m: top of the platform above the ground, arriving travellers in front of the gate
        std::vector<std::string> names;
    };
    struct ShrineSitePlan {
        bool valid = false, primal = false;
        u64 id = 0;
        dvec2 at{0.0}, stoneAt{-1.0}; // voxels from the corner of the cell
        int style = 0, sockets = 1;
        int link = -1, stoneFor = -1; // cells: fixed partner, shrine whose stone lies near here
        std::string name;
    };
    struct ShrinePlan {
        std::shared_ptr<const nlohmann::json> config;
        int cells = 0;     // per axis of the torus
        double cell = 0.0; // voxels
        std::vector<ShrineStyle> styles;
        std::vector<ShrineSitePlan> sites; // cells * cells, empty without the planet map
        std::unordered_map<std::string, int> byName;
        int gatePoi = -1, stonePoi = -1; // types in poiDefs_
    };
    struct VegLayer {
        std::string name;
        double cellSize;  // voxels
        double maxRadius; // voxels
        int maxLevel;
        float clusterScale = 0.0f, clump = 0.0f; // defaults for the layer's vegetation (D-G4)
        int role = 0;                            // 1 = canopy (thinned in clearings), 2 = understory (edges)
        bool standsOnly = false;                 // used by forest stands alone (D-G31)
        double keepClear = 0.0;                  // voxels: no trees of the other canopy layers this near (giants)
        float maxDensity = 1.0f;                 // most any site outside the wanted stands can reach (cheap test)
    };
    // Border wall (D-G41, BorderWall.cpp).
    struct WallDef {
        bool on = false;
        double scale = 1.0, offset = 0.0, steepest = 1.0; // voxels; field = noise(p / scale) - offset, wall at 0
        dvec2 through{0.0};
        float half = 0, height = 0, ditch = 0, maxElevation = 0; // voxels
        float share = 0.4f, minTemperature = -99.0f;
        int rubble = -1;
        int firstPlace = 1 << 30; // first POI type that stands on the wall
    };
    struct WallLine {
        bool near = false;
        double value = 0.0;
        dvec2 gradient{0.0}; // per voxel; distance = value / |gradient|, > 0 on the outer side
    };
    struct WallSegment {
        dvec2 center{0.0};
        float ground = 0, height = 0, ditch = 0; // voxels; height 0 = nothing left
        u8 rock = 255;
    };
    struct TownColumn;
    struct StormColumn;
    struct WallColumn {
        float top[CHUNK_SIZE * CHUNK_SIZE], along[CHUNK_SIZE * CHUNK_SIZE], across[CHUNK_SIZE * CHUNK_SIZE];
        u8 rock[CHUNK_SIZE * CHUNK_SIZE];
    };
    struct Column {
        float height[CHUNK_SIZE * CHUNK_SIZE];
        float slope[CHUNK_SIZE * CHUNK_SIZE];
        float strata[CHUNK_SIZE * CHUNK_SIZE]; // noise; with rock provinces the vertical offset of the layers (voxels)
        u8 rock[CHUNK_SIZE * CHUNK_SIZE];      // rock type (D-G32), 255 = the biome's own strata
        BiomeId biome[CHUNK_SIZE * CHUNK_SIZE];
        u8 flags[CHUNK_SIZE * CHUNK_SIZE];
        float water[CHUNK_SIZE * CHUNK_SIZE]; // water surface (voxels), at least sea level
        u8 waterKind[CHUNK_SIZE * CHUNK_SIZE];
        u8 extra[CHUNK_SIZE * CHUNK_SIZE];       // ColumnExtra bits | ground patch index + 1 in the upper nibble
        u8 grassFactor[CHUNK_SIZE * CHUNK_SIZE]; // grass density factor * 100 (patches, canopy, verges)
        u8 moisture[CHUNK_SIZE * CHUNK_SIZE];    // site moisture * 255 (D-G5)
        u8 soil[CHUNK_SIZE * CHUNK_SIZE];        // Soil (D-G5)
        // Water stage (D-W51): null where no river or lake is near. `stageLow` .. `stageHigh`: heights (voxels) it can change.
        std::unique_ptr<std::array<WaterStage, CHUNK_SIZE * CHUNK_SIZE>> stage;
        float stageLow = 1e30f, stageHigh = -1e30f;
        // The sea (D-W55): all of it open sea (`stage` can be null), or some of `stage` is ground a storm surge can reach.
        bool openSea = false, surge = false;
        float curtain[CHUNK_SIZE * CHUNK_SIZE];  // waterfall curtain up to this height (voxels), -inf if none (D-G13)
        u8 foam[CHUNK_SIZE * CHUNK_SIZE];        // foam on the plunge pool * 255 (D-G13)
        u8 spring[CHUNK_SIZE * CHUNK_SIZE];      // karst spring pot and rim * 255 (D-G14)
        float minHeight, maxHeight, maxWater;
        float growth = 0.0f; // tallest thicket here (D-G58)
        MaterialId spotMat[CHUNK_SIZE * CHUNK_SIZE]; // ground of a small spot (D-G44), AIR = the biome's
        u16 spot[CHUNK_SIZE * CHUNK_SIZE];        // kind of the spot + 1, 0 = none
        std::vector<Placement> placements;
        std::vector<const CaveEntrance*> entrances;
        mutable std::mutex stormMutex;
        mutable std::shared_ptr<const StormColumn> storm; // what the storms left here, worked out when asked for (D-W58)
        std::unique_ptr<WallColumn> wall;        // border wall in this column (D-G41)
        std::unique_ptr<TownColumn> town;        // drowned town (D-G56)
        bool dunes = false;                      // sand that wanders (D-G51) ...
        float sandShift = 0.0f;                  // ... as far (voxels) as when the column was built
        std::vector<float> still;                // with `dunes`: the ground where they began. The caves know only that
        float caveGround(int ci) const { return still.empty() ? height[ci] : still[ci]; }
    };
    enum ColumnFlags : u8 {
        COL_PATH = 1, COL_RIVERBED = 2,
        COL_TRAIL = 4,    // footpath: worn earth, sparse grass at the edge
        COL_BARE = 8,     // no grass at all (path center, cobbles, wet mud)
        COL_OLDPATH = 16, // overgrown old path (earth, partly grass)
        COL_COBBLE = 32,  // cobblestone remnant of an old path
        COL_MUD = 64,     // muddy ground / boar wallow (lowered)
        COL_WET = 128,    // wet mud in the middle of a wallow
    };
    enum ColumnExtra : u8 {
        EXT_VERGE = 1,  // path verge: taller grass and more flowers
        EXT_RUT = 2,    // cart rut of an old path
        EXT_STONES = 4, // loose stones on a path
        EXT_STRIP = 8,  // grassy middle strip between two ruts
    };
    struct Ground {
        u8 flags = 0;
        u8 extra = 0;
        float lower = 0.0f;  // voxels the ground sinks (wallows, worn paths, ruts)
        float puddle = 0.0f; // voxels of standing water in a rut or worn spot (0 = none)
    };
    // trailDist/oldPathDist: approximate distance (voxels) to the path's center line (|noise| / |gradient|).
    Ground groundAt(const SurfaceBiome& b, float trailDist, float oldPathDist, float mud, float mask, double x, double z,
                    float slope, bool withGameTrails = true, float coarseSlope = 0.0f) const;
    float isoDistance(const NoiseField& n, double x, double z) const;
    bool onGroundFeature(double x, double z, int biome, float coarseSlope = 0.0f) const; // for placements

    Raw sampleRaw(double x, double z, bool withLand = true) const; // withLand false: terrain only (D-G23)
    float planetHeight(double x, double z) const; // planet map elevation (voxels), 0 without the map
    PlanetSample planetSample(double x, double z, bool withLand = true) const;
    void planetGrid(PlanetSample* out, i64 x0, i64 z0, int nx, int nz, int step, bool withLand = true) const; // like NoiseField::grid2D
    // Planet elevation and climate into a raw sample: temp/humid (noise, -1..1) become the local climate mapped onto
    // the same axes plus a share of the noise as local variation (D-G20).
    void applyPlanet(Raw& r, const PlanetSample& p) const;
    // Biome above the tree line or the snow line of the local climate (D-G20); hReal = real height (voxels).
    int climateBiome(int biome, const Raw& r, float hReal, float jitter) const;
    int landSwap(int biome, const Raw& r) const; // biome swap of the landscape type (D-G23)
    // Climate zones (D-G42, ClimateZones.cpp): the biome that takes the place of `biome` in the climate here.
    void loadClimateZones(const nlohmann::json& zones, const std::function<int(const std::string&)>& biomeIndex);
    int zoneSwap(int biome, const Raw& r, float hReal, float jitter) const;
    // Height the biome windows see (D-G19): the regional rise of the planet map is taken off (so "mountains" means
    // high above the surrounding land, not high above the sea), but never below the height above sea level in the
    // lowland band (old base height, so no inland beaches in hollows).
    float biomeLift(const Raw& r, float h) const;
    float seenHeight(float h, float lift) const; // height the biome windows see at final height h
    Composed compose(const Raw& r, double x, double z, bool applySettlements) const;
    float baseHeight(const Raw& r, float& mountainMask) const; // noise terrain without rivers (voxels)
    // Upland relief on the planet map (D-G24): valleys and ridges 3-10 km apart, from gentle swells in the plains to
    // 1800 m in high ranges (voxels, mean about 0). 0 without the planet map.
    float massifHeight(const Raw& r) const;
    float benches(const Raw& r, float h) const; // stepped slopes along hard layers (D-G32)
    std::function<void(float* out, float* datum, float* rain, i64 x0, i64 z0, int n, int step)> coarseBase_;
    // Ruggedness 0..1 of the upland relief from planet elevation (m) and upland noise.
    float ruggedness(float elevation, float upland) const;
    // Water style of rugged country (D-G27, hydrology.alpine): factors on top of the landscape's style.
    WaterStyle alpineWater_;
    vec2 alpineRugged_{0.35f, 0.65f};
    bool alpineOn_ = false;
    struct ReliefParams {
        bool enabled = false;
        vec2 amplitude{25.0f, 1800.0f}; // m at ruggedness 0 and 1
        float power = 1.7f;              // amplitude = lo + (hi - lo) * ruggedness^power
        vec2 ruggedElevation{150.0f, 2600.0f}; // m of planet elevation from flat to fully rugged
        float elevationWeight = 0.85f, upland = 0.45f; // ruggedness from elevation and from upland zones
        vec2 uplandRange{-0.1f, 0.5f};   // upland noise range from none to full
        vec2 valleyFloor{0.04f, 0.08f};  // flat valley floor (share of the noise range) at ruggedness 0 and 1
        vec2 ridgeShare{0.0f, 0.55f};    // sharp crests on the upper slopes
        float noiseRange = 0.6f;         // |massif noise| at which the crest is reached
        float mean = 0.4f;               // subtracted shape mean (the planet elevation stays the average height)
        vec2 coastFade{20.0f, 250.0f};   // m: no relief at the coast, full from here
        float oldMountains = 0.2f;       // factor on the old local mountain noise on the planet map
        // Glacial troughs (D-G27): stretches of the valley floors in rugged country are overdeepened into lake basins.
        float troughDepth = 0.0f;          // m
        float troughScale = 3500.0f;       // m, length of the basins and of the sills between them
        float troughShare = 0.0f;          // noise threshold (higher = fewer basins)
        float troughWidth = 1.6f;          // half width of the basin as multiple of the valley floor
        vec2 troughRugged{0.35f, 0.65f};   // ruggedness from none to full depth
    };
    ReliefParams relief_;
    // Village flattening and built-place pads (D-G15). settleVillages ignores pads (used while building POIs).
    float settle(float h, double x, double z, bool* onPath, bool* inVillage) const;
    float settleVillages(float h, double x, double z, bool* onPath, bool* inVillage) const;
    void padsNear(double x0, double z0, double x1, double z1, std::vector<Pad>& out) const;
    float padShare(double x, double z, const std::vector<Pad>& pads) const;
    float applyPads(float h, double x, double z, const std::vector<Pad>& pads, float* grass = nullptr) const;
    // Tracks to the places (D-G36): segments near a box, distance (voxels) to the nearest one.
    using Segments = std::vector<std::pair<dvec2, dvec2>>;
    void poiPathsNear(double x0, double z0, double x1, double z1, Segments& out) const;
    float poiPathDistance(const Segments& paths, double x, double z) const;
    // Ground plan of a model (D-G36): distance to the nearest solid column (cells of FOOT_CELL m, up to 255).
    struct Footprint {
        ivec2 size{0}, anchor{0}; // cells
        std::vector<u8> dist;
    };
    void buildFootprints();
    float footprintDistance(const Placement& p, double x, double z) const; // voxels
    void surroundPoi(Poi& p, const PoiDef& d, i64 cellX, i64 cellZ, Rng& rng) const;
    void layLane(Poi& p, const PoiDef& d, const Composed& c, Rng& rng) const;
    // Random point of a cell and its roll, without looking at the terrain (D-G35): lets callers skip far cells cheaply.
    dvec2 poiStart(int type, i64 cellX, i64 cellZ, Rng& rng, float& roll) const;
    bool poiReaches(int type, i64 cellX, i64 cellZ, double x0, double z0, double x1, double z1) const;
    bool seekPoi(const PoiDef& d, i64 cellX, i64 cellZ, double& x, double& z, dvec2& towards) const;
    Poi buildPoiAt(const PoiDef& d, int type, i64 cellX, i64 cellZ, dvec2 start, float roll, Rng& rng) const;
    void laySpan(Poi& p, const PoiDef& d, dvec2 start, dvec2 towards, Rng& rng) const; // LargeRuins.cpp
    void loadBorderWall(const nlohmann::json& j); // BorderWall.cpp
    double wallField(dvec2 p) const;
    // Drowned harbour towns (D-G56, SunkenTown.cpp). Lengths in m, local frame: u along the shore, v out to sea.
    struct TownDef {
        bool on = false;
        std::string label = "Versunkene Stadt";
        double cell = 360000.0; // voxels
        float chance = 0.8f, wall = 7.5f, minTemperature = 2.0f;
        vec2 halfWidth{95.0f, 150.0f}, reach{150.0f, 240.0f}, depth{1.8f, 9.5f};
        MaterialId coat = AIR, mussel = AIR, red = AIR, moss = AIR, cobble = AIR, timber = AIR;
        std::vector<MaterialId> corals;
        int chest = -1, wreck = -1, cargo = -1;
    } towns_;
    enum class TownPart : u8 { None, Street, Floor, Rubble, Mole, Room, House, Wall, Gate, Tower, Church, Belfry };
    struct SunkenTown {
        static constexpr int BED = 40, BED0 = -60; // every 10 m, from 60 m inland
        bool valid = false;
        dvec2 origin{0.0}, out{0.0, 1.0}, along{1.0, 0.0}; // shoreline (voxels), unit vectors
        float a = 0, b = 0, cv = 0;                        // half axes of the ring, its middle
        float warm = 0;                                    // 0..1 warm sea: corals
        u8 rock = 255;
        u64 seed = 0;
        float bed[BED] = {};       // m above the sea
        std::vector<float> towers; // angles
        float bedAt(float v) const;
        bool reaches(vec2 p) const;
        float ring(vec2 p, float& angle) const;
    };
    struct TownCell {
        TownPart part = TownPart::None;
        float top = 0;               // m above its ground
        float along = 0, across = 0; // m, for courses and openings
        float turn = 0;              // angle in a tower
        u32 id = 0;
        float base = 0, above = 0;   // voxels, set per column
    };
    struct TownColumn {
        const SunkenTown* town = nullptr;
        float top = -1e30f;
        TownCell cells[CHUNK_SIZE * CHUNK_SIZE];
    };
    void loadSunkenTowns(const nlohmann::json& def);
    float townGround(dvec2 p) const; // m above the sea, before the fine hydrology
    const SunkenTown& sunkenTown(i64 cx, i64 cz) const;
    const SunkenTown* townNear(double x0, double z0, double x1, double z1) const;
    TownCell townPlan(const SunkenTown& t, vec2 p, float grow) const;
    std::unique_ptr<TownColumn> townColumn(int level, i64 x0, i64 z0, const float* height) const;
    void drawTown(MaterialId* ws, const TownColumn& w, const Column& col, int level, i64vec3 origin) const;
    void townFinds(std::vector<Placement>& out, i64 x0, i64 z0, i64 extent) const;
    bool townBlocks(int role, dvec2 p) const;
    void shelterTown(float* depths, i64 x0, i64 z0, int n, int step) const;
    mutable std::mutex townMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<const SunkenTown>> townCells_;
    WallLine wallLine(dvec2 p, double reach) const;
    struct WallJoint { // where a tower, gate or fort takes over from the wall
        dvec2 center{0.0};
        double radius = 0.0;
        dvec2 half{0.0}; // of a rectangle instead (forts, D-G55)
        bool covers(dvec2 p, double grow) const {
            const dvec2 d = glm::abs(p - center);
            return half.x > 0.0 ? d.x < half.x + grow && d.y < half.y + grow : glm::length(d) < radius + grow;
        }
    };
    WallJoint wallJoint(const PoiDef& d, const Poi& p) const;
    float wallStretch(dvec2 p) const;
    bool wallNearBox(double x0, double z0, double x1, double z1) const; // towers and gates can matter here
    const WallSegment& wallSegment(bool alongX, i64 index, double across) const;
    const WallSegment& wallSegmentAt(dvec2 p, const WallLine& l, dvec2* foot = nullptr) const;
    float wallDitch(dvec2 p) const;
    float ditchDepth(dvec2 p, const WallLine& l) const;
    std::unique_ptr<WallColumn> wallColumn(int level, i64 x0, i64 z0, const float* height) const;
    void drawBorderWall(MaterialId* ws, const WallColumn& w, const Column& col, int level, i64vec3 origin) const;
    void wallRubble(std::vector<Placement>& out, i64 x0, i64 z0, i64 extent) const;
    bool wallBlocks(int role, dvec2 p) const;
    bool seekFort(const PoiDef& d, dvec2 lo, dvec2 hi, double& x, double& z, dvec2& towards) const; // D-G55
    bool seekWall(double& x, double& z, dvec2& towards, double radius, float aligned) const;
    float planetTemperature(dvec2 planetMeters) const;
    void loadPortalShrines(const nlohmann::json& j);
    void planPortalShrines();
    const ShrineSitePlan& shrineSitePlan(i64 cx, i64 cz) const;
    bool shrineStart(const PoiDef& d, i64 cx, i64 cz, dvec2& at) const;
    Poi buildShrinePoi(const PoiDef& def, int type, i64 cx, i64 cz) const;
    static double shrineReach(); // m
    int faceRotation(int face, double x, double z, vec2 gradient) const;
    struct FarLook { // a biome from kilometres away (FarField.cpp)
        MaterialId leaves = AIR;
        float cover = 0.0f, height = 0.0f; // share of the ground under trees, their height (m)
    };
    std::vector<FarLook> farLooks() const;
    int selectBiome(float heightVox, float temp, float humid, float jitter) const;
    SiteInfo site(const Raw& r, const Composed& c, double x, double z) const;
    // Forest edge (D-G8): 0..1, 1 at the climate border between a canopy biome and an open one.
    float edgeAt(const Raw& r, int biome, double x, double z, float heightVox) const;
    float edgeReach_ = 18.0f; // m
    std::shared_ptr<const Column> column(int level, i64 cx, i64 cz) const;
    std::shared_ptr<Column> buildColumn(int level, i64 cx, i64 cz) const;
    void collectPlacements(Column& col, int level, i64 x0, i64 z0, i64 extent) const;
    // Plant of one cell of a vegetation layer (D-G59), structure < 0 = none.
    struct PlantCell {
        double x = 0.0, z = 0.0;
        int structure = -1, variant = 0, rotation = 0;
        float ground = 0.0f, waterTop = 0.0f; // voxels
        SiteInfo site;
        WaterStage stage;
        float afloat = 0.0f;
        bool dry = false, sandy = false; // sandy: stands in a sand sea, moves with the dunes (D-G51)
        u8 moss = 0;
        std::array<u8, 3> hang{};
    };
    struct PlantSlot {
        i64 cx = 0, cz = 0;
        int layer = -1;
        float shift = 0.0f; // dunes when it was worked out
        PlantCell cell;
    };
    static constexpr size_t PLANT_CELLS = 1 << 16;
    // Everything that grows in a box, after what is built nearby has had its say: sink(placement, cell, structure).
    // `role` >= 0: only layers of this role, and only what is rooted in the box.
    template <class Sink>
    void collectPlants(const std::vector<const CaveEntrance*>& entrances, int level, i64 x0, i64 z0, i64 extent, int role, Sink&& sink) const;
    PlantCell growPlant(int layer, i64 cx, i64 cz) const;
    PlantCell plantCell(int layer, i64 cx, i64 cz) const;

    // ---- Small spots (D-G44, Spots.cpp, biomes.json "spots")
    static constexpr MaterialId SPOT_ROCK = 0xFFFF; // ground "@rock": bare rock of the province
    struct SpotKind {
        std::string name, label;
        int cell = 0;                    // grid: 0 small, 1 medium, 2 large cells
        float chance = 0.0f;             // per cell of its grid
        float groups = 0.0f;             // voxels: size of the districts where it is common or missing
        u64 seed = 0;
        vec2 radius{0.0f}, stretch{1.0f}; // voxels; long axis / short axis
        float skew = 1.0f;               // > 1: mostly small ones, few large ones
        float slope = 1.0f;              // steepest ground
        vec2 rise{0.0f}, water{0.0f};    // voxels: mound (< 0 hollow); depth of a pool
        MaterialId bed = AIR;            // of the pool, else as in small lakes
        SiteRule site;
        bool nearWater = false, shaped = false;
        bool flora = true;               // the aquatic flora of small lakes grows in its pool
        float grass = 1.0f, grassHeight = 1.0f, flowerDensity = 0.0f; // factors on the biome's grass
        std::vector<MaterialId> flowers;
        vec3 keep{1.0f};                 // share of the biome's own plants that stays, by layer role (floor, canopy, understory)
        struct Ground {
            MaterialId material = AIR;
            float threshold = -1.0f, scale = 10.0f;
            bool all = true;
            vec2 range{0.0f, 1.0f};      // 0 middle .. 1 rim
        };
        std::vector<Ground> ground;
        struct Plant {
            int layer = -1, structure = 0;
            float density = 0.0f;
            vec2 range{0.0f, 1.0f};
        };
        std::vector<Plant> plants;
        u32 layers = 0;                  // vegetation layers with own plants
        struct Piece {
            std::vector<int> structures;
            float chance = 1.0f;
            ivec2 count{1, 1};
            vec2 distance{0.0f};         // in radii from the middle
            float clear = 0.0f;          // voxels around it without plants
            int maxLevel = 1;
        };
        std::vector<Piece> pieces;
        std::vector<u8> biomes;          // allowed, by surface biome
    };
    struct SpotGrid {
        double size = 140.0;             // voxels
        float cover = 0.7f;              // share of the cells that may hold a spot
        float density = 1.0f;            // factor on the chances of its kinds
        double pieceReach = 0.0;
        std::vector<std::vector<int>> kinds; // by surface biome
    };
    struct SpotCell {
        int kind = -1;
        dvec2 center{0.0};
        vec2 along{1.0f, 0.0f};
        float radius = 0.0f, squeeze = 1.0f, rise = 0.0f, level = 0.0f, depth = 0.0f;
        u64 hash = 0;
    };
    struct SpotHit {
        int kind = -1;
        float t = 1.0f; // 0 middle .. 1 rim
        u64 hash = 0;
        float distance = 0.0f; // voxels to the middle
    };
    void loadSpots(const nlohmann::json& j, const std::function<int(const std::string&)>& biomeIndex);
    const SpotCell& spotCell(int size, i64 cx, i64 cz) const; // valid until the next call
    SpotCell makeSpot(int size, i64 cx, i64 cz) const;
    // The spot at a position; shapes the ground and may add a pool. compose() itself knows no spots: places and caves are
    // set into the land without them.
    SpotHit applySpots(Composed& c, double x, double z, int level) const;
    MaterialId spotGround(const SpotHit& hit, double x, double z, bool wet) const; // AIR = as around
    float spotClear(const SpotHit& hit) const;
    bool spotsUse(int layer, double x, double z) const; // may a spot here fill this vegetation layer?
    void collectSpotPieces(Column& col, int level, i64 x0, i64 z0, i64 extent) const;
    float settledGround(float ground, const Structure& s, double x, double z, bool* sandy = nullptr) const; // sandy: set in a sand sea
    std::vector<SpotKind> spotKinds_;
    std::array<SpotGrid, 3> spotCells_;
    u64 spotGeneration_ = 0;
    float spotFlowers_ = 1.0f; // factor on the flowers strewn evenly over a biome, so that the islands stand out
    const Village& village(i64 cellX, i64 cellZ) const;
    Village buildVillage(i64 cellX, i64 cellZ) const;
    void villagesNear(double x0, double z0, double x1, double z1, std::vector<const Village*>& out) const;
    const Poi& poi(int type, i64 cellX, i64 cellZ) const;
    Poi buildPoi(int type, i64 cellX, i64 cellZ) const;
    bool reserved(double x, double z) const;
    void reservedCircles(double x0, double z0, double x1, double z1, std::vector<dvec3>& out, int types = 1 << 30) const;
    struct Reserve {
        dvec3 circle{0.0}; // x, z, radius
        const Placement* model = nullptr; // set: keep `clear` from its ground plan, not from the whole circle
        vec3 clear{0.0f};
    };
    void reservesNear(double x0, double z0, double x1, double z1, std::vector<Reserve>& out) const;
    bool blockedByPlace(const std::vector<Reserve>& reserves, int role, double x, double z) const;
    // Below the water surface (Underwater.cpp, D-U1..D-U4): bed shape and materials, lake characters, aquatic flora.
    void loadWaterMedia(const nlohmann::json& uw);
    void loadUnderwater(const nlohmann::json& underwater);
    // Bed shape below the top `keepTop` of the water column (D-U2): shelf and drop-off in lakes, pools in rivers.
    float shapeBed(float h, float water, u8 waterKind, double x, double z) const;
    // Sea floor relief below the untouched top (D-U5): reefs, ripples, dunes.
    float shapeSea(float h, double x, double z) const;
    static inline thread_local bool tlPlainSea = false; // seaDepths: no hydrology, no river mouths and blue holes
    UnderwaterDef::ReefSite reefSite(double x, double z, float depth) const; // barrier reefs and atolls (D-U16)
public:
    // Sunken portal shrines (D-U9): see underwaterShrinesNear.
    struct UnderwaterShrine {
        u64 id = 0;
        std::string name;    // unique, German
        dvec3 pos{0};        // center of the platform, on its top
        float yaw = 0.0f;    // front side (radians, 0 = -z)
        dvec3 exit{0};       // feet position in front of the gate
        int sockets = 2;
        bool warm = false;
    };
    struct UnderwaterStone {
        u64 id = 0;
        dvec3 pos{0};        // in front of the chest on the bed
        std::string target;  // shrine name
    };
private:
    // Sunken portal shrines (UnderwaterShrines.cpp, D-U9): per planet cell, cached.
    struct ShrineCell {
        bool valid = false;
        UnderwaterShrine shrine;
        Placement placement;
        bool hasChest = false;   // chest in this cell for the shrine of cell `chestFor`
    };
    void loadUnderwaterShrines(const nlohmann::json& uw);
    const ShrineCell& shrineCell(i64 ci, i64 cj) const;
    bool shrineCandidate(i64 ci, i64 cj, u64 salt, dvec2& out) const; // first shelf candidate of a cell (planet map only)
    bool shrineCandidateSearch(i64 ci, i64 cj, u64 salt, dvec2& out) const;
    bool shrineChestHost(i64 ci, i64 cj, i64& hi, i64& hj) const;    // neighbour cell holding the stone of (ci, cj)
    const std::optional<std::pair<Placement, UnderwaterStone>>& shrineChest(i64 ci, i64 cj) const; // chest for (ci, cj)'s shrine
    void addUnderwaterShrines(std::vector<Placement>& out, int level, i64 x0, i64 z0, i64 extent) const;
    // Patch reef mask (D-U7): 0..1, 1 on a knoll's flat top.
    float patchReef(const UnderwaterDef::Character& c, double x, double z) const;
    // Current channels (D-U34): relief in voxels at a column; `zone` (optional) = 1 channel floor, 2 shell bank, 0 sand.
    float seaChannels(const UnderwaterDef::Character& c, double x, double z, int* zone = nullptr) const;
    // Tidal current in front of river mouths for the channels of `c` (D-U36): 0..1, `dir` (optional) = the rivers' flow out to
    // sea there, weighted by strength (length < 1 where it fades).
    float mouthCurrent(const UnderwaterDef::Character& c, double x, double z, vec2* dir = nullptr) const;
    // Tidal current squeezed through narrow waters for the channels of `c` (D-U38): 0..1, `axis` (optional) = unit direction along
    // the strait, its sign chosen towards +x (a line has no direction of its own).
    float straitCurrent(const UnderwaterDef::Character& c, double x, double z, vec2* axis = nullptr) const;
    // Wave ripples of a sea character (D-U5): crests across a slowly turning direction, quantized so it never turns per column.
    float seaRipple(const UnderwaterDef::Character& c, double x, double z, float depth) const;
public:
    // Lake character at a position (D-U3): index into underwater.json lake.characters, its German label.
    int lakeCharacter(double x, double z, float water, int biome) const;
    const std::string& lakeCharacterLabel(int c) const { return uw_.characters[c].label; }
    // Sea floor character (D-U5): index into underwater.json sea.characters (rocky reef, sand, mixed ground), its label.
    // `inside` (optional) is 0 at the border to another character, 1 well inside.
    // `depth` = bed depth below sea level in voxels (deep-sea characters, D-U10).
    int seaCharacter(double x, double z, float slope, float depth, float* inside = nullptr) const;
    // 0..1 brackish plume in front of river mouths (D-U23); riverHalfWidth = half width (voxels) of the river it comes from.
    float estuaryAt(double x, double z, float* riverHalfWidth = nullptr) const;
    // Mid-ocean ridge (D-U10): 0..1 near a diverging plate border of the planet map.
    float ridgeAt(double x, double z) const;
    const std::string& seaCharacterLabel(int c) const { return uw_.sea[c].label; }
    const std::string& seaCharacterName(int c) const { return uw_.sea[c].name; } // id in underwater.json (fauna, D-C45)
    int seaCharacterCount() const { return static_cast<int>(uw_.sea.size()); }
    // Sea water temperature (D-U7): annual mean at sea level from the planet map (deg C), the default without it.
    float seaTemperature(double x, double z) const;
    // Finds under water (D-U6): wrecks, ruins, treasure – placements whose flora entry has a "find" label, anchored
    // within `radius` (voxels) of `center` (x, z voxels). Builds the columns of level 3 it needs (call from a job or a
    // tool); thread-safe.
    struct UnderwaterFind {
        std::string label;   // German, from underwater.json flora[].find
        std::string structure;
        i64vec3 anchor;      // level-0 voxels
    };
    std::vector<UnderwaterFind> underwaterFindsNear(dvec2 center, double radius) const;
    // Sunken portal shrines (D-U9, for the portal shrines of D-P5): shrines and the stones that lead to them, in level-0
    // voxels. Pure functions of the seed (cached per planet cell); call from the game thread or a job.
    void underwaterShrinesNear(dvec3 center, double radius, std::vector<UnderwaterShrine>& out) const;
    std::optional<UnderwaterShrine> underwaterShrineByName(const std::string& name) const;
    void underwaterStonesNear(dvec3 center, double radius, std::vector<UnderwaterStone>& out) const;
    // Blue holes (D-U18, UnderwaterHoles.cpp): round shafts in shallow warm sea floors. underwater forms the open shaft
    // (rim, funnel, vertical wall, floor); the caves area builds the hollows below the rim from this list. Level-0 voxels;
    // `center` = center of the mouth at the rim's bed height. Pure, cached per cell; the first question about a cell
    // composes a few columns there (call from a job or a tool).
    struct BlueHole {
        u64 id = 0;
        dvec3 center{0};
        float radius = 0.0f;     // of the outline (it swings in and out by `blueHoles.lobes`)
        float rimDepth = 0.0f;   // bed below sea level at the mouth
        float floorDepth = 0.0f; // floor of the shaft below sea level (the debris mound rises from it)
        bool karst = false;      // a karst hole on cooler coasts (D-U20), else a warm one (D-U18)
    };
    void blueHolesNear(dvec2 center, double radius, std::vector<BlueHole>& out) const;
    // Gas vents of the methane seeps (D-U31, UnderwaterSeeps.cpp): where methane bubbles rise from the sea floor.
    struct SeepVent {
        dvec3 at{0};       // on the bed (level-0 voxels)
        float rate = 1.0f; // bubbles per second
        u64 seed = 0;
    };
    void seepVentsNear(dvec2 center, double radius, std::vector<SeepVent>& out) const;
private:
    // Blue holes (UnderwaterHoles.cpp, D-U18).
    void loadBlueHoles(const nlohmann::json& sea);
    void loadSeepVents(const nlohmann::json& sea); // D-U31
    dvec2 blueHoleCandidate(i64 ci, i64 cj, int k) const;
    const std::optional<BlueHole>& blueHoleCell(i64 ci, i64 cj) const;
    float blueHoleDistance(const BlueHole& hole, double x, double z) const;
    bool blueHoleNear(double x, double z, BlueHole& out, float& dist) const;
    float blueHoleDepth(double x, double z, float depth) const; // new bed depth of a sea column
    int blueHoleCharacter(double x, double z) const;            // sea character inside a shaft, -1 elsewhere
public:

    // Portal shrines on land (D-G39, for D-P5) and the stones that lead to them, positions in level-0 voxels. Pure
    // functions of the seed. The first question about a place builds the hydrology around it (seconds): ask for far
    // shrines (by name) from a job.
    struct PortalShrine {
        u64 id = 0;
        std::string name;        // unique, German
        dvec3 pos{0};            // center of the gate on top of its platform
        float yaw = 0.0f;        // front side (radians, 0 = -z)
        dvec3 exit{0};           // feet position in front of the steps
        int sockets = 2;
        std::vector<dvec3> socketPos; // where an inserted stone lies
        std::string link;        // fixed partner ("" = none)
        bool primal = false;     // start <-> north: open without a visit
        std::string style;       // worldgen.json shrines.styles[].name
    };
    struct PortalStone {
        u64 id = 0;
        dvec3 pos{0};
        std::string target;      // shrine name
    };
    struct PortalShrinePlanInfo { // the whole net at once, from the planet map only (position +- 1 km)
        std::string name, style;
        dvec2 at{0};             // level-0 voxels
        std::string link, stoneFor;
        bool primal = false;
    };
    void portalShrinesNear(dvec3 center, double radius, std::vector<PortalShrine>& out) const;
    std::optional<PortalShrine> portalShrineByName(const std::string& name) const;
    std::optional<PortalShrine> portalShrineAt(i64 cx, i64 cz) const; // by planet cell
    bool isPortalShrine(const std::string& name) const;               // cheap: the name belongs to the plan
    void portalStonesNear(dvec3 center, double radius, std::vector<PortalStone>& out) const;
    std::vector<PortalShrinePlanInfo> portalShrinePlan() const;
    // Layout shared with the models (ShrineModels.cpp), meters: pedestal hollows from the middle of the gate's
    // floor (x right, z behind, seen along the front), the stone on its find spot from the foot of the model.
    static constexpr dvec3 SHRINE_SOCKETS[3] = {{2.9, 0.9, -2.6}, {-2.9, 0.9, -2.6}, {-3.9, 0.9, -1.7}};
    static constexpr dvec3 SHRINE_STONE = {0.0, 0.9, 0.4};
    // The same in the caves (D-H32, CaveShrines.cpp): a shrine in a hall of its own per cell of the planet with land above
    // it. Its name leads to its cell. Stones: in its hall (to a shrine on land), at the wonders and at places of offering.
    void caveShrinesNear(dvec3 center, double radius, std::vector<PortalShrine>& out) const;
    std::optional<PortalShrine> caveShrineByName(const std::string& name) const;
    bool isCaveShrine(const std::string& name) const; // cheap: the name belongs to a cell with land
    void caveStonesNear(dvec3 center, double radius, std::vector<PortalStone>& out) const;
private:
    // Bed materials under water: top layer and the layer below, `fallback` = the biome's bed (sea).
    void bedMaterials(u8 waterKind, float depth, float slope, float water, double x, double z, int biome, MaterialId fallback,
                      MaterialId& top, MaterialId& sub) const;
    // Aquatic flora (D-U4): structure for a vegetation candidate in water, or -1. `roll` in [0, 1). `bedSlope` = steepness of
    // the finished bed at the spot (D-U25; < 0 = the coarse terrain's `c.gradient`, which does not know canyons).
    int chooseAquatic(int layer, const Composed& c, double x, double z, float depth, float roll, float bedSlope = -1.0f) const;
    // Rotation of an aquatic placement: flora marked "alongFlow" points its +x downstream (water surface slope).
    int aquaticRotation(int structure, double x, double z, int rotation) const;
    // Caves and underground biomes (Caves.cpp).
    void loadCaves(const nlohmann::json& caves, const std::function<int(const std::string&)>& biomeIndex);
    // Underground region (D-H2): one jittered feature point per 3D cell; the nearest (after warping) owns a voxel.
    struct CaveRegion {
        dvec3 q;      // feature point in cell units
        u64 hash = 0; // picks the biome
        u8 climate = 4;      // PlanetMap::climateClass of the surface above (D-H8), set by regionCandidates
        bool window = false; // in or beside a cold window through the lava belt (D-H9)
        // Lava lakes (D-H10): one level (level-0 voxels) for a block of regions; whether this region may and does hold lava.
        bool lavaOk = false;
        float lavaFactor = 1.0f, lavaY = -1e30f; // lavaY: only if it does
        MaterialId pool = AIR; // what stands there up to lavaY: lava, or water of an underground lake (D-H14)
        u8 look = 0;           // character of that lake
    };
    static constexpr int MAX_REGION_CANDIDATES = 48;
    struct CaveShape {
        int layer = 0;
        float threshold = 0.0f, tunnel = 1.0f, large = 0.0f;
        float largeNorm = 1.0f; // keeps the spread of the mixed noise: 1 / sqrt((1 - large)^2 + large^2)
        bool closed = false;    // rock whatever the noise says: bank of a lava lake (D-H10)
    };
    // Cave noise of one chunk: half-resolution lattice for the cave shape, 1/8 for the region warp; plus the regions
    // that can own a voxel of this chunk.
    struct CaveNoise {
        static constexpr int CN = CHUNK_SIZE / 2 + 1, UN = CHUNK_SIZE / 8 + 1;
        std::array<float, CN * CN * CN> cheese, tunA, tunB, cheeseLarge;
        std::array<float, UN * UN * UN> ugA, ugB, ugC;
        std::array<float, CN * CN * CN> formAir, formSolid; // placed forms (D-H6), only if `forms`
        bool forms = false;
        bool deep = false;          // reaches below the layers whose depth is fixed: needs beltAt
        mutable vec2 belt{0.0f};    // beltAt of the current column
        std::array<const CaveForm*, 24> links{}; // passages, for lakes in their way (D-H14)
        int linkCount = 0;
        std::array<const CaveForm*, 12> streams{}; // lava tubes with a stream (D-H10), rivers, brooks
        int streamCount = 0;
        bool large = false; // cheeseLarge sampled
        i64vec3 origin{0};
        int step = 1;
        int regionCount = 0;
        std::array<CaveRegion, MAX_REGION_CANDIDATES> regions;
        std::array<u8, UN * UN * UN> regionAt; // nearest candidate at each lattice point (exact warp there)
        std::array<u8, (UN - 1) * (UN - 1) * (UN - 1)> cellOwner; // owner if all 8 corners agree, else 0xFF
        // Current column (prepareCaveColumn): the lattices interpolated in x and z, so voxels only interpolate in y.
        mutable std::array<float, CN> colCheese, colTunA, colTunB, colLarge, colAir, colSolid;
        mutable std::array<float, UN> colUgA, colUgB, colUgC;
        mutable int colX = 0, colZ = 0;
        // Last biome pick (neighbouring voxels of a column mostly share region, layer and depth step).
        mutable u64 memoKey = ~0ull;
        mutable int memoBiome = 0;
    };
    void sampleCaveNoise(CaveNoise& c, i64vec3 origin, int step, float maxDepthM) const;
    void prepareCaveColumn(const CaveNoise& c, int x, int z) const; // before carveCave on column (x, z)
    CaveShape caveShape(float depthM) const; // depthM: warped depth below the surface
    // Region of a warped level-0 position: nearest feature point among `n` candidates.
    const CaveRegion& nearestRegion(const CaveRegion* cand, int n, dvec3 p, vec3 warp) const;
    int regionCandidates(dvec3 lo, dvec3 hi, CaveRegion* out, int maxOut) const; // all regions that can own [lo, hi]
    // The same for any grid of cells: `size` per cell (voxels), jitter 0..1, `warp` = largest shift of a position.
    static int cellCandidates(dvec3 lo, dvec3 hi, dvec3 size, float jitter, dvec3 warp, u64 seed, CaveRegion* out, int maxOut);
    static CaveRegion cellPoint(i64vec3 cell, float jitter, u64 seed); // feature point of one cell
    u64 roomSeed(int grid) const { return static_cast<u64>(seed_) ^ (0x4007Dull + static_cast<u64>(grid)); }
    // Rooms (D-H5): two finer grids of cells within the regions (UndergroundBiome::roomGrid); the room's hash picks a
    // character of the biome.
    int roomCandidates(int grid, dvec3 lo, dvec3 hi, CaveRegion* out, int maxOut) const;
    const CaveRegion& nearestRoom(int grid, const CaveRegion* cand, int n, dvec3 p) const;
    const CaveRoom& roomOf(const UndergroundBiome& u, u64 hash) const;
    struct CavePick;
    // Centrepiece of a room: where its floor or ceiling is and what stands there (f = null: nothing).
    struct RoomPiece {
        const CaveFeature* f = nullptr;
        dvec3 pos{0.0};
        vec3 normal{0, 1, 0};
        float size = 0.0f, room = 0.0f;
        bool closed = false;
        u64 seed = 0;
    };
    // Largest size (0 = none) of a wide floor shape that rests on rock all around; `at` = anchor, k and depth its pick.
    float supportedSize(const CaveFeature& f, float size, dvec3 at, const CavePick& k, float depth,
                        const std::vector<const CaveForm*>& forms) const;
    RoomPiece buildRoomPiece(int grid, const CaveRegion& room) const;
    // Traces and small places (CavePlaces.cpp, D-H13). Grid 0: places, 1: way marks.
    struct CavePlace {
        struct Item {
            Placement at;
            float radius = 0.0f;
        };
        const CavePlaceKind* kind = nullptr;
        dvec3 pos{0.0}, wall{0.0};
        vec3 normal{0.0f};            // wall: out of the rock; way mark: where it points
        std::vector<Item> items;
        bool picture = false, valid = false;
        int biome = 0;
        u64 seed = 0;
        // State (D-H29); heap and pool are relative to pos.
        struct Sprout {
            dvec3 pos;
            const CaveFeature* feature;
            float size;
            u64 seed;
        };
        CavePlaceKind::State state = CavePlaceKind::LEFT;
        std::string stateLabel;
        std::vector<Sprout> sprouts;
        float reach = 0.0f;           // overgrown or flooded up to here
        vec2 heap{0.0f};
        float heapRadius = 0.0f, heapHeight = 0.0f;
        int depth = 0;                // of the water (voxels)
        MaterialId liquid = AIR;
    };
    void loadCavePlaceStates(const nlohmann::json& j);
    void settleCavePlace(CavePlace& p, const std::function<double(double, double, double, int, int, int)>& floorAt) const;
    void digCavePlace(MaterialId* ws, int level, i64vec3 origin, const CavePlace& p) const;
    void weatherCavePlace(MaterialId* ws, int level, i64vec3 origin, const CavePlace& p) const;
    void loadCavePlaces(const nlohmann::json& j);
    CavePlace buildCavePlace(int grid, i64vec3 cell) const;
    const CavePlace& cavePlace(int grid, i64vec3 cell) const; // cached
    void cavePlacesNear(dvec3 lo, dvec3 hi, std::vector<const CavePlace*>& out, int grid) const; // grid < 0: both
    void drawCavePlace(MaterialId* ws, int level, i64vec3 origin, const CavePlace& p) const;
    void drawCavePlaces(MaterialId* ws, int level, i64vec3 origin, std::vector<const CavePlace*>& near) const;
    // Height of the cave floor near p: lower edge of the lowest air above rock with `room` above it, from `up` over p down to
    // `down` below; -1e30 = none.
    double caveFloorAt(dvec3 p, int up, int down, int room) const;
    // Trails to the wonders (CaveTrails.cpp, D-H30).
    void loadCaveTrails(const nlohmann::json& j);
    static dvec3 linkSpot(const CaveForm& link, float e);
    struct Trail {
        std::once_flag once;
        std::vector<CavePlace> signs;
    };
    struct TrailGoal {
        int look = 0, style = 0;      // index into CaveTrails::looks
        u64 seed = 0;
        dvec3 origin{0.0};
        std::vector<dvec3> ends;      // nodes of the net where it begins (wonders)
        std::vector<dvec3> doors;     // or holes in the wall of some cave (mines, catacombs)
        vec2 out{1.0f, 0.0f};         // smugglers: the way out between their boulders
    };
    void trailGoalsNear(dvec3 lo, dvec3 hi, bool below, bool above, std::vector<TrailGoal>& out) const;
    std::vector<dvec3> wayToNet(dvec3 door, const CaveForm*& link, float& e, i64vec3& owner) const; // on foot, from the door
    CavePlace trailSign(const TrailGoal& goal, const CaveTrails::Sign* sign, dvec3 at, vec2 along, Rng& rng) const;
    std::vector<CavePlace> buildTrail(const TrailGoal& goal) const;
    std::vector<CavePlace> buildLandTrail(const TrailGoal& goal) const;
    const std::vector<CavePlace>& trailOf(const TrailGoal& goal) const; // cached
    // below: signs in the caves, above: on the land.
    void trailSignsNear(dvec3 lo, dvec3 hi, bool below, bool above, std::vector<const CavePlace*>& out) const;
    // Wonders (Wonders.cpp, D-H17).
    struct WonderSite {
        Wonder wonder;
        CaveForm form;
    };
    void loadWonders(const nlohmann::json& j);
    const Wonder* wonderOf(i64 cellX, i64 cellZ) const;
    std::unique_ptr<WonderSite> buildRootHeart(i64 cellX, i64 cellZ) const;
    std::unique_ptr<WonderSite> buildMirrorLake(i64 cellX, i64 cellZ) const;
    std::unique_ptr<WonderSite> buildTitanHand(i64 cellX, i64 cellZ) const;
    std::unique_ptr<WonderSite> buildForge(i64 cellX, i64 cellZ) const;
    const Wonder* forgeOf(i64 cellX, i64 cellZ) const; // in the lava belt, below the wonder of the cell
    bool wonderGround(const Wonder& w, int& biome) const;
    // Portal shrines in the caves (CaveShrines.cpp, D-H32).
    struct CaveShrineCell {
        std::unique_ptr<WonderSite> site; // null = none
        i64vec2 at{0};                    // its cell of the wonders
        PortalShrine shrine;
        PortalStone stone;
    };
    void loadCaveShrines(const nlohmann::json& j);
    dvec2 caveShrineSpot(i64 ci, i64 cj, int k) const;              // k-th place to try, level-0 voxels
    struct CaveShrineSpots {
        std::array<i64vec2, 3> at{};      // cells of the wonders
        int n = 0;                        // 0 = the sea
    };
    CaveShrineSpots caveShrineSpots(i64 ci, i64 cj) const;
    std::string caveShrineName(i64 ci, i64 cj) const;
    const std::vector<std::pair<i64, i64>>& caveShrinePairs() const; // fixed partners (numbers of cells)
    const CaveShrineCell& caveShrineCell(i64 ci, i64 cj) const;     // cached
    std::unique_ptr<WonderSite> shrineHallOf(i64 cellX, i64 cellZ) const;
    std::unique_ptr<WonderSite> buildShrineHall(i64 cellX, i64 cellZ, u64 seed) const;
    std::string caveStoneTarget(dvec3 p, bool land) const;
    std::string nearestLandShrine(dvec3 p, std::string* style = nullptr) const;
    void wondersNear(dvec3 lo, dvec3 hi, std::vector<const Wonder*>& out) const;
    void drawWonders(MaterialId* ws, int level, i64vec3 origin) const;
    // Mines (Mines.cpp, D-H15). They are laid out around the natural caves, so those never ask for them.
    void loadMines(const nlohmann::json& j);
    Mine buildMine(i64 cellX, i64 cellZ) const; // of the adit in this cell of its places
    const Mine& mineOf(i64 cellX, i64 cellZ) const;
    void minesNear(dvec3 lo, dvec3 hi, std::vector<const Mine*>& out) const;
    void drawMines(MaterialId* ws, int level, i64vec3 origin, const Column& col) const;
    // Catacombs (Catacombs.cpp, D-H21), built the same way.
    struct RockProbe {
        std::vector<u8> what;     // 0 rock, 1 air, 2 liquid, 3 above the ground
        std::vector<float> cover; // rock above (voxels)
    };
    void probeRock(const std::vector<dvec3>& pts, RockProbe& out, double raster = 0.0) const; // raster > 0: the ground is taken from points this far apart (deep down)
    void loadCatacombs(const nlohmann::json& j);
    Catacomb buildCatacomb(i64 cellX, i64 cellZ) const;
    const Catacomb& catacombOf(i64 cellX, i64 cellZ) const;
    void catacombsNear(dvec3 lo, dvec3 hi, std::vector<const Catacomb*>& out) const;
    void sampleCatacombs(int count, const double* x, const double* y, const double* z, CaveSample* out) const;
    void drawCatacombs(MaterialId* ws, int level, i64vec3 origin) const;
    // Caves of the sea (SeaCaves.cpp, D-H23), built the same way.
    struct SeaCaveSite {
        SeaCave cave;
        BlueHole hole; // SeaCave::Kind::Hole: the one it belongs to
    };
    struct SeaCaveCell {
        std::once_flag once;
        std::vector<std::unique_ptr<SeaCaveSite>> sites;
    };
    struct SeaCaveBuilder;
    void loadSeaCaves(const nlohmann::json& j);
    void buildSeaCaves(i64 cx, i64 cz, std::vector<std::unique_ptr<SeaCaveSite>>& out) const;
    void seaCavesNear(dvec3 lo, dvec3 hi, std::vector<const SeaCaveSite*>& out) const;
    float seaCaveWall(const SeaCaveSite& s, double x, double z) const;
    float seaCaveAir(const SeaCaveSite& s, vec3 p, const SeaCave::Part* const* parts, size_t n, const SeaCave::Part** at, float wall) const;
    void sampleSeaCaves(int count, const double* x, const double* y, const double* z, CaveSample* out) const;
    void drawSeaCaves(MaterialId* ws, int level, i64vec3 origin, const Column& col) const;
    // Chambers (CaveChambers.cpp, D-H34), laid out around all other caves.
    void loadChambers(const nlohmann::json& j);
    CaveChamber buildChamber(i64vec3 cell) const;
    const CaveChamber& chamberOf(i64vec3 cell) const;
    void chambersNear(dvec3 lo, dvec3 hi, std::vector<const CaveChamber*>& out) const;
    void sampleChambers(int count, const double* x, const double* y, const double* z, CaveSample* out) const;
    void drawChambers(MaterialId* ws, int level, i64vec3 origin) const;
    void sampleBuiltCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                          const BiomeId* surfaceBiome, CaveSample* out, const float* waterLevel = nullptr) const; // sampleCaves without the chambers
    // Ore deposits (Ores.cpp, D-H25).
    void loadOres(const nlohmann::json& j);
    int pickOre(double x, double z, float depth, bool outcrop, float roll) const;
    void buildOre(i64vec3 cell, bool outcrop, OreDeposit& out) const;
    void oresNear(dvec3 lo, dvec3 hi, std::vector<const OreDeposit*>& out) const;
    void drawOres(MaterialId* ws, int level, i64vec3 origin) const;
    void sampleRockCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                         const BiomeId* surfaceBiome, CaveSample* out, const float* waterLevel = nullptr) const; // sampleCaves without the mines
    void roomPiecesNear(i64vec3 origin, int extent, std::vector<RoomPiece>& out) const;
    // Weighted pick by the region's hash. Surface affinity uses whole metres (depthStep = floor(depth m), -1 below
    // every affinityDepth), so the pick only changes at metre steps and can be memoised per chunk.
    int regionBiome(const CaveRegion& region, int layer, int surfaceBiome, int depthStep) const;
    // Lava belt (D-H9): layerDepth maps a depth (m) in a column with beltAt = belt to the scale of caves.json "layers", where the belt is always as deep as its layer says.
    float layerDepth(float depthM, vec2 belt) const;
    // Underground lakes and rivers (D-H14), caves.json "water": like the lava lakes, one level per block of regions.
    struct CavePick;
    struct CaveWater {
        bool enabled = false;
        i64 block = 3;
        float share = 0.4f, chance = 0.8f;   // of the blocks, of the regions in them
        std::array<float, PlanetMap::CLIMATE_CLASSES> climate{}; // factor on share
        float depth = 600.0f, aboveBelt = 1000.0f; // voxels below the lowest ground, above the lava belt
        std::vector<u8> frozen;              // per underground biome: 1 = its lakes lie under ice
        float deep = 50.0f, vary = 40.0f;    // depth of the water, +- (voxels)
        float islands = 0.6f;                // 0..1: how far the noise of shoals reaches up
        float rivers = 0.6f, falls = 0.4f;
        MaterialId water = AIR, ice = AIR, fall = AIR, foam = AIR;
        struct Look { // character of a lake, one per block
            float weight = 1.0f;
            std::array<MaterialId, 4> bed{AIR, AIR, AIR, AIR}; // deep, second tone, shore, second tone
            std::vector<CaveFeature> features[2]; // growth on the bed, small and large grid
        };
        std::vector<Look> looks; // the first one is also the bed of the rivers
    };
    CaveWater pools_;
    void loadCaveWater(const nlohmann::json& j);
    u8 lakeLook(u64 hash) const;
    bool lakeGround(float level, dvec3 p) const;
    // Passages stay dry where they cross a lake, inside walls of their own: 1 in the passage, -1 in its wall, 0 elsewhere.
    int lakePassage(const CaveForm* const* forms, size_t n, const CavePick& k, dvec3 p) const;
    int beltSide(dvec3 p) const; // -1 above the crust under the belt, 0 in it, 1 below
    void loadBelt(const nlohmann::json& belt, const std::function<int(const std::string&)>& layerIndex);
    // Of a column of region cells, cached: climate class of the surface above, bit 7 = in or beside a cold window.
    struct RegionColumn {
        u8 climate = 4;
        float ground = 0.0f, beltTop = 0.0f; // surface height, height of the belt's top (level-0 voxels)
        bool dry = false;                    // beside the chasm: lava lakes would lie open (D-H11)
        float low = 0.0f;                    // lowest ground above the region (level-0 voxels), D-H14
    };
    RegionColumn regionColumn(i64 cx, i64 cz) const;
    // Lava as a liquid (D-H10): banks where lakes of different level or dry regions meet, streams in lava tubes, falls.
    bool lavaBank(const CaveRegion* cand, int n, const CaveRegion& own, dvec3 q, dvec3 p) const;
    struct BrookLine {
        float mid = 0.0f, half = 0.0f, level = 0.0f, deep = 0.0f;
    };
    static bool brookLine(const CaveForm& c, float at, BrookLine& b); // D-H40
    CaveFlowParams caveFlow_;
    static float lavaStream(const CaveForm& c, dvec3 p); // > 0: distance into the stream (voxels), <= 0 outside
    bool inBrook(const std::vector<const CaveForm*>& forms, dvec3 p) const; // of a passage (D-H37)
    bool inLavaStream(const std::vector<const CaveForm*>& forms, dvec3 p) const;
    LavaFall buildLavaFall(i64vec3 cell) const;
    const LavaFall& lavaFallOf(i64vec3 cell) const; // cached
    void drawLavaFalls(MaterialId* ws, int level, i64vec3 origin) const;
    bool windowCell(i64 cx, i64 cz) const;
    const CaveForm* windowShaft(i64 sx, i64 sz) const; // shaft of a cell of the window grid, null = none
    int affinityDepthStep(float depthM) const { return depthM < maxAffinityDepth_ ? static_cast<int>(depthM) : -1; }
    dvec3 regionCenter(const CaveRegion& r) const { return r.q * regionSize_; } // level-0 voxels
    // Shared by chunk generation and sampleCaves: is this point (depth below surface in voxels) cave space?
    // `form` = formField at the point: placed forms open or close what the noise says.
    bool caveCarved(float cheese, float cheeseLarge, float tunnelA, float tunnelB, float depth, const CaveShape& shape,
                    const UndergroundBiome& u, vec2 form = vec2(-24.0f)) const;
    // Cave forms (CaveForms.cpp, D-H6): signed distances (voxels, +-24) to the air (x) and the solid parts (y).
    void loadCaveForms(const nlohmann::json& forms, const std::function<int(const std::string&)>& layerIndex);
    CaveForm buildForm(i64vec3 cell) const;
    // What grows on the ceiling at p if it belongs to a hall with a glowing sky (D-H7), else null. g = anchor grid.
    const CaveSky* pickSky(int biome, Rng& rng) const; // a glowing sky that suits the underground biome (D-H7)
    const CaveFeature* skyGrowth(const std::vector<const CaveForm*>& forms, int g, dvec3 p, float roll) const;
    const std::vector<CaveForm>& cellForms(i64vec3 cell) const;
    vec2 formField(const CaveForm* const* forms, size_t n, dvec3 p) const;
    void placedForms(dvec3 lo, dvec3 hi, std::vector<const CaveForm*>& out) const; // without the net
    // Passages (D-H6): between forms, and as a finer net between all caves, entrances and forms.
    struct CaveProbe { // what carvedAt needs to know about its surroundings
        float ground = 0.0f; // height of the surface above
        int biome = 0;       // surface biome
        int count = 0;       // regions that can own a point asked for
        std::array<CaveRegion, MAX_REGION_CANDIDATES> regions{};
    };
    bool carvedAt(dvec3 p, const CaveProbe& probe, const std::vector<const CaveForm*>& forms) const;
    dvec3 walkToWall(dvec3 from, dvec3 to, const std::vector<const CaveForm*>& forms) const;
    // Genesis of cave systems (D-H37, CaveGenesis.cpp).
    static CaveForm::Type caveFormType(const std::string& name);
    void loadCaveGenesis(const nlohmann::json& j);
    bool onFloodedFloor(dvec3 p) const; // floor of a passage on a storey of a system made by water
    bool genesisAt(dvec3 p, CaveSystem& out) const; // false where it does not apply
    CaveGenesis::Kind genesisKind(const CaveSystem& s, int undergroundBiome) const;
    void shapeGallery(CaveForm& g, float l) const;
    MaterialId genesisFace(const CaveForm* const* links, int count, dvec3 p, bool above, bool below, MaterialId m) const;
    CaveGenesis genesis_;
    // Rhythm of the passages of the net (D-H38, CaveRhythm.cpp).
    void loadCaveRhythm(const nlohmann::json& j);
    void paceGallery(CaveForm& g, const std::vector<const CaveForm*>& forms) const;
    bool buildLookout(const CaveForm& g, CaveForm& out) const;
    static bool inNarrows(const CaveForm* const* forms, size_t n, dvec3 p, bool large);
    CavePace pace_;
    bool buildLink(dvec3 a, dvec3 b, bool up, vec2 width, vec2 radius, const std::vector<const CaveForm*>& forms, u64 seed, CaveForm& out) const;
    dvec3 netNode(i64vec3 cell) const;
    const std::vector<CaveForm>& netLinks(i64vec3 cell) const;
    // Underground biome and liquid of a point: ua/ub/uc = region warp noise, depth in voxels.
    struct CavePick {
        int biome = 0;
        CaveShape shape;
        float liquidY = -1e30f; // level-0 voxels
        MaterialId liquid = AIR; // below liquidY
        bool frozen = false;     // a lake of water under a sheet of ice (D-H14)
        u8 look = 0;             // its character
    };
    CavePick cavePick(const CaveRegion* cand, int n, dvec3 p, float ua, float ub, float uc, float depth,
                      int surfaceBiome, const CaveNoise* memo = nullptr) const;
    CavePick pickIn(CavePick k, const CaveRegion& r, float depthM, int surfaceBiome, const CaveNoise* memo) const;
    // Rock voxel `m` at chunk-local (x, y, z), `depth` voxels below the surface: cave air/liquid or `m`; records the
    // underground biome in `ug`.
    MaterialId carveCave(const CaveNoise& c, int x, int y, int z, float depth, float wy, int surfaceBiome, MaterialId m,
                         u8* ug) const;
    // Paints the visible rock; returns true if the chunk has cave air (then placeCaveFeatures has something to fill).
    bool paintCaves(MaterialId* ws, u8* ug, int level, i64vec3 origin, const CaveNoise& c, const Column& col) const;
    // Marks voxels on the faces of a chunk whose neighbour in the next chunk is cave air (bit per direction, 32^3).
    void openChunkFaces(const u8* ug, i64vec3 origin, const CaveNoise& c, const Column& col, std::vector<std::pair<int, u8>>& out) const;
    // face: 1 floor, 2 wall, 4 ceiling; roomY = height of the room's centre
    MaterialId rockFace(const CaveRoom& r, MaterialId base, int face, i64vec3 p, double roomY) const;
    // Dripstone, crystals, mushrooms, ... on a world-wide anchor grid (CaveFeatures.cpp, D-H4).
    void loadCaveRoom(const nlohmann::json& biome, const nlohmann::json* room, CaveRoom& r) const;
    CaveFeature loadCaveFeature(const nlohmann::json& f, float maxReach) const;
    void placeCaveFeatures(MaterialId* ws, int level, i64vec3 origin) const;
    void drawCaveFeature(MaterialId* ws, vec3 lo, int step, const CaveFeature& f, vec3 normal, float size, float room, bool closed, u64 seed) const;
    // Cave entrances (CaveEntrances.cpp).
    const CaveEntrance& entrance(i64 cellX, i64 cellZ) const;
    CaveEntrance buildEntrance(i64 cellX, i64 cellZ) const;
    void entrancesNear(double x0, double z0, double x1, double z1, std::vector<const CaveEntrance*>& out) const;
    bool nearEntrance(double x, double z, double margin) const;
    void carveEntrances(MaterialId* ws, const Column& col, int level, i64vec3 origin) const;
    // Water entrances (WaterCaves.cpp, D-H3): streams and lakes that run into the underground.
    const CaveEntrance& waterEntrance(i64 cellX, i64 cellZ) const;
    CaveEntrance buildWaterEntrance(i64 cellX, i64 cellZ) const;
    void waterEntrancesNear(double x0, double z0, double x1, double z1, std::vector<const CaveEntrance*>& out) const;
    void carveWaterEntrance(MaterialId* ws, const Column& col, int level, i64vec3 origin, const CaveEntrance& e) const;
    // `cut`: a tree the storm broke, only what still stands of it (D-W58).
    struct Windfall;
    void stamp(MaterialId* ws, int level, i64vec3 originL, const Placement& p, const Windfall* cut = nullptr) const;

    // ---- Storm damage (Windthrow.cpp, D-W58, worldgen.json "windthrow")
    struct Timber { // measures of a tree model, voxels
        float weak = 0.0f;   // how easily it falls (0 = never)
        float height = 0.0f, trunk = 0.0f, crown = 0.0f, crownBase = 0.0f;
        MaterialId bark = AIR;
    };
    struct WindthrowDef {
        bool on = false;
        float share = 0.3f, torn = 1.2f, snapped = 0.45f;
        float rootPlate = 5.0f;  // radius / radius of the trunk
        float driftwood = 0.3f;  // pieces per cell on the wrack line at full force
        double driftCell = 26.0; // voxels
        MaterialId withered = AIR, soil = AIR, root = AIR, wood = AIR;
        std::vector<std::pair<float, int>> wrack; // weight, structure
        std::vector<std::vector<Timber>> timber;  // per structure and variant
        // What comes up in the gaps (D-W62), by the yearly mean (deg C) and the moisture of the place.
        struct Pioneers {
            vec2 mean{-50.0f, 50.0f}, moisture{0.0f, 1.0f};
            std::vector<int> herbs, trees; // structures
        };
        std::vector<Pioneers> pioneers;
        int herbs = 4, saplings = 2; // per fallen tree
        MaterialId moss = AIR;
        double reach = 0.0;      // voxels: the farthest a fallen tree lies from where it stood
    } windthrow_;
    struct StormTile;
    struct StormPlant { // a tree that could fall
        Placement at;
        float exposure = 1.0f;
    };
    static constexpr i64 STORM_TILE = 480; // voxels
    void loadWindthrow(const nlohmann::json& j);
    std::shared_ptr<const std::vector<StormPlant>> stormTrees(i64 tx, i64 tz) const; // all trees of a tile, whatever the weather
    std::shared_ptr<const StormTile> stormTile(const std::shared_ptr<const StormDamage>& s, i64 tx, i64 tz) const;
    std::shared_ptr<const StormTile> buildStormTile(const StormDamage& s, i64 tx, i64 tz) const;
    bool fell(const StormDamage& s, const StormPlant& t, Windfall& out) const;
    void layDown(Windfall& f) const;
    void regrow(const StormBlow& b, Windfall& f, std::vector<Windfall>& out) const;
    void stormWrack(const StormDamage& s, i64 tx, i64 tz, std::vector<Windfall>& out) const;
    std::shared_ptr<const StormColumn> stormColumn(const Column& col, int level, i64 x0, i64 z0) const;
    void stampWindfall(MaterialId* ws, int level, i64vec3 originL, const Windfall& f) const;
    MaterialId windfallVoxel(const Windfall& f, const VoxelModel& m, vec3 q, float step, bool whole) const;
    static double passes(const Windfall& f, dvec2 foot, dvec2 me);
    static bool guarded(const TreeFallAsk& ask, const Windfall& f);
    std::shared_ptr<TreeFall> cutTreeFall(const Windfall& f, const TreeFallAsk& ask, int coarse = 0, int coarsest = 99) const; // levels tried
    void digRootPit(MaterialId* ws, int level, i64vec3 origin, const Column& col, const Windfall& f) const;
    mutable std::mutex stormMutex_, stormTileMutex_;
    std::shared_ptr<const StormDamage> storm_;
    mutable std::unordered_map<u64, std::shared_ptr<const std::vector<StormPlant>>> stormTrees_;
    mutable std::unordered_map<u64, std::pair<std::shared_ptr<const StormDamage>, std::shared_ptr<const StormTile>>> stormTiles_;

    const MaterialRegistry& mats_;
    const StructureLibrary& structures_;
    float voxelSize_;
    int levels_;
    int seed_;

    // Terrain parameters (stored in voxels unless noted).
    float seaLevel_, baseHeight_, continentalAmp_, hillAmp_, mountainAmp_, detailAmp_;
    float mountainStart_, mountainEnd_;
    float riverWidth_, riverValley_, riverDepth_;
    float cliffSlope_;
    float caveMinDepth_, caveFade_, cheeseThreshold_, tunnelWidth_;
    // Depth layers and regions (D-H2, Caves.cpp).
    std::vector<CaveLayer> caveLayers_;
    float layerWarp_ = 12.0f, layerBlend_ = 10.0f; // m
    struct Belt { // D-H9, meters
        bool enabled = false;
        int layer = 0, crust = 0; // the belt's layer; the closed one below it
        float fixed = 60.0f;      // layers above this depth do not move
        vec2 top{300.0f}, thickness{130.0f}; // smallest, largest
        float scale = 3200.0f;
        float plateKm = 45.0f, plateLift = 0.4f;
        float spotCellKm = 14.0f, spotKm = 1.2f, spotTop = 75.0f, spotChance = 0.5f;
        int windowCells = 10; // region cells per cell of the window grid
        float windowChance = 0.8f;
        vec2 windowRadius{9.0f, 14.0f};
        int lakeBlock = 4;        // regions that share a lava level
        float lakeShare = 0.55f, lakeRich = 3.0f, lakePoor = 0.35f; // share of blocks rich in lava, factors on its weight
        float bank = 16.0f;       // voxels
        float streamChance = 0.65f;
        double fallCell = 340.0;  // voxels
        float fallChance = 0.6f;
    } belt_;
    u64 instance_ = nextInstance(); // for thread-local memos
    Chasms chasms_;                 // D-H11
    vec2 chasmBelt_{0.0f};          // depth and thickness of the lava belt around a chasm (m), so its zones fit
    void placeChasms();
    static u64 nextInstance();
    float largeFromM_ = 1e9f;                       // shallowest depth (m) where the large cavern noise can matter
    float maxAffinityDepth_ = 0.0f;                 // deepest affinityDepth of any underground biome (m)
    dvec3 regionSize_{2200, 700, 2200};             // level-0 voxels
    float regionJitter_ = 0.85f, regionWarp_ = 300.0f; // warp in level-0 voxels
    dvec3 roomSize_[2] = {{240, 130, 240}, {460, 240, 460}}; // cells of the rooms (D-H5) per grid, level-0 voxels
    float roomJitter_ = 0.8f, roomWarp_ = 0.14f;             // warp relative to the cell
    std::vector<CaveFormType> formTypes_;              // D-H6
    std::vector<CaveSky> caveSkies_;                   // D-H7
    dvec3 formSize_{1500, 800, 1500};                  // cells of the forms (level-0 voxels)
    dvec3 netSize_{0.0};                               // cells of the passage net, 0 = none
    vec2 netChance_{0.8f, 0.6f}, netWidth_{8.0f, 20.0f}; // chance [sideways, up], half width (voxels)
    float formChance_ = 0.8f, formLink_ = 0.6f, formRoof_ = 80.0f;
    int caveMaxLevel_;

    NoiseField nCont_, nHills_, nMountMask_, nMount_, nRiver_, nTemp_, nHumid_, nDetail_, nStrata_;
    NoiseField nCheese_, nTunnelA_, nTunnelB_, nUgA_, nUgB_, nUgC_, nCheeseLarge_;
    NoiseField nTrail_, nOldPath_, nMud_, nGroundMask_;
    NoiseField nMassif_, nRidge_, nUpland_; // relief on the planet map (D-G24)
    NoiseField nTower_;                     // rock towers (D-G32)
    float trailWidth_ = 0, oldPathWidth_ = 0, mudDepth_ = 0; // voxels
    // Paths (D-G4): worn trails, cart ruts with puddles, loose stones, overgrown verges (voxels unless noted).
    float trailDepth_ = 0, rutDepth_ = 0, puddleDepth_ = 0, vergeWidth_ = 0, puddleShare_ = 0, stoneChance_ = 0;
    // Micro relief (D-G4): hollows and knolls below the hydrology grid (voxels).
    float reliefScale_ = 0, hollowDepth_ = 0, knollHeight_ = 0, reliefShare_ = 0;
    // Sorted samples of valueNoise3, to turn a share of the area into a noise threshold.
    std::vector<float> noiseQuantiles_;
    float clusterNorm_ = 1.0f, reliefThreshold_ = 1.0f;
    MaterialId pebbleMat_ = AIR;
    // Site conditions (D-G5), worldgen.json "site".
    float sandScale_ = 0, sandThreshold_ = 1.0f, terraceSand_ = 0.6f;
    float waterReach_ = 40.0f; // m: moisture from nearby water fades over this distance
    float wNear_ = 0.35f, wFlow_ = 0.25f, wAspect_ = 0.12f, wHumid_ = 0.6f, moistureBase_ = 0.15f;
    vec2 rockSlope_{0.55f, 1.0f};
    float ageScale_ = 260.0f; // voxels after load: size of forest stands of one age (D-G9)
    // Sunken old paths on slopes (D-G9): depth (voxels), slope range, width factor of the cut.
    bool grassKinks_ = true; // tall blades step sideways by whole voxels (off: straight, for thin blades, D-R17)
    float hollowWayDepth_ = 0.0f, hollowWayWidth_ = 1.7f;
    vec2 hollowWaySlope_{0.08f, 0.3f};
    // Moss on the north side of trunks, rocks and walls (D-G6), worldgen.json "moss".
    std::vector<u8> mossable_;             // per material: 1 = moss may grow on it
    MaterialId mossOn_ = AIR;              // moss material
    // Growth hanging from trees (D-H12): lichen beards, moss, lianas; amount from the site's moisture and mean temperature.
    struct Hanging {
        std::array<MaterialId, 3> m{AIR, AIR, AIR}; // strand, second tone (lianas: leaf), third tone (lianas: second leaf)
        vec2 length{2.0f, 10.0f};                   // voxels
        vec4 moisture{0.5f, 0.8f, 2.0f, 3.0f}, temperature{-50.0f, -40.0f, 60.0f, 70.0f}; // none, full, full, none (C)
        float share = 0.3f;                         // of the holds under the crown
        float count = 0.0f;                         // > 0: instead about this many on a middling tree
        bool leafy = false;
    };
    std::vector<Hanging> hanging_;
    std::array<u8, 3> hangStrength(const SiteInfo& s, double x, double z, float height, const Structure& host) const;
    void stampHanging(MaterialId* ws, int level, i64vec3 originL, const Placement& p) const;
    vec2 mossMoisture_{0.35f, 0.85f};      // moisture range from no moss to full strength
    float mossHeight_ = 18.0f;             // voxels above the anchor where moss fades out on trunks
    float mossTop_ = 0.5f, mossScale_ = 5.0f; // weight of upward faces; patch size (voxels)
    u8 mossStrength(const SiteInfo& s) const;
    void addCompanions(Column& col, const Placement& host, int level, const SiteInfo& site) const;
    // Density factor of a vegetation entry at (x, z): groups and gaps (mean 1).
    // Table mountains (D-G11, Mesas.cpp): part of the base terrain, see mesaHeight.
    struct MesaParams {
        bool enabled = false;
        double cellSize = 0;               // voxels
        float chance = 0;
        vec2 radius{0}, rise{0};           // voxels
        vec2 cliffShare{0.6f, 0.7f};       // share of the rise that is cliff (rest: talus apron)
        float cliffSlope = 2.5f, apronSlope = 0.55f; // rise per horizontal distance
        float ledge = 0;                   // voxels: height of the ledges in the cliff band (0 = smooth)
        float ragged = 0.22f;              // outline irregularity (share of the radius)
        float stretch = 1.6f;              // largest ratio of the long half axis to the radius
        vec2 temperature{-1, 2}, humidity{-1, 2}; // climate window at the centre (0..1)
        float minHeight = 0;               // voxels above sea level at the centre
        float maxMountain = 0.15f;         // no mesas inside mountain ranges
        float reach = 0;                   // voxels: largest distance from a centre that the mesa changes
    };
    struct Mesa {
        bool valid = false;
        dvec2 center{0.0};
        float radius = 0, rise = 0, top = 0, cliffDrop = 0, cliffWidth = 0, apronWidth = 0; // voxels
        vec2 axis{1, 0};  // direction of the long axis
        float elong = 1;  // long half axis = radius * elong, short = radius / elong
        u64 seed = 0;
    };
    MesaParams mesaParams_;
    mutable std::unordered_map<u64, std::unique_ptr<Mesa>> mesas_; // guarded by settlementMutex_
    void loadMesas(const nlohmann::json& m);
    bool mesaCandidate(i64 cx, i64 cz, dvec2& center, float& radius) const;
    const Mesa& mesa(i64 cx, i64 cz) const;
    float mesaHeight(double x, double z, float h) const;
    // Single landforms of the rock provinces (D-G33, Landforms.cpp).
    struct LandformParams { // lengths in voxels
        double volcanoCell = 0, drumlinCell = 0, holeCell = 0; // 0 = off
        float volcanoScale = 1, volcanoShare = 0;
        float maarShare = 0.4f, craterShare = 0.35f;
        vec2 coneRadius{0}, coneSlope{0}, maarRadius{0}, maarDepth{0}, maarRim{0};
        vec2 drumlinHeight{0}, drumlinLength{0}, drumlinWidth{0}; // width as share of the length
        float swarmScale = 1, swarmShare = 0;
        vec2 holeRadius{0}, holeDepth{0}; // depth as share of the radius
        float shaftShare = 0, holeScale = 1, holeShare = 0;
        float cityScale = 0, cityShare = 0;
        vec2 cityHeight{0}, cityBlock{0}, cityAlley{0};
    };
    struct Volcano {
        bool valid = false, maar = false;
        dvec2 center{0.0};
        float base = 0, radius = 0, height = 0, depth = 0, crater = 0, reach = 0;
        u64 seed = 0;
    };
    LandformParams landforms_;
    // Inselbergs (D-G54, Inselbergs.cpp). Lengths in m.
    struct InselbergParams {
        bool enabled = false;
        int dome = -1, foot = -1;       // biomes: on the rock, in the belt around its foot
        vec2 mean{14.0f, 18.5f};        // annual mean at sea level: none below, all above
        vec2 top{1300.0f, 2100.0f};     // height of the land where they end
        float fieldScale = 26000.0f, fieldShare = 0.5f;
        double cell = 2300.0, smallCell = 300.0;
        vec2 radius{75.0f, 640.0f}, steep{0.5f, 1.25f}, smallRadius{7.0f, 85.0f};
        float maxHeight = 390.0f, smallShare = 0.6f;
    } inselbergs_;
    enum class InselbergKind : u8 { None, Dome, Monolith, Koppie, Whaleback };
    enum class RockFace : u8 { None, Beds, Bare, Dark, Pale }; // the layers of the rock, or one massive stone in three colours
    struct InselbergBody {
        dvec2 center{0.0};
        float roll = 0, radius = 0, height = 0, turn = 0, stretch = 1;
        u64 key = 0;
    };
    struct Inselberg {
        float land = 0.0f;                // 0..1 land of inselbergs: its hills are worn down to a plain
        float height = 0.0f;              // m of rock above the plain
        float q = 9.0f;                   // 0 middle .. 1 foot
        float across = 0.0f;              // m around the rock, for what runs straight down its walls
        float cleft = 0.0f, scar = -1.0f; // in a cleft; above ~0.12 a sheet of rock has split off
        InselbergKind kind = InselbergKind::None;
    };
    void loadInselbergs(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex);
    float inselbergLand(const Raw& r, double x, double z) const;
    bool inselbergBody(i64 cx, i64 cz, InselbergBody& b) const;
    Inselberg inselbergAt(const Raw& r, double x, double z) const;
    float awayFromInselberg(const Raw& r, double x, double z) const; // 0 on the rock .. 1: sand, badlands and sinkholes keep off
    RockFace inselbergFace(const Inselberg& b, double x, double z) const;
    int inselbergBiome(const Raw& r, double x, double z) const; // -1 elsewhere
    std::vector<glm::dvec4> inselbergsNear(double x0, double z0, double x1, double z1) const; // x, z (voxels), radius, height (m, < 0 = monolith)
    // Coasts (D-G34, Coast.cpp). Depths in m, distances in km, sizes in m.
    struct CoastParams {
        bool enabled = false;
        float nearDepth = 26.0f, nearKm = 3.5f, edgeDepth = 150.0f, edgeKm = 32.0f, slopePerKm = 70.0f;
        vec2 width{0.5f, 1.7f};   // shelf width factor along the coasts
        float headlandScale = 2400.0f, stackCell = 85.0f, stackChance = 0.3f;
        vec2 duneHeight{3.0f, 11.0f};
        float warp = 1.0f;                      // factor on the displacement that gives the coasts bays and points (D-G38)
        vec2 cliffRange{0.3f, 2.6f};            // cliff height factor along the coasts, low and high stretches (D-G38)
        float cliffScale = 11000.0f, cliffMax = 260.0f;
        // Fjord coasts (D-G38): side valleys drowned up to fjordInland km from the sea, walls of fjordWall m.
        vec2 fjordWall{140.0f, 460.0f}, fjordDepth{60.0f, 260.0f};
        float fjordInland = 26.0f;
        // Islets in archipelago waters (D-G38): isletShare of the shallow sea bed, up to isletHeight m, low cays in warm seas.
        float isletShare = 0.13f, isletScale = 900.0f, isletHeight = 42.0f;
    };
    struct CoastForm {
        float cliff = 0.0f, dunes = 0.0f; // m; 0..1
        float cay = 0.0f;                 // 0..1 low sandy islands of warm seas (D-G38)
    };
    CoastParams coast_;
    int dunesBiome_ = -1, beachBiome_ = -1;
    void loadCoast(const nlohmann::json& def);
    CoastForm coastForm(double x, double z, const Raw& r) const;
    dvec2 shoreWarp(double x, double z) const;       // m: displaces the lookup in the planet map (D-G38)
    float drownValleys(const Raw& r, float h) const; // fjords (D-G38)
    float coastHeight(double x, double z, float h, const Raw& r) const;
    mutable std::unordered_map<u64, std::unique_ptr<Volcano>> volcanoes_; // guarded by settlementMutex_
    void loadLandforms(const nlohmann::json& def);
    bool volcanoCandidate(i64 cx, i64 cz, dvec2& center) const;
    const Volcano& volcano(i64 cx, i64 cz) const;
    bool inMaar(double x, double z) const;
    std::vector<std::pair<dvec3, bool>> volcanoesNear(double x0, double z0, double x1, double z1) const; // summit or crater, maar?
    float landforms(double x, double z, float h, const Raw& r, bool rivers = true) const; // single forms, then the great rivers
    float singleForms(double x, double z, float h, const Raw& r) const;
    // Great rivers (D-G47); h = ground without them. Level: water surface in voxels, -1e30 off their channels.
    bool greatRiverAt(double x, double z, float h, GreatRivers::Site& s, float minHalf = 0.0f) const;
    float greatRiverLevel(double x, double z, int step) const;
    bool lastGreatRiver(double x, double z, GreatRivers::Site& s) const; // of the column landforms() saw last on this thread
    std::unique_ptr<GreatRivers> greatRivers_;
    // Kinds of mires (Bogs.cpp, D-G48). Lengths in m.
    struct BogParams {
        bool enabled = false;
        int raised = -1, string = -1, palsa = -1, fen = -1, carr = -1, blanket = -1, gully = -1; // biomes
        float raisedHumidity = 1.7f;               // precipitation / dryness limit from which bogs live on rain alone
        float stringMean = 2.5f, palsaMean = -3.0f; // annual mean below which string bogs, palsas form
        vec2 dome{1.2f, 3.4f}, mound{1.2f, 3.6f}, gullyDepth{0.6f, 1.6f};
        int reed = -1, sedge = -1, sawSedge = -1, brownMoss = -1, moorGrass = -1, willow = -1, iris = -1, orchid = -1, island = -1; // of the large fens (D-G58)
    } bogs_;
    // Fens as landforms (Fens.cpp, D-G58): level basins of three sizes fed by ground water.
    struct Fen {
        bool valid = false;
        dvec2 center{0.0};
        float length = 1.0f, width = 1.0f, reach = 0.0f; // voxels: half axes, circle around everything it changes
        vec2 along{1.0f, 0.0f}, tilt{0.0f};              // direction of the long axis, slope of the floor
        float level = 0.0f;                              // voxels: floor at the centre
        float radius = 0.0f, range = 1.0f;               // m, of a circle of the same area; how far up and down the land is levelled
        float plain = 0.0f, fill = 0.0f;                 // m (largest only): land up to this height above the floor is levelled, valleys to this depth filled
        float lime = 0.0f;                               // 0..1: calcareous ground water
        u64 seed = 0;
    };
    struct FenSite {
        const Fen* fen = nullptr;
        float in = 0.0f;     // 0 at the outline, 1 well inside
        float floor = 0.0f;  // voxels
        float island = 0.0f; // 0..1: sandy rise
    };
    struct FenParams {
        bool enabled = false;
        u64 generation = 0;
        struct Grid {
            double cell = 0.0;                                // voxels
            float chance = 0.0f, slope = 0.0f, relief = 0.0f; // per cell; steepest floor; scatter of the land around it (voxels)
            float skew = 1.0f;                                // above 1: more small ones
            vec2 area{1.0f}, stretch{1.0f};                   // ha, length : width
        } grid[3];
        vec2 humidity{0.9f, 1.4f}; // precipitation / dryness limit: none .. full
        float minMean = 3.6f, startFree = 0.0f, boost = 2.5f;
        vec2 islands{1.2f, 4.0f}; // m above the peat
    } fens_;
    mutable std::unordered_map<u64, std::unique_ptr<Fen>> fenCache_; // guarded by settlementMutex_
    void loadFens(const nlohmann::json& def);
    const Fen& fenOf(int grid, i64 cx, i64 cz) const;
    Fen makeFen(int grid, i64 cx, i64 cz, u64 key) const;
    bool fenAt(double x, double z, FenSite& out) const;
    bool findFen(double x, double z, FenSite& out) const;
    void growThickets(MaterialId* ws, int level, const i64vec3& origin, const Column& col) const;
    float fenGround(double x, double z, float h, const Raw& r, float plain) const; // plain: flood plain of a great river, it stays
    bool fenMarsh(float* out, const float* h, i64 x0, i64 z0, int n, int step) const;
    int fenBiome(double x, double z, const FenSite& s, float inside, float* reedy = nullptr) const; // reedy: noise, high where it is wettest
    struct BogForm {
        int biome;
        float height, water; // voxels, water -1e30 outside pools
    };
    void loadBogs(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex);
    bool bogForm(const Raw& r, double x, double z, const Hydrology::Sample& hs, float h, BogForm& out) const; // false = plain wetland
    void blanketGullies(double x, double z, float slope, float& h, int& biome) const;
    // Badlands (DryLand.cpp, D-G49): forms raised on dry ground after the hydrology. Lengths in m.
    enum class DryPart : u8 { None, Slope, Wash, Dome, Pillar, Top };
    struct DryParams {
        bool enabled = false;
        int source = -1; // the climate biome that stands for all badlands
        int yardang = -1; // micro-biome with clay hulls shaped by the wind
        std::vector<std::array<int, 4>> parts; // per biome: micro-biome of the washes, domes, pillars, tops, -1 = the biome itself
        float basinScale = 1.0f, basinFrom = 2.0f; // voxels, threshold of the noise
        vec2 basinClimate{9.0f, 0.5f};             // up to this annual mean and dryness
        float patchy = 0.3f; // share of the local climate noise in their outline
        vec2 ridge{16, 64}, dome{8, 28}, pillar{17, 48}, butte{34, 125}, gorge{14, 48}; // heights, m
    } dry_;
    void loadDryLand(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex);
    float badlandShare(const Raw& r, float h) const;
    float dryBasin(const Raw& r, double x, double z) const; // 0..1: wide level basins of the cold deserts
    float dryForm(const Raw& r, double x, double z, float h, float waterDist, DryPart& part) const; // voxels above the ground
    int dryBiome(int biome, DryPart part) const;
    float yardangs(int biome, double x, double z, const LandMix& land) const; // voxels
    static float rainGullies(dvec2 at, vec2 gradient, float wave, int octaves, float depth, u64 seed); // m
    // Volcanic land (Volcanic.cpp, D-G49).
    struct GreatVolcano {
        dvec2 center{0.0};                       // m on the planet
        float radius = 0, height = 0, crater = 0; // m
        bool active = false;                     // young lava on its flanks
        u64 seed = 0;
    };
    struct VolcanicParams {
        bool enabled = false;
        int fresh = -1, old = -1, smooth = -1, ash = -1, cinder = -1; // biomes
        float share = 0.35f, provinceKm = 60.0f;
        vec2 thickness{2.5f, 8.0f}; // of a lava flow, m
        std::vector<GreatVolcano> great;
        std::vector<int> greatAt; // per cell, -1 = none
        int greatCells = 0;
        double greatSize = 1.0; // m around the planet
        float threshold() const { return 0.55f - 1.1f * share; }
    } volcanic_;
    struct Lava {
        float youth = 0.0f, height = 0.0f, edge = 0.0f; // 0..1, m of lava on the ground
        int kind = 0;                                   // 0 none, 1 old flow, 2 young and blocky, 3 young and smooth
    };
    void loadVolcanic(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex);
    const GreatVolcano* greatVolcano(double x, double z, float& q, vec2& dir) const;
    float greatVolcanoHeight(double x, double z, float h, float plain) const; // voxels
    float volcanicYouth(const Raw& r, double x, double z) const;
    Lava lavaAt(const Raw& r, double x, double z) const;
    int volcanicBiome(const Raw& r, double x, double z) const;
    float lavaForm(const Raw& r, double x, double z, float h, float waterDist) const; // voxels
    bool onYoungCone(double x, double z) const;
    struct RiverLand { // biomes along great rivers and on flat shores (RiverLand.cpp, D-G47), -1 without them
        int marsh = -1, delta = -1, bank = -1, bar = -1;
        std::vector<int> frozen;   // biomes that keep their own banks
        float marshShare = 0.0f;   // share of the coasts with tidal flats that lie sheltered enough for a marsh
    } riverLand_;
    float marshCoast(double x, double z, const Raw& r) const; // 0..1
    // Biome of a column near a great river (`s`) or on a flat shore (null), -1 = as the climate says. Voxels.
    int riverLandBiome(double x, double z, float h, float water, const Raw& r, const GreatRivers::Site* s, int biome) const;
    float crags(double x, double z, float h, const RockRelief& rock, float waterDist) const; // added on dry ground
    // Cold country (D-G45, ColdLand.cpp): valley glaciers with crevasses and moraines, patterned ground.
    struct ValleyIce { float ice = 0.0f, moraine = 0.0f; bool debris = false; }; // voxels
    struct Pattern { int biome = -1, edge = -1; float cell = 1.0f, width = 1.0f, depth = 0.0f; u64 salt = 0; }; // voxels; depth < 0 raises the border
    struct ColdParams {
        bool enabled = false;
        float thickness = 0.0f, width = 2.0f, moraine = 0.0f; // voxels, half width as a multiple of the valley floor, voxels
        vec2 warmest{2.5f, 7.0f}, rugged{0.4f, 0.6f};          // warmest month on the valley floor: full ice .. none; ruggedness
        int tongue = -1, till = -1, crack = -1;                // biomes: ice, moraine, crevasse
        float crackCell = 1.0f, crackShare = 1.0f;
        std::vector<Pattern> patterns;
    } cold_;
    void loadColdLand(const nlohmann::json& j, const std::function<int(const std::string&)>& biomeIndex);
    ValleyIce valleyIce(const Raw& r) const;
    float crevasse(const Raw& r, double x, double z, bool tongue) const;
    float polygonBorder(double x, double z, float cell, u64 salt) const;
    void coldForms(const Raw& r, double x, double z, float slope, float& h, int& biome) const;
    // Dune seas of hot deserts (D-G43, Dunes.cpp).
    struct DuneParams {
        bool enabled = false;
        std::vector<u8> withers;      // materials (moss, ivy, grass) that do not grow on places in the desert
        int biome = -1, stone = -1;   // sand and stone desert
        vec2 drift{0.0f};             // least and most sand against a place in the dunes (voxels)
        float fieldScale = 1.0f, threshold = 1.0f; // size (voxels) and noise level of the sand seas
        float warmFrom = 14.0f, dryTo = 0.42f;     // annual mean (deg C), precipitation / aridity limit
        float windAngle = 0.0f;
        vec2 ridge{1.0f, 0.0f}, dune{1.0f, 0.0f}, ripple{1.0f, 0.0f}; // wave length, height (voxels)
    } dunes_;
    void loadDunes(const nlohmann::json& j, int sandBiome);
    float duneSea(const Raw& r, double x, double z) const;
    float duneHeight(double x, double z, float sea, float shift = 0.0f) const;
    // Terrain as it is now, with the dunes `shift` voxels on their way (D-G51). Without a scope the dunes lie where they
    // began: for everything remembered per cell, whose answer must not depend on when it was asked for.
    struct SandScope {
        explicit SandScope(float shift);
        ~SandScope();
        float before;
    };
    static float scopeShift();
    float sandFree(double x, double z) const; // 0 at places, 1 where the dunes move freely
    std::atomic<float> sandShift_{0.0f}; // voxels
    std::atomic<float> waterStage_{0.0f}, waterMark_{0.0f}; // m (D-W51)
    std::atomic<float> seaRise_{0.0f}, seaMark_{0.0f};      // m (D-W55)
    MaterialId dryBed(MaterialId bed, bool mud, double x, double z, int step, bool& crack) const; // bed of a lake or brook that fell dry
    float sandDrift(int biome, i64 x, i64 z) const; // voxels of sand against a place there, 0 outside the desert
    // Sand on dry ground: thins out towards streams and lakes (waterDist in voxels).
    float dunesAt(const Raw& r, double x, double z, float waterDist, float* still = nullptr) const {
        const float sea = duneSea(r, x, z);
        if (sea <= 0.0f) return 0.0f;
        const float t = std::clamp((waterDist * voxelSize_ - 18.0f) / 80.0f, 0.0f, 1.0f); // (the distance ends at ~100 m)
        return dunesNow(x, z, sea * t * t * (3.0f - 2.0f * t), still);
    }
    // `still`: the height where the dunes began.
    float dunesNow(double x, double z, float sea, float* still) const;
    Result makeChunk(int level, i64vec3 cc, std::shared_ptr<const Column>& col, WaterState& made) const; // `made`: the water it was made with (D-W51, D-W55)
    float sinkholes(double x, double z, float amount) const;
    float rockCity(double x, double z, float amount) const;
    float vegetationFactor(const SurfaceBiome::Vegetation& v, double x, double z) const;
    float shareThreshold(float share) const;
    // Value noise in [-1, 1] at horizontal position (voxels) with feature size `scale` (voxels).
    static float vnoise(double x, double z, float scale, u64 seed);
    static float vnoiseTurned(double x, double z, float scale, u64 seed); // vnoise on a turned grid (D-G38)
    // Hollows and knolls (voxels) added to the terrain before the hydrology sees it.
    float relief(double x, double z, float h) const;
    // Kettle relief (D-G26): glacial hollows and channels in landscapes with `water.kettles` (lake districts, taiga).
    // Part of the base terrain, so both hydrologies see it; 0 without landscape regions (voxels, <= 0).
    float kettles(double x, double z) const;
    struct KettleParams {
        float scale = 0.0f, fine = 0.0f; // voxels: large and small hollows
        float threshold = 0.25f;         // noise tail that is lowered (share of the area)
        float stretch = 1.0f;            // channels: the large octave is stretched along a direction per region
    } kettle_;
    float kettleMax_ = 0.0f; // deepest kettle of any landscape type (voxels); 0 = off
    // Terrain height (voxels) before special biomes: base terrain + relief + hydrology (erosion, rivers, shores).
    float terrainAt(double x, double z) const;
    // Micro-biome (patch variant) of `biome` at (x, z), or `biome` itself.
    void patchWarp(double& x, double& z) const;
    int patchBiome(int biome, double x, double z, const LandMix& land, vec2 gradient, float position) const;
    // The biome a patch variant belongs to (itself for normal biomes).
    int akinBiome(int biome) const { const int b = rootBiome(biome); return surface_[b].akin >= 0 ? surface_[b].akin : b; } // D-G42
    int rootBiome(int biome) const { return surface_[biome].parent >= 0 ? surface_[biome].parent : biome; }

    std::vector<SurfaceBiome> surface_;
    std::vector<int> biomeOrder_; // by priority
    std::vector<UndergroundBiome> underground_;
    std::vector<VegLayer> layers_;
    std::vector<PoiDef> poiDefs_;
    std::unordered_map<int, std::vector<Footprint>> footprints_; // per structure used by a place, per variant
    std::vector<int> pathPoiTypes_;
    ShrinePlan portalShrines_; // D-G39
    WallDef wall_;             // D-G41
    MaterialId wallMoss_ = AIR, wallIvy_ = AIR;
    mutable std::mutex wallMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<WallSegment>> wallSegments_;
    std::vector<int> padPoiTypes_; // POI types with a pad (D-G15)

    // Villages
    double villageCell_ = 0;
    bool singleVillage_ = false; // only the village in singleCell_ exists (villages.single)
    i64vec2 singleCell_{0};
    std::string singleName_;     // its name (villages.singleName), "" = by seed
    float villageChance_ = 0, villageRadius_ = 0;
    int villageHousesMin_ = 3, villageHousesMax_ = 6;
    std::vector<int> villageBiomes_;
    int houseStructure_ = -1, wellStructure_ = -1, lampStructure_ = -1;
    float pathWidth_ = 0;

    // Landscape regions (D-G23): effects of each type, resolved from biomes.json "landscapes" -> types[].effects.
    struct LandFx {
        // Biome swaps: in patches covering `share` of the area (times the type's weight at the position), a climate
        // biome listed in `from` becomes `to` (forest -> meadow in open country, meadow -> forest in beech hills).
        struct Swap {
            std::vector<u8> from; // per surface biome
            int to = 0;
            float share = 0.0f, scale = 0.0f; // scale in voxels
            u64 seed = 0;
        };
        std::vector<Swap> swaps;
        float sandShare = -1.0f;                   // share of sand plains (< 0: worldgen.json site.sandShare)
        float age = 0.0f;                          // shift of the stand age (D-G9)
        WaterStyle water;                          // water style (D-G26)
        float kettles = 0.0f;                      // depth of glacial hollows (voxels, D-G26)
        std::vector<float> vegetation;             // density factor per structure
        std::vector<float> cover;                  // total density factor per vegetation layer
        std::vector<float> patch;                  // area factor per surface biome (micro-biome variants)
        std::vector<float> poi;                    // chance factor per POI type
        std::vector<float> stand;                  // weight factor per forest stand type (D-G31)
        std::vector<std::vector<SurfaceBiome::Vegetation>> add; // extra vegetation per surface biome
        bool changesVegetation = false;
    };
    std::shared_ptr<const LandscapeMap> land_;

    // Rock provinces (D-G32, Geology.cpp, worldgen.json "geology").
    struct RockType {
        std::vector<MaterialId> strata;
        float thickness = 25.0f, wave = 0.0f, fold = 0.0f, foldScale = 1.0f; // voxels
        float fault = 0.0f, faultScale = 1.0f; // voxels: throw of the faults and distance between them
        float cliffSlope = 1.0f;      // factor on the biome's cliffSlope: brittle rock shows on gentler slopes
        std::vector<MaterialId> beach;    // sand or shingle on its beaches (D-G34), empty = the biome's
        MaterialId stones[3] = {0, 0, 0}; // loose stones and boulders: replaces stone, stone_dark, stone_light
        RockRelief relief;
        bool lime = false;                // calcareous ground water (D-G58)
        bool badlands = false;            // biomes with their own rock (badlands) may stand here
        std::string badlandName;          // the badlands of this rock (D-G49)
        int badlandBiome = -1;
        float volcanoes = 0.0f;           // share of the volcano candidates on this rock (D-G33)
        float mesas = 0.0f;               // share of the table mountain candidates that stand on this rock (D-G11)
        float lakes = 1, ponds = 1, streams = 1, springs = 1, wet = 1, bog = 1, erosion = 1, talus = 1; // factors on the water style
    };
    struct RockForm {
        float wallAt = 0.42f, wallSlope = 2.2f, wallFray = 0.1f; // height on the slope, steepness and raggedness of the walls
        float benchStep = 240.0f, benchRiser = 0.3f, benchShare = 0.5f; // voxels; steep part of a step; share of hard layers
    };
    std::shared_ptr<const LandscapeMap> rockMap_;
    std::vector<RockType> rocks_;
    std::vector<RockType> beds_; // layers of biomes with "beds" (D-G49)
    std::vector<int> landRock_; // per landscape type: rock it stands on, -1 = the province's
    RockForm rockForm_;
    std::string badlandsAsName_;
    int volcanoRock_ = 0; // the first rock with volcanoes
    int badlandsAs_ = -1; // biome that replaces badlands on other rocks
    float contactScale_ = 600.0f, contactFray_ = 0.35f;
    void loadGeology(const nlohmann::json& def, const nlohmann::json& planetDef);
    void linkGeology();
    RockRelief rockRelief(const LandMix& m) const;
    int rockPick(const LandMix& m, double x, double z) const;
    float rockShift(const RockType& r, float strataNoise, double x, double z) const;
    // Beds of the local rock along one column, called with rising heights (D-G32): formations of uneven thickness, each
    // massive or divided into few or many beds of its main rock and a companion.
    struct Bedding {
        const RockType* rock = nullptr;
        double x = 0, z = 0;
        int step = 1;
        float lo = 1.0f, hi = 0.0f; // current formation
        i64 id = 0;
        int beds = 1;
        MaterialId main = 0, other = 0;
    };
    MaterialId bedAt(Bedding& b, float y) const;
    void rockColumns(Column& col, i64 x0, i64 z0, int step) const;

    // Forest stands (D-G31, Stands.cpp, biomes.json "stands"): mosaic of stands with a dominant species.
public:
    struct StandType {
        std::string name, label;
        float weight = 1.0f;
        SiteRule site;                // where this stand grows, evaluated at the stand's centre
        int dominant = -1;            // structure; the landscape region's factor of this species scales the weight
        std::vector<SurfaceBiome::Vegetation> trees; // the canopy: replaces the biome's own trees
        u32 layers = 0;               // vegetation layers used by `trees` (bits)
        std::vector<float> cover;     // density factor of the biome's other plants per layer
        std::vector<std::vector<float>> ground; // thresholds of the biome's ground patches, per surface biome
        float clearings = 1.0f;       // how much clearings thin out the trees (0 = closed canopy)
        float grass = 1.0f;           // grass density factor
        vec2 age{-1.0f};              // stand age range; x < 0: from the site at the centre
        vec3 mapColor{0.5f};
    };
    const std::vector<StandType>& standTypes() const { return standTypes_; }
    // Stand type at a position (level-0 voxels) in a surface biome, null outside stands. Pure, thread-safe.
    const StandType* standAt(double x, double z, int biome, float* age = nullptr) const;

private:
    static constexpr size_t MAX_STAND_SLOTS = 24;
    struct StandCell {
        u64 owner = 0, hash = 0;
        float age = 0.5f;
        u32 layers = 0;   // vegetation layers a stand here uses (bits), without micro-biomes
        float minNoise[MAX_STAND_SLOTS] = {}; // slots of a micro-biome: patch noise needed for it to grow here
        std::array<i16, MAX_STAND_SLOTS> type = [] { std::array<i16, MAX_STAND_SLOTS> a; a.fill(-1); return a; }(); // per slot (biome)
    };
    struct StandSlot {
        int biome;
        std::vector<int> types;
    };
    void loadStands(const nlohmann::json& def);
    const StandCell& standCell(double x, double z) const;
    bool standsMayUse(int layer, double x, double z) const; // cheap, before any terrain: can a stand here use the layer?
    std::vector<StandType> standTypes_;
    std::vector<StandSlot> standSlots_;
    std::vector<i8> standSlot_;      // per surface biome, -1 = no stands
    double standCell_ = 0.0;         // voxels
    float standWarp_ = 0.0f, standFray_ = 0.0f;
    vec2 standSize_{0.7f, 1.4f};
    u64 standInstance_ = 0;

    std::vector<LandFx> landFx_;
    std::vector<float> poiMaxFactor_; // largest chance factor of a POI type over all landscape types
    float sandShareDefault_ = 0.18f;
    template <class F> float landBlend(const LandMix& m, F&& f) const {
        float v = 0.0f;
        for (int i = 0; i < m.n; ++i) v += m.w[i] * f(landFx_[m.type[i]]);
        return v;
    }

    MaterialId water_, stone_, lavaDefault_;
    MaterialId stoneDark_ = 0, stoneLight_ = 0; // replaced by the local rock in loose stones (D-G32)
    MaterialId turfOf_ = 0; // replaced by the surface of the biome in "localGround" structures (D-G35)
    // Same look, different ice (D-W25): rivers and the sea freeze late, springs and caves never.
    MaterialId waterFlow_, waterWarm_;
    MaterialId floodSilt_ = AIR, mudDry_ = AIR, mudDryLight_ = AIR; // D-W51
    MaterialId surgeSand_ = AIR; // D-W55 // D-W51
    std::vector<u8> muddy_; // per material: a bed that cracks when it dries
    // Surface of the water in a column now (D-W51, D-W55, D-W56); c.water is the normal one.
    float waterNow(const Column& c, int ci) const {
        const WaterState now = waterState();
        return c.openSea ? c.water[ci] + now.sea / voxelSize_
               : c.stage ? (*c.stage)[ci].surface(c.water[ci], c.height[ci], now, seaLevel_, voxelSize_) : WaterStage::ebb(c.water[ci], seaLevel_, now.sea, voxelSize_);
    }
    MaterialId waterOf(const Column& c, int ci) const {
        return c.spring[ci] > 90 ? waterWarm_ : c.waterKind[ci] == 2 ? water_ : waterFlow_;
    }
    std::unique_ptr<Hydrology> hydro_;
    std::shared_ptr<const PlanetMap> planet_;
    dvec2 planetOrigin_{0.0}; // planet meters of world (0, 0)
    double planetNorth_ = -1.0; // planet z per world z (world -z is north)
    float climateDatum_ = 0.0f;  // meters
    float contScale_ = 1.0f;     // continental noise amplitude on the planet map
    float contFloor_ = -0.1f;    // lowest continental noise value on the planet map (no closed basins)
    // Climate -> biome axes (D-G20, worldgen.json planet.biomes)
    float climTempRef_ = 7.5f, climTempScale_ = 18.0f, climPrecipRef_ = 900.0f, climPrecipScale_ = 3.0f;
    float climNoise_ = 0.8f, climHumidNoise_ = 0.8f, lapseVox_ = 0.00065f; // lapse in deg C per voxel
    float treelineWarm_ = 10.0f, snowWarm_ = 1.0f, climBorder_ = 1.5f, snowPatchBand_ = 4.0f;
    int alpineBiome_ = -1, nivalBiome_ = -1, subalpineBiome_ = -1;
    float subalpineBand_ = 2.5f;   // deg C of the warmest month above the tree line: krummholz belt (D-G22)
    // Climate zones (D-G42): soft windows [lo, hi, soft] on annual mean, coldest and warmest month (deg C at the spot),
    // precipitation (mm/a), humidity (precipitation / aridity limit 20 T + 200), height above the sea (m), distance to the
    // coast inland (km). `scale` = patches in the soft edge (voxels).
    struct ClimateZone {
        vec3 mean{-1e3f, 1e3f, 1.5f}, coldest{-1e3f, 1e3f, 2.0f}, warmest{-1e3f, 1e3f, 2.0f}, precipitation{-1.0f, 1e6f, 200.0f};
        vec3 humidity{-1.0f, 1e6f, 0.15f}, aboveSea{-1e6f, 1e6f, 2.0f}, coastKm{-1e6f, 1e7f, 1.0f};
        float scale = 0.0f;
        u64 seed = 0;
    };
    std::vector<ClimateZone> zones_;
    float zoneWeight(const ClimateZone& z, const Raw& r, float t, float hReal) const; // 0..1, t = annual mean here
    std::vector<std::vector<std::pair<int, int>>> zonesOf_; // per biome: zone and the biome it becomes, first match wins
    std::vector<int> keepAlpine_;  // relative rock/snow biomes that stay above the tree line
    WaterMedium mediumByKind_[3];           // sea, river, lake
    std::vector<std::optional<WaterMedium>> mediumByCharacter_; // of the lake characters, first choice
    std::vector<std::optional<WaterMedium>> mediumBySea_;       // of the sea characters (D-U7)
    std::optional<WaterMedium> flood_;                          // rivers in flood (D-W51)
    std::optional<WaterMedium> abyss_;                          // deep sea medium, blended in by bed depth (D-U10)
    float abyssFrom_ = 0.0f, abyssTo_ = 1.0f;                   // voxels
    std::vector<std::optional<WaterMedium>> mediumByBiome_; // of the surface biomes, overrides the kind (not at sea)
    MaterialId riverbedMat_ = AIR, lakebedMat_ = AIR;
    UnderwaterDef uw_; // underwater.json (D-U1)
    MaterialId fallMat_ = AIR, fallMat2_ = AIR, foamMat_ = AIR; // waterfall curtain (+ streaks) and pool foam (D-G13)
    float curtainThick_ = 0.0f;                // voxels at level 0; at least one voxel of the level
    float fallPoiDrop_ = 1e9f;                 // voxels: falls at least this high are points of interest
    MaterialId springRimMat_ = AIR, springBedMat_ = AIR; // rim and bed rock of a karst spring pot (D-G14)
    float springPoiRadius_ = 1e9f;             // voxels: springs at least this wide are points of interest
    int wetlandBiome_ = -1, shoreBiome_ = -1, floodplainBiome_ = -1;
    float shoreHeight_ = 0, bogPoolDepth_ = 0, bogPoolSlope_ = 0.1f;
    float oceanDepthScale_ = 1.0f;

    // Caches (thread-safe).
    mutable std::mutex columnMutex_;
    mutable std::unordered_map<u64, std::pair<std::shared_ptr<const Column>, std::list<u64>::iterator>> columns_;
    mutable std::list<u64> columnLru_;
    mutable std::vector<PlantSlot> plantCells_ = std::vector<PlantSlot>(PLANT_CELLS); // D-G59
    mutable std::array<std::mutex, 256> plantMutex_;
    mutable std::mutex settlementMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<Village>> villages_;
    mutable std::unordered_map<u64, std::unique_ptr<Poi>> pois_;
    mutable std::unordered_map<u64, std::unique_ptr<CaveEntrance>> entrances_;
    mutable std::mutex formMutex_;
    mutable std::unordered_map<u64, dvec3> netNodes_;
    mutable std::unordered_map<u64, std::unique_ptr<CaveForm>> windows_; // shafts of the window grid (D-H9)
    mutable std::shared_mutex regionMutex_;
    mutable std::unordered_map<u64, RegionColumn> regionColumns_; // D-H8
    mutable std::unordered_map<u64, LavaFall> lavaFalls_;         // D-H10, by cell
    MaterialId lavaFallMat_ = AIR, magmaRock_ = AIR, obsidian_ = AIR;
    mutable std::unordered_map<u64, std::unique_ptr<std::vector<CaveForm>>> net_;
    mutable std::unordered_map<u64, CaveForm> formBases_;                       // by cell
    mutable std::unordered_map<u64, std::unique_ptr<std::vector<CaveForm>>> forms_; // with links, by cell
    mutable std::mutex roomMutex_;
    mutable std::unordered_map<u64, RoomPiece> roomPieces_; // by room hash
    std::vector<CavePlaceKind> placeKinds_;                 // D-H13
    std::vector<CavePattern> cavePatterns_;
    std::array<PlaceState, CavePlaceKind::STATES> placeStates_; // D-H29
    std::vector<PlaceGrowth> placeGrowth_;                      // per underground biome
    std::array<dvec3, 2> placeCell_{dvec3(300.0), dvec3(200.0)};
    std::array<float, 2> placeChance_{0.5f, 0.5f};
    mutable std::mutex placeMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<CavePlace>> cavePlaces_;
    CaveTrails trails_; // D-H30
    mutable std::mutex trailMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<Trail>> trailCache_; // by seed of the goal
    WonderSettings wonders_; // D-H17
    CaveShrineSettings caveShrines_; // D-H32
    mutable std::mutex caveShrineMutex_, caveStoneMutex_;
    mutable std::unordered_map<u64, PortalStone> caveStones_; // by id, target empty = none
    mutable std::unordered_map<u64, std::unique_ptr<CaveShrineCell>> caveShrineCells_;
    mutable std::once_flag caveShrineOnce_;
    mutable std::vector<std::pair<i64, i64>> caveShrinePairs_;
    mutable std::mutex wonderMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<WonderSite>> wonderCache_;
    int minePoi_ = -1; // type of the adits (D-H15)
    MineSettings mines_;
    mutable std::mutex mineMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<Mine>> mineCache_;
    int catacombPoi_ = -1; // type of the chapels (D-H21)
    CatacombSettings catacombs_;
    mutable std::unordered_map<u64, std::unique_ptr<Catacomb>> catacombCache_; // mineMutex_
    SeaCaveSettings seaCaves_; // D-H23
    mutable std::unordered_map<u64, std::unique_ptr<SeaCaveCell>> seaCaveCells_; // mineMutex_
    ChamberSettings chambers_; // D-H34
    mutable std::unordered_map<u64, std::unique_ptr<CaveChamber>> chamberCache_; // mineMutex_
    OreSettings ores_; // D-H25
    mutable std::mutex oreMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<OreCell>> oreCells_;
    mutable std::mutex shrineMutex_;
    mutable std::unordered_map<u64, std::unique_ptr<ShrineCell>> shrineCells_;                     // D-U9
    mutable std::mutex blueHoleMutex_;
    mutable std::unordered_map<u64, std::optional<BlueHole>> blueHoleCells_;                       // D-U18
    mutable std::unordered_map<u64, std::pair<bool, dvec2>> shrineCandidates_;
    mutable std::unordered_map<u64, std::unique_ptr<std::optional<std::pair<Placement, UnderwaterStone>>>> shrineChests_;
    // Cave entrance parameters (voxels unless noted).
    double waterEntranceCell_ = 0; // cell of the water entrances (D-H3), 0 = none
    float waterEntranceChance_ = 0;
    float waterEntranceWeights_[4] = {1, 1, 1, 1}; // ponor, swallet, lakeGrotto, siphon
    vec2 waterEntranceDepth_{0.0f};                // fall of the cave stream from the surface to its lake
    double entranceCell_ = 0;
    float entranceChance_ = 0;
    float entranceDepthMin_ = 0, entranceDepthMax_ = 0;
    float entranceWeights_[5] = {1, 1, 1, 1, 1};
    int oldTreeStructure_ = -1;
    MaterialId timberMat_ = AIR, rimMat_ = AIR, mossMat_ = AIR;
};

} // namespace vox
