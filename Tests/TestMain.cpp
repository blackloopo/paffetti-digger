// Banco di prova: costruisce dei dischi finti, fa suonare il plugin offline, misura che i pad vadano
// davvero a tempo e fotografa l'interfaccia. Serve solo per le verifiche, non entra nel plugin.
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"

struct FakePlayHead : juce::AudioPlayHead
{
    double bpm = 124.0, ppq = 0.0; bool playing = false;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p; p.setBpm (bpm); p.setPpqPosition (ppq); p.setIsPlaying (playing); return p;
    }
};

static int failures = 0;
static void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  OK    " : "  ERRORE ") << what << "\n";
    if (! ok) ++failures;
}

static void setP (DiggerProcessor& p, const char* id, float v)
{
    if (auto* prm = p.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

static void writeWav (const juce::File& f, const juce::AudioBuffer<float>& b, double sr)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (f.createOutputStream().release(), sr, 2, 16, {}, 0));
    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

// un disco finto: 30 secondi, tempo vero "bpm", primo battito a "offset" secondi
static void makeRecord (const juce::File& folder, const juce::String& name, double bpm, double offset, bool withGrid, bool withVocals)
{
    folder.createDirectory();
    const double sr = 44100.0; const int n = (int) (sr * 30.0);
    const double period = 60.0 / bpm;
    juce::AudioBuffer<float> drums (2, n), bass (2, n), vox (2, n), other (2, n);
    drums.clear(); bass.clear(); vox.clear(); other.clear();
    juce::Random rnd (7);
    juce::Array<juce::var> beats;
    int beatIndex = 0;
    for (double t = offset; t < 30.0 - 0.05; t += period, ++beatIndex)
    {
        beats.add (t);
        const int s0 = (int) (t * sr);
        for (int i = 0; i < 2200 && s0 + i < n; ++i)                         // colpo di cassa: clic + sinusoide che scende
        {
            const float env = std::exp (-(float) i / 380.0f);
            const float v = env * (0.8f * std::sin (2.0f * 3.14159f * (60.0f + 90.0f * env) * (float) i / (float) sr) + (i < 40 ? 0.5f * (rnd.nextFloat() - 0.5f) : 0.0f));
            drums.setSample (0, s0 + i, v); drums.setSample (1, s0 + i, v);
        }
        const float note = (beatIndex / 4) % 2 == 0 ? 55.0f : 65.4f;          // basso: una nota a battito
        for (int i = 0; i < (int) (period * sr * 0.8) && s0 + i < n; ++i)
        {
            const float v = 0.5f * std::sin (2.0f * 3.14159f * note * (float) i / (float) sr) * juce::jmin (1.0f, (float) i / 200.0f);
            bass.setSample (0, s0 + i, v); bass.setSample (1, s0 + i, v);
        }
    }
    for (int i = 0; i < n; ++i)
    {
        const float t = (float) i / (float) sr;
        if (withVocals) { const float v = 0.4f * std::sin (2.0f * 3.14159f * 440.0f * t); vox.setSample (0, i, v); vox.setSample (1, i, v); }
        const float o = 0.2f * (std::sin (2.0f * 3.14159f * 220.0f * t) + std::sin (2.0f * 3.14159f * 277.2f * t) + std::sin (2.0f * 3.14159f * 329.6f * t))
                        * (0.6f + 0.4f * std::sin (2.0f * 3.14159f * 0.5f * t));
        other.setSample (0, i, o); other.setSample (1, i, o * 0.9f);
    }
    writeWav (folder.getChildFile ("drums.wav"), drums, sr);
    writeWav (folder.getChildFile ("bass.wav"), bass, sr);
    writeWav (folder.getChildFile ("vocals.wav"), vox, sr);
    writeWav (folder.getChildFile ("other.wav"), other, sr);

    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    o->setProperty ("nome", name);
    o->setProperty ("percorso", "/Volumes/T7 Shield/PROMOS!/Disco Finto/" + name + ".aiff");
    o->setProperty ("bpm", 123.05);                 // il valore "a scatti" dello scanner: quello vero deve venire dalla griglia
    o->setProperty ("camelot", "10B");
    if (withGrid)
    {
        o->setProperty ("beats", beats);
        juce::Array<juce::var> pads;
        const char* stems[8] = { "full", "vocals", "vocals", "other", "other", "drums", "drums", "bass" };
        const int starts[8] = { 0, 8, 16, 4, 24, 0, 12, 8 }, lens[8] = { 16, 4, 8, 4, 8, 4, 8, 8 };
        for (int i = 0; i < 8; ++i)
        {
            juce::DynamicObject::Ptr p = new juce::DynamicObject();
            p->setProperty ("stem", stems[i]); p->setProperty ("start", starts[i]); p->setProperty ("beats", lens[i]);
            pads.add (juce::var (p.get()));
        }
        o->setProperty ("pads", pads);
    }
    folder.getChildFile ("info.json").replaceWithText (juce::JSON::toString (juce::var (o.get())));
}

static void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

static bool waitReady (DiggerProcessor& p, int timeoutMs = 20000)
{
    const auto t0 = juce::Time::getMillisecondCounter();
    int calm = 0;
    while (juce::Time::getMillisecondCounter() - t0 < (juce::uint32) timeoutMs)
    {
        pump (50);
        // un blocco a vuoto: è il thread audio che prende in consegna i pad pronti
        juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m; p.processBlock (b, m);
        if (p.getRecord() != nullptr && ! p.isRendering() && p.getStatus().isEmpty()) { if (++calm > 12) return true; } else calm = 0;
    }
    return false;
}

// suona per "seconds" e restituisce l'audio (canale sinistro)
static std::vector<float> run (DiggerProcessor& p, FakePlayHead& ph, double sr, double seconds, juce::MidiBuffer* first = nullptr,
                               std::vector<std::pair<double, juce::MidiMessage>> timed = {}, int block = 256)
{
    std::vector<float> out;
    const int total = (int) (seconds * sr);
    for (int pos = 0; pos < total; pos += block)
    {
        juce::AudioBuffer<float> b (2, block); juce::MidiBuffer m;
        if (pos == 0 && first != nullptr) m = *first;
        for (auto& tm : timed) { const int s = (int) (tm.first * sr); if (s >= pos && s < pos + block) m.addEvent (tm.second, s - pos); }
        p.processBlock (b, m);
        if (ph.playing) ph.ppq += block * ph.bpm / (60.0 * sr);
        for (int i = 0; i < block; ++i) out.push_back (b.getSample (0, i));
    }
    return out;
}

static float rms (const std::vector<float>& v, int a, int b)
{
    double s = 0; a = juce::jmax (0, a); b = juce::jmin ((int) v.size(), b);
    for (int i = a; i < b; ++i) s += v[(size_t) i] * v[(size_t) i];
    return b > a ? (float) std::sqrt (s / (b - a)) : 0.0f;
}

// istanti (in secondi) in cui parte un colpo
static std::vector<double> onsets (const std::vector<float>& v, double sr, float thr = 0.12f)
{
    std::vector<double> out; int hold = 0;
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (hold > 0) { --hold; continue; }
        if (std::abs (v[i]) > thr) { out.push_back ((double) i / sr); hold = (int) (sr * 0.2); }
    }
    return out;
}

