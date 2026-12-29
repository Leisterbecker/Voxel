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
// Sample rate of the clip being generated (WAV export: SAMPLE_RATE; runtime clips: the engine rate).
thread_local float SR = static_cast<float>(SAMPLE_RATE);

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

// Smooth value noise in [-1, 1] over time (cells of `period` seconds), deterministic per seed.
float valueNoise(float t, float period, u64 seed) {
    const float x = t / period;
    const i64 i = static_cast<i64>(std::floor(x));
    const float f = x - static_cast<float>(i), u = f * f * (3 - 2 * f);
    const float a = hashToFloat(hash2(i, 0, seed)) * 2 - 1, b = hashToFloat(hash2(i + 1, 0, seed)) * 2 - 1;
    return a + (b - a) * u;
}

// Babbling brook. Mostly noise: water over stones is broadband; the "babble" comes from fast, irregular swells and
// from a few moving resonances (gurgling), not from tones. Bubbles are kept very short and quiet so they fuse into
// the texture - long, rising bubble tones on their own sound like bird chirps.
Buffer streamLoop(Rng& rng) {
    return makeLoop(8.0f, 0.5f, [&](Buffer& b) {
        const float dur = static_cast<float>(b.size()) / SR;
        Biquad hp = Biquad::highpass(120.0f), lp = Biquad::lowpass(6000.0f);
        // Gurgle layers: band-passed noise with slowly wandering centers (low Q, so no pitch is heard).
        constexpr int G = 3;
        Biquad gurgle[G];
        const float centers[G] = {450.0f, 1100.0f, 2400.0f};
        const int block = std::max(1, samplesFor(0.005f));
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR;
            const float w = rng.uniform() * 2 - 1;
            // Babble: fast irregular amplitude swells (30-80 ms) on the broadband bed.
            const float babble = 0.55f + 0.45f * valueNoise(t, 0.045f, 61) * valueNoise(t, 0.11f, 62);
            float y = hp(lp(w)) * 0.35f * babble;
            for (int g = 0; g < G; ++g) {
                if (i % static_cast<size_t>(block) == 0) {
                    const float c = centers[g] * (1.0f + 0.35f * valueNoise(t, 0.09f + 0.05f * g, 70 + g));
                    const Biquad n = Biquad::bandpass(c, 1.4f);
                    gurgle[g].b0 = n.b0, gurgle[g].b1 = n.b1, gurgle[g].b2 = n.b2, gurgle[g].a1 = n.a1, gurgle[g].a2 = n.a2;
                }
                y += gurgle[g](w) * 0.25f * std::max(0.0f, valueNoise(t, 0.07f, 80 + g));
            }
            b[i] = y;
        }
        // Many tiny, quiet bubbles and splashes that blend into the noise.
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / 140.0f;
            tone(b, t, rng.range(300.0f, 1300.0f), rng.range(0.002f, 0.006f), rng.range(0.01f, 0.05f), 0.1f);
            if (rng.chance(0.15f))
                noiseBurst(b, rng, t, 0.002f, rng.range(0.01f, 0.04f), rng.range(0.1f, 0.3f), Biquad::bandpass(rng.range(600.0f, 3000.0f), 0.8f));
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
            tone(b, t, rng.range(300.0f, 1000.0f), rng.range(0.004f, 0.012f), rng.range(0.02f, 0.06f), 0.1f);
        }
    });
}


// ---------------------------------------------------------------------------------------------------------------
// Weather loops (generated at load time at the engine rate, see generate()).
// ---------------------------------------------------------------------------------------------------------------


// Wind in the open: low broadband roar with slow swells (gusts are added at runtime).
Buffer windBed(Rng& rng) {
    return makeLoop(10.0f, 1.0f, [&](Buffer& b) {
        Biquad lp = Biquad::lowpass(500.0f), lp2 = Biquad::lowpass(1800.0f), hp = Biquad::highpass(40.0f);
        float brown = 0.0f;
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR, w = rng.uniform() * 2 - 1;
            brown = brown * 0.997f + w * 0.03f;
            const float swell = 0.75f + 0.25f * valueNoise(t, 1.7f, 11);
            b[i] = hp(lp(w) * 0.6f + brown * 1.5f + lp2(w) * 0.08f * (0.5f + 0.5f * valueNoise(t, 0.6f, 12))) * swell;
        }
    });
}

// Strong wind: howling resonances sweeping with the gusts, whistling at edges.
Buffer windStrong(Rng& rng) {
    return makeLoop(10.0f, 1.0f, [&](Buffer& b) {
        Biquad lp = Biquad::lowpass(900.0f);
        for (size_t i = 0; i < b.size(); ++i) b[i] = lp(rng.uniform() * 2 - 1) * 0.5f;
        // Two moving band-pass "howls": filter the noise again with slowly changing centers.
        for (int k = 0; k < 2; ++k) {
            const u64 seed = 21 + k;
            const int block = samplesFor(0.01f);
            Biquad bp;
            for (size_t i = 0; i < b.size(); ++i) {
                const float t = static_cast<float>(i) / SR;
                if (i % static_cast<size_t>(block) == 0) {
                    const float f = 450.0f + 350.0f * k + 250.0f * valueNoise(t, 2.3f + k, seed);
                    const Biquad n = Biquad::bandpass(f, 9.0f);
                    bp.b0 = n.b0, bp.b1 = n.b1, bp.b2 = n.b2, bp.a1 = n.a1, bp.a2 = n.a2;
                }
                b[i] += bp(rng.uniform() * 2 - 1) * 0.35f * (0.6f + 0.4f * valueNoise(t, 1.1f, seed + 7));
            }
        }
    });
}

// Leaves in the wind: dense flutter of tiny rustles, swelling with gusts.
Buffer windLeaves(Rng& rng, bool needles) {
    return makeLoop(8.0f, 0.8f, [&](Buffer& b) {
        Biquad hp = Biquad::highpass(needles ? 2500.0f : 1200.0f), lp = Biquad::lowpass(needles ? 9000.0f : 7000.0f);
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR;
            const float env = 0.55f + 0.45f * valueNoise(t, needles ? 1.4f : 0.9f, needles ? 31 : 32);
            b[i] = lp(hp(rng.uniform() * 2 - 1)) * env * (needles ? 0.5f : 0.35f);
        }
        if (!needles) {
            const float dur = static_cast<float>(b.size()) / SR;
            for (float t = 0.0f; t < dur;) {
                t += -std::log(std::max(rng.uniform(), 1e-4f)) / 180.0f;
                noiseBurst(b, rng, t, 0.001f, rng.range(0.003f, 0.012f), rng.range(0.1f, 0.4f) * (0.6f + 0.4f * valueNoise(t, 0.9f, 32)),
                           Biquad::bandpass(rng.range(2000.0f, 6000.0f), 1.5f));
            }
        }
    });
}

