#include "PluginEditor.h"
#include "ui/LayoutData.h"
#include "ui/Theme.h"

namespace sh
{

namespace ui
{

namespace
{
    namespace L = layout;

    juce::String withUnit (const juce::String& v, const char* unit) { return v + " " + unit; }

    struct Formats
    {
        static juce::String db (float v)    { return withUnit (formatDb (v), "dB"); }
        static juce::String hz (float v)    { return withUnit (formatHz (v), "Hz"); }
        static juce::String pct (float v)   { return juce::String (juce::roundToInt (v)) + "%"; }
        static juce::String ms (float v)    { return withUnit (v < 10.0f ? juce::String (v, 1) : juce::String (juce::roundToInt (v)), "ms"); }
        static juce::String ratio (float v) { return juce::String (v, 1) + ":1"; }
        static juce::String oct (float v)   { return withUnit (juce::String (v, 2), "oct"); }
        static juce::String thr (float v)   { return withUnit (juce::String (v, 1), "dB"); }
    };

    const std::map<juce::String, std::vector<float>> freqScales {
        { "sub",  { 20, 30, 45, 70, 120 } },     { "low",  { 40, 80, 150, 250, 400 } },
        { "lmid", { 150, 300, 600, 1000, 2000 } }, { "hmid", { 800, 1500, 3000, 5000, 8000 } },
        { "pres", { 2000, 3500, 6000, 9000, 12000 } }, { "air", { 8000, 12000, 18000, 26000, 40000 } },
    };

    int toneBandIndex (const juce::String& prefix)
    {
        for (size_t i = 0; i < toneBands.size(); ++i)
            if (prefix == toneBands[i].prefix)
                return (int) i;
        return -1;
    }

    int dynBandIndex (const juce::String& prefix)
    {
        for (size_t i = 0; i < dynamicBands.size(); ++i)
            if (prefix == dynamicBands[i].prefix)
                return (int) i;
        return -1;
    }

    juce::String prefixOf (const juce::String& id) { return id.upToFirstOccurrenceOf ("_", false, false); }
    juce::String suffixOf (const juce::String& id) { return id.fromFirstOccurrenceOf ("_", false, false); }

    const juce::Colour drawerLabel { 0xb3ffecd6 };
}

// ---------------------------------------------------------------- PresetDisplay

PresetDisplay::PresetDisplay (PresetManager& p) : presets (p)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTitle ("Presets");
    setTooltip ("Browse, save and recall presets");
    refresh();
}

void PresetDisplay::refresh()
{
    const auto t = presets.getCurrentGroup() + juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")) + presets.getCurrentName();
    const auto m = presets.isModified();
    if (flash.isNotEmpty() && juce::Time::getMillisecondCounter() > flashUntil)
        flash.clear();
    if (t != text || m != modified)
    {
        text = t;
        modified = m;
    }
    repaint();
}

void PresetDisplay::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff07090b));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (isMouseOver() ? juce::Colour (0xff2a3442) : juce::Colours::black);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);

    auto inner = r.reduced (10.0f, 0.0f);
    auto caret = inner.removeFromRight (10.0f);
    juce::Path tri;
    tri.addTriangle (caret.getCentreX() - 3.5f, caret.getCentreY() - 2.0f, caret.getCentreX() + 3.5f, caret.getCentreY() - 2.0f,
                     caret.getCentreX(), caret.getCentreY() + 2.5f);
    g.setColour (colours::inkFaint);
    g.fillPath (tri);

    if (modified && flash.isEmpty())
    {
        auto dot = inner.removeFromRight (14.0f);
        g.setColour (colours::copperHi);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (dot.getCentre()));
        setTooltip ("Edited since loaded");
    }

    g.setColour (colours::mid);
    g.setFont (fonts::mono (12.0f));
    g.drawText (flash.isNotEmpty() ? flash : text, inner, juce::Justification::centredLeft, true);
}

void PresetDisplay::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasClicked())
        showMenu();
}

