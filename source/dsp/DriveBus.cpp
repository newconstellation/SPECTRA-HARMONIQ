#include "DriveBus.h"

#include <algorithm>
#include <cmath>

namespace sh::dsp
{

namespace
{
    constexpr double butterworthQ = 0.7071067811865476;
    constexpr double tiltPivotHz = 800.0;
    constexpr double dcCutoffHz = 8.0;
    constexpr double rampSeconds = 0.02;
    constexpr double tubeBias = 0.25;

    double dbToGain (double db) noexcept { return std::pow (10.0, db / 20.0); }
}

double DriveBus::shape (double x, Character character) noexcept
{
    switch (character)
    {
        case Character::tape:
            // Smooth symmetric knee, gentler than tanh: mostly odd harmonics, soft top end.
            return x / std::pow (1.0 + std::pow (std::abs (x), 2.5), 0.4);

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

void DriveBus::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    dcCoeff = std::exp (-2.0 * 3.141592653589793 * dcCutoffHz / fs);
    rampCoeff = 1.0 / (rampSeconds * fs);
    driveGain = targetDriveGain;
    mixGain = targetMixGain;
    reset();
}

void DriveBus::reset() noexcept
{
    for (auto& c : channels)
    {
        c.focusLow.reset();
        c.focusHigh.reset();
        c.tilt.reset();
        c.dcState = c.dcPrev = 0.0;
    }
}

void DriveBus::setSettings (const Settings& s) noexcept
{
    settings = s;
    targetDriveGain = dbToGain (std::clamp (s.driveDb, -12.0, 36.0));
    targetMixGain = s.enabled ? std::clamp (s.mix, 0.0, 1.0) * dbToGain (s.outputDb) : 0.0;

    const auto lo = std::max (s.focusLowHz, 10.0);
    const auto hi = std::max (s.focusHighHz, lo * 1.5);
    focusLowActive = s.focusLowHz > 20.5;
    focusHighActive = s.focusHighHz < 19900.0;
    const auto tilt = dbToGain (std::clamp (s.toneDb, -12.0, 12.0) * 0.5);
    tiltLow = 1.0 / tilt;
    tiltHigh = tilt;

    for (auto& c : channels)
    {
        c.focusLow.setCoefficients (lo, butterworthQ, fs);
        c.focusHigh.setCoefficients (hi, butterworthQ, fs);
        c.tilt.setCoefficients (tiltPivotHz, fs);
    }
}

void DriveBus::prepareInput (float* mid, float* side, int numSamples) noexcept
{
    float* data[2] = { mid, side };
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = data[ch];
        if (d == nullptr)
            continue;

        const bool muted = (ch == 0 && settings.mode == Mode::side) || (ch == 1 && settings.mode == Mode::mid);
        if (muted)
        {
            std::fill (d, d + numSamples, 0.0f);
            continue;
        }

        auto& c = channels[static_cast<size_t> (ch)];
        for (int n = 0; n < numSamples; ++n)
        {
            auto x = static_cast<double> (d[n]);
            if (focusLowActive)
                x = c.focusLow.process (x, Svf::Output::highPass);
            if (focusHighActive)
                x = c.focusHigh.process (x, Svf::Output::lowPass);
            const auto low = c.tilt.processLowPass (x);
            d[n] = static_cast<float> (low * tiltLow + (x - low) * tiltHigh);
        }
    }
}

void DriveBus::saturate (float* mid, float* side, int numSamples) noexcept
{
    if (numSamples <= 0)
        return;

    // Ramp the drive linearly across this block.
    const auto start = driveGain;
    const auto step = std::clamp (targetDriveGain - driveGain, -driveGain * 0.5, driveGain * 0.5);
    driveGain += step;
    const auto inc = (driveGain - start) / numSamples;
    const auto harmonicsOnly = settings.blend == Blend::harmonicsOnly ? 1.0 : 0.0;

    float* data[2] = { mid, side };
    for (auto* d : data)
    {
        if (d == nullptr)
            continue;

        auto g = start;
        for (int n = 0; n < numSamples; ++n, g += inc)
        {
            const auto x = static_cast<double> (d[n]);
            d[n] = static_cast<float> (shape (g * x, settings.character) / g - harmonicsOnly * x);
        }
    }
}

void DriveBus::finishOutput (float* mid, float* side, int numSamples) noexcept
{
    float* data[2] = { mid, side };
    const auto startMix = mixGain;

    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = data[ch];
        if (d == nullptr)
            continue;

        auto& c = channels[static_cast<size_t> (ch)];
        auto m = startMix;
        for (int n = 0; n < numSamples; ++n)
        {
            const auto x = static_cast<double> (d[n]);
            const auto y = x - c.dcPrev + dcCoeff * c.dcState;
            c.dcPrev = x;
            c.dcState = y;

            if (m != targetMixGain)
                m = targetMixGain > m ? std::min (m + rampCoeff, targetMixGain) : std::max (m - rampCoeff, targetMixGain);

            d[n] = static_cast<float> (y * m);
        }
        mixGain = m;
    }
}

} // namespace sh::dsp
