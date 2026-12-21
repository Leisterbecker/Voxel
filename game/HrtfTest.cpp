// --hrtf-test: binaural check without world and audio device (D-S7). See AudioTest.hpp.
#include "AudioTest.hpp"

#include "audio/AudioEngine.hpp"
#include "audio/Hrtf.hpp"
#include "audio/SoundBank.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <cstdio>
#include <format>
#include <vector>

namespace game {

using namespace vox;

namespace {

constexpr float PI = 3.14159265f;
constexpr int BANDS = 6;
constexpr float BAND_EDGES[BANDS + 1] = {250, 500, 1000, 2000, 4000, 8000, 16000};

// SOFA convention: azimuth counterclockwise from the front (90 = left), elevation up. The listener looks along -z
// with +y up, so left is -x.
vec3 worldDir(float azDeg, float elDeg) {
    const float az = azDeg * PI / 180.0f, el = elDeg * PI / 180.0f;
    return std::cos(el) * std::cos(az) * vec3(0, 0, -1) + std::cos(el) * std::sin(az) * vec3(-1, 0, 0) +
           std::sin(el) * vec3(0, 1, 0);
}

struct Measure {
    float ildDb = 0.0f;      // left minus right
    float itdMs = 0.0f;      // > 0: left ear leads
    float levelDb = 0.0f;    // both ears
    float band[2][BANDS] = {}; // dB per ear and octave band
};

Measure measure(const std::vector<float>& st, u32 rate) {
    Measure m;
    const size_t n = st.size() / 2;
    double el = 0, er = 0;
    for (size_t i = 0; i < n; ++i) {
        el += st[i * 2] * st[i * 2];
        er += st[i * 2 + 1] * st[i * 2 + 1];
    }
    m.ildDb = 10.0f * std::log10(static_cast<float>((el + 1e-12) / (er + 1e-12)));
    m.levelDb = 10.0f * std::log10(static_cast<float>((el + er) / n + 1e-12));
    // Interaural delay: cross-correlation peak of the low-passed (moving average ≈ 1.5 kHz) channels within ±1 ms.
    const int maxLag = static_cast<int>(rate / 1000);
    std::vector<float> lp[2];
    for (int c = 0; c < 2; ++c) {
        lp[c].resize(n);
        constexpr int W = 16;
        double acc = 0;
        for (size_t i = 0; i < n; ++i) {
            acc += st[i * 2 + c];
            if (i >= W) acc -= st[(i - W) * 2 + c];
            lp[c][i] = static_cast<float>(acc / W);
        }
    }
    double best = -1e30;
    int bestLag = 0;
    for (int lag = -maxLag; lag <= maxLag; ++lag) {
        double s = 0;
        for (size_t i = static_cast<size_t>(maxLag); i + maxLag < n; ++i) s += lp[0][i] * lp[1][i + lag];
        if (s > best) {
            best = s;
            bestLag = lag;
        }
    }
    m.itdMs = 1000.0f * static_cast<float>(bestLag) / static_cast<float>(rate); // right lags by `lag` -> left leads
    // Octave bands from averaged 256-point periodograms (Hann).
    double pw[2][BANDS] = {};
    audio::cfloat buf[audio::HRTF_FFT];
    for (size_t off = 0; off + audio::HRTF_FFT <= n; off += audio::HRTF_FFT / 2)
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < audio::HRTF_FFT; ++i) {
                const float w = 0.5f - 0.5f * std::cos(2 * PI * i / audio::HRTF_FFT);
                buf[i] = st[(off + i) * 2 + c] * w;
            }
            audio::hrtfFft(buf, false);
            for (int k = 1; k < audio::HRTF_BINS; ++k) {
                const float f = static_cast<float>(k) * rate / audio::HRTF_FFT;
                for (int b = 0; b < BANDS; ++b)
                    if (f >= BAND_EDGES[b] && f < BAND_EDGES[b + 1]) pw[c][b] += std::norm(buf[k]);
            }
        }
    for (int c = 0; c < 2; ++c)
        for (int b = 0; b < BANDS; ++b) m.band[c][b] = 10.0f * std::log10(static_cast<float>(pw[c][b] + 1e-20));
    return m;
}

