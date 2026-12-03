#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace sh
{

namespace
{
    constexpr double rampSeconds = 0.02;
    constexpr int stateVersion = 1;

    /** Raises a peak hold the UI resets with exchange(0). */
    void storePeak (std::atomic<float>& peak, float value) noexcept
    {
        auto current = peak.load (std::memory_order_relaxed);
        while (value > current && ! peak.compare_exchange_weak (current, value, std::memory_order_relaxed)) {}
    }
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
        p.driveSend = raw (bandParamId (def, ids::driveSend));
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
        p.sideThreshold = raw (bandParamId (def, ids::sideThreshold));
        p.ratio     = raw (bandParamId (def, ids::ratio));
        p.attack    = raw (bandParamId (def, ids::attack));
        p.release   = raw (bandParamId (def, ids::release));
        p.range     = raw (bandParamId (def, ids::range));
        p.detect    = raw (bandParamId (def, ids::detect));
    }

    driveParams.on        = raw (ids::driveOn);
    driveParams.source    = raw (ids::driveSource);
    driveParams.drive     = raw (ids::driveAmount);
    driveParams.character = raw (ids::driveCharacter);
    driveParams.tone      = raw (ids::driveTone);
    driveParams.focusLow  = raw (ids::driveFocusLow);
    driveParams.focusHigh = raw (ids::driveFocusHigh);
    driveParams.mix       = raw (ids::driveMix);
    driveParams.output    = raw (ids::driveOutput);
    driveParams.mode      = raw (ids::driveMode);
    driveParams.blend     = raw (ids::driveBlend);
    oversampling          = raw (ids::oversampling);

    colorParams.xfOn    = raw (ids::transformerOn);
    colorParams.xfDrive = raw (ids::transformerDrive);
    colorParams.xfFreq  = raw (ids::transformerFreq);
    colorParams.tdOn    = raw (ids::tiltDriveOn);
    colorParams.tdDrive = raw (ids::tiltDriveAmount);
    colorParams.tdTilt  = raw (ids::tiltDriveTilt);
    colorParams.tdChar  = raw (ids::tiltDriveChar);
    colorParams.tdMix   = raw (ids::tiltDriveMix);

    using OS = juce::dsp::Oversampling<float>;
    for (size_t design = 0; design < 2; ++design)
    {
        const bool maxQuality = design == 0;
        for (size_t i = 0; i < 2; ++i)
        {
            oversamplerSets[design][i] = std::make_unique<OS> (2, i + 1, OS::filterHalfBandFIREquiripple, maxQuality, true);
            tiltOversamplerSets[design][i] = std::make_unique<OS> (2, i + 1, OS::filterHalfBandFIREquiripple, maxQuality, true);
        }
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
    currentSampleRate = sampleRate;
    for (auto& f : soloFilters)
        f.reset();
    lastSolo = -1;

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

    const auto maxBlock = juce::jmax (1, samplesPerBlock);
    dryBuffer.setSize (2, maxBlock);
    busBuffer.setSize (2, maxBlock);
    tiltDryBuffer.setSize (2, maxBlock);

    driveBus.prepare (sampleRate);
    transformer.prepare (sampleRate);
    tiltDrive.prepare (sampleRate);

    int maxLatency = dsp::AnalogSaturator::LatencyPad::baseLatency (1);
    for (size_t design = 0; design < 2; ++design)
        for (size_t i = 0; i < 2; ++i)
        {
            for (auto* os : { oversamplerSets[design][i].get(), tiltOversamplerSets[design][i].get() })
            {
                os->initProcessing (static_cast<size_t> (maxBlock));
                os->reset();
            }
            maxLatency = juce::jmax (maxLatency, juce::roundToInt (oversamplerSets[design][i]->getLatencyInSamples())
                                                 + dsp::AnalogSaturator::LatencyPad::baseLatency (2 << i));
        }
    mainDelay.prepare (maxLatency);
    tiltDryDelay.prepare (maxLatency);
    dryDelay.prepare (2 * maxLatency);
    oversamplingIndex = -1;  // force updateLatency() to apply

    updateDspFromParameters();
    for (auto& bank : toneBanks)
        bank.snapToTargets();
    updateLatency();
}

void SpectraHarmoniqProcessor::updateLatency()
{
    const auto index = juce::jlimit (0, 2, juce::roundToInt (oversampling->load()));
    const auto design = oversamplingFilter.load();
    if (index == oversamplingIndex && design == activeFilter)
        return;

    oversamplingIndex = index;
    activeFilter = design;
    // The oversampler's latency plus the saturators' (anti-aliasing and its
    // pad: whole samples, see AnalogSaturator::LatencyPad).
    const auto factor = 1 << index;
    const auto latency = (index == 0 ? 0 : juce::roundToInt (busOversampler().getLatencyInSamples()))
                       + dsp::AnalogSaturator::LatencyPad::baseLatency (factor);
    mainDelay.setDelay (latency);
    tiltDryDelay.setDelay (latency);
    dryDelay.setDelay (2 * latency);

    // The saturators run at the oversampled rate; keep their time constants right.
    driveBus.setOversamplingFactor (factor);
    tiltDrive.setOversamplingFactor (factor);
    if (index > 0)
    {
        busOversampler().reset();
        tiltOversampler().reset();
    }
    setLatencySamples (2 * latency);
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
    driveBus.reset();
    transformer.reset();
    tiltDrive.reset();
    for (auto* sets : { &oversamplerSets, &tiltOversamplerSets })
        for (auto& set : *sets)
            for (auto& os : set)
                os->reset();
    mainDelay.reset();
    tiltDryDelay.reset();
    dryDelay.reset();
    for (auto& f : soloFilters)
        f.reset();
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

        // The send follows the band's mode: a Mid band only feeds the Mid bus, and so on.
        const auto send = enabled ? p.driveSend->load() / 100.0 : 0.0;
        toneBanks[0].setSendLevel (static_cast<int> (i), mode == BandMode::side ? 0.0 : send);
        toneBanks[1].setSendLevel (static_cast<int> (i), mode == BandMode::mid ? 0.0 : send);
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
        d.sideThresholdDb = p.sideThreshold->load();
        d.ratio = p.ratio->load();
        d.attackMs = p.attack->load();
        d.releaseMs = p.release->load();
        d.rangeDb = p.range->load();
        dynamicEqs[i].setSettings (d);
    }

    {
        using B = dsp::DriveBus;
        B::Settings b;
        b.enabled = driveParams.on->load() > 0.5f;
        b.source = static_cast<B::Source> (juce::roundToInt (driveParams.source->load()));
        b.character = static_cast<B::Character> (juce::roundToInt (driveParams.character->load()));
        b.mode = static_cast<B::Mode> (juce::roundToInt (driveParams.mode->load()));
        b.blend = static_cast<B::Blend> (juce::roundToInt (driveParams.blend->load()));
        b.driveDb = driveParams.drive->load();
        b.toneDb = driveParams.tone->load();
        b.focusLowHz = driveParams.focusLow->load();
        b.focusHighHz = driveParams.focusHigh->load();
        b.mix = driveParams.mix->load() / 100.0;
        b.outputDb = driveParams.output->load();
        driveBus.setSettings (b);
    }

    transformer.setSettings ({ colorParams.xfOn->load() > 0.5f, colorParams.xfDrive->load(), colorParams.xfFreq->load() });
    tiltDrive.setSettings ({ colorParams.tdOn->load() > 0.5f, colorParams.tdDrive->load(), colorParams.tdTilt->load(),
                             static_cast<dsp::DriveBus::Character> (juce::roundToInt (colorParams.tdChar->load())),
                             colorParams.tdMix->load() / 100.0 });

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
    updateLatency();

    const bool stereo = numChannels == 2;
    const auto chunkSize = dryBuffer.getNumSamples();

    // Fully bypassed, with the fade out finished: the output is the delayed
    // dry signal, exactly what the full path gives at wet = 0, so skip the
    // processing. On the way back the DSP starts from clean state under the
    // 20 ms fade in (dynamics and tube sag start from rest, as on a fresh insert).
    if (bypassParam->get() && wetMix.getCurrentValue() <= 0.0f && ! wetMix.isSmoothing())
    {
        processBypassed (buffer, numChannels);
        return;
    }
    if (suspended)
    {
        resetProcessingPath();
        suspended = false;
    }

    // Hosts may send a bigger block than promised: work in chunks, never allocate.
    for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
    {
        const auto n = juce::jmin (chunkSize, buffer.getNumSamples() - start);
        float* left = buffer.getWritePointer (0, start);
        float* right = stereo ? buffer.getWritePointer (1, start) : nullptr;

        for (int ch = 0; ch < numChannels; ++ch)
            dryBuffer.copyFrom (ch, 0, buffer, ch, start, n);

        // Input gain, input transformer (L/R), then encode to Mid/Side in place (left = Mid, right = Side).
        float inPeakL = 0.0f, inPeakR = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const auto g = inputGainSmoothed.getNextValue();
            left[i] *= g;
            inPeakL = juce::jmax (inPeakL, std::abs (left[i]));
            if (stereo)
            {
                right[i] *= g;
                inPeakR = juce::jmax (inPeakR, std::abs (right[i]));
            }
        }
        storePeak (inputPeaks[0], inPeakL);
        storePeak (inputPeaks[1], stereo ? inPeakR : inPeakL);

        transformer.process (0, left, n);
        if (stereo)
            transformer.process (1, right, n);

        if (stereo)
        {
            for (int i = 0; i < n; ++i)
            {
                const auto l = left[i], r = right[i];
                left[i] = 0.5f * (l + r);
                right[i] = 0.5f * (l - r);
            }
        }

        // Low cut -> parallel tone bank -> dynamic bands (series) -> + drive bus -> high cut
        const bool busActive = driveBus.isActive();
        const bool useSends = busActive && driveBus.getSource() == dsp::DriveBus::Source::bandSends;
        float* busM = busBuffer.getWritePointer (0);
        float* busS = stereo ? busBuffer.getWritePointer (1) : nullptr;
        if (useSends)
            busBuffer.clear (0, n);  // all channels

        lowCuts[0].process (left, n);
        toneBanks[0].process (left, n, useSends ? busM : nullptr);
        if (stereo)
        {
            lowCuts[1].process (right, n);
            toneBanks[1].process (right, n, useSends ? busS : nullptr);
        }

        for (auto& d : dynamicEqs)
            d.process (left, right, n, nullptr, nullptr);

        if (busActive && ! useSends)
        {
            busBuffer.copyFrom (0, 0, left, n);
            if (stereo)
                busBuffer.copyFrom (1, 0, right, n);
        }

        // The main path waits for the oversampled bus so they blend in time.
        mainDelay.process (0, left, n);
        if (stereo)
            mainDelay.process (1, right, n);

        if (busActive)
        {
            processDriveBus (busM, busS, n);
            juce::FloatVectorOperations::add (left, busM, n);
            if (stereo)
                juce::FloatVectorOperations::add (right, busS, n);
        }

        highCuts[0].process (left, n);
        if (stereo)
            highCuts[1].process (right, n);

        // Width and decode back to L/R.
        if (stereo)
        {
            for (int i = 0; i < n; ++i)
            {
                const auto m = left[i], s = right[i] * widthSmoothed.getNextValue();
                left[i] = m + s;
                right[i] = m - s;
            }
        }

        processTiltDrive (left, right, n);

        // Output gain and soft bypass against the (latency-aligned) dry signal.
        dryDelay.process (0, dryBuffer.getWritePointer (0), n);
        if (stereo)
            dryDelay.process (1, dryBuffer.getWritePointer (1), n);
        const float* dryL = dryBuffer.getReadPointer (0);
        const float* dryR = stereo ? dryBuffer.getReadPointer (1) : nullptr;

        for (int i = 0; i < n; ++i)
        {
            const auto out = outputGainSmoothed.getNextValue();
            const auto wet = wetMix.getNextValue();
            left[i] = wet * left[i] * out + (1.0f - wet) * dryL[i];
            if (stereo)
                right[i] = wet * right[i] * out + (1.0f - wet) * dryR[i];
        }

        const auto solo = soloBand.load();
        if (solo >= 0 && solo < static_cast<int> (toneBands.size()) && ! bypassParam->get())
            processSolo (solo, left, right, dryL, dryR, n);
        else
            lastSolo = -1;

        float outPeakL = 0.0f, outPeakR = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            outPeakL = juce::jmax (outPeakL, std::abs (left[i]));
            if (stereo)
                outPeakR = juce::jmax (outPeakR, std::abs (right[i]));
        }
        storePeak (outputPeaks[0], outPeakL);
        storePeak (outputPeaks[1], stereo ? outPeakR : outPeakL);
        pushAnalyzer (left, right, n);
    }
}

