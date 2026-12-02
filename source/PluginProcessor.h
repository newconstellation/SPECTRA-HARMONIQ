#pragma once

#include "Parameters.h"
#include "dsp/CutFilter.h"
#include "dsp/ToneBank.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace sh
{

class SpectraHarmoniqProcessor final : public juce::AudioProcessor
{
public:
    SpectraHarmoniqProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    juce::AudioProcessorValueTreeState apvts;

private:
    struct BandParams
    {
        std::atomic<float>* on = nullptr;
        std::atomic<float>* shape = nullptr;  // may be null (fixed shape)
        std::atomic<float>* freq = nullptr;
        std::atomic<float>* gain = nullptr;
        std::atomic<float>* bandwidth = nullptr;  // may be null (shelf only)
        std::atomic<float>* mode = nullptr;
        std::atomic<float>* sideFreq = nullptr;
        std::atomic<float>* sideGain = nullptr;
    };

    void updateDspFromParameters();

    std::array<BandParams, toneBands.size()> bandParams;
    std::atomic<float>* inputGain = nullptr;
    std::atomic<float>* outputGain = nullptr;
    std::atomic<float>* width = nullptr;
    std::atomic<float>* lowCutOn = nullptr;
    std::atomic<float>* lowCutFreq = nullptr;
    std::atomic<float>* lowCutSlope = nullptr;
    std::atomic<float>* highCutOn = nullptr;
    std::atomic<float>* highCutFreq = nullptr;
    std::atomic<float>* highCutSlope = nullptr;
    juce::AudioParameterBool* bypassParam = nullptr;

    // Index 0 = Mid, 1 = Side. In mono, only Mid runs.
    std::array<dsp::ToneBank, 2> toneBanks;
    std::array<dsp::CutFilter, 2> lowCuts, highCuts;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inputGainSmoothed, outputGainSmoothed;
    juce::SmoothedValue<float> widthSmoothed, wetMix;
    juce::AudioBuffer<float> dryBuffer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraHarmoniqProcessor)
};

} // namespace sh