// Grass in the wind: soft swishing waves rolling over the meadow.
Buffer windGrass(Rng& rng) {
    return makeLoop(8.0f, 0.8f, [&](Buffer& b) {
        Biquad bp = Biquad::bandpass(3000.0f, 0.5f);
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR;
            const float wave = std::max(0.0f, valueNoise(t, 1.3f, 41)) * 0.8f + 0.2f;
            b[i] = bp(rng.uniform() * 2 - 1) * wave * 0.5f;
        }
    });
}

// Rain hitting a surface: many drops (grains) of the surface's character over a soft hiss.
Buffer rainOn(const std::string& kind, Rng& rng) {
    return makeLoop(6.0f, 0.5f, [&](Buffer& b) {
        Biquad hiss = kind == "distant" ? Biquad::lowpass(4000.0f) : Biquad::bandpass(5000.0f, 0.5f);
        const float hissAmp = kind == "distant" ? 0.6f : 0.12f;
        for (size_t i = 0; i < b.size(); ++i) b[i] = hiss(rng.uniform() * 2 - 1) * hissAmp;
        if (kind == "distant") return;
        const float dur = static_cast<float>(b.size()) / SR;
        const float rate = kind == "wood" ? 160.0f : (kind == "water" ? 350.0f : (kind == "hail" ? 110.0f : 600.0f));
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / rate;
            const float a = rng.range(0.1f, 1.0f);
            if (kind == "soft") {
                noiseBurst(b, rng, t, 0.0005f, 0.004f, a * 0.5f, Biquad::bandpass(rng.range(800.0f, 2500.0f), 1.2f));
            } else if (kind == "leaves") {
                noiseBurst(b, rng, t, 0.0003f, 0.003f, a * 0.6f, Biquad::bandpass(rng.range(2500.0f, 7000.0f), 2.0f));
                if (rng.chance(0.1f)) tone(b, t, rng.range(900.0f, 1600.0f), 0.01f, a * 0.15f); // leaf flick
            } else if (kind == "hard") {
                noiseBurst(b, rng, t, 0.0002f, 0.0015f, a * 0.7f, Biquad::bandpass(rng.range(3500.0f, 8000.0f), 1.5f));
            } else if (kind == "hail") { // a hard stone: click, dull knock of what it hits, one or two smaller hops
                const float body = rng.range(500.0f, 1700.0f);
                float at = t, amp = a * a;
                for (int hop = 0; hop < 3; ++hop) {
                    noiseBurst(b, rng, at, 0.0002f, 0.002f, amp * 0.7f, Biquad::bandpass(rng.range(3000.0f, 6500.0f), 1.2f));
                    noiseBurst(b, rng, at, 0.0004f, 0.007f, amp * 0.6f, Biquad::bandpass(body, 1.6f));
                    at += rng.range(0.05f, 0.14f) * (1.0f - 0.3f * static_cast<float>(hop));
                    amp *= rng.range(0.15f, 0.4f);
                    if (at > dur - 0.02f || rng.chance(0.4f)) break;
                }
            } else if (kind == "wood") {
                tone(b, t, rng.range(250.0f, 600.0f), rng.range(0.01f, 0.025f), a * 0.5f);
                noiseBurst(b, rng, t, 0.0003f, 0.002f, a * 0.3f, Biquad::bandpass(2000.0f, 1.0f));
            } else if (kind == "water") {
                noiseBurst(b, rng, t, 0.0002f, 0.002f, a * 0.3f, Biquad::highpass(4000.0f));
                if (rng.chance(0.3f)) bubble(b, t, rng.range(1500.0f, 4000.0f), rng.range(0.004f, 0.012f), a * 0.4f);
            } else {
                throw std::runtime_error("No rain synthesis for " + kind);
            }
        }
    });
}

// Blowing snow (D-S8). `drift`: loose snow hissing over the ground, a fine high rustle that swells with the streaks and
// a dense spray of tiny crystal ticks. `streak`: one streak sweeping past (stronger swells, a little lower). `pelt`:
// grains hitting hood and jacket, sparse dry ticks over a soft fabric whoosh.
Buffer snowDrift(const std::string& kind, Rng& rng) {
    const bool pelt = kind == "pelt", streak = kind == "streak";
    return makeLoop(8.0f, 0.8f, [&](Buffer& b) {
        Biquad hp = Biquad::highpass(pelt ? 700.0f : (streak ? 1500.0f : 2200.0f)), lp = Biquad::lowpass(pelt ? 2500.0f : 9000.0f);
        Biquad hp2 = Biquad::highpass(pelt ? 700.0f : (streak ? 1500.0f : 2200.0f));
        const u64 seed = pelt ? 51 : (streak ? 52 : 53);
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR;
            // Streaks: swells of ~0.5-2 s, sharper than the wind's (snow is carried in bands).
            const float sw = valueNoise(t, streak ? 0.7f : 1.1f, seed) * 0.5f + 0.5f, fast = valueNoise(t, 0.18f, seed + 1) * 0.5f + 0.5f;
            const float env = pelt ? 0.6f + 0.4f * sw : (streak ? 0.15f + 0.85f * sw * sw : 0.45f + 0.4f * sw + 0.15f * fast);
            b[i] = lp(hp2(hp(rng.uniform() * 2 - 1))) * env * (pelt ? 0.25f : 0.4f);
        }
        const float dur = static_cast<float>(b.size()) / SR;
        const float rate = pelt ? 45.0f : (streak ? 900.0f : 1400.0f);
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / rate;
            const float sw = valueNoise(t, streak ? 0.7f : 1.1f, seed) * 0.5f + 0.5f;
            if (pelt) {
                noiseBurst(b, rng, t, 0.0002f, rng.range(0.0008f, 0.002f), rng.range(0.2f, 0.7f), Biquad::bandpass(rng.range(2500.0f, 6000.0f), 2.0f));
            } else {
                noiseBurst(b, rng, t, 0.0001f, rng.range(0.0003f, 0.0009f), rng.range(0.05f, 0.25f) * (0.3f + 0.7f * sw),
                           Biquad::bandpass(rng.range(4000.0f, 10000.0f), 3.0f));
            }
        }
    });
}

