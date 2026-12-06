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

TEST_F (ProcessorTest, TransparentAtDefaultsAfterLatency)
{
    processor.prepareToPlay (fs, blockSize);
    const auto latency = processor.getLatencySamples();
    EXPECT_GT (latency, 0);  // 2x oversampling by default

    juce::Random rng (3);
    juce::AudioBuffer<float> input (2, blockSize * 4), output (2, blockSize * 4);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < input.getNumSamples(); ++i)
            input.setSample (ch, i, rng.nextFloat() * 2.0f - 1.0f);

    juce::MidiBuffer midi;
    for (int b = 0; b < 4; ++b)
    {
        juce::AudioBuffer<float> block (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, input, ch, b * blockSize, blockSize);
        processor.processBlock (block, midi);
        for (int ch = 0; ch < 2; ++ch)
            output.copyFrom (ch, b * blockSize, block, ch, 0, blockSize);
    }

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i + latency < output.getNumSamples(); ++i)
            ASSERT_NEAR (output.getSample (ch, i + latency), input.getSample (ch, i), 1.0e-6f);
}

TEST_F (ProcessorTest, SmallFixedLatencyWithoutOversampling)
{
    // At 1x only the saturators' anti-aliasing adds latency: half a sample,
    // padded to two so the parallel paths line up, for each of the two drive
    // stages in series.
    setParam (processor, "os", 0.0f);
    processor.prepareToPlay (fs, blockSize);
    EXPECT_EQ (processor.getLatencySamples(), 4);
}

TEST_F (ProcessorTest, DriveBusStaysTimeAlignedWithMainPath)
{
    // Clean bus (no drive, low level) at 100 % mix adds a copy of the signal:
    // in time, that is +6.02 dB at every frequency. Out of time, it would comb.
    setParam (processor, "drv_on", 1.0f);
    setParam (processor, "drv_drive", 0.0f);
    setParam (processor, "drv_mix", 100.0f);
    for (auto os : { 0.0f, 1.0f, 2.0f })
    {
        setParam (processor, "os", os);
        for (double f : { 300.0, 5000.0, 15000.0 })
        {
            // At 4x, JUCE's integer-latency correction is a fractional all-pass whose
            // phase drifts near the top of the band: about 0.45 dB short at 15 kHz.
            const auto tolerance = (os > 1.5f && f > 10000.0) ? 0.6 : 0.25;
            const auto [mid, side] = measureMidSide (processor, f, 0.02f, 0.01f);
            EXPECT_NEAR (mid, 6.02, tolerance) << "os " << os << " f " << f;
            EXPECT_NEAR (side, 6.02, tolerance) << "os " << os << " f " << f;
        }
    }
}

TEST_F (ProcessorTest, ColourStagesAreCleanAtLowLevel)
{
    // Tilt drive with a strong tilt and the transformer, both on, at a level
    // too low to saturate: the tilt and its inverse must cancel at every frequency.
    setParam (processor, "td_on", 1.0f);
    setParam (processor, "td_drive", 0.0f);
    setParam (processor, "td_tilt", 6.0f);
    setParam (processor, "xf_on", 1.0f);
    for (auto os : { 0.0f, 1.0f })
    {
        setParam (processor, "os", os);
        for (double f : { 60.0, 1000.0, 12000.0 })
        {
            const auto [mid, side] = measureMidSide (processor, f, 0.002f, 0.001f);
            EXPECT_NEAR (mid, 0.0, 0.1) << "os " << os << " f " << f;
            EXPECT_NEAR (side, 0.0, 0.1) << "os " << os << " f " << f;
        }
    }
}

TEST_F (ProcessorTest, LatencyCoversBothOversampledStages)
{
    setParam (processor, "os", 1.0f);
    processor.prepareToPlay (fs, blockSize);
    const auto twoX = processor.getLatencySamples();
    setParam (processor, "os", 2.0f);
    processor.prepareToPlay (fs, blockSize);
    EXPECT_GT (processor.getLatencySamples(), twoX);
    EXPECT_EQ (twoX % 2, 0);  // drive bus + tilt drive, one oversampler each
}

