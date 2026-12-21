#include "audio/Hrtf.hpp"

#include "core/Log.hpp"

#include <pffft.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>

namespace vox::audio {

namespace {

constexpr float PI = 3.14159265358979f;

struct FftTables {
    std::array<cfloat, HRTF_FFT / 2> twiddle;
    std::array<u16, HRTF_FFT> bitrev;
    FftTables() {
        for (int i = 0; i < HRTF_FFT / 2; ++i)
            twiddle[i] = std::polar(1.0f, -2.0f * PI * static_cast<float>(i) / HRTF_FFT);
        int bits = 0;
        while ((1 << bits) < HRTF_FFT) ++bits;
        for (int i = 0; i < HRTF_FFT; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
            bitrev[i] = static_cast<u16>(r);
        }
    }
};
const FftTables& tables() {
    static const FftTables t;
    return t;
}

// Windowed-sinc resampling of a short impulse response (ratio = dstRate / srcRate). Keeps the response's gain.
std::vector<float> resampleIr(const float* ir, int taps, double ratio, int maxTaps) {
    const int n = std::min(maxTaps, static_cast<int>(std::ceil(taps * ratio)));
    const double cutoff = std::min(1.0, ratio); // low-pass at the lower Nyquist
    constexpr int HALF = 16;
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    for (int i = 0; i < n; ++i) {
        const double t = i / ratio; // position in source samples
        double acc = 0.0;
        for (int k = static_cast<int>(std::floor(t)) - HALF; k <= static_cast<int>(std::floor(t)) + HALF; ++k) {
            if (k < 0 || k >= taps) continue;
            const double x = (t - k) * cutoff;
            const double s = std::abs(x) < 1e-9 ? 1.0 : std::sin(PI * x) / (PI * x);
            const double w = 0.5 + 0.5 * std::cos(PI * (t - k) / (HALF + 1));
            acc += ir[k] * s * w * cutoff;
        }
        out[i] = static_cast<float>(acc);
    }
    return out;
}

// Plain complex product: std::complex's operator* handles NaN/inf via a library call (__mulsc3) without -ffast-math.
inline cfloat cmul(cfloat a, cfloat b) {
    return {a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real()};
}

template <class T> bool readPod(std::ifstream& f, T& v) { return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), sizeof(T))); }

} // namespace

const PFFFT_Setup* hrtfFftSetup() {
    static PFFFT_Setup* const setup = pffft_new_setup(HRTF_FFT, PFFFT_REAL);
    return setup;
}

HrtfSet::HrtfSet() = default;
HrtfSet::~HrtfSet() {
    if (spectra_) pffft_aligned_free(spectra_);
}

void hrtfFft(cfloat* a, bool inverse) {
    const FftTables& t = tables();
    for (int i = 0; i < HRTF_FFT; ++i)
        if (i < t.bitrev[i]) std::swap(a[i], a[t.bitrev[i]]);
    for (int len = 2; len <= HRTF_FFT; len <<= 1) {
        const int half = len >> 1, step = HRTF_FFT / len;
        for (int i = 0; i < HRTF_FFT; i += len)
            for (int j = 0; j < half; ++j) {
                const cfloat tw = t.twiddle[j * step];
                const cfloat w(tw.real(), inverse ? -tw.imag() : tw.imag());
                const cfloat u = a[i + j], v = cmul(a[i + j + half], w);
                a[i + j] = u + v;
                a[i + j + half] = u - v;
            }
    }
    if (inverse)
        for (int i = 0; i < HRTF_FFT; ++i) a[i] *= 1.0f / HRTF_FFT;
}

// ---------------------------------------------------------------------------------------------------------------
// HrtfSet
// ---------------------------------------------------------------------------------------------------------------