// Hail on a surface: fewer, much harder impacts than rain, each a click with a body of the surface (stone rings,
// wood knocks, leaves slap, water plops, ground and snow thud dull), plus bouncing ice. `distant`: a dense roar.
Buffer hailOn(const std::string& kind, Rng& rng) {
    return makeLoop(6.0f, 0.5f, [&](Buffer& b) {
        Biquad bed = kind == "distant" ? Biquad::lowpass(3000.0f) : Biquad::bandpass(3000.0f, 0.4f);
        const float bedAmp = kind == "distant" ? 0.5f : 0.05f;
        for (size_t i = 0; i < b.size(); ++i) b[i] = bed(rng.uniform() * 2 - 1) * bedAmp;
        const float dur = static_cast<float>(b.size()) / SR;
        const float rate = kind == "distant" ? 900.0f : (kind == "snow" ? 90.0f : 140.0f);
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / rate;
            const float a = rng.range(0.25f, 1.0f);
            if (kind == "distant") {
                noiseBurst(b, rng, t, 0.0002f, 0.002f, a * 0.25f, Biquad::bandpass(rng.range(1500.0f, 5000.0f), 1.2f));
            } else if (kind == "hard") {
                noiseBurst(b, rng, t, 0.0001f, 0.0012f, a, Biquad::bandpass(rng.range(3000.0f, 7000.0f), 1.0f));
                tone(b, t, rng.range(2500.0f, 4500.0f), rng.range(0.006f, 0.015f), a * 0.25f);
                if (rng.chance(0.35f)) // the stone bounces once
                    noiseBurst(b, rng, t + rng.range(0.04f, 0.12f), 0.0001f, 0.001f, a * 0.35f, Biquad::bandpass(rng.range(3500.0f, 7000.0f), 1.5f));
            } else if (kind == "wood") {
                tone(b, t, rng.range(350.0f, 800.0f), rng.range(0.012f, 0.03f), a * 0.7f);
                noiseBurst(b, rng, t, 0.0001f, 0.0015f, a * 0.6f, Biquad::bandpass(rng.range(2000.0f, 4000.0f), 1.0f));
            } else if (kind == "leaves") {
                noiseBurst(b, rng, t, 0.0002f, 0.004f, a * 0.8f, Biquad::bandpass(rng.range(1500.0f, 5000.0f), 1.0f));
                if (rng.chance(0.4f)) noiseBurst(b, rng, t + 0.01f, 0.002f, 0.02f, a * 0.25f, Biquad::bandpass(3500.0f, 0.7f)); // leaf shakes
            } else if (kind == "water") {
                noiseBurst(b, rng, t, 0.0001f, 0.0015f, a * 0.5f, Biquad::highpass(3000.0f));
                bubble(b, t + 0.002f, rng.range(600.0f, 1500.0f), rng.range(0.01f, 0.03f), a * 0.5f);
            } else if (kind == "snow") { // muffled pats: the snow takes the click
                noiseBurst(b, rng, t, 0.001f, 0.006f, a * 0.5f, Biquad::bandpass(rng.range(500.0f, 1200.0f), 1.0f));
                noiseBurst(b, rng, t, 0.0005f, 0.002f, a * 0.12f, Biquad::bandpass(rng.range(1800.0f, 3000.0f), 1.5f));
            } else if (kind == "soft") { // ground, grass: a dull thud and a little tick
                noiseBurst(b, rng, t, 0.0005f, 0.004f, a * 0.6f, Biquad::bandpass(rng.range(700.0f, 1600.0f), 1.0f));
                noiseBurst(b, rng, t, 0.0001f, 0.0008f, a * 0.3f, Biquad::bandpass(rng.range(3000.0f, 5000.0f), 1.5f));
            } else {
                throw std::runtime_error("No hail synthesis for " + kind);
            }
        }
    });
}

// Small waves lapping at a shore: irregular swells with gurgles; big surf: slow rolling waves with foam.
Buffer shore(Rng& rng, bool surf) {
    const float len = surf ? 14.0f : 8.0f;
    return makeLoop(len, 1.0f, [&](Buffer& b) {
        Biquad lp = Biquad::lowpass(surf ? 900.0f : 1500.0f), foam = Biquad::bandpass(3500.0f, 0.6f);
        // Wave times: roughly periodic with jitter.
        std::vector<float> waves;
        const float dur = static_cast<float>(b.size()) / SR, period = surf ? 6.5f : 2.2f;
        for (float t = rng.range(0.0f, period); t < dur; t += period * rng.range(0.7f, 1.3f)) waves.push_back(t);
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR;
            float env = 0.12f;
            for (float w : waves) {
                const float d = t - w;
                if (d > -1.0f && d < 4.0f)
                    env += d < 0 ? (surf ? 0.4f : 0.2f) * (1 + d) : std::exp(-d / (surf ? 1.4f : 0.45f)) * (surf ? 1.0f : 0.6f);
            }
            const float w = rng.uniform() * 2 - 1;
            b[i] = lp(w) * env * 0.5f + foam(w) * env * env * (surf ? 0.35f : 0.12f);
        }
        for (float w : waves)
            for (int k = 0; k < (surf ? 30 : 10); ++k)
                bubble(b, w + rng.range(0.0f, surf ? 2.5f : 0.8f), rng.range(300.0f, 1500.0f), rng.range(0.01f, 0.04f),
                       rng.range(0.03f, 0.12f));
    });
}

// Thunder: a sharp crack (near strikes only) and a long rumble whose high end is gone with distance.
// Flowing snow: a deep, uneven roar with the hiss of the powder and the dull knocks of the clods in it (D-W50).
Buffer avalancheRoar(Rng& rng) {
    return makeLoop(9.0f, 1.0f, [&](Buffer& b) {
        Biquad low = Biquad::lowpass(90.0f), mid = Biquad::lowpass(420.0f), hiss = Biquad::bandpass(2600.0f, 0.4f);
        float brown = 0.0f;
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR, w = rng.uniform() * 2 - 1;
            brown = brown * 0.996f + w * 0.05f;
            const float surge = 0.7f + 0.3f * valueNoise(t, 1.1f, 71) + 0.25f * valueNoise(t, 0.23f, 72);
            b[i] += (low(w) * 2.4f + brown * 1.1f + mid(w) * 0.5f) * surge + hiss(w) * 0.1f * (0.7f + 0.3f * valueNoise(t, 0.4f, 73));
        }
        const float dur = static_cast<float>(b.size()) / SR;
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / 9.0f;
            noiseBurst(b, rng, t, 0.01f, rng.range(0.05f, 0.18f), rng.range(0.2f, 0.7f), Biquad::lowpass(rng.range(110.0f, 260.0f), 0.9f));
        }
    });
}
// A slab settling: the deep "whumpf" and the tear that runs across the slope.
Buffer avalancheCrack(Rng& rng) {
    Buffer b(samplesFor(2.4f), 0.0f);
    noiseBurst(b, rng, 0.0f, 0.012f, 0.32f, 2.2f, Biquad::lowpass(85.0f, 0.9f));
    noiseBurst(b, rng, 0.0f, 0.004f, 0.05f, 0.5f, Biquad::bandpass(500.0f, 0.6f));
    for (float t = 0.12f; t < 1.4f; t += rng.range(0.015f, 0.07f))
        noiseBurst(b, rng, t, 0.002f, rng.range(0.01f, 0.05f), 0.45f * (1.0f - t / 1.6f), Biquad::bandpass(rng.range(350.0f, 1400.0f), 0.8f));
    return b;
}

