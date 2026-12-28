#include "world/Hurricane.hpp"

#include "world/Planet.hpp"
#include "world/WaterStage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {

namespace {
constexpr float PI = std::numbers::pi_v<float>;
constexpr float B = 1.3f; // how steeply the wind falls off outside (Holland 1980)

float smooth(float a, float b, float x) { // also for a > b
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
u32 mix32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
float unit(u32 h, u32 k) { return static_cast<float>(mix32(h ^ (k * 0x9E3779B9u)) & 0xFFFFFFu) / 16777216.0f; }
// Smooth noise over time, -1..1.
float wander(double t, u32 seed) {
    const double f = std::floor(t);
    const float k = smooth(0.0f, 1.0f, static_cast<float>(t - f));
    const u32 i = static_cast<u32>(static_cast<i64>(f));
    return 2.0f * (unit(seed, i) * (1.0f - k) + unit(seed, i + 1) * k) - 1.0f;
}
double nearest(double d, double size) { return d - std::round(d / size) * size; }
} // namespace

void Hurricanes::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    strength = std::clamp(j.value("strength", strength), 0.0f, 1.0f);
    perYear = std::clamp(j.value("perYear", perYear), 0, 2000);
    pair("sea", sea);
    speed = std::max(j.value("speed", speed), 0.5f);
    growHours = std::max(j.value("growHours", growHours), 1.0f);
    landHours = std::max(j.value("landHours", landHours), 1.0f);
    coldHours = std::max(j.value("coldHours", coldHours), 1.0f);
    wind = std::max(j.value("wind", wind), 0.0f);
    pair("eye", eye);
    reach = std::max(j.value("reach", reach), 50000.0f);
    pressure = std::max(j.value("pressure", pressure), 0.0f);
    names = j.value("names", names);
    if (j.contains("surge")) {
        const auto& s = j.at("surge");
        surge.pressure = std::max(s.value("pressure", surge.pressure), 0.0f), surge.wind = std::max(s.value("wind", surge.wind), 0.0f);
        surge.calm = std::max(s.value("calm", surge.calm), 0.0f);
        surge.lagHours = std::max(s.value("lagHours", surge.lagHours), 0.05f), surge.sandDays = std::max(s.value("sandDays", surge.sandDays), 0.05f);
    }
}

void Hurricanes::setPlanet(const PlanetMap* planet, dvec2 origin, double north, int seed) {
    planet_ = planet && planet->enabled() ? planet : nullptr;
    origin_ = origin;
    north_ = north;
    seed_ = mix32(static_cast<u32>(seed) ^ 0x48555252u);
    years_.clear();
}

// One storm from its birth to its end.
Hurricanes::Storm Hurricanes::grow(dvec2 p, double t, u32 h) const {
    Storm s;
    s.start = t;
    const double lat0 = planet_->latitude(p.y);
    s.spin = lat0 >= 0.0 ? 1.0f : -1.0f;
    const double pole = planet_->latitude(p.y + 50000.0) * s.spin > lat0 * s.spin ? 1.0 : -1.0; // z direction towards its pole
    const float potential = 0.55f + 0.45f * unit(h, 5), curve = 22.0f + 8.0f * unit(h, 6), pace = 0.8f + 0.4f * unit(h, 7);
    float power = 0.12f;
    for (int hour = 0; hour < 24 * 16; ++hour) {
        s.path.push_back(p);
        s.strength.push_back(power);
        s.peak = std::max(s.peak, power);
        const auto c = planet_->climateAt(p.x, p.y);
        const float lat = static_cast<float>(std::abs(c.latitude));
        // Trade winds carry it west, the westerlies back east; it always drifts towards the pole a little.
        const float west = 1.0f - 2.0f * smooth(curve - 4.0f, curve + 10.0f, lat);
        const float up = 0.22f + 0.75f * smooth(curve - 8.0f, curve + 2.0f, lat);
        const double day = (t + hour) / 24.0;
        const vec2 v = vec2(-west * (west < 0.0f ? 1.5f : 1.0f) + 0.35f * wander(day * 0.8, h ^ 0x11u), up + 0.35f * wander(day * 0.8, h ^ 0x22u)) * (params.speed * pace);
        p += dvec2(v.x, v.y * pole) * 3600.0;
        const bool land = planet_->coastDistanceKm(p.x, p.y) < 0.0f;
        // The sea is warmest some weeks after midsummer.
        const float phase = static_cast<float>(std::fmod(day / daysPerYear_, 1.0)) + (c.latitude < 0.0 ? 0.5f : 0.0f);
        const float warm = c.tempMean + 0.0065f * c.elevation - c.tempAmp * std::cos(2.0f * PI * (phase - 0.1f));
        const float target = land ? 0.0f : potential * smooth(params.sea.x, params.sea.y, warm);
        const float hours = land ? params.landHours : target < power ? params.coldHours : params.growHours;
        power += (target - power) * (1.0f - std::exp(-1.0f / hours));
        if (power < 0.1f && hour > 6) break;
    }
    return s;
}

