#include "world/FarField.hpp"

#include "core/Profiler.hpp"
#include "world/Planet.hpp"
#include "world/RegionalWater.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <map>

namespace vox {

// What the biomes look like from kilometres away, per landscape type and biome: the leaves of the trees that shape the canopy, how much of the ground
// they cover and how high they stand.
std::vector<WorldGenerator::FarLook> WorldGenerator::farLooks() const {
    std::vector<FarLook> out((landFx_.size() + 1) * surface_.size());
    std::map<int, std::pair<MaterialId, float>> known; // structure -> leaves, height (m)
    const auto lookOf = [&](int s) {
        if (const auto it = known.find(s); it != known.end()) return it->second;
        std::pair<MaterialId, float> r{AIR, 0.0f};
        const Structure& st = structures_.get(s);
        if (!st.variants.empty()) {
            // The coarsest copy that still shows the crown, seen from above.
            const auto& mips = st.variants[0].mips;
            const int level = std::min<int>(3, static_cast<int>(mips.size()) - 1);
            const VoxelModel& m = mips[level];
            std::map<MaterialId, int> seen;
            for (int z = 0; z < m.size().z; ++z)
                for (int x = 0; x < m.size().x; ++x)
                    for (int y = m.size().y - 1; y >= 0; --y)
                        if (const MaterialId id = m.get(x, y, z); id != AIR) {
                            ++seen[id];
                            break;
                        }
            int best = 0;
            for (const auto& [id, n] : seen)
                if (n > best) best = n, r.first = id;
            r.second = static_cast<float>((m.size().y - m.anchor().y) << level) * voxelSize_;
        }
        return known[s] = r;
    };
    // As on ordinary ground: willows, alders and shrubs of the wood's edge do not make the picture.
    SiteInfo usual;
    usual.moisture = 0.45f;
    const size_t biomes = surface_.size();
    for (size_t t = 0; t <= landFx_.size(); ++t) { // the last: outside the landscapes
        const LandFx* fx = t < landFx_.size() ? &landFx_[t] : nullptr;
        for (size_t b = 0; b < biomes; ++b) {
            FarLook& l = out[t * biomes + b];
            float best = 0.0f, sum = 0.0f, high = 0.0f;
            const auto add = [&](const SurfaceBiome::Vegetation& v, float factor) {
                if (layers_[v.layer].standsOnly || factor <= 0.0f) return;
                const auto [leaves, height] = lookOf(v.structure);
                const Structure& st = structures_.get(v.structure);
                if (height < 5.0f || leaves == AIR || st.sway <= 0.0f) return;
                const float cell = static_cast<float>(layers_[v.layer].cellSize) * voxelSize_, r = std::max(st.radiusMeters, 1.0f);
                const float cover = factor * v.density * st.site.factor(usual) * v.site.factor(usual) * std::min(1.8f * r * r / (cell * cell), 1.0f);
                sum += cover, high += cover * height;
                if (cover > best) best = cover, l.leaves = leaves;
            };
            for (const SurfaceBiome::Vegetation& v : surface_[b].vegetation)
                add(v, fx && fx->changesVegetation ? fx->vegetation[v.structure] * fx->cover[v.layer] : 1.0f);
            if (fx)
                for (const SurfaceBiome::Vegetation& v : fx->add[b]) add(v, 1.0f);
            if (sum <= 0.0f) continue;
            l.cover = surface_[b].canopy ? std::clamp(0.75f * sum, 0.2f, 0.42f) : std::min(sum, 0.4f);
            l.height = 0.75f * high / sum;
        }
    }
    return out;
}

void WorldGenerator::farGrid(i64 x0, i64 z0, int n, int step, FarSample* out) const {
    const SandScope drift(sandShift_); // D-G51
    const std::vector<FarLook> looks = farLooks();
    const size_t count = static_cast<size_t>(n) * n;
    std::array<std::vector<float>, 8> raw;
    const NoiseField* fields[8] = {&nCont_, &nHills_, &nMountMask_, &nMount_, &nTemp_, &nHumid_, &nDetail_, &nStrata_};
    for (int i = 0; i < 8; ++i) {
        raw[i].resize(count);
        fields[i]->grid2D(raw[i].data(), x0, z0, n, n, step);
    }
    std::vector<PlanetSample> ps(count);
    planetGrid(ps.data(), x0, z0, n, n, step);
    // Large lakes only up to 16 km: more tiles than the regional water map keeps would push out those of the world around us.
    std::vector<float> lake(count, -1e30f), carve(count, 0.0f);
    if (const RegionalWater* water = regionalWater(); water && static_cast<float>(step) * voxelSize_ <= 130.0f) {
        water->lakeGrid(lake.data(), x0, z0, n, step);
        water->carveGrid(carve.data(), x0, z0, n, step);
    }
    std::vector<int> biome(count);
    std::vector<u8> wet(count);
    std::vector<RockFace> faces(count, RockFace::None);
    for (size_t k = 0; k < count; ++k) {
        const double x = static_cast<double>(x0 + static_cast<i64>(k % n) * step), z = static_cast<double>(z0 + static_cast<i64>(k / n) * step);
        Raw r{raw[0][k], raw[1][k], raw[2][k], raw[3][k], 0.0f, raw[4][k], raw[5][k], raw[6][k], raw[7][k]};
        applyPlanet(r, ps[k]);
        // As compose(), without the fine hydrology.
        float mm;
        float h = baseHeight(r, mm);
        const float mesa = mesaParams_.enabled ? mesaHeight(x, z, h) : h;
        const float lone = (rockMap_ ? landforms(x, z, mesa, r) : mesa) - h;
        h += lone + (kettleMax_ > 0.0f ? kettles(x, z) : 0.0f) + chasms_.lift(x, z);
        float lift = lone + biomeLift(r, h - lone) + std::max(carve[k], 0.0f);
        h += carve[k];
        GreatRivers::Site great;
        const bool near = lastGreatRiver(x, z, great);
        const float sand = dunes_.enabled ? dunesNow(x, z, duneSea(r, x, z), nullptr) * (near ? 1.0f - great.plain : 1.0f) : 0.0f; // D-G43
        h += sand;
        lift += sand;
        out[k].dunes = sand > 0.0f;
        if (planet_ && static_cast<float>(step) * voxelSize_ <= 130.0f && lake[k] <= -1e29f) { // buttes and lava (D-G49)
            DryPart part;
            const float form = dryForm(r, x, z, h, 1e9f, part) + lavaForm(r, x, z, h, 1e9f);
            h += form, lift += form;
        }
        if (greatRivers_)
            if (const float river = greatRiverLevel(x, z, step); river > -1e29f) h = std::min(h, river - 1.0f), lake[k] = std::max(lake[k], river); // D-G47
        const float level = std::max(seaLevel_, lake[k]);
        wet[k] = h < level;
        const float jitter = r.detail * 0.03f;
        biome[k] = climateBiome(selectBiome(seenHeight(h, lift), r.temp * 0.5f + 0.5f, r.humid * 0.5f + 0.5f, jitter), r, h, jitter);
        if (planet_) { // D-G47
            if (const int along = riverLandBiome(x, z, h, level, r, near ? &great : nullptr, biome[k]); along >= 0) biome[k] = zoneSwap(along, r, h, jitter);
            else if (near && great.plain > 0.5f && great.brine < 0.6f && floodplainBiome_ >= 0 && surface_[biome[k]].special.empty()) biome[k] = zoneSwap(floodplainBiome_, r, h, jitter);
        }
        if (FenSite fen; !wet[k] && fenAt(x, z, fen) && fen.in > 0.35f && zoneSwap(wetlandBiome_, r, h, jitter) == wetlandBiome_) { // D-G58
            if (fen.island > 0.4f && bogs_.island >= 0) biome[k] = bogs_.island;
            else if (std::abs(h - fen.floor) * voxelSize_ < 1.5f) biome[k] = fenBiome(x, z, fen, 200.0f * std::min(fen.in, 1.0f));
        }
        out[k].height = std::max(h, level);
        out[k].trees = 0.0f;
        if (inselbergs_.enabled) // D-G54
            if (const Inselberg b = inselbergAt(r, x, z); b.height > 1.0f) faces[k] = std::max(inselbergFace(b, x, z), RockFace::Beds);
    }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const size_t k = i + static_cast<size_t>(j) * n;
            FarSample& s = out[k];
            if (wet[k]) {
                s.ground = s.other = water_;
                s.share = 0.0f;
                continue;
            }
            const auto at = [&](int a, int c) { return out[std::clamp(a, 0, n - 1) + static_cast<size_t>(std::clamp(c, 0, n - 1)) * n].height; };
            const vec2 gradient = vec2(at(i + 1, j) - at(i - 1, j), at(i, j + 1) - at(i, j - 1)) / (2.0f * static_cast<float>(step));
            const float slope = glm::length(gradient);
            const int seen = patchBiome(biome[k], static_cast<double>(x0 + static_cast<i64>(i) * step), static_cast<double>(z0 + static_cast<i64>(j) * step), ps[k].land, gradient, 0.0f);
            const SurfaceBiome& b = surface_[seen];
            const FarLook& look = looks[(ps[k].land.n ? ps[k].land.type[0] : landFx_.size()) * surface_.size() + static_cast<size_t>(seen)];
            s.ground = b.surface, s.other = b.surface, s.share = 0.0f;
            const int rock = b.ownRock ? -1 : rockTypeAt(static_cast<double>(x0 + static_cast<i64>(i) * step), static_cast<double>(z0 + static_cast<i64>(j) * step));
            if (rock >= 0 && faces[k] != RockFace::None) { // the bare rock of an inselberg and its dark streaks
                s.ground = rocks_[rock].stones[0], s.other = rocks_[rock].stones[1];
                s.share = faces[k] == RockFace::Dark ? 0.75f : 0.22f;
                continue;
            }
            MaterialId cliff = b.cliff;
            float limit = b.cliffSlope;
            if (b.beds >= 0) cliff = beds_[b.beds].strata[0];
            else if (rock >= 0 && !rocks_[rock].strata.empty()) cliff = rocks_[rock].strata[0], limit *= rocks_[rock].cliffSlope;
            // Sampled this coarsely slopes look gentler than they are: rock shows earlier.
            const float bare = cliff != AIR ? glm::smoothstep(0.55f, 1.05f, slope / std::max(limit, 0.1f)) : 0.0f;
            if (look.cover > 0.02f && bare < 0.5f) {
                s.other = look.leaves;
                s.share = look.cover * (1.0f - bare);
                s.trees = look.cover * look.height * (1.0f - bare);
            } else if (bare > 0.0f) {
                s.other = cliff;
                s.share = bare;
            }
        }
    for (size_t k = 0; k < count; ++k) out[k].height += out[k].trees / voxelSize_;
}

