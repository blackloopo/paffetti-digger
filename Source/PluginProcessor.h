#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Record.h"
#include "PadRender.h"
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
    void padOnFromUI (int pad);
    void padOffFromUI (int pad);
    float padPosition (int pad) const  { return padPos[(size_t) pad].load(); }     // 0..1 mentre suona, -1 fermo
    int selectedPad = 0;               // solo interfaccia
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
    void startVoice (int pad, bool loop, bool held);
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

    struct Voice { bool active = false; int pad = 0; double pos = 0; float env = 0; bool releasing = false, loop = false, held = false; int age = 0; };
    std::array<Voice, 16> voices;
    int voiceClock = 0;
    float stemGain[stem::count] { 1, 1, 1, 1 };
    float toneState[2] { 0, 0 };
    std::array<std::atomic<float>, kNumPads> padPos;
    std::array<std::atomic<juce::uint32>, kNumPads> patterns;
    std::atomic<int> seqStepNow { -1 };
    juce::int64 lastStepK = 0;          // ultimo passo del sequencer già suonato
    double expectedPpq = -1.0e9;        // dove dovrebbe trovarsi Live al prossimo blocco (per accorgersi dei salti)

    // eventi dall'interfaccia (click sui pad)
    juce::AbstractFifo uiFifo { 64 };
    struct UiEvent { bool on; int pad; };
    std::array<UiEvent, 64> uiEvents;

    std::atomic<double> hostBpm { 120.0 }, sr { 44100.0 };
    std::atomic<bool> hostPlaying { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DiggerProcessor)
};
