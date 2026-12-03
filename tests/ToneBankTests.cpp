#include "TestSignals.h"
#include "dsp/ToneBank.h"

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <random>

using sh::dsp::ToneBank;
using Shape = ToneBank::Shape;

namespace
{
    constexpr double fs = 48000.0;

    ToneBank makeBank (const std::vector<ToneBank::BandSettings>& settings, double sampleRate = fs)
    {
        ToneBank bank;
        bank.prepare (sampleRate, static_cast<int> (settings.size()));
        for (size_t i = 0; i < settings.size(); ++i)
            bank.setBand (static_cast<int> (i), settings[i]);
        bank.snapToTargets();
        return bank;
    }

    double gainAt (ToneBank& bank, double freq, double sampleRate = fs)
    {
        return sh::test::measureGainDb ([&] (float* d, int n) { bank.process (d, n); }, freq, sampleRate);
    }
}

TEST (ToneBank, FlatWhenAllBandsAtZero)
{
    auto bank = makeBank ({ { Shape::lowShelf, 60, 0, 1, true },
                            { Shape::bell, 1000, 0, 1, true },
                            { Shape::highShelf, 12000, 0, 1, true } });

    std::vector<float> data (4096);
    std::mt19937 rng (1);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
    for (auto& s : data) s = dist (rng);
    auto original = data;

    bank.process (data.data(), static_cast<int> (data.size()));

    for (size_t i = 0; i < data.size(); ++i)
        ASSERT_FLOAT_EQ (data[i], original[i]);
}

TEST (ToneBank, SingleBellHitsItsGainAtCentre)
{
    for (double gain : { -12.0, -6.0, -2.0, 2.0, 6.0, 12.0 })
    {
        auto bank = makeBank ({ { Shape::bell, 1000, gain, 1.0, true } });
        EXPECT_NEAR (gainAt (bank, 1000), gain, 0.05) << "gain " << gain;
    }
}

TEST (ToneBank, ShelvesReachTheirGain)
{
    auto low = makeBank ({ { Shape::lowShelf, 200, 6, 1, true } });
    EXPECT_NEAR (gainAt (low, 20), 6.0, 0.1);
    EXPECT_NEAR (gainAt (low, 10000), 0.0, 0.05);

    auto high = makeBank ({ { Shape::highShelf, 2000, -4, 1, true } });
    EXPECT_NEAR (gainAt (high, 18000), -4.0, 0.15);
    EXPECT_NEAR (gainAt (high, 50), 0.0, 0.05);
}

TEST (ToneBank, OverlappingBoostsSumLikeAPassiveEq)
{
    // Series would give +12 dB. Parallel: 20*log10(1 + 1 + 1) = +9.54 dB.
    auto bank = makeBank ({ { Shape::bell, 1000, 6.0206, 1.5, true },
                            { Shape::bell, 1000, 6.0206, 1.5, true } });
    EXPECT_NEAR (gainAt (bank, 1000), 9.542, 0.05);
}

TEST (ToneBank, OverlappingCutsNeverCancel)
{
    // A naive forward sum would null here. Feedback cuts give -9.54 dB.
    auto bank = makeBank ({ { Shape::bell, 1000, -6.0206, 1.5, true },
                            { Shape::bell, 1000, -6.0206, 1.5, true } });
    EXPECT_NEAR (gainAt (bank, 1000), -9.542, 0.05);
}

TEST (ToneBank, DisabledBandIsFlat)
{
    auto bank = makeBank ({ { Shape::bell, 1000, 12, 1, false } });
    EXPECT_NEAR (gainAt (bank, 1000), 0.0, 0.001);
}

TEST (ToneBank, StaysFiniteUnderExtremeAutomation)
{
    ToneBank bank;
    bank.prepare (44100.0, 6);
    std::mt19937 rng (7);
    std::uniform_real_distribution<double> gain (-12.0, 12.0), freq (10.0, 40000.0), bw (0.1, 4.0);
    std::uniform_int_distribution<int> blockLen (0, 700);

    std::vector<float> data (1024);
    for (int block = 0; block < 2000; ++block)
    {
        for (int b = 0; b < 6; ++b)
            bank.setBand (b, { static_cast<Shape> (b % 3), freq (rng), gain (rng), bw (rng), true });

        const auto n = blockLen (rng);
        for (int i = 0; i < n; ++i)
            data[static_cast<size_t> (i)] = (i % 2 == 0 ? 1.0f : -1.0f);

        bank.process (data.data(), n);

        for (int i = 0; i < n; ++i)
            ASSERT_TRUE (std::isfinite (data[static_cast<size_t> (i)]));
    }
}