void PresetDisplay::showMenu()
{
    juce::PopupMenu menu;
    const auto list = presets.getPresets();
    juce::String group;
    int id = 1;
    bool anyUser = false;
    for (const auto& p : list)
    {
        if (p.group != group)
        {
            group = p.group;
            menu.addSectionHeader (group.toUpperCase());
        }
        anyUser = anyUser || p.user;
        const auto current = p.name == presets.getCurrentName() && p.group == presets.getCurrentGroup();
        menu.addItem (id++, p.name, true, current);
    }
    if (! anyUser)
    {
        menu.addSectionHeader ("USER");
        menu.addItem (-1, "No saved presets yet", false);
    }

    menu.addSeparator();
    constexpr int saveId = 10000, deleteId = 10001;
    menu.addItem (saveId, presets.isCurrentUser() ? "Save \"" + presets.getCurrentName() + "\" / Save as..." : "Save as...");
    if (presets.isCurrentUser())
        menu.addItem (deleteId, "Delete \"" + presets.getCurrentName() + "\"");

    juce::Component::SafePointer<PresetDisplay> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth()),
                        [safe, list] (int result)
    {
        if (safe == nullptr || result == 0)
            return;
        if (result == saveId)
            safe->showSaveBox();
        else if (result == deleteId)
        {
            for (const auto& p : list)
                if (p.user && p.name == safe->presets.getCurrentName())
                    safe->presets.deleteUser (p);
        }
        else if (result > 0 && result <= (int) list.size())
            safe->presets.load (list[(size_t) result - 1]);
        safe->refresh();
    });
}

void PresetDisplay::showSaveBox()
{
    // A small call-out with a name field and a Save button (no modal dialogs).
    struct SaveBox final : public juce::Component
    {
        SaveBox (PresetDisplay& o) : owner (o)
        {
            name.setText (owner.presets.isCurrentUser() ? owner.presets.getCurrentName() : juce::String(), false);
            name.setTextToShowWhenEmpty ("Name this setting", colours::inkFaint);
            name.setFont (fonts::mono (12.0f));
            name.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff05070a));
            name.setColour (juce::TextEditor::textColourId, juce::Colour (0xffe7eaee));
            name.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff222a35));
            name.setColour (juce::TextEditor::focusedOutlineColourId, colours::mid);
            name.onReturnKey = [this] { save(); };
            addAndMakeVisible (name);
            addAndMakeVisible (saveButton);
            setSize (280, 40);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (6);
            saveButton.setBounds (r.removeFromRight (56));
            r.removeFromRight (6);
            name.setBounds (r);
        }
        void visibilityChanged() override { if (isVisible()) name.grabKeyboardFocus(); }
        void save()
        {
            const auto n = name.getText().trim();
            if (n.isEmpty())
                return;
            if (owner.presets.saveUser (n))
            {
                owner.flash = juce::String (juce::CharPointer_UTF8 ("Saved \xe2\x80\x9c")) + n + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x9d"));
                owner.flashUntil = juce::Time::getMillisecondCounter() + 1400;
            }
            owner.refresh();
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
        }
        PresetDisplay& owner;
        juce::TextEditor name;
        HeaderButton saveButton { "Save", [this] { save(); } };
    };

    auto box = std::make_unique<SaveBox> (*this);
    juce::CallOutBox::launchAsynchronously (std::move (box), getScreenBounds(), nullptr);
}

// ---------------------------------------------------------------- Panel

