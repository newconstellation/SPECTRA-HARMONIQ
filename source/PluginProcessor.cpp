#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace sh
{

namespace
{
    constexpr double rampSeconds = 0.02;
    constexpr int stateVersion = 1;
}

SpectraHarmoniqProcessor::SpectraHarmoniqProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createParameterLayout())
{
    auto raw = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };

    inputGain    = raw (ids::inputGain);
    outputGain   = raw (ids::outputGain);
    width        = raw (ids::width);
    lowCutOn     = raw (ids::lowCutOn);
    lowCutFreq   = raw (ids::lowCutFreq);
    lowCutSlope  = raw (ids::lowCutSlope);
    highCutOn    = raw (ids::highCutOn);
    highCutFreq  = raw (ids::highCutFreq);
    highCutSlope = raw (ids::highCutSlope);
    bypassParam  = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (ids::bypass));

    for (size_t i = 0; i < toneBands.size(); ++i)
    {
        const auto& def = toneBands[i];
        auto& p = bandParams[i];
        p.on        = raw (bandParamId (def, ids::on));
        p.shape     = raw (bandParamId (def, ids::shape));      // null when the band has a fixed shape
        p.freq      = raw (bandParamId (def, ids::freq));
        p.gain      = raw (bandParamId (def, ids::gain));
        p.bandwidth = raw (bandParamId (def, ids::bandwidth));  // null for the air shelf
        p.mode      = raw (bandParamId (def, ids::mode));
        p.sideFreq  = raw (bandParamId (def, ids::sideFreq));
        p.sideGain  = raw (bandParamId (def, ids::sideGain));
    }

    for (size_t i = 0; i < dynamicBands.size(); ++i)
    {
        const auto& def = dynamicBands[i];
        auto& p = dynamicParams[i];
        p.on        = raw (bandParamId (def, ids::on));
        p.shape     = raw (bandParamId (def, ids::shape));
        p.freq      = raw (bandParamId (def, ids::freq));
        p.gain      = raw (bandParamId (def, ids::gain));
        p.bandwidth = raw (bandParamId (def, ids::bandwidth));
        p.mode      = raw (bandParamId (def, ids::mode));
        p.sideFreq  = raw (bandParamId (def, ids::sideFreq));
        p.sideGain  = raw (bandParamId (def, ids::sideGain));
        p.threshold = raw (bandParamId (def, ids::threshold));
        p.ratio     = raw (bandParamId (def, ids::ratio));
        p.attack    = raw (bandParamId (def, ids::attack));
        p.release   = raw (bandParamId (def, ids::release));
        p.range     = raw (bandParamId (def, ids::range));
        p.detect    = raw (bandParamId (def, ids::detect));
    }
}

bool SpectraHarmoniqProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void SpectraHarmoniqProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    for (auto& bank : toneBanks)
        bank.prepare (sampleRate, static_cast<int> (toneBands.size()));

    for (auto& f : lowCuts)
        f.prepare (sampleRate, dsp::CutFilter::Type::lowCut);
    for (auto& f : highCuts)
        f.prepare (sampleRate, dsp::CutFilter::Type::highCut);
    for (auto& d : dynamicEqs)
        d.prepare (sampleRate);

    inputGainSmoothed.reset (sampleRate, rampSeconds);
    outputGainSmoothed.reset (sampleRate, rampSeconds);
    widthSmoothed.reset (sampleRate, rampSeconds);
    wetMix.reset (sampleRate, rampSeconds);

    inputGainSmoothed.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (inputGain->load()));
    outputGainSmoothed.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputGain->load()));
    widthSmoothed.setCurrentAndTargetValue (width->load() / 100.0f);
    wetMix.setCurrentAndTargetValue (bypassParam->get() ? 0.0f : 1.0f);

    dryBuffer.setSize (2, juce::jmax (1, samplesPerBlock));

    updateDspFromParameters();
    for (auto& bank : toneBanks)
        bank.snapToTargets();
}

void SpectraHarmoniqProcessor::reset()
{
    for (auto& bank : toneBanks)
        bank.reset();
    for (auto& f : lowCuts)
        f.reset();
    for (auto& f : highCuts)
        f.reset();
    for (auto& d : dynamicEqs)
        d.reset();
}