void WorldGenerator::seaDepths(float* out, i64 x0, i64 z0, int n, int step) const {
    const size_t count = static_cast<size_t>(n) * n;
    std::array<std::vector<float>, 8> raw;
    const NoiseField* fields[8] = {&nCont_, &nHills_, &nMountMask_, &nMount_, &nTemp_, &nHumid_, &nDetail_, &nStrata_};
    for (int i = 0; i < 8; ++i) {
        raw[i].resize(count);
        fields[i]->grid2D(raw[i].data(), x0, z0, n, n, step);
    }
    std::vector<PlanetSample> ps(count);
    planetGrid(ps.data(), x0, z0, n, n, step);
    tlPlainSea = true;
    for (size_t k = 0; k < count; ++k) {
        const double x = static_cast<double>(x0 + static_cast<i64>(k % n) * step), z = static_cast<double>(z0 + static_cast<i64>(k / n) * step);
        Raw r{raw[0][k], raw[1][k], raw[2][k], raw[3][k], 0.0f, raw[4][k], raw[5][k], raw[6][k], raw[7][k]};
        applyPlanet(r, ps[k]);
        float mm;
        float h = baseHeight(r, mm);
        if (mesaParams_.enabled) h = mesaHeight(x, z, h);
        if (rockMap_) h = landforms(x, z, h, r);
        if (h < seaLevel_) h = shapeSea(h, x, z);
        out[k] = (seaLevel_ - h) * voxelSize_;
    }
    tlPlainSea = false;
    shelterTown(out, x0, z0, n, step); // the walls of a drowned town break the waves (D-G56)
}

