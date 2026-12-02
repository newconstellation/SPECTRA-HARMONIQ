// Offline demo renderer: real processor + real editor, frame by frame.
//
// Usage: sh_demo_render <input audio> <start seconds> <out.wav> <still dir>  > frames.bgra
//
// Writes raw 1920x1080 BGRA frames (30 fps) to stdout, the processed audio to
// <out.wav> when done, and a few PNG stills into <still dir>.

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <BinaryData.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cstdio>

using namespace juce;

namespace
{
constexpr int width = 1920, height = 1080, fps = 30;
constexpr double totalSeconds = 80.0;
constexpr float uiScale = 1.08f;

const Colour ink { 0xffe8eef6 }, dimInk { 0xff8d99a8 }, copper { 0xffe0904c }, bgTop { 0xff121822 }, bgBottom { 0xff07090d };

struct Fonts
{
    Typeface::Ptr michroma = Typeface::createSystemTypefaceFor (BinaryData::MichromaRegular_ttf, (size_t) BinaryData::MichromaRegular_ttfSize);
    Typeface::Ptr barlowBold = Typeface::createSystemTypefaceFor (BinaryData::BarlowSemiCondensedBold_ttf, (size_t) BinaryData::BarlowSemiCondensedBold_ttfSize);
    Typeface::Ptr barlow = Typeface::createSystemTypefaceFor (BinaryData::BarlowSemiCondensedSemiBold_ttf, (size_t) BinaryData::BarlowSemiCondensedSemiBold_ttfSize);
    Typeface::Ptr mono = Typeface::createSystemTypefaceFor (BinaryData::IBMPlexMonoMedium_ttf, (size_t) BinaryData::IBMPlexMonoMedium_ttfSize);

    static Font make (Typeface::Ptr tf, float h, float kerning = 0.0f)
    {
        return Font (FontOptions (tf).withHeight (h).withKerningFactor (kerning));
    }
};

struct Cue
{
    double t0, t1;
    String tag, title, body;
    Rectangle<float> focus;   // in panel (design) coordinates; empty = none
};

// Panel regions, read off the 1280 x 866 design.
const Rectangle<float> rCurve { 66, 55, 1148, 256 }, rBypass { 1196, 6, 68, 34 }, rTone { 103, 320, 760, 402 },
    rLowBand { 230, 320, 128, 402 }, rDyn { 862, 320, 320, 402 }, rDriveBus { 226, 733, 742, 131 },
    rColour { 14, 733, 1252, 131 }, rPreset { 580, 4, 420, 38 };

const std::vector<Cue> cues {
    { 4.5, 11.0, "SOURCE", "Bypassed", "A finished master running straight through.", rBypass },
    { 11.0, 21.0, "MASTERING PRESET", "Open Air Lift", "Six tone bands run in parallel and sum back into the dry signal, like a classic passive EQ.", rCurve },
    { 21.0, 29.0, "A / B", "Compare", "Flip bypass to hear what the parallel bands add.", rBypass },
    { 29.0, 38.0, "MASTERING PRESET", "Tight Low End", "Every band works on Stereo, Mid, Side, or Mid and Side with separate settings.", rTone },
    { 38.0, 46.0, "MONITORING", "Band Solo", "Solo any band to hear only its region. Here: the Low band.", rLowBand },
    { 46.0, 55.0, "MASTERING PRESET", "Wide & Deep", "Two dynamic bands act only when the signal crosses their threshold.", rDyn },
    { 55.0, 64.0, "MIX BUS PRESET", "Warm Drive", "A parallel drive bus with Tape, Tube and Iron voicings, fed by per-band sends, up to 4x oversampled.", rDriveBus },
    { 64.0, 72.5, "MASTERING PRESET", "Gentle Glow", "Input transformer and tilt drive add analog colour around the tone bank.", rColour },
};

struct PresetCue { double t; const char* name; };
const std::vector<PresetCue> presetCues { { 11.0, "Open Air Lift" }, { 29.0, "Tight Low End" }, { 46.0, "Wide & Deep" },
                                          { 55.0, "Warm Drive" },    { 64.0, "Gentle Glow" } };

bool bypassAt (double t)
{
    if (t < 11.0) return true;
    if (t >= 21.0 && t < 29.0) return static_cast<int> ((t - 21.0) / 2.0) % 2 == 0;   // on, off, on, off
    return false;
}

int soloAt (double t) { return (t >= 39.0 && t < 45.5) ? 1 : -1; }

float smooth (double x)
{
    x = jlimit (0.0, 1.0, x);
    return static_cast<float> (x * x * (3.0 - 2.0 * x));
}

void pumpMessages()
{
    for (int i = 0; i < 50; ++i)
        if (CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0, true) != kCFRunLoopRunHandledSource)
            break;
}