Panel::Panel (SpectraHarmoniqProcessor& p)
    : processor (p),
      curve (p, bandEdit, dynEdit),
      inMeter ("IN", [&p] (int ch) { return p.takeInputPeak (ch); }),
      outMeter ("OUT", [&p] (int ch) { return p.takeOutputPeak (ch); }),
      presetDisplay (p.presets),
      prevPreset ("prev", [&p] { p.presets.step (-1); }),
      nextPreset ("next", [&p] { p.presets.step (1); }),
      abCopy (juce::String (juce::CharPointer_UTF8 ("A\xe2\x86\x92" "B")), [this] { processor.presets.copyActiveToOther(); }),
      abSwitch ({ "A", "B" }, { 22.0f, 23.8f })
{
    setSize (SpectraHarmoniqEditor::designWidth, SpectraHarmoniqEditor::designHeight);
    for (auto& v : bandEdit) v = 0;
    for (auto& v : dynEdit) v = 0;

    for (const auto& k : L::knobs)
        addKnob (k.id, k.bounds, k.knob);
    for (const auto& s : L::segs)
        addSwitch (s.id, s.bounds, s.count, s.widths);

    addAndMakeVisible (curve);
    curve.setBounds (L::find ("screen").toNearestInt());
    addAndMakeVisible (inMeter);
    inMeter.setBounds (L::find ("meter:in").toNearestInt());
    addAndMakeVisible (outMeter);
    outMeter.setBounds (L::find ("meter:out").toNearestInt());

    for (int i = 0; i < 2; ++i)
    {
        grMeters[i] = std::make_unique<GainChangeMeter> (p, i, param (bandParamId (dynamicBands[(size_t) i], ids::mode)));
        addAndMakeVisible (*grMeters[i]);
        grMeters[i]->setBounds (L::find (i == 0 ? "grm:dyn1" : "grm:dyn2").toNearestInt());
    }

    addAndMakeVisible (presetDisplay);
    presetDisplay.setBounds (L::find ("presetLcd").toNearestInt());
    addAndMakeVisible (prevPreset);
    prevPreset.setBounds (L::find ("prevPreset").toNearestInt());
    addAndMakeVisible (nextPreset);
    nextPreset.setBounds (L::find ("nextPreset").toNearestInt());
    addAndMakeVisible (abSwitch);
    abSwitch.setBounds (L::find ("abSeg").toNearestInt());
    abSwitch.bindCustom ([this] { return processor.presets.getActiveSlot(); },
                         [this] (int i) { processor.presets.switchToSlot (i); });
    abSwitch.setTooltip ("Compare two complete settings");
    addAndMakeVisible (abCopy);
    abCopy.setBounds (L::find ("abCopy").toNearestInt());
    abCopy.setTooltip ("Copy the active setting into the other slot");

    prevPreset.setTooltip ("Previous preset");
    nextPreset.setTooltip ("Next preset");

    tick();   // so the first frame already shows the right switches and dimming
}

juce::RangedAudioParameter& Panel::param (const juce::String& id) const
{
    auto* p = processor.apvts.getParameter (id);
    jassert (p != nullptr);
    return *p;
}

Knob& Panel::addKnob (const char* rawId, juce::Rectangle<float> bounds, juce::Rectangle<float> knobRect)
{
    const juce::String id (rawId);
    const auto prefix = prefixOf (id), suffix = suffixOf (id);
    const auto tone = toneBandIndex (prefix), dyn = dynBandIndex (prefix);

    Knob::Style s;
    s.format = Formats::db;
    juce::String sideId;

    if (tone >= 0 || dyn >= 0)
    {
        if (suffix == ids::gain)          { s.label = "Gain"; s.ring = Knob::Ring::bipolar; sideId = prefix + "_" + ids::sideGain;
                                            s.scale = toneBands[(size_t) tone].minGain < -6.0f ? std::vector<float> { -12, -6, 0, 6, 12 } : std::vector<float> { -6, 0, 6, 12 }; }
        else if (suffix == ids::freq)     { s.label = "Freq"; s.format = Formats::hz; sideId = prefix + "_" + ids::sideFreq;
                                            if (tone >= 0) { s.scale = freqScales.at (prefix); s.scaleFormat = [] (float v) { return formatHz (v); }; } }
        else if (suffix == ids::bandwidth){ s.label = "Width"; s.format = Formats::oct; }
        else if (suffix == ids::driveSend){ s.label = "Drive"; s.ring = Knob::Ring::copper; s.format = Formats::pct; }
        else if (suffix == ids::range)    { s.label = "Range"; s.ring = Knob::Ring::bipolar; }
        else if (suffix == ids::threshold){ s.label = "Thresh"; s.format = Formats::thr; sideId = prefix + "_" + ids::sideThreshold; }
        else if (suffix == ids::ratio)    { s.label = "Ratio"; s.format = Formats::ratio; }
        else if (suffix == ids::attack)   { s.label = "Atk"; s.format = Formats::ms; }
        else if (suffix == ids::release)  { s.label = "Rel"; s.format = Formats::ms; }
    }
    else
    {
        struct Global { const char* id; const char* label; Knob::Ring ring; juce::String (*format) (float); };
        static const Global globals[] {
            { ids::inputGain, "Gain", Knob::Ring::bipolar, Formats::db }, { ids::outputGain, "Trim", Knob::Ring::bipolar, Formats::db },
            { ids::width, "Width", Knob::Ring::unipolar, Formats::pct }, { ids::lowCutFreq, "Freq", Knob::Ring::unipolar, Formats::hz },
            { ids::highCutFreq, "Freq", Knob::Ring::unipolar, Formats::hz },
            { ids::transformerDrive, "Drive", Knob::Ring::copper, Formats::db }, { ids::transformerFreq, "Below", Knob::Ring::copper, Formats::hz },
            { ids::driveAmount, "Drive", Knob::Ring::copper, Formats::db }, { ids::driveTone, "Tone", Knob::Ring::copper, Formats::db },
            { ids::driveFocusLow, "Focus lo", Knob::Ring::copper, Formats::hz }, { ids::driveFocusHigh, "Focus hi", Knob::Ring::copper, Formats::hz },
            { ids::driveMix, "Mix", Knob::Ring::copper, Formats::pct }, { ids::driveOutput, "Out", Knob::Ring::copper, Formats::db },
            { ids::tiltDriveAmount, "Drive", Knob::Ring::copper, Formats::db }, { ids::tiltDriveTilt, "Tilt", Knob::Ring::copper, Formats::db },
            { ids::tiltDriveMix, "Mix", Knob::Ring::copper, Formats::pct },
        };
        for (const auto& g : globals)
            if (id == g.id)
            {
                s.label = g.label;
                s.ring = g.ring;
                s.format = g.format;
                s.onCopper = bounds.getY() > L::find ("drawer").getY();
            }
    }

    auto* k = knobs.add (new Knob (param (id), s, knobRect - bounds.getPosition()));
    addAndMakeVisible (k);
    k->setBounds (bounds.toNearestInt());
    knobById[id] = k;

    if (sideId.isNotEmpty())
        k->setSplit (param (sideId), param (prefix + "_" + ids::mode), tone >= 0 ? bandEdit[(size_t) tone] : dynEdit[(size_t) dyn]);

    if (dyn >= 0 && suffix == ids::bandwidth)
    {
        auto& shape = param (prefix + "_" + ids::shape);
        k->setDimmedWhen (shape, [&shape] { return juce::roundToInt (shape.convertFrom0to1 (shape.getValue())) != 0; },
                          "Width applies to the Bell shape");
    }
    return *k;
}