void HrtfSet::setGrid(u32 azCount, std::vector<float> elevations) {
    azCount_ = azCount;
    azStep_ = 360.0f / static_cast<float>(azCount);
    elev_ = std::move(elevations);
    const size_t dirs = static_cast<size_t>(azCount) * elev_.size();
    if (spectra_) pffft_aligned_free(spectra_);
    spectra_ = static_cast<float*>(pffft_aligned_malloc(dirs * 2 * HRTF_FFT * sizeof(float)));
    std::memset(spectra_, 0, dirs * 2 * HRTF_FFT * sizeof(float));
    delays_.assign(dirs * 2, 0.0f);
}

void HrtfSet::addResponse(u32 index, int ear, const float* ir, int taps) {
    alignas(64) float buf[HRTF_FFT] = {};
    for (int i = 0; i < std::min(taps, HRTF_BLOCK); ++i) buf[i] = ir[i] * (1.0f / HRTF_FFT); // pffft is unscaled
    float* dst = &spectra_[(static_cast<size_t>(index) * 2 + ear) * HRTF_FFT];
    pffft_transform(hrtfFftSetup(), buf, dst, nullptr, PFFFT_FORWARD);
}

bool HrtfSet::load(const std::filesystem::path& file, u32 sampleRate) {
    std::ifstream f(file, std::ios::binary);
    if (!f) {
        log::warn("HRTF: {} fehlt", file.generic_string());
        return false;
    }
    char magic[4];
    u32 version = 0, rate = 0, taps = 0, azc = 0, elc = 0;
    f.read(magic, 4);
    if (!f || std::memcmp(magic, "VHRT", 4) != 0 || !readPod(f, version) || version != 1 || !readPod(f, rate) ||
        !readPod(f, taps) || !readPod(f, azc) || !readPod(f, elc) || azc == 0 || elc == 0 || taps == 0 || taps > 4096) {
        log::warn("HRTF: {} ist keine gueltige HRTF-Datei", file.generic_string());
        return false;
    }
    std::vector<float> elev(elc);
    float scale = 1.0f;
    f.read(reinterpret_cast<char*>(elev.data()), elc * sizeof(float));
    readPod(f, scale);
    std::vector<float> delays(static_cast<size_t>(elc) * azc * 2);
    f.read(reinterpret_cast<char*>(delays.data()), delays.size() * sizeof(float));
    std::vector<i16> ir(static_cast<size_t>(elc) * azc * 2 * taps);
    f.read(reinterpret_cast<char*>(ir.data()), ir.size() * sizeof(i16));
    if (!f) {
        log::warn("HRTF: {} ist abgeschnitten", file.generic_string());
        return false;
    }
    setGrid(azc, std::move(elev));
    const double ratio = static_cast<double>(sampleRate) / rate;
    std::vector<float> resp(taps);
    for (u32 d = 0; d < elc * azc; ++d)
        for (int ear = 0; ear < 2; ++ear) {
            const i16* src = &ir[(static_cast<size_t>(d) * 2 + ear) * taps];
            for (u32 i = 0; i < taps; ++i) resp[i] = src[i] * (scale / 32767.0f);
            if (rate == sampleRate) {
                addResponse(d, ear, resp.data(), static_cast<int>(taps));
            } else {
                const std::vector<float> rs = resampleIr(resp.data(), static_cast<int>(taps), ratio, HRTF_BLOCK);
                addResponse(d, ear, rs.data(), static_cast<int>(rs.size()));
            }
            delays_[d * 2 + ear] = static_cast<float>(delays[d * 2 + ear] * ratio);
        }
    description_ = std::format("{} ({} Richtungen, {} Hz{})", file.stem().string(), elc * azc, rate,
                               rate == sampleRate ? "" : std::format(" -> {} Hz", sampleRate));
    log::info("HRTF: {}", description_);
    return true;
}

