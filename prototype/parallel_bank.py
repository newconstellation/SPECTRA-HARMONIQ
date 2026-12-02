"""
SPECTRA | HARMONIQ parallel tone bank: reference prototype.

This is the math the C++ ToneBank implements, written plainly so it can be
plotted and checked.

Every band is a "core" filter B(s) whose peak response is 1:
  bell       -> band-pass   (w/Q)s / (s^2 + (w/Q)s + w^2)
  low shelf  -> low-pass    w^2    / (s^2 + (w/Q)s + w^2)
  high shelf -> high-pass   s^2    / (s^2 + (w/Q)s + w^2)

Boost bands (gain G > 1) feed forward:   H_boost = 1 + sum(k_i * B_i), k_i = G_i - 1
Cut bands   (gain G < 1) sit in feedback: H_cut   = 1 / (1 + sum(c_i * B_i)), c_i = 1/G_i - 1
Total: H = H_cut * H_boost

A single band at its peak gives exactly G either way. Overlapping boosts add
in the linear domain (two +6 dB -> about +9.5 dB, not +12 dB), and
overlapping cuts deepen gently and can never cancel the signal.

The discrete version uses zero-delay-feedback state-variable filters (TPT/SVF),
so the cut feedback loop has no unit delay in it and can be solved exactly
per sample. `simulate()` runs that per-sample algorithm and is checked
against the analog curves.

Run:  python3 prototype/parallel_bank.py   (writes PNGs into prototype/plots/)
"""

from __future__ import annotations

import math
import os
from dataclasses import dataclass

import numpy as np

BELL, LOW_SHELF, HIGH_SHELF = "bell", "low_shelf", "high_shelf"
SHELF_Q = 1.0 / math.sqrt(2.0)


def bw_to_q(octaves: float) -> float:
    p = 2.0 ** octaves
    return math.sqrt(p) / (p - 1.0)


@dataclass
class Band:
    kind: str
    freq: float
    gain_db: float
    bw_oct: float = 1.0

    @property
    def q(self) -> float:
        return SHELF_Q if self.kind != BELL else bw_to_q(self.bw_oct)

    @property
    def g_lin(self) -> float:
        return 10.0 ** (self.gain_db / 20.0)


# ---------------------------------------------------------------- analog ----

def core_analog(band: Band, f: np.ndarray) -> np.ndarray:
    s = 1j * f / band.freq  # normalised to w = 1
    q = band.q
    den = s * s + s / q + 1.0
    if band.kind == BELL:
        return (s / q) / den
    if band.kind == LOW_SHELF:
        return 1.0 / den
    return (s * s) / den


def parallel_analog(bands: list[Band], f: np.ndarray) -> np.ndarray:
    fwd = np.ones_like(f, dtype=complex)
    fb = np.ones_like(f, dtype=complex)
    for b in bands:
        core = core_analog(b, f)
        if b.g_lin >= 1.0:
            fwd += (b.g_lin - 1.0) * core
        else:
            fb += (1.0 / b.g_lin - 1.0) * core
    return fwd / fb


def series_analog(bands: list[Band], f: np.ndarray) -> np.ndarray:
    """Conventional series EQ with the same single-band curves."""
    h = np.ones_like(f, dtype=complex)
    for b in bands:
        h *= parallel_analog([b], f)
    return h


def naive_feedforward_analog(bands: list[Band], f: np.ndarray) -> np.ndarray:
    """What happens if cuts are also just summed forward (the trap we avoid)."""
    h = np.ones_like(f, dtype=complex)
    for b in bands:
        h += (b.g_lin - 1.0) * core_analog(b, f)
    return h


# ------------------------------------------------------- discrete (ZDF) ----

class Svf:
    """Trapezoidal (TPT) state-variable filter. Each output is linear in the
    current input: out = G * x + S, which is what lets us solve the cut
    feedback loop without a delay."""

    def __init__(self, band: Band, fs: float):
        self.kind = band.kind
        g = math.tan(math.pi * band.freq / fs)
        self.k = 1.0 / band.q
        self.a1 = 1.0 / (1.0 + g * (g + self.k))
        self.a2 = g * self.a1
        self.a3 = g * self.a2
        self.ic1 = 0.0
        self.ic2 = 0.0

    def linear_form(self) -> tuple[float, float]:
        a1, a2, a3, k, ic1, ic2 = self.a1, self.a2, self.a3, self.k, self.ic1, self.ic2
        s1 = a1 * ic1 - a2 * ic2              # v1 = a2*x + s1
        s2 = ic2 + a2 * ic1 - a3 * ic2        # v2 = a3*x + s2
        if self.kind == BELL:                 # unity-peak band-pass = k*v1
            return k * a2, k * s1
        if self.kind == LOW_SHELF:            # low-pass = v2
            return a3, s2
        return 1.0 - k * a2 - a3, -k * s1 - s2  # high-pass = x - k*v1 - v2

    def tick(self, x: float) -> None:
        v3 = x - self.ic2
        v1 = self.a1 * self.ic1 + self.a2 * v3
        v2 = self.ic2 + self.a2 * self.ic1 + self.a3 * v3
        self.ic1 = 2.0 * v1 - self.ic1
        self.ic2 = 2.0 * v2 - self.ic2