void Panel::addSwitch (const char* rawId, juce::Rectangle<float> bounds, int count, const float* widthsIn)
{
    const juce::String id (rawId);
    const auto prefix = prefixOf (id), suffix = suffixOf (id);
    const auto tone = toneBandIndex (prefix), dyn = dynBandIndex (prefix);
    std::vector<float> widths (widthsIn, widthsIn + count);
    const bool inDrawer = bounds.getY() > L::find ("drawer").getY();
    const auto copper = inDrawer ? Switch::Style::copper : Switch::Style::normal;

    juce::StringArray labels;
    auto style = copper;
    enum class Bind { choice, toggle, edit, solo } bind = Bind::choice;

    if (suffix == ids::mode && (tone >= 0 || dyn >= 0)) { labels = { "St", "M", "S", "M|S" }; style = Switch::Style::mode; }
    else if (suffix == "edit")                           { labels = { "Mid", "Side" }; style = Switch::Style::edit; bind = Bind::edit; }
    else if (suffix == "solo")                           { labels = { "Solo" }; bind = Bind::solo; }
    else if (suffix == ids::shape)                       labels = tone >= 0 ? juce::StringArray { "Shelf", "Bell" } : juce::StringArray { "Bell", "Lo Sh", "Hi Sh" };
    else if (suffix == ids::detect)                      labels = { "Self", "Opp" };
    else if (id == ids::lowCutOn)                        { labels = { "Low cut" }; bind = Bind::toggle; }
    else if (id == ids::highCutOn)                       { labels = { "High cut" }; bind = Bind::toggle; }
    else if (id == ids::bypass)                          { labels = { "Bypass" }; bind = Bind::toggle; style = Switch::Style::bypass; }
    else if (suffix == ids::on || id == ids::transformerOn || id == ids::driveOn || id == ids::tiltDriveOn) { labels = { "On" }; bind = Bind::toggle; }
    else if (id == ids::driveCharacter || id == ids::tiltDriveChar) labels = { "Tape", "Tube", "Iron" };
    else if (id == ids::driveSource)                     labels = { "Full", "Sends" };
    else if (id == ids::driveBlend)                      labels = { "Parallel", "Harmonics" };
    else if (id == ids::driveMode)                       labels = { "St", "M", "S" };
    else if (id == ids::oversampling)                    labels = { "1x", "2x", "4x" };
    else { jassertfalse; return; }

    auto* s = switches.add (new Switch (labels, widths, style));
    addAndMakeVisible (s);
    s->setBounds (bounds.toNearestInt());
    switchById[id] = s;

    switch (bind)
    {
        case Bind::choice: s->bindChoice (param (id)); break;
        case Bind::toggle: s->bindToggle (param (id)); break;
        case Bind::edit:   s->bindValue (tone >= 0 ? bandEdit[(size_t) tone] : dynEdit[(size_t) dyn]); break;
        case Bind::solo:
            s->bindCustom ([this, tone] { return processor.getSoloBand() == tone ? 0 : -1; },
                           [this, tone] (int) { processor.setSoloBand (processor.getSoloBand() == tone ? -1 : tone); });
            s->setTooltip ("Hear only this band's region (monitoring, not saved)");
            break;
    }

    if (id == ids::oversampling)
    {
        // Listening test: compare the two oversampling filter designs.
        s->setTooltip ("Right-click: oversampling filter (listening test, not saved)");
        s->onRightClick = [this, s]
        {
            const auto current = processor.getOversamplingFilter();
            juce::PopupMenu menu;
            menu.addSectionHeader ("Oversampling filter (listening test)");
            menu.addItem (1, "Max quality FIR (default)", true, current == 0);
            menu.addItem (2, "Standard FIR (lighter, less latency)", true, current == 1);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (s),
                                [safe = juce::Component::SafePointer<Panel> (this)] (int result)
                                {
                                    if (safe != nullptr && result > 0)
                                        safe->processor.setOversamplingFilter (result - 1);
                                });
        };
    }
}

