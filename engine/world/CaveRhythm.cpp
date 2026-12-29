// Rhythm of the passages (D-H38): narrow places before halls and on long ways, rooms where a passage opens, and lookouts -
// windows high in the wall of a hall. Works on the passages of the net; CaveGenesis.cpp cuts the shapes. caves.json "rhythm".
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
using T = CaveForm::Type;
using K = CaveGenesis::Kind;

// Halls worth a grand entrance and a view.
bool isHall(const CaveForm& f) {
    switch (f.type) {
    case T::Canyon: case T::Cavern: case T::Cathedral: case T::Terraces: case T::Needles: case T::Collapse: case T::Shaft: return !f.wonder && f.to == dvec3(0.0);
    default: return false;
    }
}
bool inBox(const CaveForm& f, dvec3 p, double more) { return glm::all(glm::greaterThan(p, f.lo - more)) && glm::all(glm::lessThan(p, f.hi + more)); }
} // namespace

void WorldGenerator::loadCaveRhythm(const nlohmann::json& j) {
    CavePace& c = pace_;
    const float v = 1.0f / voxelSize_;
    c.enabled = j.value("enabled", true) && genesis_.enabled;
    if (j.contains("area")) c.area = dvec3(j["area"][0].get<double>(), j["area"][1].get<double>(), j["area"][2].get<double>()) * static_cast<double>(v);
    auto range = [&](const char* key, vec2 d) { return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) * v : d; };
    c.narrows = j.value("narrows", c.narrows), c.gate = j.value("gate", c.gate), c.middle = j.value("middle", c.middle);
    c.room = j.value("room", c.room), c.size = range("roomSize", c.size), c.tight = range("tight", c.tight);
    c.lookout = j.value("lookout", c.lookout), c.reach = j.value("reach", c.reach * voxelSize_) * v, c.drop = j.value("drop", c.drop * voxelSize_) * v;
}

// Within a narrow place or in the way to a lookout; `large` growth also keeps off the middle of every such passage.
bool WorldGenerator::inNarrows(const CaveForm* const* forms, size_t n, dvec3 p, bool large) {
    for (size_t i = 0; i < n; ++i) {
        const CaveForm& c = *forms[i];
        if ((c.type != T::Gallery || c.beatCount == 0) && c.type != T::Lookout) continue;
        if (!inBox(c, p, 8.0)) continue;
        if (c.type == T::Lookout) {
            const dvec2 d(c.to.x - c.origin.x, c.to.z - c.origin.z), q(p.x - c.origin.x, p.z - c.origin.z);
            const double l = glm::length(d), at = glm::dot(q, d) / l, side = (q.y * d.x - q.x * d.y) / l;
            if (at > 10.0 && at < l + 10.0 && std::abs(side) < 24.0) return true;
            continue;
        }
        const GallerySpot s = gallerySpot(c, p);
        if (!s.inside || s.y < -8.0f || s.y > 45.0f || std::abs(s.side) > 22.0f) continue;
        if (large && std::abs(s.side) < 11.0f) return true;
        for (int k = 0; k < c.beatCount; ++k)
            if (const CaveBeat& b = c.beats[static_cast<size_t>(k)]; b.size < 0.0f && std::abs(s.at - b.at) < b.half + 12.0f) return true;
    }
    return false;
}

