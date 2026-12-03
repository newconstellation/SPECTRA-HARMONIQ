#pragma once

#include "AnalogSaturator.h"
#include "Svf.h"

#include <array>

namespace sh::dsp
{

/** The parallel drive / saturation bus, for a Mid/Side pair.

    The bus input is either the full signal (narrowed by a Focus band-pass)
    or the sum of the bands' drive sends. It goes through a Tone tilt, then a
    saturator, and is mixed back under the main signal.

    Processing is split in three stages so the host code can oversample the
    non-linear part only:
      1. prepareInput()  at the base rate: source focus, tilt, Stereo/Mid/Side
      2. saturate()      at the oversampled rate (the only non-linear stage)
      3. finishOutput()  at the base rate: DC blocking and the Mix amount

    The saturator is an AnalogSaturator per channel (tape, tube or iron, with
    their level- and frequency-dependent behaviour). Tape also gets its head
    bump, a low-frequency lift that grows with the drive, in stage 3.

    Blend "Harmonics only" subtracts the clean bus inside saturate(), so only
    what the saturator adds is mixed in, without any level change from the
    clean part.

    Real-time safe: no allocation.
*/
class DriveBus
{
public:
    enum class Source { fullRange = 0, bandSends };
    enum class Character { tape = 0, tube, iron };
    enum class Mode { stereo = 0, mid, side };
    enum class Blend { parallel = 0, harmonicsOnly };

    struct Settings
    {
        bool enabled = false;
        Source source = Source::fullRange;
        Character character = Character::tape;
        Mode mode = Mode::stereo;
        Blend blend = Blend::parallel;
        double driveDb = 6.0;
        double toneDb = 0.0;          // tilt: + brightens what gets driven, - darkens
        double focusLowHz = 20.0;
        double focusHighHz = 20000.0;
        double mix = 0.25;            // 0..1
        double outputDb = 0.0;
    };

    void prepare (double sampleRate) noexcept;

    /** The rate saturate() runs at, as a multiple of the base rate. Call when
        the oversampling changes; it resets the saturators' state. */
    void setOversamplingFactor (int factor) noexcept;
    void reset() noexcept;
    void setSettings (const Settings& s) noexcept;
    bool isActive() const noexcept { return settings.enabled || mixGain > 0.0; }
    Source getSource() const noexcept { return settings.source; }

    /** Stage 1, base rate. In place on the bus buffers. side may be null. */
    void prepareInput (float* mid, float* side, int numSamples) noexcept;

    /** Stage 2, any rate. In place. */
    void saturate (float* mid, float* side, int numSamples) noexcept;

    /** Stage 3, base rate. In place: scales by Mix and output, removes DC. */
    void finishOutput (float* mid, float* side, int numSamples) noexcept;

    /** The waveshaper on its own, for tests and the UI curve display. */
    static double shape (double x, Character character) noexcept;

private:
    struct Channel
    {
        Svf focusLow, focusHigh;
        OnePole tilt;
        Svf headBump;
        AnalogSaturator saturator;
        AnalogSaturator::HalfSampleDelay clean;   // "Harmonics only" subtracts the clean bus, in step with the saturator
        AnalogSaturator::LatencyPad pad;          // whole base-rate samples of latency, to line up with the main path
        double dcState = 0.0, dcPrev = 0.0;
    };

    Settings settings;
    double fs = 48000.0;
    double driveGain = 1.0, targetDriveGain = 1.0;
    double mixGain = 0.0, targetMixGain = 0.0;
    double tiltLow = 1.0, tiltHigh = 1.0;
    double headBump = 0.0, targetHeadBump = 0.0;
    double dcCoeff = 0.0, rampCoeff = 0.0;
    bool focusLowActive = false, focusHighActive = false;  // off at the range ends, so full range is truly flat
    double focusLowCoeffHz = -1.0, focusHighCoeffHz = -1.0;  // what the focus filters were last set to
    std::array<Channel, 2> channels;
};

} // namespace sh::dsp
