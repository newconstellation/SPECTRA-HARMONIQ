#pragma once

#include "Parameters.h"
#include "dsp/BypassSwitch.h"
#include "dsp/ColorStages.h"
#include "dsp/CutFilter.h"
#include "dsp/DriveBus.h"
#include "dsp/LatencyDelay.h"
#include "dsp/DynamicBand.h"
#include "dsp/ToneBank.h"
#include "PresetManager.h"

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

    // ---- For the editor (message thread reads, audio thread writes; lock free) ----

    /** Peak since the last call, linear, for channel 0/1 of the input or output. */
    float takeInputPeak (int channel) noexcept  { return inputPeaks[static_cast<size_t> (channel & 1)].exchange (0.0f); }
    float takeOutputPeak (int channel) noexcept { return outputPeaks[static_cast<size_t> (channel & 1)].exchange (0.0f); }

    /** Output samples (mono sum) for the spectrum analyzer. Returns how many were read. */
    int readAnalyzer (float* dest, int maxSamples) noexcept;

    /** Solo one tone band (0..5) to hear only its region, or -1 for none.
        A monitoring aid: not a parameter, not saved, not automatable. */
    void setSoloBand (int band) noexcept { soloBand.store (band); }
    int getSoloBand() const noexcept { return soloBand.load(); }

    /** Oversampling filter design, for a listening test: 0 = JUCE's maximum
        quality FIR (the default), 1 = its standard quality FIR (shorter,
        lighter, lower latency). Both are linear phase. Not a parameter and
        not saved: every new instance starts at 0. */
    void setOversamplingFilter (int design) noexcept { oversamplingFilter.store (design == 1 ? 1 : 0); }
    int getOversamplingFilter() const noexcept { return oversamplingFilter.load(); }

    PresetManager presets { apvts };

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
        std::atomic<float>* sideThreshold = nullptr;
        std::atomic<float>* ratio = nullptr;
        std::atomic<float>* attack = nullptr;
        std::atomic<float>* release = nullptr;
        std::atomic<float>* range = nullptr;
        std::atomic<float>* detect = nullptr;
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
    juce::SmoothedValue<float> widthSmoothed;
    dsp::BypassSwitch bypassSwitch;
    juce::AudioBuffer<float> dryBuffer, busBuffer, tiltDryBuffer;

    // Parallel drive bus, oversampled 2x or 4x (index 0 = 2x, 1 = 4x), with
    // two filter designs each ([0] max quality, [1] standard; see above).
    using OversamplerSet = std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 2>;
    dsp::DriveBus driveBus;
    std::array<OversamplerSet, 2> oversamplerSets, tiltOversamplerSets;
    int oversamplingIndex = 0;  // 0 = 1x, 1 = 2x, 2 = 4x
    int activeFilter = 0;       // the design in use (audio thread)
    std::atomic<int> oversamplingFilter { 0 };   // the design asked for (any thread)
    juce::dsp::Oversampling<float>& busOversampler() noexcept { return *oversamplerSets[(size_t) activeFilter][(size_t) oversamplingIndex - 1]; }
    juce::dsp::Oversampling<float>& tiltOversampler() noexcept { return *tiltOversamplerSets[(size_t) activeFilter][(size_t) oversamplingIndex - 1]; }

    // Colour stages: transformer at the base rate; tilt drive oversampled like the bus.
    dsp::InputTransformer transformer;
    dsp::TiltDrive tiltDrive;

    // Latency: the drive bus and the tilt drive each add one oversampler's latency
    // plus the saturator's (anti-aliasing and its pad: 2 samples at 1x, 1 oversampled).
    dsp::LatencyDelay mainDelay, tiltDryDelay, dryDelay;

    // Fully bypassed: only the (latency-matched) dry path runs.
    void processBypassed (juce::AudioBuffer<float>&, int numChannels) noexcept;
    void resetProcessingPath() noexcept;
    bool suspended = false;

    void processSolo (int band, float* left, float* right, const float* dryL, const float* dryR, int numSamples) noexcept;
    void pushAnalyzer (const float* left, const float* right, int numSamples) noexcept;

    std::array<std::atomic<float>, 2> inputPeaks {}, outputPeaks {};
    std::atomic<int> soloBand { -1 };
    std::array<dsp::Svf, 2> soloFilters;
    int lastSolo = -1;
    double currentSampleRate = 48000.0;

    static constexpr int analyzerSize = 16384;
    juce::AbstractFifo analyzerFifo { analyzerSize };
    std::array<float, analyzerSize> analyzerData {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraHarmoniqProcessor)
};

} // namespace sh
