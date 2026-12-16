#include "audio/Synth.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <functional>
#include <stdexcept>

namespace vox::audio::synth {

namespace {

constexpr float PI = 3.14159265f;
constexpr float SR = static_cast<float>(SAMPLE_RATE);

using Buffer = std::vector<float>;

int samplesFor(float seconds) { return static_cast<int>(seconds * SR); }

// RBJ biquad.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    static Biquad bandpass(float f, float q) {
        Biquad b;
        const float w = 2 * PI * std::min(f, SR * 0.45f) / SR, alpha = std::sin(w) / (2 * q), a0 = 1 + alpha;
        b.b0 = alpha / a0;
        b.b1 = 0;
        b.b2 = -alpha / a0;
        b.a1 = -2 * std::cos(w) / a0;
        b.a2 = (1 - alpha) / a0;
        return b;
    }
    static Biquad lowpass(float f, float q = 0.707f) {
        Biquad b;
        const float w = 2 * PI * std::min(f, SR * 0.45f) / SR, alpha = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + alpha;
        b.b0 = (1 - c) / 2 / a0;
        b.b1 = (1 - c) / a0;
        b.b2 = (1 - c) / 2 / a0;
        b.a1 = -2 * c / a0;
        b.a2 = (1 - alpha) / a0;
        return b;
    }
    static Biquad highpass(float f, float q = 0.707f) {
        Biquad b;
        const float w = 2 * PI * std::min(f, SR * 0.45f) / SR, alpha = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + alpha;
        b.b0 = (1 + c) / 2 / a0;
        b.b1 = -(1 + c) / a0;
        b.b2 = (1 + c) / 2 / a0;
        b.a1 = -2 * c / a0;
        b.a2 = (1 - alpha) / a0;
        return b;
    }
    float operator()(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

void filter(Buffer& b, Biquad f) {
    for (float& v : b) v = f(v);
}

// White noise burst with an attack/decay envelope added at `t0`.
void noiseBurst(Buffer& out, Rng& rng, float t0, float attack, float decay, float amp, Biquad f) {
    const int start = samplesFor(t0);
    const int len = samplesFor(attack + decay * 6.0f);
    for (int i = 0; i < len && start + i < static_cast<int>(out.size()); ++i) {
        const float t = static_cast<float>(i) / SR;
        const float env = t < attack ? t / std::max(attack, 1e-5f) : std::exp(-(t - attack) / std::max(decay, 1e-5f));
        out[start + i] += f((rng.uniform() * 2 - 1)) * env * amp;
    }
}

// Decaying sine (optionally gliding in frequency).
void tone(Buffer& out, float t0, float freq, float decay, float amp, float glide = 0.0f, float phase = 0.0f) {
    const int start = samplesFor(t0);
    const int len = samplesFor(decay * 7.0f);
    float ph = phase;
    for (int i = 0; i < len && start + i < static_cast<int>(out.size()); ++i) {
        const float t = static_cast<float>(i) / SR;
        const float f = freq * (1.0f + glide * (1.0f - std::exp(-t / 0.02f)));
        ph += 2 * PI * f / SR;
        out[start + i] += std::sin(ph) * std::exp(-t / decay) * amp;
    }
}

// Many short filtered grains spread over [t0, t0+span] with density shaped by `shape(u)` (u = 0..1).
void grains(Buffer& out, Rng& rng, float t0, float span, int count, float fLo, float fHi, float q, float grainDecay, float amp,
            const std::function<float(float)>& shape) {
    for (int g = 0; g < count; ++g) {
        float u = rng.uniform();
        // Rejection sampling of the density shape.
        for (int tries = 0; tries < 8 && rng.uniform() > shape(u); ++tries) u = rng.uniform();
        const float f = fLo * std::pow(fHi / fLo, rng.uniform());
        noiseBurst(out, rng, t0 + u * span, 0.0003f, grainDecay * rng.range(0.5f, 1.5f), amp * rng.range(0.3f, 1.0f) * shape(u),
                   Biquad::bandpass(f, q));
    }
}

// Water bubble (Minnaert resonance): sine whose pitch rises as the bubble surfaces.
void bubble(Buffer& out, float t0, float freq, float decay, float amp) { tone(out, t0, freq, decay, amp, 0.35f); }

void normalize(Buffer& b, float peak) {
    float m = 0.0f;
    for (float v : b) m = std::max(m, std::abs(v));
    if (m > 0.0f)
        for (float& v : b) v *= peak / m;
}

// Short fades so clips never click at start or end.
void fadeEdges(Buffer& b, float inSec = 0.001f, float outSec = 0.02f) {
    const int fi = std::min<int>(samplesFor(inSec), static_cast<int>(b.size()));
    const int fo = std::min<int>(samplesFor(outSec), static_cast<int>(b.size()));
    for (int i = 0; i < fi; ++i) b[i] *= static_cast<float>(i) / fi;
    for (int i = 0; i < fo; ++i) b[b.size() - 1 - i] *= static_cast<float>(i) / fo;
}

// Trims trailing near-silence (keeps 10 ms).
void trim(Buffer& b, float threshold = 0.0005f) {
    int last = static_cast<int>(b.size()) - 1;
    while (last > 0 && std::abs(b[last]) < threshold) --last;
    b.resize(std::min<size_t>(b.size(), static_cast<size_t>(last) + samplesFor(0.01f)));
}

const auto FLAT = [](float) { return 1.0f; };
const auto FRONT = [](float u) { return std::exp(-u * 3.0f); };
const auto ROLL = [](float u) { return std::sin(PI * std::min(u * 1.3f, 1.0f)) + 0.05f; };

// ---------------------------------------------------------------------------------------------------------------
// Footsteps: heel strike, then the roll to the toe (second, weaker event 50-110 ms later).
// ---------------------------------------------------------------------------------------------------------------
Buffer step(const std::string& surface, Rng& rng) {
    Buffer b(samplesFor(0.45f), 0.0f);
    const float toe = rng.range(0.05f, 0.11f);
    const float heelAmp = rng.range(0.8f, 1.0f), toeAmp = rng.range(0.35f, 0.6f);
    auto thud = [&](float t, float amp, float cutoff) {
        noiseBurst(b, rng, t, 0.002f, 0.018f, amp, Biquad::lowpass(cutoff));
        tone(b, t, rng.range(70.0f, 110.0f), 0.025f, amp * 0.5f);
    };
    if (surface == "grass") {
        thud(0.0f, 0.35f * heelAmp, 300.0f);
        grains(b, rng, 0.0f, 0.12f, 70, 2500.0f, 8000.0f, 1.2f, 0.0015f, 0.5f * heelAmp, FRONT);
        grains(b, rng, toe, 0.12f, 45, 3000.0f, 9000.0f, 1.2f, 0.0012f, 0.45f * toeAmp, FRONT);
        noiseBurst(b, rng, 0.0f, 0.01f, 0.06f, 0.12f, Biquad::bandpass(4500.0f, 0.8f));
    } else if (surface == "dirt") {
        thud(0.0f, 0.9f * heelAmp, 450.0f);
        thud(toe, 0.5f * toeAmp, 500.0f);
        grains(b, rng, 0.005f, 0.1f, 18, 800.0f, 3000.0f, 1.5f, 0.002f, 0.25f, FRONT);
        noiseBurst(b, rng, toe + 0.02f, 0.02f, 0.04f, 0.06f, Biquad::bandpass(2000.0f, 0.7f)); // scuff
    } else if (surface == "mud") {
        thud(0.0f, 0.8f * heelAmp, 350.0f);
        // Squelch: resonant band sweeping up as the foot sinks in, then the suck when it lifts.
        for (int k = 0; k < 3; ++k) {
            Biquad f = Biquad::bandpass(rng.range(350.0f, 600.0f), 6.0f);
            noiseBurst(b, rng, 0.01f + k * 0.02f, 0.01f, 0.04f, 0.5f, f);
        }
        tone(b, toe + 0.08f, rng.range(250.0f, 400.0f), 0.03f, 0.35f, 1.2f);
        noiseBurst(b, rng, toe + 0.08f, 0.01f, 0.05f, 0.25f, Biquad::bandpass(900.0f, 3.0f));
    } else if (surface == "sand") {
        noiseBurst(b, rng, 0.0f, 0.025f, 0.07f, 0.6f * heelAmp, Biquad::lowpass(1600.0f));
        noiseBurst(b, rng, toe, 0.03f, 0.08f, 0.45f * toeAmp, Biquad::bandpass(1800.0f, 0.6f));
        grains(b, rng, 0.0f, 0.2f, 40, 1500.0f, 5000.0f, 1.0f, 0.002f, 0.12f, ROLL);
    } else if (surface == "gravel") {
        thud(0.0f, 0.4f * heelAmp, 400.0f);
        grains(b, rng, 0.0f, 0.16f, 110, 1500.0f, 6500.0f, 6.0f, 0.004f, 0.8f * heelAmp, FRONT);
        grains(b, rng, toe, 0.14f, 70, 1800.0f, 7000.0f, 6.0f, 0.004f, 0.6f * toeAmp, FRONT);
    } else if (surface == "stone") {
        noiseBurst(b, rng, 0.0f, 0.0005f, 0.004f, 1.0f * heelAmp, Biquad::bandpass(rng.range(1800.0f, 3200.0f), 1.0f));
        tone(b, 0.0f, rng.range(160.0f, 220.0f), 0.018f, 0.45f * heelAmp);
        noiseBurst(b, rng, toe, 0.0005f, 0.004f, 0.7f * toeAmp, Biquad::bandpass(rng.range(2500.0f, 4000.0f), 1.0f));
        noiseBurst(b, rng, toe + 0.015f, 0.02f, 0.03f, 0.08f, Biquad::bandpass(5000.0f, 0.7f)); // grit scuff
    } else if (surface == "wood") {
        noiseBurst(b, rng, 0.0f, 0.0008f, 0.006f, 0.5f * heelAmp, Biquad::bandpass(1500.0f, 1.0f));
        const float f0 = rng.range(110.0f, 150.0f);
        tone(b, 0.0f, f0, 0.06f, 0.6f * heelAmp);
        tone(b, 0.0f, f0 * 2.3f, 0.04f, 0.35f * heelAmp);
        tone(b, 0.0f, f0 * 3.9f, 0.025f, 0.2f * heelAmp);
        tone(b, toe, f0 * 1.1f, 0.05f, 0.35f * toeAmp);
        noiseBurst(b, rng, toe, 0.0008f, 0.005f, 0.3f * toeAmp, Biquad::bandpass(1800.0f, 1.0f));
        if (rng.chance(0.4f)) tone(b, toe + 0.05f, rng.range(500.0f, 900.0f), 0.04f, 0.08f, -0.1f); // creak
    } else if (surface == "snow") {
        thud(0.0f, 0.25f, 300.0f);
        grains(b, rng, 0.01f, 0.2f, 160, 900.0f, 3500.0f, 4.0f, 0.003f, 0.6f * heelAmp, ROLL);
        grains(b, rng, toe + 0.05f, 0.15f, 90, 1100.0f, 4000.0f, 4.0f, 0.003f, 0.4f * toeAmp, ROLL);
    } else if (surface == "ice" || surface == "glass") {
        const float hi = surface == "glass" ? 1.4f : 1.0f;
        noiseBurst(b, rng, 0.0f, 0.0003f, 0.003f, 0.9f * heelAmp, Biquad::bandpass(5000.0f * hi, 1.2f));
        tone(b, 0.0f, rng.range(1900.0f, 2400.0f) * hi, 0.04f, 0.12f);
        tone(b, 0.0f, rng.range(3000.0f, 3600.0f) * hi, 0.03f, 0.08f);
        noiseBurst(b, rng, toe, 0.0003f, 0.003f, 0.6f * toeAmp, Biquad::bandpass(5500.0f * hi, 1.2f));
    } else if (surface == "metal") {
        noiseBurst(b, rng, 0.0f, 0.0005f, 0.004f, 0.8f * heelAmp, Biquad::bandpass(2500.0f, 1.0f));
        for (float f : {523.0f, 1340.0f, 2210.0f, 3170.0f}) tone(b, 0.0f, f * rng.range(0.97f, 1.03f), 0.12f, 0.12f);
        noiseBurst(b, rng, toe, 0.0005f, 0.004f, 0.5f * toeAmp, Biquad::bandpass(3000.0f, 1.0f));
    } else if (surface == "leaves") {
        thud(0.0f, 0.3f, 350.0f);
        grains(b, rng, 0.0f, 0.25f, 60, 2000.0f, 7000.0f, 2.0f, 0.004f, 0.7f * heelAmp, ROLL);
        noiseBurst(b, rng, 0.0f, 0.03f, 0.08f, 0.2f, Biquad::bandpass(3500.0f, 0.7f));
    } else if (surface == "thatch") {
        grains(b, rng, 0.0f, 0.2f, 70, 2500.0f, 8000.0f, 1.5f, 0.003f, 0.6f * heelAmp, ROLL);
        noiseBurst(b, rng, 0.0f, 0.02f, 0.06f, 0.25f, Biquad::bandpass(4000.0f, 0.6f));
        thud(0.0f, 0.3f, 400.0f);
    } else if (surface == "fungus") {
        thud(0.0f, 0.5f * heelAmp, 600.0f);
        noiseBurst(b, rng, 0.005f, 0.01f, 0.03f, 0.35f, Biquad::bandpass(rng.range(600.0f, 900.0f), 4.0f));
    } else if (surface == "water") { // wading in shallow water
        noiseBurst(b, rng, 0.0f, 0.01f, 0.06f, 0.8f * heelAmp, Biquad::bandpass(1400.0f, 0.6f));
        noiseBurst(b, rng, 0.04f, 0.03f, 0.08f, 0.4f, Biquad::bandpass(2600.0f, 0.8f));
        for (int k = 0; k < 6; ++k)
            bubble(b, rng.range(0.02f, 0.25f), rng.range(500.0f, 1600.0f), rng.range(0.008f, 0.025f), rng.range(0.1f, 0.3f));
    } else {
        throw std::runtime_error("No step synthesis for " + surface);
    }
    return b;
}

// Plants brushing against the legs.
Buffer rustle(const std::string& kind, Rng& rng) {
    Buffer b(samplesFor(0.5f), 0.0f);
    const bool grass = kind == "grass";
    const float len = rng.range(0.22f, 0.38f);
    for (int k = 0; k < 4; ++k) {
        const float t = rng.range(0.0f, len * 0.6f);
        noiseBurst(b, rng, t, rng.range(0.03f, 0.08f), rng.range(0.04f, 0.09f), rng.range(0.4f, 1.0f),
                   Biquad::bandpass(grass ? rng.range(4500.0f, 7500.0f) : rng.range(2500.0f, 5000.0f), 0.9f));
    }
    grains(b, rng, 0.0f, len, grass ? 30 : 50, grass ? 4000.0f : 2000.0f, 9000.0f, 1.5f, 0.0015f, 0.35f, ROLL);
    filter(b, Biquad::highpass(grass ? 1500.0f : 800.0f));
    return b;
}

Buffer landBody(Rng& rng) {
    Buffer b(samplesFor(0.35f), 0.0f);
    tone(b, 0.0f, rng.range(55.0f, 75.0f), 0.06f, 1.0f);
    noiseBurst(b, rng, 0.0f, 0.003f, 0.04f, 0.8f, Biquad::lowpass(300.0f));
    noiseBurst(b, rng, 0.0f, 0.005f, 0.05f, 0.15f, Biquad::bandpass(1200.0f, 0.7f)); // cloth
    return b;
}

Buffer jumpWhoosh(Rng& rng) {
    Buffer b(samplesFor(0.3f), 0.0f);
    noiseBurst(b, rng, 0.0f, 0.06f, 0.05f, 0.7f, Biquad::bandpass(rng.range(500.0f, 800.0f), 0.8f));
    noiseBurst(b, rng, 0.02f, 0.05f, 0.04f, 0.3f, Biquad::bandpass(1800.0f, 1.0f));
    return b;
}

Buffer splash(Rng& rng, float size) {
    Buffer b(samplesFor(0.4f + size * 0.8f), 0.0f);
    noiseBurst(b, rng, 0.0f, 0.005f, 0.05f + size * 0.12f, 1.0f, Biquad::bandpass(1200.0f, 0.5f));
    noiseBurst(b, rng, 0.0f, 0.002f, 0.02f, 0.6f, Biquad::lowpass(400.0f));
    noiseBurst(b, rng, 0.05f, 0.05f, 0.1f + size * 0.15f, 0.5f, Biquad::bandpass(3000.0f, 0.7f));
    const int n = static_cast<int>(10 + size * 40);
    for (int k = 0; k < n; ++k)
        bubble(b, rng.range(0.02f, 0.3f + size * 0.6f), rng.range(400.0f, 2500.0f), rng.range(0.006f, 0.03f),
               rng.range(0.05f, 0.25f) * (1.0f - 0.5f * rng.uniform()));
    return b;
}

Buffer swimStroke(Rng& rng) {
    Buffer b(samplesFor(0.7f), 0.0f);
    Biquad f = Biquad::bandpass(rng.range(700.0f, 1100.0f), 0.7f);
    const int n = samplesFor(0.45f);
    for (int i = 0; i < n; ++i) {
        const float u = static_cast<float>(i) / n;
        b[i] += f(rng.uniform() * 2 - 1) * std::sin(PI * u) * (0.6f + 0.4f * std::sin(u * 18.0f));
    }
    for (int k = 0; k < 8; ++k) bubble(b, rng.range(0.1f, 0.5f), rng.range(600.0f, 2000.0f), rng.range(0.006f, 0.02f), 0.15f);
    return b;
}

Buffer drip(Rng& rng, bool pool) {
    Buffer b(samplesFor(0.25f), 0.0f);
    if (pool) {
        noiseBurst(b, rng, 0.0f, 0.0002f, 0.002f, 0.3f, Biquad::highpass(3000.0f));
        bubble(b, 0.002f, rng.range(1100.0f, 2600.0f), rng.range(0.02f, 0.045f), 1.0f);
    } else {
        noiseBurst(b, rng, 0.0f, 0.0002f, 0.0025f, 1.0f, Biquad::bandpass(rng.range(3000.0f, 5000.0f), 1.5f));
        tone(b, 0.0f, rng.range(2500.0f, 3800.0f), 0.006f, 0.3f);
        noiseBurst(b, rng, 0.004f, 0.002f, 0.01f, 0.15f, Biquad::highpass(6000.0f)); // spray
    }
    return b;
}

Buffer dig(const std::string& kind, Rng& rng) {
    Buffer b(samplesFor(0.6f), 0.0f);
    if (kind == "stone") {
        noiseBurst(b, rng, 0.0f, 0.0004f, 0.006f, 1.0f, Biquad::bandpass(rng.range(1500.0f, 2500.0f), 1.5f));
        tone(b, 0.0f, rng.range(800.0f, 1300.0f), 0.03f, 0.3f);
        grains(b, rng, 0.03f, 0.35f, 60, 1500.0f, 6000.0f, 5.0f, 0.004f, 0.5f, FRONT); // falling chips
    } else if (kind == "wood") {
        noiseBurst(b, rng, 0.0f, 0.0006f, 0.006f, 0.8f, Biquad::bandpass(2000.0f, 1.2f));
        tone(b, 0.0f, rng.range(180.0f, 240.0f), 0.05f, 0.6f);
        tone(b, 0.0f, rng.range(420.0f, 520.0f), 0.03f, 0.3f);
        grains(b, rng, 0.02f, 0.2f, 20, 2000.0f, 6000.0f, 2.0f, 0.003f, 0.2f, FRONT); // splinters
    } else if (kind == "foliage") {
        return rustle("foliage", rng);
    } else { // soft: earth, sand, snow
        noiseBurst(b, rng, 0.0f, 0.004f, 0.04f, 0.8f, Biquad::lowpass(600.0f));
        grains(b, rng, 0.02f, 0.45f, 90, 600.0f, 3500.0f, 2.0f, 0.004f, 0.6f, FRONT); // crumbling
    }
    return b;
}

Buffer place(const std::string& kind, Rng& rng) {
    Buffer b(samplesFor(0.35f), 0.0f);
    if (kind == "stone") {
        noiseBurst(b, rng, 0.0f, 0.0005f, 0.005f, 0.9f, Biquad::bandpass(rng.range(900.0f, 1400.0f), 1.5f));
        tone(b, 0.0f, rng.range(200.0f, 280.0f), 0.03f, 0.6f);
    } else if (kind == "wood") {
        tone(b, 0.0f, rng.range(150.0f, 200.0f), 0.05f, 0.8f);
        tone(b, 0.0f, rng.range(380.0f, 450.0f), 0.03f, 0.3f);
        noiseBurst(b, rng, 0.0f, 0.0006f, 0.004f, 0.5f, Biquad::bandpass(1600.0f, 1.0f));
    } else {
        noiseBurst(b, rng, 0.0f, 0.003f, 0.03f, 1.0f, Biquad::lowpass(500.0f));
        grains(b, rng, 0.0f, 0.1f, 25, 800.0f, 3000.0f, 2.0f, 0.003f, 0.3f, FRONT);
    }
    return b;
}

// Seamless loop: generate `seconds + fade`, then cross-fade the tail over the head (equal power).
Buffer makeLoop(float seconds, float fade, const std::function<void(Buffer&)>& gen) {
    Buffer raw(samplesFor(seconds + fade), 0.0f);
    gen(raw);
    const int L = samplesFor(seconds), F = samplesFor(fade);
    Buffer out(raw.begin(), raw.begin() + L);
    for (int i = 0; i < F; ++i) {
        const float u = static_cast<float>(i) / F;
        out[i] = raw[i] * std::sin(u * PI * 0.5f) + raw[L + i] * std::cos(u * PI * 0.5f);
    }
    return out;
}

// Babbling brook: soft noise bed plus many bubbles and small splashes, density swelling slowly.
Buffer streamLoop(Rng& rng) {
    return makeLoop(8.0f, 0.5f, [&](Buffer& b) {
        Biquad lp = Biquad::lowpass(2500.0f), hp = Biquad::highpass(150.0f);
        for (size_t i = 0; i < b.size(); ++i) b[i] += hp(lp(rng.uniform() * 2 - 1)) * 0.12f;
        const float dur = static_cast<float>(b.size()) / SR;
        for (float t = 0.0f; t < dur;) {
            const float density = 35.0f + 25.0f * std::sin(t * 1.3f) * std::sin(t * 0.37f);
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / density;
            bubble(b, t, rng.range(350.0f, 2200.0f), rng.range(0.006f, 0.035f), rng.range(0.05f, 0.35f));
            if (rng.chance(0.08f)) noiseBurst(b, rng, t, 0.004f, 0.03f, 0.25f, Biquad::bandpass(rng.range(800.0f, 2500.0f), 1.0f));
        }
    });
}

// Larger river: broadband rush with slow surges, fewer distinct bubbles.
Buffer riverLoop(Rng& rng) {
    return makeLoop(10.0f, 0.8f, [&](Buffer& b) {
        Biquad lp = Biquad::lowpass(1400.0f), hp = Biquad::highpass(60.0f), lp2 = Biquad::lowpass(5000.0f);
        float brown = 0.0f;
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR;
            const float w = rng.uniform() * 2 - 1;
            brown = brown * 0.995f + w * 0.05f;
            const float surge = 0.8f + 0.2f * std::sin(t * 0.9f) + 0.1f * std::sin(t * 2.3f + 1.0f);
            b[i] += hp(lp(w) * 0.5f + brown * 1.2f) * surge * 0.6f + lp2(w) * 0.05f;
        }
        const float dur = static_cast<float>(b.size()) / SR;
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / 12.0f;
            bubble(b, t, rng.range(300.0f, 1200.0f), rng.range(0.01f, 0.04f), rng.range(0.05f, 0.15f));
        }
    });
}

} // namespace