def simulate(bands: list[Band], x: np.ndarray, fs: float) -> np.ndarray:
    filters = [Svf(b, fs) for b in bands]
    ks = [max(b.g_lin - 1.0, 0.0) for b in bands]
    cs = [max(1.0 / b.g_lin - 1.0, 0.0) for b in bands]
    out = np.empty_like(x)
    for n, xn in enumerate(x):
        forms = [flt.linear_form() for flt in filters]
        num = xn - sum(c * S for c, (_, S) in zip(cs, forms))
        den = 1.0 + sum(c * G for c, (G, _) in zip(cs, forms))
        y = num / den
        z = y + sum(k * (G * y + S) for k, (G, S) in zip(ks, forms))
        for flt in filters:
            flt.tick(y)
        out[n] = z
    return out


def discrete_response(bands: list[Band], fs: float, n: int = 1 << 15):
    imp = np.zeros(n)
    imp[0] = 1.0
    h = np.fft.rfft(simulate(bands, imp, fs))
    f = np.fft.rfftfreq(n, 1.0 / fs)
    return f[1:], h[1:]


# ----------------------------------------------------------------- plots ----

def db(h):
    return 20.0 * np.log10(np.maximum(np.abs(h), 1e-12))


def main() -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    out_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "plots")
    os.makedirs(out_dir, exist_ok=True)
    f = np.geomspace(10, 24000, 2000)
    fs = 48000.0

    def axis(ax, title, ylim=(-15, 15)):
        ax.set_xscale("log")
        ax.set_xlim(10, 24000)
        ax.set_ylim(*ylim)
        ax.grid(True, which="both", alpha=0.25)
        ax.set_title(title, fontsize=10)
        ax.set_xlabel("Hz")
        ax.set_ylabel("dB")

    fig, axes = plt.subplots(2, 2, figsize=(13, 8.5))

    # 1. Two +6 dB bells on top of each other
    boosts = [Band(BELL, 1000, 6, 1.5), Band(BELL, 1000, 6, 1.5)]
    ax = axes[0, 0]
    ax.plot(f, db(series_analog(boosts, f)), "--", label="series EQ: +12 dB")
    ax.plot(f, db(parallel_analog(boosts, f)), lw=2, label="SPECTRA parallel: about +9.5 dB")
    ax.plot(f, db(parallel_analog(boosts[:1], f)), ":", label="one band alone: +6 dB")
    axis(ax, "Two +6 dB bells at 1 kHz")
    ax.legend(fontsize=8)

    # 2. Two -9 dB cuts on top of each other
    cuts = [Band(BELL, 1000, -6, 1.5), Band(BELL, 1000, -6, 1.5)]
    ax = axes[0, 1]
    ax.plot(f, db(series_analog(cuts, f)), "--", label="series EQ: -12 dB")
    ax.plot(f, db(parallel_analog(cuts, f)), lw=2, label="SPECTRA parallel (feedback cuts): about -9.5 dB")
    ax.plot(f, db(naive_feedforward_analog(cuts, f)), ":", label="naive forward sum: cancels to silence")
    axis(ax, "Two -6 dB bells at 1 kHz", ylim=(-40, 5))
    ax.legend(fontsize=8)

    # 3. A typical mastering move
    move = [
        Band(LOW_SHELF, 60, 3),
        Band(BELL, 250, -2.5, 1.5),
        Band(BELL, 3500, 2, 2.0),
        Band(HIGH_SHELF, 14000, 3),
    ]
    ax = axes[1, 0]
    ax.plot(f, db(series_analog(move, f)), "--", label="series EQ")
    ax.plot(f, db(parallel_analog(move, f)), lw=2, label="SPECTRA parallel")
    axis(ax, "Mastering move: +3 @60 shelf, -2.5 @250, +2 @3.5k, +3 @14k shelf", ylim=(-6, 6))
    ax.legend(fontsize=8)

    # 4. Low shelf boost plus a bell cut just above (classic passive trick)
    trick = [Band(LOW_SHELF, 80, 6), Band(BELL, 200, -6, 1.2)]
    ax = axes[1, 1]
    ax.plot(f, db(series_analog(trick, f)), "--", label="series EQ")
    ax.plot(f, db(parallel_analog(trick, f)), lw=2, label="SPECTRA parallel")
    fd, hd = discrete_response(trick, fs)
    ax.plot(fd, db(hd), "k:", lw=1, label="C++ algorithm (48 kHz) check")
    axis(ax, "Low shelf +6 @80 Hz with a -6 dB bell @200 Hz", ylim=(-8, 8))
    ax.legend(fontsize=8)

    fig.suptitle("SPECTRA | HARMONIQ: how parallel bands sum", fontsize=13)
    fig.tight_layout()
    path = os.path.join(out_dir, "parallel_summing.png")
    fig.savefig(path, dpi=130)
    print("wrote", path)

    # Report peak numbers for the docs
    print("two +6 dB bells, parallel peak: %.2f dB" % db(parallel_analog(boosts, np.array([1000.0])))[0])
    print("two -6 dB bells, parallel dip:  %.2f dB" % db(parallel_analog(cuts, np.array([1000.0])))[0])
    print("two -6 dB bells, naive dip:     %.2f dB" % db(naive_feedforward_analog(cuts, np.array([1000.0])))[0])
    fa = np.interp(fd, f, db(parallel_analog(trick, f)))
    mask = fd < 10000
    print("ZDF vs analog max error below 10 kHz: %.3f dB" % np.max(np.abs(fa[mask] - db(hd)[mask])))


if __name__ == "__main__":
    main()
