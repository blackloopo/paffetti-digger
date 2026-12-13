#include "PluginEditor.h"
#include "BinaryData.h"

using R = juce::Rectangle<int>;
using J = juce::Justification;

static const char* kMuteIds[stem::count] = { "muteVox", "muteDrums", "muteBass", "muteMusic" };
static const char* kSoloIds[stem::count] = { "soloVox", "soloDrums", "soloBass", "soloMusic" };

juce::Colour pal::ofStem (int s)
{
    switch (s)
    {
        case stem::vox:   return aqua;
        case stem::drums: return orange;
        case stem::bass:  return yellow;
        case stem::music: return green;
        default:          return cream;
    }
}

// ======================= font =======================
static juce::Typeface::Ptr pixelFace()
{
    static auto t = juce::Typeface::createSystemTypefaceFor (BinaryData::PressStart2PRegular_ttf, BinaryData::PressStart2PRegular_ttfSize);
    return t;
}
static juce::Typeface::Ptr vtFace()
{
    static auto t = juce::Typeface::createSystemTypefaceFor (BinaryData::VT323Regular_ttf, BinaryData::VT323Regular_ttfSize);
    return t;
}
juce::Font RetroFonts::pixel (float h) { return juce::Font (juce::FontOptions (pixelFace()).withHeight (h)); }
juce::Font RetroFonts::vt (float h)    { return juce::Font (juce::FontOptions (vtFace()).withHeight (h)); }

// testo a pixel: se è più lungo dello spazio si rimpicciolisce invece di tagliarsi
static void pixelText (juce::Graphics& g, const juce::String& t, R r, float size, juce::Colour c, J j = J::centredLeft)
{
    float h = size;
    auto f = RetroFonts::pixel (h);
    const float avail = (float) r.getWidth();
    while (h > 5.0f && juce::GlyphArrangement::getStringWidth (f, t) > avail) { h -= 1.0f; f = RetroFonts::pixel (h); }
    const float w = juce::GlyphArrangement::getStringWidth (f, t);
    if (w > avail && w > 0.0f) f.setHorizontalScale (juce::jmax (0.6f, avail / w));
    g.setFont (f); g.setColour (c);
    g.drawText (t, r, j, false);
}

static void vtText (juce::Graphics& g, const juce::String& t, R r, float size, juce::Colour c, J j = J::centredLeft)
{
    auto f = RetroFonts::vt (size);
    const float w = juce::GlyphArrangement::getStringWidth (f, t), avail = (float) r.getWidth();
    if (w > avail && w > 0.0f) f.setHorizontalScale (juce::jmax (0.7f, avail / w));
    g.setFont (f); g.setColour (c);
    g.drawText (t, r, j, true);
}

static void panelBox (juce::Graphics& g, R r, juce::Colour fill = pal::panel)
{
    g.setColour (fill); g.fillRect (r);
    g.setColour (pal::edge); g.drawRect (r, 3);
    g.setColour (pal::rim); g.drawRect (r.reduced (3), 2);
}

// sei puntini: "questo si trascina"
static void grip (juce::Graphics& g, int x, int cy, juce::Colour c)
{
    g.setColour (c);
    for (int row = -1; row <= 1; ++row)
        for (int col = 0; col < 2; ++col) g.fillRect (x + col * 5, cy + row * 5 - 1, 3, 3);
}

static void heart (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, bool filled)
{
    juce::Path p;
    const float w = r.getWidth(), h = r.getHeight(), x = r.getX(), y = r.getY();
    p.startNewSubPath (x + w * 0.5f, y + h);
    p.lineTo (x, y + h * 0.42f); p.lineTo (x, y + h * 0.2f); p.lineTo (x + w * 0.2f, y); p.lineTo (x + w * 0.36f, y);
    p.lineTo (x + w * 0.5f, y + h * 0.18f);
    p.lineTo (x + w * 0.64f, y); p.lineTo (x + w * 0.8f, y); p.lineTo (x + w, y + h * 0.2f); p.lineTo (x + w, y + h * 0.42f);
    p.closeSubPath();
    g.setColour (c);
    if (filled) g.fillPath (p); else g.strokePath (p, juce::PathStrokeType (2.0f));
}

// ======================= look and feel (menu a tendina) =======================
RetroLNF::RetroLNF()
{
    setColour (juce::ResizableWindow::backgroundColourId, pal::bg);
    setColour (juce::PopupMenu::backgroundColourId, pal::bg);
    setColour (juce::PopupMenu::textColourId, pal::yellow);
    setColour (juce::PopupMenu::headerTextColourId, pal::orange);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, pal::orange);
    setColour (juce::PopupMenu::highlightedTextColourId, pal::bg);
    setColour (juce::AlertWindow::backgroundColourId, pal::panel);
    setColour (juce::AlertWindow::textColourId, pal::cream);
    setColour (juce::AlertWindow::outlineColourId, pal::orange);
    setColour (juce::TextButton::buttonColourId, pal::orange);
    setColour (juce::TextButton::textColourOffId, pal::bg);
}
juce::Font RetroLNF::getPopupMenuFont()                            { return RetroFonts::vt (22.0f); }
juce::Font RetroLNF::getAlertWindowMessageFont()                   { return RetroFonts::vt (22.0f); }
juce::Font RetroLNF::getAlertWindowTitleFont()                     { return RetroFonts::pixel (11.0f); }
juce::Font RetroLNF::getTextButtonFont (juce::TextButton&, int)    { return RetroFonts::pixel (9.0f); }

// ======================= pannello =======================
DiggerPanel::DiggerPanel (DiggerProcessor& p) : proc (p)
{
    setOpaque (true);
    setWantsKeyboardFocus (false);
    lastPos.fill (-1.0f);
    defs = proc.getPadDefs();
    rebuildPeaks();
    startTimerHz (30);
}

DiggerPanel::~DiggerPanel() { stopTimer(); }

float DiggerPanel::par (const char* id) const   { return proc.apvts.getRawParameterValue (id)->load(); }

void DiggerPanel::setPar (const char* id, float v)
{
    if (auto* p = proc.apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        p->endChangeGesture();
    }
}

bool DiggerPanel::stemAudible (int s) const
{
    bool anySolo = false;
    for (int i = 0; i < stem::count; ++i) anySolo = anySolo || on (kSoloIds[i]);
    return anySolo ? on (kSoloIds[s]) : ! on (kMuteIds[s]);
}

bool DiggerPanel::padAudible (int pad) const
{
    if (! proc.padIsAudible (pad)) return false;
    const int s = defs[(size_t) pad].stem;
    if (s != stem::full) return stemAudible (s);
    for (int i = 0; i < stem::count; ++i) if (stemAudible (i)) return true;
    return false;
}

juce::String DiggerPanel::padLengthText (int beats) const
{
    if (beats % 4 == 0) return juce::String (beats / 4) + (beats == 4 ? " BAR" : " BARS");
    return juce::String (beats) + (beats == 1 ? " BEAT" : " BEATS");
}

void DiggerPanel::hint (const juce::String& t)   { hintText = t; hintTicks = 90; repaint (rOverview()); }

void DiggerPanel::selectPad (int pad)
{
    proc.selectedPad = juce::jlimit (0, kNumPads - 1, pad);
    repaint();
}

R DiggerPanel::rStep (int i, int total) const
{
    const int col = i % 16, row = i / 16;
    const int x = 34 + col * 57 + (col / 4) * 8;
    if (total <= 16) return { x, 896 + dy, 53, 46 };
    return { x, 896 + dy + row * 25, 53, 21 };
}

// ---------------------------------------------------------------- forme d'onda dei pad
void DiggerPanel::rebuildPeaks()
{
    defs = proc.getPadDefs();
    const int bars = 46;
    for (int p = 0; p < kNumPads; ++p)
    {
        auto& v = peaks[(size_t) p];
        v.assign ((size_t) bars, 0.0f);
        auto rec = proc.getPadRecord (p);
        if (rec == nullptr) continue;
        const auto& d = defs[(size_t) p];
        const int s0 = juce::jlimit (0, rec->numSamples, (int) std::lround (rec->padStart (d) * rec->sampleRate));
        const int s1 = juce::jlimit (0, rec->numSamples, (int) std::lround (rec->padEnd (d) * rec->sampleRate));
        if (s1 - s0 < bars) continue;
        float top = 0.02f;
        for (int b = 0; b < bars; ++b)
        {
            const int a = s0 + (int) ((juce::int64) (s1 - s0) * b / bars), e = s0 + (int) ((juce::int64) (s1 - s0) * (b + 1) / bars);
            float pk = 0.0f;
            for (int i = a; i < e; i += 6)
            {
                float x = 0.0f;
                if (d.stem == stem::full) { for (int s = 0; s < stem::count; ++s) x += rec->stems[s].getSample (0, i); }
                else x = rec->stems[d.stem].getSample (0, i);
                pk = juce::jmax (pk, std::abs (x));
            }
            v[(size_t) b] = pk;
            top = juce::jmax (top, pk);
        }
        for (auto& x : v) x = std::pow (x / top, 0.7f);
    }
}

// ---------------------------------------------------------------- aggiornamento
double DiggerPanel::stateHash() const
{
    double h = proc.recordVersion() * 7.0 + proc.selectedPad * 3.1 + (pickMode ? 0.7 : 0.0) + (proc.isRendering() ? 0.3 : 0.0);
    int k = 1;
    for (auto* p : proc.getParameters()) h += p->getValue() * (1.0 + 0.37 * k++);
    h += proc.crate.numReady() * 11.0 + proc.crate.numKept() * 13.0 + proc.crate.numRecords() * 17.5 + (proc.crate.isDigging() ? 0.9 : 0.0);
    h += std::floor (proc.crate.digProgress() * 100.0) * 0.01;
    h += std::round (proc.effectiveTempo() * 10.0) * 19.0;
    h += proc.filterSource.load() * 23.0 + proc.filterEra.load() * 29.0 + proc.filterKey.load() * 31.0 + (proc.filterBpm.load() ? 37.0 : 0.0);
    h += (double) (proc.getStatus().hashCode() % 1000) + (double) (hintTicks > 0 ? hintText.hashCode() % 997 : 0);
    h += proc.canGoBack() ? 0.11 : 0.0;
    for (int p = 0; p < kNumPads; ++p)
    {
        for (int k = 0; k < DiggerProcessor::fxCount; ++k) h += proc.getPadFx (p, k) * (0.0021 * (k + 1) + 0.00031 * p);
        h += (proc.padSolo[(size_t) p].load() ? 0.71 * (p + 1) : 0.0) + (proc.padMute[(size_t) p].load() ? 1.13 * (p + 1) : 0.0);
    }
    h += (fxOpen ? 9.1 : 0.0) + (zoomOpen ? 4.7 : 0.0);
    h += proc.keysPad.load() * 3.3 + (proc.crate.isPreparingYours() ? 5.5 : 0.0) + (proc.crate.getFast() ? 7.7 : 0.0);
    for (int p = 0; p < kNumPads; ++p)
    {
        h += proc.getSlices (p) * (p + 3) * 0.7 + (proc.isHeld (p) ? (p + 1) * 41.0 : 0.0) + proc.selSlice[(size_t) p].load() * (p + 1) * 0.37;
        for (int k = 0; k < DiggerProcessor::kMaxSlices; ++k)
            for (int q = 0; q < DiggerProcessor::slCount; ++q) h += proc.getSliceParam (p, k, q) * (0.0013 * (k + 1) + 0.017 * q + 0.0007 * p);
        for (int t = 0; t < DiggerProcessor::kMaxSteps; ++t) h += proc.getStepSlice (p, t) * 0.00011 * (t + 1) * (p + 1);
        for (int e = 0; e < DiggerProcessor::envCount; ++e) h += proc.getPadEnv (p, e) * (0.001 + p * 0.0003 + e * 0.00007);
    }
    for (int p = 0; p < kNumPads; ++p) for (int s = 0; s < DiggerProcessor::kMaxSteps; ++s) if (proc.getStep (p, s)) h += (p + 1) * (s + 2) * 0.013;
    return h;
}

void DiggerPanel::timerCallback()
{
    if (hintTicks > 0) --hintTicks;
    if (proc.recordVersion() != seenVersion) { seenVersion = proc.recordVersion(); rebuildPeaks(); }

    const double h = stateHash();
    if (std::abs (h - seenHash) > 1.0e-9) { seenHash = h; repaint(); return; }

    // mentre suona: si ridisegnano solo i pad in movimento, la forma d'onda grande e i passi
    bool moving = false;
    for (int p = 0; p < kNumPads; ++p)
    {
        const float pos = proc.padPosition (p);
        if (pos >= 0.0f || lastPos[(size_t) p] >= 0.0f) { repaint (rPad (p)); moving = true; }
        lastPos[(size_t) p] = pos;
    }
    if (moving) repaint (rOverWave().expanded (2));
    if (moving && zoomOpen) repaint (rZoomArea().expanded (4));
    const int st = proc.currentStep();
    if (st != seenStep) { seenStep = st; repaint (rStepRow()); }
}