void SpectraHarmoniqProcessor::resetProcessingPath() noexcept
{
    // Everything but the dry path, which kept running while bypassed.
    for (auto& bank : toneBanks)
    {
        bank.reset();
        bank.snapToTargets();
    }
    for (auto& f : lowCuts)
        f.reset();
    for (auto& f : highCuts)
        f.reset();
    for (auto& d : dynamicEqs)
        d.reset();
    driveBus.reset();
    transformer.reset();
    tiltDrive.reset();
    if (oversamplingIndex > 0)
    {
        busOversampler().reset();
        tiltOversampler().reset();
    }
    mainDelay.reset();
    tiltDryDelay.reset();
}

void SpectraHarmoniqProcessor::processBypassed (juce::AudioBuffer<float>& buffer, int numChannels) noexcept
{
    suspended = true;
    lastSolo = -1;
    const auto numSamples = buffer.getNumSamples();
    auto peakOf = [numSamples] (const float* d)
    {
        const auto range = juce::FloatVectorOperations::findMinAndMax (d, numSamples);
        return juce::jmax (range.getEnd(), -range.getStart());
    };

    // The input meter shows the input after the input gain, as when processing.
    const auto inGain = inputGainSmoothed.getCurrentValue();
    const auto inL = peakOf (buffer.getReadPointer (0));
    const auto inR = numChannels > 1 ? peakOf (buffer.getReadPointer (1)) : inL;
    storePeak (inputPeaks[0], inL * inGain);
    storePeak (inputPeaks[1], inR * inGain);

    // Keep the smoothers in step with the parameters.
    inputGainSmoothed.skip (numSamples);
    outputGainSmoothed.skip (numSamples);
    widthSmoothed.skip (numSamples);

    for (int ch = 0; ch < numChannels; ++ch)
        dryDelay.process (ch, buffer.getWritePointer (ch), numSamples);

    const float* left = buffer.getReadPointer (0);
    const float* right = numChannels > 1 ? buffer.getReadPointer (1) : nullptr;
    const auto outL = peakOf (left);
    storePeak (outputPeaks[0], outL);
    storePeak (outputPeaks[1], right != nullptr ? peakOf (right) : outL);
    pushAnalyzer (left, right, numSamples);
}

