#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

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
    tone bank), a spectrum analyzer of the output, and draggable numbered
    nodes for the six tone bands. */
class CurveDisplay final : public juce::Component
{
public:
    /** editValues[i] is band i's Mid/Side edit switch, set when a split node is grabbed. */
    CurveDisplay (SpectraHarmoniqProcessor&, std::array<juce::Value, 6>& editValues);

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
    struct Node { int band; bool side; juce::Point<float> pos; };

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
