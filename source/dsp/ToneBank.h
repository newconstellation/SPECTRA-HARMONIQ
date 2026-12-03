#pragma once

#include "Svf.h"

#include <array>
#include <complex>
#include <cstddef>
#include <limits>

namespace sh::dsp
{

/** The parallel tone bank for one channel (Mid or Side).

    Bands sum like a passive EQ:
      - boosts feed forward:  H_boost = 1 + sum(k_i * B_i),     k_i = G_i - 1
      - cuts sit in feedback: H_cut   = 1 / (1 + sum(c_i * B_i)), c_i = 1/G_i - 1
      - output = H_cut * H_boost

    where B_i is each band's unity-peak core (band-pass for bells, low-pass for
    low shelves, high-pass for high shelves). The feedback loop is delay-free
    and solved exactly per sample with the SVF linear form.

    Bells and the high shelf use matched ("decramped") digital cores (see
    MatchedDesign.h), so they keep their analog shape up to Nyquist at 44.1
    and 48 kHz. Those cores depend a little on the gain, so they are
    redesigned as the gain moves. The low shelves sit far below Nyquist,
    where the plain TPT design is already the closest match.

    One filter instance per band, always fed the cut-stage output, so a band
    can move smoothly between boost and cut under automation.

    Real-time safe: no allocation after construction. Parameters are set once
    per block with setBand(); the bank ramps to them internally.
*/
class ToneBank
{
public:
    static constexpr int maxBands = 8;

    enum class Shape { bell, lowShelf, highShelf };

    struct BandSettings
    {
        Shape shape = Shape::bell;
        double freqHz = 1000.0;
        double gainDb = 0.0;
        double bandwidthOctaves = 1.0;
        bool enabled = true;
    };

    void prepare (double sampleRate, int numBands) noexcept;
    void reset() noexcept;

    /** Sets a band's target. Call before process() each block. */
    void setBand (int index, const BandSettings& settings) noexcept;

    /** Sets how much of a band's frequency region feeds the drive bus (0..1). */
    void setSendLevel (int index, double level) noexcept;

    /** Processes one channel in place. If send is not null, each band's core
        output times its send level is added into it (for the drive bus). */
    void process (float* samples, int numSamples, float* send = nullptr) noexcept;

    /** Snaps all smoothed values to their targets (for tests and state loads). */
    void snapToTargets() noexcept;

    static double bandwidthToQ (double octaves) noexcept;

    /** Sets up a band's core filter exactly as the bank runs it, and returns
        which output to read. For the curve display. */
    static Svf::Output designCore (Shape shape, double freqHz, double q, double linearGain,
                                   double sampleRate, Svf& core) noexcept;

private:
    struct Band
    {
        Svf filter;
        Svf::Output output = Svf::Output::bandPassUnityPeak;
        Shape shape = Shape::bell;
        double q = 1.0;

        double targetLogFreq = 0.0, currentLogFreq = 0.0;
        double targetGain = 1.0, currentGain = 1.0;  // linear; 1.0 when disabled

        double targetSend = 0.0, currentSend = 0.0;

        double boost = 0.0;  // k
        double cut = 0.0;    // c

        // What the filter's coefficients were last computed from, so a band
        // that isn't moving skips the exp() and tan() (NaN = not yet computed).
        double coeffLogFreq = std::numeric_limits<double>::quiet_NaN();
        double coeffQ = std::numeric_limits<double>::quiet_NaN();
        double coeffGain = std::numeric_limits<double>::quiet_NaN();
        Shape coeffShape = Shape::bell;

        // The last settings given to setBand(), to skip the log() and pow()
        // when they haven't changed (NaN = none yet).
        double lastFreqHz = std::numeric_limits<double>::quiet_NaN();
        double lastGainDb = std::numeric_limits<double>::quiet_NaN();
        bool lastEnabled = false;
    };

    void updateCoefficients (Band& band) noexcept;
    void advanceSmoothing() noexcept;

    static constexpr int subBlockSize = 16;
    std::array<Band, maxBands> bands {};
    int numActiveBands = 0;
    double fs = 48000.0;
    double smoothingCoeff = 0.0;
    bool needsInit = true;
};

} // namespace sh::dsp