// ======================= mattoncini =======================
R DiggerPanel::key (juce::Graphics& g, R r, juce::Colour face) const
{
    const bool down = r == pressedRect;
    auto f = down ? r.translated (0, 2) : r;
    g.setColour (pal::edge); g.fillRect (f.translated (0, down ? 1 : 3));
    g.setColour (face); g.fillRect (f);
    g.setColour (face.brighter (0.22f)); g.fillRect (f.getX() + 3, f.getY() + 3, f.getWidth() - 6, 2);
    g.setColour (face.darker (0.25f)); g.fillRect (f.getX() + 3, f.getBottom() - 5, f.getWidth() - 6, 2);
    g.setColour (pal::edge); g.drawRect (f, 3);
    return f;
}

void DiggerPanel::btn (juce::Graphics& g, R r, const juce::String& t, juce::Colour accent, bool lit, float size) const
{
    auto f = key (g, r, lit ? accent : pal::body);
    pixelText (g, t, f.reduced (6, 0), size, lit ? pal::bg : accent, J::centred);
}

void DiggerPanel::toggle (juce::Graphics& g, R r, const juce::String& t, juce::Colour accent, bool isOn, float size) const
{
    auto f = key (g, r, pal::body);
    const int tw = juce::jmin (f.getWidth() - 30, (int) std::ceil (juce::GlyphArrangement::getStringWidth (RetroFonts::pixel (size), t)));
    const int x0 = f.getCentreX() - (tw + 16) / 2;
    R led (x0, f.getCentreY() - 5, 9, 9);
    if (isOn) { g.setColour (accent.withAlpha (0.28f)); g.fillRect (led.expanded (3)); }
    g.setColour (isOn ? accent : pal::edge); g.fillRect (led);
    if (isOn) { g.setColour (juce::Colours::white.withAlpha (0.7f)); g.fillRect (led.getX() + 2, led.getY() + 2, 3, 3); }
    else { g.setColour (pal::rim.brighter (0.3f)); g.drawRect (led, 1); }
    pixelText (g, t, { led.getRight() + 7, f.getY(), tw + 2, f.getHeight() }, size, isOn ? pal::cream : pal::tan);
}

void DiggerPanel::fader (juce::Graphics& g, R t, float norm, bool centreTick) const
{
    const int cy = t.getCentreY();
    g.setColour (pal::edge); g.fillRect (t.getX(), cy - 4, t.getWidth(), 8);
    g.setColour (pal::rim.brighter (0.2f)); g.drawRect (t.getX(), cy - 4, t.getWidth(), 8, 1);
    if (centreTick) { g.setColour (pal::tan); g.fillRect (t.getCentreX() - 1, t.getY(), 2, 4); g.fillRect (t.getCentreX() - 1, t.getBottom() - 4, 2, 4); }
    const int hw = 14;
    const int hx = t.getX() + juce::roundToInt (juce::jlimit (0.0f, 1.0f, norm) * (float) (t.getWidth() - hw));
    R h (hx, t.getY(), hw, t.getHeight());
    g.setColour (pal::edge); g.fillRect (h.translated (0, 2));
    g.setColour (pal::yellow); g.fillRect (h);
    g.setColour (juce::Colour (0xfffff3d6)); g.fillRect (h.getX() + 2, h.getY() + 2, hw - 4, 2);
    g.setColour (pal::edge); g.drawRect (h, 2); g.fillRect (h.getX() + 4, h.getCentreY() - 1, hw - 8, 2);
}

void DiggerPanel::lcdBtn (juce::Graphics& g, R r, const juce::String& t, bool lit) const
{
    const bool down = r == pressedRect;
    g.setColour (lit ? pal::yellow : (down ? pal::yellow.withAlpha (0.3f) : pal::screen)); g.fillRect (r);
    g.setColour (pal::yellow); g.drawRect (r, 2);
    pixelText (g, t, r.reduced (6, 0), 9.0f, lit ? pal::bg : pal::yellow, J::centred);
}

// ======================= disegno =======================
void DiggerPanel::paint (juce::Graphics& g)
{
    g.fillAll (pal::bg);
    // riga incisa e viti, come sul pannello del Dub Chords
    g.setColour (pal::edge); g.fillRect (0, 70, W, 3);
    g.setColour (pal::rim);  g.fillRect (0, 73, W, 1);
    for (auto p : { juce::Point<float> (8.0f, 9.0f), juce::Point<float> ((float) W - 8.0f, 9.0f),
                    juce::Point<float> (8.0f, (float) H - 8.0f), juce::Point<float> ((float) W - 8.0f, (float) H - 8.0f) })
    {
        g.setColour (pal::edge); g.fillEllipse (p.x - 4.0f, p.y - 3.0f, 8.0f, 8.0f);
        g.setColour (pal::rim.brighter (0.5f)); g.fillEllipse (p.x - 4.0f, p.y - 4.0f, 8.0f, 8.0f);
        g.setColour (pal::edge); g.drawLine (p.x - 2.5f, p.y + 2.5f, p.x + 2.5f, p.y - 2.5f, 1.4f);
    }

    const auto clip = g.getClipBounds();
    if (clip.intersects (R (0, 0, W, 70)))   paintTop (g);
    if (clip.intersects (R (0, 74, W, 160))) paintInfo (g);
    if (clip.intersects (rOverview()))       { if (fxOpen) paintFx (g); else paintOverview (g); }
    if (zoomOpen) { if (clip.intersects (rZoomArea().expanded (4))) paintZoom (g); }
    else for (int p = 0; p < kNumPads; ++p) if (clip.intersects (rPad (p).expanded (4))) paintPad (g, p);
    if (clip.intersects (R (0, 688, W, 64))) paintStems (g);
    if (clip.intersects (rEdit()))           paintEdit (g);
    if (clip.intersects (R (0, 756 + dy, W, 70))) paintNav (g);
    if (clip.intersects (rSeq()))            paintSeq (g);
}

void DiggerPanel::paintTop (juce::Graphics& g)
{
    const juce::Colour stripes[] = { pal::yellow, pal::orange, pal::red, pal::aqua, pal::green };
    for (int i = 0; i < 5; ++i) { g.setColour (stripes[i]); g.fillRect (18 + i * 6, 22, 6, 40); }
    g.setColour (pal::edge); g.drawRect (16, 20, 34, 44, 2);
    auto title = [&g] (const juce::String& t, int y, juce::Colour c)
    {
        g.setFont (RetroFonts::pixel (14.0f));
        g.setColour (juce::Colour (0xff6b2a0c)); g.drawText (t, 62, y + 4, 140, 18, J::centredLeft);
        g.setColour (pal::red);                  g.drawText (t, 60, y + 2, 140, 18, J::centredLeft);
        g.setColour (c);                         g.drawText (t, 58, y, 140, 18, J::centredLeft);
    };
    title ("PAFFETTI", 21, pal::yellow);
    title ("DIGGER", 43, pal::orange);

    auto rec = proc.getRecord();
    struct Chip { const char* name; juce::String value; bool active; juce::Colour c; bool menu; };
    const int fs = proc.filterSource.load(), fe = proc.filterEra.load();
    juce::String keyText = "ANY";
    if (proc.filterKey.load() == 1)
        keyText = rec != nullptr && rec->camelot.isNotEmpty() ? "MATCH " + transposeCamelot (rec->camelot, juce::roundToInt (par ("pitch"))) : juce::String ("MATCH");
    const Chip chips[4] = { { "SOURCE", proc.sourceNames[fs], fs > 0, pal::yellow, true },
                            { "ERA", proc.eraNames[fe], fe > 0, pal::green, true },
                            { "BPM", proc.filterBpm.load() ? juce::String ("LIVE +/-6") : juce::String ("ANY"), proc.filterBpm.load(), pal::orange, false },
                            { "KEY", keyText, proc.filterKey.load() == 1, pal::aqua, false } };
    for (int i = 0; i < 4; ++i)
    {
        auto f = key (g, rChip (i), pal::body);
        const auto& c = chips[i];
        pixelText (g, c.name, { f.getX() + 10, f.getY() + 8, 70, 8 }, 6.0f, c.active ? c.c : pal::tan);
        pixelText (g, c.value, { f.getX() + 10, f.getY() + 21, f.getWidth() - 30, 14 }, 8.0f, c.active ? pal::cream : pal::tan.brighter (0.2f));
        R led (f.getRight() - 19, f.getY() + 9, 8, 8);
        g.setColour (c.active ? c.c : pal::edge); g.fillRect (led);
        if (c.menu) pixelText (g, "v", { f.getRight() - 20, f.getY() + 23, 10, 10 }, 7.0f, pal::tan);
    }

    btn (g, rRandom(), "RANDOM", pal::yellow, false);
    {
        auto f = key (g, rKept(), pal::body);
        const int n = proc.crate.numKept();
        heart (g, { (float) f.getX() + 9.0f, (float) f.getCentreY() - 6.0f, 13.0f, 12.0f }, n > 0 ? pal::red : pal::tan, n > 0);
        pixelText (g, juce::String (n), { f.getX() + 25, f.getY(), f.getWidth() - 30, f.getHeight() }, 8.0f, pal::cream, J::centred);
    }
    {
        auto f = key (g, rSettings(), pal::body);
        const int xs[3] = { 12, 26, 18 };
        for (int i = 0; i < 3; ++i)
        {
            const int y = f.getY() + 14 + i * 8;
            g.setColour (pal::tan); g.fillRect (f.getX() + 10, y, f.getWidth() - 20, 2);
            g.setColour (pal::cream); g.fillRect (f.getX() + xs[i], y - 2, 5, 6);
        }
    }
}

