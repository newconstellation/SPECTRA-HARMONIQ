#include "TestSignals.h"
#include "dsp/ToneBank.h"

#include <gtest/gtest.h>

#include <cmath>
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
