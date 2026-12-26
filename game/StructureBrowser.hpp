#pragma once
// Structure browser (D-T10): every tree, rock, house and ruin of structures.json with its variants, size,
// materials and a front and side view, plus "next occurrence" around the player (WorldSearch) with teleport.
// Opened from the inspector (F6) or with `ui.structures 1`; `structures [filter]` lists them in the console.
#include "WorldSearch.hpp"

#include <imgui.h>

#include <optional>
#include <string>
#include <vector>

namespace game {

using namespace vox;

struct StructureBrowserContext {
    const WorldGenerator* generator = nullptr;
    const MaterialRegistry* materials = nullptr;
    float voxelSize = 0.1f;
    dvec3 player{0}; // level-0 voxels
};

class StructureBrowser {
public:
    explicit StructureBrowser(JobSystem& jobs) : search_(jobs) {}

    bool open = false;
    void select(int structure, int variant);
    // Window (inside the ImGui frame); returns a teleport target (level-0 voxels on the ground).
    std::optional<dvec3> draw(const StructureBrowserContext& ctx);
    // The generator is replaced: stop the search, rebuild the preview.
    void reset();

    // Console: one line per structure whose id contains `filter`.
    static std::vector<std::string> list(const WorldGenerator& gen, const std::string& filter);

private:
    struct Run {
        int x0, x1, y; // voxel columns x0..x1 in row y (y up)
        ImU32 color;
    };
    struct View {
        int width = 0, height = 0;
        std::vector<Run> runs;
    };
    void buildPreview(const StructureBrowserContext& ctx);
    void drawView(const View& v, float scale, float voxelSize) const;

    WorldSearch search_;
    char filter_[64] = {};
    int selected_ = -1, variant_ = 0;
    // Preview of (structure, variant) for one generator.
    const WorldGenerator* previewGen_ = nullptr;
    int previewStructure_ = -1, previewVariant_ = -1;
    View front_, side_;
    size_t voxels_ = 0;
    std::vector<std::pair<std::string, size_t>> materials_; // most frequent first
    std::optional<WorldSearch::Result> found_;
    std::string message_;
};

} // namespace game
