#include "PresetManager.h"
#include "Parameters.h"

namespace sh
{

namespace
{
    const juce::Identifier presetNameProp { "presetName" }, presetGroupProp { "presetGroup" }, presetUserProp { "presetUser" };
    constexpr auto fileExtension = ".shpreset";

    bool isSessionSetting (const juce::String& id)
    {
        return id == ids::bypass || id == ids::oversampling;
    }

    using Overrides = std::vector<std::pair<const char*, float>>;

    // Factory presets: changes from the parameter defaults ("Init").
    const Overrides openAirLift {
        { "lc_on", 1 }, { "lc_freq", 24 },
        { "sub_shape", 0 }, { "sub_freq", 42 }, { "sub_gain", 1.5f }, { "sub_mode", 1 }, { "sub_drive", 40 },
        { "low_shape", 1 }, { "low_freq", 220 }, { "low_gain", -1.2f }, { "low_bw", 1.2f },
        { "lmid_freq", 480 }, { "lmid_gain", -0.8f }, { "lmid_bw", 1.6f }, { "lmid_drive", 15 },
        { "hmid_freq", 3000 }, { "hmid_gain", 1.0f }, { "hmid_bw", 1.4f }, { "hmid_mode", 3 }, { "hmid_sfreq", 4500 }, { "hmid_sgain", 2.0f },
        { "pres_freq", 7800 }, { "pres_gain", 1.5f }, { "pres_bw", 2.5f }, { "pres_mode", 2 },
        { "air_freq", 16000 }, { "air_gain", 2.5f }, { "air_drive", 25 },
        { "dyn1_on", 1 }, { "dyn1_shape", 1 }, { "dyn1_freq", 120 }, { "dyn1_sfreq", 2500 }, { "dyn1_mode", 2 },
        { "dyn1_thresh", -30 }, { "dyn1_ratio", 3 }, { "dyn1_attack", 20 }, { "dyn1_release", 180 }, { "dyn1_range", -4 }, { "dyn1_detect", 1 },
        { "dyn2_on", 1 }, { "dyn2_freq", 4500 }, { "dyn2_sfreq", 6000 },
        { "dyn2_thresh", -24 }, { "dyn2_ratio", 2.5f }, { "dyn2_attack", 4 }, { "dyn2_release", 90 }, { "dyn2_range", -3 },
        { "xf_on", 1 }, { "xf_drive", 4 },
        { "drv_on", 1 }, { "drv_source", 1 }, { "drv_drive", 9 }, { "drv_tone", 1.5f }, { "drv_lo", 60 }, { "drv_hi", 12000 }, { "drv_mix", 20 },
        { "td_char", 1 }, { "td_tilt", 2 }, { "td_mix", 60 },
    };

    const Overrides tightLowEnd {
        { "lc_on", 1 }, { "lc_freq", 28 },
        { "sub_shape", 0 }, { "sub_freq", 45 }, { "sub_gain", 1.0f }, { "sub_mode", 1 },
        { "low_shape", 1 }, { "low_freq", 180 }, { "low_gain", -1.5f }, { "low_bw", 1.4f },
        { "dyn1_on", 1 }, { "dyn1_shape", 1 }, { "dyn1_freq", 90 }, { "dyn1_mode", 1 }, { "dyn1_thresh", -28 }, { "dyn1_range", -3 },
        { "xf_on", 1 }, { "xf_drive", 3 }, { "xf_freq", 90 },
    };

    const Overrides gentleGlow {
        { "lmid_freq", 300 }, { "lmid_gain", -0.6f },
        { "pres_freq", 6000 }, { "pres_gain", 1.0f },
        { "air_freq", 18000 }, { "air_gain", 2.0f },
        { "drv_on", 1 }, { "drv_character", 1 }, { "drv_char", 1 }, { "drv_drive", 6 }, { "drv_mix", 15 },
        { "td_on", 1 }, { "td_char", 1 }, { "td_drive", 4 }, { "td_tilt", 1 }, { "td_mix", 40 },
    };

    const Overrides wideAndDeep {
        { "sub_freq", 38 }, { "sub_gain", 1.2f }, { "sub_mode", 1 },
        { "hmid_freq", 4000 }, { "hmid_gain", 1.5f }, { "hmid_mode", 2 },
        { "air_gain", 2.0f }, { "air_mode", 2 },
        { "width", 115 },
        { "dyn2_on", 1 }, { "dyn2_freq", 3500 }, { "dyn2_mode", 2 }, { "dyn2_thresh", -26 }, { "dyn2_range", -2 },
    };

