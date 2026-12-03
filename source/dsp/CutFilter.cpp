#include "CutFilter.h"

#include <algorithm>
#include <cmath>

namespace sh::dsp
{

namespace
{
    constexpr double smoothingTimeSeconds = 0.02;
    constexpr int subBlockSize = 16;
}

double CutFilter::magnitude (Type type, Slope slope, double freqHz, double sampleRate, double atHz) noexcept
{
    CutFilter f;
    f.prepare (sampleRate, type);
    f.setParameters (true, freqHz, slope);   // sets the coefficients (first call)

    const auto svfOut = type == Type::lowCut ? Svf::Output::highPass : Svf::Output::lowPass;
    auto firstOrder = [&]
    {
        const auto lp = f.onePole.lowPassResponse (atHz, sampleRate);
        return std::abs (type == Type::lowCut ? 1.0 - lp : lp);
    };
    switch (slope)
    {
        case Slope::db6:  return firstOrder();
        case Slope::db12: return std::abs (f.svf1.response (svfOut, atHz, sampleRate));
        case Slope::db18: return firstOrder() * std::abs (f.svf1.response (svfOut, atHz, sampleRate));
        case Slope::db24: return std::abs (f.svf1.response (svfOut, atHz, sampleRate) * f.svf2.response (svfOut, atHz, sampleRate));
    }
    return 1.0;
}

void CutFilter::prepare (double sampleRate, Type t) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    type = t;
    smoothingCoeff = 1.0 - std::exp (-static_cast<double> (subBlockSize) / (smoothingTimeSeconds * fs));
    mixStep = 1.0 / (smoothingTimeSeconds * fs);
    coeffLogFreq = std::numeric_limits<double>::quiet_NaN();  // the sample rate may have changed
    needsInit = true;
    reset();
}

void CutFilter::reset() noexcept
{
    svf1.reset();
    svf2.reset();
    onePole.reset();
}

void CutFilter::setParameters (bool shouldBeEnabled, double freqHz, Slope newSlope) noexcept
{
    enabled = shouldBeEnabled;
    slope = newSlope;
    if (freqHz != lastFreqHz)
    {
        lastFreqHz = freqHz;
        targetLogFreq = std::log (std::max (freqHz, 1.0));
    }

    if (needsInit)
    {
        currentLogFreq = targetLogFreq;
        mix = enabled ? 1.0 : 0.0;
        updateCoefficients();
    }
}

void CutFilter::updateCoefficients() noexcept
{
    // Same frequency and slope as last time gives the same coefficients.
    if (currentLogFreq == coeffLogFreq && slope == coeffSlope)
        return;
    coeffLogFreq = currentLogFreq;
    coeffSlope = slope;

    const auto f = std::exp (currentLogFreq);

    switch (slope)
    {
        case Slope::db6:
            onePole.setCoefficients (f, fs);
            break;
        case Slope::db12:
            svf1.setCoefficients (f, 0.7071067811865476, fs);
            break;
        case Slope::db18:
            onePole.setCoefficients (f, fs);
            svf1.setCoefficients (f, 1.0, fs);
            break;
        case Slope::db24:
            svf1.setCoefficients (f, 0.5411961001461970, fs);
            svf2.setCoefficients (f, 1.3065629648763766, fs);
            break;
    }
}

double CutFilter::processSample (double x) noexcept
{
    const auto svfOut = type == Type::lowCut ? Svf::Output::highPass : Svf::Output::lowPass;

    auto firstOrder = [this] (double in)
    {
        const auto lp = onePole.processLowPass (in);
        return type == Type::lowCut ? in - lp : lp;
    };

    switch (slope)
    {
        case Slope::db6:  return firstOrder (x);
        case Slope::db12: return svf1.process (x, svfOut);
        case Slope::db18: return svf1.process (firstOrder (x), svfOut);
        case Slope::db24: return svf2.process (svf1.process (x, svfOut), svfOut);
    }
    return x;
}

void CutFilter::process (float* samples, int numSamples) noexcept
{
    needsInit = false;
    const auto targetMix = enabled ? 1.0 : 0.0;

    // Fully out of circuit: keep the filter idle and pass audio untouched.
    if (mix == 0.0 && targetMix == 0.0)
    {
        if (wasEnabled)
            reset();
        wasEnabled = false;
        return;
    }
    wasEnabled = true;

    for (int start = 0; start < numSamples; start += subBlockSize)
    {
        currentLogFreq += (targetLogFreq - currentLogFreq) * smoothingCoeff;
        updateCoefficients();

        const auto end = std::min (start + subBlockSize, numSamples);
        for (int n = start; n < end; ++n)
        {
            const auto x = static_cast<double> (samples[n]);
            const auto y = processSample (x);

            if (mix != targetMix)
                mix = targetMix > mix ? std::min (mix + mixStep, 1.0) : std::max (mix - mixStep, 0.0);

            samples[n] = static_cast<float> (mix * y + (1.0 - mix) * x);
        }
    }
}

} // namespace sh::dsp