TEST (ToneBank, BandwidthToQMatchesOneOctave)
{
    EXPECT_NEAR (ToneBank::bandwidthToQ (1.0), 1.4142, 1e-3);
}

namespace
{
    /** Analog reference of one band, as the curve and the passive model define it. */
    double analogBandDb (Shape shape, double f0, double q, double gainDb, double f)
    {
        const std::complex<double> s (0.0, f / f0);
        const auto d = s * s + s / q + 1.0;
        const auto core = shape == Shape::bell ? (s / q) / d : shape == Shape::highShelf ? s * s / d : 1.0 / d;
        const auto g = std::pow (10.0, gainDb / 20.0);
        const auto h = g >= 1.0 ? 1.0 + (g - 1.0) * core : 1.0 / (1.0 + (1.0 / g - 1.0) * core);
        return 20.0 * std::log10 (std::abs (h));
    }
}

// The matched ("decramped") cores keep the analog shape near Nyquist. The
// bilinear design they replace was 3 to 9 dB off at these points.
TEST (ToneBank, BellsKeepTheirAnalogShapeNearNyquist)
{
    constexpr double rate = 44100.0;
    for (const auto gainDb : { 6.0, -6.0, 12.0 })
    {
        const auto q = ToneBank::bandwidthToQ (2.5);
        auto bank = makeBank ({ { Shape::bell, 10000, gainDb, 2.5, true } }, rate);
        for (const auto f : { 5000.0, 10000.0, 16000.0, 19000.0 })
            EXPECT_NEAR (gainAt (bank, f, rate), analogBandDb (Shape::bell, 10000, q, gainDb, f), 1.0)
                << gainDb << " dB at " << f << " Hz";
    }
}

TEST (ToneBank, AirShelfKeepsItsAnalogShapeNearNyquist)
{
    constexpr double rate = 48000.0;
    for (const auto f0 : { 12000.0, 20000.0, 30000.0 })
        for (const auto gainDb : { 6.0, -6.0 })
        {
            auto bank = makeBank ({ { Shape::highShelf, f0, gainDb, 1.0, true } }, rate);
            for (const auto f : { 4000.0, 10000.0, 16000.0, 19000.0 })
                EXPECT_NEAR (gainAt (bank, f, rate), analogBandDb (Shape::highShelf, f0, 0.7071067811865476, gainDb, f), 1.5)
                    << f0 << " Hz shelf, " << gainDb << " dB, at " << f << " Hz";
        }
}

TEST (ToneBank, DesignCoreMatchesWhatTheBankRuns)
{
    // The curve display uses designCore(): it must be the filter the bank hears.
    constexpr double rate = 44100.0;
    for (const auto shape : { Shape::bell, Shape::highShelf, Shape::lowShelf })
    {
        const double f0 = shape == Shape::lowShelf ? 100.0 : 9000.0, gainDb = -5.0, bw = 1.5;
        const auto q = shape == Shape::bell ? ToneBank::bandwidthToQ (bw) : 0.7071067811865476;
        sh::dsp::Svf core;
        const auto output = ToneBank::designCore (shape, f0, q, std::pow (10.0, gainDb / 20.0), rate, core);
        auto bank = makeBank ({ { shape, f0, gainDb, bw, true } }, rate);
        for (const auto f : { 60.0, 1000.0, 9000.0, 18000.0 })
        {
            const auto g = std::pow (10.0, gainDb / 20.0);
            const auto expected = 20.0 * std::log10 (std::abs (1.0 / (1.0 + (1.0 / g - 1.0) * core.response (output, f, rate))));
            EXPECT_NEAR (gainAt (bank, f, rate), expected, 0.05) << static_cast<int> (shape) << " at " << f;
        }
    }
}