// ---- A tree that falls (D-W59)
// Wood groaning under its load: fibres slip in quick little jerks, faster and higher the more it gives way.
Buffer treeCreak(Rng& rng) {
    Buffer b(samplesFor(3.4f), 0.0f);
    const float base = rng.range(170.0f, 260.0f);
    for (int groan = 0; groan < 4; ++groan) {
        const float t0 = groan * 0.72f + rng.range(0.0f, 0.2f), len = rng.range(0.5f, 0.85f), loud = 0.35f + 0.2f * static_cast<float>(groan);
        float t = 0.0f;
        while (t < len) {
            const float u = t / len, rate = glm::mix(26.0f, 80.0f + 25.0f * static_cast<float>(groan), u);
            const float amp = loud * std::sin(3.14159f * std::min(u * 1.15f, 1.0f)) * rng.range(0.6f, 1.0f), f = base * (1.0f + 0.35f * u + 0.08f * static_cast<float>(groan));
            tone(b, t0 + t, f * rng.range(0.98f, 1.02f), 0.007f, amp * 0.7f);
            tone(b, t0 + t, f * 2.7f, 0.004f, amp * 0.35f);
            noiseBurst(b, rng, t0 + t, 0.0004f, 0.003f, amp * 0.4f, Biquad::bandpass(f * 5.0f, 1.5f));
            t += rng.range(0.8f, 1.2f) / rate;
        }
    }
    return b;
}
// The trunk breaks: one hard report, then fibres tearing.
Buffer treeCrack(Rng& rng, bool limb) {
    Buffer b(samplesFor(limb ? 0.9f : 1.9f), 0.0f);
    const float deep = limb ? 2.0f : 1.0f;
    noiseBurst(b, rng, 0.0f, 0.0003f, 0.012f, 1.6f, Biquad::bandpass(1500.0f * deep, 0.6f));
    noiseBurst(b, rng, 0.0f, 0.002f, 0.09f / deep, 1.6f, Biquad::lowpass(300.0f * deep, 0.9f));
    tone(b, 0.0f, 140.0f * deep, 0.03f, 0.6f, 1.5f);
    for (float t = 0.03f; t < (limb ? 0.35f : 1.2f); t += rng.range(0.008f, limb ? 0.05f : 0.07f))
        noiseBurst(b, rng, t, 0.0003f, rng.range(0.003f, 0.014f), rng.range(0.15f, 0.8f) * (1.0f - t / (limb ? 0.4f : 1.4f)), Biquad::bandpass(rng.range(500.0f, 2800.0f), 1.2f));
    return b;
}
// Roots let go one after the other, earth crumbles.
Buffer treeRoots(Rng& rng) {
    Buffer b(samplesFor(2.2f), 0.0f);
    for (int k = 0; k < 9; ++k) {
        const float t = 0.17f * static_cast<float>(k) * rng.range(0.8f, 1.2f);
        noiseBurst(b, rng, t, 0.001f, rng.range(0.03f, 0.08f), rng.range(0.5f, 1.1f), Biquad::lowpass(rng.range(140.0f, 420.0f), 0.9f));
        noiseBurst(b, rng, t, 0.0004f, 0.006f, rng.range(0.1f, 0.4f), Biquad::bandpass(rng.range(600.0f, 1600.0f), 1.0f));
    }
    for (float t = 0.2f; t < 1.7f; t += rng.range(0.01f, 0.04f)) noiseBurst(b, rng, t, 0.002f, 0.015f, 0.12f, Biquad::bandpass(rng.range(700.0f, 2500.0f), 0.8f));
    return b;
}
// Leaves and twigs rushing down.
Buffer treeRustle(Rng& rng, float seconds, float amp) {
    Buffer b(samplesFor(seconds), 0.0f);
    for (float t = 0.0f; t < seconds * 0.75f; t += rng.range(0.002f, 0.012f)) {
        const float u = t / seconds;
        noiseBurst(b, rng, t, 0.001f, rng.range(0.004f, 0.02f), amp * rng.range(0.2f, 1.0f) * std::min(1.0f, u * 12.0f) * (1.0f - u), Biquad::bandpass(rng.range(1800.0f, 6500.0f), 0.8f));
    }
    return b;
}
// The trunk strikes the ground: a deep blow that shakes, limbs breaking, the crown rushing.
Buffer treeCrash(Rng& rng) {
    Buffer b = treeRustle(rng, 3.4f, 0.5f);
    noiseBurst(b, rng, 0.05f, 0.004f, 0.22f, 3.0f, Biquad::lowpass(75.0f, 0.9f));
    noiseBurst(b, rng, 0.05f, 0.002f, 0.07f, 1.6f, Biquad::lowpass(420.0f, 0.7f));
    tone(b, 0.05f, 48.0f, 0.16f, 0.9f, 0.6f);
    noiseBurst(b, rng, 0.42f, 0.004f, 0.12f, 1.1f, Biquad::lowpass(110.0f, 0.9f)); // it bounces once
    for (float t = 0.0f; t < 0.9f; t += rng.range(0.02f, 0.09f))
        noiseBurst(b, rng, t, 0.0003f, rng.range(0.004f, 0.02f), rng.range(0.3f, 1.0f) * (1.0f - t), Biquad::bandpass(rng.range(500.0f, 2200.0f), 1.1f));
    return b;
}

Buffer thunder(Rng& rng, bool near) {
    Buffer b(samplesFor(near ? 7.0f : 9.0f), 0.0f);
    Biquad lp = Biquad::lowpass(near ? 400.0f : 180.0f), lp2 = Biquad::lowpass(60.0f);
    const float onset = near ? 0.0f : 0.8f;
    for (size_t i = 0; i < b.size(); ++i) {
        const float t = static_cast<float>(i) / SR;
        const float rise = std::clamp((t - onset * 0.3f) / (near ? 0.05f : 1.2f), 0.0f, 1.0f);
        const float env = rise * std::exp(-std::max(0.0f, t - onset) / (near ? 2.2f : 3.0f)) *
                          (0.6f + 0.4f * std::abs(valueNoise(t, 0.35f, near ? 51 : 52)));
        const float w = rng.uniform() * 2 - 1;
        b[i] = (lp(w) + lp2(w) * 2.0f) * env;
    }
    if (near) {
        noiseBurst(b, rng, 0.0f, 0.002f, 0.08f, 2.5f, Biquad::highpass(1500.0f));
        noiseBurst(b, rng, 0.03f, 0.005f, 0.2f, 1.5f, Biquad::bandpass(800.0f, 0.5f));
    }
    return b;
}

// ---------------------------------------------------------------------------------------------------------------
// Animals (placeholders, generated at load time). Calls are tonal on purpose; they come from the creatures' behavior.
// ---------------------------------------------------------------------------------------------------------------

