#include "world/Aurora.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(float e0, float e1, float x) {
    x = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
float unit(i64 i, u32 seed) {
    u32 x = static_cast<u32>(i) * 0x9E3779B9u ^ seed;
    x ^= x >> 16, x *= 0x7feb352du, x ^= x >> 15, x *= 0x846ca68bu, x ^= x >> 16;
    return static_cast<float>(x & 0xFFFFFFu) / 16777216.0f;
}
float noise(double t, u32 seed) { // 0..1
    const double f = std::floor(t);
    const i64 i = static_cast<i64>(f);
    const float w = smooth(0.0f, 1.0f, static_cast<float>(t - f));
    return unit(i, seed) * (1.0f - w) + unit(i + 1, seed) * w;
}
} // namespace

void AuroraSettings::load(const nlohmann::json& j) {
    quietLatitude = j.value("quietLatitude", quietLatitude);
    stormLatitude = j.value("stormLatitude", stormLatitude);
    polarLatitude = std::max(j.value("polarLatitude", polarLatitude), quietLatitude + 1.0f);
    stormDays = std::max(j.value("stormDays", stormDays), 1.0f);
    brightness = std::max(j.value("brightness", brightness), 0.0f);
}

float auroraActivity(const AuroraSettings& s, double hours) {
    // Nights are numbered from noon to noon, so one night has one value.
    const double night = std::floor((hours - 12.0) / 24.0);
    const i64 n = static_cast<i64>(night);
    float a = 0.15f + 0.4f * unit(n, 0xA0A0u); // ordinary nights
    // Storms: a random night of every period, the night after it is still restless.
    const i64 period = std::max<i64>(static_cast<i64>(std::lround(s.stormDays)), 1);
    for (i64 k : {n, n - 1}) {
        const i64 p = k >= 0 ? k / period : (k - period + 1) / period;
        const i64 stormNight = p * period + static_cast<i64>(unit(p, 0xB0B0u) * static_cast<float>(period));
        if (k == stormNight) a = std::max(a, (0.75f + 0.25f * unit(p, 0xC0C0u)) * (k == n ? 1.0f : 0.7f));
    }
    // Substorms within the night, around midnight.
    const float fromMidnight = std::abs(static_cast<float>(hours - (night + 1.0) * 24.0));
    const float pulse = 0.55f + 0.45f * smooth(0.25f, 0.75f, noise(hours / 1.3, 0xD0D0u));
    return std::clamp(a * pulse * (1.0f - 0.5f * smooth(2.5f, 7.0f, fromMidnight)), 0.0f, 1.0f);
}

AuroraState auroraAt(const AuroraSettings& s, float activity, float latitude) {
    AuroraState r;
    r.activity = std::clamp(activity, 0.0f, 1.0f);
    const float inner = s.quietLatitude + (s.stormLatitude - s.quietLatitude) * r.activity;
    r.latitude = 0.5f * (inner + s.polarLatitude);
    r.offsetKm = (r.latitude - std::abs(latitude)) * 111.2f;
    r.halfWidthKm = 0.5f * (s.polarLatitude - inner) * 111.2f;
    // Far away only the faint red top stands above the horizon (100 km high air sets at 1130 km).
    const float edge = std::max(std::abs(r.offsetKm) - r.halfWidthKm, 0.0f);
    r.intensity = smooth(0.02f, 0.2f, r.activity) * (0.25f + 0.75f * r.activity) * (1.0f - smooth(600.0f, 1200.0f, edge));
    return r;
}

} // namespace vox
