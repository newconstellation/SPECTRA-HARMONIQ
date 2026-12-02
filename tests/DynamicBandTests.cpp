#include "TestSignals.h"
#include "dsp/DynamicBand.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using sh::dsp::DynamicBand;

namespace
{
    constexpr double fs = 48000.0;

    /** Runs 1 s of sine (Mid amplitude a, Side amplitude b) and returns the
        steady-state gain in dB for Mid and Side. */
    std::pair<double, double> run (DynamicBand& band, double freq, double midAmp, double sideAmp)
    {
        const int total = static_cast<int> (fs);
        std::vector<float> m (static_cast<size_t> (total)), s (static_cast<size_t> (total));
        for (int n = 0; n < total; ++n)
        {
            const auto x = std::sin (2.0 * std::numbers::pi * freq * n / fs);
            m[static_cast<size_t> (n)] = static_cast<float> (midAmp * x);
            s[static_cast<size_t> (n)] = static_cast<float> (sideAmp * x);
        }
        auto mIn = m, sIn = s;

        for (int start = 0; start < total; start += 256)
            band.process (m.data() + start, s.data() + start, std::min (256, total - start));

        auto db = [&] (const std::vector<float>& out, const std::vector<float>& in)
        {
            double o = 0, i = 0;
            for (int n = total / 2; n < total; ++n)
            {
                o += out[static_cast<size_t> (n)] * out[static_cast<size_t> (n)];
                i += in[static_cast<size_t> (n)] * in[static_cast<size_t> (n)];
            }
            return i > 0 ? 10.0 * std::log10 (o / i) : 0.0;
        };
        return { db (m, mIn), db (s, sIn) };
    }

    void setUp (DynamicBand& band, const DynamicBand::Settings& s)
    {
        band.prepare (fs);
        band.setSettings (s);
    }

    DynamicBand::Settings base()
    {
        DynamicBand::Settings s;
        s.enabled = true;
        s.freqHz = s.sideFreqHz = 1000.0;
        s.bandwidthOctaves = 1.0;
        s.attackMs = 5.0;
        s.releaseMs = 200.0;
        return s;
    }
}

TEST (DynamicBand, DisabledIsTransparent)
{
    auto s = base();
    s.enabled = false;
    s.gainDb = 9.0;
    DynamicBand band;
    setUp (band, s);
    const auto [m, side] = run (band, 1000, 0.5, 0.2);
    EXPECT_NEAR (m, 0.0, 1e-4);
    EXPECT_NEAR (side, 0.0, 1e-4);
}

TEST (DynamicBand, StaticGainWhenBelowThreshold)
{
    auto s = base();
    s.gainDb = 4.0;
    s.thresholdDb = -6.0;
    DynamicBand band;
    setUp (band, s);
    const auto [m, side] = run (band, 1000, 0.05, 0.05);
    EXPECT_NEAR (m, 4.0, 0.1);
    EXPECT_NEAR (side, 4.0, 0.1);
}

TEST (DynamicBand, CutsWhenLoud)
{
    auto s = base();
    s.thresholdDb = -40.0;
    s.ratio = 20.0;
    s.rangeDb = -6.0;
    DynamicBand band;
    setUp (band, s);
    const auto [m, side] = run (band, 1000, 0.25, 0.1);
    EXPECT_NEAR (m, -6.0, 0.15);
    EXPECT_NEAR (side, -6.0, 0.15);  // stereo mode: linked
}

TEST (DynamicBand, LiftsWhenLoudWithPositiveRange)
{
    auto s = base();
    s.thresholdDb = -40.0;
    s.ratio = 20.0;
    s.rangeDb = 5.0;
    DynamicBand band;
    setUp (band, s);
    EXPECT_NEAR (run (band, 1000, 0.25, 0.0).first, 5.0, 0.15);
}

TEST (DynamicBand, RatioSetsAmountBelowRange)
{
    // Detector sees the 0.25 peak sine at the band centre: about -12 dBFS.
    // Threshold -24 -> 12 dB over; ratio 2 -> 6 dB of cut, inside an 18 dB range.
    auto s = base();
    s.thresholdDb = -24.0;
    s.ratio = 2.0;
    s.rangeDb = -18.0;
    DynamicBand band;
    setUp (band, s);
    EXPECT_NEAR (run (band, 1000, 0.25, 0.0).first, -6.0, 0.6);
}

TEST (DynamicBand, MidModeLeavesSideUntouched)
{
    auto s = base();
    s.mode = DynamicBand::Mode::mid;
    s.thresholdDb = -40.0;
    s.ratio = 20.0;
    s.rangeDb = -6.0;
    DynamicBand band;
    setUp (band, s);
    const auto [m, side] = run (band, 1000, 0.25, 0.25);
    EXPECT_NEAR (m, -6.0, 0.15);
    EXPECT_NEAR (side, 0.0, 1e-3);
}

TEST (DynamicBand, OppositeDetectionDucksSideFromMid)
{
    // Side band, keyed from the Mid: a loud Mid pulls the Side down even though the Side is quiet.
    auto s = base();
    s.mode = DynamicBand::Mode::side;
    s.detect = DynamicBand::Detect::opposite;
    s.thresholdDb = -30.0;
    s.ratio = 20.0;
    s.rangeDb = -4.0;
    DynamicBand band;
    setUp (band, s);
    const auto [m, side] = run (band, 1000, 0.25, 0.01);
    EXPECT_NEAR (m, 0.0, 1e-3);
    EXPECT_NEAR (side, -4.0, 0.15);
}

TEST (DynamicBand, SplitModeHasItsOwnSideThreshold)
{
    // Same level on Mid and Side. The Mid threshold is low, so the Mid is cut;
    // the Side threshold is above the signal, so the Side is left alone.
    auto s = base();
    s.mode = DynamicBand::Mode::split;
    s.thresholdDb = -40.0;
    s.sideThresholdDb = -6.0;
    s.ratio = 20.0;
    s.rangeDb = -6.0;
    DynamicBand band;
    setUp (band, s);
    const auto [m, side] = run (band, 1000, 0.25, 0.25);
    EXPECT_NEAR (m, -6.0, 0.15);
    EXPECT_NEAR (side, 0.0, 0.05);
}

TEST (DynamicBand, SideThresholdOnlyCountsInSplitMode)
{
    auto s = base();
    s.mode = DynamicBand::Mode::side;
    s.thresholdDb = -40.0;
    s.sideThresholdDb = -6.0;   // ignored outside split mode
    s.ratio = 20.0;
    s.rangeDb = -6.0;
    DynamicBand band;
    setUp (band, s);
    EXPECT_NEAR (run (band, 1000, 0.25, 0.25).second, -6.0, 0.15);
}

TEST (DynamicBand, StaysFiniteForAnyShape)
{
    for (auto shape : { DynamicBand::Shape::bell, DynamicBand::Shape::lowShelf, DynamicBand::Shape::highShelf })
    {
        auto s = base();
        s.shape = shape;
        s.freqHz = 23000.0;
        s.thresholdDb = -60.0;
        s.rangeDb = 18.0;
        s.ratio = 20.0;
        DynamicBand band;
    setUp (band, s);
        const auto [m, side] = run (band, 15000, 1.0, 1.0);
        EXPECT_TRUE (std::isfinite (m));
        EXPECT_TRUE (std::isfinite (side));
    }
}
