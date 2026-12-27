// Forest stands (D-G31, biomes.json "stands"): a forest is a mosaic of stands of 60-400 m, each with one dominant tree
// species (60-90 %), companions, one age and its own density, undergrowth and ground cover - like real forests, where a
// beech hall borders on a spruce plantation or a birch thicket. Which kind of stand grows somewhere follows from the
// site at its centre (soil, moisture, aspect, age) and from the landscape region. Only with landscape regions (planet map).
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <stdexcept>

namespace vox {

namespace {
vec2 readVec2(const nlohmann::json& j, const char* key, vec2 fallback) {
    return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) : fallback;
}
} // namespace

void WorldGenerator::loadStands(const nlohmann::json& def) {
    if (!land_ || !def.value("enabled", true)) return;
    const double toVox = 1.0 / voxelSize_;
    static std::atomic<u64> instances{0};
    standInstance_ = ++instances;
    standCell_ = def.value("cellSize", 170.0) * toVox;
    standWarp_ = def.value("warp", 0.22f) * static_cast<float>(standCell_);
    standFray_ = def.value("fray", 3.0f) / voxelSize_;
    standSize_ = readVec2(def, "sizeRange", vec2(0.7f, 1.4f));

    const auto structure = [&](const std::string& id) {
        const int i = structures_.index(id);
        if (i < 0) throw std::runtime_error("stands: unknown structure " + id);
        return i;
    };
    const auto layer = [&](const std::string& name) {
        for (size_t i = 0; i < layers_.size(); ++i)
            if (layers_[i].name == name) return static_cast<int>(i);
        throw std::runtime_error("stands: unknown vegetation layer " + name);
    };
    // Trees of the biomes that a stand replaces by its own mix (waterside and edge trees stay).
    std::vector<u8> replaced(structures_.count(), 0);
    for (const auto& t : def.at("trees")) replaced[structure(t.get<std::string>())] = 1;
    for (SurfaceBiome& b : surface_)
        for (auto& v : b.vegetation) v.standTree = replaced[v.structure] && v.clearing;

    standSlot_.assign(surface_.size(), -1);
    for (const auto& t : def.at("types")) {
        StandType st;
        st.name = t.at("name").get<std::string>();
        st.label = t.value("label", st.name);
        st.weight = t.value("weight", 1.0f);
        if (t.contains("site")) st.site.parse(t["site"]);
        if (t.contains("dominant")) st.dominant = structure(t["dominant"].get<std::string>());
        st.clearings = t.value("clearings", 1.0f);
        st.grass = t.value("grass", 1.0f);
        st.age = readVec2(t, "age", vec2(-1.0f));
        if (t.contains("mapColor")) {
            const u32 c = static_cast<u32>(std::stoul(t["mapColor"].get<std::string>().substr(1), nullptr, 16));
            st.mapColor = vec3((c >> 16) & 255, (c >> 8) & 255, c & 255) / 255.0f;
        }
        st.cover.assign(layers_.size(), 1.0f);
        if (t.contains("cover"))
            for (const auto& [k, v] : t["cover"].items()) st.cover[layer(k)] = v.get<float>();
        for (const auto& v : t.at("trees")) {
            const int li = layer(v.value("layer", std::string("large"))), si = structure(v.at("structure").get<std::string>());
            SurfaceBiome::Vegetation veg{li, si, v.at("density").get<float>()};
            veg.clusterScale = v.value("cluster", 40.0f) / voxelSize_;
            veg.clump = v.value("clump", 0.15f);
            veg.seed = hashCombine(static_cast<u64>(si) * 0x9E37 + static_cast<u64>(li), 0xC3u);
            veg.clearing = v.value("clearing", true);
            if (v.contains("site")) veg.site.parse(v["site"]);
            st.trees.push_back(veg);
            st.layers |= 1u << li;
            double needed = structures_.get(si).radiusMeters * toVox + 2.0;
            for (const auto& comp : structures_.get(si).companions)
                needed = std::max(needed, (comp.distance.y + structures_.get(comp.structure).radiusMeters) * toVox + 2.0);
            layers_[li].maxRadius = std::max(layers_[li].maxRadius, needed);
        }
        for (const auto& b : t.at("biomes")) {
            int bi = -1;
            for (size_t i = 0; i < surface_.size(); ++i)
                if (surface_[i].name == b.get<std::string>()) bi = static_cast<int>(i);
            if (bi < 0) throw std::runtime_error("stands: unknown biome " + b.get<std::string>());
            if (standSlot_[bi] < 0) {
                standSlot_[bi] = static_cast<i8>(standSlots_.size());
                standSlots_.push_back({bi, {}});
                if (standSlots_.size() > MAX_STAND_SLOTS) throw std::runtime_error("stands: too many biomes");
            }
            standSlots_[standSlot_[bi]].types.push_back(static_cast<int>(standTypes_.size()));
        }
        // Ground patches of the biome (litter, moss) cover another share of the ground in this stand.
        st.ground.resize(surface_.size());
        const nlohmann::json ground = t.value("ground", nlohmann::json::object());
        for (size_t i = 0; i < surface_.size(); ++i)
            for (const auto& gp : surface_[i].groundPatches) {
                const float f = ground.value(mats_.get(gp.material).name, 1.0f);
                st.ground[i].push_back(f == 1.0f ? gp.threshold : shareThreshold(std::min(gp.share * f, 0.95f)));
            }
        standTypes_.push_back(std::move(st));
    }
    // Landscape regions prefer some stands: by the species factor of the dominant tree and directly ("stands").
    for (int t = 0; t < land_->typeCount(); ++t) {
        const nlohmann::json e = land_->type(t).effects.value("effects", nlohmann::json::object());
        LandFx& fx = landFx_[t];
        fx.stand.assign(standTypes_.size(), 1.0f);
        for (size_t i = 0; i < standTypes_.size(); ++i)
            if (standTypes_[i].dominant >= 0) fx.stand[i] = fx.vegetation[standTypes_[i].dominant];
        if (e.contains("stands"))
            for (const auto& [k, v] : e["stands"].items()) {
                bool found = false;
                for (size_t i = 0; i < standTypes_.size(); ++i)
                    if (standTypes_[i].name == k) fx.stand[i] *= v.get<float>(), found = true;
                if (!found) throw std::runtime_error("landscapes: unknown stand " + k);
            }
    }
    // Giants: single veterans grow anywhere with a small chance, whole stands of them only in primeval forest. Most
    // candidates outside fail their roll against this bound before any terrain is computed.
    const auto most = [&](const SurfaceBiome::Vegetation& v) {
        const SiteRule &a = structures_.get(v.structure).site, &b = v.site;
        const float cl = (1.0f - v.clump) + v.clump / clusterNorm_;
        return v.density * cl * (a.active ? std::max(a.inside, a.outside) : 1.0f) * (b.active ? std::max(b.inside, b.outside) : 1.0f);
    };
    for (size_t li = 0; li < layers_.size(); ++li) {
        if (layers_[li].keepClear <= 0.0) continue;
        float bound = 0.0f;
        for (const SurfaceBiome& b : surface_) {
            float sum = 0.0f;
            for (const auto& v : b.vegetation) sum += v.layer == static_cast<int>(li) ? most(v) : 0.0f;
            bound = std::max(bound, sum);
        }
        for (const StandSlot& slot : standSlots_) {
            if (surface_[slot.biome].parent >= 0 || !surface_[slot.biome].special.empty()) continue; // see standsMayUse
            for (int t : slot.types) {
                float sum = 0.0f;
                for (const auto& v : standTypes_[t].trees) sum += v.layer == static_cast<int>(li) ? most(v) : 0.0f;
                bound = std::max(bound, sum);
            }
        }
        layers_[li].maxDensity = bound * 1.5f; // landscape regions shift the mix a little
    }
    log::info("Forest stands: {} types in {} biomes", standTypes_.size(), standSlots_.size());
}

