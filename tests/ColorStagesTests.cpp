#include "dsp/ColorStages.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <random>
#include <vector>

using namespace sh::dsp;

namespace
{
    constexpr double fs = 48000.0;

    std::vector<float> sine (double freq, double amp, int n)
    {
        std::vector<float> v (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            v[static_cast<size_t> (i)] = static_cast<float> (amp * std::sin (2.0 * std::numbers::pi * freq * i / fs));
        return v;
    }

    double toneDb (const std::vector<float>& x, double freq, int start)
    {
        const auto coeff = 2.0 * std::cos (2.0 * std::numbers::pi * freq / fs);
        double s1 = 0, s2 = 0;
        for (size_t i = static_cast<size_t> (start); i < x.size(); ++i)
        {
            const auto s0 = x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const auto n = static_cast<double> (x.size()) - start;
        const auto amp = 2.0 * std::sqrt (std::max (s1 * s1 + s2 * s2 - coeff * s1 * s2, 0.0)) / n;
        return 20.0 * std::log10 (std::max (amp, 1e-12));
    }

    double maxDiff (const std::vector<float>& a, const std::vector<float>& b)
    {
        double d = 0;
        for (size_t i = 0; i < a.size(); ++i)
            d = std::max (d, static_cast<double> (std::abs (a[i] - b[i])));
        return d;
    }

    void runTilt (TiltDrive& t, std::vector<float>& x, bool saturate)
    {
        auto dry = x;
        const int n = static_cast<int> (x.size());
        t.preTilt (0, x.data(), n);
        if (saturate)
            t.saturate (0, x.data(), n);
        t.postTilt (0, x.data(), dry.data(), n);
    }
}

TEST (InputTransformer, OffIsBitTransparent)
{
    InputTransformer xf;
    xf.prepare (fs);
    xf.setSettings ({ false, 18.0, 120.0 });
    auto x = sine (60, 0.9, 4800);
    auto y = x;
    xf.process (0, y.data(), static_cast<int> (y.size()));
    EXPECT_EQ (x, y);
}

TEST (InputTransformer, SaturatesLowsAndLeavesHighsClean)
{
    InputTransformer xf;
    xf.prepare (fs);
    xf.setSettings ({ true, 12.0, 120.0 });

    auto low = sine (50, 0.7, 48000);
    xf.process (0, low.data(), 48000);
    EXPECT_GT (toneDb (low, 150, 24000), -50.0);  // third harmonic of the low tone

    InputTransformer xf2;
    xf2.prepare (fs);
    xf2.setSettings ({ true, 12.0, 120.0 });
    auto high = sine (4000, 0.7, 48000);
    auto ref = high;
    xf2.process (0, high.data(), 48000);
    EXPECT_NEAR (toneDb (high, 4000, 24000), toneDb (ref, 4000, 24000), 0.05);
    EXPECT_LT (toneDb (high, 12000, 24000), -70.0);
}

TEST (TiltDrive, PreAndPostTiltAreExactInverses)
{
    for (double tilt : { -6.0, -2.0, 0.0, 3.0, 6.0 })
    {
        TiltDrive t;
        t.prepare (fs);
        t.setSettings ({ true, 6.0, tilt, DriveBus::Character::tape, 1.0 });

        std::mt19937 rng (5);
        std::uniform_real_distribution<float> d (-0.5f, 0.5f);
        std::vector<float> x (8192);
        for (auto& v : x)
            v = d (rng);
        auto y = x;
        runTilt (t, y, false);
        EXPECT_LT (maxDiff (x, y), 2e-6) << "tilt " << tilt;
    }
}

TEST (TiltDrive, TiltDecidesWhichEndDrivesHarder)
{
    auto harmonicAt = [] (double tilt)
    {
        TiltDrive t;
        t.prepare (fs);
        t.setSettings ({ true, 12.0, tilt, DriveBus::Character::tape, 1.0 });
        auto x = sine (3000, 0.3, 48000);
        runTilt (t, x, true);
        return toneDb (x, 9000, 24000);
    };
    EXPECT_GT (harmonicAt (6.0), harmonicAt (-6.0) + 3.0);
}

TEST (TiltDrive, OffPassesDryThrough)
{
    TiltDrive t;
    t.prepare (fs);
    t.setSettings ({ false, 18.0, 6.0, DriveBus::Character::iron, 1.0 });
    EXPECT_FALSE (t.isActive());
    auto x = sine (1000, 0.9, 4800);
    auto y = x;
    runTilt (t, y, true);
    EXPECT_EQ (x, y);
}

namespace
{
    /** THD in % (harmonics 2..10 against the fundamental), steady state. */
    double thdPercent (const std::vector<float>& x, double freq, int start)
    {
        const auto fundamental = std::pow (10.0, toneDb (x, freq, start) / 20.0);
        double harmonics = 0.0;
        for (int k = 2; k <= 10; ++k)
            harmonics += std::pow (10.0, toneDb (x, freq * k, start) / 10.0);
        return 100.0 * std::sqrt (harmonics) / fundamental;
    }
}

TEST (TiltDrive, MiddleOfTheKnobStaysCleanTopStillDistorts)
{
    // A -12 dBFS sine, fully wet (the drive is in series here). The Drive
    // knob's centre is -12 dB: under 1.2 % THD there for every character,
    // while the top of the knob (+18 dB) still drives hard.
    for (auto c : { DriveBus::Character::tape, DriveBus::Character::tube, DriveBus::Character::iron })
    {
        auto thdAt = [c] (double driveDb)
        {
            TiltDrive t;
            t.prepare (fs);
            t.setSettings ({ true, driveDb, 0.0, c, 1.0 });
            auto x = sine (200, 0.25, 48000);
            runTilt (t, x, true);
            return thdPercent (x, 200, 24000);
        };
        EXPECT_LT (thdAt (-12.0), 1.2) << static_cast<int> (c);
        EXPECT_LT (thdAt (-36.0), 0.1) << static_cast<int> (c);
        EXPECT_GT (thdAt (18.0), 15.0) << static_cast<int> (c);
    }
}

TEST (InputTransformer, MiddleOfTheKnobStaysClean)
{
    auto thdAt = [] (double driveDb)
    {
        InputTransformer xf;
        xf.prepare (fs);
        xf.setSettings ({ true, driveDb, 120.0 });
        auto x = sine (60, 0.25, 48000);
        xf.process (0, x.data(), static_cast<int> (x.size()));
        return thdPercent (x, 60, 24000);
    };
    EXPECT_LT (thdAt (-6.0), 1.0);
    EXPECT_GT (thdAt (18.0), 8.0);
}
