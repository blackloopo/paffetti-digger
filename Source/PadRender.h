#pragma once
#include "Record.h"
#include <atomic>

// Prepara l'audio dei pad fuori dal thread audio: taglia il loop dallo stem, lo porta al tempo
// di Live (time-stretch che non cambia l'intonazione, oppure a nastro) e lo intona.
// Il thread audio poi suona solo campioni già pronti: niente latenza, niente calcoli pesanti.

struct RenderSettings
{
    double targetBpm = 120.0;    // tempo a cui devono girare i pad
    bool lockTempo = true;       // false = tempo originale del disco
    bool tape = false;           // true = come un nastro: il pitch cambia anche la velocità
    int semitones = 0;
    double outRate = 44100.0;    // sample rate dell'host

    bool sameAs (const RenderSettings& o) const
    {
        return std::abs (targetBpm - o.targetBpm) < 0.005 && lockTempo == o.lockTempo && tape == o.tape
            && semitones == o.semitones && std::abs (outRate - o.outRate) < 0.5;
    }
};

struct PadAudio
{
    int numLayers = 0;                          // 1 (uno stem) oppure 4 (FULL: uno strato per stem)
    int layerStem[stem::count] { 0, 1, 2, 3 };  // a quale stem appartiene ogni strato (per i mute)
    juce::AudioBuffer<float> layers[stem::count];
    int length = 0;                             // lunghezza in campioni, al sample rate dell'host
    double beats = 4.0;                         // lunghezza musicale
    std::vector<float> autoSlices;              // SLICE AUTO: dove partono le fette (0..1), tagliate sui colpi veri
};

struct PadSet : juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<PadSet>;
    PadAudio pad[kNumPads];
    // fette con un pitch tutto loro: lo stesso pad, intonato, sempre a tempo (stessa lunghezza)
    struct Variant { int pad = 0, semis = 0; PadAudio audio; };
    std::vector<Variant> variants;
    int findVariant (int p, int semis) const
    {
        for (size_t i = 0; i < variants.size(); ++i) if (variants[i].pad == p && variants[i].semis == semis) return (int) i;
        return -1;
    }
    RenderSettings settings;
    std::shared_ptr<const Record> record;
};

// strato speciale: il brano intero (disco senza stem ancora), sempre acceso
constexpr int kMixLayer = stem::count;

void renderPad (const Record&, const PadDef&, const RenderSettings&, PadAudio& out);

// dove cade davvero il primo colpo vicino all'inizio del pad: restituisce lo spostamento (secondi)
// da mettere in PadDef::nudge perché il loop parta sull'attacco. 0 se lì non c'è un colpo chiaro.
double findAttackNudge (const Record&, const PadDef&);

// i punti dei colpi dentro un audio (per SLICE AUTO): frazioni 0..1, al massimo maxSlices, distanti almeno minGap campioni
std::vector<float> findSlicePoints (const juce::AudioBuffer<float>* layers, int numLayers, int length, int minGap, int maxSlices);
// recs: il disco di ogni pad (con HOLD possono essere dischi diversi); main: il disco sul piatto
// sliceSemis: per ogni pad, i pitch delle fette diversi da 0 (si preparano a parte)
PadSet::Ptr renderAllPads (const std::array<std::shared_ptr<const Record>, kNumPads>& recs, std::shared_ptr<const Record> main,
                           const std::array<PadDef, kNumPads>&, const RenderSettings&, const std::atomic<bool>* cancel = nullptr,
                           const std::array<std::vector<int>, kNumPads>* sliceSemis = nullptr);
