#include "TestSignals.h"
#include "dsp/CutFilter.h"

#include <gtest/gtest.h>

using sh::dsp::CutFilter;

namespace
{
    double gainAt (CutFilter::Type type, CutFilter::Slope slope, double cutoff, double freq)
    {
        CutFilter filter;
        filter.prepare (48000.0, type);
        filter.setParameters (true, cutoff, slope);
        return sh::test::measureGainDb ([&] (float* d, int n) { filter.process (d, n); }, freq);
    }
}

TEST (CutFilter, ThreeDbDownAtCutoffForEverySlope)
{
    for (auto slope : { CutFilter::Slope::db6, CutFilter::Slope::db12, CutFilter::Slope::db18, CutFilter::Slope::db24 })
    {
        EXPECT_NEAR (gainAt (CutFilter::Type::lowCut, slope, 100, 100), -3.01, 0.1);
        EXPECT_NEAR (gainAt (CutFilter::Type::highCut, slope, 5000, 5000), -3.01, 0.15);
    }
}

TEST (CutFilter, SlopesAreRight)
{
    // One octave below the low cut, well into the stop band: about N*6 dB per octave.
    const double expected[] = { -6.99, -12.30, -18.13, -24.10 };
    int i = 0;
    for (auto slope : { CutFilter::Slope::db6, CutFilter::Slope::db12, CutFilter::Slope::db18, CutFilter::Slope::db24 })
        EXPECT_NEAR (gainAt (CutFilter::Type::lowCut, slope, 200, 100), expected[i++], 0.3);
}

TEST (CutFilter, PassesAudioWhenOff)
{
    CutFilter filter;
    filter.prepare (48000.0, CutFilter::Type::lowCut);
    filter.setParameters (false, 300, CutFilter::Slope::db24);
    std::vector<float> data { 0.1f, -0.5f, 0.9f, 0.0f };
    auto original = data;
    filter.process (data.data(), 4);
    EXPECT_EQ (data, original);
}