const std::vector<Hurricanes::Storm>& Hurricanes::year(int y) {
    const auto it = years_.find(y);
    if (it != years_.end()) return it->second;
    std::vector<Storm>& out = years_[y];
    if (!planet_ || y < 0) return out;
    const double w = planet_->width() * planet_->cellMeters(), d = planet_->height() * planet_->cellMeters();
    for (int k = 0; k < params.perYear; ++k) {
        const u32 h = mix32(seed_ ^ mix32(static_cast<u32>(y) * 7919u + static_cast<u32>(k)));
        const dvec2 p(unit(h, 1) * w, unit(h, 2) * d);
        const double lat = planet_->latitude(p.y);
        if (std::abs(lat) < 6.0 || std::abs(lat) > 27.0 || planet_->coastDistanceKm(p.x, p.y) < 30.0f) continue;
        // Late summer to autumn, sometimes earlier or later.
        const float when = 0.66f + 0.16f * (unit(h, 3) + unit(h, 4) - 1.0f) * 1.4f;
        const double phase = std::fmod(when + (lat < 0.0 ? 0.5 : 0.0), 1.0);
        const auto c = planet_->climateAt(p.x, p.y);
        if (c.tempMean - c.tempAmp * std::cos(2.0f * PI * (when - 0.1f)) < params.sea.x + 0.5f) continue;
        Storm s = grow(p, (y + phase) * daysPerYear_ * 24.0, h);
        if (s.peak > 0.35f) out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end(), [](const Storm& a, const Storm& b) { return a.start < b.start; });
    for (size_t i = 0; i < out.size(); ++i)
        out[i].name = params.names.empty() ? std::to_string(i + 1) : params.names[(i + static_cast<size_t>(y) * 5u) % params.names.size()];
    return out;
}

dvec2 Hurricanes::worldOf(const Storm& s, size_t node, dvec2 near) const {
    const dvec2 p = toWorld(s.path[std::min(node, s.path.size() - 1)]);
    const double w = planet_->width() * planet_->cellMeters(), d = planet_->height() * planet_->cellMeters();
    return near + dvec2(nearest(p.x - near.x, w), nearest(p.y - near.y, d));
}

Hurricanes::Here Hurricanes::at(dvec2 world, double t) {
    Here best;
    if (params.strength <= 0.0f) return best;
    auto look = [&](const std::string& name, dvec2 eye, float power, float spin, vec2 moving) {
        const float r = static_cast<float>(glm::length(world - eye));
        if (power <= 0.05f || r > 4.0f * params.reach) return;
        if (best && r / power > best.distance / best.strength) return;
        best.name = &name;
        best.eye = eye;
        best.distance = r;
        best.strength = power;
        best.spin = spin;
        best.moving = moving;
        best.radius = params.eye.x + (params.eye.y - params.eye.x) * power;
        best.turn = static_cast<float>(std::fmod(t * 0.35, 2.0 * std::numbers::pi)); // a round in 18 hours
    };
    if (forced_) {
        const double run = hold_ ? 0.0 : (t - forcedTime_) * 3600.0;
        look(forcedName_, forcedAt_ + dvec2(forcedMove_) * run, forcedStrength_, forcedSpin_, forcedMove_);
        return best;
    }
    if (!planet_) return best;
    if (years_.size() > 8) years_.clear();
    const int y = static_cast<int>(std::floor(t / 24.0 / daysPerYear_));
    for (int k = y - 1; k <= y; ++k)
        for (const Storm& s : year(k)) {
            if (t < s.start || t >= s.end()) continue;
            const double f = t - s.start;
            const size_t i = static_cast<size_t>(f);
            const float u = static_cast<float>(f - static_cast<double>(i));
            const dvec2 a = worldOf(s, i, world), step = (s.path[i + 1] - s.path[i]) * dvec2(1.0, north_);
            look(s.name, a + step * static_cast<double>(u), (s.strength[i] + (s.strength[i + 1] - s.strength[i]) * u) * params.strength, s.spin, vec2(step / 3600.0));
        }
    return best;
}

