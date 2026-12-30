#pragma once
// In-game map: minimap (corner) and full-screen map (M) with layers, POIs, hover info and click-to-teleport.
//
// Map tiles (128 px, see world/WorldMap) are rendered by worker jobs and cached in one GPU atlas texture
// that ImGui draws from. Tiles are addressed by (layer params, zoom, tile x, tile z); zoom z means 2^z
// level-0 voxels per tile pixel. Missing tiles are drawn from a cached coarser tile until they arrive.
#include "Journey.hpp"
#include "DevData.hpp"
#include "WorldSearch.hpp"
#include "core/JobSystem.hpp"
#include "render/Renderer.hpp"
#include "render/VulkanContext.hpp"
#include "world/WorldGenerator.hpp"
#include "world/WorldMap.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace game {

using namespace vox;

class MapView {
public:
    MapView(VulkanContext& vk, Renderer& renderer, JobSystem& jobs, const WorldGenerator& gen);
    ~MapView();
    MapView(const MapView&) = delete;
    MapView& operator=(const MapView&) = delete;

    struct Frame {
        dvec3 player;                                // level-0 voxels (feet)
        vec3 forward;                                // camera forward
        const std::vector<PointOfInterest>* pois = nullptr;
        const std::vector<Bookmark>* bookmarks = nullptr;
    };
    struct Action {
        Destination to; // worked out in a job (D-G61)
        std::optional<Bookmark> bookmark; // set: go to this bookmark (camera and hour)
    };

    // Call once per frame inside the ImGui frame. Returns a teleport request from the full-screen map.
    // `minimap`: draw the corner minimap (hidden with the rest of the UI).
    std::optional<Action> draw(const Frame& frame, bool minimap);

    bool fullscreen() const { return fullscreen_; }
    void setFullscreen(bool open, const dvec3& player);
    bool minimapVisible() const { return minimap_; }
    // Visible tiles that are not ready yet, plus a running search (automated screenshots wait for 0).
    int missingTiles() const { return missingVisible_ + (search_.running() ? 1 : 0) + (poiQuery_ ? 1 : 0); }
    // Advances the search panel's search (D-T7); call once per frame, also without UI. Returns the teleport of
    // "Hinbringen" once the search found its target.
    std::optional<Action> updateSearch();
    // Starts the search panel's search (D-T7) for a target name or label; false if unknown.
    bool startSearch(const std::string& query, dvec3 from, float radiusKm, bool teleport);
    MapLayerParams& params() { return params_; }
    // The world was regenerated: drop all tiles and use the new generator (waits for running jobs).
    void setGenerator(const WorldGenerator& gen);
    void setViewRadius(double meters) { viewRadiusM_ = meters; vpp_ = 0; }
    // Personal settings (D-T8): layer, overlays, minimap, zoom, search target. Unknown or missing keys keep defaults.
    nlohmann::json settings() const;
    void applySettings(const nlohmann::json& j);

private:
    static constexpr int TILE = 128;
    static constexpr int ATLAS = 4096; // 1024 tiles, 64 MB
    static constexpr int SLOTS_PER_ROW = ATLAS / TILE;
    static constexpr int SLOTS = SLOTS_PER_ROW * SLOTS_PER_ROW;
    static constexpr int MAX_ZOOM = 14;
    static constexpr int MAX_UPLOADS = 16; // tiles per frame

    struct Key {
        u64 params;
        int zoom;
        i64 tx, tz;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        size_t operator()(const Key& k) const;
    };
    struct Tile {
        int slot = -1;
        bool ready = false;     // uploaded, can be drawn
        bool requested = false; // job submitted or result pending
        u64 lastUsed = 0;
    };
    struct Result {
        Key key;
        std::vector<u32> pixels;
    };
    // Shared with worker jobs; outlives the MapView if jobs are still queued.
    struct Shared {
        const WorldGenerator* gen;
        std::atomic<bool> alive{true};
        std::atomic<int> inFlight{0};
        std::mutex mutex;
        std::vector<Result> done;
    };
    struct Request {
        Key key;
        MapLayerParams params;
        float priority;
    };

    void recordUploads(VkCommandBuffer cmd, int frameSlot);
    void collectResults();
    void submitRequests();
    int allocateSlot();

    // Draws the map into a screen rectangle; center in level-0 voxels, scale in voxels per screen pixel.
    void drawTiles(ImDrawList* dl, ImVec2 p0, ImVec2 p1, dvec2 center, double vpp);
    void drawOverlays(ImDrawList* dl, ImVec2 p0, ImVec2 p1, dvec2 center, double vpp, const Frame& frame, bool labels);
    std::optional<Action> drawPanel(const Frame& frame);
    std::optional<Action> drawFullscreen(const Frame& frame);
    void drawMinimap(const Frame& frame);
    void refreshPois(dvec2 center, double radiusVox);
    void stopJobs();
    void drawSearch(const Frame& frame, std::optional<Action>& action);

    VulkanContext& vk_;
    const WorldGenerator* gen_;
    JobSystem& jobs_;
    std::shared_ptr<Shared> shared_;

    Image atlas_;
    Renderer& renderer_;
    int hookId_ = 0;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSet texture_ = VK_NULL_HANDLE;
    std::array<Buffer, GpuWorld::FRAMES> staging_;
    std::vector<std::pair<int, std::vector<u32>>> uploads_; // slot, pixels

    std::unordered_map<Key, Tile, KeyHash> tiles_;
    std::vector<int> freeSlots_;
    std::vector<Key> slotOwner_;
    std::vector<Request> requests_;
    u64 frame_ = 0;
    int missingVisible_ = 0;

    MapLayerParams params_;
    bool fullscreen_ = false;
    bool minimap_ = true;
    bool follow_ = true;
    bool showPois_ = true;
    bool showCaves_ = true; // cave entrances as their own markers (also with showPois_ off)
    bool showGrid_ = false;
    dvec2 center_{0};         // full-screen view center (level-0 voxels)
    double vpp_ = 0;          // full-screen voxels per screen pixel (0: from viewRadiusM_)
    double viewRadiusM_ = 600;
    double miniVpp_ = 8;      // minimap voxels per screen pixel
    float miniSize_ = 220;
    bool dragging_ = false;
    ImVec2 dragStart_{};

    GroundJobs ground_; // questions about land that may have to be worked out first run in jobs (D-G61)

    // Search for the nearest biome, micro-biome or place (D-T7).
    WorldSearch search_;
    std::vector<SearchTarget> targets_;
    int searchSel_ = 0;
    float searchRadiusKm_ = 5.0f;
    bool searchTeleport_ = false; // teleport as soon as the running search finds something
    std::optional<WorldSearch::Result> found_;
    std::string searchMsg_;

    std::vector<PointOfInterest> viewPois_;
    dvec2 poiCenter_{1e30};
    double poiRadius_ = 0;
    GroundJobs::Ref<std::vector<PointOfInterest>> poiQuery_;
    struct Hover {
        dvec2 at{1e30};
        MapLayerParams params;
        MapProbe probe;
    };
    Hover hover_; // the last answer
    GroundJobs::Ref<Hover> hoverQuery_;
};

} // namespace game
