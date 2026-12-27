#include "Inspector.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

namespace {

const char* faceName(ivec3 n) {
    if (n.y > 0) return "oben";
    if (n.y < 0) return "unten";
    if (n.x > 0) return "Ost (+x)";
    if (n.x < 0) return "West (-x)";
    if (n.z > 0) return "Sued (+z)";
    if (n.z < 0) return "Nord (-z)";
    return "-";
}

std::string surfaceLabel(const WorldGenerator& gen, const std::string& id) {
    for (int i = 0; i < gen.surfaceBiomeCount(); ++i)
        if (gen.surfaceBiome(i).name == id) return gen.surfaceBiome(i).label + " (" + id + ")";
    return id;
}

std::string undergroundLabel(const WorldGenerator& gen, const std::string& id) {
    for (int i = 0; i < gen.undergroundBiomeCount(); ++i)
        if (gen.undergroundBiomeInfo(i).name == id) return gen.undergroundBiomeInfo(i).label + " (" + id + ")";
    return id;
}

std::string waterLabel(const std::string& kind) {
    if (kind == "sea") return "Meer";
    if (kind == "river") return "Fluss";
    if (kind == "lake") return "See";
    return kind;
}

std::string groundLabel(const std::string& g) {
    if (g == "trail") return "Trampelpfad";
    if (g == "old path") return "alter Weg";
    if (g == "cobbles") return "Kopfsteinrest";
    if (g == "mud") return "Schlamm";
    if (g == "wallow") return "Suhle";
    return g;
}

std::string slotLabel(const MaterialRegistry& mats, u32 slot) {
    if (slot == 0) return "leer";
    if (slot == World::SLOT_MISSING) return "fehlt (groebere Ebene sichtbar)";
    if (slot & World::SLOT_UNIFORM) return "uniform " + mats.get(static_cast<MaterialId>(slot & 0xFFFFu)).name;
    return std::format("GPU-Record {}", slot - 1);
}

} // namespace

void Inspector::update(const InspectorContext& ctx) {
    if (pinned) return;
    const auto hit = ctx.world->raycast(ctx.eye, dvec3(ctx.forward), maxDistance / ctx.voxelSize);
    if (!hit) {
        target_.reset();
        return;
    }
    target_ = Target{hit->voxel, hit->normal, hit->distance, hit->material};
}

std::vector<std::string> Inspector::report(const InspectorContext& ctx) const {
    if (!target_) return {std::format("Kein Ziel im Umkreis von {:.0f} m (nur geladene Ebene-0-Chunks)", maxDistance)};
    return describe(ctx, *target_, true);
}

std::vector<std::string> Inspector::reportAt(const InspectorContext& ctx, i64vec3 voxel) const {
    bool loaded = false;
    const MaterialId m = ctx.world->voxel(voxel, &loaded);
    Target t{voxel, ivec3(0), glm::length(dvec3(voxel) + 0.5 - ctx.eye), m};
    auto lines = describe(ctx, t, false);
    if (!loaded) lines[1] = "Material: unbekannt (Ebene 0 hier nicht geladen, nur Generatordaten)";
    return lines;
}

