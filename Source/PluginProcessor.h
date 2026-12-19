#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Record.h"
#include "PadRender.h"
#include "PadFx.h"
#include "Crate.h"

// Paffetti Digger: suona i loop (pad) tagliati dal disco pescato, a tempo con Live.
// Note MIDI C1..G1 = pad 1..8. Il lavoro pesante (caricare il disco, portarlo a tempo) lo fa
// un thread a parte; il thread audio suona solo campioni già pronti.

class DiggerProcessor : public juce::AudioProcessor,
                        private juce::Thread,
                        private juce::AudioProcessorValueTreeState::Listener
{
public:
    DiggerProcessor();
    ~DiggerProcessor() override;

    // ---- AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                         { return true; }
    const juce::String getName() const override             { return "Paffetti Digger"; }
    bool acceptsMidi() const override                       { return true; }
    bool producesMidi() const override                      { return false; }
    double getTailLengthSeconds() const override            { return 0.0; }
    int getNumPrograms() override                           { return 1; }
    int getCurrentProgram() override                        { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override        { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    Crate crate;

    // ---- dischi
    void loadRecord (const juce::File& folder, bool keepPadDefs = false);
    void openRecord (const juce::File& folder);     // come loadRecord, ma ricorda il disco di prima (per BACK)
    void nextRecord();                 // NEXT RECORD
    void previousRecord();             // BACK
    void randomRecord();               // RANDOM: uno qualsiasi tra quelli già preparati
    bool canGoBack() const;
    std::shared_ptr<const Record> getRecord() const;
    juce::String getStatus() const;
    int recordVersion() const          { return recVersion.load(); }
    bool isRendering() const           { return rendering.load(); }

    // ---- pad
    std::array<PadDef, kNumPads> getPadDefs() const;
    void setPadDef (int pad, PadDef);
    void scalePadLength (int pad, bool doubleIt);
    // HOLD: il pad tiene il suo disco anche quando si cambia disco
    bool isHeld (int pad) const;
    void setHeld (int pad, bool);
    std::shared_ptr<const Record> getPadRecord (int pad) const;    // il disco da cui viene il pad

    // SLICE: 0 = pad intero, kAutoSlices = fette tagliate sui colpi veri, 4 / 8 / 16 = parti uguali
    static constexpr int kAutoSlices = -1, kMaxSlices = 16;
    int getSlices (int pad) const               { return padSlices[(size_t) pad].load(); }
    void setSlices (int pad, int n)             { padSlices[(size_t) pad].store (n == 4 || n == 8 || n == 16 || n == kAutoSlices ? n : 0); }
    int sliceCount (int pad) const;             // quante fette ha adesso il pad (0 = SLICE spento)
    std::vector<float> slicePoints (int pad) const;   // inizio di ogni fetta (0..1) + 1.0 in fondo
    void sliceOnFromUI (int pad, int slice);
    void sliceOffFromUI (int pad, int slice);
    // KEYS: un pad "chiuso" sulla tastiera. Acceso: il MIDI da C1 in su suona solo le sue fette. -1 = spento
    std::atomic<int> keysPad { -1 };
    // ogni fetta: intonazione (semitoni), volume (dB), al contrario
    enum { slPitch = 0, slVolume, slReverse, slCount };
    float getSliceParam (int pad, int slice, int k) const   { return sliceParam[(size_t) pad][(size_t) slice][(size_t) k].load(); }
    void setSliceParam (int pad, int slice, int k, float v);
    std::array<std::atomic<int>, kNumPads> selSlice;          // fetta scelta in ogni pad (per i comandi e il sequencer)
    // SOLO e MUTE di ogni pad (con almeno un SOLO acceso suonano solo i pad in SOLO)
    std::array<std::atomic<bool>, kNumPads> padSolo, padMute;
    bool padIsAudible (int pad) const;
    // effetti di ogni pad (finestra FX): niente sul master
    enum { fxCut = 0, fxRes, fxModType, fxMod, fxDelay, fxFeedback, fxTime, fxRepeat, fxGrid, fxLow, fxMid, fxHigh,
           fxComp, fxLfoRate, fxLfoDepth, fxLfoShape, fxLfoFilter, fxLfoMod, fxCount };
    static float fxDefault (int k)    { static const float v[fxCount] { 0, 0.2f, 0, 0, 0, 0.45f, 1, 0, 2, 0, 0, 0,   0, 2, 0, 0, 1, 0 }; return v[k]; }
    static float fxMin (int k)        { static const float v[fxCount] { -1, 0, 0, 0, 0, 0, 0, 0, 0, -24, -24, -24,   0, 0, 0, 0, 0, 0 }; return v[k]; }
    static float fxMax (int k)        { static const float v[fxCount] { 1, 1, 1, 1, 1, 0.9f, 3, 1, 3, 12, 12, 12,    1, 6, 1, 2, 1, 1 }; return v[k]; }
    float getPadFx (int pad, int k) const       { return padFx[(size_t) pad][(size_t) k].load(); }
    void setPadFx (int pad, int k, float v)     { padFx[(size_t) pad][(size_t) k].store (juce::jlimit (fxMin (k), fxMax (k), v)); }
    bool padHasFx (int pad) const;
    juce::File writeSliceWav (int pad, int slice);
    // il passo del sequencer può suonare una fetta (-1 = il pad intero)
    int getStepSlice (int pad, int step) const              { return stepSlice[(size_t) pad][(size_t) step].load(); }
    void setStepSlice (int pad, int step, int slice)        { stepSlice[(size_t) pad][(size_t) step].store (slice); }

    void nudgePad (int pad, double seconds);         // sposta l'inizio di un pad (anche di pochi millisecondi)
    void snapToAttack (int pad);                     // AUTO: aggancia l'inizio al primo colpo vero

    // LOAD: un brano scelto da te. In pochi secondi suona il brano intero, poi arrivano gli stem
    void loadFromFile (const juce::File& audioFile);
    void markDirtyForTest()                         { markDirty(); }
    void resetNudge (int pad);

    // inviluppo e volume di ogni pad: 0 attacco ms, 1 decadimento ms, 2 sustain 0..1, 3 rilascio ms, 4 volume dB
    enum { envAttack = 0, envDecay, envSustain, envRelease, envVolume, envCount };
    static float envMin (int k)        { static const float v[envCount] { 0.0f, 0.0f, 0.0f, 0.0f, -24.0f }; return v[k]; }
    static float envMax (int k)        { static const float v[envCount] { 2000.0f, 4000.0f, 1.0f, 4000.0f, 6.0f }; return v[k]; }
    static float envDefault (int k)    { static const float v[envCount] { 2.0f, 0.0f, 1.0f, 10.0f, 0.0f }; return v[k]; }
    float getPadEnv (int pad, int k) const        { return padEnv[(size_t) pad][(size_t) k].load(); }
    void setPadEnv (int pad, int k, float v)      { padEnv[(size_t) pad][(size_t) k].store (juce::jlimit (envMin (k), envMax (k), v)); }
    void padOnFromUI (int pad);
    void padOffFromUI (int pad);
    float padPosition (int pad) const  { return padPos[(size_t) pad].load(); }     // 0..1 mentre suona, -1 fermo
    std::atomic<int> selectedPad { 0 };            // pad scelto nell'interfaccia (le fette suonano da C2 in su)
    float uiScale = 0.8f;              // grandezza della finestra (1 = 1000 x 976)

    // ---- sequencer: 16 passi per battuta, una o due battute, un disegno per ogni pad
    static constexpr int kMaxSteps = 32;
    int numSteps() const;              // 16 oppure 32
    bool getStep (int pad, int step) const;
    void toggleStep (int pad, int step);
    void clearPattern (int pad);
    bool padHasSteps (int pad) const;
    int currentStep() const            { return seqStepNow.load(); }

    // ---- tempo
    double hostTempo() const           { return hostBpm.load(); }
    double effectiveTempo() const;     // quello a cui girano i pad
    bool hostIsPlaying() const         { return hostPlaying.load(); }

    // ---- filtri di ricerca (come li vede l'interfaccia)
    std::atomic<bool> filterBpm { true };          // LIVE ±6
    std::atomic<int> filterKey { 0 };              // 0 = ANY, 1 = MATCH (tonalità del disco corrente)
    std::atomic<int> filterSource { 0 }, filterEra { 0 };
    const juce::StringArray sourceNames { "ALL", "PROMOS!", "HYPE" };
    const juce::StringArray eraNames { "ANY", "2026", "2025", "2024", "2023", "2022", "2021", "2020", "2019", "2018" };
    void pushFilters();

    // ---- file da trascinare in Live
    juce::File writePadWav (int pad);
    juce::File writePadMidi (int pad);
    juce::File writePatternMidi();

    static constexpr int kFirstNote = 36;   // C1

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void parameterChanged (const juce::String&, float) override;
    void run() override;                              // thread di caricamento e render
    void markDirty();
    RenderSettings currentSettings() const;
    void startVoice (int pad, bool loop, bool held, int slice = -1);
    void releasePad (int pad);
    bool padIsLatched (int pad) const;
    void renderSegment (juce::AudioBuffer<float>&, int start, int num);

    // parametri (puntatori veloci)
    std::atomic<float>* pPitch = nullptr; std::atomic<float>* pTape = nullptr; std::atomic<float>* pGate = nullptr;
    std::atomic<float>* pMode = nullptr; std::atomic<float>* pLock = nullptr; std::atomic<float>* pTone = nullptr;
    std::atomic<float>* pRecTempo = nullptr; std::atomic<float>* pSeqOn = nullptr; std::atomic<float>* pSwing = nullptr;
    std::atomic<float>* pTrim = nullptr; std::atomic<float>* pSeqBars = nullptr;
    std::atomic<float>* pMute[stem::count] {};
    std::atomic<float>* pSolo[stem::count] {};

    // disco e pad (protetti da stateLock)
    mutable juce::CriticalSection stateLock;
    std::shared_ptr<const Record> record;
    std::array<PadDef, kNumPads> padDefs;
    juce::File pendingFolder;
    bool pendingKeepDefs = false;
    juce::Array<juce::File> history;
    juce::String status;
    double statusUntilMs = 0.0;                     // 0 = resta finché non cambia
    void setStatus (const juce::String&, int forMs = 0);
    std::atomic<int> recVersion { 0 };
    std::atomic<bool> dirty { false }, rendering { false }, replayNote { false };

    // audio pronto: il thread di render lo consegna, il thread audio lo prende senza bloccarsi
    juce::SpinLock setLock;
    PadSet::Ptr incoming, live, trash;
    void pushUi (bool on, int pad, int slice);

    struct Voice { bool active = false; int pad = 0; double pos = 0; float env = 0; int stage = 0; bool releasing = false, loop = false, held = false; int age = 0;
                   int slice = -1; int sliceA = 0, sliceB = 0; double rate = 1.0; bool reverse = false; float gain = 1.0f;
                   int semis = 0, variant = -1;
                   double xPos = 0.0; int xLeft = 0; };      // dissolvenza incrociata quando il loop si rimette sulla griglia
    static constexpr int kXfade = 384;
    std::array<std::atomic<int>, kNumPads> padSlices;
    std::array<std::array<std::atomic<float>, fxCount>, kNumPads> padFx;
    float padGainNow[kNumPads] { 1, 1, 1, 1, 1, 1, 1, 1 };       // SOLO / MUTE dei pad, senza click
    juce::AudioBuffer<float> padBus;                              // ogni pad suona nel suo canale, poi i suoi effetti, poi il mix
    std::array<PadFxChain, kNumPads> fxChain;
    // SYNC: con Live in play i loop seguono la griglia del progetto (posizione presa da Live)
    bool syncNow = false;
    double blockPpq = 0.0, ppqPerSample = 0.0;
    int evOffset = 0;
    std::atomic<float>* pSync = nullptr;
    double syncedPos (int pad, int length, double beats, int offset) const;
    bool onGrid (const PadAudio&) const;             // il loop è lungo quanto deve a questo tempo (niente TAPE, trim, RECORD'S TEMPO)
    double syncExpectedPpq = -1.0e9;
    float limGain = 1.0f;                            // limitatore di sicurezza sull'uscita
    std::array<std::array<std::array<std::atomic<float>, slCount>, kMaxSlices>, kNumPads> sliceParam;
    std::array<std::array<std::atomic<int>, kMaxSteps>, kNumPads> stepSlice;
    std::array<std::vector<float>, kNumPads> uiAutoSlices;          // copie per l'interfaccia (stateLock)
    juce::File awaitingFolder;                                      // LOAD: il disco che si sta aspettando (stateLock)
    std::atomic<bool> userTouchedPads { false }, stemsArrivedNote { false };
    int upgradeTick = 0;
    bool sliceBounds (const PadAudio&, int pad, int slice, int& a, int& b) const;
    std::array<std::shared_ptr<const Record>, kNumPads> padRecs;    // protetti da stateLock
    std::array<bool, kNumPads> held {};
    std::array<juce::File, kNumPads> pendingHeld;                   // dischi dei pad tenuti, da ricaricare all'apertura del progetto
    std::array<std::array<std::atomic<float>, envCount>, kNumPads> padEnv;
    std::array<Voice, 16> voices;
    int voiceClock = 0;
    float stemGain[stem::count + 1] { 1, 1, 1, 1, 1 };      // l'ultimo è il brano intero (sempre acceso)
    float toneState[2] { 0, 0 };
    std::array<std::atomic<float>, kNumPads> padPos;
    std::array<std::atomic<juce::uint32>, kNumPads> patterns;
    std::atomic<int> seqStepNow { -1 };
    juce::int64 lastStepK = 0;          // ultimo passo del sequencer già suonato
    double expectedPpq = -1.0e9;        // dove dovrebbe trovarsi Live al prossimo blocco (per accorgersi dei salti)

    // eventi dall'interfaccia (click sui pad)
    juce::AbstractFifo uiFifo { 64 };
    struct UiEvent { bool on; int pad; int slice; };
    std::array<UiEvent, 64> uiEvents;

    std::atomic<double> hostBpm { 120.0 }, sr { 44100.0 };
    std::atomic<bool> hostPlaying { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DiggerProcessor)
};