void SpectraHarmoniqProcessor::updateDspFromParameters()
{
    using Shape = dsp::ToneBank::Shape;

    for (size_t i = 0; i < toneBands.size(); ++i)
    {
        const auto& def = toneBands[i];
        const auto& p = bandParams[i];

        Shape shape = Shape::bell;
        if (def.shapeChoice == BandShapeChoice::highShelfOnly)
            shape = Shape::highShelf;
        else if (def.shapeChoice == BandShapeChoice::lowShelfOrBell && p.shape->load() < 0.5f)
            shape = Shape::lowShelf;

        const bool enabled = p.on->load() > 0.5f;
        const double bw = p.bandwidth != nullptr ? p.bandwidth->load() : 1.0;
        const auto mode = static_cast<BandMode> (juce::roundToInt (p.mode->load()));

        dsp::ToneBank::BandSettings mid { shape, p.freq->load(), p.gain->load(), bw, enabled };
        dsp::ToneBank::BandSettings side = mid;

        switch (mode)
        {
            case BandMode::stereo: break;
            case BandMode::mid:    side.gainDb = 0.0; break;
            case BandMode::side:   mid.gainDb = 0.0; break;
            case BandMode::split:
                side.freqHz = p.sideFreq->load();
                side.gainDb = p.sideGain->load();
                break;
        }

        toneBanks[0].setBand (static_cast<int> (i), mid);
        toneBanks[1].setBand (static_cast<int> (i), side);
    }

    for (size_t i = 0; i < dynamicBands.size(); ++i)
    {
        const auto& p = dynamicParams[i];
        using D = dsp::DynamicBand;
        D::Settings d;
        d.enabled = p.on->load() > 0.5f;
        d.shape = static_cast<D::Shape> (juce::roundToInt (p.shape->load()));
        d.mode = static_cast<D::Mode> (juce::roundToInt (p.mode->load()));
        d.detect = static_cast<D::Detect> (juce::roundToInt (p.detect->load()));
        d.freqHz = p.freq->load();
        d.sideFreqHz = p.sideFreq->load();
        d.gainDb = p.gain->load();
        d.sideGainDb = p.sideGain->load();
        d.bandwidthOctaves = p.bandwidth->load();
        d.thresholdDb = p.threshold->load();
        d.ratio = p.ratio->load();
        d.attackMs = p.attack->load();
        d.releaseMs = p.release->load();
        d.rangeDb = p.range->load();
        dynamicEqs[i].setSettings (d);
    }

    const auto lcSlope = static_cast<dsp::CutFilter::Slope> (juce::roundToInt (lowCutSlope->load()));
    const auto hcSlope = static_cast<dsp::CutFilter::Slope> (juce::roundToInt (highCutSlope->load()));
    for (auto& f : lowCuts)
        f.setParameters (lowCutOn->load() > 0.5f, lowCutFreq->load(), lcSlope);
    for (auto& f : highCuts)
        f.setParameters (highCutOn->load() > 0.5f, highCutFreq->load(), hcSlope);

    inputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (inputGain->load()));
    outputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (outputGain->load()));
    widthSmoothed.setTargetValue (width->load() / 100.0f);
    wetMix.setTargetValue (bypassParam->get() ? 0.0f : 1.0f);
}

void SpectraHarmoniqProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numIn = getTotalNumInputChannels();
    for (auto ch = numIn; ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    const auto numChannels = juce::jmin (numIn, 2);
    if (numChannels == 0 || buffer.getNumSamples() == 0)
        return;

    updateDspFromParameters();

    const bool stereo = numChannels == 2;
    const auto chunkSize = dryBuffer.getNumSamples();

    // Hosts may send a bigger block than promised: work in chunks, never allocate.
    for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
    {
        const auto n = juce::jmin (chunkSize, buffer.getNumSamples() - start);
        float* left = buffer.getWritePointer (0, start);
        float* right = stereo ? buffer.getWritePointer (1, start) : nullptr;

        for (int ch = 0; ch < numChannels; ++ch)
            dryBuffer.copyFrom (ch, 0, buffer, ch, start, n);

        // Input gain, then encode to Mid/Side in place (left = Mid, right = Side).
        for (int i = 0; i < n; ++i)
        {
            const auto g = inputGainSmoothed.getNextValue();
            if (stereo)
            {
                const auto l = left[i] * g, r = right[i] * g;
                left[i] = 0.5f * (l + r);
                right[i] = 0.5f * (l - r);
            }
            else
            {
                left[i] *= g;
            }
        }

        // Low cut -> parallel tone bank -> dynamic bands (series) -> high cut
        lowCuts[0].process (left, n);
        toneBanks[0].process (left, n);
        if (stereo)
        {
            lowCuts[1].process (right, n);
            toneBanks[1].process (right, n);
        }

        for (auto& d : dynamicEqs)
            d.process (left, right, n);

        highCuts[0].process (left, n);
        if (stereo)
            highCuts[1].process (right, n);

        // Width, decode, output gain, and soft bypass against the dry signal.
        const float* dryL = dryBuffer.getReadPointer (0);
        const float* dryR = stereo ? dryBuffer.getReadPointer (1) : nullptr;

        for (int i = 0; i < n; ++i)
        {
            const auto out = outputGainSmoothed.getNextValue();
            const auto wet = wetMix.getNextValue();
            const auto w = widthSmoothed.getNextValue();

            if (stereo)
            {
                const auto m = left[i], s = right[i] * w;
                left[i]  = wet * (m + s) * out + (1.0f - wet) * dryL[i];
                right[i] = wet * (m - s) * out + (1.0f - wet) * dryR[i];
            }
            else
            {
                left[i] = wet * left[i] * out + (1.0f - wet) * dryL[i];
            }
        }
    }
}

juce::AudioProcessorEditor* SpectraHarmoniqProcessor::createEditor()
{
    return new SpectraHarmoniqEditor (*this);
}

void SpectraHarmoniqProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", stateVersion, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SpectraHarmoniqProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));  // migrate on stateVersion here later
}

} // namespace sh

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new sh::SpectraHarmoniqProcessor();
}
