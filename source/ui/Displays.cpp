#include "Displays.h"
#include "Theme.h"
#include "../PluginProcessor.h"

#include <complex>

namespace sh::ui
{

namespace
{
    constexpr double fMin = 20.0, fMax = 20000.0, dbRange = 15.0;
    constexpr float meterFloorDb = -60.0f;
    using C = std::complex<double>;
}

// ---------------------------------------------------------------- LevelMeter

LevelMeter::LevelMeter (juce::String c, std::function<float (int)> take)
    : caption (std::move (c)), takePeak (std::move (take))
{
    setInterceptsMouseClicks (false, false);
}

void LevelMeter::update()
{
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto db = juce::Decibels::gainToDecibels (takePeak (ch), meterFloorDb);
        auto& l = level[(size_t) ch];
        l += (db - l) * (db > l ? 0.5f : 0.12f);
        auto& p = peak[(size_t) ch];
        if (l > p) { p = l; hold[(size_t) ch] = 40; }
        else if (--hold[(size_t) ch] < 0) p -= 0.6f;
    }
    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (colours::screen);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);

    auto inner = r.reduced (4.0f).withTrimmedBottom (14.0f);
    const auto barW = (inner.getWidth() - 3.0f) / 2.0f;
    for (int ch = 0; ch < 2; ++ch)
    {
        const juce::Rectangle<float> bar { inner.getX() + (float) ch * (barW + 3.0f), inner.getY(), barW, inner.getHeight() };
        g.setColour (juce::Colour (0xff0f1114));
        g.fillRect (bar);

        const auto norm = [&] (float db) { return juce::jlimit (0.0f, 1.0f, (db - meterFloorDb) / -meterFloorDb); };
        juce::ColourGradient grad (juce::Colour (0xff3a8f6a), 0, bar.getBottom(), colours::cut, 0, bar.getY(), false);
        grad.addColour (0.65, juce::Colour (0xff7fd08f));
        grad.addColour (0.85, colours::amber);
        g.setGradientFill (grad);
        const auto h = bar.getHeight() * norm (level[(size_t) ch]);
        g.fillRect (bar.withTop (bar.getBottom() - h));

        g.setColour (juce::Colour (0xffe9eef4));
        const auto py = bar.getBottom() - bar.getHeight() * norm (peak[(size_t) ch]);
        g.fillRect (bar.getX(), juce::jmin (py, bar.getBottom() - 2.0f), bar.getWidth(), 2.0f);
    }

    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (9.0f));
    drawSpaced (g, caption, r.removeFromBottom (15.0f), juce::Justification::centred, 0.14f);
}

// ---------------------------------------------------------------- GainChangeMeter

GainChangeMeter::GainChangeMeter (SpectraHarmoniqProcessor& p, int b, juce::RangedAudioParameter& m)
    : processor (p), band (b), mode (m)
{
    setTooltip ("Gain change");
}

void GainChangeMeter::update()
{
    const auto modeIndex = juce::roundToInt (mode.convertFrom0to1 (mode.getValue()));
    const auto midDb = processor.getDynamicGainDb (band, 0), sideDb = processor.getDynamicGainDb (band, 1);
    const auto db = modeIndex == 2 ? sideDb : (modeIndex == 3 && std::abs (sideDb) > std::abs (midDb) ? sideDb : midDb);
    if (std::abs (db - shown) > 0.01f)
    {
        shown = db;
        repaint();
    }
}

void GainChangeMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (colours::screen);
    g.fillRoundedRectangle (r, 2.0f);
    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (r.reduced (0.5f), 2.0f, 1.0f);

    const auto mid = r.getCentreY();
    const auto h = juce::jmin (1.0f, std::abs (shown) / 18.0f) * r.getHeight() * 0.5f;
    g.setColour (shown < 0.0f ? colours::cut : colours::boost);
    g.fillRect (r.reduced (1.0f, 0.0f).withY (shown < 0.0f ? mid : mid - h).withHeight (h));
    g.setColour (colours::inkFaint);
    g.fillRect (r.getX(), mid, r.getWidth(), 1.0f);
}

// ---------------------------------------------------------------- CurveDisplay

