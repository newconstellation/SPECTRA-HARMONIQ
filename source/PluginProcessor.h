#pragma once

#include "Parameters.h"
#include "dsp/ColorStages.h"
#include "dsp/CutFilter.h"
#include "dsp/DriveBus.h"
#include "dsp/LatencyDelay.h"
#include "dsp/DynamicBand.h"
#include "dsp/ToneBank.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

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
        std::atomic<float>* driveSend = nullptr;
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
        std::atomic<float>* driveSend = nullptr;
    };

    struct DriveParams
    {
        std::atomic<float>* on = nullptr;
        std::atomic<float>* source = nullptr;
        std::atomic<float>* drive = nullptr;
        std::atomic<float>* character = nullptr;
        std::atomic<float>* tone = nullptr;
        std::atomic<float>* focusLow = nullptr;
        std::atomic<float>* focusHigh = nullptr;
        std::atomic<float>* mix = nullptr;
        std::atomic<float>* output = nullptr;
        std::atomic<float>* mode = nullptr;
        std::atomic<float>* blend = nullptr;
    };

    struct ColorParams
    {
        std::atomic<float>* xfOn = nullptr;
        std::atomic<float>* xfDrive = nullptr;
        std::atomic<float>* xfFreq = nullptr;
        std::atomic<float>* tdOn = nullptr;
        std::atomic<float>* tdDrive = nullptr;
        std::atomic<float>* tdTilt = nullptr;
        std::atomic<float>* tdChar = nullptr;
        std::atomic<float>* tdMix = nullptr;
    };

    void updateLatency();
    void processTiltDrive (float* left, float* right, int numSamples);
    void processDriveBus (float* busMid, float* busSide, int numSamples);

    void updateDspFromParameters();

    std::array<BandParams, toneBands.size()> bandParams;
    std::array<DynamicParams, dynamicBands.size()> dynamicParams;
    DriveParams driveParams;
    ColorParams colorParams;
    std::atomic<float>* oversampling = nullptr;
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
    juce::AudioBuffer<float> dryBuffer, busBuffer, tiltDryBuffer;

    // Parallel drive bus, oversampled 2x or 4x (index 0 = 2x, 1 = 4x).
    dsp::DriveBus driveBus;
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 2> oversamplers;
    int oversamplingIndex = 0;  // 0 = 1x, 1 = 2x, 2 = 4x

    // Colour stages: transformer at the base rate; tilt drive oversampled like the bus.
    dsp::InputTransformer transformer;
    dsp::TiltDrive tiltDrive;
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 2> tiltOversamplers;

    // Latency: the drive bus and the tilt drive each add one oversampler's latency.
    dsp::LatencyDelay mainDelay, tiltDryDelay, dryDelay;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraHarmoniqProcessor)
};

} // namespace sh