void SpectraHarmoniqProcessor::processSolo (int band, float* left, float* right,
                                            const float* dryL, const float* dryR, int numSamples) noexcept
{
    // Monitor: the band's own filter core on the (latency-aligned) input, in the
    // band's part of the image. Boost or cut, you hear the region it works on.
    const auto& def = toneBands[static_cast<size_t> (band)];
    const auto& p = bandParams[static_cast<size_t> (band)];
    const auto mode = static_cast<BandMode> (juce::roundToInt (p.mode->load()));

    auto output = dsp::Svf::Output::bandPassUnityPeak;
    double q = dsp::ToneBank::bandwidthToQ (p.bandwidth != nullptr ? p.bandwidth->load() : 1.0);
    if (def.shapeChoice == BandShapeChoice::highShelfOnly)
    {
        output = dsp::Svf::Output::highPass;
        q = 0.7071067811865476;
    }
    else if (def.shapeChoice == BandShapeChoice::lowShelfOrBell && p.shape->load() < 0.5f)
    {
        output = dsp::Svf::Output::lowPass;
        q = 0.7071067811865476;
    }

    if (band != lastSolo)
    {
        for (auto& f : soloFilters)
            f.reset();
        lastSolo = band;
    }

    const auto midFreq = static_cast<double> (p.freq->load());
    const auto sideFreq = mode == BandMode::split ? static_cast<double> (p.sideFreq->load()) : midFreq;
    soloFilters[0].setCoefficients (midFreq, q, currentSampleRate);
    soloFilters[1].setCoefficients (sideFreq, q, currentSampleRate);
    const auto midOn = mode != BandMode::side ? 1.0 : 0.0;
    const auto sideOn = mode != BandMode::mid ? 1.0 : 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        if (right == nullptr)
        {
            left[i] = static_cast<float> (soloFilters[0].process (dryL[i], output));
            continue;
        }
        const auto m = 0.5 * (dryL[i] + dryR[i]), s = 0.5 * (dryL[i] - dryR[i]);
        const auto fm = midOn * soloFilters[0].process (m, output);
        const auto fs = sideOn * soloFilters[1].process (s, output);
        left[i] = static_cast<float> (fm + fs);
        right[i] = static_cast<float> (fm - fs);
    }
}