CurveDisplay::CurveDisplay (SpectraHarmoniqProcessor& p, std::array<juce::Value, 6>& e, std::array<juce::Value, 2>& d)
    : processor (p), apvts (p.apvts), edit (e), dynEdit (d)
{
    spectrum.fill (-90.0f);
}

juce::String CurveDisplay::prefixOf (int band)
{
    return isDynamic (band) ? dynamicBands[(size_t) (band - 6)].prefix : toneBands[(size_t) band].prefix;
}

juce::Value& CurveDisplay::editOf (int band)
{
    return isDynamic (band) ? dynEdit[(size_t) (band - 6)] : edit[(size_t) band];
}

bool CurveDisplay::splitSide (const Node& n) const
{
    return n.side && juce::roundToInt (value (prefixOf (n.band) + "_" + ids::mode)) == 3;
}

juce::RangedAudioParameter* CurveDisplay::param (const juce::String& id) const { return apvts.getParameter (id); }
float CurveDisplay::value (const juce::String& id) const
{
    auto* v = apvts.getRawParameterValue (id);
    return v != nullptr ? v->load() : 0.0f;
}

float CurveDisplay::xOf (double hz) const { return (float) (std::log (hz / fMin) / std::log (fMax / fMin) * getWidth()); }
double CurveDisplay::hzOf (float x) const { return fMin * std::pow (fMax / fMin, (double) x / getWidth()); }
float CurveDisplay::yOf (double db) const { return (float) (getHeight() * 0.5 - db / dbRange * (getHeight() * 0.5 - 18.0)); }
double CurveDisplay::dbOf (float y) const { return (getHeight() * 0.5 - y) / (getHeight() * 0.5 - 18.0) * dbRange; }

CurveDisplay::Response CurveDisplay::snapshot() const
{
    // Read every parameter once per paint, and set up each band's filter the
    // way the DSP does, at the session's sample rate: the curve shows the
    // digital response, including how the top octave behaves at 44.1/48 kHz.
    using Shape = dsp::ToneBank::Shape;
    Response r;
    r.sampleRate = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 48000.0;
    const auto fs = r.sampleRate;

    for (const auto& def : toneBands)
    {
        auto id = [&def] (const char* s) { return bandParamId (def, s); };
        if (value (id (ids::on)) < 0.5f)
            continue;
        const auto mode = juce::roundToInt (value (id (ids::mode)));

        auto shape = Shape::bell;
        if (def.shapeChoice == BandShapeChoice::highShelfOnly) shape = Shape::highShelf;
        else if (def.shapeChoice == BandShapeChoice::lowShelfOrBell && value (id (ids::shape)) < 0.5f) shape = Shape::lowShelf;
        const auto q = shape == Shape::bell ? dsp::ToneBank::bandwidthToQ (value (id (ids::bandwidth))) : 0.7071067811865476;

        auto& b = r.bands[(size_t) r.numBands++];
        b.dynamic = false;
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto c = (size_t) channel;
            b.active[c] = ! ((channel == 1 && mode == 1) || (channel == 0 && mode == 2));
            const bool sideSettings = channel == 1 && mode == 3;
            const double f0 = value (id (sideSettings ? ids::sideFreq : ids::freq));
            const double gainDb = value (id (sideSettings ? ids::sideGain : ids::gain));
            b.gain[c] = juce::Decibels::decibelsToGain (gainDb);
            b.output[c] = dsp::ToneBank::designCore (shape, f0, q, b.gain[c], fs, b.core[c]);
        }
    }

    for (size_t i = 0; i < dynamicBands.size(); ++i)
    {
        const auto& def = dynamicBands[i];
        auto id = [&def] (const char* s) { return bandParamId (def, s); };
        if (value (id (ids::on)) < 0.5f)
            continue;
        const auto mode = juce::roundToInt (value (id (ids::mode)));
        const auto shape = static_cast<Shape> (juce::roundToInt (value (id (ids::shape))));
        const auto q = shape == Shape::bell ? dsp::ToneBank::bandwidthToQ (value (id (ids::bandwidth))) : 0.7071067811865476;
        const auto output = shape == Shape::lowShelf ? dsp::Svf::Output::lowPass
                          : shape == Shape::highShelf ? dsp::Svf::Output::highPass
                                                      : dsp::Svf::Output::bandPassUnityPeak;

        auto& b = r.bands[(size_t) r.numBands++];
        b.dynamic = true;
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto c = (size_t) channel;
            b.active[c] = ! ((channel == 1 && mode == 1) || (channel == 0 && mode == 2));
            const bool sideSettings = channel == 1 && mode == 3;
            const auto gainDb = value (id (sideSettings ? ids::sideGain : ids::gain)) + processor.getDynamicGainDb ((int) i, channel);
            b.gain[c] = juce::Decibels::decibelsToGain ((double) gainDb);
            b.core[c].setCoefficients (value (id (sideSettings ? ids::sideFreq : ids::freq)), q, fs);
            b.output[c] = output;
        }
    }

    using Slope = dsp::CutFilter::Slope;
    r.lowCut = value (ids::lowCutOn) > 0.5f;
    r.lowCutFreq = value (ids::lowCutFreq);
    r.lowCutSlope = static_cast<Slope> (juce::jlimit (0, 3, juce::roundToInt (value (ids::lowCutSlope))));
    r.highCut = value (ids::highCutOn) > 0.5f;
    r.highCutFreq = value (ids::highCutFreq);
    r.highCutSlope = static_cast<Slope> (juce::jlimit (0, 3, juce::roundToInt (value (ids::highCutSlope))));
    return r;
}

