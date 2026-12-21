#!/usr/bin/env python3
"""Bakes a SOFA HRIR set (SimpleFreeFieldHRIR) into the engine's compact HRTF file (D-S7).

    python3 scripts/bake_hrtf.py D1_48K_24bit_256tap_FIR_SOFA.sofa assets/sounds/hrtf/sadie_ku100.hrtf

Needs numpy and h5py. Steps:
  1. Pick, for every grid direction (azimuth step x measured elevation rings), the nearest measured direction.
  2. Interaural time difference per direction: onset (-20 dB of the low-passed envelope, 8x oversampled) per ear;
     stored as a delay per ear relative to the nearer ear.
  3. Symmetry: the dummy head is symmetric, the measurement not quite (about 1 dB at the front). Each ear's
     magnitude and delay are averaged with the other ear at the mirrored azimuth.
  4. Diffuse-field equalization: average power spectrum over all directions (weighted by solid angle), smoothed
     to 1/3 octave, inverted (limited to +-12 dB) -> sounds keep their timbre, only the direction colours them.
  5. Every ear response becomes minimum phase (cepstrum) and is cut to `taps` samples with a short fade.
     Minimum-phase responses can be interpolated linearly between directions without comb filtering; the time
     difference comes back as a separate fractional delay at runtime.
  6. Normalization: mean energy over directions of left + right = 0.6, about the loudness of miniaudio's panning
     (-6 dB per ear in front, full level on the near ear at the side).

File format (little endian):
  char[4] "VHRT", u32 version=1, u32 sampleRate, u32 taps, u32 azCount, u32 elCount,
  f32 elevations[elCount] (degrees, ascending), f32 scale,
  f32 delays[elCount][azCount][2] (samples, left/right),
  i16 ir[elCount][azCount][2][taps] (times scale / 32767).
Azimuth a_i = i * 360 / azCount degrees, counterclockwise from the front (90 = left), as in SOFA.
"""
import struct
import sys

import h5py
import numpy as np

AZ_STEP = 5.0
TAPS = 128
FFT = 2048


def sph_to_vec(az, el):
    az, el = np.radians(az), np.radians(el)
    return np.stack([np.cos(el) * np.cos(az), np.cos(el) * np.sin(az), np.sin(el)], axis=-1)


def onset(ir, sr, over=8):
    """Onset time in samples: first crossing of -20 dB of the envelope of the low-passed (< 1.5 kHz) response."""
    n = len(ir) * over
    spec = np.fft.rfft(ir)
    f = np.fft.rfftfreq(len(ir), 1.0 / sr)
    spec[f > 1500.0] = 0
    x = np.abs(np.fft.irfft(spec, n))  # zero-padded spectrum = band-limited upsampling
    i = np.argmax(x >= 0.1 * x.max())
    return i / over


def smooth_octave(mag, freqs, frac=3):
    out = np.empty_like(mag)
    for i, f in enumerate(freqs):
        if f <= 0:
            out[i] = mag[i]
            continue
        lo, hi = f * 2 ** (-0.5 / frac), f * 2 ** (0.5 / frac)
        sel = (freqs >= lo) & (freqs <= hi)
        out[i] = np.sqrt(np.mean(mag[sel] ** 2))
    return out


