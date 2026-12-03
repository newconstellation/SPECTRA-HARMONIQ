// Renders the whole processor through a set of scenarios and reports the
// time taken per second of audio (CPU load at the given sample rate).
//
//   sh_bench [output.raw] [scenario number]
//
// With an output path, the rendered audio of every scenario is written there
// as raw 32-bit floats, so two builds can be compared sample for sample.
// Not part of ctest: timing depends on the machine.

#include "PluginProcessor.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <numbers>
#include <vector>

using sh::SpectraHarmoniqProcessor;

namespace
{
    constexpr double fs = 48000.0;
    constexpr int blockSize = 256;
    constexpr int seconds = 20;

    void set (SpectraHarmoniqProcessor& p, const juce::String& id, float value)
    {
        if (auto* param = p.apvts.getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (value));
        else
            std::fprintf (stderr, "unknown parameter %s\n", id.toRawUTF8());
    }

    struct Scenario
    {
        const char* name;
        std::function<void (SpectraHarmoniqProcessor&)> setup;
        std::function<void (SpectraHarmoniqProcessor&, int block)> automate;  // may be empty
    };

    void typical (SpectraHarmoniqProcessor& p)
    {
        set (p, "sub_gain", 3.0f);
        set (p, "low_gain", -2.0f);
        set (p, "lmid_gain", -3.0f);
        set (p, "hmid_gain", 2.0f);
        set (p, "hmid_mode", 3.0f);
        set (p, "hmid_sgain", 4.0f);
        set (p, "pres_gain", 3.0f);
        set (p, "air_gain", 4.0f);
        set (p, "air_mode", 2.0f);
        set (p, "lc_on", 1.0f);
        set (p, "lc_slope", 3.0f);
        set (p, "lc_freq", 30.0f);
        set (p, "hc_on", 1.0f);
        set (p, "hc_freq", 18000.0f);
        set (p, "dyn1_on", 1.0f);
        set (p, "dyn1_thresh", -30.0f);
        set (p, "dyn2_on", 1.0f);
        set (p, "dyn2_mode", 3.0f);
        set (p, "dyn2_range", 4.0f);
        set (p, "dyn2_thresh", -40.0f);
        set (p, "dyn2_sthresh", -36.0f);
        set (p, "width", 120.0f);
    }

    void colour (SpectraHarmoniqProcessor& p, int os, int character)
    {
        set (p, "os", (float) os);
        set (p, "drv_on", 1.0f);
        set (p, "drv_drive", 12.0f);
        set (p, "drv_char", (float) character);
        set (p, "drv_mix", 40.0f);
        set (p, "xf_on", 1.0f);
        set (p, "td_on", 1.0f);
        set (p, "td_drive", 8.0f);
        set (p, "td_tilt", 3.0f);
        set (p, "td_char", (float) ((character + 1) % 3));
    }

    std::vector<Scenario> scenarios()
    {
        return {
            { "defaults (2x)", [] (auto&) {}, {} },
            { "defaults (1x)", [] (auto& p) { set (p, "os", 0.0f); }, {} },
            { "tone bank + dynamics + cuts", typical, {} },
            { "everything, tape bus, 2x", [] (auto& p) { typical (p); colour (p, 1, 0); }, {} },
            { "everything, tube bus, 4x", [] (auto& p) { typical (p); colour (p, 2, 1); }, {} },
            { "everything, iron sends, 4x", [] (auto& p)
              {
                  typical (p); colour (p, 2, 2);
                  set (p, "drv_source", 1.0f);
                  set (p, "lmid_drive", 50.0f);
                  set (p, "pres_drive", 70.0f);
                  set (p, "drv_blend", 1.0f);
                  set (p, "drv_lo", 80.0f);
                  set (p, "drv_hi", 9000.0f);
              }, {} },
            { "automation sweeps", [] (auto& p) { typical (p); colour (p, 1, 0); },
              [] (auto& p, int block)
              {
                  const auto t = (float) block / 200.0f;
                  set (p, "lmid_freq", 400.0f * std::exp2 (std::sin (t)));
                  set (p, "pres_gain", 6.0f * std::sin (1.3f * t));
                  set (p, "lc_freq", 40.0f + 30.0f * std::sin (0.7f * t));
                  set (p, "dyn1_freq", 250.0f * std::exp2 (std::sin (0.9f * t)));
                  set (p, "drv_drive", 12.0f + 6.0f * std::sin (0.5f * t));
                  if (block % 1500 == 750) set (p, "low_on", 0.0f);
                  if (block % 1500 == 0)   set (p, "low_on", 1.0f);
              } },
            { "bypassed (everything on)", [] (auto& p) { typical (p); colour (p, 2, 1); set (p, "bypass", 1.0f); }, {} },
            { "bypass toggling", [] (auto& p) { typical (p); colour (p, 1, 0); },
              [] (auto& p, int block)
              {
                  if (block % 600 == 300) set (p, "bypass", 1.0f);
                  if (block % 600 == 0)   set (p, "bypass", 0.0f);
              } },
        };
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    std::ofstream out;
    if (argc > 1 && std::string (argv[1]) != "-")
        out.open (argv[1], std::ios::binary);

    const int numBlocks = (int) (seconds * fs) / blockSize;

    // Programme-like input: decorrelated noise plus a few sines, with level changes.
    juce::AudioBuffer<float> source (2, numBlocks * blockSize);
    juce::Random rng (7);
    double lp[2] = { 0, 0 };
    for (int i = 0; i < source.getNumSamples(); ++i)
    {
        const auto env = 0.5 + 0.5 * std::sin (2.0 * std::numbers::pi * 0.25 * i / fs);
        for (int ch = 0; ch < 2; ++ch)
        {
            lp[ch] += 0.05 * ((rng.nextDouble() * 2.0 - 1.0) - lp[ch]);
            const auto tones = 0.3 * std::sin (2.0 * std::numbers::pi * 110.0 * i / fs)
                             + 0.1 * std::sin (2.0 * std::numbers::pi * (ch == 0 ? 2500.0 : 2510.0) * i / fs);
            source.setSample (ch, i, (float) (env * (tones + 0.8 * lp[ch]) + 0.02 * (rng.nextDouble() - 0.5)));
        }
    }

    const int only = argc > 2 ? std::atoi (argv[2]) : -1;
    std::printf ("%-30s %10s %10s\n", "scenario", "ms/s audio", "% of 1 core");
    const auto list = scenarios();
    for (int index = 0; index < (int) list.size(); ++index)
    {
        if (only >= 0 && index != only)
            continue;
        const auto& s = list[(size_t) index];
        SpectraHarmoniqProcessor p;
        s.setup (p);
        p.prepareToPlay (fs, blockSize);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double elapsed = 0.0;
        for (int b = 0; b < numBlocks; ++b)
        {
            if (s.automate)
                s.automate (p, b);
            for (int ch = 0; ch < 2; ++ch)
                buffer.copyFrom (ch, 0, source, ch, b * blockSize, blockSize);

            const auto t0 = std::chrono::steady_clock::now();
            p.processBlock (buffer, midi);
            elapsed += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();

            if (out.is_open())
                for (int ch = 0; ch < 2; ++ch)
                    out.write (reinterpret_cast<const char*> (buffer.getReadPointer (ch)), blockSize * (std::streamsize) sizeof (float));
        }
        const auto msPerSecond = 1000.0 * elapsed / seconds;
        std::printf ("%-30s %10.2f %10.2f\n", s.name, msPerSecond, msPerSecond / 10.0);
    }
    return 0;
}
