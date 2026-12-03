#pragma once

#include "Svf.h"

#include <array>
#include <atomic>
#include <limits>

namespace sh::dsp
{

/** One dynamic EQ band working on a Mid/Side pair.

    The band is a series bell or shelf:  y = x + (G - 1) * B(x),  where B is the
    unity-peak core (band-pass, low-pass or high-pass). Because G only scales
    the core's output, the gain can move every sample without recomputing
    filter coefficients.

    G = static gain + dynamic gain. The dynamic part follows a detector that
    listens to the same frequency region (a band-filtered sidechain). Above the
    threshold, the dynamic gain moves toward Range: a negative Range cuts the
    band when it gets loud (compressing it), a positive Range lifts it
    (expanding it upward). Ratio sets how quickly it gets there.

    Stereo mode links Mid and Side to one detector so the image doesn't shift.
    Mid or Side mode works on that channel only. Split mode runs Mid and Side
    independently, each with its own frequency and static gain.

    Real-time safe: no allocation.
*/
class DynamicBand
{
public:
    enum class Shape { bell = 0, lowShelf, highShelf };
    enum class Mode { stereo = 0, mid, side, split };
    enum class Detect { self = 0, opposite };

    struct Settings
    {
        bool enabled = false;
        Shape shape = Shape::bell;
        Mode mode = Mode::stereo;
        Detect detect = Detect::self;
        double freqHz = 1000.0, sideFreqHz = 1000.0;
        double gainDb = 0.0, sideGainDb = 0.0;   // static gain
        double bandwidthOctaves = 1.0;
        double thresholdDb = -24.0;
        double sideThresholdDb = -24.0;   // used by the Side half in split mode
        double ratio = 2.0;
        double attackMs = 10.0, releaseMs = 120.0;
        double rangeDb = -6.0;
    };

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    void setSettings (const Settings& s) noexcept;

    /** Drive bus send level (0..1) of this band's frequency region. */
    void setSendLevel (double level) noexcept { sendLevel = level; }

    /** Processes Mid and Side in place. side may be null (mono). If the send
        buffers are not null, the band's core output times the send level is
        added into them, on the channels the band works on. */
    void process (float* mid, float* side, int numSamples,
                  float* sendMid = nullptr, float* sendSide = nullptr) noexcept;

    /** Latest dynamic gain change in dB for Mid and Side, for metering. */
    float getDynamicGainDb (int channel) const noexcept { return meter[static_cast<size_t> (channel & 1)].load (std::memory_order_relaxed); }

private:
    struct Channel
    {
        Svf filter, detectorFilter;
        double envelope = 0.0;  // linear peak
        double currentLogFreq = 0.0;
        double staticGain = 1.0;  // linear, smoothed
        double lastDynamicDb = 0.0;

        // Targets, worked out once per block in setSettings().
        double targetLogFreq = 0.0, targetGain = 1.0;

        // What the filter coefficients were last computed from (NaN = not yet).
        double coeffLogFreq = std::numeric_limits<double>::quiet_NaN();
        double coeffQ = std::numeric_limits<double>::quiet_NaN();
    };

    void updateFilters() noexcept;
    double detectorLevel (Channel& c, double input) noexcept;
    double computeDynamicDb (double levelDb, double thresholdDb) const noexcept;
    double dynamicDb (const Channel& c, double thresholdDb, double thresholdLinear) const noexcept;
    void followEnvelope (Channel& c, double level) const noexcept;
    static double envelopeDb (const Channel& c) noexcept;
    Svf::Output coreOutput() const noexcept;

    Settings settings;
    double fs = 48000.0;
    double q = 1.0;                                     // of the band's core, from the settings
    double thresholdLinear = 0.0, sideThresholdLinear = 0.0;
    double attackCoeff = 0.0, releaseCoeff = 0.0;
    double paramSmoothing = 0.0;
    double enableMix = 0.0, enableStep = 0.0;
    double sendLevel = 0.0;
    std::array<Channel, 2> channels;
    std::array<std::atomic<float>, 2> meter { 0.0f, 0.0f };
    bool needsInit = true;
};

} // namespace sh::dsp
