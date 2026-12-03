#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "../dsp/CutFilter.h"
#include "../dsp/ToneBank.h"

#include <array>
#include <optional>
#include <functional>

namespace sh
{
class SpectraHarmoniqProcessor;
}

namespace sh::ui
{

/** Vertical stereo peak meter with a peak-hold line. update() runs on the editor's timer. */
class LevelMeter final : public juce::Component
{
public:
    LevelMeter (juce::String caption, std::function<float (int)> takePeak);
    void update();
    void paint (juce::Graphics&) override;

private:
    juce::String caption;
    std::function<float (int)> takePeak;
    std::array<float, 2> level { -60.0f, -60.0f }, peak { -60.0f, -60.0f };
    std::array<int, 2> hold { 0, 0 };
};

/** The dynamic band's gain-change meter: centre line, blue up for lift, red down for cut. */
class GainChangeMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    GainChangeMeter (SpectraHarmoniqProcessor&, int band, juce::RangedAudioParameter& mode);
    void update();
    void paint (juce::Graphics&) override;

private:
    SpectraHarmoniqProcessor& processor;
    int band;
    juce::RangedAudioParameter& mode;
    float shown = 0.0f;
};

/** The hero display: Mid and Side response curves (the same maths as the
    tone bank), a spectrum analyzer of the output, and draggable nodes tagged
    S L LM HM P A for the tone bands and D1 D2 for the dynamic bands. Nodes
    of bands that are off are drawn grey. */
class CurveDisplay final : public juce::Component
{
public:
    /** The Mid/Side edit switches of the tone and dynamic bands, set when a split node is grabbed. */
    CurveDisplay (SpectraHarmoniqProcessor&, std::array<juce::Value, 6>& toneEdit, std::array<juce::Value, 2>& dynEdit);

    void update();   // timer: analyzer + repaint
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    /** Magnitude in dB of the static EQ (plus current dynamic gain) at f, for Mid (0) or Side (1). */
    double responseDb (int channel, double hz) const;

private:
    struct Node { int band; bool side; juce::Point<float> pos; };   // band 0-5 tone, 6-7 dynamic

    /** Every band's settings, read once, for drawing the curves. */
    struct Response
    {
        // Each band's core filter, set up exactly as the DSP runs it at the
        // current sample rate, so the curve is the digital response you hear.
        struct Band
        {
            bool dynamic = false;
            std::array<bool, 2> active { false, false };   // Mid, Side
            std::array<double, 2> gain { 1.0, 1.0 };
            std::array<dsp::Svf, 2> core {};
            std::array<dsp::Svf::Output, 2> output { dsp::Svf::Output::mixed, dsp::Svf::Output::mixed };
        };
        std::array<Band, 8> bands {};
        int numBands = 0;
        double sampleRate = 48000.0;
        bool lowCut = false, highCut = false;
        double lowCutFreq = 20.0, highCutFreq = 20000.0;
        dsp::CutFilter::Slope lowCutSlope = dsp::CutFilter::Slope::db12, highCutSlope = dsp::CutFilter::Slope::db12;

        double db (int channel, double hz) const;
    };
    Response snapshot() const;

    static bool isDynamic (int band) { return band >= 6; }
    static juce::String prefixOf (int band);
    juce::Value& editOf (int band);
    bool splitSide (const Node&) const;   // the node is the Side half of a split band
    std::vector<juce::RangedAudioParameter*> dragParams (const Node&) const;

    float xOf (double hz) const;
    double hzOf (float x) const;
    float yOf (double db) const;
    double dbOf (float y) const;
    float value (const juce::String& id) const;
    std::vector<Node> nodes() const;
    juce::RangedAudioParameter* param (const juce::String& id) const;
    void analyse();

    SpectraHarmoniqProcessor& processor;
    juce::AudioProcessorValueTreeState& apvts;
    std::array<juce::Value, 6>& edit;
    std::array<juce::Value, 2>& dynEdit;

    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder, numPoints = 200;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> ring = std::vector<float> (fftSize, 0.0f), work = std::vector<float> (fftSize * 2, 0.0f), incoming = std::vector<float> (8192, 0.0f);
    int ringPos = 0;
    std::array<float, numPoints> spectrum {};

    std::optional<Node> dragging;
    int hoverBand = -1;
};

} // namespace sh::ui