std::shared_ptr<const FarRing> FarRing::build(const WorldGenerator& gen, i64vec2 corner, int step) {
    VOX_PROFILE_SCOPE("Fernfeld");
    auto r = std::make_shared<FarRing>();
    r->corner = corner;
    r->spacing = static_cast<float>(step) * gen.voxelSize();
    r->words.resize(WORDS);
    std::vector<FarSample> s(static_cast<size_t>(N) * N);
    r->sandShift = gen.sandShift();
    gen.farGrid(corner.x, corner.y, N, step, s.data());
    r->dunes = std::any_of(s.begin(), s.end(), [](const FarSample& q) { return q.dunes; });
    for (size_t k = 0; k < s.size(); ++k) {
        r->words[2 * k] = std::bit_cast<u32>(s[k].height * gen.voxelSize());
        r->words[2 * k + 1] = (s[k].ground & 0xFFFu) | ((s[k].other & 0xFFFu) << 12) |
                              (static_cast<u32>(std::clamp(s[k].share, 0.0f, 1.0f) * 127.0f + 0.5f) << 24) |
                              (s[k].trees > 0.0f ? 0x80000000u : 0u);
    }
    for (const FarSample& q : s) r->highest = std::max(r->highest, q.height * gen.voxelSize());
    // Maxima over the cells (each has four corner samples).
    size_t o = 2 * s.size();
    std::vector<float> fine(s.size());
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            float m = -1e30f;
            for (int c = 0; c < 4; ++c) m = std::max(m, s[std::min(i + (c & 1), N - 1) + static_cast<size_t>(std::min(j + (c >> 1), N - 1)) * N].height);
            fine[i + static_cast<size_t>(j) * N] = m * gen.voxelSize();
        }
    int n = N;
    for (int l = 1; l <= MIPS; ++l) {
        const int m = n / 2;
        std::vector<float> next(static_cast<size_t>(m) * m);
        for (int j = 0; j < m; ++j)
            for (int i = 0; i < m; ++i) {
                const float* a = &fine[2 * i + static_cast<size_t>(2 * j) * n];
                next[i + static_cast<size_t>(j) * m] = std::max(std::max(a[0], a[1]), std::max(a[n], a[n + 1]));
            }
        for (const float v : next) r->words[o++] = std::bit_cast<u32>(v);
        fine = std::move(next);
        n = m;
    }
    return r;
}