// Largest difference of the ear-averaged band levels (2-16 kHz), each spectrum normalized to its 0.5-2 kHz level:
// colouration by direction, independent of overall loudness.
float spectralDifference(const Measure& a, const Measure& b) {
    auto norm = [](const Measure& m, int band) {
        const float ref = (m.band[0][1] + m.band[0][2] + m.band[1][1] + m.band[1][2]) * 0.25f;
        return (m.band[0][band] + m.band[1][band]) * 0.5f - ref;
    };
    float d = 0.0f;
    for (int band = 3; band < BANDS; ++band) d = std::max(d, std::abs(norm(a, band) - norm(b, band)));
    return d;
}

void writeWav(const std::filesystem::path& file, const std::vector<float>& st, u32 rate) {
    std::FILE* f = std::fopen(file.string().c_str(), "wb");
    if (!f) throw std::runtime_error("Cannot write " + file.string());
    const u32 data = static_cast<u32>(st.size() * 2);
    auto u32w = [&](u32 v) { std::fwrite(&v, 4, 1, f); };
    auto u16w = [&](u16 v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32w(36 + data);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32w(16);
    u16w(1);
    u16w(2);
    u32w(rate);
    u32w(rate * 4);
    u16w(4);
    u16w(16);
    std::fwrite("data", 1, 4, f);
    u32w(data);
    for (float x : st) {
        const i16 s = static_cast<i16>(std::lround(std::clamp(x, -1.0f, 1.0f) * 32767.0f));
        std::fwrite(&s, 2, 1, f);
    }
    std::fclose(f);
}

} // namespace

