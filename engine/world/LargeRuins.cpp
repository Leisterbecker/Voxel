// Aqueducts and broken bridges (D-G40): rows of bays (LargeRuinModels.cpp) with one level deck, laid across what the
// terrain offers. An aqueduct starts at a stream and looks for the axis on which the valley is deepest and both sides
// rise to the deck; a bridge crosses the water from bank to bank and comes down on ramps. Every bay takes the shortest
// pier that reaches its ground. Data: worldgen.json pointsOfInterest[].span.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

void WorldGenerator::laySpan(Poi& p, const PoiDef& d, dvec2 start, dvec2 towards, Rng& rng) const {
    const PoiDef::Span& sp = d.span;
    const double B = sp.bay, m = 1.0 / voxelSize_;
    const auto look = [&](dvec2 q) { return compose(sampleRaw(q.x, q.y), q.x, q.y, false); };
    const auto groundOf = [&](dvec2 q) { return static_cast<double>(look(q).rawHeight); };
    static const dvec2 axes[2] = {{1, 0}, {0, 1}}; // rotation 0 / 1 of the models
    int axis = -1, first = 0, last = 0;            // piers first..last at mid + (i + 0.5) * B
    dvec2 mid(0.0);
    double level = 0.0;

    if (!sp.bridge) {
        const dvec2 water = start + towards * (static_cast<double>(d.seekGap) + 1.0 * m); // the stream runs under a joint
        const int half = sp.bays.y / 2 + 4;
        double best = 0.0;
        for (int a = 0; a < 2; ++a) {
            std::vector<double> g(static_cast<size_t>(half) * 2);
            for (int i = 0; i < half * 2; ++i) g[i] = groundOf(water + axes[a] * ((i - half + 0.5) * B));
            const double bottom = std::min(g[half - 1], g[half]);
            for (double h = sp.height.y; h >= sp.height.x; h -= 1.0 * m) { // the highest deck that both sides carry
                int l = half - 1, r = half;
                while (l >= 0 && g[l] < bottom + h - 1.0 * m) --l;
                while (r < half * 2 && g[r] < bottom + h - 1.0 * m) ++r;
                if (l < 0 || r >= half * 2) continue;
                const int n = r - l + 1;
                if (n < sp.bays.x || n > sp.bays.y || *std::min_element(g.begin() + l, g.begin() + r + 1) < bottom + h - sp.heights.back() + 2.0 * m) continue;
                const double score = h * (1.0 + 0.2 * rng.uniform());
                if (score > best) best = score, axis = a, first = l - half, last = r - half, level = bottom + h;
                break;
            }
        }
        if (axis < 0) return;
        mid = water;
    } else {
        axis = std::abs(towards.x) > std::abs(towards.y) ? 0 : 1;
        if (std::max(std::abs(towards.x), std::abs(towards.y)) < 0.8) return; // the river runs too much askew
        const dvec2 f = axes[axis] * (glm::dot(axes[axis], towards) > 0.0 ? 1.0 : -1.0);
        const auto wet = [&](dvec2 q) { const Composed c = look(q); return c.waterKind == 1 && c.rawHeight < c.water; };
        double in = 0.0, out = 0.0;
        while (in < 12.0 * m && !wet(start + f * in)) in += 0.5 * m;
        out = in;
        while (out < in + sp.width.y + 2.0 * m && wet(start + f * out)) out += 0.5 * m;
        if (out - in < sp.width.x || out - in > sp.width.y) return;
        const int arches = std::max(1, static_cast<int>(std::ceil((out - in + 0.6 * m) / (B - 2.6 * m))));
        mid = start + f * (in + out) * 0.5;
        first = -arches / 2 - (arches % 2 ? 1 : 0), last = first + arches; // piers = arches + 1
        if (arches % 2 == 0) mid -= axes[axis] * (B * 0.5);                // a pier in the middle of the river
        const Composed c = look(mid);
        const dvec2 a = mid + axes[axis] * ((first - 0.4) * B), e = mid + axes[axis] * ((last + 1.4) * B);
        const double ga = groundOf(a), ge = groundOf(e), surface = c.water > -1e6f ? c.water : c.rawHeight;
        if (std::abs(ga - ge) > 3.5 * m || std::max(ga, ge) > surface + 5.0 * m) return;
        level = std::max(std::max(ga, ge) + 1.4 * m, surface + 3.7 * m);
    }

    // Where it has fallen: a few runs of piers without arches, never the ends of an aqueduct.
    const int n = last - first + 1;
    std::vector<u8> fallen(static_cast<size_t>(n), 0);
    if (sp.bridge) {
        fallen[n > 2 ? static_cast<size_t>(rng.rangeInt(1, n - 2)) : rng.next() % 2] = 1;
    } else {
        for (int k = 1 + n / 9; k > 0; --k) {
            const int at = rng.rangeInt(2, std::max(2, n - 4)), len = rng.rangeInt(1, 3);
            for (int i = at; i < std::min(at + len, n - 2); ++i) fallen[static_cast<size_t>(i)] = 1;
        }
    }
    const i64 deck = static_cast<i64>(std::floor(level));
    const auto add = [&](int structure, dvec2 q, int rotation, i64 y) {
        const Structure& s = structures_.get(structure);
        Placement pl;
        pl.structure = structure;
        pl.variant = static_cast<int>(rng.next() % s.variants.size());
        pl.rotation = rotation;
        pl.anchor = i64vec3(static_cast<i64>(std::floor(q.x)), y, static_cast<i64>(std::floor(q.y)));
        const double rad = s.radiusMeters / voxelSize_;
        p.members.push_back(pl);
        p.reserveRadius.push_back(static_cast<float>(rad) + d.reserve);
        p.extent = std::max(p.extent, static_cast<float>(glm::length(q - mid) + rad + d.reserve));
    };
    // The bays must meet without a seam: whole voxels from one common origin.
    const dvec2 origin = glm::floor(mid + axes[axis] * (0.5 * B));
    SiteInfo si;
    const bool mossy = mossOn_ != AIR;
    if (mossy) si = site(sampleRaw(origin.x, origin.y), look(origin), origin.x, origin.y);
    for (int i = first; i <= last; ++i) {
        const dvec2 q = origin + axes[axis] * (i * B), side = axes[1 - axis] * (1.0 * m), along = axes[axis] * (1.2 * m);
        const double low = std::min({groundOf(q), groundOf(q + side), groundOf(q - side), groundOf(q + along), groundOf(q - along)});
        const double depth = level - low + 1.6 * m;
        size_t k = 0;
        while (k + 1 < sp.heights.size() && sp.heights[k] < depth) ++k;
        const bool gone = fallen[static_cast<size_t>(i - first)] != 0;
        add(gone ? sp.stumps[k] : sp.bays_[k], q, axis, deck);
        if (mossy) p.members.back().moss = mossStrength(si);
        if (!gone || sp.rubble < 0) continue;
        const Structure& heap = structures_.get(sp.rubble); // what fell lies below
        for (int r = rng.rangeInt(2, 4); r > 0; --r) {
            const dvec2 w = q + axes[axis] * static_cast<double>(rng.range(-0.55f, 0.55f) * B) + axes[1 - axis] * static_cast<double>(rng.range(-3.5f, 3.5f) * m);
            Placement pl;
            pl.structure = sp.rubble;
            pl.variant = static_cast<int>(rng.next() % heap.variants.size());
            pl.rotation = rng.rangeInt(0, 3);
            pl.anchor = i64vec3(static_cast<i64>(w.x), static_cast<i64>(std::ceil(groundOf(w) - 0.5)) - heap.sink, static_cast<i64>(w.y));
            p.apron.push_back(pl);
        }
    }
    if (sp.bridge && sp.ramp >= 0)
        for (const int s : {-1, 1})
            for (int k = 1; k <= 4; ++k) { // down to the ground, then on as a track
                const dvec2 q = origin + axes[axis] * ((s > 0 ? last + k : first - k) * B);
                const i64 y = deck - static_cast<i64>(std::lround((k - 1) * sp.drop));
                const double g = groundOf(q + axes[axis] * (s * B * 0.5));
                add(sp.ramp, q, (axis + (s > 0 ? 0 : 2)) % 4, y);
                if (static_cast<double>(y) - sp.drop > g + 0.4 * m && k < 4) continue;
                dvec2 a = q + axes[axis] * (s * B * 0.45);
                const float bend = rng.range(-0.35f, 0.35f);
                for (int t = 1; t <= 6; ++t) {
                    const dvec2 e = a + (axes[axis] * static_cast<double>(s) + axes[1 - axis] * static_cast<double>(bend * t * 0.35f)) * (11.0 * m);
                    const Composed c = look(e);
                    if (c.rawHeight < std::max(seaLevel_, c.water) + 0.3f / voxelSize_) break;
                    p.paths.push_back({a, e});
                    p.extent = std::max(p.extent, static_cast<float>(glm::length(e - mid)));
                    a = e;
                }
                break;
            }
    p.center = dvec3(mid.x, groundOf(mid), mid.y);
    p.valid = true;
}

} // namespace vox