// Harmonic tone with a pitch contour f(u) (u = 0..1 over the duration), amplitude envelope env(u).
void voiced(Buffer& out, float t0, float dur, const std::function<float(float)>& f, const std::function<float(float)>& env,
            int harmonics, float rolloff, float amp) {
    const int start = samplesFor(t0), len = samplesFor(dur);
    float ph = 0.0f;
    for (int i = 0; i < len && start + i < static_cast<int>(out.size()); ++i) {
        const float u = static_cast<float>(i) / std::max(len, 1);
        const float freq = f(u);
        ph += 2 * PI * freq / SR;
        float v = 0.0f, a = 1.0f;
        for (int h = 1; h <= harmonics && freq * h < SR * 0.45f; ++h, a *= rolloff) v += std::sin(ph * h) * a;
        out[start + i] += v * env(u) * amp;
    }
}

// Roe deer bark: a short, hoarse "bö" with a falling pitch and a lot of breath noise.
Buffer deerBark(Rng& rng) {
    Buffer b(samplesFor(0.6f), 0.0f);
    const float f0 = rng.range(300.0f, 420.0f), dur = rng.range(0.18f, 0.28f);
    voiced(b, 0.0f, dur, [&](float u) { return f0 * (1.1f - 0.35f * u); },
           [](float u) { return std::min(u * 12.0f, 1.0f) * std::exp(-u * 2.5f); }, 10, 0.75f, 0.5f);
    noiseBurst(b, rng, 0.0f, 0.01f, dur * 0.4f, 0.6f, Biquad::bandpass(rng.range(900.0f, 1400.0f), 1.2f));
    filter(b, Biquad::bandpass(1000.0f, 0.5f));
    return b;
}

// Hoof on soft ground: a light thud with a little crunch.
Buffer hoofStep(Rng& rng) {
    Buffer b(samplesFor(0.25f), 0.0f);
    noiseBurst(b, rng, 0.0f, 0.002f, 0.015f, 0.8f, Biquad::lowpass(500.0f));
    tone(b, 0.0f, rng.range(90.0f, 140.0f), 0.02f, 0.5f);
    grains(b, rng, 0.003f, 0.06f, 15, 1500.0f, 5000.0f, 1.5f, 0.0015f, 0.25f, FRONT);
    return b;
}

// Robin song: a run of thin, varied whistles and trills, high (2.5-7 kHz), each with its own glide.
Buffer robinSong(Rng& rng) {
    Buffer b(samplesFor(2.6f), 0.0f);
    float t = 0.02f;
    const int notes = rng.rangeInt(8, 16);
    for (int n = 0; n < notes && t < 2.3f; ++n) {
        const float dur = rng.range(0.03f, 0.14f), fa = rng.range(2500.0f, 6500.0f), fb = fa * rng.range(0.7f, 1.4f);
        const bool trill = rng.chance(0.3f);
        const float trillRate = rng.range(25.0f, 45.0f);
        voiced(b, t, dur, [&](float u) { return fa + (fb - fa) * u; },
               [&](float u) {
                   const float e = std::sin(PI * u);
                   return trill ? e * (0.5f + 0.5f * std::sin(u * dur * trillRate * 2 * PI)) : e;
               },
               2, 0.15f, rng.range(0.3f, 0.8f));
        t += dur + rng.range(0.01f, 0.08f);
    }
    return b;
}

// Robin alarm: sharp, repeated "tick" calls.
Buffer robinAlarm(Rng& rng) {
    Buffer b(samplesFor(1.0f), 0.0f);
    const int ticks = rng.rangeInt(3, 6);
    for (int k = 0; k < ticks; ++k) {
        const float t = k * rng.range(0.11f, 0.16f);
        voiced(b, t, 0.012f, [&](float u) { return 5500.0f - 2500.0f * u; }, [](float u) { return std::sin(PI * u); }, 2, 0.3f, 0.8f);
        noiseBurst(b, rng, t, 0.0003f, 0.002f, 0.3f, Biquad::highpass(4000.0f));
    }
    return b;
}

// Small wings: fast flutter of air (15-20 beats per second).
Buffer wingFlap(Rng& rng) {
    Buffer b(samplesFor(0.6f), 0.0f);
    const float rate = rng.range(14.0f, 20.0f), dur = rng.range(0.3f, 0.5f);
    for (float t = 0.0f; t < dur; t += 1.0f / rate)
        noiseBurst(b, rng, t, 0.008f, 0.012f, rng.range(0.5f, 1.0f) * (1.0f - 0.5f * t / dur), Biquad::bandpass(rng.range(900.0f, 2200.0f), 0.8f));
    return b;
}

// Common frog: a low, purring croak made of rapid pulses.
Buffer frogCroak(Rng& rng) {
    Buffer b(samplesFor(1.0f), 0.0f);
    const float f0 = rng.range(220.0f, 380.0f), dur = rng.range(0.35f, 0.7f), pulseRate = rng.range(15.0f, 24.0f);
    voiced(b, 0.0f, dur, [&](float u) { return f0 * (1.0f + 0.08f * std::sin(u * PI)); },
           [&](float u) {
               const float pulse = std::pow(std::max(0.0f, std::sin(u * dur * pulseRate * 2 * PI)), 3.0f);
               return pulse * std::sin(PI * std::min(u * 1.2f, 1.0f));
           },
           12, 0.7f, 0.5f);
    filter(b, Biquad::bandpass(700.0f, 0.7f));
    return b;
}

// Tawny owl, male: a long "hooo", a pause, a short "hu", then a wavering "hu-hu-huhuhooo" (around 450-600 Hz).
Buffer owlHoot(Rng& rng) {
    Buffer b(samplesFor(4.2f), 0.0f);
    const float f0 = rng.range(460.0f, 560.0f);
    auto hoot = [&](float t, float dur, float glide, float wobble) {
        voiced(b, t, dur, [&](float u) { return f0 * (1.0f + glide * std::sin(PI * u)) * (1.0f + wobble * std::sin(u * dur * 2 * PI * 7.0f)); },
               [](float u) { return std::min(u * 6.0f, 1.0f) * std::min((1.0f - u) * 4.0f, 1.0f); }, 3, 0.25f, 0.6f);
    };
    hoot(0.0f, 0.9f, 0.06f, 0.0f);
    hoot(1.9f, 0.15f, 0.0f, 0.0f);
    float t = 2.25f;
    for (int k = 0; k < 3; ++k, t += 0.17f) hoot(t, 0.11f, 0.0f, 0.0f);
    hoot(t, 0.9f, 0.04f, 0.03f); // final wavering hoot
    noiseBurst(b, rng, 0.0f, 0.2f, 0.6f, 0.03f, Biquad::bandpass(f0, 2.0f)); // breath
    return b;
}

// Tawny owl, female: a sharp, rising and falling "ke-wick".
Buffer owlKewick(Rng& rng) {
    Buffer b(samplesFor(0.8f), 0.0f);
    const float f = rng.range(1400.0f, 1800.0f);
    voiced(b, 0.0f, 0.08f, [&](float u) { return f * (0.85f + 0.2f * u); }, [](float u) { return std::sin(PI * u); }, 6, 0.6f, 0.5f);
    voiced(b, 0.12f, 0.22f, [&](float u) { return f * (1.0f + 0.35f * std::sin(PI * u * 0.8f)); },
           [](float u) { return std::min(u * 8.0f, 1.0f) * (1.0f - u); }, 6, 0.6f, 0.6f);
    noiseBurst(b, rng, 0.12f, 0.01f, 0.08f, 0.1f, Biquad::bandpass(f * 1.5f, 1.0f));
    filter(b, Biquad::highpass(600.0f));
    return b;
}