const WorldGenerator::StandCell& WorldGenerator::standCell(double x, double z) const {
    // Nearest stand centre by weighted distance (large and small stands side by side), with a meandering border.
    const double wx = x + standWarp_ * vnoise(x, z, static_cast<float>(standCell_ * 0.45), 0x57A1) + standFray_ * vnoise(x, z, 12.0f / voxelSize_, 0x57A3);
    const double wz = z + standWarp_ * vnoise(x, z, static_cast<float>(standCell_ * 0.45), 0x57A2) + standFray_ * vnoise(x, z, 12.0f / voxelSize_, 0x57A4);
    const i64 ci = static_cast<i64>(std::floor(wx / standCell_)), cj = static_cast<i64>(std::floor(wz / standCell_));
    double best = 1e300, bx = 0, bz = 0;
    u64 bh = 0;
    for (i64 j = cj - 2; j <= cj + 2; ++j)
        for (i64 i = ci - 2; i <= ci + 2; ++i) {
            const u64 h = hash3(i, 0x57A, j, static_cast<u64>(seed_));
            const double px = (static_cast<double>(i) + 0.5 + 0.7 * (hashToFloat(hashCombine(h, 1)) - 0.5)) * standCell_;
            const double pz = (static_cast<double>(j) + 0.5 + 0.7 * (hashToFloat(hashCombine(h, 2)) - 0.5)) * standCell_;
            const double s = standSize_.x * std::pow(standSize_.y / standSize_.x, hashToFloat(hashCombine(h, 3)));
            const double d = ((px - wx) * (px - wx) + (pz - wz) * (pz - wz)) / (s * s);
            if (d < best) best = d, bh = h, bx = px, bz = pz;
        }
    // What grows there is a pure function of the centre: small per-thread cache, no lock.
    thread_local std::array<StandCell, 256> cache;
    StandCell& c = cache[bh & 255];
    if (c.owner == standInstance_ && c.hash == bh) return c;
    c = StandCell{};
    c.owner = standInstance_, c.hash = bh;
    const SandScope still(0.0f); // remembered (D-G51)
    const Raw raw = sampleRaw(bx, bz);
    const SiteInfo si = site(raw, compose(raw, bx, bz, false), bx, bz);
    c.age = si.age;
    const float high = std::max(raw.planet, 0.0f) * voxelSize_, mean = raw.tSea - lapseVox_ * std::max(raw.planet, 0.0f);
    for (size_t k = 0; k < standSlots_.size(); ++k) {
        const auto& types = standSlots_[k].types;
        if (const SurfaceBiome& sb = surface_[rootBiome(standSlots_[k].biome)]; !sb.special.empty() && // no jungle in the cold, no arolla pines in the lowland (D-G43)
            (mean < sb.standMean.x || mean > sb.standMean.y || high < sb.standAbove)) continue;
        float w[64], sum = 0.0f;
        const size_t n = std::min<size_t>(types.size(), 64);
        for (size_t t = 0; t < n; ++t) {
            const StandType& st = standTypes_[types[t]];
            float f = st.weight * st.site.factor(si);
            if (raw.land.n) f *= landBlend(raw.land, [&](const LandFx& fx) { return fx.stand[types[t]]; });
            sum += w[t] = std::max(f, 0.0f);
        }
        float r = hashToFloat(hashCombine(bh, 0x10 + k)) * sum;
        for (size_t t = 0; t < n && sum > 0.0f; ++t) {
            if (w[t] <= 0.0f) continue;
            c.type[k] = static_cast<i16>(types[t]); // the last positive one catches rounding
            if ((r -= w[t]) < 0.0f) break;
        }
        if (c.type[k] < 0) continue;
        // A stand of a micro-biome (primeval forest) counts only where a patch of it can be.
        const int b = standSlots_[k].biome;
        if (surface_[b].parent >= 0) {
            c.minNoise[k] = 2.0f;
            for (const auto& p : surface_[surface_[b].parent].patches)
                if (p.biome == b) {
                    const float f = raw.land.n ? landBlend(raw.land, [&](const LandFx& fx) { return fx.patch[b]; }) : 1.0f;
                    c.minNoise[k] = shareThreshold(p.share * f) - p.steep - 0.25f;
                }
        } else {
            c.layers |= standTypes_[c.type[k]].layers;
        }
    }
    return c;
}