void DiggerPanel::paintInfo (juce::Graphics& g)
{
    auto rec = proc.getRecord();
    const int st = juce::roundToInt (par ("pitch"));

    // ---- schermino: che disco è
    {
        auto r = rLcd();
        g.setColour (pal::red); g.fillRect (r);
        g.setColour (pal::edge); g.fillRect (r.reduced (2));
        g.setColour (pal::screen); g.fillRect (r.reduced (5));
        g.setColour (juce::Colour (0xff6b3d18)); g.drawRect (r.reduced (5), 2);
        juce::String l1 = "NO RECORD ON THE DECK", l2 = "PRESS NEXT RECORD", l3;
        if (rec != nullptr)
        {
            l1 = rec->title.toUpperCase();
            l2 = rec->artist.isNotEmpty() ? rec->artist.toUpperCase() : juce::String ("UNKNOWN ARTIST");
            l3 = rec->source.toUpperCase() + "  " + juce::String (rec->bpm, 1) + " BPM  " + rec->camelot;
        }
        else if (! proc.crate.engineLooksValid()) l3 = "ENGINE FOLDER NOT SET: SEE SETTINGS";
        else l3 = juce::String (proc.crate.numRecords()) + " RECORDS IN THE CRATE";
        vtText (g, l1, { 32, 86, 344, 30 }, 32.0f, pal::yellow);
        vtText (g, l2, { 32, 117, 344, 24 }, 24.0f, pal::orange);
        vtText (g, l3, { 32, 144, 344, 22 }, 20.0f, pal::cream);
        lcdBtn (g, rPrev(), "<", false);
        lcdBtn (g, rNextSmall(), ">", false);
        const bool kept = rec != nullptr && proc.crate.isKept (rec->folder);
        lcdBtn (g, rKeep(), kept ? "KEPT" : "KEEP", kept);
        heart (g, { (float) rKeep().getX() + 12.0f, (float) rKeep().getCentreY() - 6.0f, 13.0f, 12.0f }, kept ? pal::red : pal::yellow, kept);
        lcdBtn (g, rLoad(), proc.crate.isPreparingYours() ? "LOADING" : "LOAD...", proc.crate.isPreparingYours());
        g.setColour (juce::Colours::black.withAlpha (0.20f));
        for (int y = r.getY() + 7; y < r.getBottom() - 7; y += 3) g.fillRect (r.getX() + 7, y, r.getWidth() - 14, 1);
    }

    // ---- tempo e tonalità
    {
        panelBox (g, rTempo());
        const bool recTempo = on ("recTempo");
        const double bpm = proc.effectiveTempo();
        const auto txt = std::abs (bpm - std::round (bpm)) < 0.05 ? juce::String (juce::roundToInt (bpm)) : juce::String (bpm, 1);
        pixelText (g, txt, { 414, 89, 106, 24 }, 22.0f, pal::yellow);
        const int trim = juce::roundToInt (par ("trim"));
        const auto sub = recTempo ? juce::String ("RECORD BPM") : (trim == 0 ? juce::String ("BPM = LIVE") : "LIVE " + juce::String (trim > 0 ? "+" : "") + juce::String (trim));
        pixelText (g, sub, { 414, 116, 106, 8 }, 6.0f, pal::tan);
        btn (g, rBpmMinus(), "-", recTempo ? pal::rim.brighter (0.3f) : pal::cream, false, 10.0f);
        btn (g, rBpmPlus(), "+", recTempo ? pal::rim.brighter (0.3f) : pal::cream, false, 10.0f);
        toggle (g, rRecTempo(), "RECORD'S TEMPO", pal::orange, recTempo);
        pixelText (g, "KEY", { 414, 180, 26, 34 }, 7.0f, pal::tan);
        juce::String keyText = "--";
        if (rec != nullptr && rec->camelot.isNotEmpty())
        {
            const bool follows = ! on ("tape") || st != 0;       // col nastro e senza pitch la tonalità segue il cambio di velocità: non la indoviniamo
            const auto cam = transposeCamelot (rec->camelot, st);
            keyText = cam + " " + camelotToKeyName (cam);
            juce::ignoreUnused (follows);
        }
        vtText (g, keyText, { 443, 180, 79, 34 }, 22.0f, pal::yellow);
        btn (g, rKeyMinus(), "-", pal::cream, false, 10.0f);
        btn (g, rKeyPlus(), "+", pal::cream, false, 10.0f);
    }

    // ---- intonazione
    {
        panelBox (g, rPitch());
        pixelText (g, "PITCH", { 638, 89, 80, 18 }, 8.0f, pal::tan);
        vtText (g, juce::String (st > 0 ? "+" : "") + juce::String (st) + " ST", { 738, 87, 98, 22 }, 24.0f, pal::yellow, J::centredRight);
        fader (g, rPitchSlider(), (float) (st + 12) / 24.0f, true);
        pixelText (g, "-12", { 638, 146, 40, 8 }, 6.0f, pal::tan);
        pixelText (g, "0", { 638, 146, 198, 8 }, 6.0f, pal::tan, J::centred);
        pixelText (g, "+12", { 796, 146, 40, 8 }, 6.0f, pal::tan, J::centredRight);
        toggle (g, rTape(), "TAPE", pal::orange, on ("tape"));
        toggle (g, rGate(), "GATE", pal::green, on ("gate"));
    }

    // ---- come suonano i pad
    const bool loop = par ("mode") < 0.5f;
    btn (g, rMode (0), "LOOP", pal::green, loop, 9.0f);
    {
        const bool s = on ("sync");
        auto f = key (g, rSync(), s ? pal::aqua : pal::body);
        pixelText (g, "SYNC", f.reduced (4, 0), 8.0f, s ? pal::bg : pal::aqua, J::centred);
    }
    btn (g, rMode (1), "TRIG", pal::green, ! loop, 11.0f);
    btn (g, rMode (2), "PICK", pal::aqua, pickMode, 11.0f);
}

bool DiggerPanel::isKnob (int k)
{
    switch (k)
    {
        case DiggerProcessor::fxLow: case DiggerProcessor::fxMid: case DiggerProcessor::fxHigh: case DiggerProcessor::fxComp:
        case DiggerProcessor::fxCut: case DiggerProcessor::fxRes: case DiggerProcessor::fxMod: case DiggerProcessor::fxLfoRate:
        case DiggerProcessor::fxLfoDepth: case DiggerProcessor::fxDelay: case DiggerProcessor::fxFeedback: return true;
        default: return false;
    }
}

juce::Point<int> DiggerPanel::knobPos (int k) const
{
    switch (k)
    {
        case DiggerProcessor::fxLow:      return { 88, 316 };
        case DiggerProcessor::fxMid:      return { 126, 316 };
        case DiggerProcessor::fxHigh:     return { 164, 316 };
        case DiggerProcessor::fxComp:     return { 214, 312 };
        case DiggerProcessor::fxCut:      return { 276, 310 };
        case DiggerProcessor::fxRes:      return { 320, 318 };
        case DiggerProcessor::fxMod:      return { 432, 312 };
        case DiggerProcessor::fxLfoRate:  return { 482, 316 };
        case DiggerProcessor::fxLfoDepth: return { 524, 316 };
        case DiggerProcessor::fxDelay:    return { 630, 312 };
        case DiggerProcessor::fxFeedback: return { 674, 318 };
        default:                          return { -100, -100 };
    }
}

int DiggerPanel::knobRadius (int k) const
{
    switch (k)
    {
        case DiggerProcessor::fxCut: case DiggerProcessor::fxDelay: case DiggerProcessor::fxComp: case DiggerProcessor::fxMod: return 19;
        default: return 13;
    }
}

void DiggerPanel::knob (juce::Graphics& g, juce::Point<int> c, int radius, float norm, bool bipolar, juce::Colour col,
                        const juce::String& label, const juce::String& value) const
{
    const float cx = (float) c.x, cy = (float) c.y, r = (float) radius;
    const float a0 = juce::MathConstants<float>::pi * 0.75f, a1 = juce::MathConstants<float>::pi * 2.25f;
    const float av = a0 + juce::jlimit (0.0f, 1.0f, norm) * (a1 - a0);
    // tacche intorno
    for (int t = 0; t <= 10; ++t)
    {
        const float a = a0 + (a1 - a0) * (float) t / 10.0f;
        g.setColour (pal::rim.brighter (0.4f));
        g.fillRect (juce::Rectangle<float> (cx + std::cos (a) * (r + 6.0f) - 1.5f, cy + std::sin (a) * (r + 6.0f) - 1.5f, 3.0f, 3.0f));
    }
    // arco del valore
    juce::Path arc;
    const float from = bipolar ? (a0 + a1) * 0.5f : a0;
    arc.addCentredArc (cx, cy, r + 2.0f, r + 2.0f, 0.0f, juce::jmin (from, av) + juce::MathConstants<float>::halfPi,
                       juce::jmax (from, av) + juce::MathConstants<float>::halfPi, true);
    g.setColour (col); g.strokePath (arc, juce::PathStrokeType (3.0f));
    // corpo
    g.setColour (pal::edge); g.fillEllipse (cx - r, cy - r + 3.0f, r * 2.0f, r * 2.0f);
    g.setColour (pal::body.brighter (0.15f)); g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
    g.setColour (pal::body.darker (0.2f)); g.fillEllipse (cx - r * 0.72f, cy - r * 0.72f, r * 1.44f, r * 1.44f);
    g.setColour (pal::edge); g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, 2.0f);
    // indicatore
    g.setColour (pal::cream);
    g.drawLine (cx + std::cos (av) * r * 0.25f, cy + std::sin (av) * r * 0.25f, cx + std::cos (av) * r * 0.9f, cy + std::sin (av) * r * 0.9f, 3.0f);
    pixelText (g, label, { c.x - 50, c.y - radius - 22, 100, 10 }, 6.0f, pal::tan, J::centred);
    vtText (g, value, { c.x - 50, c.y + radius + 5, 100, 18 }, 18.0f, pal::yellow, J::centred);
}

void DiggerPanel::paintFx (juce::Graphics& g)
{
    const int sel = proc.selectedPad;
    const auto col = pal::ofStem (defs[(size_t) sel].stem);
    panelBox (g, rOverview(), pal::edge);
    R head (28, 250, 30, 98);
    g.setColour (col); g.fillRect (head);
    pixelText (g, "FX", { 28, 258, 30, 12 }, 7.0f, pal::bg, J::centred);
    pixelText (g, "PAD", { 28, 292, 30, 10 }, 5.0f, pal::bg, J::centred);
    pixelText (g, juce::String (sel + 1), { 28, 306, 30, 22 }, 14.0f, pal::bg, J::centred);
    auto sep = [&g] (int x) { g.setColour (pal::rim); g.fillRect (x, 252, 2, 96); };
    sep (64); sep (184); sep (242); sep (338); sep (456); sep (600); sep (784);
    auto db = [] (float v) { return std::abs (v) < 0.05f ? juce::String ("0") : (v > 0 ? "+" : "") + juce::String (v, 1); };
    auto pct = [] (float v) { return v < 0.01f ? juce::String ("OFF") : juce::String (juce::roundToInt (v * 100.0f)); };
    auto get = [this, sel] (int k) { return proc.getPadFx (sel, k); };

    // EQ
    pixelText (g, "EQ", { 70, 250, 110, 10 }, 6.0f, pal::cream);
    const char* bands[3] = { "LOW", "MID", "HIGH" };
    for (int b = 0; b < 3; ++b)
    {
        const int k = DiggerProcessor::fxLow + b;
        knob (g, knobPos (k), knobRadius (k), (get (k) + 24.0f) / 36.0f, false, pal::cream, bands[b], db (get (k)));
    }
    // COMP
    pixelText (g, "COMP", { 190, 250, 50, 10 }, 6.0f, pal::red);
    knob (g, knobPos (DiggerProcessor::fxComp), knobRadius (DiggerProcessor::fxComp), get (DiggerProcessor::fxComp), false, pal::red, "", pct (get (DiggerProcessor::fxComp)));
    // FILTER
    const float cut = get (DiggerProcessor::fxCut);
    pixelText (g, "FILTER", { 248, 250, 90, 10 }, 6.0f, pal::orange);
    knob (g, knobPos (DiggerProcessor::fxCut), knobRadius (DiggerProcessor::fxCut), (cut + 1.0f) * 0.5f, true, pal::orange, "",
          std::abs (cut) < 0.01f ? juce::String ("OFF") : (cut < 0 ? "LP" : "HP") + juce::String (juce::roundToInt (std::abs (cut) * 100.0f)));
    knob (g, knobPos (DiggerProcessor::fxRes), knobRadius (DiggerProcessor::fxRes), get (DiggerProcessor::fxRes), false, pal::orange, "RES",
          juce::String (juce::roundToInt (get (DiggerProcessor::fxRes) * 100.0f)));
    // PHASER / FLANGER
    const int mt = juce::roundToInt (get (DiggerProcessor::fxModType));
    btn (g, rModType (0), "PHASER", pal::green, mt == 0, 5.0f);
    btn (g, rModType (1), "FLANGER", pal::green, mt == 1, 5.0f);
    knob (g, knobPos (DiggerProcessor::fxMod), knobRadius (DiggerProcessor::fxMod), get (DiggerProcessor::fxMod), false, pal::green, "", pct (get (DiggerProcessor::fxMod)));
    // LFO
    static const char* rates[7] = { "1/16", "1/8", "1/4", "1/2", "1BAR", "2BAR", "4BAR" };
    static const char* shapes[3] = { "SINE", "TRI", "SQR" };
    pixelText (g, "LFO", { 462, 250, 40, 10 }, 6.0f, pal::yellow);
    const int rate = juce::roundToInt (get (DiggerProcessor::fxLfoRate));
    knob (g, knobPos (DiggerProcessor::fxLfoRate), knobRadius (DiggerProcessor::fxLfoRate), (float) rate / 6.0f, false, pal::yellow, "RATE", rates[juce::jlimit (0, 6, rate)]);
    knob (g, knobPos (DiggerProcessor::fxLfoDepth), knobRadius (DiggerProcessor::fxLfoDepth), get (DiggerProcessor::fxLfoDepth), false, pal::yellow, "DEPTH", pct (get (DiggerProcessor::fxLfoDepth)));
    btn (g, rLfoBtn (0), "FILT", pal::yellow, get (DiggerProcessor::fxLfoFilter) > 0.5f, 5.0f);
    btn (g, rLfoBtn (1), "MOD", pal::yellow, get (DiggerProcessor::fxLfoMod) > 0.5f, 5.0f);
    btn (g, rLfoBtn (2), shapes[juce::jlimit (0, 2, juce::roundToInt (get (DiggerProcessor::fxLfoShape)))], pal::cream, false, 5.0f);
    // TAPE DELAY
    pixelText (g, "TAPE DELAY", { 606, 250, 90, 10 }, 6.0f, pal::aqua);
    knob (g, knobPos (DiggerProcessor::fxDelay), knobRadius (DiggerProcessor::fxDelay), get (DiggerProcessor::fxDelay), false, pal::aqua, "", pct (get (DiggerProcessor::fxDelay)));
    knob (g, knobPos (DiggerProcessor::fxFeedback), knobRadius (DiggerProcessor::fxFeedback), get (DiggerProcessor::fxFeedback) / 0.9f, false, pal::aqua, "FDBK",
          juce::String (juce::roundToInt (get (DiggerProcessor::fxFeedback) / 0.9f * 100.0f)));
    const int tm = juce::roundToInt (get (DiggerProcessor::fxTime));
    const char* times[4] = { "1/16", "1/8", "1/8.", "1/4" };
    for (int i = 0; i < 4; ++i) btn (g, rDlTime (i), times[i], pal::aqua, tm == i, 5.0f);
    // BEAT REPEAT: suona solo finché tieni premuto
    const bool rp = get (DiggerProcessor::fxRepeat) > 0.5f;
    btn (g, rRepeat(), rp ? "REPEATING" : "HOLD: REPEAT", pal::yellow, rp, 7.0f);
    const int gr = juce::roundToInt (get (DiggerProcessor::fxGrid));
    const char* grids[4] = { "1/4", "1/8", "1/16", "1/32" };
    for (int i = 0; i < 4; ++i) btn (g, rGrid (i), grids[i], pal::yellow, gr == i, 6.0f);
    pixelText (g, "CLOSE FX", rFxClose(), 6.0f, pal::tan, J::centred);
}

