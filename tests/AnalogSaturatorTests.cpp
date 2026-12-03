#include "dsp/AnalogSaturator.h"
#include "dsp/DriveBus.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using sh::dsp::AnalogSaturator;
using sh::dsp::DriveBus;
using Character = AnalogSaturator::Character;

namespace
{
    constexpr double fs = 48000.0;

    /** Level in dB of one frequency over x[start..], by Goertzel. */
    double toneDb (const std::vector<double>& x, double freq, size_t start, double rate = fs)
    {
        const auto w = 2.0 * std::numbers::pi * freq / rate;
        const auto coeff = 2.0 * std::cos (w);
        double s1 = 0, s2 = 0;
        for (auto i = start; i < x.size(); ++i)
        {
            const auto s0 = x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const auto n = static_cast<double> (x.size() - start);
        const auto power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return 20.0 * std::log10 (std::max (2.0 * std::sqrt (std::max (power, 0.0)) / n, 1e-15));
    }

    /** Runs a sine of `amp` (already driven) through a fresh saturator. */
    std::vector<double> run (Character c, double freq, double amp, double rate = fs, int seconds = 1)
    {
        AnalogSaturator s;
        s.prepare (rate);
        const auto n = static_cast<size_t> (rate * seconds);
        std::vector<double> y (n);
        for (size_t i = 0; i < n; ++i)
            y[i] = s.process (amp * std::sin (2.0 * std::numbers::pi * freq * static_cast<double> (i) / rate), c);
        return y;
    }

    double db (double x) { return 20.0 * std::log10 (x); }
}

TEST (AnalogSaturator, TransparentAtLowLevel)
{
    for (auto c : { Character::tape, Character::tube, Character::iron })
        for (auto f : { 60.0, 1000.0, 10000.0 })
        {
            const auto y = run (c, f, 0.01);
            EXPECT_NEAR (toneDb (y, f, 24000), db (0.01), 0.1) << static_cast<int> (c) << " at " << f;
            // Iron keeps a little low-level distortion in the lows (its curve has a
            // second-order |x| term and the lows get extra flux), as real cores do.
            const auto limit = c == Character::iron && f < 100.0 ? -50.0 : -60.0;
            EXPECT_LT (toneDb (y, 3 * f, 24000) - db (0.01), limit) << static_cast<int> (c) << " at " << f;
        }
}

TEST (AnalogSaturator, TapeHysteresisLagsOnReversals)
{
    // A slow, loud triangle: the output on the way up and on the way down
    // differs at the same input value; at low level the loop closes.
    auto loopArea = [] (double amp)
    {
        AnalogSaturator s;
        s.prepare (fs);
        const int period = 4800;
        double area = 0.0;
        for (int i = 0; i < period * 10; ++i)
        {
            const auto phase = static_cast<double> (i % period) / period;
            const auto tri = amp * (phase < 0.5 ? 4.0 * phase - 1.0 : 3.0 - 4.0 * phase);
            const auto y = s.process (tri, Character::tape);
            if (i >= period * 9)
                area += (phase < 0.5 ? -y : y) / amp;  // up-ramp minus down-ramp
        }
        return area / period;
    };
    const auto loud = loopArea (1.0), quiet = loopArea (0.01);
    EXPECT_GT (loud, 0.01);
    EXPECT_LT (quiet, loud / 20.0);
}

TEST (AnalogSaturator, TapeCompressesHighsAsLevelRises)
{
    // Gain change from quiet to loud, at 1 kHz and at 12 kHz: the highs
    // lose more (self-erasure). Run at 96 kHz, the rate the saturator sees
    // at the default 2x oversampling. The anti-aliasing (ADAA) smooths what
    // the curve does at the very top, so 12 kHz compresses about 0.4 dB less
    // than before it: 1.5 dB more than 1 kHz rather than 2 dB.
    constexpr double rate = 2.0 * fs;
    auto squash = [] (double f)
    {
        return toneDb (run (Character::tape, f, 1.0, rate), f, 48000, rate)
             - toneDb (run (Character::tape, f, 0.01, rate), f, 48000, rate) - 40.0;
    };
    EXPECT_LT (squash (12000.0), squash (1000.0) - 1.5);
}

TEST (AnalogSaturator, TapeStaysOddHarmonicOnly)
{
    const auto y = run (Character::tape, 1000.0, 1.0);
    EXPECT_GT (toneDb (y, 3000, 24000), -40.0);
    EXPECT_LT (toneDb (y, 2000, 24000), -90.0);
}

TEST (AnalogSaturator, TubeSecondHarmonicGrowsFasterThanLevel)
{
    // Relative 2nd harmonic (H2 - H1) rises with level, more than a static
    // biased curve alone would give, because the bias follows the envelope.
    auto h2 = [] (double amp)
    {
        const auto y = run (Character::tube, 1000.0, amp);
        return toneDb (y, 2000, 24000) - toneDb (y, 1000, 24000);
    };
    auto h2Static = [] (double amp)
    {
        std::vector<double> y (48000);
        for (size_t i = 0; i < y.size(); ++i)
            y[i] = AnalogSaturator::shape (amp * std::sin (2.0 * std::numbers::pi * 1000.0 * static_cast<double> (i) / fs), Character::tube);
        return toneDb (y, 2000, 24000) - toneDb (y, 1000, 24000);
    };
    EXPECT_GT (h2 (1.0) - h2 (0.25), h2Static (1.0) - h2Static (0.25) + 2.0);
}

TEST (AnalogSaturator, TubeSagsAfterLoudPassagesAndRecovers)
{
    AnalogSaturator s;
    s.prepare (fs);
    auto probeGain = [&] (int samples, double amp)
    {
        // Each probe restarts the sine, a jump the anti-aliasing (one sample
        // of memory) answers with a few samples of transient: skip those.
        double peak = 0.0;
        for (int i = 0; i < samples; ++i)
        {
            const auto y = std::abs (s.process (amp * std::sin (2.0 * std::numbers::pi * 1000.0 * i / fs), Character::tube));
            if (i >= 16)
                peak = std::max (peak, y);
        }
        return peak / amp;
    };
    const auto before = probeGain (4800, 0.05);
    probeGain (24000, 1.2);                       // loud burst
    const auto rightAfter = probeGain (480, 0.05);
    probeGain (96000, 0.05);                      // two seconds to recover
    const auto later = probeGain (4800, 0.05);
    EXPECT_LT (rightAfter, before * 0.97);
    EXPECT_NEAR (later, before, before * 0.005);
}

TEST (AnalogSaturator, IronSaturatesLowsHarderThanHighs)
{
    auto thirdDb = [] (double f)
    {
        const auto y = run (Character::iron, f, 0.5);
        return toneDb (y, 3 * f, 24000) - toneDb (y, f, 24000);
    };
    EXPECT_GT (thirdDb (40.0), thirdDb (2000.0) + 4.0);
}

TEST (AnalogSaturator, TimeConstantsHoldAcrossOversampling)
{
    // The same input at 1x and 4x should give the same envelope after 50 ms.
    auto envAfter = [] (double rate)
    {
        AnalogSaturator s;
        s.prepare (rate);
        for (int i = 0; i < static_cast<int> (0.05 * rate); ++i)
            s.process (0.8 * std::sin (2.0 * std::numbers::pi * 100.0 * i / rate), Character::tape);
        return s.envelope();
    };
    EXPECT_NEAR (envAfter (fs), envAfter (4 * fs), 0.02);
}

TEST (DriveBus, TapeHeadBumpGrowsWithDrive)
{
    auto lift = [] (double driveDb)
    {
        auto gainAt = [driveDb] (double f)
        {
            DriveBus bus;
            bus.prepare (fs);
            DriveBus::Settings s;
            s.enabled = true;
            s.character = DriveBus::Character::tape;
            s.driveDb = driveDb;
            s.mix = 1.0;
            bus.setSettings (s);
            std::vector<float> x (48000);
            for (size_t i = 0; i < x.size(); ++i)
                x[i] = static_cast<float> (0.001 * std::sin (2.0 * std::numbers::pi * f * static_cast<double> (i) / fs));
            for (size_t start = 0; start < x.size(); start += 256)
            {
                auto* d = x.data() + start;
                const auto n = static_cast<int> (std::min<size_t> (256, x.size() - start));
                bus.prepareInput (d, nullptr, n);
                bus.saturate (d, nullptr, n);
                bus.finishOutput (d, nullptr, n);
            }
            return toneDb (std::vector<double> (x.begin(), x.end()), f, 24000);
        };
        return gainAt (65.0) - gainAt (1000.0);
    };
    // At 0 dB drive only the 8 Hz DC blocker shows (a few hundredths of a dB).
    const auto flat = lift (0.0);
    EXPECT_NEAR (flat, 0.0, 0.1);
    EXPECT_GT (lift (18.0) - flat, 1.5);
    EXPECT_LT (lift (18.0) - flat, 2.5);
}

TEST (AnalogSaturator, AntiAliasingLowersAliases)
{
    // A loud 7 kHz tone at 48 kHz: its 5th harmonic (35 kHz) folds to 13 kHz
    // and its 7th (49 kHz) to 1 kHz. With ADAA those land well below what the
    // bare curve produces.
    for (const auto c : { Character::tape, Character::tube, Character::iron })
    {
        const auto y = run (c, 7000.0, 2.0);
        std::vector<double> bare (y.size());
        for (size_t i = 0; i < bare.size(); ++i)
            bare[i] = AnalogSaturator::shape (2.0 * std::sin (2.0 * std::numbers::pi * 7000.0 * static_cast<double> (i) / fs), c);
        EXPECT_LT (toneDb (y, 13000, 24000), toneDb (bare, 13000, 24000) - 9.0) << static_cast<int> (c);
        EXPECT_LT (toneDb (y, 1000, 24000), toneDb (bare, 1000, 24000) - 9.0) << static_cast<int> (c);
    }
}

TEST (AnalogSaturator, SmallSignalsStayFlatToTheTop)
{
    // The clean part goes through an allpass, not ADAA's averaging: no
    // top-end loss at low level, even at 1x.
    for (const auto c : { Character::tape, Character::tube, Character::iron })
        for (const auto f : { 1000.0, 15000.0, 20000.0 })
            EXPECT_NEAR (toneDb (run (c, f, 0.001), f, 24000), 20.0 * std::log10 (0.001), 0.05) << static_cast<int> (c) << " at " << f;
}

TEST (AnalogSaturator, FastTanhIsAccurate)
{
    double worst = 0.0;
    for (double x = -12.0; x <= 12.0; x += 0.0007)
        worst = std::max (worst, std::abs (AnalogSaturator::fastTanh (x) - std::tanh (x)));
    EXPECT_LT (worst, 1.0e-6);
}