static double zeroCrossHz (const std::vector<float>& v, double sr, int a, int b)
{
    int n = 0;
    for (int i = a + 1; i < b; ++i) if (v[(size_t) i - 1] <= 0.0f && v[(size_t) i] > 0.0f) ++n;
    return n * sr / (double) (b - a);
}

static void snapshot (juce::Component& ed, const juce::File& f)
{
    pump (150);
    auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    juce::FileOutputStream os (f); juce::PNGImageFormat png; png.writeImageToStream (img, os);
    std::cout << "  foto: " << f.getFullPathName() << " " << img.getWidth() << "x" << img.getHeight() << "\n";
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::File outDir (argc > 1 ? argv[1] : "/tmp/pd_test");
    outDir.createDirectory();

    // ---- dischi finti in una cartella "motore" finta
    auto engine = outDir.getChildFile ("Paffetti Digger Motore");
    engine.getChildFile ("render").deleteRecursively();
    makeRecord (engine.getChildFile ("render").getChildFile ("disco_a"), "Jovonn & DJ Deep - Back In The Dark", 122.0, 0.13, true, true);
    juce::Thread::sleep (1100);
    makeRecord (engine.getChildFile ("render").getChildFile ("disco_b"), "Chez Damier - Untitled B2", 126.5, 0.02, false, false);
    juce::Thread::sleep (1100);
    makeRecord (engine.getChildFile ("render").getChildFile ("disco_c"), "Moodymann - Shades Of Jae", 118.0, 0.30, true, true);

    const double sr = 48000.0; const int block = 256;
    auto proc = std::make_unique<DiggerProcessor>();
    FakePlayHead ph; proc->setPlayHead (&ph);
    proc->setPlayConfigDetails (0, 2, sr, block);
    proc->prepareToPlay (sr, block);
    proc->crate.setEngineFolder (engine);
    proc->crate.clearSeen();
    proc->filterBpm.store (true);

    std::cout << "Dischi nella cassa: " << proc->crate.numRecords() << ", pronti: " << proc->crate.numReady() << "\n";
    check (proc->crate.numRecords() == 3, "la cassa trova i 3 dischi");

    // ---- interfaccia a vuoto
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());
        ed->setSize (DiggerPanel::W, DiggerPanel::H);
        snapshot (*ed, outDir.getChildFile ("ui_vuota.png"));
    }

    // ---- NEXT RECORD: carica il primo disco
    proc->nextRecord();
    check (waitReady (*proc), "il primo disco si carica e i pad vengono preparati");
    auto rec = proc->getRecord();
    if (rec == nullptr) { std::cout << "nessun disco: " << proc->getStatus() << "\n"; return 1; }
    std::cout << "  disco: " << rec->artist << " / " << rec->title << "  bpm " << rec->bpm << "  battiti " << rec->numBeats() << "  " << rec->source << "\n";
    // ================== PROVA DI LUNGA DURATA (PDTest <cartella> soak): il suono resta uguale dopo minuti di uso?
    if (argc > 2 && juce::String (argv[2]) == "soak")
    {
        ph.bpm = 124.0; ph.playing = false;
        run (*proc, ph, sr, 0.5);
        waitReady (*proc);
        // discontinuità in un segnale liscio (la voce di prova è una sinusoide a 440 Hz)
        auto clicks = [] (const std::vector<float>& v, int from)
        {
            int c = 0;
            for (size_t i = (size_t) juce::jmax (2, from); i < v.size(); ++i)
                if (std::abs (v[i] - 2.0f * v[i - 1] + v[i - 2]) > 0.05f) { ++c; i += 64; }
            return c;
        };
        auto holdFor = [&] (int pad, double secs)
        {
            ph.playing = true; ph.ppq = 0.0;
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + pad, (juce::uint8) 100), 0);
            auto a = run (*proc, ph, sr, secs, &on);
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + pad), 0);
            run (*proc, ph, sr, 0.2, &off);
            ph.playing = false; run (*proc, ph, sr, 0.3);
            return a;
        };
        std::cout << "SOAK 1: pad voce tenuto 6 minuti, Live a 124, SYNC acceso\n";
        auto a = holdFor (1, 360.0);
        std::cout << "  click: " << clicks (a, (int) (0.1 * sr)) << "\n";
        // stesso punto della battuta, minuto 1 contro minuto 5
        const double cyc = 4.0 * 60.0 / 124.0 * sr;
        auto corrAt = [&] (int c0, int c1)
        {
            const int i0 = (int) std::llround (c0 * cyc), i1 = (int) std::llround (c1 * cyc);
            double sxy = 0, sxx = 0, syy = 0, md = 0;
            for (int i = 2000; i < (int) cyc - 2000; ++i)
            {
                const double x = a[(size_t) (i0 + i)], y = a[(size_t) (i1 + i)];
                sxy += x * y; sxx += x * x; syy += y * y; md = juce::jmax (md, std::abs (x - y));
            }
            std::cout << "  battuta " << c0 << " contro battuta " << c1 << ": correlazione " << juce::String (sxy / std::sqrt (sxx * syy + 1e-12), 5)
                      << ", differenza massima " << juce::String (md, 4) << "\n";
        };
        corrAt (5, 30); corrAt (5, 120); corrAt (5, 175);

        std::cout << "SOAK 2: stesso, con BPM +1 (trim)\n";
        setP (*proc, "trim", 1.0f); waitReady (*proc);
        auto b = holdFor (1, 30.0);
        std::cout << "  click: " << clicks (b, (int) (0.1 * sr)) << "\n";
        setP (*proc, "trim", 0.0f); waitReady (*proc);

        std::cout << "SOAK 3: RECORD'S TEMPO acceso\n";
        setP (*proc, "recTempo", 1.0f); waitReady (*proc);
        auto c = holdFor (1, 30.0);
        std::cout << "  click: " << clicks (c, (int) (0.1 * sr)) << "\n";
        setP (*proc, "recTempo", 0.0f); waitReady (*proc);

        std::cout << "SOAK 4: Live cambia tempo mentre il pad suona (124 -> 126)\n";
        {
            ph.playing = true; ph.ppq = 0.0;
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 37, (juce::uint8) 100), 0);
            auto d1 = run (*proc, ph, sr, 5.0, &on);
            ph.bpm = 126.0;
            std::vector<float> d2;
            for (int k = 0; k < 40; ++k) { auto t = run (*proc, ph, sr, 0.25); d2.insert (d2.end(), t.begin(), t.end()); juce::MessageManager::getInstance()->runDispatchLoopUntil (5); }
            std::cout << "  click prima: " << clicks (d1, (int) (0.1 * sr)) << ", nei 10 s dopo il cambio: " << clicks (d2, 0) << "\n";
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 37), 0);
            run (*proc, ph, sr, 0.2, &off);
            ph.playing = false; ph.bpm = 124.0; run (*proc, ph, sr, 0.3); waitReady (*proc);
        }

        std::cout << "SOAK 4b: dopo il cambio di tempo (e l'audio rifatto) la batteria torna sulla griglia a 126\n";
        {
            ph.bpm = 126.0; run (*proc, ph, sr, 0.3); waitReady (*proc);
            ph.playing = true; ph.ppq = 0.0;
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
            auto x = run (*proc, ph, sr, 3.0, &on);
            auto os = onsets (x, sr);
            double worst = 0; for (auto t : os) { const double b2 = t * 126.0 / 60.0; worst = juce::jmax (worst, std::abs (b2 - std::round (b2)) * 60.0 / 126.0); }
            std::cout << "  colpi: " << os.size() << ", scarto massimo dalla griglia " << juce::String (worst * 1000.0, 2) << " ms\n";
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 5), 0);
            run (*proc, ph, sr, 0.2, &off);
            ph.playing = false; ph.bpm = 124.0; run (*proc, ph, sr, 0.3); waitReady (*proc);
        }

        std::cout << "SOAK 5: il suono torna identico dopo aver usato e rimesso a zero tutti gli effetti?\n";
        {
            auto before = holdFor (1, 4.0);
            for (int k = 0; k < DiggerProcessor::fxCount; ++k) proc->setPadFx (1, k, DiggerProcessor::fxMax (k) * 0.6f);
            proc->setPadFx (1, DiggerProcessor::fxRepeat, 1.0f);
            holdFor (1, 8.0);
            for (int k = 0; k < DiggerProcessor::fxCount; ++k) proc->setPadFx (1, k, DiggerProcessor::fxDefault (k));
            run (*proc, ph, sr, 15.0);
            auto after = holdFor (1, 4.0);
            double md = 0; for (size_t i = 0; i < before.size() && i < after.size(); ++i) md = juce::jmax (md, (double) std::abs (before[i] - after[i]));
            std::cout << "  differenza massima prima/dopo: " << juce::String (md, 5) << "\n";
        }

        std::cout << "SOAK 6: il suono torna identico dopo 20 cambi di pitch avanti e indietro?\n";
        {
            auto before = holdFor (1, 4.0);
            for (int k = 0; k < 20; ++k) { setP (*proc, "pitch", (float) ((k % 5) - 2)); waitReady (*proc, 5000); }
            setP (*proc, "pitch", 0.0f); waitReady (*proc);
            auto after = holdFor (1, 4.0);
            double md = 0; for (size_t i = 0; i < before.size() && i < after.size(); ++i) md = juce::jmax (md, (double) std::abs (before[i] - after[i]));
            std::cout << "  differenza massima prima/dopo: " << juce::String (md, 5) << "\n";
        }

        std::cout << "SOAK 7: 3 minuti con loop, sequencer, effetti che cambiano e cambi di disco\n";
        {
            setP (*proc, "seqOn", 1.0f);
            for (int s2 : { 0, 4, 8, 12 }) proc->toggleStep (7, s2);
            ph.playing = true; ph.ppq = 0.0;
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
            on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
            run (*proc, ph, sr, 0.1, &on);
            float worst = 0; bool bad = false; double peakMax = 0;
            for (int t = 0; t < 180; ++t)
            {
                if (t % 20 == 5) proc->setPadFx (5, DiggerProcessor::fxCut, (float) ((t / 20) % 3 - 1) * 0.5f);
                if (t % 30 == 10) proc->setPadFx (1, DiggerProcessor::fxDelay, (t / 30) % 2 ? 0.5f : 0.0f);
                if (t % 45 == 20) setP (*proc, "pitch", (float) ((t / 45) % 3 - 1));
                if (t % 60 == 59) proc->nextRecord();
                auto x = run (*proc, ph, sr, 1.0);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (2);
                for (auto v : x) { if (! std::isfinite (v)) bad = true; peakMax = juce::jmax (peakMax, (double) std::abs (v)); }
                worst = juce::jmax (worst, rms (x, 0, (int) x.size()));
            }
            std::cout << "  valori non validi: " << (bad ? "SI" : "no") << ", picco massimo " << peakMax << ", rms massimo " << worst << "\n";
        }
        return 0;
    }

    check (std::abs (rec->bpm - 122.0) < 0.05, "il tempo vero viene dalla griglia (122.0), non dal valore a scatti (123.05)");
    check (proc->getPadDefs()[5].stem == stem::drums && proc->getPadDefs()[5].numBeats == 4, "i pad proposti dal motore vengono letti");

    // ---- pad 6 (batteria, 1 battuta) tenuto premuto: i colpi devono cadere al tempo di Live (124), non a 122
    ph.bpm = 124.0; ph.playing = false;
    run (*proc, ph, sr, 0.5);
    check (waitReady (*proc), "pad pronti a 124 bpm");
    {
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 4.2, &on, { { 3.6, juce::MidiMessage::noteOff (1, 36 + 5) } });
        auto os = onsets (a, sr);
        std::cout << "  colpi a: "; for (auto t : os) std::cout << juce::String (t, 3) << " "; std::cout << "\n";
        bool tempoOk = os.size() >= 7;
        for (size_t i = 1; i < os.size() && i < 7; ++i) tempoOk = tempoOk && std::abs ((os[i] - os[i - 1]) - 60.0 / 124.0) < 0.004;
        check (tempoOk, "LOOP: colpi ogni 0.484 s (124 bpm), il loop gira senza buchi");
        check (rms (a, (int) (3.7 * sr), (int) (4.2 * sr)) < 0.001f, "GATE: lasciando il tasto il pad tace");
        check (rms (a, 0, (int) (0.3 * sr)) > 0.02f, "il pad suona appena premuto (nessun ritardo)");
    }

    // ---- TRIG senza gate: una nota breve fa suonare tutta la battuta una volta sola
    setP (*proc, "mode", 1.0f); setP (*proc, "gate", 0.0f);
    {
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 3.0, &on, { { 0.1, juce::MidiMessage::noteOff (1, 36 + 5) } });
        auto os = onsets (a, sr);
        check (os.size() == 4, "TRIG senza gate: 4 colpi e poi stop (trovati " + juce::String ((int) os.size()) + ")");
    }
    setP (*proc, "mode", 0.0f); setP (*proc, "gate", 1.0f);

    // ---- intonazione: voce a 440 Hz, +12 semitoni = 880 Hz, tempo invariato
    {
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 1.0, &on);
        const double hz0 = zeroCrossHz (a, sr, (int) (0.3 * sr), (int) (0.8 * sr));
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 1), 0);
        run (*proc, ph, sr, 0.2, &off);
        setP (*proc, "pitch", 12.0f);
        check (waitReady (*proc), "pad pronti con pitch +12");
        auto b = run (*proc, ph, sr, 1.0, &on);
        const double hz1 = zeroCrossHz (b, sr, (int) (0.3 * sr), (int) (0.8 * sr));
        run (*proc, ph, sr, 0.2, &off);
        std::cout << "  voce: " << hz0 << " Hz, con +12: " << hz1 << " Hz\n";
        check (std::abs (hz0 - 440.0) < 6.0 && std::abs (hz1 - 880.0) < 12.0, "PITCH: 440 Hz resta 440, +12 diventa 880");
        setP (*proc, "pitch", 0.0f);
        waitReady (*proc);
    }

    // ---- mute: con VOX spento il pad della voce tace
    {
        setP (*proc, "muteVox", 1.0f);
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 0.6, &on);
        check (rms (a, (int) (0.2 * sr), (int) (0.6 * sr)) < 0.001f, "MUTE VOX: il pad della voce tace");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 1), 0);
        run (*proc, ph, sr, 0.2, &off);
        setP (*proc, "muteVox", 0.0f);
    }

    // ---- sequencer: passi 1, 5, 9, 13 sul pad della batteria, con Live che gira
    {
        for (int s : { 0, 4, 8, 12 }) proc->toggleStep (5, s);
        proc->toggleStep (5, 7);                     // un sedicesimo dispari, per lo swing
        setP (*proc, "seqOn", 0.0f);
        ph.playing = true; ph.ppq = 0.0;
        auto quiet = run (*proc, ph, sr, 1.0);
        check (rms (quiet, 0, (int) quiet.size()) < 0.001f, "SEQ OFF: con Live in play non suona niente da solo");
        ph.playing = false; run (*proc, ph, sr, 0.3);

        setP (*proc, "seqOn", 1.0f); setP (*proc, "swing", 50.0f);
        ph.playing = true; ph.ppq = 0.0;
        std::vector<double> starts; float last = -1.0f; double t = 0.0;
        for (int i = 0; i < (int) (4.0 * 60.0 / 124.0 * sr / 64.0); ++i)          // una battuta a blocchi piccoli
        {
            juce::AudioBuffer<float> b (2, 64); juce::MidiBuffer m; proc->processBlock (b, m);
            ph.ppq += 64 * ph.bpm / (60.0 * sr); t += 64.0 / sr;
            const float pos = proc->padPosition (5);
            if (pos >= 0.0f && (last < 0.0f || pos < last)) starts.push_back (t * ph.bpm / 60.0);   // in battiti
            last = pos;
        }
        std::cout << "  partenze (battiti): "; for (auto x : starts) std::cout << juce::String (x, 3) << " "; std::cout << "\n";
        const double expected[5] = { 0.0, 1.0, 1.75, 2.0, 3.0 };
        bool ok = starts.size() == 5;
        for (size_t i = 0; ok && i < 5; ++i) ok = std::abs (starts[i] - expected[i]) < 0.02;
        check (ok, "SEQ ON: il pad parte sui passi accesi (1, 5, 8, 9, 13)");

        ph.playing = false; run (*proc, ph, sr, 0.3);
        setP (*proc, "swing", 66.0f);
        ph.playing = true; ph.ppq = 0.0; starts.clear(); last = -1.0f; t = 0.0;
        for (int i = 0; i < (int) (4.0 * 60.0 / 124.0 * sr / 64.0); ++i)
        {
            juce::AudioBuffer<float> b (2, 64); juce::MidiBuffer m; proc->processBlock (b, m);
            ph.ppq += 64 * ph.bpm / (60.0 * sr); t += 64.0 / sr;
            const float pos = proc->padPosition (5);
            if (pos >= 0.0f && (last < 0.0f || pos < last)) starts.push_back (t * ph.bpm / 60.0);
            last = pos;
        }
        check (starts.size() == 5 && std::abs (starts[2] - (1.75 + 0.08)) < 0.02, "SWING 66%: il sedicesimo dispari arriva in ritardo (1.83 invece di 1.75)");
        ph.playing = false; run (*proc, ph, sr, 0.3);
    }

    // ---- spostamento fine dell'inizio: +20 ms sul pad della batteria = il primo colpo arriva 20 ms prima
    {
        auto d = proc->getPadDefs()[5];
        proc->nudgePad (5, 0.020);
        check (waitReady (*proc), "pad pronti dopo lo spostamento di +20 ms");
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 1.2, &on);
        auto os = onsets (a, sr);
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 5), 0);
        run (*proc, ph, sr, 0.2, &off);
        std::cout << "  colpi dopo lo spostamento: "; for (auto t : os) std::cout << juce::String (t, 3) << " "; std::cout << "\n";
        // dopo lo spostamento il primo colpo (che stava all'inizio) è uscito dal loop: il secondo arriva a 0.484 - 0.020
        check (os.size() >= 2 && std::abs (os[0] - (60.0 / 124.0 - 0.020 * 122.0 / 124.0)) < 0.004, "START +20 MS: il colpo arriva 20 ms prima");
        proc->setPadDef (5, d);
        waitReady (*proc);
    }

    // ---- AUTO: inizio spostato di 30 ms per sbaglio, AUTO lo riporta sul colpo
    {
        auto d = proc->getPadDefs()[5];
        auto d2 = d; d2.nudge = 0.030;
        proc->setPadDef (5, d2);
        proc->snapToAttack (5);
        const double nd = proc->getPadDefs()[5].nudge;
        std::cout << "  AUTO: spostamento trovato " << juce::String (nd * 1000.0, 1) << " ms\n";
        check (std::abs (nd) < 0.004, "AUTO: il pad torna a partire sul colpo vero");
        proc->setPadDef (5, d);
        waitReady (*proc);
    }

    // ---- SLICE AUTO + KEYS: le fette tagliate sui colpi, la tastiera suona le fette
    {
        proc->setSlices (5, DiggerProcessor::kAutoSlices);
        proc->markDirtyForTest();
        check (waitReady (*proc), "pad pronti con SLICE AUTO");
        const auto pts = proc->slicePoints (5);
        std::cout << "  fette automatiche: "; for (auto x : pts) std::cout << juce::String (x, 3) << " "; std::cout << "\n";
        bool ok = pts.size() == 5;
        for (int k = 0; ok && k < 4; ++k) ok = std::abs (pts[(size_t) k] - 0.25f * k) < 0.02f;
        check (ok, "SLICE AUTO: 4 fette, una per colpo di cassa");

        proc->keysPad.store (5);
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 2, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 1.0, &on);
        auto os = onsets (a, sr);
        check (os.size() == 1 && os[0] < 0.005 && rms (a, (int) (0.6 * sr), (int) a.size()) < 0.001f, "KEYS: la nota D1 suona la terza fetta, un colpo solo");
        check (proc->padPosition (1) < 0.0f, "KEYS: le note non suonano più i pad interi");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 2), 0);
        run (*proc, ph, sr, 0.1, &off);

        // fetta al contrario
        proc->setSliceParam (5, 0, DiggerProcessor::slReverse, 1.0f);
        juce::MidiBuffer on0; on0.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
        auto rv = run (*proc, ph, sr, 0.6, &on0);
        const float early = rms (rv, 0, (int) (0.05 * sr)), late = rms (rv, (int) (0.40 * sr), (int) (0.47 * sr));
        check (late > early * 3.0f, "REV: la fetta suona al contrario (il colpo arriva in fondo)");
        juce::MidiBuffer off0; off0.addEvent (juce::MidiMessage::noteOff (1, 36), 0);
        run (*proc, ph, sr, 0.1, &off0);
        proc->setSliceParam (5, 0, DiggerProcessor::slReverse, 0.0f);
        proc->keysPad.store (-1);
        proc->setSlices (5, 0);
    }

    // ---- pitch di una fetta: più alta ma stessa durata (sempre a tempo)
    {
        proc->setSlices (1, 4);
        proc->setSliceParam (1, 0, DiggerProcessor::slPitch, 12.0f);
        check (waitReady (*proc), "fetta intonata preparata");
        proc->keysPad.store (1);
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 0.6, &on);
        const double hz = zeroCrossHz (a, sr, (int) (0.02 * sr), (int) (0.4 * sr));
        int last = 0; for (int i = 0; i < (int) a.size(); ++i) if (std::abs (a[(size_t) i]) > 0.01f) last = i;
        const double len = last / sr, want = 60.0 / 124.0;
        std::cout << "  fetta +12: " << juce::String (hz, 1) << " Hz, durata " << juce::String (len, 3) << " s (un battito = " << juce::String (want, 3) << ")\n";
        check (std::abs (hz - 880.0) < 15.0 && std::abs (len - want) < 0.02, "PITCH DELLA FETTA: +12 = 880 Hz e la durata non cambia");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36), 0);
        run (*proc, ph, sr, 0.1, &off);
        proc->keysPad.store (-1);
        proc->setSliceParam (1, 0, DiggerProcessor::slPitch, 0.0f);
        proc->setSlices (1, 0);
    }

    // ---- pitch del solo pad 2 (voce) a +7: gli altri restano com'erano
    {
        auto d = proc->getPadDefs()[1];
        auto d2 = d; d2.pitch = 7;
        proc->setPadDef (1, d2);
        check (waitReady (*proc), "pad 2 intonato");
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 1.0, &on);
        const double hz = zeroCrossHz (a, sr, (int) (0.3 * sr), (int) (0.8 * sr));
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 1), 0);
        run (*proc, ph, sr, 0.2, &off);
        std::cout << "  pad 2 a +7: " << juce::String (hz, 1) << " Hz (atteso 659)\n";
        check (std::abs (hz - 659.3) < 10.0, "PAD PITCH: solo il pad 2 sale di 7 semitoni");
        proc->setPadDef (1, d);
        waitReady (*proc);
    }

    // ---- SYNC: Live in play da 0.6 battiti, il loop di batteria parte agganciato: colpi sui battiti interi
    {
        setP (*proc, "seqOn", 0.0f);               // il sequencer (acceso nelle prove prima) qui non deve suonare
        ph.playing = true; ph.ppq = 0.6;
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 1.5, &on);
        auto os = onsets (a, sr);
        std::cout << "  SYNC, colpi a: "; for (auto t : os) std::cout << juce::String (t, 3) << " "; std::cout << "\n";
        const double first = (1.0 - 0.6) * 60.0 / 124.0;
        check (os.size() >= 2 && std::abs (os[0] - first) < 0.004 && std::abs (os[1] - os[0] - 60.0 / 124.0) < 0.004,
               "SYNC: il loop sta sulla griglia di Live (primo colpo sul battito 2, non subito)");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 5), 0);
        run (*proc, ph, sr, 0.1, &off);
        ph.playing = false; run (*proc, ph, sr, 0.1);
    }

    // ---- SOLO e MUTE dei pad
    auto playRms = [&] (int pad, double secs)
    {
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + pad, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, secs, &on);
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + pad), 0);
        run (*proc, ph, sr, 0.05, &off);
        run (*proc, ph, sr, 0.3);
        return rms (a, (int) (0.1 * sr), (int) a.size());
    };
    {
        const float drumsAlone = playRms (5, 0.8);
        proc->padSolo[1].store (true);
        const float soloOther = playRms (5, 0.8);
        proc->padSolo[1].store (false);
        proc->padMute[5].store (true);
        const float muted = playRms (5, 0.8);
        proc->padMute[5].store (false);
        check (drumsAlone > 0.02f && soloOther < 0.001f && muted < 0.001f, "SOLO su un altro pad e MUTE: il pad della batteria tace");
    }

    // ---- FX per pad: il filtro sul pad 2 (voce) non tocca il pad 6 (batteria)
    {
        const float voxDry = playRms (1, 0.8), drumsDry = playRms (5, 0.8);
        proc->setPadFx (1, DiggerProcessor::fxCut, -0.95f);
        const float voxLow = playRms (1, 0.8), drumsSame = playRms (5, 0.8);
        proc->setPadFx (1, DiggerProcessor::fxCut, 0.0f);
        std::cout << "  voce " << voxDry << " -> filtrata " << voxLow << ", batteria " << drumsDry << " -> " << drumsSame << "\n";
        check (voxLow < voxDry * 0.2f && std::abs (drumsSame - drumsDry) < drumsDry * 0.02f, "FILTER: abbassa solo il pad su cui è messo");

        // EQ: LOW a -24 dB sul basso (pad 8), MID e HIGH lasciati stare
        const float bassDry = playRms (7, 0.8);
        proc->setPadFx (7, DiggerProcessor::fxLow, -24.0f);
        const float bassCut = playRms (7, 0.8);
        proc->setPadFx (7, DiggerProcessor::fxLow, 0.0f);
        proc->setPadFx (1, DiggerProcessor::fxMid, 6.0f);
        const float voxMid = playRms (1, 0.8);
        proc->setPadFx (1, DiggerProcessor::fxMid, 0.0f);
        std::cout << "  EQ: basso " << bassDry << " -> LOW -24: " << bassCut << ";  voce " << voxDry << " -> MID +6: " << voxMid << "\n";
        check (bassCut < bassDry * 0.25f && voxMid > voxDry * 1.2f, "EQ 3 BANDE: il LOW toglie il basso, il MID alza la voce");

        proc->setPadFx (1, DiggerProcessor::fxMod, 1.0f);
        const float ph1 = playRms (1, 0.8);
        proc->setPadFx (1, DiggerProcessor::fxModType, 1.0f);
        const float fl1 = playRms (1, 0.8);
        proc->setPadFx (1, DiggerProcessor::fxMod, 0.0f); proc->setPadFx (1, DiggerProcessor::fxModType, 0.0f);
        check (std::isfinite (ph1) && std::isfinite (fl1) && ph1 > 0.01f && fl1 > 0.01f, "PHASER e FLANGER suonano (niente silenzi o errori)");
    }
    {
        // COMP sul pad FULL (tutto il disco): poco = un po' più pieno, tanto = schiacciato (picco/rms molto più basso)
        auto crest = [&] (float& rmsOut)
        {
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
            auto a = run (*proc, ph, sr, 2.0, &on);
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36), 0);
            run (*proc, ph, sr, 0.3, &off);
            float pk = 0.0f; for (int i = (int) (0.05 * sr); i < (int) a.size(); ++i) pk = juce::jmax (pk, std::abs (a[(size_t) i]));
            rmsOut = rms (a, (int) (0.05 * sr), (int) a.size());
            return pk / juce::jmax (1.0e-6f, rmsOut);
        };
        float r0, r1, r2;
        const float c0 = crest (r0);
        proc->setPadFx (0, DiggerProcessor::fxComp, 0.15f);
        const float c1 = crest (r1);
        proc->setPadFx (0, DiggerProcessor::fxComp, 1.0f);
        const float c2 = crest (r2);
        proc->setPadFx (0, DiggerProcessor::fxComp, 0.0f);
        run (*proc, ph, sr, 0.3);
        std::cout << "  COMP picco/rms: spento " << c0 << " (rms " << r0 << "), poco " << c1 << " (rms " << r1 << "), tutto " << c2 << " (rms " << r2 << ")\n";
        check (c1 < c0 && c2 < c0 * 0.7f && r1 > r0 && r2 > r1 && r2 < 0.9f, "COMP: poco = più pieno, tutto = schiacciato, senza esplodere");
    }
    {
        // LFO sul filtro della voce, 1/4: il volume si apre e si chiude a ogni battito
        proc->setPadFx (1, DiggerProcessor::fxCut, -0.55f);
        proc->setPadFx (1, DiggerProcessor::fxLfoDepth, 1.0f);
        proc->setPadFx (1, DiggerProcessor::fxLfoRate, 2.0f);
        proc->setPadFx (1, DiggerProcessor::fxLfoFilter, 1.0f);
        ph.playing = true; ph.ppq = 0.0;
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 2.0, &on);
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 1), 0);
        run (*proc, ph, sr, 0.2, &off);
        ph.playing = false; run (*proc, ph, sr, 0.3);
        // finestre di 1/8 di battito: devono alternare forte e piano con periodo di un battito
        const double beat = 60.0 / 124.0;
        std::vector<float> w; for (double t = 0.2; t + beat / 8 < 1.9; t += beat / 8) w.push_back (rms (a, (int) (t * sr), (int) ((t + beat / 8) * sr)));
        float mx = 0, mn = 1e9f; for (auto v : w) { mx = juce::jmax (mx, v); mn = juce::jmin (mn, v); }
        std::cout << "  LFO sul filtro: rms tra " << mn << " e " << mx << "\n";
        check (mx > mn * 3.0f, "LFO: il filtro si apre e si chiude a tempo");
        for (int k : { (int) DiggerProcessor::fxCut, (int) DiggerProcessor::fxLfoDepth }) proc->setPadFx (1, k, DiggerProcessor::fxDefault (k));
    }
    {
        // TAPE DELAY sul pad della voce: dopo aver lasciato il tasto restano le ripetizioni
        auto tailAfter = [&] ()
        {
            juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
            auto a = run (*proc, ph, sr, 1.2, &on, { { 0.2, juce::MidiMessage::noteOff (1, 36 + 1) } });
            run (*proc, ph, sr, 2.5);
            return rms (a, (int) (0.45 * sr), (int) (0.75 * sr));
        };
        const float dry = tailAfter();
        proc->setPadFx (1, DiggerProcessor::fxDelay, 0.7f);
        const float wet = tailAfter();
        proc->setPadFx (1, DiggerProcessor::fxDelay, 0.0f);
        run (*proc, ph, sr, 3.0);
        std::cout << "  dopo il rilascio: senza delay " << dry << ", con delay " << wet << "\n";
        check (dry < 0.001f && wet > 0.02f, "TAPE DELAY: dopo il rilascio restano le ripetizioni del pad");
    }
    {
        // BEAT REPEAT 1/8 sul loop di batteria, Live in play: un colpo ogni mezzo battito
        proc->setPadFx (5, DiggerProcessor::fxRepeat, 1.0f);
        proc->setPadFx (5, DiggerProcessor::fxGrid, 1.0f);
        ph.playing = true; ph.ppq = 0.0;
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 1.6, &on);
        auto os = onsets (a, sr, 0.12f);
        std::vector<double> gaps; for (size_t i = 1; i < os.size(); ++i) gaps.push_back (os[i] - os[i - 1]);
        std::cout << "  BEAT REPEAT, colpi a: "; for (auto t : os) std::cout << juce::String (t, 3) << " "; std::cout << "\n";
        bool ok = gaps.size() >= 4;
        for (auto gp : gaps) ok = ok && std::abs (gp - 30.0 / 124.0) < 0.01;
        check (ok, "BEAT REPEAT 1/8: il colpo si ripete ogni mezzo battito");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 5), 0);
        proc->setPadFx (5, DiggerProcessor::fxRepeat, 0.0f);
        run (*proc, ph, sr, 0.2, &off);
        ph.playing = false; run (*proc, ph, sr, 0.5);
    }

    // ---- ATTACK lento e VOLUME
    {
        proc->setPadEnv (1, DiggerProcessor::envAttack, 500.0f);
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 1, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 0.8, &on);
        const float early = rms (a, 0, (int) (0.05 * sr)), late = rms (a, (int) (0.6 * sr), (int) (0.8 * sr));
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 1), 0);
        run (*proc, ph, sr, 0.2, &off);
        check (early < late * 0.15f, "ATTACK 500 MS: il suono entra piano");
        proc->setPadEnv (1, DiggerProcessor::envAttack, 2.0f);
        proc->setPadEnv (1, DiggerProcessor::envVolume, -6.0f);
        auto b = run (*proc, ph, sr, 0.8, &on);
        run (*proc, ph, sr, 0.2, &off);
        check (std::abs (rms (b, (int) (0.6 * sr), (int) (0.8 * sr)) / late - 0.5f) < 0.03f, "VOLUME -6 DB: metà ampiezza");
        proc->setPadEnv (1, DiggerProcessor::envVolume, 0.0f);
    }

    // ---- file da trascinare
    {
        auto wav = proc->writePadWav (5);
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (wav));
        const double want = 4.0 * 60.0 / 124.0;
        check (r != nullptr && std::abs (r->lengthInSamples / r->sampleRate - want) < 0.002,
               "WAV del pad: lungo esattamente una battuta a 124 bpm (" + juce::String (r != nullptr ? r->lengthInSamples / r->sampleRate : 0.0, 4) + " s)");
        std::cout << "  " << wav.getFileName() << "\n";
        auto mid = proc->writePadMidi (5), seq = proc->writePatternMidi();
        juce::MidiFile mf; juce::FileInputStream is (seq);
        check (mid.existsAsFile() && seq.existsAsFile() && mf.readFrom (is) && mf.getTrack (0)->getNumEvents() >= 10, "MIDI del pad e della sequenza scritti");
    }

    // ---- disco suonabile subito (solo brano intero), poi arrivano gli stem
    {
        auto f = engine.getChildFile ("render").getChildFile ("disco_veloce");
        f.deleteRecursively();
        makeRecord (f, "Theo Parrish - Prova Veloce", 124.0, 0.05, true, true);
        // il motore scrive prima mix.wav e un info.json con solo_mix
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        juce::AudioBuffer<float> mixb;
        {
            juce::AudioBuffer<float> acc;
            for (auto* n : { "drums.wav", "bass.wav", "vocals.wav", "other.wav" })
            {
                std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f.getChildFile (n)));
                juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
                r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
                if (acc.getNumSamples() == 0) { acc.setSize (2, b.getNumSamples()); acc.clear(); }
                for (int c = 0; c < 2; ++c) acc.addFrom (c, 0, b, c, 0, b.getNumSamples());
            }
            mixb = acc;
        }
        auto stemsDir = outDir.getChildFile ("stems_da_parte"); stemsDir.deleteRecursively(); stemsDir.createDirectory();
        for (auto* n : { "drums.wav", "bass.wav", "vocals.wav", "other.wav", "info.json" }) f.getChildFile (n).moveFileTo (stemsDir.getChildFile (n));
        writeWav (f.getChildFile ("mix.wav"), mixb, 44100.0);
        auto info = juce::JSON::parse (stemsDir.getChildFile ("info.json"));
        info.getDynamicObject()->setProperty ("solo_mix", true);
        f.getChildFile ("info.json").replaceWithText (juce::JSON::toString (info));
        proc->openRecord (f);
        check (waitReady (*proc, 20000) || proc->getRecord() != nullptr, "disco col solo brano intero aperto");
        check (proc->getRecord() != nullptr && proc->getRecord()->mixOnly, "si suona subito col brano intero (stem in arrivo)");
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 0.5, &on);
        check (rms (a, 0, (int) a.size()) > 0.02f, "il pad suona il brano intero");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36), 0);
        run (*proc, ph, sr, 0.1, &off);
        // arrivano gli stem
        juce::Thread::sleep (1100);
        for (auto* n : { "drums.wav", "bass.wav", "vocals.wav", "other.wav" }) stemsDir.getChildFile (n).copyFileTo (f.getChildFile (n));
        stemsDir.getChildFile ("info.json").copyFileTo (f.getChildFile ("info.json"));
        f.getChildFile ("mix.wav").deleteFile();
        const auto t0 = juce::Time::getMillisecondCounter();
        while (juce::Time::getMillisecondCounter() - t0 < 10000 && (proc->getRecord() == nullptr || proc->getRecord()->mixOnly)) waitReady (*proc, 500);
        check (proc->getRecord() != nullptr && ! proc->getRecord()->mixOnly && ! proc->getRecord()->stemEmpty[stem::drums], "gli stem arrivati entrano da soli nel disco aperto");
        proc->previousRecord();
        waitReady (*proc);
    }

    // ---- fotografie dell'interfaccia
    {
        setP (*proc, "seqOn", 1.0f); setP (*proc, "swing", 58.0f);
        proc->toggleStep (0, 0); proc->toggleStep (1, 4); proc->toggleStep (1, 12); proc->toggleStep (7, 0); proc->toggleStep (7, 6); proc->toggleStep (7, 10);
        proc->selectedPad = 5;
        proc->crate.setKept (rec->folder, true);
        ph.playing = true; ph.ppq = 0.0;
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36 + 3, (juce::uint8) 100), 0);
        run (*proc, ph, sr, 0.72, &on);
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());
        ed->setSize (DiggerPanel::W, DiggerPanel::H);
        snapshot (*ed, outDir.getChildFile ("ui_principale.png"));

        // seconda foto: 2 battute, PICK acceso, voce in mute, un altro pad scelto
        setP (*proc, "seqBars", 1.0f); setP (*proc, "muteVox", 1.0f); setP (*proc, "pitch", -3.0f); setP (*proc, "recTempo", 0.0f);
        proc->toggleStep (5, 20); proc->toggleStep (5, 28);
        proc->selectedPad = 7;
        if (auto* de = dynamic_cast<DiggerEditor*> (ed.get())) de->getPanel().pickMode = true;
        waitReady (*proc);
        snapshot (*ed, outDir.getChildFile ("ui_due_battute.png"));

        ed->setSize (800, DiggerPanel::H * 800 / DiggerPanel::W);
        snapshot (*ed, outDir.getChildFile ("ui_80.png"));
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36 + 3), 0);
        ph.playing = false; run (*proc, ph, sr, 0.2, &off);
        setP (*proc, "seqBars", 0.0f); setP (*proc, "muteVox", 0.0f); setP (*proc, "pitch", 0.0f);
    }

    // ---- NEXT / BACK e disco senza griglia
    {
        proc->nextRecord();
        check (waitReady (*proc), "NEXT RECORD carica il secondo disco");
        auto r2 = proc->getRecord();
        std::cout << "  disco 2: " << r2->title << " bpm " << r2->bpm << " (senza griglia: usa il valore del catalogo)\n";
        check (r2->folder != rec->folder && proc->canGoBack(), "il disco è cambiato e BACK è disponibile");
        juce::MidiBuffer on; on.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
        auto a = run (*proc, ph, sr, 0.5, &on);
        check (rms (a, 0, (int) a.size()) > 0.02f, "il pad FULL del secondo disco suona");
        juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 36), 0);
        run (*proc, ph, sr, 0.2, &off);
        proc->previousRecord();
        check (waitReady (*proc) && proc->getRecord()->folder == rec->folder, "BACK torna al disco di prima");

        // HOLD: il pad 6 (batteria del primo disco) resta mentre si cambia disco
        proc->setHeld (5, true);
        proc->nextRecord();
        check (waitReady (*proc), "cambio disco con un pad tenuto");
        check (proc->getRecord()->folder != rec->folder && proc->getPadRecord (5)->folder == rec->folder
               && proc->getPadRecord (0)->folder == proc->getRecord()->folder, "HOLD: il pad 6 è ancora del primo disco, gli altri del nuovo");
        juce::MidiBuffer on2; on2.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, (juce::uint8) 100), 0);
        auto h = run (*proc, ph, sr, 2.2, &on2);
        auto os = onsets (h, sr);
        bool ok = os.size() >= 4;
        for (size_t i = 1; i < os.size(); ++i) ok = ok && std::abs ((os[i] - os[i - 1]) - 60.0 / 124.0) < 0.004;
        check (ok, "HOLD: il pad tenuto suona ancora a tempo");
        juce::MidiBuffer off2; off2.addEvent (juce::MidiMessage::noteOff (1, 36 + 5), 0);
        run (*proc, ph, sr, 0.2, &off2);
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());
            ed->setSize (DiggerPanel::W, DiggerPanel::H);
            proc->selectedPad = 5;
            proc->setSlices (2, 8);
            proc->setSlices (5, DiggerProcessor::kAutoSlices);
            proc->selSlice[5].store (2);
            proc->keysPad.store (5);
            proc->setStepSlice (5, 0, 0);
            proc->setStepSlice (5, 4, 2);
            proc->nudgePad (0, 0.012);
            waitReady (*proc);
            snapshot (*ed, outDir.getChildFile ("ui_hold.png"));
            proc->padSolo[1].store (true); proc->padMute[3].store (true);
            proc->setPadFx (5, DiggerProcessor::fxCut, -0.4f); proc->setPadFx (5, DiggerProcessor::fxMod, 0.6f);
            proc->setPadFx (5, DiggerProcessor::fxModType, 1.0f); proc->setPadFx (5, DiggerProcessor::fxDelay, 0.35f);
            proc->setPadFx (5, DiggerProcessor::fxRepeat, 1.0f);
            if (auto* de = dynamic_cast<DiggerEditor*> (ed.get())) de->getPanel().fxOpen = true;
            proc->setPadFx (5, DiggerProcessor::fxComp, 0.4f); proc->setPadFx (5, DiggerProcessor::fxLfoDepth, 0.7f);
            proc->setPadFx (5, DiggerProcessor::fxLfoMod, 1.0f); proc->setPadFx (5, DiggerProcessor::fxLfoRate, 4.0f);
            snapshot (*ed, outDir.getChildFile ("ui_fx.png"));
            if (auto* de = dynamic_cast<DiggerEditor*> (ed.get())) { de->getPanel().fxOpen = false; de->getPanel().zoomOpen = true; }
            snapshot (*ed, outDir.getChildFile ("ui_zoom.png"));
            if (auto* de = dynamic_cast<DiggerEditor*> (ed.get())) de->getPanel().zoomOpen = false;
            for (int k = 0; k < DiggerProcessor::fxCount; ++k) proc->setPadFx (5, k, DiggerProcessor::fxDefault (k));
            proc->padSolo[1].store (false); proc->padMute[3].store (false);
            proc->setPadFx (5, DiggerProcessor::fxRepeat, 0.0f);
        }
    }

    // ---- salvataggio col progetto di Live
    {
        juce::MemoryBlock mb; proc->getStateInformation (mb);
        auto p2 = std::make_unique<DiggerProcessor>();
        FakePlayHead ph2; p2->setPlayHead (&ph2);
        p2->setPlayConfigDetails (0, 2, sr, block); p2->prepareToPlay (sr, block);
        p2->setStateInformation (mb.getData(), (int) mb.getSize());
        const bool loaded = waitReady (*p2);
        check (loaded && p2->getRecord()->folder == proc->getRecord()->folder, "riaprendo il progetto torna lo stesso disco");
        check (p2->isHeld (5) && p2->getPadRecord (5) != nullptr && p2->getPadRecord (5)->folder == rec->folder, "e il pad tenuto torna col suo disco");
        check (p2->getSlices (2) == 8 && std::abs (p2->getPadDefs()[0].nudge - proc->getPadDefs()[0].nudge) < 0.0001 && p2->keysPad.load() == 5 && p2->getStepSlice (5, 4) == 2, "e tornano fette e spostamenti");
        check (p2->getStep (5, 7) && p2->getStep (7, 10) && p2->getStep (5, 28), "e tornano i passi del sequencer");
    }

    // ---- velocità: quanto costa preparare gli 8 pad
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        RenderSettings rs; rs.targetBpm = 126.0; rs.outRate = sr;
        std::array<std::shared_ptr<const Record>, kNumPads> recs; recs.fill (rec);
        auto set = renderAllPads (recs, rec, proc->getPadDefs(), rs);
        std::cout << "  preparare gli 8 pad a un nuovo tempo: " << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - t0) << " ms\n";
    }

    proc.reset();
    std::cout << (failures == 0 ? "\nTUTTE LE PROVE SUPERATE\n" : "\nPROVE FALLITE: " + juce::String (failures) + "\n");
    return failures == 0 ? 0 : 1;
}