// Field cricket: one chirp = 3-4 sound pulses of a pure carrier (~4.5 kHz), ~20 ms each, ~30 per second.
Buffer cricketChirp(Rng& rng) {
    Buffer b(samplesFor(0.2f), 0.0f);
    const float f = rng.range(4300.0f, 4800.0f);
    const int pulses = rng.rangeInt(3, 4);
    for (int k = 0; k < pulses; ++k)
        voiced(b, 0.005f + k * 0.034f, 0.02f, [&](float) { return f; },
               [](float u) { return std::sin(PI * u) * std::sin(PI * u); }, 2, 0.1f, 0.7f);
    return b;
}

// Wild boar grunts: 2-4 low, noisy, pulsed grunts (80-150 Hz).
Buffer boarGrunt(Rng& rng) {
    Buffer b(samplesFor(1.6f), 0.0f);
    const int n = rng.rangeInt(2, 4);
    float t = 0.0f;
    for (int k = 0; k < n; ++k) {
        const float f0 = rng.range(80.0f, 150.0f), dur = rng.range(0.15f, 0.35f);
        voiced(b, t, dur, [&](float u) { return f0 * (1.0f - 0.15f * u); },
               [&](float u) { return std::sin(PI * u) * (0.6f + 0.4f * std::sin(u * dur * 2 * PI * 28.0f)); }, 14, 0.8f, 0.5f);
        noiseBurst(b, rng, t, 0.01f, dur * 0.5f, 0.3f, Biquad::bandpass(rng.range(400.0f, 700.0f), 1.0f));
        t += dur + rng.range(0.08f, 0.25f);
    }
    filter(b, Biquad::lowpass(2500.0f));
    return b;
}

// Wild boar squeal: a harsh, high, rising-falling cry with rasp.
Buffer boarSqueal(Rng& rng) {
    Buffer b(samplesFor(1.2f), 0.0f);
    const float f0 = rng.range(800.0f, 1200.0f), dur = rng.range(0.5f, 0.9f);
    voiced(b, 0.0f, dur, [&](float u) { return f0 * (1.0f + 0.3f * std::sin(PI * u)) * (1.0f + 0.02f * std::sin(u * dur * 2 * PI * 35.0f)); },
           [](float u) { return std::min(u * 10.0f, 1.0f) * std::min((1.0f - u) * 5.0f, 1.0f); }, 10, 0.7f, 0.4f);
    noiseBurst(b, rng, 0.0f, 0.05f, dur * 0.5f, 0.35f, Biquad::bandpass(f0 * 2.0f, 0.8f));
    return b;
}

// Red fox bark: a series of short, yappy "wow" barks (500-900 Hz, falling).
Buffer foxBark(Rng& rng) {
    Buffer b(samplesFor(2.0f), 0.0f);
    const int n = rng.rangeInt(3, 5);
    for (int k = 0; k < n; ++k) {
        const float t = k * rng.range(0.25f, 0.4f), f0 = rng.range(500.0f, 900.0f), dur = rng.range(0.08f, 0.14f);
        voiced(b, t, dur, [&](float u) { return f0 * (1.15f - 0.4f * u); }, [](float u) { return std::sin(PI * std::sqrt(u)); }, 8, 0.65f, 0.55f);
        noiseBurst(b, rng, t, 0.005f, dur * 0.4f, 0.2f, Biquad::bandpass(f0 * 2.5f, 1.0f));
    }
    return b;
}

// Vixen scream: a long, hoarse, eerie cry.
Buffer foxScream(Rng& rng) {
    Buffer b(samplesFor(1.8f), 0.0f);
    const float f0 = rng.range(700.0f, 1000.0f), dur = rng.range(0.9f, 1.4f);
    voiced(b, 0.0f, dur, [&](float u) { return f0 * (0.9f + 0.35f * std::sin(PI * u * 0.9f)); },
           [](float u) { return std::min(u * 6.0f, 1.0f) * std::min((1.0f - u) * 3.0f, 1.0f); }, 9, 0.7f, 0.35f);
    // Rasp: amplitude-modulated noise in the voice's range.
    const int start = 0, len = samplesFor(dur);
    Biquad bp = Biquad::bandpass(f0 * 1.8f, 0.7f);
    for (int i = 0; i < len && start + i < static_cast<int>(b.size()); ++i) {
        const float u = static_cast<float>(i) / len;
        b[start + i] += bp(rng.uniform() * 2 - 1) * 0.35f * std::sin(PI * u) * (0.5f + 0.5f * std::sin(u * dur * 2 * PI * 60.0f));
    }
    return b;
}

// Squirrel scolding: a fast series of harsh, noisy "chuk" calls.
Buffer squirrelScold(Rng& rng) {
    Buffer b(samplesFor(1.4f), 0.0f);
    const int calls = rng.rangeInt(6, 12);
    const float rate = rng.range(8.0f, 13.0f);
    for (int k = 0; k < calls; ++k) {
        const float t = k / rate;
        noiseBurst(b, rng, t, 0.002f, 0.02f, 0.7f, Biquad::bandpass(rng.range(3000.0f, 5000.0f), 2.0f));
        voiced(b, t, 0.03f, [&](float u) { return 4200.0f - 1500.0f * u; }, [](float u) { return std::sin(PI * u); }, 3, 0.4f, 0.25f);
    }
    return b;
}

// Claws on bark: scratchy bursts.
Buffer barkScratch(Rng& rng) {
    Buffer b(samplesFor(0.5f), 0.0f);
    grains(b, rng, 0.0f, rng.range(0.15f, 0.35f), 60, 2000.0f, 7000.0f, 2.0f, 0.002f, 0.6f, ROLL);
    noiseBurst(b, rng, 0.0f, 0.02f, 0.05f, 0.2f, Biquad::bandpass(3500.0f, 1.0f));
    return b;
}

// ---------------------------------------------------------------------------------------------------------------
// Chambers in the caves (D-H36)
// ---------------------------------------------------------------------------------------------------------------

