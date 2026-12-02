#include "DynamicBand.h"

#include "ToneBank.h"

#include <algorithm>
#include <cmath>

namespace sh::dsp
{

namespace
{
    constexpr int subBlockSize = 16;
    constexpr double smoothingSeconds = 0.02;
    constexpr double shelfQ = 0.7071067811865476;
    constexpr double floorDb = -120.0;
    constexpr double dbToNeper = 0.11512925464970229;  // ln(10) / 20

    double msToCoeff (double ms, double fs) noexcept
    {
        return std::exp (-1.0 / (std::max (ms, 0.01) * 0.001 * fs));
    }
}

void DynamicBand::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    paramSmoothing = 1.0 - std::exp (-static_cast<double> (subBlockSize) / (smoothingSeconds * fs));
    enableStep = 1.0 / (smoothingSeconds * fs);
    needsInit = true;
    reset();
}

void DynamicBand::reset() noexcept
{
    for (auto& c : channels)
    {
        c.filter.reset();
        c.detectorFilter.reset();
        c.envelope = 0.0;
        c.lastDynamicDb = 0.0;
    }
    for (auto& m : meter)
        m.store (0.0f, std::memory_order_relaxed);
}

void DynamicBand::setSettings (const Settings& s) noexcept
{
    settings = s;
    attackCoeff = msToCoeff (s.attackMs, fs);
    releaseCoeff = msToCoeff (s.releaseMs, fs);

    if (needsInit)
    {
        enableMix = s.enabled ? 1.0 : 0.0;
        const auto saved = paramSmoothing;
        paramSmoothing = 1.0;  // jump straight to the targets
        updateFilters();
        paramSmoothing = saved;
    }
}

Svf::Output DynamicBand::coreOutput() const noexcept
{
    switch (settings.shape)
    {
        case Shape::lowShelf:  return Svf::Output::lowPass;
        case Shape::highShelf: return Svf::Output::highPass;
        case Shape::bell:      break;
    }
    return Svf::Output::bandPassUnityPeak;
}

void DynamicBand::updateFilters() noexcept
{
    const auto q = settings.shape == Shape::bell ? ToneBank::bandwidthToQ (settings.bandwidthOctaves) : shelfQ;

    for (int ch = 0; ch < 2; ++ch)
    {
        auto& c = channels[static_cast<size_t> (ch)];
        const bool sideSettings = ch == 1 && settings.mode == Mode::split;

        // Channel the band doesn't work on: hold it at 0 dB.
        const bool active = ! ((ch == 0 && settings.mode == Mode::side) || (ch == 1 && settings.mode == Mode::mid));
        const auto targetGainDb = active ? (sideSettings ? settings.sideGainDb : settings.gainDb) : 0.0;
        const auto targetLogFreq = std::log (std::max (sideSettings ? settings.sideFreqHz : settings.freqHz, 1.0));

        c.currentLogFreq += (targetLogFreq - c.currentLogFreq) * paramSmoothing;
        c.staticGain += (std::exp (targetGainDb * dbToNeper) - c.staticGain) * paramSmoothing;

        const auto f = std::exp (c.currentLogFreq);
        c.filter.setCoefficients (f, q, fs);
        c.detectorFilter.setCoefficients (f, q, fs);
    }
}

double DynamicBand::detectorLevel (Channel& c, double input) noexcept
{
    return std::abs (c.detectorFilter.process (input, coreOutput()));
}

void DynamicBand::followEnvelope (Channel& c, double level) const noexcept
{
    // Peak follower in the linear domain, so zero crossings don't drag it down.
    const auto coeff = level > c.envelope ? attackCoeff : releaseCoeff;
    c.envelope = level + (c.envelope - level) * coeff;
}

double DynamicBand::envelopeDb (const Channel& c) noexcept
{
    return c.envelope > 1.0e-6 ? 20.0 * std::log10 (c.envelope) : floorDb;
}

double DynamicBand::computeDynamicDb (double levelDb, double thresholdDb) const noexcept
{
    const auto over = levelDb - thresholdDb;
    if (over <= 0.0)
        return 0.0;

    const auto amount = over * (1.0 - 1.0 / std::max (settings.ratio, 1.0));
    const auto limit = std::abs (settings.rangeDb);
    return std::copysign (std::min (amount, limit), settings.rangeDb);
}

void DynamicBand::process (float* mid, float* side, int numSamples, float* sendMid, float* sendSide) noexcept
{
    needsInit = false;
    const auto targetMix = settings.enabled ? 1.0 : 0.0;

    if (enableMix == 0.0 && targetMix == 0.0)
    {
        if (channels[0].envelope != 0.0)
            reset();
        return;
    }

    const bool hasSide = side != nullptr;
    const bool linked = settings.mode == Mode::stereo && hasSide;
    const bool opposite = settings.detect == Detect::opposite && hasSide && ! linked;
    const auto output = coreOutput();
    float* data[2] = { mid, side };
    float* sends[2] = { sendMid, sendSide };
    const bool channelActive[2] = { settings.mode != Mode::side, settings.mode != Mode::mid };

    for (int start = 0; start < numSamples; start += subBlockSize)
    {
        updateFilters();
        const auto end = std::min (start + subBlockSize, numSamples);

        for (int n = start; n < end; ++n)
        {
            if (enableMix != targetMix)
                enableMix = targetMix > enableMix ? std::min (enableMix + enableStep, 1.0)
                                                  : std::max (enableMix - enableStep, 0.0);

            const double in[2] = { static_cast<double> (mid[n]), hasSide ? static_cast<double> (side[n]) : 0.0 };

            // Detection, from the input before this band's EQ.
            const auto levelM = detectorLevel (channels[0], opposite ? in[1] : in[0]);
            const auto levelS = hasSide ? detectorLevel (channels[1], opposite ? in[0] : in[1]) : 0.0;

            double dynDb[2];
            if (linked)
            {
                followEnvelope (channels[0], std::max (levelM, levelS));
                dynDb[0] = dynDb[1] = computeDynamicDb (envelopeDb (channels[0]), settings.thresholdDb);
            }
            else
            {
                followEnvelope (channels[0], levelM);
                followEnvelope (channels[1], levelS);
                const auto sideThreshold = settings.mode == Mode::split ? settings.sideThresholdDb : settings.thresholdDb;
                dynDb[0] = settings.mode == Mode::side ? 0.0 : computeDynamicDb (envelopeDb (channels[0]), settings.thresholdDb);
                dynDb[1] = settings.mode == Mode::mid ? 0.0 : computeDynamicDb (envelopeDb (channels[1]), sideThreshold);
            }

            for (int ch = 0; ch < (hasSide ? 2 : 1); ++ch)
            {
                auto& c = channels[static_cast<size_t> (ch)];
                const auto gain = c.staticGain * std::exp (dynDb[ch] * dbToNeper);
                const auto core = c.filter.process (in[ch], output);
                data[ch][n] = static_cast<float> (in[ch] + enableMix * (gain - 1.0) * core);
                if (sends[ch] != nullptr && channelActive[ch])
                    sends[ch][n] += static_cast<float> (enableMix * sendLevel * core);
                c.lastDynamicDb = dynDb[ch];
            }
        }
    }

    meter[0].store (static_cast<float> (channels[0].lastDynamicDb), std::memory_order_relaxed);
    meter[1].store (static_cast<float> (channels[1].lastDynamicDb), std::memory_order_relaxed);
}

} // namespace sh::dsp