/** Morphs every sound parameter from where it is to a preset, over a short time. */
struct Morph
{
    double t0 = -1.0, duration = 1.4;
    std::vector<RangedAudioParameter*> params;
    std::vector<float> from, to;

    void start (sh::SpectraHarmoniqProcessor& p, const String& presetName, double t)
    {
        params.clear(); from.clear(); to.clear();
        for (auto* raw : p.getParameters())
            if (auto* rp = dynamic_cast<RangedAudioParameter*> (raw))
                if (rp->getParameterID() != sh::ids::bypass && rp->getParameterID() != sh::ids::oversampling)
                    params.push_back (rp);

        for (auto* rp : params) from.push_back (rp->getValue());
        for (auto& preset : p.presets.getPresets())
            if (preset.name == presetName)
                p.presets.load (preset);
        for (auto* rp : params) to.push_back (rp->getValue());
        t0 = t;
        apply (0.0f);
    }

    void update (double t)
    {
        if (t0 < 0.0) return;
        const auto k = smooth ((t - t0) / duration);
        apply (k);
        if (k >= 1.0f) t0 = -1.0;
    }

    void apply (float k)
    {
        for (size_t i = 0; i < params.size(); ++i)
        {
            const auto v = params[i]->isDiscrete() ? (k < 0.5f ? from[i] : to[i]) : from[i] + (to[i] - from[i]) * k;
            if (std::abs (v - params[i]->getValue()) > 1.0e-6f)
                params[i]->setValueNotifyingHost (v);
        }
    }
};

void drawTracked (Graphics& g, const String& text, Font font, float x, float y, Justification j, float w = 0.0f)
{
    g.setFont (font);
    if (w <= 0.0f) w = (float) width;
    g.drawText (text, Rectangle<float> (x, y, w, font.getHeight() * 1.3f), j, false);
}

void drawBrandCard (Graphics& g, const Fonts& f, float alpha, bool outro)
{
    if (alpha <= 0.0f) return;
    g.saveState();
    g.beginTransparencyLayer (alpha);
    g.setGradientFill (ColourGradient (bgTop, 0, 0, bgBottom, 0, (float) height, false));
    g.fillAll();

    const auto big = Fonts::make (f.michroma, 76.0f, 0.06f);
    const auto left = String ("SPECTRA"), right = String ("HARMONIQ");
    const auto gap = 46.0f;
    const auto wl = GlyphArrangement::getStringWidth (big, left), wr = GlyphArrangement::getStringWidth (big, right);
    const auto total = wl + gap + wr;
    const auto x0 = (width - total) * 0.5f, y0 = outro ? 380.0f : 420.0f;
    g.setColour (ink);
    g.setFont (big);
    g.drawSingleLineText (left, (int) x0, (int) (y0 + 76));
    g.drawSingleLineText (right, (int) (x0 + wl + gap), (int) (y0 + 76));
    g.setColour (copper);
    g.fillRect (x0 + wl + gap * 0.5f - 2.5f, y0 + 8, 5.0f, 76.0f);

    g.setColour (dimInk);
    drawTracked (g, "PARALLEL  TONE  ENGINE", Fonts::make (f.barlow, 30.0f, 0.25f), 0, y0 + 122, Justification::centred);

    if (outro)
    {
        g.setColour (ink.withAlpha (0.9f));
        drawTracked (g, String::fromUTF8 ("Six parallel tone bands  \xc2\xb7  Mid/Side on every band  \xc2\xb7  Two dynamic bands  \xc2\xb7  Parallel drive bus"),
                     Fonts::make (f.barlow, 30.0f), 0, y0 + 230, Justification::centred);
        g.setColour (copper);
        drawTracked (g, String::fromUTF8 ("AU  \xc2\xb7  VST3  \xc2\xb7  macOS"), Fonts::make (f.mono, 26.0f, 0.1f), 0, y0 + 290, Justification::centred);
    }
    else
    {
        g.setColour (copper);
        drawTracked (g, String::fromUTF8 ("MASTERING EQ  \xc2\xb7  DEMO"), Fonts::make (f.mono, 24.0f, 0.1f), 0, y0 + 180, Justification::centred);
    }
    g.endTransparencyLayer();
    g.restoreState();
}

