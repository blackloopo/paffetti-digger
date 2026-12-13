#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

// stessi colori di Paffetti Dub Chords
namespace pal
{
    const juce::Colour bg       { 0xff1a0f08 };
    const juce::Colour body     { 0xff3a2312 };
    const juce::Colour panel    { 0xff2b1a0e };
    const juce::Colour edge     { 0xff120a05 };
    const juce::Colour rim      { 0xff4a2c15 };
    const juce::Colour yellow   { 0xffF6C445 };
    const juce::Colour orange   { 0xffF08A24 };
    const juce::Colour red      { 0xffD9531E };
    const juce::Colour aqua     { 0xff7fe0d6 };
    const juce::Colour green    { 0xff8BC34A };
    const juce::Colour cream    { 0xfff3dfc0 };
    const juce::Colour tan      { 0xffc9a37a };
    const juce::Colour screen   { 0xff1f0e05 };

    juce::Colour ofStem (int stem);     // FULL crema, VOX acqua, DRUMS arancio, BASS giallo, MUSIC verde
}

struct RetroFonts
{
    static juce::Font pixel (float h);
    static juce::Font vt (float h);
};

class RetroLNF : public juce::LookAndFeel_V4
{
public:
    RetroLNF();
    juce::Font getPopupMenuFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getTextButtonFont (juce::TextButton&, int) override;
};

// Tutta l'interfaccia in un solo pannello, disegnato su una "pagina" di 1000 x 976 e poi scalato.
class DiggerPanel : public juce::Component, private juce::Timer
{
public:
    explicit DiggerPanel (DiggerProcessor&);
    ~DiggerPanel() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    static constexpr int W = 1000, H = 1100;
    std::function<void (float)> onScale;        // il menu delle impostazioni cambia la grandezza della finestra
    bool pickMode = false;                      // PICK: clic sulla forma d'onda grande = nuovo inizio del pad scelto
    bool fxOpen = false;                        // la finestrina FX del pad scelto (al posto della forma d'onda grande)
    bool zoomOpen = false;                      // ZOOM: il pad scelto grande, al posto degli 8 pad

private:
    using R = juce::Rectangle<int>;
    void timerCallback() override;
    void rebuildPeaks();
    double stateHash() const;

    // ---- disegno, una fascia alla volta
    void paintTop (juce::Graphics&);
    void paintInfo (juce::Graphics&);
    void paintOverview (juce::Graphics&);
    void paintPad (juce::Graphics&, int pad);
    void paintStems (juce::Graphics&);
    void paintEdit (juce::Graphics&);
    void paintNav (juce::Graphics&);
    void paintSeq (juce::Graphics&);

    // ---- mattoncini
    R key (juce::Graphics&, R, juce::Colour face) const;                                    // tasto con l'ombra a gradino
    void btn (juce::Graphics&, R, const juce::String&, juce::Colour accent, bool lit, float size = 8.0f) const;
    void toggle (juce::Graphics&, R, const juce::String&, juce::Colour accent, bool isOn, float size = 8.0f) const;
    void fader (juce::Graphics&, R track, float norm, bool centreTick = false) const;
    void lcdBtn (juce::Graphics&, R, const juce::String&, bool lit) const;