bool WorldGenerator::standsMayUse(int layer, double x, double z) const {
    if (standTypes_.empty()) return false;
    const StandCell& c = standCell(x, z);
    if (c.layers >> layer & 1 && layers_[layer].keepClear <= 0.0) return true;
    for (size_t k = 0; k < standSlots_.size(); ++k) {
        const int b = standSlots_[k].biome;
        if (!surface_[b].special.empty() && c.type[k] >= 0 && standTypes_[c.type[k]].layers >> layer & 1) return true; // forest giants (D-G43)
        if (surface_[b].parent < 0 || c.type[k] < 0 || !(standTypes_[c.type[k]].layers >> layer & 1)) continue;
        for (const auto& p : surface_[surface_[b].parent].patches)
            if (p.biome == b && vnoise(x, z, p.scale, p.seed) >= c.minNoise[k]) return true;
    }
    return false;
}

const WorldGenerator::StandType* WorldGenerator::standAt(double x, double z, int biome, float* age) const {
    if (standTypes_.empty() || standSlot_[biome] < 0) return nullptr;
    const StandCell& c = standCell(x, z);
    const int t = c.type[standSlot_[biome]];
    if (t < 0) return nullptr;
    const StandType& st = standTypes_[t];
    if (age) *age = st.age.y >= 0.0f ? glm::mix(st.age.x, st.age.y, hashToFloat(hashCombine(c.hash, 9))) : c.age;
    return &st;
}

} // namespace vox