void HrtfSet::makeSpherical(u32 sampleRate) {
    // Brown & Duda (1998): head shadow H(w, theta) = (1 + j alpha w / 2w0) / (1 + j w / 2w0), w0 = c / a,
    // alpha(theta) = 1.05 + 0.95 cos(theta / 150 deg * 180 deg); delay after Woodworth. theta = angle to the ear.
    constexpr float A = 0.0875f, C = 343.0f;
    std::vector<float> elev;
    for (int e = -90; e <= 90; e += 15) elev.push_back(static_cast<float>(e));
    setGrid(72, elev);
    const float sr = static_cast<float>(sampleRate), w0 = C / A;
    for (u32 ei = 0; ei < elev_.size(); ++ei)
        for (u32 ai = 0; ai < azCount_; ++ai) {
            const float az = ai * azStep_ * PI / 180.0f, el = elev_[ei] * PI / 180.0f;
            const vec3 dir(std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)); // front, left, up
            const u32 index = ei * azCount_ + ai;
            float delay[2];
            for (int ear = 0; ear < 2; ++ear) {
                const float side = ear == 0 ? 1.0f : -1.0f; // left ear on +y
                const float cosT = std::clamp(dir.y * side, -1.0f, 1.0f);
                const float theta = std::acos(cosT);
                const float alpha = 1.05f + 0.95f * std::cos(theta * 180.0f / 150.0f);
                delay[ear] = (theta < PI / 2 ? -A / C * cosT : A / C * (theta - PI / 2)) * sr;
                cfloat buf[HRTF_FFT];
                for (int k = 0; k < HRTF_FFT; ++k) {
                    const int kk = k <= HRTF_FFT / 2 ? k : k - HRTF_FFT;
                    const float w = 2.0f * PI * kk * sr / HRTF_FFT;
                    buf[k] = cfloat(1.0f, alpha * w / (2 * w0)) / cfloat(1.0f, w / (2 * w0));
                }
                hrtfFft(buf, true); // causal one-pole/one-zero response, decays within a few samples
                float ir[HRTF_BLOCK];
                for (int i = 0; i < HRTF_BLOCK; ++i) ir[i] = buf[i].real() * 0.5477f; // energy ≈ 0.6 as the file
                addResponse(index, ear, ir, HRTF_BLOCK);
            }
            const float base = std::min(delay[0], delay[1]);
            delays_[index * 2] = delay[0] - base;
            delays_[index * 2 + 1] = delay[1] - base;
        }
    description_ = "Kugelkopf-Modell (ohne Datensatz)";
    log::info("HRTF: {}", description_);
}

bool HrtfSet::Lookup::sameAs(const Lookup& o) const {
    for (int i = 0; i < 4; ++i)
        if (index[i] != o.index[i] || std::abs(weight[i] - o.weight[i]) > 1e-3f) return false;
    return true;
}

HrtfSet::Lookup HrtfSet::lookup(vec3 d) const {
    Lookup l;
    if (!valid()) return l;
    const float len = glm::length(d);
    if (len < 1e-6f) d = vec3(0, 0, 1);
    else d /= len;
    // SOFA: azimuth counterclockwise from the front (90 = left), elevation up.
    float az = std::atan2(-d.x, d.z) * 180.0f / PI;
    if (az < 0.0f) az += 360.0f;
    const float el = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180.0f / PI;
    u32 e1 = static_cast<u32>(std::upper_bound(elev_.begin(), elev_.end(), el) - elev_.begin());
    e1 = std::clamp<u32>(e1, 1, static_cast<u32>(elev_.size()) - 1);
    const u32 e0 = e1 - 1;
    const float te = std::clamp((el - elev_[e0]) / std::max(elev_[e1] - elev_[e0], 1e-3f), 0.0f, 1.0f);
    const float af = az / azStep_;
    const u32 a0 = static_cast<u32>(af) % azCount_, a1 = (a0 + 1) % azCount_;
    const float ta = af - std::floor(af);
    l.index[0] = e0 * azCount_ + a0;
    l.index[1] = e0 * azCount_ + a1;
    l.index[2] = e1 * azCount_ + a0;
    l.index[3] = e1 * azCount_ + a1;
    l.weight[0] = (1 - te) * (1 - ta);
    l.weight[1] = (1 - te) * ta;
    l.weight[2] = te * (1 - ta);
    l.weight[3] = te * ta;
    for (int ear = 0; ear < 2; ++ear) {
        float dl = 0.0f;
        for (int i = 0; i < 4; ++i) dl += l.weight[i] * delays_[l.index[i] * 2 + ear];
        l.delay[ear] = dl;
    }
    return l;
}