std::vector<std::string> Inspector::describe(const InspectorContext& ctx, const Target& t, bool fromRay) const {
    const double vs = ctx.voxelSize;
    const MaterialRegistry& mats = *ctx.materials;
    std::vector<std::string> out;
    const dvec3 m = dvec3(t.voxel) * vs;
    out.push_back(std::format("Voxel {:.1f} {:.1f} {:.1f} m  (Voxel {} {} {}), Abstand {:.1f} m{}", m.x, m.y, m.z, t.voxel.x,
                              t.voxel.y, t.voxel.z, t.distance * vs,
                              fromRay ? std::string(", Flaeche ") + faceName(t.normal) : std::string()));
    const MaterialDef& def = mats.get(t.material);
    std::string kind = mats.isLiquid(t.material) ? "fluessig" : mats.isPlant(t.material) ? "Pflanze" : mats.isSolid(t.material) ? "fest" : "Luft";
    if (def.emissive > 0) kind += std::format(", leuchtet {:.1f}", def.emissive);
    if (def.nightGlow > 0) kind += std::format(", leuchtet nachts {:.1f}", def.nightGlow);
    out.push_back(std::format("Material: {} (#{}), {}", def.name, t.material, kind));

    if (probedVoxel_ != t.voxel) {
        probe_ = ctx.generator->probe(dvec3(t.voxel) + 0.5);
        structures_ = ctx.generator->structuresAt(t.voxel);
        probedVoxel_ = t.voxel;
    }
    {
        // Structures the voxel belongs to (D-T10). The world may differ from the model where something else won
        // (plants only fill air, edits) – then the model voxel is named.
        const StructureLibrary& lib = ctx.generator->structureLibrary();
        int shown = 0;
        for (const auto& h : structures_) {
            if (h.material == AIR || ++shown > 3) continue;
            const Structure& s = lib.get(h.placement.structure);
            const dvec3 a = dvec3(h.placement.anchor) * vs;
            std::string line = std::format("Struktur: {} (Variante {}/{}, Drehung {} Grad, Anker {:.1f} {:.1f} {:.1f} m, Modellvoxel {} {} {})",
                                           s.id, h.placement.variant + 1, s.variants.size(), h.placement.rotation * 90, a.x, a.y,
                                           a.z, h.local.x, h.local.y, h.local.z);
            if (h.material != t.material) line += ", im Modell: " + mats.get(h.material).name;
            out.push_back(line);
        }
        if (shown == 0) {
            int boxes = 0;
            for (const auto& h : structures_) boxes += h.material == AIR ? 1 : 0;
            out.push_back(boxes ? std::format("Struktur: keine (in {} Modellrahmen, dort Luft)", boxes) : "Struktur: keine");
        }
    }
    const WorldGenerator::Probe& p = probe_;
    const WorldGenerator& gen = *ctx.generator;
    std::string biome = "Biom: " + surfaceLabel(gen, p.surfaceBiome);
    if (p.climateBiome != p.surfaceBiome) biome += ", nach Klima: " + surfaceLabel(gen, p.climateBiome);
    biome += std::format("; Temperatur {:.2f}, Feuchte {:.2f}", p.temperature, p.humidity);
    out.push_back(biome);
    if (!p.landscape.empty()) out.push_back("Landschaft: " + p.landscape); // D-G23
    if (!p.rock.empty()) out.push_back("Gestein: " + p.rock); // D-G32
    if (!p.stand.empty()) out.push_back("Waldbestand: " + p.stand);        // D-G31
    std::string water = std::format("Oberflaeche {:.1f} m, Wasserspiegel {:.1f} m", p.surfaceY, p.waterY);
    if (!p.waterKind.empty()) water += " (" + waterLabel(p.waterKind) + ")";
    if (p.river > 0.01f) water += std::format(", Flusseinfluss {:.2f}", p.river);
    out.push_back(water);
    {
        const SiteInfo& st = p.site; // D-G5
        static const char* const SOILS[] = {"Lehm", "Sand", "Fels", "Torf"};
        std::string site = std::format("Standort: Bodenfeuchte {:.2f}, Boden {} (Sand {:.2f}, Fels {:.2f}, Torf {:.2f}), "
                                       "Exposition {:+.2f} (Nord +), Lage {:+.2f} (Kuppe +, Hangfuss -), Gefaelle {:.2f}, Abfluss {:.2f}",
                                       st.moisture, SOILS[static_cast<int>(st.soil) & 3], st.sand, st.rock, st.peat, st.north, st.position,
                                       st.slope, st.flow);
        if (st.waterDist < 1e8f) site += std::format(", Wasser {:.0f} m entfernt", st.waterDist);
        if (st.edge > 0.01f || st.scree > 0.01f) site += std::format(", Waldrand {:.2f}, Hangfuss {:.2f}", st.edge, st.scree);
        out.push_back(site);
    }
    if (!p.spot.empty()) out.push_back("Kleinstelle: " + p.spot);
    if (!p.ground.empty() || p.inVillage)
        out.push_back("Boden: " + (p.ground.empty() ? std::string("-") : groundLabel(p.ground)) + (p.inVillage ? ", im Dorf" : ""));
    std::string depth = p.depth >= 0 ? std::format("{:.1f} m unter der Oberflaeche", p.depth)
                                     : std::format("{:.1f} m ueber der Oberflaeche", -p.depth);
    if (!p.caveLayer.empty()) depth += ", Schicht: " + p.caveLayer;
    if (!p.undergroundBiome.empty()) depth += ", Untergrund: " + undergroundLabel(gen, p.undergroundBiome);
    if (!p.caveForm.empty()) depth += ", Raumform: " + p.caveForm;
    if (!p.chasm.empty()) depth += ", Schlund: " + p.chasm;
    if (!p.ore.empty()) depth += ", Vorkommen: " + p.ore;
    if (!p.cavePlace.empty()) depth += ", hier: " + p.cavePlace;
    if (!p.caveRoom.empty()) depth += ", Kammer: " + p.caveRoom;
    if (!p.caveEntrance.empty()) depth += ", Hoehleneingang: " + p.caveEntrance;
    out.push_back(depth);

    const World::ChunkDebug d0 = ctx.world->chunkDebug(0, t.voxel);
    const ivec3 inBrick(t.voxel.x - (d0.chunk.x * CHUNK_SIZE + d0.brick.x * BRICK_SIZE),
                        t.voxel.y - (d0.chunk.y * CHUNK_SIZE + d0.brick.y * BRICK_SIZE),
                        t.voxel.z - (d0.chunk.z * CHUNK_SIZE + d0.brick.z * BRICK_SIZE));
    out.push_back(std::format("Chunk {} {} {}, Brick {} {} {}, Voxel im Brick {} {} {}{}", d0.chunk.x, d0.chunk.y, d0.chunk.z,
                              d0.brick.x, d0.brick.y, d0.brick.z, inBrick.x, inBrick.y, inBrick.z,
                              d0.modified ? "  [bearbeitet]" : ""));
    for (int l = 0; l < ctx.world->settings().levels; ++l) {
        const World::ChunkDebug d = ctx.world->chunkDebug(l, t.voxel);
        std::string s = std::format("  L{} ({:g} m) Chunk {} {} {}: ", l, vs * (1 << l), d.chunk.x, d.chunk.y, d.chunk.z);
        if (!d.inBox) s += "ausserhalb der Box";
        else {
            s += slotLabel(mats, d.slot);
            if (d.loaded && !d.uniform)
                s += std::format(", {} dichte Bricks, Brick {} {} {} {}", d.denseBricks, d.brick.x, d.brick.y, d.brick.z,
                                 d.brickDense ? "dicht" : "uniform");
            else if (!d.loaded) s += ", noch nicht generiert";
        }
        out.push_back(s);
    }
    return out;
}

