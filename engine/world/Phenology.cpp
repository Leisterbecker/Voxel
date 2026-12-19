#include "world/Phenology.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {

namespace {

constexpr float TWO_PI = 2.0f * std::numbers::pi_v<float>;

float smooth(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Integral of max(c - a cos(2 pi x), 0) from 0 to x (x >= 0, periodic with period 1): degree-days of a cosine year.
double positivePart(double c, double a, double x) {
    auto F = [&](double v) { return c * v - a / static_cast<double>(TWO_PI) * std::sin(static_cast<double>(TWO_PI) * v); };
    auto inYear = [&](double v) { // v in [0, 1]
        if (a <= 1e-6) return std::max(c, 0.0) * v;
        const double r = c / a;
        if (r >= 1.0) return F(v);
        if (r <= -1.0) return 0.0;
        const double u = std::acos(r) / static_cast<double>(TWO_PI); // positive on (u, 1 - u)
        return F(std::clamp(v, u, 1.0 - u)) - F(u);
    };
    const double whole = std::floor(x);
    return whole * inYear(1.0) + inYear(x - whole);
}

} // namespace

void PhenologyParams::load(const nlohmann::json& j) {
    climateDays = j.value("climateDays", climateDays);
    if (j.contains("leaf")) {
        const auto& l = j.at("leaf");
        leafStart = l.value("start", leafStart);
        leafFull = l.value("full", leafFull);
    }
    if (j.contains("grass")) {
        const auto& g = j.at("grass");
        grassStart = g.value("start", grassStart);
        grassFull = g.value("full", grassFull);
        dormantStart = g.value("dormantStart", dormantStart);
        dormantFull = g.value("dormantFull", dormantFull);
        winterBrown = g.value("winterBrown", winterBrown);
    }
    if (j.contains("bloom")) {
        const auto& b = j.at("bloom");
        bloomStart = b.value("start", bloomStart);
        bloomPeak = b.value("peak", bloomPeak);
        bloomEnd = b.value("end", bloomEnd);
    }
    if (j.contains("autumn")) {
        const auto& a = j.at("autumn");
        colorStart = a.value("colorStart", colorStart);
        colorFull = a.value("colorFull", colorFull);
        fallStart = a.value("fallStart", fallStart);
        fallFull = a.value("fallFull", fallFull);
    }
    gddBase = j.value("gddBase", gddBase);
    cddBase = j.value("cddBase", cddBase);
    if (j.contains("litter")) {
        const auto& l = j.at("litter");
        litterDecayYears = std::max(l.value("decayYears", litterDecayYears), 0.05f);
        litterDepth = l.value("depth", litterDepth);
    }
    if (j.contains("bands")) {
        const auto& b = j.at("bands");
        bandBase = b.value("base", bandBase);
        bandStep = std::max(b.value("step", bandStep), 1.0f);
        jitterMeters = b.value("jitter", jitterMeters);
    }
}

namespace {

struct Sums {
    float gdd, cdd; // since midwinter / since midsummer (climate degree-days)
};

Sums sumsAt(const PhenologyParams& p, float phase, float altitude) {
    const double mean = p.meanTemp - p.lapse * altitude;
    // Warmth: T - base = (mean - base) - amp cos(2 pi x), counted from midwinter (x = 0).
    const double gdd = p.climateDays * positivePart(mean - p.gddBase, p.seasonAmp, phase);
    // Chill: base - T = (base - mean) + amp cos(2 pi x); from midsummer x = 0.5 + y: (base - mean) - amp cos(2 pi y).
    const double sinceSummer = phase >= 0.5f ? phase - 0.5 : phase + 0.5;
    const double cdd = p.climateDays * positivePart(p.cddBase - mean, p.seasonAmp, sinceSummer);
    return {static_cast<float>(gdd), static_cast<float>(cdd)};
}

// Leaves that have fallen this season (share of a full canopy) at `phase`; zero before midsummer.
float fallen(const PhenologyParams& p, float phase, float altitude) {
    if (phase < 0.5f) return 0.0f;
    const Sums s = sumsAt(p, phase, altitude);
    return smooth(p.leafStart, p.leafFull, s.gdd) * smooth(p.fallStart, p.fallFull, s.cdd);
}

} // namespace

Phenology phenologyAt(const PhenologyParams& p, float phase, float altitude, float drought) {
    phase -= std::floor(phase);
    const Sums s = sumsAt(p, phase, altitude);
    const bool secondHalf = phase >= 0.5f; // the chill sum starts at midsummer; before it, nothing has turned yet
    Phenology r;
    r.gdd = s.gdd;
    r.cdd = s.cdd;
    r.leafOut = smooth(p.leafStart, p.leafFull, s.gdd);
    // What is still green at the end of the year carries over (D-W20): where it never gets cold enough for the leaves
    // to fall or the grass to rest (tropics, mild coasts), the warmth sum starting again at midwinter must not strip them.
    const Sums yearEnd = sumsAt(p, 0.9999f, altitude);
    const float carryLeaf = smooth(p.leafStart, p.leafFull, yearEnd.gdd) * (1.0f - smooth(p.fallStart, p.fallFull, yearEnd.cdd));
    const float carryGreen = 1.0f - smooth(p.dormantStart, p.dormantFull, yearEnd.cdd);
    if (!secondHalf) r.leafOut = std::max(r.leafOut, carryLeaf);
    r.autumn = secondHalf ? smooth(p.colorStart, p.colorFull, s.cdd) : 0.0f;
    const float fall = secondHalf ? smooth(p.fallStart, p.fallFull, s.cdd) : 0.0f;
    r.leafCover = r.leafOut * (1.0f - fall);
    r.bloom = secondHalf ? 0.0f : smooth(p.bloomStart, p.bloomPeak, s.gdd) * (1.0f - smooth(p.bloomPeak, p.bloomEnd, s.gdd));
    const float green = secondHalf ? 1.0f - smooth(p.dormantStart, p.dormantFull, s.cdd)
                                   : std::max(smooth(p.grassStart, p.grassFull, s.gdd), carryGreen);
    // Grass that never greens (high up) stays dormant; drought browns green grass in summer.
    r.grassDry = std::max(p.winterBrown * (1.0f - green), std::clamp(drought, 0.0f, 1.0f) * green);

    // Leaf litter: every season's fall decays exponentially. The climate repeats every year, so older seasons add a
    // geometric series over the same autumn curve.
    constexpr int N = 24;
    const float tau = p.litterDecayYears;
    const float q = std::exp(-1.0f / tau);
    const float older = q / (1.0f - q); // sum over k >= 1 of q^k
    float amount = 0.0f, ageSum = 0.0f;
    float prev = 0.0f;
    for (int j = 0; j < N; ++j) {
        const float pj = 0.5f + 0.5f * static_cast<float>(j + 1) / N;
        const float f = fallen(p, pj - 1e-4f, altitude);
        const float dF = std::max(f - prev, 0.0f);
        prev = f;
        const float mid = pj - 0.25f / N;
        // This season (only what has fallen by now) ...
        if (secondHalf && mid <= phase) {
            const float age = phase - mid;
            const float w = dF * std::exp(-age / tau);
            amount += w;
            ageSum += w * age;
        }
        // ... and the earlier ones (age phase + k - mid, k >= 1).
        const float age1 = phase + 1.0f - mid;
        const float w = dF * std::exp(-age1 / tau) / q * older; // q^-1: exp(-(age1 - 1)/tau) * sum q^k
        amount += w;
        ageSum += w * (age1 - 1.0f + 1.0f / (1.0f - q)); // mean age: sum k q^k / sum q^k = 1 / (1 - q)
    }
    r.litter = amount;
    r.litterAge = amount > 1e-5f ? ageSum / amount : 0.0f;
    return r;
}

PhenologyProfile phenologyProfile(const PhenologyParams& p, float phase, float drought) {
    PhenologyProfile prof;
    for (int i = 0; i < PhenologyProfile::SIZE; ++i)
        prof.bands[i] = phenologyAt(p, phase, p.bandBase + p.bandStep * static_cast<float>(i), drought);
    return prof;
}

} // namespace vox
