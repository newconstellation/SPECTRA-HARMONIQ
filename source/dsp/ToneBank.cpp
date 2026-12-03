#include "ToneBank.h"

#include <algorithm>
#include <cmath>

namespace sh::dsp
{

namespace
{
    constexpr double shelfQ = 0.7071067811865476;
    constexpr double smoothingTimeSeconds = 0.02;
    constexpr double snapEpsilon = 1.0e-6;

    double dbToGain (double db) noexcept { return std::pow (10.0, db / 20.0); }
}

double ToneBank::bandwidthToQ (double octaves) noexcept
{
    const auto bw = std::clamp (octaves, 0.05, 8.0);
    const auto p = std::exp2 (bw);
    return std::sqrt (p) / (p - 1.0);
}

Svf::Output ToneBank::designCore (Shape shape, double freqHz, double q, double linearGain,
                                 double sampleRate, Svf& core) noexcept
{
    const auto f = std::max (freqHz, 1.0);
    switch (shape)
    {
        case Shape::lowShelf:
            core.setCoefficients (f, shelfQ, sampleRate);
            return Svf::Output::lowPass;
        case Shape::bell:
            core.setFromBiquad (matched::core (matched::Core::bandPass, f, q, linearGain, sampleRate));
            return Svf::Output::mixed;
        case Shape::highShelf:
            core.setFromBiquad (matched::core (matched::Core::highPass, f, shelfQ, linearGain, sampleRate));
            return Svf::Output::mixed;
    }
    return Svf::Output::mixed;
}

void ToneBank::prepare (double sampleRate, int numBands) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    numActiveBands = std::clamp (numBands, 0, maxBands);
    smoothingCoeff = 1.0 - std::exp (-static_cast<double> (subBlockSize) / (smoothingTimeSeconds * fs));
    needsInit = true;
    for (auto& band : bands)
        band.coeffLogFreq = band.coeffQ = band.coeffGain = std::numeric_limits<double>::quiet_NaN();  // the sample rate may have changed
    reset();
}

void ToneBank::reset() noexcept
{
    for (auto& band : bands)
        band.filter.reset();
}

void ToneBank::setBand (int index, const BandSettings& s) noexcept
{
    if (index < 0 || index >= numActiveBands)
        return;

    auto& band = bands[static_cast<size_t> (index)];
    band.shape = s.shape;

    switch (s.shape)
    {
        case Shape::bell:
            band.output = Svf::Output::mixed;
            band.q = bandwidthToQ (s.bandwidthOctaves);
            break;
        case Shape::lowShelf:
            band.output = Svf::Output::lowPass;
            band.q = shelfQ;
            break;
        case Shape::highShelf:
            band.output = Svf::Output::mixed;
            band.q = shelfQ;
            break;
    }

    // Called every block for every band: only redo the maths when a value moved.
    if (s.freqHz != band.lastFreqHz)
    {
        band.lastFreqHz = s.freqHz;
        band.targetLogFreq = std::log (std::max (s.freqHz, 1.0));
    }
    if (s.gainDb != band.lastGainDb || s.enabled != band.lastEnabled)
    {
        band.lastGainDb = s.gainDb;
        band.lastEnabled = s.enabled;
        band.targetGain = s.enabled ? dbToGain (s.gainDb) : 1.0;
    }

    if (needsInit)
    {
        band.currentLogFreq = band.targetLogFreq;
        band.currentGain = band.targetGain;
        updateCoefficients (band);
    }
}

void ToneBank::setSendLevel (int index, double level) noexcept
{
    if (index < 0 || index >= numActiveBands)
        return;
    auto& band = bands[static_cast<size_t> (index)];
    band.targetSend = std::clamp (level, 0.0, 1.0);
    if (needsInit)
        band.currentSend = band.targetSend;
}

void ToneBank::snapToTargets() noexcept
{
    for (int i = 0; i < numActiveBands; ++i)
    {
        auto& band = bands[static_cast<size_t> (i)];
        band.currentLogFreq = band.targetLogFreq;
        band.currentGain = band.targetGain;
        band.currentSend = band.targetSend;
        updateCoefficients (band);
    }
}

void ToneBank::updateCoefficients (Band& band) noexcept
{
    // Most of the time a band is still: same shape, frequency, Q (and gain,
    // for the matched cores) as last time gives the same coefficients.
    const bool matchedCore = band.shape != Shape::lowShelf;
    const auto designGain = matchedCore ? band.currentGain : 0.0;
    if (band.currentLogFreq != band.coeffLogFreq || band.q != band.coeffQ
        || band.shape != band.coeffShape || designGain != band.coeffGain)
    {
        designCore (band.shape, std::exp (band.currentLogFreq), band.q, band.currentGain, fs, band.filter);
        band.coeffLogFreq = band.currentLogFreq;
        band.coeffQ = band.q;
        band.coeffShape = band.shape;
        band.coeffGain = designGain;
    }
    band.boost = std::max (band.currentGain - 1.0, 0.0);
    band.cut   = std::max (1.0 / band.currentGain - 1.0, 0.0);
}

void ToneBank::advanceSmoothing() noexcept
{
    for (int i = 0; i < numActiveBands; ++i)
    {
        auto& band = bands[static_cast<size_t> (i)];

        const auto df = band.targetLogFreq - band.currentLogFreq;
        const auto dg = band.targetGain - band.currentGain;

        if (std::abs (df) < snapEpsilon && std::abs (dg) < snapEpsilon)
        {
            if (df != 0.0 || dg != 0.0)
            {
                band.currentLogFreq = band.targetLogFreq;
                band.currentGain = band.targetGain;
            }
        }
        else
        {
            band.currentLogFreq += df * smoothingCoeff;
            band.currentGain += dg * smoothingCoeff;
        }

        band.currentSend += (band.targetSend - band.currentSend) * smoothingCoeff;
        if (std::abs (band.targetSend - band.currentSend) < snapEpsilon)
            band.currentSend = band.targetSend;

        // Shape and Q changes also land here, so always refresh.
        updateCoefficients (band);
    }
}

void ToneBank::process (float* samples, int numSamples, float* send) noexcept
{
    needsInit = false;

    for (int start = 0; start < numSamples; start += subBlockSize)
    {
        advanceSmoothing();
        const auto end = std::min (start + subBlockSize, numSamples);

        for (int n = start; n < end; ++n)
        {
            const auto x = static_cast<double> (samples[n]);

            // Solve the delay-free cut loop: y = x - sum(c_i * (G_i * y + S_i))
            double num = x, den = 1.0;
            std::array<Svf::Linear, maxBands> forms;

            for (int i = 0; i < numActiveBands; ++i)
            {
                const auto& band = bands[static_cast<size_t> (i)];
                forms[static_cast<size_t> (i)] = band.filter.linearForm (band.output);
                num -= band.cut * forms[static_cast<size_t> (i)].offset;
                den += band.cut * forms[static_cast<size_t> (i)].gain;
            }

            const auto y = num / den;
            auto z = y;
            double sendSum = 0.0;

            for (int i = 0; i < numActiveBands; ++i)
            {
                auto& band = bands[static_cast<size_t> (i)];
                const auto& f = forms[static_cast<size_t> (i)];
                const auto core = f.gain * y + f.offset;
                z += band.boost * core;
                sendSum += band.currentSend * core;
                band.filter.tick (y);
            }

            samples[n] = static_cast<float> (z);
            if (send != nullptr)
                send[n] += static_cast<float> (sendSum);
        }
    }
}

} // namespace sh::dsp