double CurveDisplay::Response::db (int channel, double f) const
{
    if (f >= 0.5 * sampleRate)
        f = 0.4999 * sampleRate;   // nothing to show past Nyquist

    C forward = 1.0, feedback = 1.0;
    double dynamicMag = 1.0;
    const auto c = (size_t) channel;

    // Tone bands sum in parallel (boosts forward, cuts in feedback); the
    // dynamic bands are in series after them.
    for (int i = 0; i < numBands; ++i)
    {
        const auto& b = bands[(size_t) i];
        if (! b.active[c])
            continue;
        const auto G = b.gain[c];
        const auto k = b.core[c].response (b.output[c], f, sampleRate);
        if (b.dynamic)
            dynamicMag *= std::abs (1.0 + (G - 1.0) * k);
        else if (G >= 1.0)
            forward += (G - 1.0) * k;
        else
            feedback += (1.0 / G - 1.0) * k;
    }
    auto mag = std::abs (forward) / std::abs (feedback);
    mag *= dynamicMag;

    using Type = dsp::CutFilter::Type;
    if (lowCut)
        mag *= dsp::CutFilter::magnitude (Type::lowCut, lowCutSlope, lowCutFreq, sampleRate, f);
    if (highCut)
        mag *= dsp::CutFilter::magnitude (Type::highCut, highCutSlope, highCutFreq, sampleRate, f);

    return 20.0 * std::log10 (juce::jmax (mag, 1.0e-6));
}

double CurveDisplay::responseDb (int channel, double f) const
{
    return snapshot().db (channel, f);
}

void CurveDisplay::analyse()
{
    const auto n = processor.readAnalyzer (incoming.data(), (int) incoming.size());
    for (int i = 0; i < n; ++i)
    {
        ring[(size_t) ringPos] = incoming[(size_t) i];
        ringPos = (ringPos + 1) % fftSize;
    }

    std::fill (work.begin(), work.end(), 0.0f);
    for (int i = 0; i < fftSize; ++i)
        work[(size_t) i] = ring[(size_t) ((ringPos + i) % fftSize)];
    window.multiplyWithWindowingTable (work.data(), fftSize);
    fft.performFrequencyOnlyForwardTransform (work.data(), true);

    const auto sr = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 48000.0;
    for (int p = 0; p < numPoints; ++p)
    {
        const auto f = fMin * std::pow (fMax / fMin, (double) p / (numPoints - 1));
        const auto bin = f / sr * fftSize;
        const auto lo = juce::jlimit (1, fftSize / 2 - 1, (int) bin);
        const auto frac = (float) juce::jlimit (0.0, 1.0, bin - lo);
        const auto m = work[(size_t) lo] * (1.0f - frac) + work[(size_t) lo + 1] * frac;
        // Hann gain is 0.5; scale so a full-scale sine reads about 0 dBFS, then tilt +3 dB/oct (pink reads flat).
        const auto db = juce::Decibels::gainToDecibels (m * 4.0f / fftSize, -120.0f) + 3.0f * (float) std::log2 (f / 1000.0);
        auto& s = spectrum[(size_t) p];
        s += (db - s) * (db > s ? 0.5f : 0.15f);
    }
}