void Panel::tick()
{
    curve.update();
    inMeter.update();
    outMeter.update();
    for (auto& m : grMeters)
        m->update();

    auto modeOf = [this] (const juce::String& prefix)
    {
        auto& m = param (prefix + "_" + ids::mode);
        return juce::roundToInt (m.convertFrom0to1 (m.getValue()));
    };
    auto onOf = [this] (const juce::String& id) { return param (id).getValue() > 0.5f; };

    // Split-only edit switches, Self/Opp (no effect in Stereo), band-off dimming, drawer groups.
    for (const auto& def : toneBands)
    {
        const juce::String prefix (def.prefix);
        if (auto* e = switchById[prefix + "_edit"])
            e->setVisibleKeepingSpace (modeOf (prefix) == 3);
        const auto alpha = onOf (bandParamId (def, ids::on)) ? 1.0f : 0.5f;
        for (const char* s : { ids::gain, ids::freq, ids::bandwidth, ids::driveSend })
            if (auto* k = knobById[bandParamId (def, s)])
                k->setAlpha (alpha);
    }
    for (const auto& def : dynamicBands)
    {
        const juce::String prefix (def.prefix);
        if (auto* e = switchById[prefix + "_edit"])
            e->setVisibleKeepingSpace (modeOf (prefix) == 3);
        if (auto* d = switchById[bandParamId (def, ids::detect)])
            d->setDimmed (modeOf (prefix) == 0, "Self/Opp applies in M, S and M|S modes");
        const auto alpha = onOf (bandParamId (def, ids::on)) ? 1.0f : 0.5f;
        for (const char* s : { ids::range, ids::threshold, ids::freq, ids::bandwidth, ids::ratio, ids::attack, ids::release })
            if (auto* k = knobById[bandParamId (def, s)])
                if (k->isEnabled() || s != ids::bandwidth)
                    k->setAlpha (alpha);
    }

    const std::pair<const char*, std::vector<const char*>> groups[] {
        { ids::transformerOn, { ids::transformerDrive, ids::transformerFreq } },
        { ids::driveOn, { ids::driveAmount, ids::driveTone, ids::driveFocusLow, ids::driveFocusHigh, ids::driveMix, ids::driveOutput } },
        { ids::tiltDriveOn, { ids::tiltDriveAmount, ids::tiltDriveTilt, ids::tiltDriveMix } },
    };
    for (const auto& [on, members] : groups)
        for (auto* m : members)
            if (auto* k = knobById[m])
                k->setAlpha (onOf (on) ? 1.0f : 0.55f);

    for (auto* s : switches)
        s->refresh();
    abSwitch.refresh();
    abCopy.setText (processor.presets.getActiveSlot() == 0 ? juce::String (juce::CharPointer_UTF8 ("A\xe2\x86\x92" "B"))
                                                           : juce::String (juce::CharPointer_UTF8 ("B\xe2\x86\x92" "A")));

    int onMask = 0;
    for (int b = 0; b < 8; ++b)
    {
        const auto prefix = juce::String (b < 6 ? toneBands[(size_t) b].prefix : dynamicBands[(size_t) b - 6].prefix);
        if (processor.apvts.getRawParameterValue (prefix + "_" + ids::on)->load() > 0.5f)
            onMask |= 1 << b;
    }
    if (onMask != lastOnMask)
    {
        lastOnMask = onMask;
        repaint (L::find ("deck").toNearestInt());  // band tags
    }

    // The deck holds every knob: repaint it only when the solo tint moves.
    if (const auto solo = processor.getSoloBand(); solo != lastSoloBand)
    {
        lastSoloBand = solo;
        repaint (L::find ("deck").toNearestInt());  // solo tint
    }

    if (++ticks % 6 == 0)
        presetDisplay.refresh();
}