void FarField::update(dvec2 observer, const WorldGenerator& gen, const SubmitFn& submit) {
    if (!enabled) {
        if (!pending_.valid()) rings_ = {};
        complete_ = true;
        return;
    }
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) rings_[pendingRing_] = pending_.get();
    complete_ = true;
    for (int i = 0; i < RINGS; ++i) {
        const int step = std::max(1, static_cast<int>(std::lround(SPACING * static_cast<float>(1 << i) / gen.voxelSize())));
        const dvec2 middle = observer / static_cast<double>(step);
        if (const auto& r = rings_[i]) {
            const dvec2 off = glm::abs(middle - dvec2(r->corner) / static_cast<double>(step) - dvec2(0.5 * FarRing::N));
            const bool drifted = r->dunes && r->spacing < 100.0f && std::abs(gen.sandShift() - r->sandShift) > DUNE_STEP;
            if (std::max(off.x, off.y) < SHIFT && !drifted) continue;
            if (std::max(off.x, off.y) > FarRing::N / 2) rings_[i] = nullptr; // jumped away
        }
        complete_ = false;
        if (pending_.valid()) return;
        const i64vec2 corner = (i64vec2(glm::round(middle / static_cast<double>(SNAP))) * static_cast<i64>(SNAP) - static_cast<i64>(FarRing::N / 2)) * static_cast<i64>(step);
        auto task = std::make_shared<std::packaged_task<std::shared_ptr<const FarRing>()>>([&gen, corner, step] { return FarRing::build(gen, corner, step); });
        pending_ = task->get_future();
        pendingRing_ = i;
        submit([task] { (*task)(); });
        return;
    }
}

void FarField::reset() {
    if (pending_.valid()) pending_.wait(), pending_ = {};
    rings_ = {};
    complete_ = false;
}

} // namespace vox