void Inspector::drawOutlines(const InspectorContext& ctx) const {
    if (!target_) return;
    const ImGuiIO& io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    const float tanHalf = std::tan(glm::radians(ctx.fovDeg) * 0.5f);
    const float aspect = w / std::max(1.0f, h);
    const float nearZ = 0.2f; // voxels
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    // Camera space (same basis as shaders/common.glsl cameraRay).
    auto toCam = [&](dvec3 p) {
        const vec3 r = vec3(p - ctx.eye);
        return vec3(glm::dot(r, ctx.right), glm::dot(r, ctx.up), glm::dot(r, ctx.forward));
    };
    auto toScreen = [&](vec3 c) {
        const float x = c.x / (c.z * tanHalf * aspect), y = c.y / (c.z * tanHalf);
        return ImVec2((x + 1.0f) * 0.5f * w, (1.0f - y) * 0.5f * h);
    };
    auto line = [&](dvec3 a, dvec3 b, ImU32 col, float thick) {
        vec3 ca = toCam(a), cb = toCam(b);
        if (ca.z < nearZ && cb.z < nearZ) return;
        if (ca.z < nearZ) ca = glm::mix(ca, cb, (nearZ - ca.z) / (cb.z - ca.z));
        if (cb.z < nearZ) cb = glm::mix(cb, ca, (nearZ - cb.z) / (ca.z - cb.z));
        dl->AddLine(toScreen(ca), toScreen(cb), col, thick);
    };
    auto box = [&](dvec3 lo, double size, ImU32 col, float thick) {
        const dvec3 hi = lo + size;
        const dvec3 c[8] = {{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z},
                            {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}};
        for (int i = 0; i < 4; ++i) {
            line(c[i], c[(i + 1) % 4], col, thick);
            line(c[i + 4], c[(i + 1) % 4 + 4], col, thick);
            line(c[i], c[i + 4], col, thick);
        }
    };
    const World::ChunkDebug d = ctx.world->chunkDebug(0, target_->voxel);
    const dvec3 chunkMin = dvec3(d.chunk * static_cast<i64>(CHUNK_SIZE));
    if (showNeighbors)
        for (int z = -1; z <= 1; ++z)
            for (int y = -1; y <= 1; ++y)
                for (int x = -1; x <= 1; ++x)
                    if (x || y || z) box(chunkMin + dvec3(x, y, z) * double(CHUNK_SIZE), CHUNK_SIZE, IM_COL32(80, 200, 255, 70), 1.0f);
    if (showChunk) box(chunkMin, CHUNK_SIZE, IM_COL32(80, 200, 255, 220), 2.0f);
    if (showBrick) box(chunkMin + dvec3(d.brick) * double(BRICK_SIZE), BRICK_SIZE, IM_COL32(255, 210, 60, 230), 1.5f);
    if (showVoxel) box(dvec3(target_->voxel), 1.0, IM_COL32(255, 255, 255, 255), 2.0f);
    // Model box of the structure the voxel belongs to (D-T10).
    if (showStructure && probedVoxel_ == target_->voxel && !structures_.empty() && structures_[0].material != AIR) {
        const Placement& p = structures_[0].placement;
        const VoxelModel& m = ctx.generator->structureLibrary().get(p.structure).variants[p.variant].mips[0];
        const ivec3 a = m.anchor(), sz = m.size();
        // Like WorldGenerator::stamp: rotate the first and last voxel index around the anchor (90-degree steps,
        // (x, z) -> (-z, x) per step), the box spans both plus one voxel.
        const auto rot = [&](ivec2 c) {
            for (int r = 0; r < (p.rotation & 3); ++r) c = ivec2(-c.y, c.x);
            return c;
        };
        const ivec2 c0 = rot(ivec2(-a.x, -a.z)), c1 = rot(ivec2(sz.x - 1 - a.x, sz.z - 1 - a.z));
        const dvec2 lo(glm::min(c0, c1)), hi = dvec2(glm::max(c0, c1)) + 1.0;
        const dvec3 b0(p.anchor.x + lo.x, p.anchor.y - a.y, p.anchor.z + lo.y);
        const dvec3 b1(p.anchor.x + hi.x, p.anchor.y - a.y + sz.y, p.anchor.z + hi.y);
        const dvec3 c[8] = {{b0.x, b0.y, b0.z}, {b1.x, b0.y, b0.z}, {b1.x, b0.y, b1.z}, {b0.x, b0.y, b1.z},
                            {b0.x, b1.y, b0.z}, {b1.x, b1.y, b0.z}, {b1.x, b1.y, b1.z}, {b0.x, b1.y, b1.z}};
        for (int i = 0; i < 4; ++i) {
            line(c[i], c[(i + 1) % 4], IM_COL32(255, 80, 220, 230), 2.0f);
            line(c[i + 4], c[(i + 1) % 4 + 4], IM_COL32(255, 80, 220, 230), 2.0f);
            line(c[i], c[i + 4], IM_COL32(255, 80, 220, 230), 2.0f);
        }
    }
}