void Panel::paintBrand (juce::Graphics& g)
{
    const auto r = L::find ("brand");
    auto x = r.getX();
    auto piece = [&] (const juce::String& text, juce::Font font, float tracking, juce::Colour colour, float baselineNudge)
    {
        font.setExtraKerningFactor (tracking);
        g.setFont (font);
        g.setColour (colour);
        const auto w = juce::GlyphArrangement::getStringWidth (font, text);
        g.drawText (text, juce::Rectangle<float> (x, r.getY() + baselineNudge, w + 4.0f, r.getHeight()), juce::Justification::centredLeft, false);
        x += w;
    };
    piece ("SPECTRA", fonts::display (15.0f), 0.16f, juce::Colour (0xffe7eaee), 0.0f);
    x += 6.0f;
    piece ("|", fonts::display (15.0f), 0.0f, colours::copperHi, 0.0f);
    x += 6.0f;
    piece ("HARMONIQ", fonts::display (15.0f), 0.16f, juce::Colour (0xffe7eaee), 0.0f);
    x += 12.0f;
    piece ("PARALLEL TONE ENGINE", fonts::legend (11.0f), 0.22f, colours::inkDim, 1.5f);

    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    drawSpaced (g, "OVERSAMPLE", L::find ("label:Oversample"), juce::Justification::centredLeft, 0.14f);
}

