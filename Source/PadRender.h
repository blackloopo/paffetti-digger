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
};

struct PadSet : juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<PadSet>;
    PadAudio pad[kNumPads];
    RenderSettings settings;
    std::shared_ptr<const Record> record;
};

void renderPad (const Record&, const PadDef&, const RenderSettings&, PadAudio& out);
// recs: il disco di ogni pad (con HOLD possono essere dischi diversi); main: il disco sul piatto
PadSet::Ptr renderAllPads (const std::array<std::shared_ptr<const Record>, kNumPads>& recs, std::shared_ptr<const Record> main,
                           const std::array<PadDef, kNumPads>&, const RenderSettings&, const std::atomic<bool>* cancel = nullptr);