// Small fire in a stove: the draught as a soft low rumble, crackling embers, now and then a pop.
Buffer fireLoop(Rng& rng) {
    return makeLoop(9.0f, 0.6f, [&](Buffer& b) {
        Biquad low = Biquad::lowpass(260.0f), mid = Biquad::bandpass(700.0f, 0.6f);
        for (size_t i = 0; i < b.size(); ++i) {
            const float t = static_cast<float>(i) / SR, w = rng.uniform() * 2 - 1;
            b[i] = low(w) * 0.5f * (0.75f + 0.25f * valueNoise(t, 0.35f, 91)) + mid(w) * 0.05f * (0.6f + 0.4f * valueNoise(t, 0.12f, 92));
        }
        const float dur = static_cast<float>(b.size()) / SR;
        for (float t = 0.0f; t < dur;) { // comes in flurries
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / (9.0f * std::max(0.15f, 0.8f + valueNoise(t, 0.8f, 93)));
            const float u = rng.uniform(), amp = 0.06f + 0.5f * u * u * u * u; // many small, few loud
            noiseBurst(b, rng, t, 0.0003f, rng.range(0.001f, 0.005f), amp, Biquad::bandpass(rng.range(1200.0f, 5200.0f), 1.6f));
            if (amp > 0.35f) noiseBurst(b, rng, t, 0.001f, 0.02f, amp * 0.6f, Biquad::bandpass(rng.range(250.0f, 500.0f), 1.5f));
        }
    });
}

// Water just below the boil in an iron kettle: a thin hiss and small dull bubbles.
Buffer kettleLoop(Rng& rng) {
    return makeLoop(7.0f, 0.6f, [&](Buffer& b) {
        Biquad hiss = Biquad::bandpass(3800.0f, 0.8f);
        for (size_t i = 0; i < b.size(); ++i) b[i] = hiss(rng.uniform() * 2 - 1) * 0.12f * (0.7f + 0.3f * valueNoise(static_cast<float>(i) / SR, 0.5f, 94));
        const float dur = static_cast<float>(b.size()) / SR;
        for (float t = 0.0f; t < dur;) {
            t += -std::log(std::max(rng.uniform(), 1e-4f)) / 16.0f;
            tone(b, t, rng.range(260.0f, 720.0f), rng.range(0.006f, 0.016f), rng.range(0.04f, 0.16f), 0.2f);
        }
    });
}

// A drop hits a beam of crystal: a small tick, then the bar rings with the overtones of a free bar, each a beating pair.
Buffer crystalRing(Rng& rng) {
    Buffer b(samplesFor(5.0f), 0.0f);
    noiseBurst(b, rng, 0.0f, 0.0004f, 0.003f, 0.2f, Biquad::bandpass(4200.0f, 1.2f));
    const float f = rng.range(780.0f, 1250.0f);
    const float ratio[4] = {1.0f, 2.756f, 5.404f, 8.933f}, decay[4] = {0.75f, 0.42f, 0.2f, 0.08f}, amp[4] = {0.5f, 0.26f, 0.1f, 0.04f};
    for (int k = 0; k < 4; ++k) {
        const float g = f * ratio[k] * rng.range(0.995f, 1.005f), a = amp[k] * rng.range(0.6f, 1.0f);
        tone(b, 0.001f, g, decay[k], a);
        tone(b, 0.001f, g * (1.0f + rng.range(0.0008f, 0.002f)), decay[k] * 0.9f, a * 0.7f);
    }
    fadeEdges(b, 0.0015f, 0.4f);
    return b;
}

// Stone under load: it sticks and slips, faster and faster, in the body of the trunk, and ends with a crack.
Buffer stoneCreak(Rng& rng) {
    Buffer b(samplesFor(2.6f), 0.0f);
    const float body = rng.range(150.0f, 240.0f), until = rng.range(0.6f, 1.3f);
    float gap = rng.range(0.05f, 0.09f);
    for (float t = 0.02f; t < until; t += gap * rng.range(0.7f, 1.3f)) {
        const float u = t / until, a = 0.12f + 0.3f * u;
        noiseBurst(b, rng, t, 0.0008f, 0.008f, a, Biquad::bandpass(body * rng.range(3.0f, 4.5f), 5.0f));
        tone(b, t, body * rng.range(0.96f, 1.04f), 0.03f, a * 0.5f);
        gap = std::max(gap * 0.95f, 0.014f);
    }
    noiseBurst(b, rng, until, 0.0003f, 0.012f, 0.9f, Biquad::bandpass(rng.range(900.0f, 1700.0f), 0.9f));
    tone(b, until, body * 0.55f, 0.12f, 0.5f);
    for (int k = 0; k < 7; ++k) // crumbs
        noiseBurst(b, rng, until + rng.range(0.08f, 0.9f), 0.0003f, 0.004f, rng.range(0.03f, 0.14f), Biquad::bandpass(rng.range(1500.0f, 4000.0f), 2.0f));
    return b;
}

// Ash and grains trickle down from the roof.
Buffer ashFall(Rng& rng) {
    Buffer b(samplesFor(3.2f), 0.0f);
    grains(b, rng, 0.05f, 2.8f, 420, 1800.0f, 6500.0f, 1.4f, 0.003f, 0.3f, [](float u) { return std::min(u / 0.12f, 1.0f) * std::exp(-2.2f * u); });
    return b;
}

} // namespace

