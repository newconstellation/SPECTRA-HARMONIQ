#pragma once

#include "Svf.h"

#include <limits>

namespace sh::dsp
{

/** Series low cut or high cut with a 6/12/18/24 dB/oct Butterworth slope. */
class CutFilter
{
public:
    enum class Type { lowCut, highCut };
    enum class Slope { db6 = 0, db12, db18, db24 };

    void prepare (double sampleRate, Type type) noexcept;
    void reset() noexcept;

    /** Call once per block. Frequency is ramped internally. */
    void setParameters (bool enabled, double freqHz, Slope slope) noexcept;

    void process (float* samples, int numSamples) noexcept;

    /** Magnitude of the filter as it runs at this sample rate (for display). */
    static double magnitude (Type type, Slope slope, double freqHz, double sampleRate, double atHz) noexcept;

private:
    void updateCoefficients() noexcept;
    double processSample (double x) noexcept;

    Type type = Type::lowCut;
    Slope slope = Slope::db12;
    double fs = 48000.0;
    double targetLogFreq = 0.0, currentLogFreq = 0.0;
    double smoothingCoeff = 0.0;
    bool enabled = false, wasEnabled = false, needsInit = true;
    double mix = 0.0;  // 0 = filter out of circuit, 1 = in; ramps to avoid clicks
    double mixStep = 0.0;

    // What the coefficients were last computed from, so a still filter skips
    // the exp() and tan() (NaN = not yet computed).
    double coeffLogFreq = std::numeric_limits<double>::quiet_NaN();
    Slope coeffSlope = Slope::db12;
    double lastFreqHz = std::numeric_limits<double>::quiet_NaN();

    Svf svf1, svf2;
    OnePole onePole;
};

} // namespace sh::dsp