void HrtfSet::spectrum(const Lookup& l, int ear, float* __restrict out) const {
    for (int k = 0; k < HRTF_FFT; ++k) out[k] = 0.0f;
    for (int i = 0; i < 4; ++i) {
        if (l.weight[i] <= 0.0f) continue;
        const float* __restrict src = &spectra_[(static_cast<size_t>(l.index[i]) * 2 + ear) * HRTF_FFT];
        const float w = l.weight[i];
        for (int k = 0; k < HRTF_FFT; ++k) out[k] += src[k] * w;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// HrtfConvolver
// ---------------------------------------------------------------------------------------------------------------

void HrtfConvolver::reset() {
    std::memset(in_, 0, sizeof(in_));
    std::memset(out_, 0, sizeof(out_));
    std::memset(tail_, 0, sizeof(tail_));
    std::memset(dline_, 0, sizeof(dline_));
    pos_ = 0;
    dpos_ = 0;
    hasCur_ = false;
}

void HrtfConvolver::processBlock(const HrtfSet& set) {
    const PFFFT_Setup* fft = hrtfFftSetup();
    const vec3 dir(tx_.load(std::memory_order_relaxed), ty_.load(std::memory_order_relaxed),
                   tz_.load(std::memory_order_relaxed));
    const HrtfSet::Lookup target = set.lookup(dir);
    std::memcpy(x_, in_, sizeof(in_));
    std::memset(x_ + HRTF_BLOCK, 0, sizeof(float) * (HRTF_FFT - HRTF_BLOCK));
    pffft_transform(fft, x_, x_, work_, PFFFT_FORWARD);

    bool fade = false;
    if (!hasCur_ || !target.sameAs(cur_)) {
        if (hasCur_) { // old filter on this block, faded out
            for (int ear = 0; ear < 2; ++ear) {
                pffft_zconvolve_scale(fft, x_, h_[ear], yOld_[ear], 1.0f);
                pffft_transform(fft, yOld_[ear], yOld_[ear], work_, PFFFT_BACKWARD);
            }
            fade = true;
        } else {
            delayTo_[0] = target.delay[0];
            delayTo_[1] = target.delay[1];
        }
        set.spectrum(target, 0, h_[0]);
        set.spectrum(target, 1, h_[1]);
        cur_ = target;
        hasCur_ = true;
    }
    for (int ear = 0; ear < 2; ++ear) {
        pffft_zconvolve_scale(fft, x_, h_[ear], y_[ear], 1.0f);
        pffft_transform(fft, y_[ear], y_[ear], work_, PFFFT_BACKWARD);
    }
    for (int ear = 0; ear < 2; ++ear) {
        const float* y = y_[ear];
        const float* yo = yOld_[ear];
        for (int i = 0; i < HRTF_BLOCK; ++i) {
            float v = y[i];
            if (fade) v = yo[i] + (v - yo[i]) * ((static_cast<float>(i) + 0.5f) * (1.0f / HRTF_BLOCK));
            out_[ear][i] = v + tail_[ear][i];
            tail_[ear][i] = y[i + HRTF_BLOCK];
        }
    }
    delayFrom_[0] = delayTo_[0];
    delayFrom_[1] = delayTo_[1];
    delayTo_[0] = std::min(target.delay[0], static_cast<float>(DELAY_LEN - 2));
    delayTo_[1] = std::min(target.delay[1], static_cast<float>(DELAY_LEN - 2));
}

} // namespace vox::audio
