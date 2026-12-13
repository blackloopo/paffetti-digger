#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <array>
#include <memory>
#include <vector>

// Un "disco" pescato dal motore: 30 secondi di un brano, già separati in quattro stem,
// con la griglia delle battute. È quello che il motore Python scrive in render/<nome>/.

namespace stem
{
    enum { vox = 0, drums = 1, bass = 2, music = 3, count = 4, full = -1 };
    const char* label (int s);                 // "VOX", "DRUMS", "BASS", "MUSIC", "FULL"
    int fromText (const juce::String& s);      // "vox"/"vocals", "drums", "bass", "music"/"other", "full"
}

struct PadDef
{
    int stem = stem::full;     // quale stem suona il pad (full = somma degli stem accesi)
    int startBeat = 0;         // da quale battito della griglia parte
    int numBeats = 4;          // quanto dura, in battiti (4 = una battuta)
    double nudge = 0.0;        // spostamento fine dell'inizio, in secondi (+ = più tardi)
    int pitch = 0;             // intonazione di questo pad (semitoni), in aggiunta al PITCH generale
    bool tape = false;         // TAPE solo per questo pad: il pitch cambia anche la velocità
};

constexpr int kNumPads = 8;

struct Record
{
    juce::String title, artist, source;        // titolo, artista, cartella di provenienza
    juce::File folder;                         // render/<nome>/
    double bpm = 120.0;                        // tempo vero del disco (dalla griglia)
    juce::String camelot, key;                 // tonalità (8A, "A min")
    double sampleRate = 44100.0;
    int numSamples = 0;
    double trackSeconds = 0.0;                 // durata del brano intero (se nota)

    std::vector<double> beats;                 // secondi dentro la finestra, griglia regolare
    juce::AudioBuffer<float> stems[stem::count];
    bool mixOnly = false;                      // il motore non ha ancora separato gli stem: c'è solo il brano intero
    juce::AudioBuffer<float> mix;              // il brano intero (solo quando mixOnly)
    juce::Time infoTime;                       // quando è stato scritto info.json (per accorgersi degli stem arrivati)
    bool hasStemFilesOnDisk() const;
    bool stemEmpty[stem::count] { false, false, false, false };
    std::array<PadDef, kNumPads> pads;         // i loop proposti dal motore (o quelli di riserva)
    std::vector<float> overview;               // picchi per la forma d'onda grande

    double beatTime (int i) const;             // secondi del battito i (estrapola oltre la griglia)
    int beatSample (int i) const;
    double padStart (const PadDef& d) const     { return beatTime (d.startBeat) + d.nudge; }
    double padEnd (const PadDef& d) const       { return padStart (d) + beatTime (d.startBeat + d.numBeats) - beatTime (d.startBeat); }
    int numBeats() const { return (int) beats.size(); }
    double seconds() const { return sampleRate > 0 ? numSamples / sampleRate : 0.0; }

    static std::shared_ptr<Record> load (const juce::File& folder, juce::String& error);
};

// nome della tonalità spostata di n semitoni (per il display KEY)
juce::String transposeCamelot (const juce::String& camelot, int semitones);
juce::String camelotToKeyName (const juce::String& camelot);