    // ---- zone (coordinate della pagina)
    R rChip (int i) const   { return { 208 + i * 144, 20, 138, 44 }; }
    R rRandom() const       { return { 786, 20, 80, 44 }; }
    R rKept() const         { return { 874, 20, 56, 44 }; }
    R rSettings() const     { return { 938, 20, 44, 44 }; }
    R rLcd() const          { return { 18, 78, 372, 150 }; }
    R rPrev() const         { return { 32, 182, 44, 36 }; }
    R rNextSmall() const    { return { 82, 182, 44, 36 }; }
    R rKeep() const         { return { 132, 182, 118, 36 }; }
    R rTempo() const        { return { 402, 78, 210, 150 }; }
    R rBpmMinus() const     { return { 524, 90, 36, 34 }; }
    R rBpmPlus() const      { return { 564, 90, 36, 34 }; }
    R rRecTempo() const     { return { 414, 136, 186, 32 }; }
    R rKeyMinus() const     { return { 524, 180, 36, 34 }; }
    R rKeyPlus() const      { return { 564, 180, 36, 34 }; }
    R rPitch() const        { return { 624, 78, 226, 150 }; }
    R rPitchSlider() const  { return { 638, 114, 198, 26 }; }
    R rTape() const         { return { 636, 178, 98, 36 }; }
    R rGate() const         { return { 740, 178, 98, 36 }; }
    R rMode (int i) const   { return i == 0 ? R { 862, 78, 58, 43 } : R { 862, 78 + i * 52, 120, 43 }; }
    R rSync() const         { return { 924, 78, 58, 43 }; }
    R rOverview() const     { return { 18, 240, 964, 118 }; }
    R rMarkers() const      { return { 30, 266, 940, 18 }; }
    R rOverWave() const     { return { 30, 286, 940, 62 }; }
    R rPad (int i) const    { static const int xs[4] = { 18, 262, 505, 749 }; return { xs[i % 4], 370 + (i / 4) * 160, 233, 150 }; }
    R rPadWave (int i) const    { auto r = rPad (i); return { r.getX() + 8, r.getY() + 27, r.getWidth() - 16, r.getHeight() - 27 - 55 }; }
    R rPadTag (int i) const     { auto r = rPad (i); return { r.getX() + 120, r.getY() + 3, r.getWidth() - 123, 20 }; }
    R rPadSolo (int i) const    { auto r = rPad (i); return { r.getX() + 78, r.getY() + 5, 18, 16 }; }
    R rPadMute (int i) const    { auto r = rPad (i); return { r.getX() + 98, r.getY() + 5, 18, 16 }; }
    R rPadWav (int i) const     { auto r = rPad (i); return { r.getX() + 8, r.getBottom() - 51, 106, 40 }; }
    R rPadMidi (int i) const    { auto r = rPad (i); return { r.getX() + 120, r.getBottom() - 51, 105, 40 }; }
    R rLock() const         { return { 18, 692, 84, 52 }; }
    R rStem (int i) const   { return { 110 + i * 136, 692, 84, 52 }; }
    R rSolo (int i) const   { return { 198 + i * 136, 692, 40, 52 }; }
    R rTone() const         { return { 654, 692, 328, 56 }; }
    R rToneSlider() const   { return { 702, 707, 226, 26 }; }
    R rPadHold (int i) const    { auto r = rPad (i); return { r.getX() + 30, r.getY() + 5, 44, 16 }; }

    // riga di modifica del pad scelto (due righe)
    static constexpr int dy = 124;                  // tutto quello che sta sotto scende
    R rEdit() const         { return { 18, 758, 964, 114 }; }
    R rNudge (int i) const  { static const int xs[4] = { 110, 146, 274, 310 }; return { xs[i], 784, 34, 32 }; }
    R rNudgeText() const    { return { 182, 784, 90, 32 }; }
    R rAuto() const         { return { 350, 784, 50, 32 }; }
    R rHalf() const         { return { 410, 784, 40, 32 }; }
    R rDouble() const       { return { 454, 784, 40, 32 }; }
    R rPadPitchMinus() const{ return { 504, 784, 28, 32 }; }
    R rPadPitchText() const { return { 534, 784, 48, 32 }; }
    R rPadPitchPlus() const { return { 584, 784, 28, 32 }; }
    R rPadTape() const      { return { 618, 784, 58, 32 }; }
    R rEnv (int k) const    { return { 686 + k * 59, 766, 55, 54 }; }
    R rEnvSlider (int k) const { auto r = rEnv (k); return { r.getX(), r.getBottom() - 22, r.getWidth(), 20 }; }
    // seconda riga: le fette
    R rSlice() const        { return { 110, 830, 88, 32 }; }
    R rKeys() const         { return { 204, 830, 74, 32 }; }
    R rSlPrev() const       { return { 290, 830, 28, 32 }; }
    R rSlText() const       { return { 320, 830, 86, 32 }; }
    R rSlNext() const       { return { 408, 830, 28, 32 }; }
    R rSlPitchMinus() const { return { 446, 830, 26, 32 }; }
    R rSlPitchText() const  { return { 474, 830, 56, 32 }; }
    R rSlPitchPlus() const  { return { 532, 830, 26, 32 }; }
    R rSlVolMinus() const   { return { 568, 830, 26, 32 }; }
    R rSlVolText() const    { return { 596, 830, 60, 32 }; }
    R rSlVolPlus() const    { return { 658, 830, 26, 32 }; }
    R rSlRev() const        { return { 694, 830, 70, 32 }; }
    R rHold() const         { return { 774, 830, 76, 32 }; }
    R rSlWav() const        { return { 860, 830, 110, 32 }; }
    R rLoad() const         { return { 256, 182, 120, 36 }; }