const Cue* cueAt (double t)
{
    for (auto& c : cues)
        if (t >= c.t0 && t < c.t1)
            return &c;
    return nullptr;
}

} // namespace

int main (int argc, char** argv)
{
    if (argc < 5)
    {
        std::fprintf (stderr, "usage: sh_demo_render <input> <start seconds> <out.wav> <still dir>\n");
        return 1;
    }

    ScopedJuceInitialiser_GUI gui;
    Fonts fonts;

    // ---- Source audio ----
    AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (File (String (CharPointer_UTF8 (argv[1])))));
    if (reader == nullptr) { std::fprintf (stderr, "cannot read input\n"); return 1; }

    const double sr = reader->sampleRate;
    const int spf = static_cast<int> (sr / fps);
    const int totalFrames = static_cast<int> (totalSeconds * fps);
    const int totalSamples = spf * totalFrames;
    AudioBuffer<float> source (2, totalSamples), output (2, totalSamples);
    source.clear();
    reader->read (&source, 0, totalSamples, static_cast<juce::int64> (std::atof (argv[2]) * sr), true, true);

    // Fade the excerpt in and out so it doesn't start or stop abruptly.
    source.applyGainRamp (0, static_cast<int> (sr * 1.5), 0.0f, 1.0f);
    const int fadeStart = static_cast<int> (sr * 75.5);
    source.applyGainRamp (fadeStart, totalSamples - fadeStart, 1.0f, 0.0f);

    const File stillDir { String (CharPointer_UTF8 (argv[4])) };
    stillDir.createDirectory();

    // ---- Plugin ----
    sh::SpectraHarmoniqProcessor processor;
    processor.setPlayConfigDetails (2, 2, sr, spf);
    processor.prepareToPlay (sr, spf);
    for (auto& preset : processor.presets.getPresets())
        if (preset.name == "Init")
            processor.presets.load (preset);
    auto* bypass = processor.getBypassParameter();

    std::unique_ptr<AudioProcessorEditor> editor (processor.createEditor());
    editor->setSize (sh::SpectraHarmoniqEditor::designWidth, sh::SpectraHarmoniqEditor::designHeight);
    sh::ui::Panel* panel = nullptr;
    for (auto* child : editor->getChildren())
        if (auto* p = dynamic_cast<sh::ui::Panel*> (child))
            panel = p;

    const float plugW = 1280 * uiScale, plugH = 866 * uiScale;
    const float plugX = std::round ((width - plugW) * 0.5f), plugY = 22.0f;
    auto toScreen = [&] (Rectangle<float> r) { return (r * uiScale).translated (plugX, plugY); };

    Morph morph;
    size_t nextPreset = 0;
    MidiBuffer midi;
    std::vector<uint8_t> rowBuffer (static_cast<size_t> (width) * 4);

    for (int frame = 0; frame < totalFrames; ++frame)
    {
        const double t = frame / static_cast<double> (fps);

        // ---- Timeline ----
        if (nextPreset < presetCues.size() && t >= presetCues[nextPreset].t)
            morph.start (processor, presetCues[nextPreset++].name, t);
        morph.update (t);

        const float wantBypass = bypassAt (t) ? 1.0f : 0.0f;
        if (bypass->getValue() != wantBypass)
            bypass->setValueNotifyingHost (wantBypass);
        if (processor.getSoloBand() != soloAt (t))
            processor.setSoloBand (soloAt (t));

        // ---- Audio ----
        AudioBuffer<float> block (2, spf);
        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, source, ch, frame * spf, spf);
        processor.processBlock (block, midi);
        for (int ch = 0; ch < 2; ++ch)
            output.copyFrom (ch, frame * spf, block, ch, 0, spf);

        // ---- UI ----
        pumpMessages();
        if (panel != nullptr)
            panel->tick();

        Image canvas (Image::ARGB, width, height, false);
        {
            Graphics g (canvas);
            g.setGradientFill (ColourGradient (bgTop, 0, 0, bgBottom, 0, (float) height, false));
            g.fillAll();

            auto shot = editor->createComponentSnapshot (editor->getLocalBounds(), true, uiScale);
            g.drawImageAt (shot, (int) plugX, (int) plugY);
            g.setColour (Colours::white.withAlpha (0.06f));
            g.drawRect (Rectangle<float> (plugX - 1, plugY - 1, plugW + 2, plugH + 2), 1.0f);

            // Spotlight on the region the caption talks about.
            if (auto* cue = cueAt (t); cue != nullptr && ! cue->focus.isEmpty())
            {
                const auto a = smooth ((t - cue->t0 - 0.3) / 0.5) * (1.0f - smooth ((t - (cue->t1 - 0.4)) / 0.4));
                const auto focus = toScreen (cue->focus);
                Path dim;
                dim.addRectangle (plugX, plugY, plugW, plugH);
                dim.addRoundedRectangle (focus, 8.0f);
                dim.setUsingNonZeroWinding (false);
                g.setColour (Colours::black.withAlpha (0.42f * a));
                g.fillPath (dim);
                g.setColour (copper.withAlpha (a));
                g.drawRoundedRectangle (focus, 8.0f, 2.5f);
            }

            // Caption bar.
            const float capY = plugY + plugH + 14.0f;
            if (auto* cue = cueAt (t))
            {
                const auto a = smooth ((t - cue->t0) / 0.35) * (1.0f - smooth ((t - (cue->t1 - 0.3)) / 0.3));
                g.setColour (copper.withAlpha (a));
                const auto tagFont = Fonts::make (fonts.mono, 17.0f, 0.12f);
                drawTracked (g, cue->tag, tagFont, plugX, capY, Justification::left, 600);

                g.setColour (ink.withAlpha (a));
                auto title = cue->title;
                if (cue->title == "Compare")
                    title << String::fromUTF8 ("  \xe2\x80\x94  ") << (bypassAt (t) ? "BYPASSED" : "ENGAGED");
                drawTracked (g, title, Fonts::make (fonts.barlowBold, 38.0f), plugX, capY + 22, Justification::left, plugW);

                g.setColour (dimInk.withAlpha (a));
                drawTracked (g, cue->body, Fonts::make (fonts.barlow, 25.0f), plugX + 340, capY + 32, Justification::right, plugW - 340);
            }

            // Progress line along the bottom.
            g.setColour (copper.withAlpha (0.8f));
            g.fillRect (0.0f, height - 3.0f, (float) (width * (t / totalSeconds)), 3.0f);

            // Title and outro cards.
            drawBrandCard (g, fonts, 1.0f - smooth ((t - 3.4) / 1.0), false);
            drawBrandCard (g, fonts, smooth ((t - 72.6) / 0.9), true);
        }

        // Stills for the one sheet.
        if (frame == 19 * fps || frame == 60 * fps || frame == 50 * fps)
        {
            auto hi = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
            const auto name = frame == 19 * fps ? "open-air-lift" : (frame == 60 * fps ? "warm-drive" : "wide-and-deep");
            for (auto [img, suffix] : { std::pair { hi, "@2x" }, std::pair { canvas, "-frame" } })
            {
                auto file = stillDir.getChildFile (String (name) + suffix + ".png");
                file.deleteFile();
                FileOutputStream out (file);
                PNGImageFormat().writeImageToStream (img, out);
            }
        }

        const Image::BitmapData bits (canvas, Image::BitmapData::readOnly);
        for (int y = 0; y < height; ++y)
        {
            auto* line = bits.getLinePointer (y);
            for (int x = 0; x < width; ++x)
            {
                const auto px = reinterpret_cast<const PixelARGB*> (line + x * bits.pixelStride);
                auto* d = rowBuffer.data() + x * 4;
                d[0] = px->getBlue(); d[1] = px->getGreen(); d[2] = px->getRed(); d[3] = 255;
            }
            std::fwrite (rowBuffer.data(), 1, rowBuffer.size(), stdout);
        }

        if (frame % (fps * 5) == 0)
            std::fprintf (stderr, "frame %d / %d\n", frame, totalFrames);
    }
    std::fflush (stdout);

    // One gain for the whole clip (bypassed and engaged alike) so the peak sits at -1 dBFS.
    const auto peak = jmax (output.getMagnitude (0, 0, totalSamples), output.getMagnitude (1, 0, totalSamples));
    const auto trim = peak > 0.0f ? Decibels::decibelsToGain (-1.0f) / peak : 1.0f;
    output.applyGain (jmin (trim, 1.0f));
    std::fprintf (stderr, "output peak %.2f dBFS, trim %.2f dB\n", Decibels::gainToDecibels (peak), Decibels::gainToDecibels (jmin (trim, 1.0f)));

    const File outFile { String (CharPointer_UTF8 (argv[3])) };
    outFile.deleteFile();
    WavAudioFormat wav;
    std::unique_ptr<AudioFormatWriter> writer (wav.createWriterFor (new FileOutputStream (outFile), sr, 2, 24, {}, 0));
    writer->writeFromAudioSampleBuffer (output, 0, totalSamples);
    writer.reset();

    editor.reset();
    return 0;
}
