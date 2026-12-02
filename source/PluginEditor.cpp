#include "PluginEditor.h"

namespace sh
{

namespace
{
    constexpr int titleHeight = 44;
}

SpectraHarmoniqEditor::SpectraHarmoniqEditor (SpectraHarmoniqProcessor& p)
    : AudioProcessorEditor (p), generic (p)
{
    addAndMakeVisible (generic);
    setResizable (true, true);
    setResizeLimits (480, 360, 1600, 1400);
    setSize (620, 720);
}

void SpectraHarmoniqEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff101216));

    auto title = getLocalBounds().removeFromTop (titleHeight).reduced (16, 0);
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("SPECTRA | HARMONIQ", title, juce::Justification::centredLeft);

    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.setFont (juce::FontOptions (13.0f));
    g.drawText ("Parallel Tone Engine", title, juce::Justification::centredRight);
}

void SpectraHarmoniqEditor::resized()
{
    generic.setBounds (getLocalBounds().withTrimmedTop (titleHeight));
}

} // namespace sh
