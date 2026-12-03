#pragma once

#include "DriveBus.h"
#include "Svf.h"

#include <array>

namespace sh::dsp
{

/** Input transformer: low-frequency saturation, per channel (L/R).

    Only the content below Freq is driven, the way a transformer core
    saturates on low-end flux; the rest passes clean. The saturated lows
    replace the clean lows, so at low levels it is transparent.
    Runs at the base rate: its harmonics stay low in frequency.
*/
class InputTransformer
{
public:
    struct Settings
    {
        bool enabled = false;
        double driveDb = 6.0;
        double freqHz = 120.0;
    };

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    void setSettings (const Settings& s) noexcept;
    void process (int channel, float* data, int numSamples) noexcept;

private:
    Settings settings;
    double fs = 48000.0;
    double drive = 1.0, targetMix = 0.0, rampStep = 0.0;
    std::array<double, 2> mix { 0.0, 0.0 };
    std::array<OnePole, 2> splitters;
};

/** Tilt drive: tilt EQ -> saturator -> exact inverse tilt.

    Tilting before the saturator decides which end of the spectrum drives
    harder, so the harmonics lean toward the lows or the highs. The inverse
    tilt afterwards puts the tonal balance back, leaving the harmonic colour.
    The pre and post filters are exact inverses (same bilinear mapping), so
    with the drive at its minimum the stage is transparent.

    The saturator is the same AnalogSaturator as the drive bus, without tape's
    frequency-dependent layers (head bump, self-erasure): here the tilt alone
    decides which end of the spectrum is driven, and the balance stays put.

    Like DriveBus, split into stages so the saturator alone can be oversampled.
*/
class TiltDrive
{
public:
    struct Settings
    {
        bool enabled = false;
        double driveDb = 6.0;
        double tiltDb = 0.0;          // + leans the drive toward the highs
        DriveBus::Character character = DriveBus::Character::tape;
        double mix = 1.0;             // 0..1
    };

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    void setSettings (const Settings& s) noexcept;
    bool isActive() const noexcept { return settings.enabled || mix[0] > 0.0 || mix[1] > 0.0; }

    /** The rate saturate() runs at, as a multiple of the base rate. */
    void setOversamplingFactor (int factor) noexcept;

    /** Stage 1 (base rate): tilt. Stage 2 (any rate): saturate.
        Stage 3 (base rate): inverse tilt and blend with `dry`. */
    void preTilt (int channel, float* data, int numSamples) noexcept;
    void saturate (int channel, float* data, int numSamples) noexcept;
    void postTilt (int channel, float* data, const float* dry, int numSamples) noexcept;

private:
    Settings settings;
    double fs = 48000.0;
    double g = 0.0, lowGain = 1.0, highGain = 1.0;
    double drive = 1.0;
    double rampStep = 0.0;
    std::array<double, 2> mix { 0.0, 0.0 };
    std::array<OnePole, 2> pre, post;
    std::array<AnalogSaturator, 2> saturators;
    std::array<AnalogSaturator::LatencyPad, 2> pads;   // whole base-rate samples of latency, like the dry side
};

} // namespace sh::dsp
