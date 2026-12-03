#pragma once

#include "PluginProcessor.h"
#include "ui/Controls.h"
#include "ui/Displays.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace sh
{

namespace ui
{
/** The preset LCD: shows "Group · Name" with a dot when edited; click for the
    preset menu (load, save, delete). */
class PresetDisplay final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PresetDisplay (PresetManager&);
    void refresh();
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void showMenu();
    void showSaveBox();

private:
    PresetManager& presets;
    juce::String text;
    bool modified = false;
    juce::String flash;
    juce::uint32 flashUntil = 0;
};

/** The 1280 x 866 panel, drawn at design size and scaled by the editor. */
class Panel final : public juce::Component
{
public:
    explicit Panel (SpectraHarmoniqProcessor&);
    void paint (juce::Graphics&) override;
    void tick();   // ~30 Hz from the editor's timer

private:
    Knob& addKnob (const char* id, juce::Rectangle<float> bounds, juce::Rectangle<float> knob);
    void addSwitch (const char* id, juce::Rectangle<float> bounds, int count, const float* widths);
    juce::RangedAudioParameter& param (const juce::String& id) const;
    void paintStripTitles (juce::Graphics&);
    void paintDrawer (juce::Graphics&);
    void paintBrand (juce::Graphics&);

    SpectraHarmoniqProcessor& processor;
    std::array<juce::Value, 6> bandEdit;     // Mid/Side edit switch per tone band (UI state)
    std::array<juce::Value, 2> dynEdit;

    juce::OwnedArray<Knob> knobs;
    juce::OwnedArray<Switch> switches;
    std::map<juce::String, Knob*> knobById;
    std::map<juce::String, Switch*> switchById;

    CurveDisplay curve;
    LevelMeter inMeter, outMeter;
    std::unique_ptr<GainChangeMeter> grMeters[2];
    PresetDisplay presetDisplay;
    HeaderButton prevPreset, nextPreset, abCopy;
    Switch abSwitch;
    int ticks = 0;
    int lastOnMask = -1;
    int lastSoloBand = -1;
};
} // namespace ui

class SpectraHarmoniqEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SpectraHarmoniqEditor (SpectraHarmoniqProcessor&);
    ~SpectraHarmoniqEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int designWidth = 1280, designHeight = 866;

private:
    void timerCallback() override { panel.tick(); }

    ui::Panel panel;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraHarmoniqEditor)
};

} // namespace sh