void CurveDisplay::update()
{
    analyse();
    repaint();
}

std::vector<CurveDisplay::Node> CurveDisplay::nodes() const
{
    std::vector<Node> list;
    for (size_t i = 0; i < toneBands.size(); ++i)
    {
        const auto& def = toneBands[i];
        auto id = [&def] (const char* s) { return bandParamId (def, s); };
        const auto mode = juce::roundToInt (value (id (ids::mode)));
        auto put = [&] (bool side, const char* f, const char* g)
        {
            list.push_back ({ (int) i, side, { xOf (juce::jmin ((double) value (id (f)), fMax)), yOf (value (id (g))) } });
        };
        if (mode == 3)
        {
            put (false, ids::freq, ids::gain);
            put (true, ids::sideFreq, ids::sideGain);
        }
        else
            put (mode == 2, ids::freq, ids::gain);
    }

    // Dynamic bands: at their frequency, riding the live gain change.
    for (size_t i = 0; i < dynamicBands.size(); ++i)
    {
        const auto& def = dynamicBands[i];
        auto id = [&def] (const char* s) { return bandParamId (def, s); };
        const auto mode = juce::roundToInt (value (id (ids::mode)));
        const bool on = value (id (ids::on)) > 0.5f;
        auto put = [&] (bool side, bool sideSettings)
        {
            const auto gainDb = value (id (sideSettings ? ids::sideGain : ids::gain))
                              + (on ? processor.getDynamicGainDb ((int) i, side ? 1 : 0) : 0.0f);
            list.push_back ({ 6 + (int) i, side, { xOf (juce::jmin ((double) value (id (sideSettings ? ids::sideFreq : ids::freq)), fMax)), yOf (gainDb) } });
        };
        if (mode == 3)
        {
            put (false, false);
            put (true, true);
        }
        else
            put (mode == 2, false);
    }
    return list;
}

