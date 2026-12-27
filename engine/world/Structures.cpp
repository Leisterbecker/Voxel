#include "world/Structures.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <chrono>
#include <cmath>
#include <atomic>
#include <future>
#include <thread>
#include <nlohmann/json.hpp>
#include <stdexcept>

#define OGT_VOX_IMPLEMENTATION
#include <ogt_vox.h>

namespace vox {

namespace {

// Loads the first model of a MagicaVoxel file. MagicaVoxel is Z-up, we are Y-up.
VoxelModel loadVox(const std::string& file, MaterialRegistry& mats, const std::string& baseMaterial,
                   const nlohmann::json& paletteMap, float scale) {
    const std::vector<char> bytes = paths::readBinary(paths::asset(file));
    const ogt_vox_scene* scene =
        ogt_vox_read_scene(reinterpret_cast<const uint8_t*>(bytes.data()), static_cast<uint32_t>(bytes.size()));
    if (!scene || scene->num_models == 0) throw std::runtime_error("Invalid .vox file: " + file);
    const ogt_vox_model* model = scene->models[0];
    const ivec3 size(static_cast<int>(model->size_x), static_cast<int>(model->size_z), static_cast<int>(model->size_y));
    std::vector<MaterialId> dense(static_cast<size_t>(size.x) * size.y * size.z, AIR);
    MaterialId paletteToMat[256] = {};
    // Palette indices can be mapped to named materials; all others become color materials.
    for (int i = 1; i < 256; ++i)
        if (paletteMap.contains(std::to_string(i)))
            paletteToMat[i] = mats.id(paletteMap[std::to_string(i)].get<std::string>());
    for (uint32_t z = 0; z < model->size_z; ++z)
        for (uint32_t y = 0; y < model->size_y; ++y)
            for (uint32_t x = 0; x < model->size_x; ++x) {
                const uint8_t idx = model->voxel_data[x + y * model->size_x + z * model->size_x * model->size_y];
                if (idx == 0) continue;
                if (paletteToMat[idx] == 0) {
                    const ogt_vox_rgba c = scene->palette.color[idx];
                    auto lin = [](uint8_t v) {
                        const float f = v / 255.0f;
                        return f <= 0.04045f ? f / 12.92f : std::pow((f + 0.055f) / 1.055f, 2.4f);
                    };
                    paletteToMat[idx] = mats.addColorMaterial(baseMaterial, vec3(lin(c.r), lin(c.g), lin(c.b)));
                }
                // vox (x, y, z) -> ours (x, z, y)
                dense[x + static_cast<size_t>(z) * size.x + static_cast<size_t>(y) * size.x * size.y] = paletteToMat[idx];
            }
    ogt_vox_destroy_scene(scene);
    if (std::abs(scale - 1.0f) > 1e-4f) {
        // Model voxel size differs from the world's: nearest-neighbor resample (sample at voxel centers).
        const ivec3 ns = glm::max(ivec3(glm::round(vec3(size) * scale)), ivec3(1));
        std::vector<MaterialId> scaled(static_cast<size_t>(ns.x) * ns.y * ns.z, AIR);
        for (int z = 0; z < ns.z; ++z)
            for (int y = 0; y < ns.y; ++y)
                for (int x = 0; x < ns.x; ++x) {
                    const ivec3 s = glm::min(ivec3((vec3(x, y, z) + 0.5f) / scale), size - 1);
                    scaled[x + static_cast<size_t>(y) * ns.x + static_cast<size_t>(z) * ns.x * ns.y] =
                        dense[s.x + static_cast<size_t>(s.y) * size.x + static_cast<size_t>(s.z) * size.x * size.y];
                }
        return VoxelModel(ns, ivec3(ns.x / 2, 0, ns.z / 2), scaled);
    }
    const ivec3 anchor(size.x / 2, 0, size.z / 2);
    return VoxelModel(size, anchor, dense);
}

} // namespace

void StructureLibrary::load(const nlohmann::json& j, MaterialRegistry& materials, int levels, float voxelSize) {
    const auto start = std::chrono::steady_clock::now();
    size_t totalBytes = 0;
    struct PendingCompanion {
        size_t structure, index;
        std::string id;
    };
    std::vector<PendingCompanion> pendingCompanions;
    struct BakeJob {
        size_t structure;
        int variant;
        std::string generator; // empty: `model` is loaded from a .vox file
        nlohmann::json params;
        u64 seed;
        VoxelModel model;
    };
    std::vector<BakeJob> jobs;
    constexpr float ICICLE_LENGTH = 0.95f; // m, longest icicle (icicles.glsl)
    const MaterialId icicle = materials.id("icicle");
    for (const auto& def : j.at("structures")) {
        Structure s;
        s.id = def.at("id").get<std::string>();
        s.sink = static_cast<int>(std::lround(def.value("sink", 0.2f) / voxelSize));
        s.replaceSolid = def.value("replaceSolid", false);
        s.maxSlope = def.value("maxSlope", s.maxSlope);
        s.keepThin = def.value("keepThin", s.keepThin);
        s.nearWater = def.value("nearWater", false);
        s.localRock = def.value("localRock", false);
        s.localGround = def.value("localGround", false);
        s.settle = def.value("settle", 0.0f);
        s.icicles = def.value("icicles", 0.0f);
        if (def.contains("site")) s.site.parse(def["site"]);
        if (def.contains("cover")) {
            const auto& cv = def["cover"];
            s.cover.material = materials.id(cv.value("material", std::string("ivy")));
            s.cover.alt = materials.id(cv.value("alt", cv.value("material", std::string("ivy"))));
            s.cover.amount = cv.value("amount", 0.5f);
            s.cover.height = cv.value("height", 3.0f) / voxelSize;
            if (cv.contains("moisture")) s.cover.moisture = vec2(cv["moisture"][0].get<float>(), cv["moisture"][1].get<float>());
        }
        if (def.contains("companions"))
            for (const auto& c : def["companions"]) {
                Structure::Companion comp;
                pendingCompanions.push_back({structures_.size(), s.companions.size(), c.at("structure").get<std::string>()});
                comp.chance = c.value("chance", 1.0f);
                if (c.contains("count")) comp.count = ivec2(c["count"][0].get<int>(), c["count"][1].get<int>());
                if (c.contains("distance")) comp.distance = vec2(c["distance"][0].get<float>(), c["distance"][1].get<float>());
                comp.maxLevel = c.value("maxLevel", 1);
                s.companions.push_back(comp);
            }
        s.inWater = def.value("inWater", false);
        s.onWater = def.value("onWater", false);
        if (def.contains("waterDepth")) s.waterDepth = vec2(def["waterDepth"][0].get<float>(), def["waterDepth"][1].get<float>());
        {
            const std::string wb = def.value("waterBody", std::string("any"));
            s.waterBody = wb == "still" ? 1 : wb == "sea" ? 2 : wb == "river" ? 3 : 0;
        }
        const nlohmann::json params = def.value("params", nlohmann::json::object());
        if (def.contains("vox")) {
            VoxelModel m = loadVox(def["vox"].get<std::string>(), materials, def.value("material", "vox_default"),
                                   def.value("paletteMaterials", nlohmann::json::object()),
                                   def.value("voxelSize", 0.1f) / voxelSize);
            jobs.push_back({structures_.size(), 0, {}, {}, 0, std::move(m)});
        } else {
            const std::string gen = def.at("generator").get<std::string>();
            const int variants = def.value("variants", 1);
            const u64 seed = def.value("seed", static_cast<u64>(std::hash<std::string>{}(s.id)));
            for (int v = 0; v < variants; ++v) jobs.push_back({structures_.size(), v, gen, params, seed, {}});
        }
        {
            const std::string gen = def.value("generator", std::string());
            const auto is = [&](std::initializer_list<const char*> names) {
                return std::any_of(names.begin(), names.end(), [&](const char* n) { return gen == n; });
            };
            const float sway = is({"tree_conifer", "tree_pine"}) ? 0.7f
                               : gen.starts_with("tree_") || gen == "krummholz" ? 1.0f
                               : is({"bush", "bramble", "scent_shrub"}) ? 2.0f
                               : is({"palm_coconut", "palm_date", "palm_dwarf", "nipa", "bamboo", "paddle_herb"}) ? 1.0f
                               : is({"cypress", "olive", "stone_pine", "acacia_umbrella"}) ? 0.6f
                               : is({"herb_stalks", "iris", "papyrus", "pampas", "lotus", "giant_lily"}) ? 0.0f // their voxels bend (D-R4)
                               : is({"fern", "flower_clump", "reeds", "waterweed", "lily_pads", "mushrooms", "twigs"}) ? 0.0f
                                                                                                                      : -1.0f;
            s.sway = def.value("sway", sway);
            s.hanging = def.value("hanging", gen.starts_with("tree_") || gen == "snag" ? 1.0f : 0.0f);
        }
        byId_[s.id] = static_cast<int>(structures_.size());
        structures_.push_back(std::move(s));
    }

    // Bake all variants of all structures on a few worker threads (large landmarks take a while, D-G10): generator,
    // then the mip chain. Results go to fixed slots, so the outcome does not depend on the order.
    std::vector<StructureVariant> baked(jobs.size());
    std::vector<double> jobMs(jobs.size(), 0.0);
    std::atomic<size_t> next{0};
    auto worker = [&] {
        for (size_t i; (i = next.fetch_add(1)) < jobs.size();) {
            const auto t0 = std::chrono::steady_clock::now();
            BakeJob& job = jobs[i];
            VoxelModel base;
            if (!job.generator.empty()) {
                Rng rng(hashCombine(job.seed, static_cast<u64>(job.variant)));
                base = generators::generate(job.generator, rng, materials, job.params, voxelSize);
            } else {
                base = std::move(job.model);
            }
            if (!base.empty()) {
                StructureVariant& var = baked[i];
                var.mips.push_back(std::move(base));
                for (int l = 1; l < levels; ++l) var.mips.push_back(var.mips.back().downsample(structures_[job.structure].keepThin));
                // Icicles only in the finest level: they are thinner than a coarse voxel (D-W26).
                if (const float share = structures_[job.structure].icicles; share > 0.0f)
                    var.mips[0] = var.mips[0].withIcicles(icicle, static_cast<int>(std::lround(ICICLE_LENGTH / voxelSize)), share,
                                                          hashCombine(job.seed, 0x1C1C + static_cast<u64>(job.variant)));
            }
            if (structures_[job.structure].hanging > 0.0f && !baked[i].mips.empty()) {
                const VoxelModel& m = baked[i].mips[0];
                const ivec3 size = m.size(), foot = m.anchor();
                const int lowest = foot.y + static_cast<int>(1.8f / voxelSize);
                for (int z = 0; z < size.z; ++z)
                    for (int x = 0; x < size.x; ++x) {
                        if (hash2(x, z, 0x4A46) % 5 != 0) continue;
                        int free = 0;
                        for (int y = foot.y + structures_[job.structure].sink; y < size.y; ++y) {
                            if (m.get(x, y, z) == AIR) {
                                ++free;
                                continue;
                            }
                            if (free >= 4 && y > lowest) baked[i].hangs.push_back({x, y - 1, z, free});
                            free = 0;
                        }
                    }
            }
            jobMs[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
    };
    {
        const unsigned threads = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 16u));
        std::vector<std::future<void>> pool;
        for (unsigned t = 1; t < threads; ++t) pool.push_back(std::async(std::launch::async, worker));
        worker();
        for (auto& f : pool) f.get();
    }
    std::vector<double> structMs(structures_.size(), 0.0);
    for (size_t i = 0; i < jobs.size(); ++i) {
        Structure& s = structures_[jobs[i].structure];
        structMs[jobs[i].structure] += jobMs[i];
        StructureVariant& var = baked[i];
        if (var.mips.empty()) continue;
        const ivec3 sz = var.mips[0].size();
        const ivec3 an = var.mips[0].anchor();
        const int r = std::max({an.x, sz.x - an.x, an.z, sz.z - an.z});
        s.radiusMeters = std::max(s.radiusMeters, static_cast<float>(r) * voxelSize);
        for (const auto& m : var.mips) totalBytes += m.memoryBytes();
        s.variants.push_back(std::move(var));
    }
    for (const Structure& s : structures_)
        if (s.variants.empty()) throw std::runtime_error("Structure produced no voxels: " + s.id);
    for (const auto& pc : pendingCompanions) {
        const int i = index(pc.id);
        if (i < 0) throw std::runtime_error("Unknown companion structure '" + pc.id + "' of " + structures_[pc.structure].id);
        structures_[pc.structure].companions[pc.index].structure = i;
    }
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    size_t slowest = 0;
    for (size_t i = 1; i < structMs.size(); ++i)
        if (structMs[i] > structMs[slowest]) slowest = i;
    log::info("Baked {} structures in {:.0f} ms ({:.1f} MB; slowest {} {:.0f} ms of work)", structures_.size(), ms,
              totalBytes / 1048576.0, structures_.empty() ? "-" : structures_[slowest].id, structMs.empty() ? 0.0 : structMs[slowest]);
}

int StructureLibrary::index(const std::string& id) const {
    auto it = byId_.find(id);
    return it == byId_.end() ? -1 : it->second;
}

} // namespace vox
