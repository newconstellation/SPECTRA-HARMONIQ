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
    constexpr double headBumpHz = 65.0;
    constexpr double headBumpQ = 1.0;
    constexpr double headBumpMax = 0.26;      // about +2 dB at full bump
    constexpr double headBumpFullDriveDb = 18.0;

    double dbToGain (double db) noexcept { return std::pow (10.0, db / 20.0); }
}

double DriveBus::shape (double x, Character character) noexcept
{
    return AnalogSaturator::shape (x, static_cast<AnalogSaturator::Character> (character));
}

void DriveBus::setOversamplingFactor (int factor) noexcept
{
    for (auto& c : channels)
    {
        c.saturator.prepare (fs * std::max (factor, 1));
        c.clean.reset();
        c.pad.setOversamplingFactor (factor);
    }
}

void DriveBus::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    dcCoeff = std::exp (-2.0 * 3.141592653589793 * dcCutoffHz / fs);
    rampCoeff = 1.0 / (rampSeconds * fs);
    driveGain = targetDriveGain;
    mixGain = targetMixGain;
    headBump = targetHeadBump;
    for (auto& c : channels)
    {
        c.headBump.setCoefficients (headBumpHz, headBumpQ, fs);
        c.tilt.setCoefficients (tiltPivotHz, fs);
        c.saturator.prepare (fs);
    }
    focusLowCoeffHz = focusHighCoeffHz = -1.0;  // recompute at the new rate
    reset();
}

void DriveBus::reset() noexcept
{
    for (auto& c : channels)
    {
        c.focusLow.reset();
        c.focusHigh.reset();
        c.tilt.reset();
        c.headBump.reset();
        c.saturator.reset();
        c.clean.reset();
        c.pad.reset();
        c.dcState = c.dcPrev = 0.0;
    }
}

void DriveBus::setSettings (const Settings& s) noexcept
{
    settings = s;
    targetDriveGain = dbToGain (std::clamp (s.driveDb, -48.0, 36.0));
    targetMixGain = s.enabled ? std::clamp (s.mix, 0.0, 1.0) * dbToGain (s.outputDb) : 0.0;

    targetHeadBump = s.character == Character::tape
        ? headBumpMax * std::clamp (s.driveDb / headBumpFullDriveDb, 0.0, 1.0)
        : 0.0;

    const auto lo = std::max (s.focusLowHz, 10.0);
    const auto hi = std::max (s.focusHighHz, lo * 1.5);
    focusLowActive = s.focusLowHz > 20.5;
    focusHighActive = s.focusHighHz < 19900.0;
    const auto tilt = dbToGain (std::clamp (s.toneDb, -12.0, 12.0) * 0.5);
    tiltLow = 1.0 / tilt;
    tiltHigh = tilt;

    // Called every block: only redo the tan() when a focus frequency moved.
    // (The tilt pivot is fixed and set in prepare().)
    if (lo != focusLowCoeffHz || hi != focusHighCoeffHz)
    {
        focusLowCoeffHz = lo;
        focusHighCoeffHz = hi;
        for (auto& c : channels)
        {
            c.focusLow.setCoefficients (lo, butterworthQ, fs);
            c.focusHigh.setCoefficients (hi, butterworthQ, fs);
        }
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

    const auto character = static_cast<AnalogSaturator::Character> (settings.character);
    float* data[2] = { mid, side };
    for (size_t ch = 0; ch < 2; ++ch)
    {
        auto* d = data[ch];
        if (d == nullptr)
            continue;

        auto& sat = channels[ch].saturator;
        auto& clean = channels[ch].clean;
        auto& pad = channels[ch].pad;
        auto g = start;
        for (int n = 0; n < numSamples; ++n, g += inc)
        {
            const auto x = static_cast<double> (d[n]);
            const auto cleanX = clean.process (x);
            d[n] = static_cast<float> (pad.process (sat.process (g * x, character) / g - harmonicsOnly * cleanX));
        }
    }
}

void DriveBus::finishOutput (float* mid, float* side, int numSamples) noexcept
{
    float* data[2] = { mid, side };
    const auto startMix = mixGain;
    const auto startBump = headBump;

    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = data[ch];
        if (d == nullptr)
            continue;

        auto& c = channels[static_cast<size_t> (ch)];
        auto m = startMix;
        auto bump = startBump;
        for (int n = 0; n < numSamples; ++n)
        {
            if (bump != targetHeadBump)
                bump = targetHeadBump > bump ? std::min (bump + rampCoeff, targetHeadBump) : std::max (bump - rampCoeff, targetHeadBump);

            // Tape head bump: a linear low-frequency lift. In Harmonics Only it
            // shapes the harmonics alone, so small signals stay silent there.
            auto x = static_cast<double> (d[n]);
            const auto bp = c.headBump.process (x, Svf::Output::bandPassUnityPeak);
            x += bump * bp;
            const auto y = x - c.dcPrev + dcCoeff * c.dcState;
            c.dcPrev = x;
            c.dcState = y;

            if (m != targetMixGain)
                m = targetMixGain > m ? std::min (m + rampCoeff, targetMixGain) : std::max (m - rampCoeff, targetMixGain);

            d[n] = static_cast<float> (y * m);
        }
        mixGain = m;
        headBump = bump;
    }
}

} // namespace sh::dsp