void WorldGenerator::paceGallery(CaveForm& g, const std::vector<const CaveForm*>& forms) const {
    const dvec3 mid = (g.origin + g.to) * 0.5;
    if (!pace_.enabled || g.genesis == K::None || (pace_.area.z > 0.0 && glm::length(dvec2(mid.x - pace_.area.x, mid.z - pace_.area.y)) > pace_.area.z)) return;
    const float l = static_cast<float>(glm::length(dvec2(g.to.x - g.origin.x, g.to.z - g.origin.z)));
    if (l < 130.0f) return;
    Rng rng(hashCombine(g.seed, 0x2B17));
    auto add = [&](float at, float half, float size) { g.beats[static_cast<size_t>(g.beatCount++)] = {at, half, size}; };
    auto hall = [&](dvec3 p) { return std::any_of(forms.begin(), forms.end(), [&](const CaveForm* f) { return isHall(*f) && inBox(*f, p, 0.0); }); };
    // Narrows at the ends: one squeezes through, then the hall opens. The last metres of a passage lie in the hall itself.
    const float margin = 32.0f;
    const bool first = rng.chance(hall(g.origin) ? pace_.gate : pace_.narrows), last = rng.chance(hall(g.to) ? pace_.gate : pace_.narrows);
    auto gap = [&] { return -rng.range(pace_.tight.x, pace_.tight.y); };
    if (first) add(margin + rng.range(0.0f, 14.0f), rng.range(8.0f, 20.0f), gap());
    if (last && l > 200.0f) add(l - margin - rng.range(0.0f, 14.0f), rng.range(8.0f, 20.0f), gap());
    if (l < 300.0f) return;
    const float at = rng.range(0.4f, 0.6f) * l;
    if (g.storey && at > g.ramp.x && at < l - g.ramp.y && rng.chance(pace_.room)) {
        // How much of it each origin makes: collapse domes and cracks grow much faster than their radius.
        const float share = g.genesis == K::Water ? 1.0f : g.genesis == K::Fire ? 0.9f : 0.42f, big = rng.uniform();
        const float size = glm::mix(pace_.size.x, pace_.size.y, big * big) * share, r = 1.5f * g.w + size;
        const float top = g.genesis == K::Water ? 1.65f * r + 70.0f : g.genesis == K::Fracture ? 170.0f : g.genesis == K::Collapse ? 3.2f * r + 40.0f : 2.2f * r + 10.0f;
        const float side = g.genesis == K::Collapse || g.genesis == K::Fracture ? 4.0f * r : 1.2f * r;
        const dvec3 p = galleryFloor(g, at / l);
        const float ground = compose(sampleRaw(p.x, p.z), p.x, p.z, false).rawHeight;
        const int belt = beltSide(p);
        bool free = ground - p.y > top + formRoof_ && belt != 0 && beltSide(p + dvec3(0.0, top, 0.0)) == belt && beltSide(p - dvec3(0.0, 40.0, 0.0)) == belt;
        for (const CaveForm* f : forms) free = free && !(f->wonder && inBox(*f, p, side + 40.0));
        if (free) {
            g.lo = glm::min(g.lo, p - dvec3(side + 60.0, 45.0, side + 60.0)), g.hi = glm::max(g.hi, p + dvec3(side + 60.0, top + 10.0, side + 60.0));
            const float half = std::min(rng.range(1.1f, 1.7f) * (size / share + g.w), 0.2f * l);
            add(at, half, size);
            if (!first && !last) { // contrast: narrow on one side of it
                const float side1 = rng.chance(0.5f) ? 1.0f : -1.0f, x = at + side1 * (1.6f * half + 34.0f);
                if (x > margin && x < l - margin) add(x, rng.range(8.0f, 18.0f), gap());
            }
            return;
        }
    }
    if (rng.chance(pace_.middle)) add(at, rng.range(14.0f, 38.0f), gap());
}

