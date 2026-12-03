#pragma once

#include "MatchedDesign.h"

#include <cmath>
#include <complex>
#include <numbers>

namespace sh::dsp
{

/** Trapezoidal (TPT) state-variable filter core, double precision.

    Every output is linear in the current input sample:  out = G * x + S,
    where G depends only on the coefficients and S only on the stored state.
    That "linear form" is what lets the ToneBank solve its delay-free cut
    feedback loop exactly, one sample at a time.

    See prototype/parallel_bank.py for the reference implementation.
*/
class Svf
{
public:
    /** mixed = the biquad set with setFromBiquad(). */
    enum class Output { lowPass, bandPassUnityPeak, highPass, mixed };

    void setCoefficients (double freqHz, double q, double sampleRate) noexcept
    {
        const auto nyquistSafe = 0.49 * sampleRate;
        const auto f = std::fmin (std::fmax (freqHz, 1.0), nyquistSafe);
        setGK (std::tan (std::numbers::pi * f / sampleRate), 1.0 / q);
    }

    /** Realises any stable digital biquad with this (modulation friendly)
        structure, read with Output::mixed. Every digital biquad is the
        bilinear image of some analog one: find it, then set the SVF to its
        poles and mix the LP/BP/HP outputs for its zeros. */
    void setFromBiquad (const Biquad& h) noexcept
    {
        // With u = (z - 1) / (z + 1):  N(u) = c0 + c1 u + c2 u^2,  D(u) = d0 + d1 u + d2 u^2.
        const auto c0 = h.b0 + h.b1 + h.b2, c1 = 2.0 * (h.b0 - h.b2), c2 = h.b0 - h.b1 + h.b2;
        const auto d0 = 1.0 + h.a1 + h.a2, d1 = 2.0 * (1.0 - h.a2), d2 = 1.0 - h.a1 + h.a2;
        const auto gg = std::sqrt (d0 / d2);
        setGK (gg, gg * d1 / d0);

        // Output = mLp * LP + mBp * BP(raw) + mHp * HP, with HP = x - k*v1 - v2.
        const auto mLp = c0 / d0, mBp = c1 * gg / d0, mHp = c2 / d2;
        mixX = mHp;
        mixV1 = mBp - k * mHp;
        mixV2 = mLp - mHp;
    }

    /** Transfer function of one output at a frequency (for display). */
    std::complex<double> response (Output output, double freqHz, double sampleRate) const noexcept
    {
        const auto z = std::polar (1.0, 2.0 * std::numbers::pi * freqHz / sampleRate);
        const auto s = (z - 1.0) / ((z + 1.0) * g);   // normalised analog frequency
        const auto d = s * s + k * s + 1.0;
        const auto v1 = s / d, v2 = 1.0 / d;
        switch (output)
        {
            case Output::bandPassUnityPeak: return k * v1;
            case Output::lowPass:           return v2;
            case Output::highPass:          return s * s / d;
            case Output::mixed:             return mixX + mixV1 * v1 + mixV2 * v2;
        }
        return 0.0;
    }

    void reset() noexcept { ic1 = ic2 = 0.0; }

    /** Takes another filter's coefficients (not its state): the same result
        as calling setCoefficients() with its arguments, without the tan(). */
    void copyCoefficientsFrom (const Svf& other) noexcept
    {
        g = other.g;
        k = other.k;
        mixX = other.mixX;
        mixV1 = other.mixV1;
        mixV2 = other.mixV2;
        a1 = other.a1;
        a2 = other.a2;
        a3 = other.a3;
    }

    struct Linear { double gain; double offset; };

    /** Output for the next sample as  gain * x + offset. */
    Linear linearForm (Output output) const noexcept
    {
        const auto s1 = a1 * ic1 - a2 * ic2;        // v1 = a2 * x + s1
        const auto s2 = ic2 + a2 * ic1 - a3 * ic2;  // v2 = a3 * x + s2

        switch (output)
        {
            case Output::bandPassUnityPeak: return { k * a2, k * s1 };
            case Output::lowPass:           return { a3, s2 };
            case Output::highPass:          return { 1.0 - k * a2 - a3, -k * s1 - s2 };
            case Output::mixed:             return { mixX + mixV1 * a2 + mixV2 * a3, mixV1 * s1 + mixV2 * s2 };
        }
        return { 0.0, 0.0 };
    }

    /** Advances the state with input x. */
    void tick (double x) noexcept
    {
        const auto v3 = x - ic2;
        const auto v1 = a1 * ic1 + a2 * v3;
        const auto v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
    }

    /** Convenience: one sample through, returning the chosen output. */
    double process (double x, Output output) noexcept
    {
        const auto lin = linearForm (output);
        const auto y = lin.gain * x + lin.offset;
        tick (x);
        return y;
    }

private:
    void setGK (double newG, double newK) noexcept
    {
        g = newG;
        k = newK;
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    double g = 0.0, k = 1.4142135623730951, a1 = 0.0, a2 = 0.0, a3 = 0.0;
    double mixX = 0.0, mixV1 = 0.0, mixV2 = 0.0;
    double ic1 = 0.0, ic2 = 0.0;
};

/** First-order TPT filter, used for odd cut-filter slopes. */
class OnePole
{
public:
    void setCoefficients (double freqHz, double sampleRate) noexcept
    {
        const auto f = std::fmin (std::fmax (freqHz, 1.0), 0.49 * sampleRate);
        const auto g = std::tan (std::numbers::pi * f / sampleRate);
        a = g / (1.0 + g);
    }

    /** Sets the integrator gain directly (g = tan(pi * f / fs)). */
    void setG (double g) noexcept { a = g / (1.0 + g); }

    static double gFor (double freqHz, double sampleRate) noexcept
    {
        return std::tan (std::numbers::pi * std::fmin (std::fmax (freqHz, 1.0), 0.49 * sampleRate) / sampleRate);
    }

    void reset() noexcept { s = 0.0; }

    /** Low-pass transfer function at a frequency (for display). */
    std::complex<double> lowPassResponse (double freqHz, double sampleRate) const noexcept
    {
        const auto gg = a / (1.0 - a);
        const auto z = std::polar (1.0, 2.0 * std::numbers::pi * freqHz / sampleRate);
        return 1.0 / (1.0 + (z - 1.0) / ((z + 1.0) * gg));
    }

    /** Linear form of the next low-pass output: gain() * x + offset(). */
    double gain() const noexcept { return a; }
    double offset() const noexcept { return (1.0 - a) * s; }

    /** Returns the low-pass output; high-pass is x - lowPass. */
    double processLowPass (double x) noexcept
    {
        const auto v = (x - s) * a;
        const auto lp = v + s;
        s = lp + v;
        return lp;
    }

private:
    double a = 0.0, s = 0.0;
};

} // namespace sh::dsp