    R rBack() const         { return { 18, 760 + dy, 160, 56 }; }
    R rNext() const         { return { 186, 760 + dy, 548, 56 }; }
    R rCrate() const        { return { 742, 760 + dy, 240, 60 }; }
    R rSeq() const          { return { 18, 832 + dy, 964, 126 }; }
    R rSeqToggle() const    { return { 30, 842 + dy, 84, 42 }; }
    R rSeqPad (int i) const { return { 122 + i * 46, 842 + dy, 42, 42 }; }
    R rSwingSlider() const  { return { 544, 850 + dy, 96, 26 }; }
    R rBars (int i) const   { return { 700 + i * 64, 842 + dy, 60, 42 }; }
    R rClear() const        { return { 828, 842 + dy, 60, 42 }; }
    R rSeqMidi() const      { return { 894, 842 + dy, 76, 42 }; }
    R rStepRow() const      { return { 30, 894 + dy, 942, 54 }; }
    R rStep (int i, int total) const;

    // ---- parametri
    float par (const char* id) const;
    bool on (const char* id) const            { return par (id) > 0.5f; }
    void setPar (const char* id, float realValue);
    void flip (const char* id)                { setPar (id, on (id) ? 0.0f : 1.0f); }
    void beginFader (const char* id, R track, const juce::MouseEvent&);
    bool stemAudible (int stem) const;
    bool padAudible (int pad) const;
    void selectPad (int pad);
    void pickAt (int x);
    void showListMenu (int chip);
    void showSettings();
    void showKept();
    void showStemMenu (int pad);
    void hint (const juce::String&);
    juce::String padLengthText (int beats) const;

    DiggerProcessor& proc;
    enum class Drag { none, fader, envFader, pad, slice, wav, midi, seqMidi, overview, sliceWav, knob, repeat };
    int dragKnob = -1; float knobStart = 0.0f;
    void paintFx (juce::Graphics&);
    void knob (juce::Graphics&, juce::Point<int> c, int radius, float norm, bool bipolar, juce::Colour, const juce::String& label, const juce::String& value) const;
    // finestra FX: potenziometri e pulsanti
    juce::Point<int> knobPos (int k) const;
    int knobRadius (int k) const;
    R rFxBtn() const        { return { 30, 834, 70, 28 }; }
    R rModType (int i) const{ return { 346, 256 + i * 22, 58, 19 }; }
    R rLfoBtn (int i) const { return { 548, 256 + i * 22, 46, 19 }; }      // 0 FILT, 1 MOD, 2 forma
    R rDlTime (int i) const { return { 698 + (i % 2) * 42, 262 + (i / 2) * 28, 40, 24 }; }
    R rRepeat() const       { return { 792, 250, 178, 36 }; }
    R rGrid (int i) const   { return { 792 + i * 45, 292, 42, 26 }; }
    R rFxClose() const      { return { 792, 334, 178, 18 }; }
    static bool isKnob (int k);
    // ZOOM: il pad scelto grande, al posto degli 8 pad
    R rZoomBtn (int i) const    { auto w = rPadWave (i); return { w.getRight() - 36, w.getY() + 3, 33, 14 }; }
    R rZoomArea() const         { return { 18, 370, 964, 310 }; }
    R rZoomWave() const         { return { 30, 404, 940, 264 }; }
    R rZoomClose() const        { return { 862, 376, 108, 22 }; }
    std::vector<float> zoomPeaks;
    int zoomPeaksPad = -1, zoomPeaksVersion = -1;
    void paintZoom (juce::Graphics&);
    void buildZoomPeaks();
    int dragSlice = -1, dragEnv = -1;
    void moveStartTo (int x, bool snap);
    void showCrateInfo();
    void chooseFile();
    int sliceAt (int pad, juce::Point<int>) const;
    Drag drag = Drag::none;
    int dragPad = -1;
    juce::RangedAudioParameter* dragParam = nullptr;
    R dragTrack, pressedRect;
    std::array<PadDef, kNumPads> defs;              // copia per il disegno
    std::array<std::vector<float>, kNumPads> peaks;
    std::array<float, kNumPads> lastPos;
    int seenVersion = -1, seenStep = -2, hintTicks = 0;
    double seenHash = 0.0;
    juce::String hintText;
    std::unique_ptr<juce::FileChooser> chooser;
};

class DiggerEditor : public juce::AudioProcessorEditor
{
public:
    explicit DiggerEditor (DiggerProcessor&);
    ~DiggerEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    DiggerPanel& getPanel()     { return panel; }

private:
    DiggerProcessor& proc;
    RetroLNF lnf;
    DiggerPanel panel;
    juce::ComponentBoundsConstrainer constrainer;
};