void DiggerPanel::buildZoomPeaks()
{
    const int p = proc.selectedPad;
    zoomPeaksPad = p; zoomPeaksVersion = seenVersion;
    const int cols = 313;
    zoomPeaks.assign ((size_t) cols, 0.0f);
    auto rec = proc.getPadRecord (p);
    if (rec == nullptr) return;
    const auto& d = defs[(size_t) p];
    const int s0 = juce::jlimit (0, rec->numSamples, (int) std::lround (rec->padStart (d) * rec->sampleRate));
    const int s1 = juce::jlimit (0, rec->numSamples, (int) std::lround (rec->padEnd (d) * rec->sampleRate));
    if (s1 - s0 < cols) return;
    float top = 0.02f;
    for (int b = 0; b < cols; ++b)
    {
        const int a = s0 + (int) ((juce::int64) (s1 - s0) * b / cols), e = s0 + (int) ((juce::int64) (s1 - s0) * (b + 1) / cols);
        float pk = 0.0f;
        for (int i = a; i < e; i += 2)
        {
            float x = 0.0f;
            if (rec->mixOnly) x = rec->mix.getSample (0, i);
            else if (d.stem == stem::full) { for (int s = 0; s < stem::count; ++s) x += rec->stems[s].getSample (0, i); }
            else x = rec->stems[d.stem].getSample (0, i);
            pk = juce::jmax (pk, std::abs (x));
        }
        zoomPeaks[(size_t) b] = pk;
        top = juce::jmax (top, pk);
    }
    for (auto& x : zoomPeaks) x = std::pow (x / top, 0.7f);
}

void DiggerPanel::paintZoom (juce::Graphics& g)
{
    const int p = proc.selectedPad;
    if (zoomPeaksPad != p || zoomPeaksVersion != seenVersion) buildZoomPeaks();
    const auto& d = defs[(size_t) p];
    const auto col = pal::ofStem (d.stem);
    auto area = rZoomArea();
    g.setColour (pal::edge); g.fillRect (area.translated (0, 3));
    g.setColour (pal::body); g.fillRect (area);
    g.setColour (pal::cream); g.drawRect (area, 3);
    R strip (area.getX() + 3, area.getY() + 3, area.getWidth() - 6, 26);
    g.setColour (col); g.fillRect (strip);
    const int ns = proc.sliceCount (p);
    pixelText (g, "PAD " + juce::String (p + 1) + "  " + stem::label (d.stem) + "  " + padLengthText (d.numBeats)
                   + (ns > 0 ? "  -  " + juce::String (ns) + " SLICES: CLICK ONE TO PICK IT, DRAG IT OUT FOR THE WAV" : juce::String ("  -  TURN ON SLICE TO CUT IT")),
               { strip.getX() + 10, strip.getY(), strip.getWidth() - 140, strip.getHeight() }, 8.0f, pal::bg);
    btn (g, rZoomClose(), "CLOSE ZOOM", pal::cream, false, 6.0f);

    auto w = rZoomWave();
    g.setColour (pal::screen); g.fillRect (w);
    g.setColour (pal::edge); g.drawRect (w, 2);
    auto in = w.reduced (6, 8);
    // battiti e battute
    for (int b = 0; b <= d.numBeats; ++b)
    {
        const int x = in.getX() + in.getWidth() * b / juce::jmax (1, d.numBeats);
        g.setColour (b % 4 == 0 ? pal::rim.brighter (0.4f) : pal::rim);
        g.fillRect (x, in.getY(), b % 4 == 0 ? 2 : 1, in.getHeight());
    }
    // fette: zone alterne, quella scelta illuminata, numero in alto
    const auto pts = proc.slicePoints (p);
    const int cur = proc.selSlice[(size_t) p].load();
    for (size_t k = 0; k + 1 < pts.size(); ++k)
    {
        const int xa = in.getX() + juce::roundToInt ((float) in.getWidth() * pts[k]);
        const int xb = in.getX() + juce::roundToInt ((float) in.getWidth() * pts[k + 1]);
        g.setColour ((int) k == cur ? pal::aqua.withAlpha (0.25f) : (k % 2 ? pal::cream.withAlpha (0.04f) : pal::bg.withAlpha (0.0f)));
        g.fillRect (xa, in.getY(), juce::jmax (1, xb - xa), in.getHeight());
        R num (xa + 3, in.getY() + 2, 26, 16);
        g.setColour ((int) k == cur ? pal::aqua : pal::body); g.fillRect (num);
        pixelText (g, juce::String ((int) k + 1), num, 7.0f, (int) k == cur ? pal::bg : pal::cream, J::centred);
        if (k > 0) { g.setColour (pal::cream); g.fillRect (xa, in.getY(), 2, in.getHeight()); }
    }
    // forma d'onda grande
    const int n = (int) zoomPeaks.size();
    const float pos = proc.padPosition (p);
    for (int b = 0; b < n; ++b)
    {
        const int x = in.getX() + in.getWidth() * b / n;
        const int h = 3 + juce::roundToInt (zoomPeaks[(size_t) b] * (float) (in.getHeight() - 30));
        const bool done = pos >= 0.0f && (float) b / (float) n < pos;
        g.setColour (done ? juce::Colours::white : col);
        g.fillRect (x, in.getCentreY() + 8 - h / 2, 2, h);
    }
    if (pos >= 0.0f) { g.setColour (juce::Colours::white); g.fillRect (in.getX() + juce::roundToInt (pos * (float) in.getWidth()) - 1, w.getY() + 2, 3, w.getHeight() - 4); }
}

void DiggerPanel::paintOverview (juce::Graphics& g)
{
    auto rec = proc.getRecord();
    panelBox (g, rOverview(), pal::edge);
    const int sel = proc.selectedPad;

    // riga di testo: cosa sta succedendo
    const int keys = proc.keysPad.load();
    juce::String left = keys >= 0 ? "KEYS ON: THE MIDI KEYBOARD PLAYS THE SLICES OF PAD " + juce::String (keys + 1) + " FROM C1"
                                  : juce::String ("TAP A PAD  -  MIDI NOTES C1 TO G1  -  DRAG A NUMBER TO MOVE ITS START");
    juce::Colour lc = pal::tan;
    const auto status = proc.getStatus();
    if (status.isNotEmpty())        { left = status; lc = pal::orange; }
    else if (hintTicks > 0)         { left = hintText; lc = pal::yellow; }
    else if (proc.isRendering())    { left = "TUNING THE PADS TO THE TEMPO..."; lc = pal::orange; }
    else if (pickMode)              { left = "PICK: CLICK THE WAVE WHERE PAD " + juce::String (sel + 1) + " MUST START (CMD = NO SNAP)"; lc = pal::aqua; }
    else if (proc.getPadRecord (sel) != rec && rec != nullptr) { left = "PAD " + juce::String (sel + 1) + " IS HELD FROM ANOTHER RECORD"; lc = pal::red; }
    else if (rec == nullptr)        { left = "NOTHING LOADED YET"; }
    pixelText (g, left, { 30, 250, 800, 10 }, 7.0f, lc);
    if (rec != nullptr)
    {
        const int secs = juce::roundToInt (rec->seconds());
        pixelText (g, juce::String (secs / 60) + ":" + juce::String (secs % 60).paddedLeft ('0', 2), { 880, 250, 90, 10 }, 7.0f, pal::tan, J::centredRight);
    }

    auto wave = rOverWave();
    g.setColour (pal::screen); g.fillRect (wave.expanded (2, 0));
    if (rec == nullptr || rec->seconds() <= 0.0)
    {
        g.setColour (pal::rim); g.fillRect (wave.getX(), wave.getCentreY(), wave.getWidth(), 1);
        return;
    }
    const double total = rec->seconds();
    auto xOf = [&] (double seconds) { return wave.getX() + juce::roundToInt (juce::jlimit (0.0, 1.0, seconds / total) * wave.getWidth()); };

    // battute (e battiti in PICK)
    for (int b = 0; b < rec->numBeats(); ++b)
    {
        const bool bar = b % 4 == 0;
        if (! bar && ! pickMode) continue;
        g.setColour (bar ? pal::rim.brighter (0.25f) : pal::rim.withAlpha (0.7f));
        g.fillRect (xOf (rec->beatTime (b)), bar ? wave.getY() : wave.getY() + 16, 1, bar ? wave.getHeight() : wave.getHeight() - 32);
    }

    // il pezzo del pad scelto (se viene da questo disco)
    auto fromHere = [&] (int p) { return proc.getPadRecord (p) == rec; };
    const auto& sd = defs[(size_t) sel];
    int selA = -100, selB = -100;
    if (fromHere (sel))
    {
        selA = xOf (rec->padStart (sd)); selB = xOf (rec->padEnd (sd));
        g.setColour (pal::ofStem (sd.stem).withAlpha (0.16f)); g.fillRect (selA, wave.getY(), juce::jmax (2, selB - selA), wave.getHeight());
    }

    // forma d'onda a barrette
    const int n = wave.getWidth() / 5;
    const int cols = (int) rec->overview.size();
    float top = 0.05f;
    for (auto v : rec->overview) top = juce::jmax (top, v);
    for (int b = 0; b < n && cols > 0; ++b)
    {
        const int a = b * cols / n, e = juce::jmax (a + 1, (b + 1) * cols / n);
        float v = 0.0f;
        for (int c = a; c < e && c < cols; ++c) v = juce::jmax (v, rec->overview[(size_t) c]);
        const int h = 3 + juce::roundToInt (std::pow (v / top, 0.8f) * (float) (wave.getHeight() - 5));
        const int x = wave.getX() + b * 5;
        const bool inSel = x + 3 > selA && x < selB;
        g.setColour (inSel ? pal::cream : pal::orange);
        g.fillRect (x, wave.getCentreY() - h / 2, 3, h);
    }
    // fette del pad scelto
    if (fromHere (sel))
    {
        const auto pts = proc.slicePoints (sel);
        for (size_t k = 1; k + 1 < pts.size(); ++k)
        {
            g.setColour (pal::cream.withAlpha (0.8f));
            g.fillRect (selA + juce::roundToInt ((float) (selB - selA) * pts[k]), wave.getY() + 4, 1, wave.getHeight() - 8);
        }
    }

    // targhette dei pad
    auto mk = rMarkers();
    auto marker = [&] (int p)
    {
        const auto& d = defs[(size_t) p];
        const int x = juce::jlimit (mk.getX(), mk.getRight() - 16, xOf (rec->padStart (d)));
        R m (x, mk.getY() + 1, 16, 16);
        if (p == sel) { g.setColour (pal::cream); g.fillRect (m.expanded (2)); }
        g.setColour (pal::ofStem (d.stem)); g.fillRect (m);
        g.setColour (pal::edge); g.drawRect (m, 1);
        pixelText (g, juce::String (p + 1), m.translated (1, 1), 8.0f, pal::bg, J::centred);
        g.setColour (pal::ofStem (d.stem).withAlpha (p == sel ? 0.9f : 0.45f));
        g.fillRect (xOf (rec->padStart (d)), mk.getBottom(), 2, wave.getY() - mk.getBottom() + (p == sel ? wave.getHeight() : 6));
    };
    for (int p = 0; p < kNumPads; ++p) if (p != sel && fromHere (p)) marker (p);
    if (fromHere (sel)) marker (sel);

    // dove sta suonando ogni pad
    for (int p = 0; p < kNumPads; ++p)
    {
        const float pos = proc.padPosition (p);
        if (pos < 0.0f || ! fromHere (p)) continue;
        const auto& d = defs[(size_t) p];
        const double t0 = rec->padStart (d), t1 = rec->padEnd (d);
        g.setColour (juce::Colours::white); g.fillRect (xOf (t0 + (t1 - t0) * pos) - 1, wave.getY(), 2, wave.getHeight());
    }
}

