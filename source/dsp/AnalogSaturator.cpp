#include "AnalogSaturator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace sh::dsp
{

namespace
{
    // Envelope of the driven signal: fast peak follower, plus a slow one for tube sag.
    constexpr double attackSeconds = 0.002, releaseSeconds = 0.08;
    constexpr double sagAttackSeconds = 0.03, sagReleaseSeconds = 0.35;

    // Tape
    constexpr double tapeLoopWidth = 0.2;     // play-operator half width at envelope 1
    constexpr double tapeLoopAmount = 0.3;    // how much of the lagging magnetisation is heard
    constexpr double selfErasureHz = 8000.0;  // above this, highs compress with level
    constexpr double selfErasure = 0.5;

    // Tube
    constexpr double tubeBias = 0.25;         // static bias (matches the original shaper)
    constexpr double tubeBiasSwing = 0.35;    // extra bias per unit of envelope
    constexpr double tubeSag = 0.12;

    // Iron
    constexpr double fluxHz = 120.0;          // below this the core sees extra flux
    constexpr double fluxEmphasis = 1.0;      // up to +6 dB more drive for the lows
    constexpr double ironLoopWidth = 0.12;
    constexpr double ironLoopAmount = 0.15;

    constexpr double maxEnvelope = 1.5;       // caps the level-dependent layers

    double coefficient (double seconds, double rate) noexcept { return std::exp (-1.0 / (seconds * rate)); }

    double follow (double state, double level, double up, double down) noexcept
    {
        const auto c = level > state ? up : down;
        return level + c * (state - level);
    }

    // ---- Antiderivatives of the static curves, for ADAA ----

    double tapeCurve (double a) noexcept   // a >= 0
    {
        return a / std::pow (1.0 + a * a * std::sqrt (a), 0.4);
    }

    /** The tape curve has no closed-form integral: tabulate it once (at load,
        never on the audio thread) and read it with cubic Hermite
        interpolation, which uses the exact slope at each node. */
    class TapeIntegral
    {
    public:
        TapeIntegral()
        {
            slope[0] = 0.0;
            value[0] = 0.0;
            for (int i = 1; i <= cells; ++i)
            {
                // Simpson's rule on 8 sub-intervals per cell.
                const auto x0 = (i - 1) * step;
                constexpr int sub = 8;
                const auto hs = step / sub;
                double sum = tapeCurve (x0) + tapeCurve (x0 + step);
                for (int k = 1; k < sub; ++k)
                    sum += (k % 2 == 1 ? 4.0 : 2.0) * tapeCurve (x0 + k * hs);
                value[static_cast<size_t> (i)] = value[static_cast<size_t> (i - 1)] + sum * hs / 3.0;
                slope[static_cast<size_t> (i)] = tapeCurve (i * step);
            }
        }

        double operator() (double x) const noexcept   // F(x), even
        {
            const auto a = std::abs (x);
            if (a >= range)
            {
                // Past the table the curve is 1 - 0.4 a^-2.5 + ...: integrate that.
                constexpr double c = 0.4 / 1.5;
                return value[cells] + (a - range) + c * (std::pow (a, -1.5) - std::pow (range, -1.5));
            }
            const auto pos = a / step;
            const auto i = static_cast<size_t> (pos);
            const auto t = pos - static_cast<double> (i);
            const auto t2 = t * t, t3 = t2 * t;
            return (2.0 * t3 - 3.0 * t2 + 1.0) * value[i] + (t3 - 2.0 * t2 + t) * step * slope[i]
                 + (3.0 * t2 - 2.0 * t3) * value[i + 1] + (t3 - t2) * step * slope[i + 1];
        }

    private:
        static constexpr int cells = 8192;
        static constexpr double range = 64.0, step = range / cells;
        std::array<double, cells + 1> value {}, slope {};
    };

    const TapeIntegral tapeIntegral;

    double ironIntegral (double x) noexcept   // of sign(x) * (1 - exp(-|x|))
    {
        const auto a = std::abs (x);
        return a + std::exp (-a) - 1.0;
    }

    double logCosh (double x) noexcept   // of tanh, without overflow
    {
        const auto a = std::abs (x);
        return a + std::log1p (std::exp (-2.0 * a)) - std::numbers::ln2;
    }
}

double AnalogSaturator::fastTanh (double x) noexcept
{
    // Rational approximation (as used by Eigen), clamped where tanh is within
    // 3e-7 of +-1. Max error about 2.6e-7.
    constexpr double limit = 7.90531110763549805;
    x = std::clamp (x, -limit, limit);
    const auto x2 = x * x;
    auto p = -2.76076847742355e-16;
    p = p * x2 + 2.00018790482477e-13;
    p = p * x2 - 8.60467152213735e-11;
    p = p * x2 + 5.12229709037114e-08;
    p = p * x2 + 1.48572235717979e-05;
    p = p * x2 + 6.37261928875436e-04;
    p = p * x2 + 4.89352455891786e-03;
    auto q = 1.19825839466702e-06;
    q = q * x2 + 1.18534705686654e-04;
    q = q * x2 + 2.26843463243900e-03;
    q = q * x2 + 4.89352518554385e-03;
    return x * p / q;
}

double AnalogSaturator::antialiased (double x, Character character, double bias, double t) noexcept
{
    // First-order ADAA of the residual f(x) - x:
    //   y = x + (F(x) - F(x1)) / (x - x1) - (x + x1) / 2
    // where F is the curve's antiderivative and x1 the previous input. When
    // the input barely moved, the quotient is ill conditioned: use the
    // residual at the midpoint instead (the same value to second order).
    const auto x1 = previousInput;
    previousInput = x;
    const auto dx = x - x1;

    // ADAA delays what it acts on by half a sample. The clean part goes
    // through a half-sample allpass (first-order Thiran) so that the two stay
    // in step and the curve still compresses the top octave as it should.
    const auto clean = cleanDelay.process (x);

    // The tube curve is normalised:  f(v) = (tanh(v + b) - t) / (1 - t^2),  t = tanh(b).
    const auto tubeScale = 1.0 / (1.0 - t * t);

    if (std::abs (dx) < 1.0e-5)
    {
        const auto m = 0.5 * (x + x1);
        double f = m;
        switch (character)
        {
            case Character::tape: f = std::copysign (tapeCurve (std::abs (m)), m); break;
            case Character::iron: f = std::copysign (1.0 - std::exp (-std::abs (m)), m); break;
            case Character::tube: f = (fastTanh (m + bias) - t) * tubeScale; break;
        }
        return clean + (f - m);
    }

    double integralDifference = dx;
    switch (character)
    {
        case Character::tape: integralDifference = tapeIntegral (x) - tapeIntegral (x1); break;
        case Character::iron: integralDifference = ironIntegral (x) - ironIntegral (x1); break;
        case Character::tube: integralDifference = (logCosh (x + bias) - logCosh (x1 + bias) - t * dx) * tubeScale; break;
    }
    return clean + integralDifference / dx - 0.5 * (x + x1);
}

double AnalogSaturator::shape (double x, Character character) noexcept
{
    switch (character)
    {
        case Character::tape:
            // Smooth symmetric knee, gentler than tanh: mostly odd harmonics, soft top end.
        {
            // |x|^2.5 as |x|^2 * sqrt|x|: the same value (to the last bit or
            // so) for a fraction of the cost of pow(), at up to 4x the sample rate.
            const auto a = std::abs (x);
            return x / std::pow (1.0 + a * a * std::sqrt (a), 0.4);
        }

        case Character::tube:
        {
            // Biased tanh: asymmetric, so it adds even harmonics. Unity slope at 0.
            static const double t = std::tanh (tubeBias);
            return (std::tanh (x + tubeBias) - t) / (1.0 - t * t);
        }

        case Character::iron:
            // Exponential soft clip: firmer than tape, transformer-like odd harmonics.
            return std::copysign (1.0 - std::exp (-std::abs (x)), x);
    }
    return x;
}

void AnalogSaturator::prepare (double processingRate) noexcept
{
    const auto rate = processingRate > 0.0 ? processingRate : 48000.0;
    attack = coefficient (attackSeconds, rate);
    release = coefficient (releaseSeconds, rate);
    slowAttack = coefficient (sagAttackSeconds, rate);
    slowRelease = coefficient (sagReleaseSeconds, rate);
    hfSplit.setCoefficients (selfErasureHz, rate);
    fluxPre.setCoefficients (fluxHz, rate);
    fluxPost.setCoefficients (fluxHz, rate);
    reset();
}

void AnalogSaturator::reset() noexcept
{
    env = slowEnv = play = previousInput = 0.0;
    cleanDelay.reset();
    hfSplit.reset();
    fluxPre.reset();
    fluxPost.reset();
}

double AnalogSaturator::hysteresis (double u, double width, double amount) noexcept
{
    // Play operator: the state only moves once the input has travelled more
    // than `width` away from it, so it lags on every reversal.
    play = std::clamp (play, u - width, u + width);
    return u + amount * (play - u);
}

double AnalogSaturator::process (double u, Character character) noexcept
{
    env = follow (env, std::abs (u), attack, release);
    const auto e = std::min (env, maxEnvelope);
    const auto e2 = e * e;

    switch (character)
    {
        case Character::tape:
        {
            const auto y = antialiased (hysteresis (u, tapeLoopWidth * e2, tapeLoopAmount), character, 0.0, 0.0);
            if (! selfErasureOn)
                return y;
            const auto lows = hfSplit.processLowPass (y);
            return lows + (y - lows) / (1.0 + selfErasure * e2);
        }

        case Character::tube:
        {
            slowEnv = follow (slowEnv, std::abs (u), slowAttack, slowRelease);
            const auto s = std::min (slowEnv, maxEnvelope);
            const auto v = u / (1.0 + tubeSag * s * s);

            // Normalised so the small-signal slope stays 1 whatever the bias.
            const auto bias = tubeBias + tubeBiasSwing * e2;
            return antialiased (v, character, bias, fastTanh (bias));
        }

        case Character::iron:
        {
            // Pre-emphasise the lows (H = 1 + k*LP), saturate, then apply the
            // exact inverse 1 / (1 + k*LP), solved without delay from the TPT
            // one-pole's linear form. Small signals come out unchanged; loud
            // lows saturate harder than highs, as in a real core.
            const auto pre = fluxPre.processLowPass (u);
            const auto s = antialiased (hysteresis (u + fluxEmphasis * pre, ironLoopWidth * e2, ironLoopAmount), character, 0.0, 0.0);
            const auto a = fluxPost.gain(), offset = fluxPost.offset();
            const auto y = (s - fluxEmphasis * offset) / (1.0 + fluxEmphasis * a);
            fluxPost.processLowPass (y);
            return y;
        }
    }
    return u;
}

} // namespace sh::dsp