TEST_F (ProcessorTest, MidBandSendOnlyDrivesTheMid)
{
    setParam (processor, "drv_on", 1.0f);
    setParam (processor, "drv_source", 1.0f);  // Band Sends
    setParam (processor, "drv_drive", 0.0f);
    setParam (processor, "drv_mix", 100.0f);
    setParam (processor, "lmid_freq", 1000.0f);
    setParam (processor, "lmid_mode", 1.0f);  // Mid
    setParam (processor, "lmid_drive", 100.0f);

    const auto [mid, side] = measureMidSide (processor, 1000.0, 0.02f, 0.01f);
    EXPECT_NEAR (mid, 6.02, 0.3);   // band centre: the send is a full copy
    EXPECT_NEAR (side, 0.0, 0.05);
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

TEST_F (ProcessorTest, DynamicBandsHaveNoDriveSend)
{
    EXPECT_EQ (processor.apvts.getParameter ("dyn1_drive"), nullptr);
    EXPECT_EQ (processor.apvts.getParameter ("dyn2_drive"), nullptr);
    EXPECT_NE (processor.apvts.getParameter ("dyn1_bw"), nullptr);  // the dynamic bell's width (Q)
}

TEST_F (ProcessorTest, OldSessionsGetSideThresholdFromSharedThreshold)
{
    // A session saved before dynN_sthresh existed: the Side threshold should
    // start where the shared threshold was, not at the default.
    setParam (processor, "dyn1_thresh", -33.0f);
    juce::MemoryBlock state;
    processor.getStateInformation (state);
    auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    ASSERT_NE (xml, nullptr);
    xml->removeChildElement (xml->getChildByAttribute ("id", "dyn1_sthresh"), true);
    juce::MemoryBlock oldState;
    juce::AudioProcessor::copyXmlToBinary (*xml, oldState);

    setParam (processor, "dyn1_thresh", -10.0f);
    processor.setStateInformation (oldState.getData(), (int) oldState.getSize());
    EXPECT_NEAR (processor.apvts.getRawParameterValue ("dyn1_sthresh")->load(), -33.0f, 0.05f);
}

TEST_F (ProcessorTest, DriveKnobsStartInTheirCleanRange)
{
    // Each Drive knob's default is the middle of its travel, and the old
    // 0 dB minimum sits well past the middle.
    for (auto [id, centre] : { std::pair { "drv_drive", -6.0f }, { "xf_drive", -6.0f }, { "td_drive", -12.0f } })
    {
        auto* p = processor.apvts.getParameter (id);
        ASSERT_NE (p, nullptr);
        EXPECT_FLOAT_EQ (processor.apvts.getRawParameterValue (id)->load(), centre) << id;
        EXPECT_NEAR (p->convertFrom0to1 (0.5f), centre, 0.02f) << id;
        EXPECT_GT (p->convertTo0to1 (0.0f), 0.55f) << id;
    }
}

TEST_F (ProcessorTest, OldDriveValuesLoadUnchanged)
{
    // Sessions and presets store the dB value, and the old 0..24 / 0..18 dB
    // ranges sit inside the new ones, so old settings come back exactly.
    for (auto [id, value] : { std::pair { "drv_drive", 24.0f }, { "drv_drive", 0.0f }, { "xf_drive", 18.0f }, { "td_drive", 0.0f } })
    {
        setParam (processor, id, value);
        EXPECT_NEAR (processor.apvts.getRawParameterValue (id)->load(), value, 0.01f) << id;
    }
}

TEST_F (ProcessorTest, FactoryPresetsLoadAndTrackEdits)
{
    auto& presets = processor.presets;
    for (const auto& p : presets.getPresets())
    {
        if (p.user)
            continue;
        presets.load (p);
        EXPECT_EQ (presets.getCurrentName(), p.name);
        EXPECT_FALSE (presets.isModified()) << p.name;
    }

    presets.load (presets.getPresets().front());  // Open Air Lift
    EXPECT_NEAR (processor.apvts.getRawParameterValue ("sub_gain")->load(), 1.5f, 1e-3f);
    setParam (processor, "sub_gain", 3.0f);
    EXPECT_TRUE (presets.isModified());
}

TEST_F (ProcessorTest, ABKeepsTwoSettings)
{
    auto& presets = processor.presets;
    setParam (processor, "low_gain", 2.0f);
    presets.switchToSlot (1);                       // B starts as a copy of A
    EXPECT_NEAR (processor.apvts.getRawParameterValue ("low_gain")->load(), 2.0f, 1e-3f);
    setParam (processor, "low_gain", -4.0f);
    presets.switchToSlot (0);
    EXPECT_NEAR (processor.apvts.getRawParameterValue ("low_gain")->load(), 2.0f, 1e-3f);
    presets.switchToSlot (1);
    EXPECT_NEAR (processor.apvts.getRawParameterValue ("low_gain")->load(), -4.0f, 1e-3f);

    // Session settings are not part of a preset or an A/B slot.
    setParam (processor, "os", 2.0f);
    presets.switchToSlot (0);
    EXPECT_NEAR (processor.apvts.getRawParameterValue ("os")->load(), 2.0f, 1e-3f);
}

TEST_F (ProcessorTest, SoloPlaysOnlyTheBandsRegion)
{
    setParam (processor, "os", 0.0f);
    processor.setSoloBand (3);   // High Mid, around 2.5 kHz
    const auto inBand = measureMidSide (processor, 2500.0, 1.0f, 1.0f).first;
    const auto outOfBand = measureMidSide (processor, 100.0, 1.0f, 1.0f).first;
    EXPECT_NEAR (inBand, 0.0, 0.5);
    EXPECT_LT (outOfBand, -20.0);
    processor.setSoloBand (-1);
    EXPECT_NEAR (measureMidSide (processor, 100.0, 1.0f, 1.0f).first, 0.0, 0.1);
}

TEST_F (ProcessorTest, EditorOpensAndRenders)
{
    processor.prepareToPlay (fs, blockSize);
    for (auto& preset : processor.presets.getPresets())
        if (preset.name == "Open Air Lift")
            processor.presets.load (preset);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    ASSERT_NE (editor, nullptr);
    editor->setSize (1280, 866);
    auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    EXPECT_EQ (image.getWidth(), 1280);

    // Set SH_SNAPSHOT=/path/to/file.png to look at the result.
    if (auto path = juce::SystemStats::getEnvironmentVariable ("SH_SNAPSHOT", {}); path.isNotEmpty())
    {
        juce::File file (path);
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }
}

namespace
{
    /** Renders a 110 Hz sine (plus a 2.5 kHz tone) through a typical, coloured
        setting, toggling bypass, and returns the worst click: the largest
        second difference of the output, relative to the steady state. */
    double worstBypassClick (SpectraHarmoniqProcessor& p, bool print = false)
    {
        setParam (p, "low_gain", 6.0f);
        setParam (p, "pres_gain", 4.0f);
        setParam (p, "air_gain", 5.0f);
        setParam (p, "lc_on", 1.0f);
        setParam (p, "lc_freq", 30.0f);
        setParam (p, "lc_slope", 3.0f);
        setParam (p, "dyn1_on", 1.0f);
        setParam (p, "dyn1_thresh", -30.0f);
        setParam (p, "drv_on", 1.0f);
        setParam (p, "drv_mix", 40.0f);
        setParam (p, "xf_on", 1.0f);
        setParam (p, "td_on", 1.0f);
        setParam (p, "out_gain", -3.0f);
        p.prepareToPlay (fs, blockSize);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double prev[2] = { 0, 0 }, steady = 0, worst = 0;
        const int blocks = static_cast<int> (4 * fs) / blockSize;
        for (int b = 0; b < blocks; ++b)
        {
            if (b == blocks / 4)     setParam (p, "bypass", 1.0f);
            if (b == blocks / 2)     setParam (p, "bypass", 0.0f);
            for (int i = 0; i < blockSize; ++i)
            {
                const auto t = (b * blockSize + i) / fs;
                const auto x = 0.4 * std::sin (2.0 * std::numbers::pi * 110.0 * t) + 0.05 * std::sin (2.0 * std::numbers::pi * 2500.0 * t);
                buffer.setSample (0, i, (float) x);
                buffer.setSample (1, i, (float) (0.9 * x));
            }
            p.processBlock (buffer, midi);
            for (int i = 0; i < blockSize; ++i)
            {
                const double y = buffer.getSample (0, i);
                const auto d2 = std::abs (y - 2.0 * prev[0] + prev[1]);
                prev[1] = prev[0];
                prev[0] = y;
                const auto n = b * blockSize + i;
                if (n < static_cast<int> (0.1 * fs))
                    continue;
                if (b < blocks / 4 || b >= blocks * 7 / 8)
                    steady = std::max (steady, d2);
                else
                    worst = std::max (worst, d2);
                if (print && steady > 0 && b >= blocks / 4 && b < blocks * 7 / 8 && d2 > 1.5 * steady)
                    std::printf ("click %d (%.1f ms after %s): %.4f\n", n, 1000.0 * (n % (blocks / 4 * blockSize)) / fs, b < blocks / 2 ? "bypass" : "un-bypass", d2 / steady);
            }
        }
        if (print)
            std::printf ("worst %.2f\n", worst / steady);
        return worst / steady;
    }
}

TEST_F (ProcessorTest, BypassSwitchesWithoutClicks)
{
    // In and out of bypass: a dip (fade out, mute while the processing
    // settles, fade in), never a crossfade that lets the restart through.
    for (const auto os : { 0.0f, 1.0f, 2.0f })
    {
        SpectraHarmoniqProcessor p;
        setParam (p, "os", os);
        EXPECT_LT (worstBypassClick (p), 1.5) << "os " << os;
    }
}

TEST_F (ProcessorTest, UnbypassStaysMutedWhileTheProcessingSettles)
{
    processor.prepareToPlay (fs, blockSize);
    const auto latency = processor.getLatencySamples();
    juce::AudioBuffer<float> buffer (2, 64);
    juce::MidiBuffer midi;
    auto feed = [&] (int start)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 64; ++i)
                buffer.setSample (ch, i, 0.3f + 0.1f * (float) std::sin (2.0 * std::numbers::pi * 440.0 * (start + i) / fs));  // never crosses zero
        processor.processBlock (buffer, midi);
    };
    setParam (processor, "bypass", 1.0f);
    for (int done = 0; done < static_cast<int> (0.2 * fs); done += 64)
        feed (done);
    setParam (processor, "bypass", 0.0f);
    // The dry signal fades out in 5 ms, then nothing until the processing
    // has run for the latency plus 30 ms.
    int silentFrom = -1, soundFrom = -1;
    for (int done = 0; done < static_cast<int> (0.1 * fs); done += 64)
    {
        feed (done);
        for (int i = 0; i < 64; ++i)
        {
            const auto loud = std::abs (buffer.getSample (0, i)) > 1.0e-6f;
            if (! loud && silentFrom < 0) silentFrom = done + i;
            if (loud && silentFrom >= 0 && soundFrom < 0) soundFrom = done + i;
        }
    }
    EXPECT_LE (silentFrom, static_cast<int> (0.0055 * fs));
    EXPECT_GE (soundFrom, latency + static_cast<int> (0.030 * fs) - 1);
    EXPECT_LE (soundFrom, latency + static_cast<int> (0.032 * fs));
}
