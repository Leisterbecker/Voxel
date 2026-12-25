#include "StructureBrowser.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace game {

namespace {

ImU32 shade(const vec3& linear, float f) {
    auto enc = [&](float v) { return static_cast<int>(std::pow(std::clamp(v * f, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f + 0.5f); };
    return IM_COL32(enc(linear.r), enc(linear.g), enc(linear.b), 255);
}

bool contains(const std::string& text, const std::string& filter) {
    if (filter.empty()) return true;
    std::string a = text, b = filter;
    for (auto* s : {&a, &b})
        std::transform(s->begin(), s->end(), s->begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return a.find(b) != std::string::npos;
}

} // namespace

void StructureBrowser::select(int structure, int variant) {
    selected_ = structure;
    variant_ = variant;
    open = true;
    found_.reset();
    message_.clear();
}

void StructureBrowser::reset() {
    search_.cancel();
    previewGen_ = nullptr;
    found_.reset();
    message_.clear();
}

std::vector<std::string> StructureBrowser::list(const WorldGenerator& gen, const std::string& filter) {
    const StructureLibrary& lib = gen.structureLibrary();
    const double vs = gen.voxelSize();
    std::vector<std::pair<std::string, std::string>> rows;
    for (size_t i = 0; i < lib.count(); ++i) {
        const Structure& s = lib.get(static_cast<int>(i));
        if (!contains(s.id, filter)) continue;
        const ivec3 sz = s.variants.empty() ? ivec3(0) : s.variants[0].mips[0].size();
        rows.emplace_back(s.id, std::format("{:28} {:3} Var.  {:5.1f} x {:5.1f} x {:5.1f} m", s.id, s.variants.size(), sz.x * vs,
                                            sz.y * vs, sz.z * vs));
    }
    std::sort(rows.begin(), rows.end());
    std::vector<std::string> out;
    for (auto& [id, line] : rows) out.push_back(std::move(line));
    return out;
}

void StructureBrowser::buildPreview(const StructureBrowserContext& ctx) {
    previewGen_ = ctx.generator;
    previewStructure_ = selected_;
    previewVariant_ = variant_;
    front_ = {};
    side_ = {};
    voxels_ = 0;
    materials_.clear();
    const Structure& s = ctx.generator->structureLibrary().get(selected_);
    const VoxelModel& m = s.variants[variant_].mips[0];
    const ivec3 sz = m.size();
    // Front: looking along +z (nearest voxel with the smallest z), side: looking along +x. Darker with depth.
    const auto build = [&](View& v, int width, int depth, auto&& at) {
        v.width = width;
        v.height = sz.y;
        for (int y = 0; y < sz.y; ++y) {
            Run run{-1, -1, y, 0};
            for (int x = 0; x <= width; ++x) {
                ImU32 col = 0;
                if (x < width)
                    for (int d = 0; d < depth; ++d) {
                        const MaterialId mat = at(x, y, d);
                        if (mat == AIR) continue;
                        col = shade(ctx.materials->get(mat).color, 1.0f - 0.55f * static_cast<float>(d) / std::max(1, depth));
                        break;
                    }
                if (run.x0 >= 0 && (col != run.color || x == width)) {
                    run.x1 = x - 1;
                    v.runs.push_back(run);
                    run.x0 = -1;
                }
                if (col != 0 && run.x0 < 0) run = {x, x, y, col};
            }
        }
    };
    build(front_, sz.x, sz.z, [&](int x, int y, int d) { return m.get(x, y, d); });
    build(side_, sz.z, sz.x, [&](int x, int y, int d) { return m.get(d, y, x); });
    std::map<MaterialId, size_t> counts;
    for (int z = 0; z < sz.z; ++z)
        for (int y = 0; y < sz.y; ++y)
            for (int x = 0; x < sz.x; ++x)
                if (const MaterialId mat = m.get(x, y, z); mat != AIR) ++counts[mat];
    for (const auto& [mat, n] : counts) {
        materials_.emplace_back(ctx.materials->get(mat).name, n);
        voxels_ += n;
    }
    std::sort(materials_.begin(), materials_.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
}

void StructureBrowser::drawView(const View& v, float scale, float voxelSize) const {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(1.0f, v.width * scale), std::max(1.0f, v.height * scale));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(40, 44, 52, 255));
    for (const Run& r : v.runs)
        dl->AddRectFilled(ImVec2(p0.x + r.x0 * scale, p0.y + (v.height - 1 - r.y) * scale),
                          ImVec2(p0.x + (r.x1 + 1) * scale, p0.y + (v.height - r.y) * scale), r.color);
    // 1.8 m figure for scale, at the left edge.
    const float fig = 1.8f / voxelSize * scale;
    dl->AddLine(ImVec2(p0.x + 2, p0.y + size.y), ImVec2(p0.x + 2, p0.y + size.y - fig), IM_COL32(255, 80, 220, 255), 2.0f);
    ImGui::Dummy(size);
}

std::optional<dvec3> StructureBrowser::draw(const StructureBrowserContext& ctx) {
    std::optional<dvec3> teleport;
    // The search also finishes while the window is closed (result shown on reopening).
    if (search_.update()) {
        const WorldSearch::Result& r = search_.result();
        if (r.found) {
            found_ = r;
            message_ = std::format("{:.0f} m entfernt (x {:.0f}, z {:.0f})", r.distanceM, r.position.x * ctx.voxelSize,
                                   r.position.z * ctx.voxelSize);
        } else {
            found_.reset();
            message_ = std::format("Nicht im Umkreis von {:.0f} m", search_.maxRadiusM());
        }
    }
    if (!open) return teleport;
    const StructureLibrary& lib = ctx.generator->structureLibrary();
    if (selected_ >= static_cast<int>(lib.count())) selected_ = -1;
    ImGui::SetNextWindowSize(ImVec2(760, 520), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, 40), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0));
    if (!ImGui::Begin("Strukturbrowser", &open)) {
        ImGui::End();
        return teleport;
    }
    // Left: filtered list.
    ImGui::BeginChild("##list", ImVec2(250, 0), ImGuiChildFlags_Borders);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Filter (z. B. oak, ruin)", filter_, sizeof(filter_));
    std::vector<int> order(lib.count());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return lib.get(a).id < lib.get(b).id; });
    for (int i : order) {
        const Structure& s = lib.get(i);
        if (!contains(s.id, filter_)) continue;
        const std::string label = std::format("{}  ({})", s.id, s.variants.size());
        if (ImGui::Selectable(label.c_str(), i == selected_) && i != selected_) select(i, 0);
    }
    ImGui::EndChild();
    ImGui::SameLine();

    // Right: details of the selection.
    ImGui::BeginChild("##details", ImVec2(0, 0));
    if (selected_ < 0) {
        ImGui::TextDisabled("Struktur links auswählen (oder im Inspektor: \"Im Strukturbrowser\").");
    } else {
        const Structure& s = lib.get(selected_);
        variant_ = std::clamp(variant_, 0, static_cast<int>(s.variants.size()) - 1);
        if (previewGen_ != ctx.generator || previewStructure_ != selected_ || previewVariant_ != variant_) buildPreview(ctx);
        const double vs = ctx.voxelSize;
        const VoxelModel& m = s.variants[variant_].mips[0];
        const ivec3 sz = m.size(), a = m.anchor();
        ImGui::Text("%s", s.id.c_str());
        if (s.variants.size() > 1) {
            int v = variant_ + 1;
            ImGui::SetNextItemWidth(200);
            if (ImGui::SliderInt("Variante", &v, 1, static_cast<int>(s.variants.size()))) variant_ = v - 1;
        }
        ImGui::TextWrapped("Größe %.1f x %.1f x %.1f m (%d x %d x %d Voxel), Anker %d %d %d, %zu Voxel, %zu LOD-Stufen",
                           sz.x * vs, sz.y * vs, sz.z * vs, sz.x, sz.y, sz.z, a.x, a.y, a.z, voxels_, s.variants[variant_].mips.size());
        std::string props = std::format("Einsinken {:.2f} m, Radius {:.1f} m, Wind {:.2f}", s.sink * vs, s.radiusMeters, s.sway);
        if (s.replaceSolid) props += ", ersetzt Gelände";
        if (s.localRock) props += ", Gestein vor Ort";
        if (s.localGround) props += ", Boden vor Ort";
        if (s.inWater) props += ", im Wasser";
        if (s.onWater) props += ", auf dem Wasser";
        if (s.nearWater) props += ", am Wasser";
        if (!s.companions.empty()) props += std::format(", {} Begleiter", s.companions.size());
        if (s.cover.material != AIR) props += ", Efeu";
        if (s.hanging > 0) props += std::format(", Behang {:.1f}", s.hanging);
        ImGui::TextWrapped("%s", props.c_str());
        std::string mats = "Materialien:";
        for (size_t i = 0; i < std::min<size_t>(materials_.size(), 6); ++i) {
            const double share = 100.0 * materials_[i].second / std::max<size_t>(1, voxels_);
            mats += std::format(" {} {}{}", materials_[i].first, share < 1.0 ? std::string("< 1 %") : std::format("{:.0f} %", share),
                                i + 1 < std::min<size_t>(materials_.size(), 6) ? "," : "");
        }
        ImGui::TextWrapped("%s", mats.c_str());

        // Next occurrence around the player.
        if (search_.running()) {
            ImGui::Text("Suche ... %.0f / %.0f m", search_.searchedRadiusM(), search_.maxRadiusM());
            ImGui::SameLine();
            if (ImGui::SmallButton("Abbrechen")) {
                search_.cancel();
                message_ = "Abgebrochen";
            }
        } else {
            if (ImGui::Button("Nächstes Vorkommen")) {
                SearchTarget t{SearchTarget::Kind::Structure, selected_, s.id, s.id, {}};
                search_.start(*ctx.generator, t, ctx.player, 400.0);
                found_.reset();
                message_.clear();
            }
            if (found_ && search_.target().biome == selected_) {
                ImGui::SameLine();
                if (ImGui::Button("Teleport")) teleport = found_->position;
            }
        }
        if (!message_.empty() && search_.target().biome == selected_) {
            ImGui::SameLine();
            ImGui::TextUnformatted(message_.c_str());
        }

        // Front and side view, scaled to fit next to each other.
        ImGui::Separator();
        const float availW = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x;
        const float availH = std::max(80.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing());
        const float scale = std::min(availW / std::max(1, front_.width + side_.width), availH / std::max(1, sz.y));
        ImGui::BeginGroup();
        drawView(front_, scale, ctx.voxelSize);
        ImGui::TextDisabled("vorne");
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        drawView(side_, scale, ctx.voxelSize);
        ImGui::TextDisabled("seitlich (Strich: 1,8 m)");
        ImGui::EndGroup();
    }
    ImGui::EndChild();
    ImGui::End();
    return teleport;
}

} // namespace game
