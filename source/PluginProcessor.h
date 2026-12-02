#pragma once

#include "Parameters.h"
#include "dsp/CutFilter.h"
#include "dsp/DynamicBand.h"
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

    /** Current dynamic gain change in dB (band 0/1, channel 0 = Mid, 1 = Side), for the UI. */
    float getDynamicGainDb (int band, int channel) const noexcept { return dynamicEqs[static_cast<size_t> (band)].getDynamicGainDb (channel); }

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

    struct DynamicParams
    {
        std::atomic<float>* on = nullptr;
        std::atomic<float>* shape = nullptr;
        std::atomic<float>* freq = nullptr;
        std::atomic<float>* gain = nullptr;
        std::atomic<float>* bandwidth = nullptr;
        std::atomic<float>* mode = nullptr;
        std::atomic<float>* sideFreq = nullptr;
        std::atomic<float>* sideGain = nullptr;
        std::atomic<float>* threshold = nullptr;
        std::atomic<float>* ratio = nullptr;
        std::atomic<float>* attack = nullptr;
        std::atomic<float>* release = nullptr;
        std::atomic<float>* range = nullptr;
        std::atomic<float>* detect = nullptr;
    };

    void updateDspFromParameters();

    std::array<BandParams, toneBands.size()> bandParams;
    std::array<DynamicParams, dynamicBands.size()> dynamicParams;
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
    std::array<dsp::DynamicBand, dynamicBands.size()> dynamicEqs;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inputGainSmoothed, outputGainSmoothed;
    juce::SmoothedValue<float> widthSmoothed, wetMix;
    juce::AudioBuffer<float> dryBuffer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraHarmoniqProcessor)
};

} // namespace sh
