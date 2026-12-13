#pragma once
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <functional>
#include <memory>

// La "cassa dei dischi": tiene l'elenco dei dischi già preparati dal motore (cartella render/),
// ricorda quali hai già ascoltato e quali hai tenuto, e fa lavorare il motore Python in sottofondo
// perché ce ne siano sempre alcuni pronti quando premi NEXT RECORD.

struct DigFilters
{
    bool useBpm = true;          // cerca vicino al tempo di Live
    double bpm = 124.0;
    double bpmRange = 6.0;
    juce::String camelot;        // vuoto = qualsiasi tonalità
    juce::String source;         // pezzo di percorso (es. "PROMOS!"), vuoto = tutto
    juce::String era;            // anno del file sul disco (es. "2021"), vuoto = tutto
};

class Crate : private juce::Thread
{
public:
    Crate();
    ~Crate() override;

    void setEngineFolder (const juce::File&);
    juce::File getEngineFolder() const;
    bool engineLooksValid() const;               // ci sono motore.py e il suo Python
    juce::File renderFolder() const;

    void rescan();
    int numRecords() const;
    int numReady() const;                        // preparati e non ancora ascoltati
    juce::File takeNext();                       // prossimo disco non ascoltato (lo segna come ascoltato)
    juce::File randomAny (const juce::File& notThis);
    void markSeen (const juce::File&);
    void clearSeen();                            // ricomincia: tutti i dischi tornano "da ascoltare"

    bool isKept (const juce::File&) const;
    void setKept (const juce::File&, bool);
    int numKept() const;
    juce::Array<juce::File> keptRecords() const;      // i dischi tenuti che esistono ancora

    // LOAD: un brano scelto. Passa davanti a tutto (il disco in preparazione in sottofondo si ferma)
    void requestFile (const juce::File& audioFile, const juce::String& folderName);
    bool isPreparingYours() const                { return yours.load(); }
    // FAST: modello più veloce (htdemucs, uno invece di quattro), un po' meno pulito
    void setFast (bool b);
    bool getFast() const                         { return fast.load(); }

    void setAutoDig (bool);
    bool getAutoDig() const                      { return autoDig.load(); }
    void setFilters (const DigFilters&);
    bool isDigging() const                       { return digging.load(); }
    double digProgress() const;                  // 0..1, stimato sul tempo dei render precedenti
    juce::String lastMessage() const;
    juce::String lastErrorDetail() const;        // le ultime righe scritte dal motore quando ha dato errore
    int lastEngineUpdate() const                 { return engineUpdated.load(); }   // 1 = motore.py aggiornato all'apertura

    std::function<void()> onChange;              // chiamato sul thread dei messaggi

private:
    void run() override;
    void loadState();
    void saveState() const;
    void notifyChange();
    void updateEngineScript();
    juce::File stateFile() const;

    mutable juce::CriticalSection lock;
    juce::File engine;
    juce::Array<juce::File> records;             // cartelle con info.json, dalla più vecchia
    juce::StringArray seen, kept;
    DigFilters filters;
    juce::String message, errorDetail;
    std::atomic<int> engineUpdated { 0 };

    std::atomic<bool> autoDig { true }, digging { false }, fast { false }, yours { false };
    juce::File pendingFile;
    juce::String pendingName;
    std::atomic<double> digStartMs { 0.0 }, expectedSec { 200.0 };
    std::shared_ptr<std::atomic<bool>> alive;
};