void DiggerPanel::paintPad (juce::Graphics& g, int p)
{
    auto r = rPad (p);
    const auto& d = defs[(size_t) p];
    const bool sel = p == proc.selectedPad;
    const auto col = pal::ofStem (d.stem);
    const float pos = proc.padPosition (p);
    const bool playing = pos >= 0.0f;
    auto rec = proc.getPadRecord (p);
    const bool heldPad = proc.isHeld (p);
    const bool foreign = rec != nullptr && rec != proc.getRecord();

    g.setColour (pal::edge); g.fillRect (r.translated (0, 3));
    g.setColour (sel ? pal::body : pal::panel); g.fillRect (r);
    g.setColour (sel ? pal::cream : pal::edge); g.drawRect (r, 3);
    if (! sel) { g.setColour (pal::rim); g.drawRect (r.reduced (3), 1); }

    // fascia colorata: numero, stem, lunghezza
    R strip (r.getX() + 3, r.getY() + 3, r.getWidth() - 6, 20);
    g.setColour (col); g.fillRect (strip);
    g.setColour (col.darker (0.35f)); g.fillRect (strip.getX(), strip.getBottom() - 2, strip.getWidth(), 2);
    pixelText (g, juce::String (p + 1), { strip.getX() + 7, strip.getY() + 1, 30, 18 }, 11.0f, pal::bg);
    {
        auto h = rPadHold (p);
        g.setColour (heldPad ? pal::red : col.darker (0.3f)); g.fillRect (h);
        g.setColour (pal::edge); g.drawRect (h, 1);
        pixelText (g, "HOLD", h.reduced (3, 0), 6.0f, heldPad ? pal::cream : pal::bg, J::centred);
    }
    for (int k = 0; k < 2; ++k)
    {
        const bool lit = k == 0 ? proc.padSolo[(size_t) p].load() : proc.padMute[(size_t) p].load();
        auto b = k == 0 ? rPadSolo (p) : rPadMute (p);
        g.setColour (lit ? (k == 0 ? pal::yellow : pal::red) : col.darker (0.3f)); g.fillRect (b);
        g.setColour (pal::edge); g.drawRect (b, 1);
        pixelText (g, k == 0 ? "S" : "M", b, 6.0f, lit && k == 1 ? pal::cream : pal::bg, J::centred);
    }
    pixelText (g, juce::String (stem::label (d.stem)) + " " + padLengthText (d.numBeats) + " v",
               { strip.getX() + 120, strip.getY() + 1, strip.getWidth() - 124, 18 }, 7.0f, pal::bg, J::centredRight);
    if (proc.padHasFx (p))
    {
        R fx (r.getX() + 11, r.getY() + 31, 22, 12);
        g.setColour (pal::orange); g.fillRect (fx);
        pixelText (g, "FX", fx, 6.0f, pal::bg, J::centred);
    }

    // forma d'onda del loop
    auto w = rPadWave (p);
    g.setColour (pal::screen); g.fillRect (w);
    g.setColour (playing ? col : pal::edge); g.drawRect (w, playing ? 2 : 1);
    const auto& pk = peaks[(size_t) p];
    const int n = (int) pk.size();
    auto in = w.reduced (5, 4);
    const int step = in.getWidth() / juce::jmax (1, n);
    const int x0 = in.getX() + (in.getWidth() - step * n) / 2;
    const bool emptyStem = rec != nullptr && d.stem != stem::full && rec->stemEmpty[d.stem];
    for (int b = 0; b < n; ++b)
    {
        const int h = 3 + juce::roundToInt (pk[(size_t) b] * (float) (in.getHeight() - 3));
        const bool done = playing && (float) b / (float) n < pos;
        g.setColour (done ? juce::Colours::white : col);
        g.fillRect (x0 + b * step, in.getCentreY() - h / 2, juce::jmax (1, step - 1), h);
    }
    if (const auto pts = proc.slicePoints (p); pts.size() >= 2)
    {
        // la fetta scelta illuminata, i tagli scuri, il numero della fetta in basso
        const int cur = proc.selSlice[(size_t) p].load();
        if (cur >= 0 && (size_t) cur + 1 < pts.size())
        {
            const int xa = in.getX() + juce::roundToInt ((float) in.getWidth() * pts[(size_t) cur]);
            const int xb = in.getX() + juce::roundToInt ((float) in.getWidth() * pts[(size_t) cur + 1]);
            g.setColour (pal::aqua.withAlpha (0.22f)); g.fillRect (xa, w.getY() + 2, juce::jmax (2, xb - xa), w.getHeight() - 4);
        }
        for (size_t k = 1; k + 1 < pts.size(); ++k)
        {
            const int x = in.getX() + juce::roundToInt ((float) in.getWidth() * pts[k]);
            g.setColour (pal::screen); g.fillRect (x - 1, w.getY() + 2, 3, w.getHeight() - 4);
            g.setColour (pal::cream.withAlpha (0.9f)); g.fillRect (x, w.getY() + 2, 1, 5); g.fillRect (x, w.getBottom() - 7, 1, 5);
        }
        if (proc.keysPad.load() == p)
        {
            R kt (w.getRight() - 40, w.getBottom() - 14, 37, 12);
            g.setColour (pal::aqua); g.fillRect (kt);
            pixelText (g, "KEYS", kt.reduced (2, 0), 6.0f, pal::bg, J::centred);
        }
    }
    {
        auto z = rZoomBtn (p);
        g.setColour (pal::body); g.fillRect (z);
        g.setColour (col); g.drawRect (z, 1);
        pixelText (g, "ZOOM", z.reduced (2, 0), 5.0f, col, J::centred);
    }
    if (foreign)
    {
        R tag (w.getX() + 3, w.getY() + 3, w.getWidth() - 40, 12);
        g.setColour (pal::bg.withAlpha (0.8f)); g.fillRect (tag);
        pixelText (g, "FROM " + rec->title.toUpperCase(), tag.reduced (3, 0), 6.0f, pal::red);
    }
    if (emptyStem) pixelText (g, "NO " + juce::String (stem::label (d.stem)) + " IN THIS RECORD", w.reduced (6, 0), 6.0f, pal::tan, J::centred);
    if (playing) { g.setColour (juce::Colours::white); g.fillRect (in.getX() + juce::roundToInt (pos * (float) in.getWidth()) - 1, w.getY() + 2, 2, w.getHeight() - 4); }

    // da trascinare in Live
    for (int k = 0; k < 2; ++k)
    {
        auto f = key (g, k == 0 ? rPadWav (p) : rPadMidi (p), pal::body);
        grip (g, f.getX() + 14, f.getCentreY(), pal::tan);
        pixelText (g, k == 0 ? "WAV" : "MIDI", { f.getX() + 30, f.getY(), f.getWidth() - 36, f.getHeight() }, 8.0f, pal::cream);
    }

    if (! padAudible (p)) { g.setColour (pal::bg.withAlpha (0.62f)); g.fillRect (r.reduced (3)); }
}

void DiggerPanel::paintStems (juce::Graphics& g)
{
    toggle (g, rLock(), "LOCK", pal::red, on ("lock"));
    for (int s = 0; s < stem::count; ++s)
    {
        const bool audible = stemAudible (s);
        const auto col = pal::ofStem (s);
        auto f = key (g, rStem (s), audible ? pal::body : pal::panel);
        g.setColour (audible ? col : pal::rim); g.fillRect (f.getX() + 3, f.getY() + 3, 6, f.getHeight() - 6);
        R led (f.getX() + 15, f.getCentreY() - 5, 9, 9);
        g.setColour (audible ? col : pal::edge); g.fillRect (led);
        if (audible) { g.setColour (juce::Colours::white.withAlpha (0.7f)); g.fillRect (led.getX() + 2, led.getY() + 2, 3, 3); }
        pixelText (g, stem::label (s), { led.getRight() + 6, f.getY(), f.getRight() - led.getRight() - 10, f.getHeight() }, 8.0f, audible ? pal::cream : pal::rim.brighter (0.5f));
        btn (g, rSolo (s), "S", pal::yellow, on (kSoloIds[s]), 9.0f);
    }

    panelBox (g, rTone());
    pixelText (g, "DARK", { 664, 692, 34, 56 }, 6.0f, pal::tan);
    fader (g, rToneSlider(), par ("tone"), true);
    pixelText (g, "BRIGHT", { 934, 692, 44, 56 }, 6.0f, pal::tan);
}