    const Overrides wideGlue {
        { "lmid_freq", 350 }, { "lmid_gain", -1.0f },
        { "air_gain", 1.5f }, { "width", 110 },
        { "xf_on", 1 }, { "xf_drive", 2 },
        { "drv_on", 1 }, { "drv_char", 2 }, { "drv_drive", 6 }, { "drv_mix", 25 },
    };

    const Overrides warmDrive {
        { "sub_drive", 40 }, { "low_drive", 30 }, { "lmid_drive", 20 },
        { "drv_on", 1 }, { "drv_source", 1 }, { "drv_drive", 12 }, { "drv_mix", 30 },
        { "td_on", 1 }, { "td_drive", 8 }, { "td_tilt", -1 }, { "td_mix", 50 },
    };
}

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& state)
    : apvts (state)
{
    for (auto* p : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (! isSessionSetting (ranged->getParameterID()))
                params.push_back (ranged);

    factory = {
        { "Open Air Lift", "Mastering", fromOverrides (openAirLift) },
        { "Tight Low End", "Mastering", fromOverrides (tightLowEnd) },
        { "Gentle Glow",   "Mastering", fromOverrides (gentleGlow) },
        { "Wide & Deep",   "Mastering", fromOverrides (wideAndDeep) },
        { "Wide Glue",     "Mix Bus",   fromOverrides (wideGlue) },
        { "Warm Drive",    "Mix Bus",   fromOverrides (warmDrive) },
        { "Init",          "Utility",   fromOverrides ({}) },
    };

    base = capture();
    if (! apvts.state.hasProperty (presetNameProp))
        setCurrent ("Init", "Utility", false, base);
}

PresetManager::Snapshot PresetManager::capture() const
{
    Snapshot s;
    s.reserve (params.size());
    for (auto* p : params)
        s.push_back (p->convertFrom0to1 (p->getValue()));
    return s;
}

void PresetManager::apply (const Snapshot& values)
{
    jassert (values.size() == params.size());
    for (size_t i = 0; i < params.size() && i < values.size(); ++i)
    {
        auto* p = params[i];
        const auto normalised = p->convertTo0to1 (values[i]);
        if (std::abs (normalised - p->getValue()) < 1.0e-6f)
            continue;
        p->beginChangeGesture();
        p->setValueNotifyingHost (normalised);
        p->endChangeGesture();
    }
}

PresetManager::Snapshot PresetManager::fromOverrides (const Overrides& overrides) const
{
    Snapshot s;
    s.reserve (params.size());
    for (auto* p : params)
        s.push_back (p->convertFrom0to1 (p->getDefaultValue()));

    for (const auto& [id, value] : overrides)
    {
        bool found = false;
        for (size_t i = 0; i < params.size(); ++i)
            if (params[i]->getParameterID() == id)
            {
                s[i] = value;
                found = true;
            }
        juce::ignoreUnused (found);
        jassert (found || juce::String (id) == "drv_character");  // a typo in a factory preset
    }
    return s;
}

std::vector<PresetManager::Preset> PresetManager::getPresets() const
{
    std::vector<Preset> list;
    for (const auto& f : factory)
        list.push_back ({ f.name, f.group, false, {} });

    auto files = getUserDirectory().findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileExtension);
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0; });
    for (const auto& file : files)
        list.push_back ({ file.getFileNameWithoutExtension(), "User", true, file });
    return list;
}

void PresetManager::load (const Preset& preset)
{
    if (preset.user)
    {
        if (auto values = readFile (preset.file))
        {
            apply (*values);
            setCurrent (preset.name, "User", true, *values);
        }
        return;
    }

    for (const auto& f : factory)
        if (f.name == preset.name)
        {
            apply (f.values);
            setCurrent (f.name, f.group, false, f.values);
            return;
        }
}

void PresetManager::step (int delta)
{
    const auto list = getPresets();
    if (list.empty())
        return;

    int index = 0;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].name == getCurrentName() && list[i].group == getCurrentGroup())
            index = static_cast<int> (i);

    const auto size = static_cast<int> (list.size());
    load (list[static_cast<size_t> (((index + delta) % size + size) % size)]);
}

