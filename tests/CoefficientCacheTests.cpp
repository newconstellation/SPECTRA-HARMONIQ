// The DSP classes skip recomputing filter coefficients when nothing moved.
// These check the cache never serves stale coefficients: after a sample-rate
// change, or a slope/shape change at the same frequency, the output must be
// exactly what a freshly prepared instance produces.

#include "dsp/CutFilter.h"
#include "dsp/DriveBus.h"
#include "dsp/DynamicBand.h"
#include "dsp/ToneBank.h"

#include <gtest/gtest.h>

#include <random>
#include <vector>

using namespace sh::dsp;

namespace
{
    std::vector<float> noise (int n, unsigned seed = 5)
    {
        std::vector<float> v (static_cast<size_t> (n));
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
        for (auto& s : v) s = dist (rng);
        return v;
    }

    template <typename Process>
    std::vector<float> run (Process&& process, int n = 4096)
    {
        auto data = noise (n);
        for (int start = 0; start < n; start += 128)
            process (data.data() + start, std::min (128, n - start));
        return data;
    }
}

TEST (CoefficientCache, ToneBankFollowsSampleRateChange)
{
    const ToneBank::BandSettings bell { ToneBank::Shape::bell, 3000.0, 6.0, 1.0, true };
    const ToneBank::BandSettings shelf { ToneBank::Shape::lowShelf, 80.0, -4.0, 1.0, true };

    ToneBank reused;
    reused.prepare (44100.0, 2);
    reused.setBand (0, bell);
    reused.setBand (1, shelf);
    run ([&] (float* d, int n) { reused.process (d, n); });

    reused.prepare (96000.0, 2);
    reused.setBand (0, bell);
    reused.setBand (1, shelf);

    ToneBank fresh;
    fresh.prepare (96000.0, 2);
    fresh.setBand (0, bell);
    fresh.setBand (1, shelf);

    EXPECT_EQ (run ([&] (float* d, int n) { reused.process (d, n); }),
               run ([&] (float* d, int n) { fresh.process (d, n); }));
}

TEST (CoefficientCache, ToneBankFollowsShapeChangeAtSameFrequency)
{
    ToneBank bank;
    bank.prepare (48000.0, 1);
    bank.setBand (0, { ToneBank::Shape::bell, 100.0, 6.0, 2.0, true });
    run ([&] (float* d, int n) { bank.process (d, n); });

    // Bell -> shelf at the same frequency: Q changes, so must the coefficients.
    bank.setBand (0, { ToneBank::Shape::lowShelf, 100.0, 6.0, 2.0, true });
    bank.reset();
    ToneBank fresh;
    fresh.prepare (48000.0, 1);
    fresh.setBand (0, { ToneBank::Shape::lowShelf, 100.0, 6.0, 2.0, true });

    EXPECT_EQ (run ([&] (float* d, int n) { bank.process (d, n); }),
               run ([&] (float* d, int n) { fresh.process (d, n); }));
}

TEST (CoefficientCache, CutFilterFollowsSampleRateAndSlope)
{
    CutFilter reused;
    reused.prepare (44100.0, CutFilter::Type::lowCut);
    reused.setParameters (true, 120.0, CutFilter::Slope::db12);
    run ([&] (float* d, int n) { reused.process (d, n); });

    reused.prepare (96000.0, CutFilter::Type::lowCut);
    reused.setParameters (true, 120.0, CutFilter::Slope::db24);
    CutFilter fresh;
    fresh.prepare (96000.0, CutFilter::Type::lowCut);
    fresh.setParameters (true, 120.0, CutFilter::Slope::db24);

    EXPECT_EQ (run ([&] (float* d, int n) { reused.process (d, n); }),
               run ([&] (float* d, int n) { fresh.process (d, n); }));
}

TEST (CoefficientCache, DynamicBandFollowsSampleRateChange)
{
    DynamicBand::Settings s;
    s.enabled = true;
    s.freqHz = 2000.0;
    s.gainDb = 3.0;
    s.thresholdDb = -30.0;

    DynamicBand reused;
    reused.prepare (44100.0);
    reused.setSettings (s);
    auto side = noise (4096, 9);
    run ([&] (float* d, int n) { reused.process (d, side.data(), n); });

    reused.prepare (96000.0);
    reused.setSettings (s);
    DynamicBand fresh;
    fresh.prepare (96000.0);
    fresh.setSettings (s);

    auto sideA = noise (4096, 9), sideB = sideA;
    int posA = 0, posB = 0;
    const auto a = run ([&] (float* d, int n) { reused.process (d, sideA.data() + posA, n); posA += n; });
    const auto b = run ([&] (float* d, int n) { fresh.process (d, sideB.data() + posB, n); posB += n; });
    EXPECT_EQ (a, b);
    EXPECT_EQ (sideA, sideB);
}

TEST (CoefficientCache, DriveBusFocusFollowsSampleRateChange)
{
    DriveBus::Settings s;
    s.enabled = true;
    s.focusLowHz = 200.0;
    s.focusHighHz = 5000.0;

    DriveBus reused;
    reused.prepare (44100.0);
    reused.setSettings (s);
    run ([&] (float* d, int n) { reused.prepareInput (d, nullptr, n); });

    reused.prepare (96000.0);
    reused.setSettings (s);
    DriveBus fresh;
    fresh.prepare (96000.0);
    fresh.setSettings (s);

    EXPECT_EQ (run ([&] (float* d, int n) { reused.prepareInput (d, nullptr, n); }),
               run ([&] (float* d, int n) { fresh.prepareInput (d, nullptr, n); }));
}
