#include "PluginProcessor.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using sh::SpectraHarmoniqProcessor;

namespace
{
    struct JuceScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    constexpr double fs = 48000.0;
    constexpr int blockSize = 512;

    void setParam (SpectraHarmoniqProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.apvts.getParameter (id);
        ASSERT_NE (param, nullptr) << id;
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    /** Feeds a sine (left = a, right = b times the sine) for 1 s and returns
        the steady-state gain in dB of the output Mid and Side relative to the input. */
    std::pair<double, double> measureMidSide (SpectraHarmoniqProcessor& p, double freq, float leftAmp, float rightAmp)
    {
        p.prepareToPlay (fs, blockSize);
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        double inM = 0, inS = 0, outM = 0, outS = 0;
        const int total = static_cast<int> (fs);
        for (int start = 0; start < total; start += blockSize)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const auto x = static_cast<float> (0.25 * std::sin (2.0 * std::numbers::pi * freq * (start + i) / fs));
                buffer.setSample (0, i, leftAmp * x);
                buffer.setSample (1, i, rightAmp * x);
            }
            juce::AudioBuffer<float> input (buffer);
            p.processBlock (buffer, midi);

            if (start < total / 2)
                continue;
            for (int i = 0; i < blockSize; ++i)
            {
                auto sq = [] (double v) { return v * v; };
                inM  += sq (0.5 * (input.getSample (0, i) + input.getSample (1, i)));
                inS  += sq (0.5 * (input.getSample (0, i) - input.getSample (1, i)));
                outM += sq (0.5 * (buffer.getSample (0, i) + buffer.getSample (1, i)));
                outS += sq (0.5 * (buffer.getSample (0, i) - buffer.getSample (1, i)));
            }
        }
        auto db = [] (double o, double i) { return i > 0 ? 10.0 * std::log10 (o / i) : 0.0; };
        return { db (outM, inM), db (outS, inS) };
    }
}

class ProcessorTest : public ::testing::Test
{
protected:
    JuceScope juce;
    SpectraHarmoniqProcessor processor;
};

TEST_F (ProcessorTest, TransparentAtDefaults)
{
    processor.prepareToPlay (fs, blockSize);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::Random rng (3);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blockSize; ++i)
            buffer.setSample (ch, i, rng.nextFloat() * 2.0f - 1.0f);
    juce::AudioBuffer<float> original (buffer);
    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blockSize; ++i)
            ASSERT_NEAR (buffer.getSample (ch, i), original.getSample (ch, i), 1.0e-6f);
}

TEST_F (ProcessorTest, MidModeBandLeavesSidesAlone)
{
    setParam (processor, "lmid_gain", 6.0f);
    setParam (processor, "lmid_freq", 1000.0f);
    setParam (processor, "lmid_mode", 1.0f);  // Mid

    const auto [mid, side] = measureMidSide (processor, 1000.0, 1.0f, 0.3f);
    EXPECT_NEAR (mid, 6.0, 0.1);
    EXPECT_NEAR (side, 0.0, 0.05);
}

TEST_F (ProcessorTest, SideModeBandLeavesCentreAlone)
{
    setParam (processor, "hmid_gain", -4.0f);
    setParam (processor, "hmid_freq", 3000.0f);
    setParam (processor, "hmid_mode", 2.0f);  // Side

    const auto [mid, side] = measureMidSide (processor, 3000.0, 1.0f, 0.3f);
    EXPECT_NEAR (mid, 0.0, 0.05);
    EXPECT_NEAR (side, -4.0, 0.1);
}

TEST_F (ProcessorTest, SplitModeUsesSeparateMidAndSideSettings)
{
    setParam (processor, "lmid_mode", 3.0f);  // M/S Split
    setParam (processor, "lmid_freq", 1000.0f);
    setParam (processor, "lmid_gain", 5.0f);
    setParam (processor, "lmid_sfreq", 1000.0f);
    setParam (processor, "lmid_sgain", -3.0f);

    const auto [mid, side] = measureMidSide (processor, 1000.0, 1.0f, 0.3f);
    EXPECT_NEAR (mid, 5.0, 0.1);
    EXPECT_NEAR (side, -3.0, 0.1);
}

TEST_F (ProcessorTest, StateRoundTrips)
{
    setParam (processor, "air_gain", 4.5f);
    setParam (processor, "sub_mode", 2.0f);
    juce::MemoryBlock state;
    processor.getStateInformation (state);

    SpectraHarmoniqProcessor other;
    other.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    EXPECT_NEAR (other.apvts.getRawParameterValue ("air_gain")->load(), 4.5f, 1e-4f);
    EXPECT_NEAR (other.apvts.getRawParameterValue ("sub_mode")->load(), 2.0f, 1e-4f);
}