std::vector<ClipSpec> generateAll() {
    SR = static_cast<float>(SAMPLE_RATE);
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

bool generate(const std::string& name, u32 sampleRate, std::vector<float>& out) {
    const float savedRate = SR;
    SR = static_cast<float>(sampleRate);
    u64 h = 0x5EA7;
    for (char c : name) h = hashCombine(h, static_cast<u64>(c));
    Rng rng(h);
    Buffer b;
    if (name == "wind_bed") b = windBed(rng);
    else if (name == "wind_strong") b = windStrong(rng);
    else if (name == "wind_leaves") b = windLeaves(rng, false);
    else if (name == "wind_needles") b = windLeaves(rng, true);
    else if (name == "wind_grass") b = windGrass(rng);
    else if (name.starts_with("rain_")) b = rainOn(name.substr(5), rng);
    else if (name.starts_with("hail_")) b = hailOn(name.substr(5), rng);
    else if (name.starts_with("snow_")) b = snowDrift(name.substr(5), rng);
    else if (name == "shore_lap") b = shore(rng, false);
    else if (name == "shore_surf") b = shore(rng, true);
    else if (name == "avalanche_loop") b = avalancheRoar(rng);
    else if (name.starts_with("avalanche_crack")) b = avalancheCrack(rng);
    else if (name.starts_with("tree_creak")) b = treeCreak(rng);
    else if (name.starts_with("tree_crack")) b = treeCrack(rng, false);
    else if (name.starts_with("tree_limb")) b = treeCrack(rng, true);
    else if (name.starts_with("tree_roots")) b = treeRoots(rng);
    else if (name.starts_with("tree_rustle")) b = treeRustle(rng, 1.4f, 0.7f);
    else if (name.starts_with("tree_crash")) b = treeCrash(rng);
    else if (name.starts_with("thunder_near")) b = thunder(rng, true);
    else if (name.starts_with("thunder_far")) b = thunder(rng, false);
    else if (name.starts_with("wet_step")) { // foot on wet ground: a short splat and a little suction
        b.assign(samplesFor(0.35f), 0.0f);
        noiseBurst(b, rng, 0.0f, 0.002f, 0.025f, 0.8f, Biquad::bandpass(rng.range(1100.0f, 1800.0f), 0.9f));
        noiseBurst(b, rng, 0.004f, 0.004f, 0.04f, 0.35f, Biquad::bandpass(rng.range(2800.0f, 4500.0f), 0.8f));
        for (int k = 0; k < 3; ++k) tone(b, rng.range(0.01f, 0.08f), rng.range(700.0f, 1600.0f), rng.range(0.003f, 0.007f), 0.08f, 0.1f);
        noiseBurst(b, rng, rng.range(0.09f, 0.14f), 0.005f, 0.02f, 0.2f, Biquad::bandpass(rng.range(500.0f, 900.0f), 3.0f));
    }
    else if (name.starts_with("ice_crack")) { // thin ice giving way under a step: a sharp snap and a ringing twang
        b.assign(samplesFor(0.9f), 0.0f);
        noiseBurst(b, rng, 0.0f, 0.0002f, 0.004f, 1.0f, Biquad::bandpass(rng.range(2600.0f, 4200.0f), 0.9f));
        const float f = rng.range(340.0f, 620.0f);
        tone(b, 0.0f, f, 0.09f, 0.35f, rng.range(1.2f, 2.4f)); // the sheet carries high tones first: a falling glide
        tone(b, 0.004f, f * 1.62f, 0.05f, 0.2f, 1.5f);
        const int splits = 2 + static_cast<int>(rng.uniform() * 4.0f);
        for (int k = 0; k < splits; ++k)
            noiseBurst(b, rng, rng.range(0.02f, 0.4f), 0.0002f, rng.range(0.002f, 0.006f), rng.range(0.15f, 0.5f),
                       Biquad::bandpass(rng.range(2000.0f, 5500.0f), 1.5f));
    }
    else if (name.starts_with("ice_break")) { // foot through thin ice: splintering plates and water
        b.assign(samplesFor(0.7f), 0.0f);
        noiseBurst(b, rng, 0.0f, 0.0004f, 0.012f, 0.9f, Biquad::bandpass(rng.range(1500.0f, 2400.0f), 0.7f));
        for (int k = 0; k < 26; ++k) {
            const float u = rng.uniform();
            const float t = 0.3f * u * u, f = rng.range(1800.0f, 7000.0f);
            noiseBurst(b, rng, t, 0.0002f, 0.0025f, rng.range(0.1f, 0.5f) * (1.0f - u), Biquad::bandpass(f, 4.0f));
            if (k % 3 == 0) tone(b, t, f * 0.6f, 0.012f, 0.08f * (1.0f - u));
        }
        noiseBurst(b, rng, 0.03f, 0.02f, 0.07f, 0.3f, Biquad::bandpass(rng.range(500.0f, 900.0f), 0.8f)); // water below
    }
    else if (name.starts_with("ice_boom")) { // a lake sheet contracting in the cold: a far, falling "pew" and a rumble
        b.assign(samplesFor(2.6f), 0.0f);
        // Bending waves are dispersive: high tones travel faster than low ones, so a crack far away arrives as a glide.
        const float dist = rng.range(0.5f, 1.4f), f1 = rng.range(1500.0f, 2600.0f), f0 = rng.range(90.0f, 150.0f);
        for (int hit = 0; hit < (rng.chance(0.5f) ? 2 : 1); ++hit) {
            const int start = samplesFor(hit * rng.range(0.25f, 0.6f));
            float ph = 0.0f;
            const float amp = hit == 0 ? 0.7f : 0.35f;
            for (int i = start; i < static_cast<int>(b.size()); ++i) {
                const float t = static_cast<float>(i - start) / SR;
                const float x = 1.0f + t / (0.045f * dist);
                const float f = f0 + (f1 - f0) / (x * x);
                ph += 2 * PI * f / SR;
                b[i] += std::sin(ph) * std::min(t / 0.004f, 1.0f) * std::exp(-t / (0.35f * dist)) * amp;
            }
        }
        noiseBurst(b, rng, 0.02f, 0.05f, 0.35f, 0.35f, Biquad::lowpass(140.0f, 0.7f));
    }
    else if (name == "fire_loop") b = fireLoop(rng);
    else if (name == "kettle_loop") b = kettleLoop(rng);
    else if (name.starts_with("crystal_ring")) b = crystalRing(rng);
    else if (name.starts_with("stone_creak")) b = stoneCreak(rng);
    else if (name.starts_with("ash_fall")) b = ashFall(rng);
    else if (name.starts_with("deer_bark")) b = deerBark(rng);
    else if (name.starts_with("hoof_step")) b = hoofStep(rng);
    else if (name.starts_with("robin_song")) b = robinSong(rng);
    else if (name.starts_with("robin_alarm")) b = robinAlarm(rng);
    else if (name.starts_with("wing_flap")) b = wingFlap(rng);
    else if (name.starts_with("frog_croak")) b = frogCroak(rng);
    else if (name.starts_with("frog_splash")) b = splash(rng, 0.15f);
    else if (name.starts_with("squirrel_scold")) b = squirrelScold(rng);
    else if (name.starts_with("owl_hoot")) b = owlHoot(rng);
    else if (name.starts_with("boar_grunt")) b = boarGrunt(rng);
    else if (name.starts_with("boar_squeal")) b = boarSqueal(rng);
    else if (name.starts_with("fox_bark")) b = foxBark(rng);
    else if (name.starts_with("fox_scream")) b = foxScream(rng);
    else if (name.starts_with("owl_kewick")) b = owlKewick(rng);
    else if (name.starts_with("cricket_chirp")) b = cricketChirp(rng);
    else if (name.starts_with("bark_scratch")) b = barkScratch(rng);
    else if (name == "test_noise_loop") { // white noise, 2 s, for the HRTF test (--hrtf-test)
        b.assign(samplesFor(2.0f), 0.0f);
        for (float& x : b) x = rng.range(-0.5f, 0.5f);
    }
    else if (name == "test_tone") { // two beeps for checking the output device
        b.assign(samplesFor(0.7f), 0.0f);
        tone(b, 0.0f, 660.0f, 0.08f, 1.0f);
        tone(b, 0.3f, 880.0f, 0.08f, 1.0f);
    }
    SR = savedRate;
    if (b.empty()) return false;
    if (name.starts_with("thunder")) {
        trim(b);
        fadeEdges(b, 0.001f, 0.3f);
    } else if (!name.ends_with("_loop") && !name.starts_with("wind_") && !name.starts_with("rain_") && !name.starts_with("shore_") &&
               !name.starts_with("hail_") && !name.starts_with("snow_")) {
        trim(b); // one-shots
        fadeEdges(b);
    }
    normalize(b, 0.6f);
    out = std::move(b);
    return true;
}

int writeAll(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    const auto clips = generateAll();
    for (const auto& c : clips) writeWav(dir / (c.name + ".wav"), c.samples, SAMPLE_RATE);
    return static_cast<int>(clips.size());
}

} // namespace vox::audio::synth