void DiggerPanel::paintEdit (juce::Graphics& g)
{
    const int sel = proc.selectedPad;
    const auto& d = defs[(size_t) sel];
    const auto col = pal::ofStem (d.stem);
    panelBox (g, rEdit());
    R tag (30, 770, 70, 60);
    g.setColour (col); g.fillRect (tag);
    g.setColour (pal::edge); g.drawRect (tag, 2);
    pixelText (g, "PAD", { 36, 780, 60, 12 }, 7.0f, pal::bg, J::centred);
    pixelText (g, juce::String (sel + 1), { 36, 794, 60, 26 }, 20.0f, pal::bg, J::centred);
    btn (g, rFxBtn(), "FX", pal::orange, fxOpen || proc.padHasFx (sel), 8.0f);

    auto screenBox = [&g] (R t, const juce::String& txt, bool lit)
    {
        g.setColour (pal::screen); g.fillRect (t);
        g.setColour (pal::rim); g.drawRect (t, 1);
        vtText (g, txt, t.reduced (4, 0), 21.0f, lit ? pal::yellow : pal::tan, J::centred);
    };

    // ---- prima riga: il pad
    pixelText (g, "START", { 110, 768, 80, 12 }, 6.0f, pal::tan);
    btn (g, rNudge (0), "<<", pal::cream, false, 7.0f);
    btn (g, rNudge (1), "<", pal::cream, false, 7.0f);
    btn (g, rNudge (2), ">", pal::cream, false, 7.0f);
    btn (g, rNudge (3), ">>", pal::cream, false, 7.0f);
    const double ms = d.nudge * 1000.0;
    screenBox (rNudgeText(), std::abs (ms) < 0.05 ? juce::String ("ON GRID") : (ms > 0 ? "+" : "") + juce::String (ms, 1) + "MS", std::abs (ms) >= 0.05);
    btn (g, rAuto(), "AUTO", pal::orange, false, 7.0f);
    pixelText (g, "LENGTH " + padLengthText (d.numBeats), { 410, 768, 90, 12 }, 6.0f, pal::tan);
    btn (g, rHalf(), "/2", pal::cream, false, 8.0f);
    btn (g, rDouble(), "x2", pal::cream, false, 8.0f);
    pixelText (g, "PAD PITCH", { 504, 768, 108, 12 }, 6.0f, pal::tan);
    btn (g, rPadPitchMinus(), "-", pal::cream, false, 8.0f);
    screenBox (rPadPitchText(), (d.pitch > 0 ? "+" : "") + juce::String (d.pitch), d.pitch != 0);
    btn (g, rPadPitchPlus(), "+", pal::cream, false, 8.0f);
    toggle (g, rPadTape(), "TAPE", pal::orange, d.tape, 6.0f);

    static const char* names[DiggerProcessor::envCount] = { "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "VOLUME" };
    for (int k = 0; k < DiggerProcessor::envCount; ++k)
    {
        const float v = proc.getPadEnv (sel, k);
        juce::String vt;
        if (k == DiggerProcessor::envSustain) vt = juce::String (juce::roundToInt (v * 100.0f)) + "%";
        else if (k == DiggerProcessor::envVolume) vt = (v > 0.05f ? "+" : "") + juce::String (v, 1) + "DB";
        else vt = v >= 1000.0f ? juce::String (v / 1000.0f, 2) + "S" : juce::String (juce::roundToInt (v)) + "MS";
        auto r = rEnv (k);
        pixelText (g, names[k], { r.getX(), r.getY(), r.getWidth(), 10 }, 5.0f, pal::tan, J::centred);
        vtText (g, vt, { r.getX(), r.getY() + 10, r.getWidth(), 18 }, 18.0f, pal::yellow, J::centred);
        fader (g, rEnvSlider (k), std::pow ((v - DiggerProcessor::envMin (k)) / (DiggerProcessor::envMax (k) - DiggerProcessor::envMin (k)),
                                            k <= DiggerProcessor::envDecay || k == DiggerProcessor::envRelease ? 1.0f / 3.0f : 1.0f));
    }

    // ---- seconda riga: le fette
    g.setColour (pal::rim); g.fillRect (108, 823, 862, 1);
    const int mode = proc.getSlices (sel);
    btn (g, rSlice(), mode == 0 ? juce::String ("SLICE OFF") : (mode < 0 ? juce::String ("SLICE AUTO") : juce::String (mode) + " SLICES"), pal::aqua, mode != 0, 6.0f);
    toggle (g, rKeys(), "KEYS", pal::aqua, proc.keysPad.load() == sel, 6.0f);
    toggle (g, rHold(), "HOLD", pal::red, proc.isHeld (sel), 6.0f);
    const int n = proc.sliceCount (sel);
    const int cur = juce::jlimit (0, juce::jmax (0, n - 1), proc.selSlice[(size_t) sel].load());
    const bool on = mode != 0 && n > 0;
    btn (g, rSlPrev(), "<", pal::cream, false, 7.0f);
    screenBox (rSlText(), on ? "SLICE " + juce::String (cur + 1) + "/" + juce::String (n) : juce::String ("NO SLICES"), on);
    btn (g, rSlNext(), ">", pal::cream, false, 7.0f);
    const int sp = on ? (int) proc.getSliceParam (sel, cur, DiggerProcessor::slPitch) : 0;
    const float sv = on ? proc.getSliceParam (sel, cur, DiggerProcessor::slVolume) : 0.0f;
    btn (g, rSlPitchMinus(), "-", pal::cream, false, 8.0f);
    screenBox (rSlPitchText(), (sp > 0 ? "+" : "") + juce::String (sp) + "ST", on && sp != 0);
    btn (g, rSlPitchPlus(), "+", pal::cream, false, 8.0f);
    btn (g, rSlVolMinus(), "-", pal::cream, false, 8.0f);
    screenBox (rSlVolText(), (sv > 0.05f ? "+" : "") + juce::String (sv, 1) + "DB", on && std::abs (sv) > 0.05f);
    btn (g, rSlVolPlus(), "+", pal::cream, false, 8.0f);
    toggle (g, rSlRev(), "REV", pal::aqua, on && proc.getSliceParam (sel, cur, DiggerProcessor::slReverse) > 0.5f, 6.0f);
    {
        auto f = key (g, rSlWav(), pal::body);
        grip (g, f.getX() + 11, f.getCentreY(), on ? pal::aqua : pal::rim);
        pixelText (g, "SLICE WAV", { f.getX() + 24, f.getY(), f.getWidth() - 28, f.getHeight() }, 7.0f, on ? pal::aqua : pal::rim.brighter (0.4f));
    }
    if (! on) { g.setColour (pal::panel.withAlpha (0.55f)); g.fillRect (R (288, 826, 478, 40)); g.fillRect (rSlWav()); }
}

void DiggerPanel::paintNav (juce::Graphics& g)
{
    btn (g, rBack(), "< BACK", proc.canGoBack() ? pal::cream : pal::rim.brighter (0.4f), false, 12.0f);
    {
        auto f = key (g, rNext(), pal::yellow);
        g.setColour (juce::Colour (0xfffff3d6)); g.drawRect (f.reduced (3), 2);
        pixelText (g, "NEXT RECORD >", f, 18.0f, pal::bg, J::centred);
    }

    panelBox (g, rCrate());
    auto& crate = proc.crate;
    const int ready = crate.numReady();
    for (int i = 0; i < 3; ++i)
    {
        R sq (754 + i * 13, 772 + dy, 9, 9);
        if (i < ready) { g.setColour (pal::green); g.fillRect (sq); }
        else { g.setColour (pal::green.withAlpha (0.55f)); g.drawRect (sq, 2); }
    }
    vtText (g, juce::String (ready) + " NEW READY", { 796, 765 + dy, 92, 24 }, 20.0f, pal::yellow);
    juce::String right; float prog = 0.0f;
    if (! crate.engineLooksValid())     right = "NO ENGINE";
    else if (crate.isPreparingYours())  { prog = (float) crate.digProgress(); right = "STEMS " + juce::String (juce::roundToInt (prog * 100.0f)) + "%"; }
    else if (crate.isDigging())         { prog = (float) crate.digProgress(); right = "NEXT " + juce::String (juce::roundToInt (prog * 100.0f)) + "%"; }
    else if (! crate.getAutoDig())      right = "AUTO DIG OFF";
    else if (crate.lastMessage().isNotEmpty()) right = "ENGINE ERROR";
    if (right == "ENGINE ERROR") pixelText (g, "CLICK FOR DETAILS", { 754, 807 + dy, 216, 10 }, 5.0f, pal::red);
    else                                right = ready >= 3 ? "CRATE FULL" : "STARTING";
    pixelText (g, right, { 892, 771 + dy, 80, 12 }, 5.0f, right == "ENGINE ERROR" || right == "NO ENGINE" ? pal::red : pal::tan, J::centredRight);
    R bar (754, 795 + dy, 216, 10);
    g.setColour (pal::edge); g.fillRect (bar);
    g.setColour (pal::rim.brighter (0.2f)); g.drawRect (bar, 1);
    g.setColour (pal::orange); g.fillRect (bar.reduced (2).withWidth (juce::roundToInt (prog * (float) (bar.getWidth() - 4))));
}

void DiggerPanel::paintSeq (juce::Graphics& g)
{
    panelBox (g, rSeq());
    const bool seqOn = on ("seqOn");
    const int sel = proc.selectedPad;
    const auto selCol = pal::ofStem (defs[(size_t) sel].stem);

    toggle (g, rSeqToggle(), seqOn ? "SEQ ON" : "SEQ OFF", pal::green, seqOn, 7.0f);
    for (int p = 0; p < kNumPads; ++p)
    {
        const auto col = pal::ofStem (defs[(size_t) p].stem);
        auto f = key (g, rSeqPad (p), p == sel ? col : pal::body);
        if (p == sel) { g.setColour (pal::cream); g.drawRect (f, 2); }
        pixelText (g, juce::String (p + 1), f, 11.0f, p == sel ? pal::bg : pal::cream, J::centred);
        if (proc.padHasSteps (p)) { g.setColour (p == sel ? pal::bg : col); g.fillRect (f.getCentreX() - 8, f.getBottom() - 9, 16, 3); }
    }

    pixelText (g, "SWING", { 498, 842 + dy, 44, 42 }, 7.0f, pal::tan);
    const float sw = par ("swing");
    fader (g, rSwingSlider(), (sw - 50.0f) / 25.0f);
    vtText (g, juce::String (juce::roundToInt (sw)) + "%", { 646, 842 + dy, 48, 42 }, 24.0f, pal::yellow, J::centredRight);

    const int total = proc.numSteps();
    btn (g, rBars (0), "1 BAR", pal::yellow, total == 16, 7.0f);
    btn (g, rBars (1), "2 BARS", pal::yellow, total == 32, 7.0f);
    btn (g, rClear(), "CLEAR", pal::cream, false, 7.0f);
    {
        auto f = key (g, rSeqMidi(), pal::body);
        g.setColour (pal::aqua); g.drawRect (f.reduced (3), 1);
        grip (g, f.getX() + 11, f.getCentreY(), pal::aqua);
        pixelText (g, "MIDI", { f.getX() + 25, f.getY(), f.getWidth() - 30, f.getHeight() }, 8.0f, pal::aqua);
    }

    const int now = proc.currentStep();
    for (int i = 0; i < total; ++i)
    {
        auto r = rStep (i, total);
        const bool isOn = proc.getStep (sel, i), beat = i % 4 == 0;
        const bool down = r == pressedRect;
        auto f = down ? r.translated (0, 1) : r;
        g.setColour (pal::edge); g.fillRect (f.translated (0, 2));
        g.setColour (isOn ? selCol : (beat ? pal::body.brighter (0.12f) : pal::body)); g.fillRect (f);
        g.setColour (isOn ? pal::cream : pal::edge); g.drawRect (f, 2);
        if (! isOn) { g.setColour (beat ? pal::tan.withAlpha (0.6f) : pal::rim.brighter (0.3f)); g.fillRect (f.getCentreX() - 2, f.getCentreY() - 2, 4, 4); }
        else if (proc.getSlices (sel) != 0 && proc.getStepSlice (sel, i) >= 0)
            pixelText (g, juce::String (proc.getStepSlice (sel, i) + 1), f, total > 16 ? 6.0f : 9.0f, pal::bg, J::centred);
        if (i == now) { g.setColour (juce::Colours::white); g.fillRect (f.getX() + 2, f.getY() + 2, f.getWidth() - 4, 4); }
    }

    if (! seqOn)
    {
        g.setColour (pal::panel.withAlpha (0.62f));
        g.fillRect (R (118, 838 + dy, 856, 114));
    }
}

// ======================= mouse =======================
void DiggerPanel::beginFader (const char* id, R track, const juce::MouseEvent& e)
{
    dragParam = proc.apvts.getParameter (id);
    if (dragParam == nullptr) return;
    drag = Drag::fader; dragTrack = track;
    dragParam->beginChangeGesture();
    mouseDrag (e);
}

// sposta l'inizio del pad scelto nel punto x della forma d'onda grande (calamitato ai sedicesimi, o libero)
void DiggerPanel::moveStartTo (int x, bool snap)
{
    auto rec = proc.getRecord();
    const int sel = proc.selectedPad;
    if (rec == nullptr || rec->numBeats() < 2 || proc.getPadRecord (sel) != rec) return;
    auto wave = rOverWave();
    const double t = juce::jlimit (0.0, 1.0, (double) (x - wave.getX()) / wave.getWidth()) * rec->seconds();
    int b = 0;
    while (b + 1 < rec->numBeats() && rec->beatTime (b + 1) <= t) ++b;
    const double per = rec->beatTime (b + 1) - rec->beatTime (b);
    double frac = (t - rec->beatTime (b)) / juce::jmax (0.05, per);
    if (snap) frac = std::round (frac * 4.0) / 4.0;
    if (frac >= 1.0) { ++b; frac = 0.0; }
    auto d = defs[(size_t) sel];
    d.startBeat = b;
    d.nudge = frac * per;
    if (d.startBeat == defs[(size_t) sel].startBeat && std::abs (d.nudge - defs[(size_t) sel].nudge) < 0.0005) return;
    defs[(size_t) sel] = d;
    proc.setPadDef (sel, d);
}

int DiggerPanel::sliceAt (int pad, juce::Point<int> p) const
{
    auto in = rPadWave (pad).reduced (5, 4);
    const auto pts = proc.slicePoints (pad);
    if (pts.size() < 2 || ! rPadWave (pad).contains (p)) return -1;
    const float fx = (float) (p.x - in.getX()) / (float) juce::jmax (1, in.getWidth());
    for (size_t k = 0; k + 1 < pts.size(); ++k) if (fx < pts[k + 1]) return (int) k;
    return (int) pts.size() - 2;
}

void DiggerPanel::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    auto hit = [&] (R r) { if (r.contains (p)) { pressedRect = r; return true; } return false; };
    const int sel = proc.selectedPad;
    drag = Drag::none; dragPad = -1;

    // ---- barra in alto
    for (int i = 0; i < 4; ++i)
        if (hit (rChip (i)))
        {
            if (i < 2) showListMenu (i);
            else if (i == 2) proc.filterBpm.store (! proc.filterBpm.load());
            else proc.filterKey.store (proc.filterKey.load() == 1 ? 0 : 1);
        }
    if (hit (rRandom()))            proc.randomRecord();
    else if (hit (rKept()))         showKept();
    else if (hit (rSettings()))     showSettings();

    // ---- schermino e tempo
    else if (hit (rPrev()))         proc.previousRecord();
    else if (hit (rNextSmall()))    proc.nextRecord();
    else if (hit (rKeep()))         { if (auto rec = proc.getRecord()) proc.crate.setKept (rec->folder, ! proc.crate.isKept (rec->folder)); }
    else if (hit (rBpmMinus()))     { if (! on ("recTempo")) setPar ("trim", par ("trim") - 1.0f); }
    else if (hit (rBpmPlus()))      { if (! on ("recTempo")) setPar ("trim", par ("trim") + 1.0f); }
    else if (hit (rRecTempo()))     flip ("recTempo");
    else if (hit (rKeyMinus()))     setPar ("pitch", juce::jmax (-12.0f, par ("pitch") - 1.0f));
    else if (hit (rKeyPlus()))      setPar ("pitch", juce::jmin (12.0f, par ("pitch") + 1.0f));
    else if (rPitchSlider().expanded (4, 6).contains (p))  beginFader ("pitch", rPitchSlider(), e);
    else if (hit (rTape()))         flip ("tape");
    else if (hit (rGate()))         flip ("gate");
    else if (hit (rMode (0)))       setPar ("mode", 0.0f);
    else if (hit (rSync()))         flip ("sync");
    else if (hit (rFxBtn()))        fxOpen = ! fxOpen;
    else if (fxOpen && rOverview().contains (p))
    {
        for (int k = 0; k < DiggerProcessor::fxCount; ++k)
            if (isKnob (k) && p.getDistanceFrom (knobPos (k)) <= knobRadius (k) + 6)
            { drag = Drag::knob; dragKnob = k; knobStart = proc.getPadFx (sel, k); }
        for (int i = 0; i < 2; ++i) if (hit (rModType (i))) proc.setPadFx (sel, DiggerProcessor::fxModType, (float) i);
        for (int i = 0; i < 4; ++i) if (hit (rDlTime (i))) proc.setPadFx (sel, DiggerProcessor::fxTime, (float) i);
        if (hit (rLfoBtn (0))) proc.setPadFx (sel, DiggerProcessor::fxLfoFilter, proc.getPadFx (sel, DiggerProcessor::fxLfoFilter) > 0.5f ? 0.0f : 1.0f);
        if (hit (rLfoBtn (1))) proc.setPadFx (sel, DiggerProcessor::fxLfoMod, proc.getPadFx (sel, DiggerProcessor::fxLfoMod) > 0.5f ? 0.0f : 1.0f);
        if (hit (rLfoBtn (2))) proc.setPadFx (sel, DiggerProcessor::fxLfoShape, (float) ((juce::roundToInt (proc.getPadFx (sel, DiggerProcessor::fxLfoShape)) + 1) % 3));
        // BEAT REPEAT: suona solo finché tieni premuto (il pulsante grande, o direttamente un valore di griglia)
        for (int i = 0; i < 4; ++i)
            if (hit (rGrid (i))) { proc.setPadFx (sel, DiggerProcessor::fxGrid, (float) i); proc.setPadFx (sel, DiggerProcessor::fxRepeat, 1.0f); drag = Drag::repeat; dragPad = sel; }
        if (hit (rRepeat())) { proc.setPadFx (sel, DiggerProcessor::fxRepeat, 1.0f); drag = Drag::repeat; dragPad = sel; }
        if (hit (rFxClose())) fxOpen = false;
    }
    else if (hit (rMode (1)))       setPar ("mode", 1.0f);
    else if (hit (rMode (2)))       pickMode = ! pickMode;

    // ---- forma d'onda grande
    else if (rMarkers().expanded (0, 2).contains (p) || rOverWave().contains (p))
    {
        auto rec = proc.getRecord();
        bool onMarker = false;
        if (rec != nullptr && rMarkers().expanded (0, 2).contains (p))
            for (int k = kNumPads; k >= 0 && ! onMarker; --k)
            {
                const int i = k == kNumPads ? sel : k;              // prima quello scelto (sta sopra)
                if (proc.getPadRecord (i) != rec) continue;
                const int x = juce::jlimit (30, 954, 30 + juce::roundToInt (rec->padStart (defs[(size_t) i]) / juce::jmax (0.1, rec->seconds()) * 940.0));
                if (p.x >= x - 2 && p.x <= x + 18) { selectPad (i); onMarker = true; drag = Drag::overview; dragPad = i; }
            }
        if (! onMarker && rOverWave().contains (p))
        {
            if (pickMode) { drag = Drag::overview; moveStartTo (p.x, ! e.mods.isCommandDown()); }
            else hint ("DRAG THE NUMBER OF A PAD, OR TURN ON PICK, TO MOVE WHERE IT STARTS");
        }
    }

    // ---- stem e lunghezza
    else if (hit (rLock()))         flip ("lock");
    else if (rToneSlider().expanded (4, 8).contains (p))   beginFader ("tone", rToneSlider(), e);
    else if (hit (rHalf()))         proc.scalePadLength (sel, false);
    else if (hit (rDouble()))       proc.scalePadLength (sel, true);
    else if (hit (rNudge (0)) || hit (rNudge (3)))
    {
        // un sedicesimo di battuta
        if (auto pr = proc.getPadRecord (sel))
        {
            const auto& d = defs[(size_t) sel];
            const double sixteenth = (pr->beatTime (d.startBeat + 1) - pr->beatTime (d.startBeat)) / 4.0;
            proc.nudgePad (sel, rNudge (0).contains (p) ? -sixteenth : sixteenth);
        }
    }
    else if (hit (rNudge (1)))      proc.nudgePad (sel, -0.002);
    else if (hit (rNudge (2)))      proc.nudgePad (sel, 0.002);
    else if (hit (rSlice()))
    {
        // OFF -> AUTO (sui colpi) -> 4 -> 8 -> 16 -> OFF
        const int ns = proc.getSlices (sel);
        proc.setSlices (sel, ns == 0 ? DiggerProcessor::kAutoSlices : (ns < 0 ? 4 : (ns == 4 ? 8 : (ns == 8 ? 16 : 0))));
        proc.selSlice[(size_t) sel].store (0);
        if (proc.getSlices (sel) == 0 && proc.keysPad.load() == sel) proc.keysPad.store (-1);
    }
    else if (hit (rKeys()))
    {
        if (proc.keysPad.load() == sel) proc.keysPad.store (-1);
        else
        {
            if (proc.getSlices (sel) == 0) proc.setSlices (sel, DiggerProcessor::kAutoSlices);
            proc.keysPad.store (sel);
            hint ("KEYS: YOUR MIDI KEYBOARD NOW PLAYS THE SLICES OF PAD " + juce::String (sel + 1) + " FROM C1");
        }
    }
    else if (hit (rHold()))         proc.setHeld (sel, ! proc.isHeld (sel));
    else if (hit (rAuto()))         { proc.snapToAttack (sel); hint ("PAD " + juce::String (sel + 1) + " NOW STARTS ON ITS FIRST HIT"); }
    else if (hit (rPadPitchMinus()) || hit (rPadPitchPlus()))
    {
        auto d = defs[(size_t) sel];
        d.pitch = juce::jlimit (-12, 12, d.pitch + (rPadPitchPlus().contains (p) ? 1 : -1));
        proc.setPadDef (sel, d);
    }
    else if (hit (rPadTape()))      { auto d = defs[(size_t) sel]; d.tape = ! d.tape; proc.setPadDef (sel, d); }
    else if (hit (rLoad()))         chooseFile();
    else if (proc.getSlices (sel) != 0 && (rSlPrev().contains (p) || rSlNext().contains (p) || rSlPitchMinus().contains (p) || rSlPitchPlus().contains (p)
                                            || rSlVolMinus().contains (p) || rSlVolPlus().contains (p) || rSlRev().contains (p) || rSlWav().contains (p)))
    {
        const int n = proc.sliceCount (sel);
        int cur = juce::jlimit (0, juce::jmax (0, n - 1), proc.selSlice[(size_t) sel].load());
        if (hit (rSlPrev()))            { cur = (cur + n - 1) % juce::jmax (1, n); proc.selSlice[(size_t) sel].store (cur); proc.sliceOnFromUI (sel, cur); dragPad = sel; dragSlice = cur; drag = Drag::slice; }
        else if (hit (rSlNext()))       { cur = (cur + 1) % juce::jmax (1, n); proc.selSlice[(size_t) sel].store (cur); proc.sliceOnFromUI (sel, cur); dragPad = sel; dragSlice = cur; drag = Drag::slice; }
        else if (hit (rSlPitchMinus())) proc.setSliceParam (sel, cur, DiggerProcessor::slPitch, proc.getSliceParam (sel, cur, DiggerProcessor::slPitch) - 1.0f);
        else if (hit (rSlPitchPlus()))  proc.setSliceParam (sel, cur, DiggerProcessor::slPitch, proc.getSliceParam (sel, cur, DiggerProcessor::slPitch) + 1.0f);
        else if (hit (rSlVolMinus()))   proc.setSliceParam (sel, cur, DiggerProcessor::slVolume, proc.getSliceParam (sel, cur, DiggerProcessor::slVolume) - 1.0f);
        else if (hit (rSlVolPlus()))    proc.setSliceParam (sel, cur, DiggerProcessor::slVolume, proc.getSliceParam (sel, cur, DiggerProcessor::slVolume) + 1.0f);
        else if (hit (rSlRev()))        proc.setSliceParam (sel, cur, DiggerProcessor::slReverse, proc.getSliceParam (sel, cur, DiggerProcessor::slReverse) > 0.5f ? 0.0f : 1.0f);
        else if (hit (rSlWav()))        { drag = Drag::sliceWav; dragPad = sel; dragSlice = cur; }
    }
    else if (hit (rCrate()))        showCrateInfo();
    else if (hit (rBack()))         proc.previousRecord();
    else if (hit (rNext()))         proc.nextRecord();

    // ---- sequencer
    else if (hit (rSeqToggle()))    flip ("seqOn");
    else if (rSwingSlider().expanded (4, 8).contains (p))  beginFader ("swing", rSwingSlider(), e);
    else if (hit (rBars (0)))       setPar ("seqBars", 0.0f);
    else if (hit (rBars (1)))       setPar ("seqBars", 1.0f);
    else if (hit (rClear()))        proc.clearPattern (sel);
    else if (hit (rSeqMidi()))      drag = Drag::seqMidi;
    else
    {
        for (int k = 0; k < DiggerProcessor::envCount; ++k)
            if (rEnv (k).contains (p)) { drag = Drag::envFader; dragEnv = k; mouseDrag (e); }
        for (int s = 0; s < stem::count; ++s)
        {
            if (hit (rStem (s))) flip (kMuteIds[s]);
            else if (hit (rSolo (s))) flip (kSoloIds[s]);
        }
        if (zoomOpen && rZoomArea().contains (p))
        {
            const int zp = sel;
            if (hit (rZoomClose())) zoomOpen = false;
            else if (rZoomWave().contains (p))
            {
                auto in = rZoomWave().reduced (6, 8);
                const auto pts = proc.slicePoints (zp);
                dragPad = zp;
                if (pts.size() >= 2)
                {
                    const float fx = (float) (p.x - in.getX()) / (float) juce::jmax (1, in.getWidth());
                    int sl = (int) pts.size() - 2;
                    for (size_t k = 0; k + 1 < pts.size(); ++k) if (fx < pts[k + 1]) { sl = (int) k; break; }
                    dragSlice = sl; proc.selSlice[(size_t) zp].store (sl);
                    proc.sliceOnFromUI (zp, sl); drag = Drag::slice;
                }
                else { proc.padOnFromUI (zp); drag = Drag::pad; }
            }
        }
        for (int i = 0; i < kNumPads; ++i)
        {
            if (hit (rSeqPad (i))) selectPad (i);
            else if (zoomOpen) continue;
            else if (rZoomBtn (i).contains (p)) { selectPad (i); zoomOpen = true; fxOpen = false; }
            else if (rPad (i).contains (p))
            {
                dragPad = i;
                if (hit (rPadWav (i)))          { selectPad (i); drag = Drag::wav; }
                else if (hit (rPadMidi (i)))    { selectPad (i); drag = Drag::midi; }
                else if (rPadHold (i).contains (p)) { selectPad (i); proc.setHeld (i, ! proc.isHeld (i)); }
                else if (rPadSolo (i).contains (p)) { proc.padSolo[(size_t) i].store (! proc.padSolo[(size_t) i].load()); }
                else if (rPadMute (i).contains (p)) { proc.padMute[(size_t) i].store (! proc.padMute[(size_t) i].load()); }
                else if (rPadTag (i).contains (p)) { selectPad (i); showStemMenu (i); }
                else if (const int sl = sliceAt (i, p); sl >= 0)
                {
                    selectPad (i); dragSlice = sl; proc.selSlice[(size_t) i].store (sl);
                    proc.sliceOnFromUI (i, sl); drag = Drag::slice;
                }
                else { selectPad (i); proc.padOnFromUI (i); drag = Drag::pad; }
            }
        }
        const int total = proc.numSteps();
        for (int i = 0; i < total; ++i)
            if (hit (rStep (i, total)))
            {
                if (proc.getSlices (sel) == 0) { proc.toggleStep (sel, i); continue; }
                // SLICE acceso: il passo suona la fetta scelta. Clic su un passo con un'altra fetta = la cambia
                const int cur = proc.selSlice[(size_t) sel].load();
                if (! proc.getStep (sel, i)) { proc.toggleStep (sel, i); proc.setStepSlice (sel, i, cur); }
                else if (proc.getStepSlice (sel, i) != cur) proc.setStepSlice (sel, i, cur);
                else { proc.toggleStep (sel, i); proc.setStepSlice (sel, i, -1); }
            }
    }
    repaint();
}

void DiggerPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::fader && dragParam != nullptr)
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (float) (e.x - dragTrack.getX() - 7) / (float) (dragTrack.getWidth() - 14));
        dragParam->setValueNotifyingHost (norm);
    }
    else if (drag == Drag::knob && dragKnob >= 0)
    {
        // potenziometro: su = più, giù = meno (200 pixel = tutta la corsa)
        const int k = dragKnob;
        const float range = DiggerProcessor::fxMax (k) - DiggerProcessor::fxMin (k);
        float v = knobStart - (float) e.getDistanceFromDragStartY() / 200.0f * range;
        if (k >= DiggerProcessor::fxLow && k <= DiggerProcessor::fxHigh && std::abs (v) < 0.6f) v = 0.0f;   // EQ: si ferma sullo zero
        if (k == DiggerProcessor::fxLfoRate) v = std::round (v);                                            // LFO RATE: a scatti
        if (k == DiggerProcessor::fxCut && std::abs (v) < 0.03f) v = 0.0f;           // FILTER: si ferma su OFF
        proc.setPadFx (proc.selectedPad, k, v);
        repaint (rOverview());
    }
    else if (drag == Drag::overview && (e.getDistanceFromDragStart() > 2 || pickMode)) moveStartTo (e.x, ! e.mods.isCommandDown());
    else if (drag == Drag::envFader && dragEnv >= 0)
    {
        const int k = dragEnv, sel = proc.selectedPad;
        auto t = rEnvSlider (k);
        float norm = juce::jlimit (0.0f, 1.0f, (float) (e.x - t.getX() - 7) / (float) (t.getWidth() - 14));
        if (k <= DiggerProcessor::envDecay || k == DiggerProcessor::envRelease) norm = norm * norm * norm;     // più precisione sui tempi corti
        float v = DiggerProcessor::envMin (k) + norm * (DiggerProcessor::envMax (k) - DiggerProcessor::envMin (k));
        if (k == DiggerProcessor::envVolume) v = std::round (v * 2.0f) / 2.0f;
        proc.setPadEnv (sel, k, v);
        repaint (rEdit());
    }
    else if ((drag == Drag::slice || drag == Drag::sliceWav) && dragPad >= 0 && e.getDistanceFromDragStart() > 8)
    {
        // una fetta trascinata fuori dal plugin = il suo WAV
        if (drag == Drag::slice) proc.sliceOffFromUI (dragPad, dragSlice);
        drag = Drag::none; pressedRect = {};
        auto f = proc.writeSliceWav (dragPad, dragSlice);
        if (f.existsAsFile()) juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
        repaint();
    }
    else if ((drag == Drag::wav || drag == Drag::midi || drag == Drag::seqMidi) && e.getDistanceFromDragStart() > 6)
    {
        const auto what = drag;
        const int pad = dragPad;
        drag = Drag::none; pressedRect = {};
        juce::File f = what == Drag::wav ? proc.writePadWav (pad) : (what == Drag::midi ? proc.writePadMidi (pad) : proc.writePatternMidi());
        if (f.existsAsFile()) juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
        else hint (what == Drag::seqMidi ? "THE SEQUENCE IS EMPTY: NOTHING TO DRAG" : "NO RECORD LOADED: NOTHING TO DRAG");
        repaint();
    }
}

