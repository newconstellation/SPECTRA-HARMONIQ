#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>

namespace sh
{

/** Parameter IDs are permanent once released: saved sessions and automation
    refer to them. Add new ones; never rename or reuse. */
namespace ids
{
    inline constexpr auto inputGain  = "in_gain";
    inline constexpr auto outputGain = "out_gain";
    inline constexpr auto width      = "width";
    inline constexpr auto bypass     = "bypass";
    inline constexpr auto oversampling = "os";

    // Parallel drive bus
    inline constexpr auto driveOn        = "drv_on";
    inline constexpr auto driveSource    = "drv_source";
    inline constexpr auto driveAmount    = "drv_drive";
    inline constexpr auto driveCharacter = "drv_char";
    inline constexpr auto driveTone      = "drv_tone";
    inline constexpr auto driveFocusLow  = "drv_lo";
    inline constexpr auto driveFocusHigh = "drv_hi";
    inline constexpr auto driveMix       = "drv_mix";
    inline constexpr auto driveOutput    = "drv_out";
    inline constexpr auto driveMode      = "drv_mode";
    inline constexpr auto driveBlend     = "drv_blend";

    // Input transformer and tilt drive
    inline constexpr auto transformerOn    = "xf_on";
    inline constexpr auto transformerDrive = "xf_drive";
    inline constexpr auto transformerFreq  = "xf_freq";
    inline constexpr auto tiltDriveOn      = "td_on";
    inline constexpr auto tiltDriveAmount  = "td_drive";
    inline constexpr auto tiltDriveTilt    = "td_tilt";
    inline constexpr auto tiltDriveChar    = "td_char";
    inline constexpr auto tiltDriveMix     = "td_mix";

    inline constexpr auto lowCutOn    = "lc_on";
    inline constexpr auto lowCutFreq  = "lc_freq";
    inline constexpr auto lowCutSlope = "lc_slope";
    inline constexpr auto highCutOn    = "hc_on";
    inline constexpr auto highCutFreq  = "hc_freq";
    inline constexpr auto highCutSlope = "hc_slope";

    // Per-band suffixes, joined to a band prefix as "<prefix>_<suffix>"
    inline constexpr auto on        = "on";
    inline constexpr auto shape     = "shape";
    inline constexpr auto freq      = "freq";
    inline constexpr auto gain      = "gain";
    inline constexpr auto bandwidth = "bw";
    inline constexpr auto mode      = "mode";
    inline constexpr auto sideFreq  = "sfreq";
    inline constexpr auto sideGain  = "sgain";
    inline constexpr auto driveSend = "drive";   // send into the drive bus

    // Dynamic band suffixes (prefixes "dyn1", "dyn2"). They have no drive send.
    inline constexpr auto threshold = "thresh";
    inline constexpr auto sideThreshold = "sthresh";   // Side half in M/S split
    inline constexpr auto ratio     = "ratio";
    inline constexpr auto attack    = "attack";
    inline constexpr auto release   = "release";
    inline constexpr auto range     = "range";
    inline constexpr auto detect    = "detect";
}

/** Which part of the stereo image a band works on. */
enum class BandMode { stereo = 0, mid, side, split };

/** Fixed shape, or a Shelf/Bell switch for the low bands. */
enum class BandShapeChoice { bellOnly, lowShelfOrBell, highShelfOnly };

struct BandDefinition
{
    const char* prefix;
    const char* name;
    BandShapeChoice shapeChoice;
    float minFreq, maxFreq, defaultFreq;
    float minGain, maxGain;
    float minBw, maxBw, defaultBw;
};

inline constexpr std::array<BandDefinition, 6> toneBands {{
    { "sub",  "Sub",      BandShapeChoice::lowShelfOrBell,   20.0f,   120.0f,    40.0f, -12.0f, 12.0f, 0.3f, 3.0f, 1.0f },
    { "low",  "Low",      BandShapeChoice::lowShelfOrBell,   40.0f,   400.0f,   100.0f, -12.0f, 12.0f, 0.3f, 3.0f, 1.0f },
    { "lmid", "Low Mid",  BandShapeChoice::bellOnly,        150.0f,  2000.0f,   400.0f, -12.0f, 12.0f, 0.3f, 3.0f, 1.0f },
    { "hmid", "High Mid", BandShapeChoice::bellOnly,        800.0f,  8000.0f,  2500.0f, -12.0f, 12.0f, 0.3f, 3.0f, 1.0f },
    { "pres", "Presence", BandShapeChoice::bellOnly,       2000.0f, 12000.0f,  5000.0f,  -6.0f, 12.0f, 1.0f, 4.0f, 2.5f },
    { "air",  "Air",      BandShapeChoice::highShelfOnly,  8000.0f, 40000.0f, 16000.0f,  -6.0f, 12.0f, 1.0f, 4.0f, 1.0f },
}};

struct DynamicBandDefinition
{
    const char* prefix;
    const char* name;
    float defaultFreq;
    int defaultShape;  // 0 Bell, 1 Low Shelf, 2 High Shelf
};

inline constexpr std::array<DynamicBandDefinition, 2> dynamicBands {{
    { "dyn1", "Dyn 1",  250.0f, 0 },
    { "dyn2", "Dyn 2", 5000.0f, 0 },
}};

inline juce::String bandParamId (const DynamicBandDefinition& band, const char* suffix)
{
    return juce::String (band.prefix) + "_" + suffix;
}

inline juce::String bandParamId (const BandDefinition& band, const char* suffix)
{
    return juce::String (band.prefix) + "_" + suffix;
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace sh