// From a passage that runs beside a hall, well above its floor, a short way to a window in its wall.
bool WorldGenerator::buildLookout(const CaveForm& g, CaveForm& out) const {
    if (!pace_.enabled || g.genesis == K::None || (pace_.area.z > 0.0 && glm::length(dvec2(g.origin.x - pace_.area.x, g.origin.z - pace_.area.y)) > pace_.area.z)) return false;
    static const std::string label = "Ausblick";
    Rng rng(hashCombine(g.seed, 0x2B18));
    if (!rng.chance(pace_.lookout)) return false;
    std::vector<const CaveForm*> forms;
    const double far = static_cast<double>(pace_.reach) + 60.0;
    placedForms(glm::min(g.origin, g.to) - far, glm::max(g.origin, g.to) + far, forms);
    double best = 1e300;
    const float turn = 14.0f / static_cast<float>(glm::length(dvec2(g.to.x - g.origin.x, g.to.z - g.origin.z)));
    for (const CaveForm* f : forms) {
        if (!isHall(*f)) continue;
        auto air = [&](dvec3 p) { return inBox(*f, p, 0.0) ? formField(&f, 1, p).x : -24.0f; };
        auto open = [&](dvec3 p) { // of all that is there
            const vec2 v = formField(forms.data(), forms.size(), p);
            return v.x > 0.0f && v.y < 0.0f;
        };
        for (int i = 0; i < 24; ++i) {
            const float e = 0.1f + 0.8f * static_cast<float>(i) / 23.0f;
            const dvec3 p = galleryFloor(g, e);
            if (std::max(std::abs(galleryFloor(g, e - turn).y - p.y), std::abs(galleryFloor(g, e + turn).y - p.y)) > 4.0) continue; // the way there is level
            if (p.y < f->origin.y + pace_.drop || !inBox(*f, p, pace_.reach) || air(p + dvec3(0.0, 9.0, 0.0)) > -4.0f) continue;
            // Towards the middle of the hall, or its nearest wall if it is long.
            const dvec2 to(f->origin.x - p.x, f->origin.z - p.z);
            const dvec2 across(-f->dir.y, f->dir.x);
            for (int k = 0; k < 4; ++k) {
                if (k == 3 && f->type != T::Canyon) break;
                const double side = k == 1 ? 0.6 : k == 2 ? -0.6 : 0.0;
                const dvec2 t = glm::normalize(to), d = k == 3 ? across * (glm::dot(to, across) > 0.0 ? 1.0 : -1.0) : dvec2(t.x * std::cos(side) - t.y * std::sin(side), t.x * std::sin(side) + t.y * std::cos(side));
                double wall = 0.0;
                for (double s = 26.0; s <= pace_.reach && wall == 0.0; s += 6.0)
                    if (air(p + dvec3(d.x * s, 9.0, d.y * s)) > 2.0f && air(p + dvec3(d.x * s, 17.0, d.y * s)) > 0.0f) wall = s;
                if (wall == 0.0 || wall > best) continue;
                // A view, not a niche: deep below and far ahead.
                const dvec3 q = p + dvec3(d.x * (wall + 14.0), 0.0, d.y * (wall + 14.0));
                bool wide = true;
                for (double y = 9.0; y > 9.0 - pace_.drop && wide; y -= 12.0) wide = open(q + dvec3(0.0, y, 0.0)) > 0.0f;
                for (double s = 0.0; s <= 90.0 && wide; s += 15.0) wide = open(q + dvec3(d.x * s, 9.0, d.y * s)) > 0.0f;
                if (!wide) continue;
                best = wall;
                out = CaveForm{};
                out.type = T::Lookout, out.label = &label;
                out.origin = p, out.to = p + dvec3(d.x * wall, 0.0, d.y * wall);
            }
        }
    }
    if (best > 1e299) return false;
    // Level, and clear of every other hall and passage of the placed ones.
    for (double s = 20.0; s < best - 12.0; s += 10.0) {
        const dvec3 p = glm::mix(out.origin, out.to, s / best) + dvec3(0.0, 10.0, 0.0);
        if (formField(forms.data(), forms.size(), p).x > -2.0f) return false;
        if (compose(sampleRaw(p.x, p.z), p.x, p.z, false).rawHeight - p.y < formRoof_) return false;
    }
    const int belt = beltSide(out.origin);
    if (belt == 0 || beltSide(out.to) != belt) return false;
    out.w = rng.range(7.0f, 9.5f), out.h = rng.range(28.0f, 33.0f);
    out.seed = rng.next() >> 8;
    for (float& k : out.k) k = rng.uniform();
    out.lo = glm::min(out.origin, out.to) - dvec3(34.0, 14.0, 34.0), out.hi = glm::max(out.origin, out.to) + dvec3(34.0, 44.0, 34.0);
    return true;
}

} // namespace vox