void DiggerPanel::mouseUp (const juce::MouseEvent&)
{
    if (drag == Drag::fader && dragParam != nullptr) dragParam->endChangeGesture();
    if (drag == Drag::pad && dragPad >= 0) proc.padOffFromUI (dragPad);
    if (drag == Drag::repeat && dragPad >= 0) proc.setPadFx (dragPad, DiggerProcessor::fxRepeat, 0.0f);
    if (drag == Drag::slice && dragPad >= 0) proc.sliceOffFromUI (dragPad, dragSlice);
    if (drag == Drag::wav || drag == Drag::midi || drag == Drag::seqMidi) hint ("DRAG IT INTO A TRACK OF LIVE");
    drag = Drag::none; dragParam = nullptr; pressedRect = {};
    repaint();
}

void DiggerPanel::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    if (rPitchSlider().expanded (4, 6).contains (p))        setPar ("pitch", 0.0f);
    else if (rNudgeText().contains (p))                     proc.resetNudge (proc.selectedPad);
    else if (fxOpen && rOverview().contains (p))
    {
        for (int k = 0; k < DiggerProcessor::fxCount; ++k)
            if (isKnob (k) && p.getDistanceFrom (knobPos (k)) <= knobRadius (k) + 6)
                proc.setPadFx (proc.selectedPad, k, DiggerProcessor::fxDefault (k));
    }
    else if (rEdit().contains (p))
    {
        for (int k = 0; k < DiggerProcessor::envCount; ++k)
            if (rEnv (k).contains (p)) proc.setPadEnv (proc.selectedPad, k, DiggerProcessor::envDefault (k));
    }
    else if (rToneSlider().expanded (4, 8).contains (p))    setPar ("tone", 0.5f);
    else if (rSwingSlider().expanded (4, 8).contains (p))   setPar ("swing", 50.0f);
}

// ======================= menu =======================
void DiggerPanel::showListMenu (int chip)
{
    juce::PopupMenu m;
    const auto& names = chip == 0 ? proc.sourceNames : proc.eraNames;
    const int current = chip == 0 ? proc.filterSource.load() : proc.filterEra.load();
    m.addSectionHeader (chip == 0 ? "DIG ONLY IN THIS FOLDER" : "DIG ONLY FILES OF THIS YEAR");
    for (int i = 0; i < names.size(); ++i) m.addItem (i + 1, names[i], true, i == current);
    juce::Component::SafePointer<DiggerPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (rChip (chip))),
                     [safe, chip] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         if (chip == 0) safe->proc.filterSource.store (r - 1); else safe->proc.filterEra.store (r - 1);
                         safe->repaint();
                     });
}

void DiggerPanel::showStemMenu (int pad)
{
    juce::PopupMenu m;
    const int order[5] = { stem::full, stem::vox, stem::drums, stem::bass, stem::music };
    m.addSectionHeader ("PAD " + juce::String (pad + 1) + " PLAYS");
    for (int i = 0; i < 5; ++i) m.addItem (i + 1, stem::label (order[i]), true, defs[(size_t) pad].stem == order[i]);
    juce::Component::SafePointer<DiggerPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (rPadTag (pad))),
                     [safe, pad] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         const int order2[5] = { stem::full, stem::vox, stem::drums, stem::bass, stem::music };
                         auto d = safe->proc.getPadDefs()[(size_t) pad];
                         d.stem = order2[r - 1];
                         safe->proc.setPadDef (pad, d);
                     });
}

void DiggerPanel::showKept()
{
    juce::PopupMenu m;
    auto list = proc.crate.keptRecords();
    m.addSectionHeader ("KEPT RECORDS");
    if (list.isEmpty()) m.addItem (9999, "none yet: press KEEP on a record you like", false);
    for (int i = 0; i < list.size() && i < 60; ++i) m.addItem (i + 1, list[i].getFileName().substring (0, 60));
    juce::Component::SafePointer<DiggerPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (rKept())),
                     [safe, list] (int r) { if (safe != nullptr && r > 0 && r <= list.size()) safe->proc.openRecord (list[r - 1]); });
}

void DiggerPanel::chooseFile()
{
    // si parte dalla cartella della musica (PROMOS! sul T7, se c'è)
    juce::File start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    for (auto& v : juce::File ("/Volumes").findChildFiles (juce::File::findDirectories, false))
        if (v.getChildFile ("PROMOS!").isDirectory()) { start = v.getChildFile ("PROMOS!"); break; }
    chooser = std::make_unique<juce::FileChooser> ("Choose a record to dig", start, "*.wav;*.aif;*.aiff;*.mp3;*.flac;*.m4a;*.ogg");
    juce::Component::SafePointer<DiggerPanel> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr) return;
                              auto f = fc.getResult();
                              if (f.existsAsFile()) safe->proc.loadFromFile (f);
                          });
}

void DiggerPanel::showCrateInfo()
{
    auto& c = proc.crate;
    juce::String msg;
    msg << "READY = records the engine has already prepared (stems + loops) and you have not heard yet.\n"
        << "NEXT RECORD takes the first of them, while the engine digs new ones in the background "
        << "(about 3 minutes each) to keep 3 ready.\n\n"
        << "Records prepared so far: " << c.numRecords() << ", new: " << c.numReady() << ", kept: " << c.numKept() << "\n"
        << "Engine folder: " << (c.getEngineFolder() == juce::File() ? juce::String ("not set") : c.getEngineFolder().getFullPathName()) << "\n";
    if (c.lastErrorDetail().isNotEmpty())
        msg << "\nLAST ENGINE ERROR:\n" << c.lastErrorDetail() << "\n(full text in ultimo_errore.txt, in the engine folder)";
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "THE CRATE", msg, "OK", this);
}

void DiggerPanel::showSettings()
{
    juce::PopupMenu m, sizes;
    auto engine = proc.crate.getEngineFolder();
    m.addSectionHeader ("ENGINE FOLDER");
    m.addItem (9999, engine == juce::File() ? juce::String ("not set") : engine.getFullPathName(), false);
    m.addItem (1, proc.crate.engineLooksValid() ? "Choose another engine folder..." : "Choose the engine folder...");
    m.addSeparator();
    m.addItem (2, "Dig new records in the background", proc.crate.engineLooksValid(), proc.crate.getAutoDig());
    m.addItem (5, "FAST stems (about 4x quicker, a little less clean)", true, proc.crate.getFast());
    m.addItem (3, "Look again for records on the disk");
    m.addItem (4, "Start over: every record counts as new again");
    m.addSeparator();
    const int pct[6] = { 60, 70, 80, 90, 100, 120 };
    for (int i = 0; i < 6; ++i) sizes.addItem (10 + i, juce::String (pct[i]) + "%", true, std::abs (proc.uiScale * 100.0f - (float) pct[i]) < 2.0f);
    m.addSubMenu ("Window size", sizes);
    m.addSeparator();
    m.addItem (9998, "Paffetti Digger v" JucePlugin_VersionString " - Black Loops", false);

    juce::Component::SafePointer<DiggerPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (rSettings())),
                     [safe] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         auto& self = *safe;
                         if (r == 1)
                         {
                             auto start = self.proc.crate.getEngineFolder();
                             if (! start.isDirectory()) start = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
                             self.chooser = std::make_unique<juce::FileChooser> ("Choose the folder \"Paffetti Digger Motore\"", start);
                             self.chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                                        [safe] (const juce::FileChooser& fc)
                                                        {
                                                            if (safe == nullptr) return;
                                                            auto f = fc.getResult();
                                                            if (f.isDirectory())
                                                            {
                                                                safe->proc.crate.setEngineFolder (f);
                                                                safe->hint (safe->proc.crate.engineLooksValid() ? "ENGINE FOLDER OK"
                                                                                                                 : "THAT FOLDER HAS NO MOTORE.PY INSIDE");
                                                            }
                                                        });
                         }
                         else if (r == 2) self.proc.crate.setAutoDig (! self.proc.crate.getAutoDig());
                         else if (r == 3) self.proc.crate.rescan();
                         else if (r == 4) self.proc.crate.clearSeen();
                         else if (r == 5) self.proc.crate.setFast (! self.proc.crate.getFast());
                         else if (r >= 10 && r < 16) { const int pct2[6] = { 60, 70, 80, 90, 100, 120 }; if (self.onScale) self.onScale ((float) pct2[r - 10] / 100.0f); }
                         self.repaint();
                     });
}

// ======================= finestra =======================
DiggerEditor::DiggerEditor (DiggerProcessor& p) : juce::AudioProcessorEditor (p), proc (p), panel (p)
{
    setLookAndFeel (&lnf);
    setOpaque (true);
    addAndMakeVisible (panel);
    panel.setBounds (0, 0, DiggerPanel::W, DiggerPanel::H);
    constrainer.setFixedAspectRatio ((double) DiggerPanel::W / DiggerPanel::H);
    constrainer.setSizeLimits (DiggerPanel::W / 2, DiggerPanel::H / 2, DiggerPanel::W * 3 / 2, DiggerPanel::H * 3 / 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    panel.onScale = [this] (float s) { setSize (juce::roundToInt (DiggerPanel::W * s), juce::roundToInt (DiggerPanel::H * s)); };
    const float s = juce::jlimit (0.5f, 1.5f, proc.uiScale);
    setSize (juce::roundToInt (DiggerPanel::W * s), juce::roundToInt (DiggerPanel::H * s));
}

DiggerEditor::~DiggerEditor() { setLookAndFeel (nullptr); }

void DiggerEditor::paint (juce::Graphics& g) { g.fillAll (pal::bg); }

void DiggerEditor::resized()
{
    const float s = (float) getWidth() / (float) DiggerPanel::W;
    panel.setTransform (juce::AffineTransform::scale (s));
    proc.uiScale = s;
}