void Panel::paintStripTitles (juce::Graphics& g)
{
    const auto deck = L::find ("deck");
    g.setColour (colours::groove);
    g.fillRect (deck.getX(), deck.getY(), deck.getWidth(), 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.03f));
    g.fillRect (deck.getX(), deck.getY() + 1.0f, deck.getWidth(), 1.0f);

    const char* strips[] { "Input", "Sub", "Low", "Lo Mid", "Hi Mid", "Presence", "Air", "Dyn 1", "Dyn 2", "Output" };
    for (int i = 0; i < 10; ++i)
    {
        const juce::String name (strips[i]);
        const auto r = L::find (("strip:" + name).toRawUTF8());
        const auto band = i - 1;

        if (name.startsWith ("Dyn"))
        {
            g.setGradientFill (juce::ColourGradient (colours::boost.withAlpha (0.035f), 0, r.getY(), juce::Colours::transparentBlack, 0, r.getCentreY(), false));
            g.fillRect (r);
        }
        if (band >= 0 && band < 6 && processor.getSoloBand() == band)
        {
            g.setGradientFill (juce::ColourGradient (colours::amber.withAlpha (0.06f), 0, r.getY(), juce::Colours::transparentBlack, 0, r.getY() + r.getHeight() * 0.6f, false));
            g.fillRect (r);
        }
        if (name != "Output")
        {
            g.setColour (colours::groove);
            g.fillRect (r.getRight() - 1.0f, r.getY(), 1.0f, r.getHeight());
            g.setColour (juce::Colours::white.withAlpha (0.025f));
            g.fillRect (r.getRight(), r.getY(), 1.0f, r.getHeight());
        }

        const auto title = L::find (("strip:" + name + ":title").toRawUTF8());
        auto font = fonts::legendBold (13.0f);
        font.setExtraKerningFactor (0.16f);
        const auto nameW = juce::GlyphArrangement::getStringWidth (font, name.toUpperCase());
        // The band's tag, as on its curve node; grey when the band is off.
        const bool tagged = band >= 0 && band < 8;
        const auto tagW = tagged ? 23.0f : 0.0f;
        auto x = r.getCentreX() - (nameW + tagW) * 0.5f;
        if (tagged)
        {
            const auto prefix = juce::String (band < 6 ? toneBands[(size_t) band].prefix : dynamicBands[(size_t) band - 6].prefix);
            const bool on = processor.apvts.getRawParameterValue (prefix + "_" + ids::on)->load() > 0.5f;
            const auto badge = juce::Rectangle<float> (17.0f, 17.0f).withCentre ({ x + 8.5f, title.getCentreY() });
            g.setColour (colours::groove);
            g.fillEllipse (badge);
            g.setColour (on ? colours::ink.withAlpha (0.8f) : colours::inkFaint);
            if (band >= 6)
            {
                juce::Path ring, dashed;
                ring.addEllipse (badge.reduced (0.5f));
                const float dashes[] { 2.5f, 1.8f };
                juce::PathStrokeType (1.2f).createDashedStroke (dashed, ring, dashes, 2);
                g.fillPath (dashed);
            }
            else
                g.drawEllipse (badge.reduced (0.5f), 1.2f);
            g.setFont (fonts::get (fonts::Face::monoMedium, 8.5f));
            g.drawText (bandTag (band), badge.translated (0.0f, 0.5f), juce::Justification::centred, false);
            x += tagW;
        }
        g.setColour (colours::title);
        g.setFont (font);
        g.drawText (name.toUpperCase(), juce::Rectangle<float> (x, title.getY(), nameW + 4.0f, title.getHeight()), juce::Justification::centredLeft, false);
    }

    // The Air band has a fixed shape where the others have Width.
    {
        const auto sub = L::find ("strip:Sub"), air = L::find ("strip:Air");
        const auto dx = air.getX() - sub.getX();
        juce::Rectangle<float> slot { 179.5f + dx, 541.0f, 48.0f, 62.0f };
        g.setColour (colours::inkDim);
        g.setFont (fonts::legend (10.0f));
        drawSpaced (g, "SHAPE", slot.withHeight (12.0f), juce::Justification::centred, 0.14f);
        g.setColour (colours::ink);
        g.setFont (fonts::mono (10.5f));
        g.drawText ("Shelf", slot.withTrimmedTop (25.0f).withHeight (13.0f), juce::Justification::centred, false);
    }

    // The narrow column between the tone bands and the dynamic bands
    const auto gap = L::find ("gap");
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    for (auto y = gap.getY() + 6.0f; y < gap.getBottom(); y += 7.0f)
        g.fillRect (gap.getX(), y, gap.getWidth(), 1.0f);
}