Hurricanes::Shape Hurricanes::shape(const Here& h, dvec2 world) const {
    Shape o;
    if (!h) return o;
    const float r = h.distance, x = r / h.radius, I = h.strength;
    const float fall = std::pow(std::max(x, 0.05f), -B);
    const float power = 0.35f + 0.65f * I;
    o.wind = params.wind * power * (x >= 1.0f ? std::sqrt(fall * std::exp(1.0f - fall)) : smooth(0.3f, 1.0f, x)) * smooth(2.2f * params.reach, 0.8f * params.reach, r);
    o.eye = (1.0f - smooth(0.6f, 0.82f, x)) * smooth(0.3f, 0.55f, I);
    o.shield = smooth(1.0f, 0.55f, r / (params.reach * (0.6f + 0.4f * I)));
    o.cirrus = smooth(2.1f, 1.1f, r / params.reach);
    // Rain bands wind in towards the wall; between them it brightens.
    const dvec2 d = world - h.eye;
    const float angle = static_cast<float>(std::atan2(d.y, d.x)) * h.spin + h.turn;
    const float arm = 0.5f + 0.5f * std::sin(3.0f * angle + 9.0f * std::log(std::max(x, 0.5f)));
    o.band = smooth(0.45f, 0.85f, arm) * smooth(0.95f, 0.6f, r / params.reach) * (1.0f - o.eye);
    o.wall = smooth(0.72f, 0.92f, x) * smooth(3.2f, 1.5f, x) * smooth(0.15f, 0.5f, I);
    o.drop = params.pressure * I * (1.0f - std::exp(-fall)) * smooth(3.0f * params.reach, params.reach, r);
    o.swell = params.wind * power * smooth(3.2f * params.reach, 0.3f * params.reach, r);
    return o;
}

float Hurricanes::surge(dvec2 world, vec2 wind, float pressure) const {
    if (!planet_) return 0.0f;
    const auto coast = [&](dvec2 w) { return planet_->coastDistanceKm(origin_.x + w.x, origin_.y + w.y * north_); }; // km, < 0 = land
    const float d = coast(world);
    if (d < -60.0f) return 0.0f;
    constexpr double STEP = 3000.0;
    const vec2 out(coast(world + dvec2(STEP, 0.0)) - coast(world - dvec2(STEP, 0.0)), coast(world + dvec2(0.0, STEP)) - coast(world - dvec2(0.0, STEP)));
    const float speed = glm::length(wind), near = smooth(70.0f, 15.0f, d);
    // Onto the coast the wind piles the water up, away from it it drains the bay; along it less than half.
    const float onto = glm::length(out) > 0.1f && speed > 0.1f ? -glm::dot(glm::normalize(out), wind / speed) : 0.0f;
    const float m = params.surge.pressure * std::max(1010.0f - pressure, 0.0f) + near * params.surge.wind * (speed / 40.0f) * (speed / 40.0f) * (0.35f + 0.65f * onto);
    return std::clamp(m - params.surge.calm, 0.0f, WaterStage::SURGE);
}

float Hurricanes::pressure(dvec2 world, double t, float region) {
    const Here h = at(world, t);
    if (!h) return region;
    const Shape o = shape(h, world);
    return region + (1010.0f - region) * 0.8f * std::max(o.shield, o.eye) - o.drop; // the storm rules, not the weather around
}

