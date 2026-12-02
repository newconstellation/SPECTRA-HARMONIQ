#pragma once

#include "PluginProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace sh
{

/** Temporary editor: a title strip over JUCE's generic parameter editor.
    The real SPECTRA | HARMONIQ interface replaces this in the UI milestone. */
class SpectraHarmoniqEditor final : public juce::AudioProcessorEditor
{
public:
    explicit SpectraHarmoniqEditor (SpectraHarmoniqProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::GenericAudioProcessorEditor generic;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraHarmoniqEditor)
};

} // namespace sh
