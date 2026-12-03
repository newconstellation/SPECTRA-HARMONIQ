#pragma once

#include <cmath>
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
    enum class Output { lowPass, bandPassUnityPeak, highPass };

    void setCoefficients (double freqHz, double q, double sampleRate) noexcept
    {
        const auto nyquistSafe = 0.49 * sampleRate;
        const auto f = std::fmin (std::fmax (freqHz, 1.0), nyquistSafe);
        const auto g = std::tan (std::numbers::pi * f / sampleRate);
        k  = 1.0 / q;
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void reset() noexcept { ic1 = ic2 = 0.0; }

    /** Takes another filter's coefficients (not its state): the same result
        as calling setCoefficients() with its arguments, without the tan(). */
    void copyCoefficientsFrom (const Svf& other) noexcept
    {
        k = other.k;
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
    double k = 1.4142135623730951, a1 = 0.0, a2 = 0.0, a3 = 0.0;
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