void Hurricanes::apply(AtmosphereState& s, dvec2 world, double t) {
    const Here h = at(world, t);
    if (!h) return;
    const Shape o = shape(h, world);
    // Wind: around the middle, a little inwards; it takes over from the wind of the region.
    const float take = std::clamp(o.wind / 12.0f, 0.0f, 1.0f) * (1.0f - o.eye) + o.eye;
    const dvec2 d = h.distance > 1.0f ? (world - h.eye) / static_cast<double>(h.distance) : dvec2(1.0, 0.0);
    const vec2 out(d), round = vec2(out.y, -out.x) * h.spin;
    const vec2 storm = (round * 0.93f - out * 0.37f) * o.wind + h.moving * 0.4f * (1.0f - o.eye);
    const float a = glm::radians(s.windDir);
    const vec2 v = vec2(std::sin(a), -std::cos(a)) * s.windSpeed * (1.0f - take) + storm;
    s.windSpeed = std::max(glm::length(v), 0.8f);
    if (glm::length(v) > 0.3f) s.windDir = std::fmod(glm::degrees(std::atan2(v.x, -v.y)) + 360.0f, 360.0f);
    s.windGust += (0.35f + 0.5f * std::max(o.wall, o.band) - s.windGust) * take * (1.0f - o.eye);
    // Clouds: a closed shield, open in the eye.
    const float deck = o.shield * (1.0f - o.eye), here = o.shield;
    auto blend = [](float& f, float to, float k) { f += (to - f) * k; };
    blend(s.cloudCover, 0.90f + 0.1f * std::max(o.wall, o.band), deck);
    blend(s.cloudDensity, 0.78f + 0.22f * std::max(o.wall, o.band), deck);
    blend(s.cloudStratus, 1.0f, deck);
    blend(s.cloudCumulus, 0.7f, deck);
    blend(s.cloudCover, 0.13f, o.eye);
    blend(s.cloudDensity, 0.7f, o.eye);
    blend(s.cloudCumulus, 1.0f, o.eye);
    blend(s.cloudStratus, 0.0f, o.eye);
    s.cloudCirrus = std::max(s.cloudCirrus, 0.95f * o.cirrus) * (1.0f - 0.7f * o.eye);
    blend(s.cloudBase, 650.0f + 350.0f * o.eye, here);
    blend(s.cloudThickness, (1900.0f + 2600.0f * std::max(o.wall, 0.6f * o.band)) * (1.0f - 0.65f * o.eye), here);
    // Rain in the bands and around the eye.
    const float rain = std::max({0.85f * o.band, o.wall, 0.45f * smooth(8.0f, 3.5f, h.distance / h.radius)}) * (0.5f + 0.5f * smooth(0.1f, 0.5f, h.strength));
    const float keep = 1.0f - std::max(o.shield, o.eye);
    s.rain = std::max(s.rain * keep, std::min(0.12f * deck + rain, 1.0f) * o.shield) * (1.0f - o.eye);
    s.snow *= keep;
    s.hail *= keep;
    s.storm = std::max(s.storm * keep, 0.45f * o.wall + 0.3f * o.band * o.shield) * (1.0f - o.eye);
    // The gale drives sheets of rain and spray before it: little is to be seen, and they drift by in veils.
    const float driven = std::max(o.wall, 0.55f * o.band * smooth(0.95f, 0.5f, h.distance / params.reach)) * smooth(9.0f, 28.0f, o.wind) * (1.0f - o.eye);
    s.fogDensity = s.fogDensity * keep + 0.011f * driven;
    s.fogValley *= keep;
    blend(s.fogTop, 45.0f, driven);
    blend(s.fogFalloff, 0.03f, driven);
    blend(s.fogNoise, 1.0f, driven);
    s.fogTint += (vec3(0.86f, 0.92f, 0.97f) - s.fogTint) * driven;
    blend(s.humidity, 0.96f, here);
    blend(s.hazeDensity, 0.0032f, std::max(o.wall, 0.6f * o.band) * (1.0f - o.eye));
    blend(s.hazeDensity, 0.0005f, o.eye);
    s.temperature += 2.0f * o.eye - 2.0f * deck;
    s.pressure = pressure(world, t, s.pressure);
}

void Hurricanes::force(dvec2 world, double t, float distance, float bearing, float strength, bool hold, bool south) {
    const float a = glm::radians(bearing);
    const vec2 dir(std::sin(a), -std::cos(a));
    forced_ = true;
    hold_ = hold;
    forcedAt_ = world + dvec2(dir) * static_cast<double>(distance);
    forcedMove_ = -dir * params.speed;
    forcedTime_ = t;
    forcedStrength_ = std::clamp(strength, 0.1f, 1.0f);
    forcedSpin_ = south ? -1.0f : 1.0f;
}

} // namespace vox