void Inspector::draw(const InspectorContext& ctx) {
    if (!open) return;
    drawOutlines(ctx);
    // Right side below the minimap, so the crosshair area stays free.
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 10, 270), ImGuiCond_FirstUseEver, ImVec2(1, 0));
    ImGui::SetNextWindowBgAlpha(0.85f);
    if (!ImGui::Begin("Inspektor (F6)", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    ImGui::Checkbox("Festhalten", &pinned);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::SliderFloat("Reichweite", &maxDistance, 5.0f, 400.0f, "%.0f m");
    ImGui::Checkbox("Voxel", &showVoxel);
    ImGui::SameLine();
    ImGui::Checkbox("Brick", &showBrick);
    ImGui::SameLine();
    ImGui::Checkbox("Chunk", &showChunk);
    ImGui::SameLine();
    ImGui::Checkbox("Nachbar-Chunks", &showNeighbors);
    ImGui::SameLine();
    ImGui::Checkbox("Struktur", &showStructure);
    ImGui::Separator();
    if (target_) {
        const vec3 c = ctx.materials->get(target_->material).color;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float hgt = ImGui::GetTextLineHeight();
        auto enc = [](float v) { return std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f); };
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + hgt * 2, p.y + hgt),
                                                  ImGui::ColorConvertFloat4ToU32(ImVec4(enc(c.r), enc(c.g), enc(c.b), 1.0f)));
        ImGui::Dummy(ImVec2(hgt * 2, hgt));
        ImGui::SameLine();
        ImGui::TextUnformatted("Materialfarbe");
    }
    for (const std::string& line : report(ctx)) ImGui::TextUnformatted(line.c_str());
    if (targetStructure() >= 0 && ImGui::SmallButton("Im Strukturbrowser")) browseRequested = true;
    ImGui::TextDisabled("Umrisse: weiss Voxel, gelb Brick (0,8 m), blau Chunk (3,2 m), magenta Struktur | Konsole: inspect [x y z]");
    ImGui::End();
}

} // namespace game
