#include "ColorStages.h"

#include <algorithm>
#include <cmath>

namespace sh::dsp
{

namespace
{
    constexpr double rampSeconds = 0.02;
    constexpr double tiltPivotHz = 650.0;

    double dbToGain (double db) noexcept { return std::pow (10.0, db / 20.0); }

    double rampTowards (double value, double target, double step) noexcept
    {
        return target > value ? std::min (value + step, target) : std::max (value - step, target);
    }
}

// ---------------------------------------------------------------------------

void InputTransformer::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    rampStep = 1.0 / (rampSeconds * fs);
    mix = { targetMix, targetMix };
    reset();
}

void InputTransformer::reset() noexcept
{
    for (auto& s : splitters)
        s.reset();
}

void InputTransformer::setSettings (const Settings& s) noexcept
{
    settings = s;
    drive = dbToGain (std::clamp (s.driveDb, -48.0, 36.0));
    targetMix = s.enabled ? 1.0 : 0.0;
    for (auto& f : splitters)
        f.setCoefficients (std::clamp (s.freqHz, 20.0, 1000.0), fs);
}

void InputTransformer::process (int channel, float* data, int numSamples) noexcept
{
    if (channel < 0 || channel > 1)
        return;

    auto& m = mix[static_cast<size_t> (channel)];
    auto& split = splitters[static_cast<size_t> (channel)];
    if (m == 0.0 && targetMix == 0.0)
    {
        split.reset();
        return;
    }

    for (int n = 0; n < numSamples; ++n)
    {
        m = rampTowards (m, targetMix, rampStep);
        const auto x = static_cast<double> (data[n]);
        const auto low = split.processLowPass (x);
        const auto driven = DriveBus::shape (drive * low, DriveBus::Character::iron) / drive;
        data[n] = static_cast<float> (x + m * (driven - low));
    }
}

// ---------------------------------------------------------------------------

void TiltDrive::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    rampStep = 1.0 / (rampSeconds * fs);
    const auto start = settings.enabled ? std::clamp (settings.mix, 0.0, 1.0) : 0.0;
    mix = { start, start };
    for (auto& s : saturators)
    {
        s.setSelfErasure (false);
        s.prepare (fs);
    }
    reset();
}

void TiltDrive::setOversamplingFactor (int factor) noexcept
{
    for (auto& s : saturators)
        s.prepare (fs * std::max (factor, 1));
    for (auto& p : pads)
        p.setOversamplingFactor (factor);
}

void TiltDrive::reset() noexcept
{
    for (auto& s : saturators)
        s.reset();
    for (auto& p : pads)
        p.reset();
    for (auto& f : pre)
        f.reset();
    for (auto& f : post)
        f.reset();
}

void TiltDrive::setSettings (const Settings& s) noexcept
{
    settings = s;
    drive = dbToGain (std::clamp (s.driveDb, -48.0, 36.0));

    const auto t = std::clamp (s.tiltDb, -12.0, 12.0);
    lowGain = dbToGain (-t * 0.5);
    highGain = dbToGain (t * 0.5);

    // Pre: H = low*LP + high*HP at the pivot. Post: its exact inverse,
    // HP'/high + LP'/low with the integrator gain scaled by low/high.
    g = OnePole::gFor (tiltPivotHz, fs);
    for (auto& f : pre)
        f.setG (g);
    for (auto& f : post)
        f.setG (g * lowGain / highGain);
}

void TiltDrive::preTilt (int channel, float* data, int numSamples) noexcept
{
    auto& f = pre[static_cast<size_t> (channel & 1)];
    for (int n = 0; n < numSamples; ++n)
    {
        const auto x = static_cast<double> (data[n]);
        const auto lp = f.processLowPass (x);
        data[n] = static_cast<float> (lowGain * lp + highGain * (x - lp));
    }
}

void TiltDrive::saturate (int channel, float* data, int numSamples) noexcept
{
    auto& sat = saturators[static_cast<size_t> (channel & 1)];
    auto& pad = pads[static_cast<size_t> (channel & 1)];
    const auto character = static_cast<AnalogSaturator::Character> (settings.character);
    for (int n = 0; n < numSamples; ++n)
        data[n] = static_cast<float> (pad.process (sat.process (drive * data[n], character) / drive));
}

void TiltDrive::postTilt (int channel, float* data, const float* dry, int numSamples) noexcept
{
    auto& f = post[static_cast<size_t> (channel & 1)];
    const auto target = settings.enabled ? std::clamp (settings.mix, 0.0, 1.0) : 0.0;
    auto& m = mix[static_cast<size_t> (channel & 1)];

    for (int n = 0; n < numSamples; ++n)
    {
        m = rampTowards (m, target, rampStep);
        const auto x = static_cast<double> (data[n]);
        const auto lp = f.processLowPass (x);
        const auto wet = lp / lowGain + (x - lp) / highGain;
        data[n] = static_cast<float> (m * wet + (1.0 - m) * dry[n]);
    }
}

} // namespace sh::dsp
