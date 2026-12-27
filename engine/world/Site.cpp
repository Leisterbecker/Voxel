#include "world/Site.hpp"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace vox {

const char* soilName(Soil s) {
    switch (s) {
    case Soil::Sand: return "sand";
    case Soil::Rock: return "rock";
    case Soil::Peat: return "peat";
    default: return "loam";
    }
}

namespace {

float window(const vec3& w, float v) {
    const float soft = std::max(w.z, 1e-4f);
    const float lo = std::clamp((v - (w.x - soft)) / soft, 0.0f, 1.0f);
    const float hi = std::clamp(((w.y + soft) - v) / soft, 0.0f, 1.0f);
    return std::min(lo, hi);
}

} // namespace

void SiteRule::parse(const nlohmann::json& j) {
    active = true;
    auto read = [&](const char* key, vec3& w) {
        if (!j.contains(key)) return;
        const auto& a = j[key];
        if (!a.is_array() || a.size() < 2) throw std::runtime_error(std::string("site.") + key + ": expected [lo, hi(, soft)]");
        w.x = a[0].get<float>();
        w.y = a[1].get<float>();
        if (a.size() > 2) w.z = a[2].get<float>();
    };
    read("moisture", moisture);
    read("sand", sand);
    read("rock", rock);
    read("peat", peat);
    read("north", north);
    read("waterDist", waterDist);
    read("scree", scree);
    read("edge", edge);
    read("age", age);
    read("position", position);
    usesEdge = j.contains("edge");
    inside = j.value("inside", inside);
    outside = j.value("outside", outside);
}

float SiteRule::membership(const SiteInfo& s) const {
    float m = window(moisture, s.moisture);
    m = std::min(m, window(sand, s.sand));
    m = std::min(m, window(rock, s.rock));
    m = std::min(m, window(peat, s.peat));
    m = std::min(m, window(north, s.north));
    m = std::min(m, window(waterDist, std::min(s.waterDist, 1e11f)));
    m = std::min(m, window(scree, s.scree));
    m = std::min(m, window(age, s.age));
    m = std::min(m, window(position, s.position));
    if (usesEdge) m = std::min(m, window(edge, s.edge));
    return m;
}

} // namespace vox