void Panel::paintDrawer (juce::Graphics& g)
{
    const auto d = L::find ("drawer");
    juce::ColourGradient grad (juce::Colour (0xff8a5330), 0, d.getY(), juce::Colour (0xff5a321b), 0, d.getBottom(), false);
    grad.addColour (0.55, juce::Colour (0xff6d3f22));
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (d.translated (0, 2.0f).expanded (1.0f), 7.0f);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (d, 6.0f);

    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (d.toNearestInt());
        g.setColour (juce::Colours::white.withAlpha (0.035f));
        for (auto x = d.getX(); x < d.getRight(); x += 4.0f)
            g.fillRect (x, d.getY(), 1.0f, d.getHeight());
    }
    g.setColour (juce::Colour (0x40ffdcb4));
    g.fillRect (d.getX() + 4.0f, d.getY(), d.getWidth() - 8.0f, 1.0f);

    const char* titles[] { "INPUT TRANSFORMER", "PARALLEL DRIVE", "TILT DRIVE" };
    const char* onIds[] { ids::transformerOn, ids::driveOn, ids::tiltDriveOn };
    for (int i = 0; i < 3; ++i)
    {
        const auto grp = L::find (("group:" + juce::String (i + 1)).toRawUTF8());
        if (i < 2)
        {
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (grp.getRight() - 1.0f, grp.getY(), 1.0f, grp.getHeight());
            g.setColour (juce::Colour (0x1fffdcb4));
            g.fillRect (grp.getRight(), grp.getY(), 1.0f, grp.getHeight());
        }
        if (auto* on = switchById[onIds[i]])
        {
            const auto b = on->getBounds().toFloat();
            g.setColour (juce::Colour (0xfffff1e2).withAlpha (processor.apvts.getParameter (onIds[i])->getValue() > 0.5f ? 1.0f : 0.6f));
            g.setFont (fonts::legendBold (12.0f));
            drawSpaced (g, titles[i], { b.getRight() + 8.0f, b.getY(), 200.0f, b.getHeight() }, juce::Justification::centredLeft, 0.18f);
        }
    }

    g.setColour (drawerLabel);
    g.setFont (fonts::legend (10.0f));
    for (const char* l : { "Source", "Blend", "Stereo" })
        drawSpaced (g, juce::String (l).toUpperCase(), L::find ((juce::String ("label:") + l).toRawUTF8()).withWidth (80.0f),
                    juce::Justification::centredLeft, 0.14f);
}

void Panel::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    juce::ColourGradient bg (colours::chassisHi, b.getCentreX(), 0.0f, colours::chassisLo, b.getCentreX(), b.getHeight() * 1.1f, true);
    bg.addColour (0.55, colours::chassis);
    g.setGradientFill (bg);
    g.fillAll();

    g.setColour (juce::Colours::white.withAlpha (0.012f));
    for (float x = 0.0f; x < b.getWidth(); x += 3.0f)
        g.fillRect (x, 0.0f, 1.0f, b.getHeight());

    for (auto p : { juce::Point<float> { 13, 13 }, { b.getRight() - 13, 13 }, { 13, b.getBottom() - 13 }, { b.getRight() - 13, b.getBottom() - 13 } })
    {
        const auto r = juce::Rectangle<float> (10.0f, 10.0f).withCentre (p);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff565b63), r.getX() + 3.5f, r.getY() + 3.5f, juce::Colour (0xff1d2025), r.getRight(), r.getBottom(), true));
        g.fillEllipse (r);
        g.setColour (juce::Colour (0xff0c0d10));
        juce::Path slot;
        slot.addLineSegment ({ p.x - 3.0f, p.y + 2.0f, p.x + 3.0f, p.y - 2.0f }, 1.0f);
        g.fillPath (slot);
    }

    const auto head = L::find ("header");
    g.setColour (colours::groove);
    g.fillRect (0.0f, head.getBottom() - 1.0f, b.getWidth(), 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.03f));
    g.fillRect (0.0f, head.getBottom(), b.getWidth(), 1.0f);

    // The curve and meters repaint 30 times a second and the panel paints
    // behind them each time: skip the text-heavy sections they don't touch.
    auto needs = [&g] (const char* area) { return g.clipRegionIntersects (L::find (area).expanded (4.0f).getSmallestIntegerContainer()); };
    if (needs ("header"))
        paintBrand (g);
    if (needs ("deck"))
        paintStripTitles (g);
    if (needs ("drawer"))
        paintDrawer (g);
}

} // namespace ui

// ---------------------------------------------------------------- Editor

SpectraHarmoniqEditor::SpectraHarmoniqEditor (SpectraHarmoniqProcessor& p)
    : AudioProcessorEditor (p), panel (p)
{
    addAndMakeVisible (panel);
    setResizable (true, true);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) designWidth / designHeight);
    setResizeLimits (designWidth / 2, designHeight / 2, designWidth * 3 / 2, designHeight * 3 / 2);
    setSize (designWidth * 9 / 10, designHeight * 9 / 10);
    startTimerHz (30);
}

SpectraHarmoniqEditor::~SpectraHarmoniqEditor()
{
    stopTimer();
}

void SpectraHarmoniqEditor::paint (juce::Graphics& g)
{
    g.fillAll (ui::colours::room);
}

void SpectraHarmoniqEditor::resized()
{
    const auto scale = (float) getWidth() / (float) designWidth;
    panel.setTransform (juce::AffineTransform::scale (scale));
}

} // namespace sh
