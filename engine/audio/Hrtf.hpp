#pragma once
// Head-related transfer functions for headphones (D-S7).
//
// HrtfSet: minimum-phase ear responses on a grid (azimuth step x measured elevation rings), stored as spectra in
// pffft's internal order (HRTF_FFT floats per ear and direction), plus the interaural delay per ear. Loaded from the baked file
// (scripts/bake_hrtf.py, SADIE II KU100) or, without it, computed from a spherical head model (Brown & Duda 1998:
// head shadow + Woodworth delay, no pinna -> left/right only, weak front/back and up/down).
//
// HrtfConvolver: one per voice. Mono in, stereo out, HRTF_BLOCK samples latency (2.7 ms at 48 kHz). Uniform
// overlap-add FFT convolution (pffft, 256-point real FFT) with bilinear interpolation of the four neighbouring grid
// spectra; on a direction change the old and new filter run side by side for one block and are crossfaded. Delays
// are fractional delay lines ramped per sample. (A plain 128-tap FIR costs about 5x more without AVX.)
// Runs on the audio thread; the target direction is written by the main thread (atomics).
#include "core/Types.hpp"

#include <atomic>
#include <cmath>
#include <complex>
#include <filesystem>
#include <string>
#include <vector>

struct PFFFT_Setup; // pffft.h

namespace vox::audio {

constexpr int HRTF_BLOCK = 128; // samples per block = max. filter length per ear (longer files are cut)
constexpr int HRTF_FFT = 256;   // FFT size (real), 2 * HRTF_BLOCK
constexpr int HRTF_BINS = HRTF_FFT / 2 + 1;
using cfloat = std::complex<float>;

class HrtfSet {
public:
    HrtfSet();
    ~HrtfSet();
    HrtfSet(const HrtfSet&) = delete;
    HrtfSet& operator=(const HrtfSet&) = delete;
    // Baked file; resampled to `sampleRate` if it differs. False (and a log line) on a missing/invalid file.
    bool load(const std::filesystem::path& file, u32 sampleRate);
    // Spherical head model as a fallback (no file needed).
    void makeSpherical(u32 sampleRate);
    bool valid() const { return azCount_ > 0; }
    const std::string& description() const { return description_; }

    // Direction in listener space: x = right, y = up, z = forward (need not be normalized, must not be zero).
    struct Lookup {
        u32 index[4] = {};
        float weight[4] = {};
        float delay[2] = {}; // samples, left/right
        bool sameAs(const Lookup& o) const;
    };
    Lookup lookup(vec3 dir) const;
    // Interpolated spectrum of one ear (HRTF_FFT floats, pffft order, scaled for the inverse transform).
    void spectrum(const Lookup& l, int ear, float* out) const;

private:
    void setGrid(u32 azCount, std::vector<float> elevations);
    void addResponse(u32 index, int ear, const float* ir, int taps);
    u32 azCount_ = 0;
    float azStep_ = 0.0f;
    std::vector<float> elev_;     // degrees, ascending
    float* spectra_ = nullptr;    // [index][ear][HRTF_FFT], pffft-aligned
    std::vector<float> delays_;   // [index][ear]
    std::string description_;
};

// Plain iterative radix-2 complex FFT of size HRTF_FFT for analysis and model building (not real-time).
// inverse = true includes the 1/N scale.
void hrtfFft(cfloat* data, bool inverse);
// Shared pffft setup (real, HRTF_FFT), created on first use.
const PFFFT_Setup* hrtfFftSetup();

class HrtfConvolver {
public:
    void reset();
    // Target direction (listener space, see HrtfSet::lookup). Main thread.
    void setDirection(vec3 dir) {
        tx_.store(dir.x, std::memory_order_relaxed);
        ty_.store(dir.y, std::memory_order_relaxed);
        tz_.store(dir.z, std::memory_order_relaxed);
    }
    // Audio thread: one mono sample in, one stereo sample out.
    inline void process(const HrtfSet& set, float x, float& l, float& r) {
        in_[pos_] = x;
        const float yl = out_[0][pos_], yr = out_[1][pos_];
        if (++pos_ == HRTF_BLOCK) {
            processBlock(set);
            pos_ = 0;
        }
        // Fractional delay per ear, ramped over the block.
        dline_[0][dpos_] = yl;
        dline_[1][dpos_] = yr;
        const float t = static_cast<float>(pos_) * (1.0f / HRTF_BLOCK);
        l = readDelay(0, delayFrom_[0] + (delayTo_[0] - delayFrom_[0]) * t);
        r = readDelay(1, delayFrom_[1] + (delayTo_[1] - delayFrom_[1]) * t);
        dpos_ = (dpos_ + 1) & (DELAY_LEN - 1);
    }

private:
    static constexpr int DELAY_LEN = 128; // > max delay (≈ 40 samples at 48 kHz, ≈ 80 at 96 kHz)
    void processBlock(const HrtfSet& set);
    inline float readDelay(int ear, float d) const {
        const float rp = static_cast<float>(dpos_) - d;
        const float fl = std::floor(rp);
        const float f = rp - fl;
        const int i0 = static_cast<int>(fl) & (DELAY_LEN - 1);
        const int i1 = (i0 + 1) & (DELAY_LEN - 1);
        return dline_[ear][i0] + (dline_[ear][i1] - dline_[ear][i0]) * f;
    }

    std::atomic<float> tx_{0.0f}, ty_{0.0f}, tz_{1.0f};
    float in_[HRTF_BLOCK] = {};
    float out_[2][HRTF_BLOCK] = {};
    float tail_[2][HRTF_BLOCK] = {};
    float dline_[2][DELAY_LEN] = {};
    int pos_ = 0, dpos_ = 0;
    float delayFrom_[2] = {}, delayTo_[2] = {};
    HrtfSet::Lookup cur_;
    bool hasCur_ = false;
    alignas(64) float x_[HRTF_FFT];        // input spectrum
    alignas(64) float h_[2][HRTF_FFT];     // current filter per ear
    alignas(64) float y_[2][HRTF_FFT];     // output per ear
    alignas(64) float yOld_[2][HRTF_FFT];  // output with the previous filter (crossfade)
    alignas(64) float work_[HRTF_FFT];
};

} // namespace vox::audio