void CurveDisplay::paint (juce::Graphics& g)
{
    const auto w = (float) getWidth(), h = (float) getHeight();
    const auto bounds = getLocalBounds().toFloat();

    g.setColour (colours::screen);
    g.fillRoundedRectangle (bounds, 6.0f);

    {
        juce::Graphics::ScopedSaveState save (g);
        juce::Path clip;
        clip.addRoundedRectangle (bounds, 6.0f);
        g.reduceClipRegion (clip);

        // Grid
        g.setFont (fonts::mono (10.0f));
        for (double f : { 20., 30., 40., 50., 60., 80., 100., 200., 300., 400., 500., 600., 800., 1000., 2000., 3000., 4000., 5000., 6000., 8000., 10000., 20000. })
        {
            const auto x = std::round (xOf (f)) + 0.5f;
            const bool major = f == 100. || f == 1000. || f == 10000.;
            g.setColour (colours::ink.withAlpha (major ? 0.14f : 0.06f));
            g.drawVerticalLine ((int) x, 0.0f, h);
            if (f == 30. || f == 100. || f == 300. || f == 1000. || f == 3000. || f == 10000.)
            {
                g.setColour (colours::ink.withAlpha (0.45f));
                g.drawText (formatHz (f), juce::Rectangle<float> (x + 4.0f, h - 16.0f, 40.0f, 14.0f), juce::Justification::centredLeft, false);
            }
        }
        for (int db = -12; db <= 12; db += 6)
        {
            const auto y = std::round (yOf (db)) + 0.5f;
            g.setColour (colours::ink.withAlpha (db == 0 ? 0.22f : 0.07f));
            g.drawHorizontalLine ((int) y, 0.0f, w);
            g.setColour (colours::ink.withAlpha (0.45f));
            g.drawText ((db > 0 ? "+" : "") + juce::String (db), juce::Rectangle<float> (w - 30.0f, y - 14.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
        }

        // Analyzer: 0 to -72 dBFS mapped to 90 % of the height
        juce::Path spec;
        spec.startNewSubPath (0.0f, h);
        for (int p = 0; p < numPoints; ++p)
        {
            const auto x = (float) p / (numPoints - 1) * w;
            const auto y = h - (spectrum[(size_t) p] + 72.0f) / 72.0f * h * 0.9f;
            spec.lineTo (x, juce::jlimit (0.0f, h, y));
        }
        spec.lineTo (w, h);
        spec.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colours::ink.withAlpha (0.20f), 0, 0, colours::ink.withAlpha (0.03f), 0, h, false));
        g.fillPath (spec);

        // Curves: one white line where Mid and Side get the same EQ; where they
        // differ, Mid is drawn in blue and Side in orange (all solid).
        const auto response = snapshot();
        std::vector<float> xs, mid, sideDb;
        for (float x = 0.0f; x <= w; x += 2.0f)
        {
            xs.push_back (x);
            const auto hz = hzOf (x);
            mid.push_back ((float) response.db (0, hz));
            sideDb.push_back ((float) response.db (1, hz));
        }
        const auto n = xs.size();
        // Where the two curves only cross, they match for a pixel or two; a
        // short white blip there reads as noise, so only longer runs count.
        std::vector<bool> match (n);
        for (size_t i = 0; i < n; ++i)
            match[i] = std::abs (mid[i] - sideDb[i]) < 0.05f;
        for (size_t i = 0; i < n;)
        {
            if (! match[i]) { ++i; continue; }
            auto end = i;
            while (end < n && match[end]) ++end;
            if (end - i < 8 && i > 0 && end < n)
                std::fill (match.begin() + (long) i, match.begin() + (long) end, false);
            i = end;
        }
        auto same = [&] (size_t i) { return (bool) match[i]; };
        auto run = [&] (bool wantSame, const std::vector<float>& db, juce::Colour colour, std::vector<float> dashes)
        {
            juce::Path path;
            bool pen = false;
            for (size_t i = 0; i < n; ++i)
            {
                // Include each neighbour so the two styles join without a gap.
                const bool on = same (i) == wantSame || (i > 0 && same (i - 1) == wantSame) || (i + 1 < n && same (i + 1) == wantSame);
                if (! on) { pen = false; continue; }
                const juce::Point<float> p { xs[i], yOf (db[i]) };
                if (pen) path.lineTo (p); else path.startNewSubPath (p);
                pen = true;
            }
            if (path.isEmpty())
                return;
            juce::PathStrokeType type (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.setColour (colour.withAlpha (0.25f));
            g.strokePath (path, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (colour);
            if (dashes.empty())
                g.strokePath (path, type);
            else
            {
                juce::Path stroke;
                type.createDashedStroke (stroke, path, dashes.data(), (int) dashes.size());
                g.fillPath (stroke);
            }
        };
        run (false, sideDb, colours::side, {});
        run (false, mid, colours::mid, {});
        run (true, mid, juce::Colour (0xffe9eef4), {});

        // Nodes
        // Off bands first, so a band that is on is never hidden under a grey one.
        auto list = nodes();
        auto isOn = [this] (const Node& n) { return value (prefixOf (n.band) + "_" + ids::on) > 0.5f; };
        std::stable_partition (list.begin(), list.end(), [&] (const Node& n) { return ! isOn (n); });
        for (const auto& n : list)
        {
            const auto mode = juce::roundToInt (value (prefixOf (n.band) + "_" + ids::mode));
            const auto on = isOn (n);
            const auto colour = ! on ? colours::inkFaint
                                     : (n.side ? colours::side : (mode == 0 ? juce::Colour (0xffe9eef4) : colours::mid));
            const auto r = juce::Rectangle<float> (21.0f, 21.0f).withCentre (n.pos);
            g.setColour (juce::Colour (on ? 0xd907080a : 0xb307080a));
            g.fillEllipse (r);
            g.setColour (colour);
            if (isDynamic (n.band))
            {
                // Dynamic bands: a dashed ring, so they read apart from the tone bands.
                juce::Path ring, dashed;
                ring.addEllipse (r.reduced (0.5f));
                const float dashes[] { 3.0f, 2.0f };
                juce::PathStrokeType (n.band == hoverBand ? 2.0f : 1.5f).createDashedStroke (dashed, ring, dashes, 2);
                g.fillPath (dashed);
            }
            else
                g.drawEllipse (r.reduced (0.5f), n.band == hoverBand ? 2.0f : 1.5f);
            g.setFont (fonts::get (fonts::Face::monoMedium, 9.5f));
            g.drawText (bandTag (n.band), r.translated (0.0f, 0.5f), juce::Justification::centred, false);
        }
    }

    // Legend
    g.setFont (fonts::legend (11.0f));
    float x = 12.0f;
    for (auto [label, colour] : { std::pair { "STEREO", juce::Colour (0xffe9eef4) }, std::pair { "MID", colours::mid },
                                  std::pair { "SIDE", colours::side }, std::pair { "ANALYZER", colours::ink.withAlpha (0.35f) } })
    {
        g.setColour (colour);
        g.fillRect (x, 15.0f, 16.0f, juce::String (label) == "ANALYZER" ? 6.0f : 2.0f);
        g.setColour (colours::inkDim);
        const auto tw = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), label) * 1.15f;
        drawSpaced (g, label, { x + 22.0f, 9.0f, tw + 6.0f, 14.0f }, juce::Justification::centredLeft, 0.1f);
        x += 22.0f + tw + 18.0f;
    }

    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, 1.0f);
}