def min_phase(mag):
    """Minimum-phase spectrum (full FFT length) from a magnitude (rfft layout) via the real cepstrum."""
    n = (len(mag) - 1) * 2
    logm = np.log(np.maximum(mag, 1e-8))
    cep = np.fft.irfft(logm, n)
    w = np.zeros(n)
    w[0] = 1
    w[1:n // 2] = 2
    w[n // 2] = 1
    return np.exp(np.fft.rfft(cep * w, n))


def main(src, dst):
    f = h5py.File(src, "r")
    sr = int(f["Data.SamplingRate"][0])
    ir = f["Data.IR"][:]  # [M, 2, N]
    pos = f["SourcePosition"][:]  # az, el, r (degrees)
    mvec = sph_to_vec(pos[:, 0], pos[:, 1])

    elevs = np.unique(np.round(pos[:, 1], 3))
    azs = np.arange(0.0, 360.0, AZ_STEP)
    grid = []
    worst = 0.0
    for el in elevs:
        for az in azs:
            v = sph_to_vec(az, el)
            d = mvec @ v
            j = int(np.argmax(d))
            worst = max(worst, np.degrees(np.arccos(min(1.0, d[j]))))
            grid.append(j)
    grid = np.array(grid)
    print(f"{len(elevs)} elevations x {len(azs)} azimuths, nearest measurement at most {worst:.2f} deg away")

    sel = ir[grid]  # [G, 2, N]
    G = len(grid)
    delays = np.zeros((G, 2))
    for g in range(G):
        on = [onset(sel[g, e], sr) for e in range(2)]
        base = min(on)
        delays[g] = [on[0] - base, on[1] - base]

    elc, azc = len(elevs), len(azs)
    mirror = np.array([e * azc + (azc - a) % azc for e in range(elc) for a in range(azc)])
    spec = np.fft.rfft(sel, FFT, axis=-1)  # [G, 2, F]
    mag = np.abs(spec)
    mag = np.sqrt(0.5 * (mag ** 2 + mag[mirror][:, ::-1] ** 2))
    delays = 0.5 * (delays + delays[mirror][:, ::-1])

    # Diffuse-field average, weighted by the solid angle of each grid cell (cos elevation, poles get a small cap).
    freqs = np.fft.rfftfreq(FFT, 1.0 / sr)
    el_of = np.repeat(elevs, len(azs))
    w = np.maximum(np.cos(np.radians(el_of)), 0.02)
    power = np.sum((mag ** 2) * w[:, None, None], axis=(0, 1)) / (2 * np.sum(w))
    df = smooth_octave(np.sqrt(power), freqs)
    eq = 1.0 / np.clip(df / np.median(df[(freqs > 200) & (freqs < 2000)]), 10 ** (-12 / 20), 10 ** (12 / 20))
    eq = smooth_octave(eq, freqs)

    out = np.zeros((G, 2, TAPS))
    fade = np.ones(TAPS)
    nf = 24
    fade[-nf:] = 0.5 * (1 + np.cos(np.linspace(0, np.pi, nf)))
    tail = []
    for g in range(G):
        for e in range(2):
            h = np.fft.irfft(min_phase(mag[g, e] * eq), FFT)
            tail.append(np.sum(h[TAPS:] ** 2) / max(np.sum(h ** 2), 1e-20))
            out[g, e] = h[:TAPS] * fade
    print(f"energy beyond {TAPS} taps: mean {10 * np.log10(np.mean(tail)):.1f} dB, max {10 * np.log10(max(tail)):.1f} dB")

    energy = np.sum(out ** 2, axis=(1, 2))
    out /= np.sqrt(np.sum(energy * w) / np.sum(w) / 0.6)
    scale = float(np.abs(out).max()) * 1.0001
    q = np.round(out / scale * 32767).astype("<i2")

    with open(dst, "wb") as fo:
        fo.write(b"VHRT")
        fo.write(struct.pack("<5I", 1, sr, TAPS, azc, elc))
        fo.write(np.asarray(elevs, "<f4").tobytes())
        fo.write(struct.pack("<f", scale))
        fo.write(delays.reshape(elc, azc, 2).astype("<f4").tobytes())
        fo.write(q.reshape(elc, azc, 2, TAPS).tobytes())
    front = (np.abs(elevs - 0).argmin()) * azc
    left = front + int(90 / AZ_STEP)
    print(f"ITD at 90 deg left: {delays[left]} samples, front: {delays[front]}; scale {scale:.4f}; wrote {dst}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    main(sys.argv[1], sys.argv[2])
