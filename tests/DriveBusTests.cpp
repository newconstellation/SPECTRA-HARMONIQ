#include "dsp/DriveBus.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using sh::dsp::DriveBus;

namespace
{
    constexpr double fs = 48000.0;

    /** Level in dB (relative to a full-scale sine) of one frequency, by Goertzel. */
    double toneDb (const std::vector<float>& x, double freq, int start)
    {
        const auto w = 2.0 * std::numbers::pi * freq / fs;
        const auto coeff = 2.0 * std::cos (w);
        double s1 = 0, s2 = 0;
        const int n = static_cast<int> (x.size()) - start;
        for (int i = start; i < static_cast<int> (x.size()); ++i)
        {
            const auto s0 = x[static_cast<size_t> (i)] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const auto power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        const auto amplitude = 2.0 * std::sqrt (std::max (power, 0.0)) / n;
        return 20.0 * std::log10 (std::max (amplitude, 1e-12));
    }

    std::vector<float> sine (double freq, double amp, int n)
    {
        std::vector<float> v (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            v[static_cast<size_t> (i)] = static_cast<float> (amp * std::sin (2.0 * std::numbers::pi * freq * i / fs));
        return v;
    }

    /** Runs the three stages at the base rate (no oversampling). */
    void runBus (DriveBus& bus, std::vector<float>& mid, std::vector<float>* side)
    {
        const int total = static_cast<int> (mid.size());
        for (int start = 0; start < total; start += 256)
        {
            const auto n = std::min (256, total - start);
            float* m = mid.data() + start;
            float* s = side != nullptr ? side->data() + start : nullptr;
            bus.prepareInput (m, s, n);
            bus.saturate (m, s, n);
            bus.finishOutput (m, s, n);
        }
    }

    DriveBus::Settings settingsWith (DriveBus::Character c, double driveDb, DriveBus::Blend blend)
    {
        DriveBus::Settings s;
        s.enabled = true;
        s.character = c;
        s.driveDb = driveDb;
        s.blend = blend;
        s.mix = 1.0;
        return s;
    }
}

TEST (DriveBus, ShapesHaveUnitySlopeAtZeroAndStayBounded)
{
    for (auto c : { DriveBus::Character::tape, DriveBus::Character::tube, DriveBus::Character::iron })
    {
        EXPECT_NEAR (DriveBus::shape (1e-4, c) / 1e-4, 1.0, 1e-3);
        EXPECT_LT (std::abs (DriveBus::shape (100.0, c)), 2.0);
        EXPECT_LT (std::abs (DriveBus::shape (-100.0, c)), 2.0);
    }
}

TEST (DriveBus, CleanAtLowLevelInParallelBlend)
{
    DriveBus bus;
    bus.prepare (fs);
    bus.setSettings (settingsWith (DriveBus::Character::tape, 0.0, DriveBus::Blend::parallel));
    auto x = sine (1000, 0.01, 48000);
    runBus (bus, x, nullptr);
    EXPECT_NEAR (toneDb (x, 1000, 24000), 20.0 * std::log10 (0.01), 0.1);
}

TEST (DriveBus, HarmonicsOnlyIsSilentForSmallSignals)
{
    DriveBus bus;
    bus.prepare (fs);
    bus.setSettings (settingsWith (DriveBus::Character::iron, 0.0, DriveBus::Blend::harmonicsOnly));
    auto x = sine (1000, 0.001, 48000);
    runBus (bus, x, nullptr);
    EXPECT_LT (toneDb (x, 1000, 24000), -100.0);
}

TEST (DriveBus, TubeAddsEvenHarmonicsTapeDoesNot)
{
    for (auto c : { DriveBus::Character::tube, DriveBus::Character::tape })
    {
        DriveBus bus;
        bus.prepare (fs);
        bus.setSettings (settingsWith (c, 18.0, DriveBus::Blend::harmonicsOnly));
        auto x = sine (1000, 0.5, 48000);
        runBus (bus, x, nullptr);

        const auto third = toneDb (x, 3000, 24000);
        const auto second = toneDb (x, 2000, 24000);
        EXPECT_GT (third, -50.0);
        if (c == DriveBus::Character::tube)
            EXPECT_GT (second, -45.0);
        else
            EXPECT_LT (second, -90.0);
    }
}

TEST (DriveBus, DisabledOutputsNothing)
{
    DriveBus bus;
    bus.prepare (fs);
    auto s = settingsWith (DriveBus::Character::tape, 12.0, DriveBus::Blend::parallel);
    s.enabled = false;
    bus.setSettings (s);
    auto x = sine (1000, 0.5, 4800);
    runBus (bus, x, nullptr);
    for (auto v : x)
        ASSERT_EQ (v, 0.0f);
    EXPECT_FALSE (bus.isActive());
}

TEST (DriveBus, MidModeLeavesSideBusEmpty)
{
    DriveBus bus;
    bus.prepare (fs);
    auto s = settingsWith (DriveBus::Character::tape, 6.0, DriveBus::Blend::parallel);
    s.mode = DriveBus::Mode::mid;
    bus.setSettings (s);
    auto m = sine (1000, 0.3, 9600);
    auto side = sine (1000, 0.3, 9600);
    runBus (bus, m, &side);
    for (auto v : side)
        ASSERT_EQ (v, 0.0f);
    EXPECT_GT (toneDb (m, 1000, 4800), -20.0);
}

TEST (DriveBus, FocusRemovesOutOfRangeContent)
{
    DriveBus bus;
    bus.prepare (fs);
    auto s = settingsWith (DriveBus::Character::tape, 0.0, DriveBus::Blend::parallel);
    s.focusLowHz = 2000.0;
    s.focusHighHz = 8000.0;
    bus.setSettings (s);
    auto x = sine (100, 0.01, 48000);
    runBus (bus, x, nullptr);
    EXPECT_LT (toneDb (x, 100, 24000) - 20.0 * std::log10 (0.01), -40.0);
}

TEST (DriveBus, MiddleOfTheKnobStaysCleanTopStillDistorts)
{
    // A -12 dBFS sine with the bus at 100 % mix, added to the dry signal as
    // the plugin does. The Drive knob's centre is -6 dB: under 1.2 % THD
    // there for every character; the old 0 dB minimum sits above that.
    for (auto c : { DriveBus::Character::tape, DriveBus::Character::tube, DriveBus::Character::iron })
    {
        auto thdAt = [c] (double driveDb)
        {
            DriveBus bus;
            bus.prepare (fs);
            auto s = settingsWith (c, driveDb, DriveBus::Blend::parallel);
            s.mix = 1.0;
            bus.setSettings (s);
            bus.reset();
            const auto dry = sine (200, 0.25, 48000);
            auto wet = dry;
            for (size_t i = 0; i < wet.size(); i += 512)
            {
                const auto n = static_cast<int> (std::min<size_t> (512, wet.size() - i));
                bus.setSettings (s);
                bus.prepareInput (wet.data() + i, nullptr, n);
                bus.saturate (wet.data() + i, nullptr, n);
                bus.finishOutput (wet.data() + i, nullptr, n);
            }
            std::vector<float> out (dry.size());
            for (size_t i = 0; i < out.size(); ++i)
                out[i] = (i >= 2 ? dry[i - 2] : 0.0f) + wet[i];   // the bus is 2 samples late at 1x
            const auto fundamental = std::pow (10.0, toneDb (out, 200, 24000) / 20.0);
            double harmonics = 0.0;
            for (int k = 2; k <= 10; ++k)
                harmonics += std::pow (10.0, toneDb (out, 200.0 * k, 24000) / 10.0);
            return 100.0 * std::sqrt (harmonics) / fundamental;
        };
        EXPECT_LT (thdAt (-6.0), 1.2) << static_cast<int> (c);
        EXPECT_LT (thdAt (-30.0), 0.1) << static_cast<int> (c);
        EXPECT_GT (thdAt (12.0), 3.0) << static_cast<int> (c);
    }
}