void CurveDisplay::mouseMove (const juce::MouseEvent& e)
{
    int hit = -1;
    for (const auto& n : nodes())
        if (n.pos.getDistanceFrom (e.position) < 12.0f)
            hit = n.band;
    setMouseCursor (hit >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    if (hit != hoverBand) { hoverBand = hit; repaint(); }
}

void CurveDisplay::mouseDown (const juce::MouseEvent& e)
{
    dragging.reset();
    for (const auto& n : nodes())
        if (n.pos.getDistanceFrom (e.position) < 12.0f)
            dragging = n;
    if (! dragging)
        return;

    if (juce::roundToInt (value (prefixOf (dragging->band) + "_" + ids::mode)) == 3)
        editOf (dragging->band) = dragging->side ? 1 : 0;
    for (auto* p : dragParams (*dragging))
        p->beginChangeGesture();
}

std::vector<juce::RangedAudioParameter*> CurveDisplay::dragParams (const Node& n) const
{
    // Tone bands: frequency and gain. Dynamic bands: frequency only (their
    // gain is set by threshold, ratio and range).
    const auto prefix = prefixOf (n.band) + "_";
    const bool side = splitSide (n);
    std::vector<juce::RangedAudioParameter*> list { param (prefix + (side ? ids::sideFreq : ids::freq)) };
    if (! isDynamic (n.band))
        list.push_back (param (prefix + (side ? ids::sideGain : ids::gain)));
    return list;
}

void CurveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const auto list = dragParams (*dragging);
    auto set = [] (juce::RangedAudioParameter* p, double v)
    {
        const auto& range = p->getNormalisableRange();
        p->setValueNotifyingHost (p->convertTo0to1 ((float) juce::jlimit ((double) range.start, (double) range.end, v)));
    };
    set (list[0], hzOf (e.position.x));
    if (list.size() > 1)
        set (list[1], dbOf (e.position.y));
}

void CurveDisplay::mouseUp (const juce::MouseEvent&)
{
    if (! dragging)
        return;
    for (auto* p : dragParams (*dragging))
        p->endChangeGesture();
    dragging.reset();
}

void CurveDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Double-click a tone band's node: its gain back to 0 dB.
    for (const auto& n : nodes())
        if (n.pos.getDistanceFrom (e.position) < 12.0f && ! isDynamic (n.band))
        {
            auto* g = param (prefixOf (n.band) + "_" + (splitSide (n) ? ids::sideGain : ids::gain));
            g->beginChangeGesture();
            g->setValueNotifyingHost (g->convertTo0to1 (0.0f));
            g->endChangeGesture();
        }
}

} // namespace sh::ui
