#include "AnalogSaturator.h"

#include <algorithm>
#include <cmath>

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
    env = slowEnv = play = 0.0;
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
            const auto y = shape (hysteresis (u, tapeLoopWidth * e2, tapeLoopAmount), character);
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
            const auto t = std::tanh (bias);
            return (std::tanh (v + bias) - t) / (1.0 - t * t);
        }

        case Character::iron:
        {
            // Pre-emphasise the lows (H = 1 + k*LP), saturate, then apply the
            // exact inverse 1 / (1 + k*LP), solved without delay from the TPT
            // one-pole's linear form. Small signals come out unchanged; loud
            // lows saturate harder than highs, as in a real core.
            const auto pre = fluxPre.processLowPass (u);
            const auto s = shape (hysteresis (u + fluxEmphasis * pre, ironLoopWidth * e2, ironLoopAmount), character);
            const auto a = fluxPost.gain(), offset = fluxPost.offset();
            const auto y = (s - fluxEmphasis * offset) / (1.0 + fluxEmphasis * a);
            fluxPost.processLowPass (y);
            return y;
        }
    }
    return u;
}

} // namespace sh::dsp