std::vector<ClipSpec> generateAll() {
    std::vector<ClipSpec> clips;
    auto add = [&](const std::string& name, Buffer b, float peak) {
        trim(b);
        fadeEdges(b);
        normalize(b, peak);
        clips.push_back({name, std::move(b)});
    };
    auto rngFor = [](const std::string& name) {
        u64 h = 0xA0D10;
        for (char c : name) h = hashCombine(h, static_cast<u64>(c));
        return Rng(h);
    };
    for (const char* s : {"grass", "dirt", "mud", "sand", "gravel", "stone", "wood", "snow", "ice", "glass", "metal", "leaves",
                          "thatch", "fungus", "water"})
        for (int v = 0; v < 6; ++v) {
            const std::string name = std::format("step_{}_{:02}", s, v);
            Rng rng = rngFor(name);
            add(name, step(s, rng), 0.7f);
        }
    for (const char* k : {"grass", "foliage"})
        for (int v = 0; v < 6; ++v) {
            const std::string name = std::format("rustle_{}_{:02}", k, v);
            Rng rng = rngFor(name);
            add(name, rustle(k, rng), 0.6f);
        }
    for (int v = 0; v < 3; ++v) {
        Rng r1 = rngFor(std::format("land_body_{:02}", v));
        add(std::format("land_body_{:02}", v), landBody(r1), 0.8f);
        Rng r2 = rngFor(std::format("jump_{:02}", v));
        add(std::format("jump_{:02}", v), jumpWhoosh(r2), 0.5f);
        Rng r3 = rngFor(std::format("splash_big_{:02}", v));
        add(std::format("splash_big_{:02}", v), splash(r3, 1.0f), 0.8f);
    }
    for (int v = 0; v < 4; ++v) {
        Rng r = rngFor(std::format("swim_{:02}", v));
        add(std::format("swim_{:02}", v), swimStroke(r), 0.6f);
        for (const char* k : {"soft", "stone", "wood"}) {
            Rng rd = rngFor(std::format("dig_{}_{:02}", k, v));
            add(std::format("dig_{}_{:02}", k, v), dig(k, rd), 0.7f);
            Rng rp = rngFor(std::format("place_{}_{:02}", k, v));
            add(std::format("place_{}_{:02}", k, v), place(k, rp), 0.7f);
        }
    }
    for (int v = 0; v < 6; ++v) {
        Rng r1 = rngFor(std::format("drip_pool_{:02}", v));
        add(std::format("drip_pool_{:02}", v), drip(r1, true), 0.7f);
        Rng r2 = rngFor(std::format("drip_rock_{:02}", v));
        add(std::format("drip_rock_{:02}", v), drip(r2, false), 0.6f);
    }
    {
        Rng r = rngFor("water_stream_loop");
        Buffer b = streamLoop(r);
        normalize(b, 0.6f);
        clips.push_back({"water_stream_loop", std::move(b)});
        Rng r2 = rngFor("water_river_loop");
        Buffer b2 = riverLoop(r2);
        normalize(b2, 0.6f);
        clips.push_back({"water_river_loop", std::move(b2)});
    }
    return clips;
}

void writeWav(const std::filesystem::path& file, const std::vector<float>& samples, u32 sampleRate) {
    std::FILE* f = std::fopen(file.string().c_str(), "wb");
    if (!f) throw std::runtime_error("Cannot write " + file.string());
    const u32 dataBytes = static_cast<u32>(samples.size() * 2);
    auto u32w = [&](u32 v) { std::fwrite(&v, 4, 1, f); };
    auto u16w = [&](u16 v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32w(36 + dataBytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32w(16);
    u16w(1);
    u16w(1);
    u32w(sampleRate);
    u32w(sampleRate * 2);
    u16w(2);
    u16w(16);
    std::fwrite("data", 1, 4, f);
    u32w(dataBytes);
    std::vector<i16> pcm(samples.size());
    for (size_t i = 0; i < samples.size(); ++i)
        pcm[i] = static_cast<i16>(std::lround(std::clamp(samples[i], -1.0f, 1.0f) * 32767.0f));
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}

int writeAll(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    const auto clips = generateAll();
    for (const auto& c : clips) writeWav(dir / (c.name + ".wav"), c.samples, SAMPLE_RATE);
    return static_cast<int>(clips.size());
}

} // namespace vox::audio::synth