bool PresetManager::saveUser (const juce::String& rawName)
{
    const auto name = juce::File::createLegalFileName (rawName.trim());
    if (name.isEmpty())
        return false;

    auto dir = getUserDirectory();
    if (! dir.createDirectory())
        return false;

    juce::XmlElement xml ("SpectraHarmoniqPreset");
    xml.setAttribute ("name", name);
    xml.setAttribute ("version", 1);
    const auto values = capture();
    for (size_t i = 0; i < params.size(); ++i)
    {
        auto* e = xml.createNewChildElement ("PARAM");
        e->setAttribute ("id", params[i]->getParameterID());
        e->setAttribute ("value", values[i]);
    }

    if (! xml.writeTo (dir.getChildFile (name + fileExtension)))
        return false;

    setCurrent (name, "User", true, values);
    return true;
}

bool PresetManager::deleteUser (const Preset& preset)
{
    if (! preset.user || ! preset.file.deleteFile())
        return false;
    if (currentUser && getCurrentName() == preset.name)
        setCurrent (preset.name, "User", false, base);  // keep the settings, drop the link to the file
    return true;
}

std::optional<PresetManager::Snapshot> PresetManager::readFile (const juce::File& file) const
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("SpectraHarmoniqPreset"))
        return std::nullopt;

    // Start from the defaults, so a preset saved before a parameter existed still loads.
    auto values = fromOverrides ({});
    for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
    {
        const auto id = e->getStringAttribute ("id");
        for (size_t i = 0; i < params.size(); ++i)
            if (params[i]->getParameterID() == id)
                values[i] = params[i]->getNormalisableRange().snapToLegalValue (static_cast<float> (e->getDoubleAttribute ("value")));
    }

    // Presets saved before the dynamic bands had a Side threshold: start it
    // where the shared threshold was.
    for (const auto& def : dynamicBands)
    {
        const auto sideId = bandParamId (def, ids::sideThreshold);
        if (xml->getChildByAttribute ("id", sideId) == nullptr)
            if (auto* shared = xml->getChildByAttribute ("id", bandParamId (def, ids::threshold)))
                for (size_t i = 0; i < params.size(); ++i)
                    if (params[i]->getParameterID() == sideId)
                        values[i] = static_cast<float> (shared->getDoubleAttribute ("value"));
    }
    return values;
}

void PresetManager::setCurrent (const juce::String& name, const juce::String& group, bool user, const Snapshot& newBase)
{
    base = newBase;
    currentUser = user;
    apvts.state.setProperty (presetNameProp, name, nullptr);
    apvts.state.setProperty (presetGroupProp, group, nullptr);
    apvts.state.setProperty (presetUserProp, user, nullptr);
}

juce::String PresetManager::getCurrentName() const  { return apvts.state.getProperty (presetNameProp, "Init").toString(); }
juce::String PresetManager::getCurrentGroup() const { return apvts.state.getProperty (presetGroupProp, "Utility").toString(); }

bool PresetManager::isModified() const
{
    const auto now = capture();
    if (now.size() != base.size())
        return true;
    for (size_t i = 0; i < now.size(); ++i)
        if (std::abs (now[i] - base[i]) > 1.0e-4f * juce::jmax (1.0f, std::abs (base[i])))
            return true;
    return false;
}

void PresetManager::switchToSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == activeSlot)
        return;

    const Slot current { capture(), base, getCurrentName(), getCurrentGroup(), currentUser };
    slots[static_cast<size_t> (activeSlot)] = current;
    auto& target = slots[static_cast<size_t> (slot)];
    if (! target.has_value())
        target = current;

    activeSlot = slot;
    apply (target->values);
    setCurrent (target->name, target->group, target->user, target->base);
}

void PresetManager::copyActiveToOther()
{
    slots[static_cast<size_t> (1 - activeSlot)] = Slot { capture(), base, getCurrentName(), getCurrentGroup(), currentUser };
}

juce::File PresetManager::getUserDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
#if JUCE_MAC
        .getChildFile ("Application Support")
#endif
        .getChildFile ("SPECTRA").getChildFile ("SPECTRA HARMONIQ").getChildFile ("Presets");
}

} // namespace sh
