#include "Parameters.h"

namespace sh
{

namespace
{
    using namespace juce;

    constexpr int version = 1;

    NormalisableRange<float> freqRange (float min, float max)
    {
        NormalisableRange<float> range (min, max);
        range.setSkewForCentre (std::sqrt (min * max));  // log-like feel
        return range;
    }

    AudioParameterFloatAttributes hz()
    {
        return AudioParameterFloatAttributes()
            .withLabel ("Hz")
            .withStringFromValueFunction ([] (float v, int)
            {
                return v >= 1000.0f ? String (v / 1000.0f, 2) + "k" : String (v, v < 100.0f ? 1 : 0);
            });
    }

    AudioParameterFloatAttributes db()
    {
        return AudioParameterFloatAttributes()
            .withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return String (v, 1); });
    }

    void addFloat (AudioProcessorValueTreeState::ParameterLayout& layout, const String& id, const String& name,
                   NormalisableRange<float> range, float def, AudioParameterFloatAttributes attrs)
    {
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id, version }, name, range, def, attrs));
    }

    /** Drive amounts. The range reaches well below the point where the
        saturators start to bend (0 dB), and the knob is skewed so the middle
        of its travel sits at `centre`: most of the travel adds gentle colour,
        and the old range (0 dB up) sits in the top third or so, so heavy
        drive is still there but only near the end of the knob. The values
        mean the same as before, so presets and sessions that stored 0 dB or
        more sound exactly as they did. */
    NormalisableRange<float> driveRange (float min, float max, float centre)
    {
        NormalisableRange<float> range (min, max, 0.01f);
        range.setSkewForCentre (centre);
        return range;
    }

    const StringArray slopes { "6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct" };
}

AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    AudioProcessorValueTreeState::ParameterLayout layout;

    addFloat (layout, ids::inputGain, "Input", { -18.0f, 18.0f, 0.01f }, 0.0f, db());
    addFloat (layout, ids::outputGain, "Output", { -18.0f, 18.0f, 0.01f }, 0.0f, db());
    addFloat (layout, ids::width, "Width", { 0.0f, 200.0f, 0.1f }, 100.0f,
              AudioParameterFloatAttributes().withLabel ("%"));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ids::bypass, version }, "Bypass", false));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ids::lowCutOn, version }, "Low Cut On", false));
    addFloat (layout, ids::lowCutFreq, "Low Cut Freq", freqRange (10.0f, 300.0f), 20.0f, hz());
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::lowCutSlope, version }, "Low Cut Slope", slopes, 1));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ids::highCutOn, version }, "High Cut On", false));
    addFloat (layout, ids::highCutFreq, "High Cut Freq", freqRange (4000.0f, 30000.0f), 22000.0f, hz());
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::highCutSlope, version }, "High Cut Slope", slopes, 1));

    for (const auto& band : toneBands)
    {
        const String name (band.name);
        auto group = std::make_unique<AudioProcessorParameterGroup> (band.prefix, name, " | ");

        group->addChild (std::make_unique<AudioParameterBool> (
            ParameterID { bandParamId (band, ids::on), version }, name + " On", true));

        if (band.shapeChoice == BandShapeChoice::lowShelfOrBell)
            group->addChild (std::make_unique<AudioParameterChoice> (
                ParameterID { bandParamId (band, ids::shape), version }, name + " Shape",
                StringArray { "Shelf", "Bell" }, String (band.prefix) == "sub" ? 0 : 1));

        group->addChild (std::make_unique<AudioParameterFloat> (
            ParameterID { bandParamId (band, ids::freq), version }, name + " Freq",
            freqRange (band.minFreq, band.maxFreq), band.defaultFreq, hz()));

        group->addChild (std::make_unique<AudioParameterFloat> (
            ParameterID { bandParamId (band, ids::gain), version }, name + " Gain",
            NormalisableRange<float> (band.minGain, band.maxGain, 0.01f), 0.0f, db()));

        if (band.shapeChoice != BandShapeChoice::highShelfOnly)
            group->addChild (std::make_unique<AudioParameterFloat> (
                ParameterID { bandParamId (band, ids::bandwidth), version }, name + " Bandwidth",
                NormalisableRange<float> (band.minBw, band.maxBw, 0.01f), band.defaultBw,
                AudioParameterFloatAttributes().withLabel ("oct")));

        group->addChild (std::make_unique<AudioParameterChoice> (
            ParameterID { bandParamId (band, ids::mode), version }, name + " Mode",
            StringArray { "Stereo", "Mid", "Side", "M/S Split" }, 0));

        group->addChild (std::make_unique<AudioParameterFloat> (
            ParameterID { bandParamId (band, ids::sideFreq), version }, name + " Side Freq",
            freqRange (band.minFreq, band.maxFreq), band.defaultFreq, hz()));

        group->addChild (std::make_unique<AudioParameterFloat> (
            ParameterID { bandParamId (band, ids::sideGain), version }, name + " Side Gain",
            NormalisableRange<float> (band.minGain, band.maxGain, 0.01f), 0.0f, db()));

        group->addChild (std::make_unique<AudioParameterFloat> (
            ParameterID { bandParamId (band, ids::driveSend), version }, name + " Drive Send",
            NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, AudioParameterFloatAttributes().withLabel ("%")));

        layout.add (std::move (group));
    }

    for (const auto& band : dynamicBands)
    {
        const String name (band.name);
        auto group = std::make_unique<AudioProcessorParameterGroup> (band.prefix, name, " | ");
        auto id = [&band] (const char* suffix) { return ParameterID { bandParamId (band, suffix), version }; };
        auto ms = [] { return AudioParameterFloatAttributes().withLabel ("ms"); };

        group->addChild (std::make_unique<AudioParameterBool> (id (ids::on), name + " On", false));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::shape), name + " Shape",
            StringArray { "Bell", "Low Shelf", "High Shelf" }, band.defaultShape));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::freq), name + " Freq",
            freqRange (20.0f, 20000.0f), band.defaultFreq, hz()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::gain), name + " Gain",
            NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, db()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::bandwidth), name + " Bandwidth",
            NormalisableRange<float> (0.1f, 4.0f, 0.01f), 1.0f, AudioParameterFloatAttributes().withLabel ("oct")));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::mode), name + " Mode",
            StringArray { "Stereo", "Mid", "Side", "M/S Split" }, 0));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::sideFreq), name + " Side Freq",
            freqRange (20.0f, 20000.0f), band.defaultFreq, hz()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::sideGain), name + " Side Gain",
            NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, db()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::threshold), name + " Threshold",
            NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -24.0f, db()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::sideThreshold), name + " Side Threshold",
            NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -24.0f, db()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::ratio), name + " Ratio",
            NormalisableRange<float> (1.0f, 20.0f, 0.01f, 0.4f), 2.0f, AudioParameterFloatAttributes().withLabel (":1")));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::attack), name + " Attack",
            NormalisableRange<float> (0.1f, 200.0f, 0.01f, 0.35f), 10.0f, ms()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::release), name + " Release",
            NormalisableRange<float> (5.0f, 2000.0f, 0.1f, 0.35f), 120.0f, ms()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::range), name + " Range",
            NormalisableRange<float> (-18.0f, 18.0f, 0.01f), -6.0f, db()));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::detect), name + " Detect",
            StringArray { "Self", "Opposite (M<>S)" }, 0));
        // No drive send on the dynamic bands: the drive bus is fed by the tone bands only.

        layout.add (std::move (group));
    }

    {
        auto id = [] (const char* s) { return ParameterID { s, version }; };
        auto group = std::make_unique<AudioProcessorParameterGroup> ("drv", "Parallel Drive", " | ");
        group->addChild (std::make_unique<AudioParameterBool> (id (ids::driveOn), "Drive On", false));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::driveSource), "Drive Source",
            StringArray { "Full Range", "Band Sends" }, 0));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::driveAmount), "Drive",
            driveRange (-30.0f, 24.0f, -6.0f), -6.0f, db()));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::driveCharacter), "Drive Character",
            StringArray { "Tape", "Tube", "Iron" }, 0));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::driveTone), "Drive Tone",
            NormalisableRange<float> (-6.0f, 6.0f, 0.01f), 0.0f, db()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::driveFocusLow), "Drive Focus Low",
            freqRange (20.0f, 2000.0f), 20.0f, hz()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::driveFocusHigh), "Drive Focus High",
            freqRange (1000.0f, 20000.0f), 20000.0f, hz()));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::driveMix), "Drive Mix",
            NormalisableRange<float> (0.0f, 100.0f, 0.1f), 25.0f, AudioParameterFloatAttributes().withLabel ("%")));
        group->addChild (std::make_unique<AudioParameterFloat> (id (ids::driveOutput), "Drive Output",
            NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f, db()));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::driveMode), "Drive Mode",
            StringArray { "Stereo", "Mid", "Side" }, 0));
        group->addChild (std::make_unique<AudioParameterChoice> (id (ids::driveBlend), "Drive Blend",
            StringArray { "Parallel", "Harmonics Only" }, 0));
        layout.add (std::move (group));
    }

    {
        auto id = [] (const char* s) { return ParameterID { s, version }; };
        auto xf = std::make_unique<AudioProcessorParameterGroup> ("xf", "Input Transformer", " | ");
        xf->addChild (std::make_unique<AudioParameterBool> (id (ids::transformerOn), "Transformer On", false));
        xf->addChild (std::make_unique<AudioParameterFloat> (id (ids::transformerDrive), "Transformer Drive",
            driveRange (-30.0f, 18.0f, -6.0f), -6.0f, db()));
        xf->addChild (std::make_unique<AudioParameterFloat> (id (ids::transformerFreq), "Transformer Freq",
            freqRange (40.0f, 300.0f), 120.0f, hz()));
        layout.add (std::move (xf));

        auto td = std::make_unique<AudioProcessorParameterGroup> ("td", "Tilt Drive", " | ");
        td->addChild (std::make_unique<AudioParameterBool> (id (ids::tiltDriveOn), "Tilt Drive On", false));
        td->addChild (std::make_unique<AudioParameterFloat> (id (ids::tiltDriveAmount), "Tilt Drive",
            driveRange (-36.0f, 18.0f, -12.0f), -12.0f, db()));
        td->addChild (std::make_unique<AudioParameterFloat> (id (ids::tiltDriveTilt), "Tilt",
            NormalisableRange<float> (-6.0f, 6.0f, 0.01f), 0.0f, db()));
        td->addChild (std::make_unique<AudioParameterChoice> (id (ids::tiltDriveChar), "Tilt Drive Character",
            StringArray { "Tape", "Tube", "Iron" }, 0));
        td->addChild (std::make_unique<AudioParameterFloat> (id (ids::tiltDriveMix), "Tilt Drive Mix",
            NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, AudioParameterFloatAttributes().withLabel ("%")));
        layout.add (std::move (td));
    }

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::oversampling, version }, "Oversampling",
        StringArray { "1x", "2x", "4x" }, 1,
        // Changing it changes the plugin's latency, which hosts only handle
        // well while stopped: a session setting, not something to automate.
        AudioParameterChoiceAttributes().withAutomatable (false)));

    return layout;
}

} // namespace sh