void SpectraHarmoniqProcessor::pushAnalyzer (const float* left, const float* right, int numSamples) noexcept
{
    // Drop samples when the editor isn't reading: the FIFO never blocks or allocates.
    const auto scope = analyzerFifo.write (juce::jmin (numSamples, analyzerFifo.getFreeSpace()));
    auto write = [&] (int start, int size, int offset)
    {
        for (int i = 0; i < size; ++i)
        {
            const auto s = offset + i;
            analyzerData[static_cast<size_t> (start + i)] = right != nullptr ? 0.5f * (left[s] + right[s]) : left[s];
        }
    };
    write (scope.startIndex1, scope.blockSize1, 0);
    write (scope.startIndex2, scope.blockSize2, scope.blockSize1);
}

int SpectraHarmoniqProcessor::readAnalyzer (float* dest, int maxSamples) noexcept
{
    const auto scope = analyzerFifo.read (juce::jmin (maxSamples, analyzerFifo.getNumReady()));
    std::copy_n (analyzerData.data() + scope.startIndex1, scope.blockSize1, dest);
    std::copy_n (analyzerData.data() + scope.startIndex2, scope.blockSize2, dest + scope.blockSize1);
    return scope.blockSize1 + scope.blockSize2;
}

void SpectraHarmoniqProcessor::processTiltDrive (float* left, float* right, int numSamples)
{
    // Off, with no oversampler latency to match: the signal passes as it is.
    if (! tiltDrive.isActive() && tiltDryDelay.getDelay() == 0)
        return;

    // The pre-tilt signal, delayed to match the oversampler: the dry side of
    // the Mix, and the whole output when the stage is off (constant latency).
    const auto numCh = right != nullptr ? 2 : 1;
    float* io[2] = { left, right };
    for (int ch = 0; ch < numCh; ++ch)
    {
        tiltDryBuffer.copyFrom (ch, 0, io[ch], numSamples);
        tiltDryDelay.process (ch, tiltDryBuffer.getWritePointer (ch), numSamples);
    }

    if (! tiltDrive.isActive())
    {
        for (int ch = 0; ch < numCh; ++ch)
            juce::FloatVectorOperations::copy (io[ch], tiltDryBuffer.getReadPointer (ch), numSamples);
        return;
    }

    for (int ch = 0; ch < numCh; ++ch)
        tiltDrive.preTilt (ch, io[ch], numSamples);

    if (oversamplingIndex == 0)
    {
        for (int ch = 0; ch < numCh; ++ch)
            tiltDrive.saturate (ch, io[ch], numSamples);
    }
    else
    {
        juce::dsp::AudioBlock<float> block (io, static_cast<size_t> (numCh), static_cast<size_t> (numSamples));
        auto& os = tiltOversampler();
        auto up = os.processSamplesUp (block);
        for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
            tiltDrive.saturate (static_cast<int> (ch), up.getChannelPointer (ch), static_cast<int> (up.getNumSamples()));
        os.processSamplesDown (block);
    }

    for (int ch = 0; ch < numCh; ++ch)
        tiltDrive.postTilt (ch, io[ch], tiltDryBuffer.getReadPointer (ch), numSamples);
}