int runHrtfTest(const LaunchOptions& options) {
    constexpr u32 RATE = 48000;
    audio::SoundBank bank;
    const nlohmann::json bankJson = {
        {"events",
         {{"test.noise",
           {{"clips", "synth:test_noise_loop"}, {"bus", "sfx"}, {"minDistance", 1.0}, {"maxDistance", 100.0}, {"reverb", 0.0}}}}},
        {"categories", nlohmann::json::object()}};
    bank.load(bankJson, paths::asset("sounds"), RATE);
    const u32 clip = bank.event(bank.id("test.noise")).clips[0];

    audio::AudioEngine engine;
    audio::EngineConfig ec;
    ec.offline = true;
    ec.sampleRate = RATE;
    ec.voices = 2;
    ec.hrtfFile = paths::asset("sounds/hrtf/sadie_ku100.hrtf");
    if (!engine.init(ec)) return 1;
    engine.setListener(vec3(0, 0, -1), vec3(0, 1, 0));
    const float bus[audio::BUS_COUNT] = {1, 1, 1, 1};
    engine.setVolumes(1.0f, bus);
    log::info("HRTF-Test: {}", engine.hrtfDescription());

    std::FILE* csv = options.audioLog.empty() ? nullptr : std::fopen(options.audioLog.string().c_str(), "w");
    if (csv) std::fprintf(csv, "hrtf,azimuth,elevation,ild_db,itd_ms,level_db,b250,b500,b1k,b2k,b4k,b8k\n");

    audio::VoiceParams p;
    p.minDistance = 1.0f;
    p.maxDistance = 100.0f;
    const float DIST = 2.0f;
    std::vector<float> buf;
    auto render = [&](float seconds) {
        buf.assign(static_cast<size_t>(seconds * RATE) * 2, 0.0f);
        engine.render(buf.data(), static_cast<u32>(buf.size() / 2));
    };

    struct Dir {
        const char* name;
        float az, el;
    };
    const Dir dirs[] = {{"vorne", 0, 0},   {"links", 90, 0},  {"hinten", 180, 0}, {"rechts", 270, 0},
                        {"vorne-links", 45, 0}, {"oben", 0, 60}, {"unten", 0, -60}, {"Zenit", 0, 90}};
    Measure res[2][std::size(dirs)];
    for (int mode = 0; mode < 2; ++mode) {
        engine.setHrtf(mode == 1);
        p.position = worldDir(0, 0) * DIST;
        const audio::VoiceId v = engine.start(bank, clip, audio::Bus::Sfx, p, 1.0f, true, 0.0);
        if (!v) {
            log::error("HRTF-Test: keine Stimme");
            return 1;
        }
        for (size_t d = 0; d < std::size(dirs); ++d) {
            p.position = worldDir(dirs[d].az, dirs[d].el) * DIST;
            engine.update(v, p);
            render(0.1f); // settle (crossfade, delay ramps, miniaudio smoothing)
            render(0.5f);
            res[mode][d] = measure(buf, RATE);
            const Measure& m = res[mode][d];
            log::info("  {:4} {:12} ILD {:+6.1f} dB  ITD {:+.3f} ms  Pegel {:6.1f} dB  Baender L {:.0f} {:.0f} {:.0f} {:.0f} {:.0f} {:.0f}",
                      mode ? "HRTF" : "Pan", dirs[d].name, m.ildDb, m.itdMs, m.levelDb, m.band[0][0], m.band[0][1], m.band[0][2],
                      m.band[0][3], m.band[0][4], m.band[0][5]);
            if (csv)
                std::fprintf(csv, "%d,%g,%g,%.2f,%.3f,%.2f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f\n", mode, dirs[d].az, dirs[d].el, m.ildDb,
                             m.itdMs, m.levelDb, (m.band[0][0] + m.band[1][0]) / 2, (m.band[0][1] + m.band[1][1]) / 2,
                             (m.band[0][2] + m.band[1][2]) / 2, (m.band[0][3] + m.band[1][3]) / 2,
                             (m.band[0][4] + m.band[1][4]) / 2, (m.band[0][5] + m.band[1][5]) / 2);
        }
        engine.stop(v, 0.0f);
        engine.collect();
        render(0.05f);
    }
    if (csv) std::fclose(csv);

    // Checks. Indices into dirs: 0 front, 1 left, 2 back, 3 right, 5 up, 6 down.
    int failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        log::info("  [{}] {}", ok ? "ok" : "FEHLER", what);
        failed += ok ? 0 : 1;
    };
    const Measure* h = res[1];
    const Measure* pan = res[0];
    check(std::abs(h[0].ildDb) < 1.5f && std::abs(h[0].itdMs) < 0.05f,
          std::format("vorne mittig: ILD {:+.1f} dB, ITD {:+.3f} ms", h[0].ildDb, h[0].itdMs));
    check(h[1].ildDb > 6.0f && h[1].itdMs > 0.4f && h[1].itdMs < 1.0f,
          std::format("links: ILD {:+.1f} dB (> 6), ITD {:+.3f} ms (0,4 .. 1,0, linkes Ohr zuerst)", h[1].ildDb, h[1].itdMs));
    check(h[3].ildDb < -6.0f && h[3].itdMs < -0.4f && h[3].itdMs > -1.0f,
          std::format("rechts: ILD {:+.1f} dB, ITD {:+.3f} ms (gespiegelt)", h[3].ildDb, h[3].itdMs));
    const float fbH = spectralDifference(h[0], h[2]), fbPan = spectralDifference(pan[0], pan[2]);
    check(fbH > 3.0f, std::format("vorne/hinten: Klangfarbe unterscheidet sich um {:.1f} dB (> 3; ohne HRTF {:.1f} dB)", fbH, fbPan));
    const float udH = spectralDifference(h[5], h[6]), udPan = spectralDifference(pan[5], pan[6]);
    check(udH > 3.0f, std::format("oben/unten: Klangfarbe unterscheidet sich um {:.1f} dB (> 3; ohne HRTF {:.1f} dB)", udH, udPan));
    check(std::abs(h[0].levelDb - pan[0].levelDb) < 4.0f,
          std::format("Lautheit vorne mit/ohne HRTF: {:+.1f} dB (|d| < 4)", h[0].levelDb - pan[0].levelDb));
    check(pan[1].ildDb > 3.0f, std::format("ohne HRTF weiter Stereo-Panning: links ILD {:+.1f} dB", pan[1].ildDb));

    // Fallback without the data file: spherical head model (left/right only).
    {
        audio::AudioEngine model;
        audio::EngineConfig mc = ec;
        mc.hrtfFile.clear();
        model.init(mc);
        model.setListener(vec3(0, 0, -1), vec3(0, 1, 0));
        model.setVolumes(1.0f, bus);
        model.setHrtf(true);
        p.position = worldDir(90, 0) * DIST;
        const audio::VoiceId v = model.start(bank, clip, audio::Bus::Sfx, p, 1.0f, true, 0.0);
        buf.assign(static_cast<size_t>(0.1f * RATE) * 2, 0.0f);
        model.render(buf.data(), static_cast<u32>(buf.size() / 2));
        buf.assign(static_cast<size_t>(0.5f * RATE) * 2, 0.0f);
        model.render(buf.data(), static_cast<u32>(buf.size() / 2));
        const Measure m = measure(buf, RATE);
        model.stop(v, 0.0f);
        check(m.ildDb > 3.0f && m.itdMs > 0.4f && m.itdMs < 1.0f,
              std::format("Kugelkopf-Modell (ohne Datei) links: ILD {:+.1f} dB, ITD {:+.3f} ms", m.ildDb, m.itdMs));
    }

    // Orbits for listening: 8 s horizontal circle (front -> left -> back -> right), 8 s vertical circle through the
    // median plane (front -> up -> back -> down), 2 m away, updated at 60 Hz like the game.
    if (!options.audioOut.empty()) {
        engine.setHrtf(true);
        p.position = worldDir(0, 0) * DIST;
        const audio::VoiceId v = engine.start(bank, clip, audio::Bus::Sfx, p, 1.0f, true, 0.0);
        std::vector<float> all;
        const int steps = 8 * 60;
        for (int circle = 0; circle < 2; ++circle)
            for (int i = 0; i < steps; ++i) {
                const float a = 360.0f * i / steps;
                p.position = circle == 0 ? worldDir(a, 0) * DIST
                                         : (std::cos(a * PI / 180) * vec3(0, 0, -1) + std::sin(a * PI / 180) * vec3(0, 1, 0)) * DIST;
                engine.update(v, p);
                render(1.0f / 60.0f);
                all.insert(all.end(), buf.begin(), buf.end());
            }
        float peak = 0.0f;
        for (float x : all) peak = std::max(peak, std::abs(x));
        for (float& x : all) x *= 0.5f / std::max(peak, 1e-6f);
        writeWav(options.audioOut, all, RATE);
        log::info("HRTF-Test: Kreisfahrten nach {} (16 s: waagerecht, dann senkrecht)", options.audioOut.string());
    }
    // Cost: 48 voices from all around, 5 s of audio, with and without HRTF (audio-thread time, one core).
    {
        audio::AudioEngine big;
        ec.voices = 48;
        big.init(ec);
        big.setListener(vec3(0, 0, -1), vec3(0, 1, 0));
        big.setVolumes(1.0f, bus);
        double ms[3] = {};
        for (int mode = 0; mode < 3; ++mode) { // 0 panning, 1 HRTF, 2 HRTF with the listener turning (crossfades)
            big.setHrtf(mode >= 1);
            big.setListener(vec3(0, 0, -1), vec3(0, 1, 0));
            std::vector<audio::VoiceId> ids;
            std::vector<audio::VoiceParams> vp;
            for (int i = 0; i < 48; ++i) {
                p.position = worldDir(i * 37.0f, (i % 7) * 25.0f - 75.0f) * (2.0f + i * 0.5f);
                ids.push_back(big.start(bank, clip, audio::Bus::Sfx, p, 1.0f, true, 0.0));
                vp.push_back(p);
            }
            std::vector<float> out(RATE * 2);
            big.render(out.data(), RATE / 10);
            const auto t0 = std::chrono::steady_clock::now();
            for (int step = 0; step < 5 * 60; ++step) {
                if (mode == 2) { // half a turn per second
                    const float a = step * PI / 60.0f;
                    big.setListener(vec3(std::sin(a), 0, -std::cos(a)), vec3(0, 1, 0));
                    for (size_t i = 0; i < ids.size(); ++i) big.update(ids[i], vp[i]);
                }
                big.render(out.data(), RATE / 60);
            }
            ms[mode] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
            for (auto id : ids) big.stop(id, 0.0f);
            big.collect();
        }
        log::info("  Kosten (48 Stimmen, je Sekunde Audio): ohne HRTF {:.1f} ms, mit HRTF {:.1f} ms, beim Drehen {:.1f} ms -> "
                  "HRTF {:.0f}..{:.0f} us je Stimme und Sekunde ({:.1f}..{:.1f} % eines Kerns fuer 48 Stimmen)",
                  ms[0], ms[1], ms[2], (ms[1] - ms[0]) * 1000.0 / 48.0, (ms[2] - ms[0]) * 1000.0 / 48.0, (ms[1] - ms[0]) / 10.0,
                  (ms[2] - ms[0]) / 10.0);
    }
    log::info("HRTF-Test: {}", failed ? std::format("{} Pruefung(en) fehlgeschlagen", failed) : "alle Pruefungen bestanden");
    return failed ? 1 : 0;
}

} // namespace game