void SpectraHarmoniqProcessor::processDriveBus (float* busMid, float* busSide, int numSamples)
{
    driveBus.prepareInput (busMid, busSide, numSamples);

    if (oversamplingIndex == 0)
    {
        driveBus.saturate (busMid, busSide, numSamples);
    }
    else
    {
        float* channels[2] = { busMid, busSide };
        juce::dsp::AudioBlock<float> block (channels, busSide != nullptr ? 2u : 1u, static_cast<size_t> (numSamples));
        auto& os = busOversampler();
        auto up = os.processSamplesUp (block);
        driveBus.saturate (up.getChannelPointer (0),
                           up.getNumChannels() > 1 ? up.getChannelPointer (1) : nullptr,
                           static_cast<int> (up.getNumSamples()));
        os.processSamplesDown (block);
    }

    driveBus.finishOutput (busMid, busSide, numSamples);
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
        {
            // Sessions saved before the dynamic bands had a Side threshold:
            // start the Side threshold where the shared one was.
            for (const auto& def : dynamicBands)
            {
                const auto thresholdId = bandParamId (def, ids::threshold), sideId = bandParamId (def, ids::sideThreshold);
                if (xml->getChildByAttribute ("id", sideId) == nullptr)
                    if (auto* shared = xml->getChildByAttribute ("id", thresholdId))
                    {
                        auto* param = xml->createNewChildElement ("PARAM");
                        param->setAttribute ("id", sideId);
                        param->setAttribute ("value", shared->getDoubleAttribute ("value"));
                    }
            }
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
        }
}

} // namespace sh

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new sh::SpectraHarmoniqProcessor();
}
