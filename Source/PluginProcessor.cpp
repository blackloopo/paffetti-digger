#include "PluginProcessor.h"
#include "PluginEditor.h"

static const char* kMuteIds[stem::count] = { "muteVox", "muteDrums", "muteBass", "muteMusic" };
static const char* kSoloIds[stem::count] = { "soloVox", "soloDrums", "soloBass", "soloMusic" };

juce::AudioProcessorValueTreeState::ParameterLayout DiggerProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto id = [] (const char* s) { return juce::ParameterID { s, 1 }; };
    l.add (std::make_unique<juce::AudioParameterInt> (id ("pitch"), "Pitch", -12, 12, 0));
    l.add (std::make_unique<juce::AudioParameterBool> (id ("tape"), "Tape", false));
    l.add (std::make_unique<juce::AudioParameterBool> (id ("gate"), "Gate", true));
    l.add (std::make_unique<juce::AudioParameterChoice> (id ("mode"), "Mode", juce::StringArray { "LOOP", "TRIG" }, 0));
    l.add (std::make_unique<juce::AudioParameterBool> (id ("lock"), "Lock mutes", false));
    l.add (std::make_unique<juce::AudioParameterFloat> (id ("tone"), "Tone", 0.0f, 1.0f, 0.5f));
    l.add (std::make_unique<juce::AudioParameterBool> (id ("recTempo"), "Record tempo", false));
    l.add (std::make_unique<juce::AudioParameterBool> (id ("seqOn"), "Sequencer", false));
    l.add (std::make_unique<juce::AudioParameterFloat> (id ("swing"), "Swing", juce::NormalisableRange<float> (50.0f, 75.0f, 1.0f), 50.0f));
    l.add (std::make_unique<juce::AudioParameterFloat> (id ("trim"), "Tempo trim", juce::NormalisableRange<float> (-8.0f, 8.0f, 1.0f), 0.0f));
    l.add (std::make_unique<juce::AudioParameterChoice> (id ("seqBars"), "Sequencer length", juce::StringArray { "1 BAR", "2 BARS" }, 0));
    for (int s = 0; s < stem::count; ++s)
    {
        l.add (std::make_unique<juce::AudioParameterBool> (id (kMuteIds[s]), juce::String ("Mute ") + stem::label (s), false));
        l.add (std::make_unique<juce::AudioParameterBool> (id (kSoloIds[s]), juce::String ("Solo ") + stem::label (s), false));
    }
    return l;
}

DiggerProcessor::DiggerProcessor()
    : juce::AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("Paffetti Digger render"),
      apvts (*this, nullptr, "params", createLayout())
{
    pPitch = apvts.getRawParameterValue ("pitch");       pTape = apvts.getRawParameterValue ("tape");
    pGate = apvts.getRawParameterValue ("gate");         pMode = apvts.getRawParameterValue ("mode");
    pLock = apvts.getRawParameterValue ("lock");         pTone = apvts.getRawParameterValue ("tone");
    pRecTempo = apvts.getRawParameterValue ("recTempo"); pSeqOn = apvts.getRawParameterValue ("seqOn");
    pSwing = apvts.getRawParameterValue ("swing");       pTrim = apvts.getRawParameterValue ("trim");
    pSeqBars = apvts.getRawParameterValue ("seqBars");
    for (int s = 0; s < stem::count; ++s)
    {
        pMute[s] = apvts.getRawParameterValue (kMuteIds[s]);
        pSolo[s] = apvts.getRawParameterValue (kSoloIds[s]);
    }
    for (auto* p : { "pitch", "tape", "recTempo", "trim" }) apvts.addParameterListener (p, this);
    for (auto& p : padPos) p.store (-1.0f);
    for (auto& p : patterns) p.store (0);
    startThread (juce::Thread::Priority::normal);
}

DiggerProcessor::~DiggerProcessor()
{
    for (auto* p : { "pitch", "tape", "recTempo", "trim" }) apvts.removeParameterListener (p, this);
    signalThreadShouldExit();
    notify();
    stopThread (8000);
}

bool DiggerProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void DiggerProcessor::prepareToPlay (double sampleRate, int)
{
    if (std::abs (sr.load() - sampleRate) > 0.5) { sr.store (sampleRate); markDirty(); }
    for (auto& v : voices) v.active = false;
    toneState[0] = toneState[1] = 0.0f;
}

void DiggerProcessor::parameterChanged (const juce::String&, float)   { markDirty(); }
void DiggerProcessor::markDirty()                                     { dirty.store (true); notify(); }

double DiggerProcessor::effectiveTempo() const
{
    if (pRecTempo->load() > 0.5f) if (auto r = getRecord()) return r->bpm;
    return hostBpm.load() + (double) pTrim->load();
}

RenderSettings DiggerProcessor::currentSettings() const
{
    RenderSettings rs;
    rs.targetBpm = juce::jlimit (40.0, 260.0, hostBpm.load() + (double) pTrim->load());
    rs.lockTempo = pRecTempo->load() < 0.5f;
    rs.tape = pTape->load() > 0.5f;
    rs.semitones = (int) std::lround (pPitch->load());
    rs.outRate = sr.load();
    return rs;
}

// ================================================================ dischi
std::shared_ptr<const Record> DiggerProcessor::getRecord() const   { const juce::ScopedLock sl (stateLock); return record; }
juce::String DiggerProcessor::getStatus() const
{
    const juce::ScopedLock sl (stateLock);
    if (statusUntilMs > 0.0 && juce::Time::getMillisecondCounterHiRes() > statusUntilMs) return {};
    return status;
}

void DiggerProcessor::setStatus (const juce::String& t, int forMs)
{
    { const juce::ScopedLock sl (stateLock); status = t; statusUntilMs = forMs > 0 ? juce::Time::getMillisecondCounterHiRes() + forMs : 0.0; }
    recVersion.fetch_add (1);
}
bool DiggerProcessor::canGoBack() const                            { const juce::ScopedLock sl (stateLock); return ! history.isEmpty(); }

std::array<PadDef, kNumPads> DiggerProcessor::getPadDefs() const   { const juce::ScopedLock sl (stateLock); return padDefs; }

void DiggerProcessor::loadRecord (const juce::File& folder, bool keepPadDefs)
{
    { const juce::ScopedLock sl (stateLock); pendingFolder = folder; pendingKeepDefs = keepPadDefs; }
    setStatus ("LOADING...");
    notify();
}

static void resetStemSwitches (juce::AudioProcessorValueTreeState& apvts)
{
    for (int s = 0; s < stem::count; ++s)
        for (auto* idp : { kMuteIds[s], kSoloIds[s] })
            if (auto* p = apvts.getParameter (idp)) p->setValueNotifyingHost (0.0f);
}

void DiggerProcessor::openRecord (const juce::File& f)
{
    juce::File current;
    if (auto r = getRecord()) current = r->folder;
    if (current != juce::File() && current != f)
    {
        const juce::ScopedLock sl (stateLock);
        history.add (current);
        if (history.size() > 64) history.remove (0);
    }
    if (pLock->load() < 0.5f) resetStemSwitches (apvts);
    loadRecord (f);
}

void DiggerProcessor::nextRecord()
{
    juce::File current;
    if (auto r = getRecord()) current = r->folder;
    auto f = crate.takeNext();
    bool replay = false;
    if (f == juce::File()) { f = crate.randomAny (current); replay = true; }
    if (f == juce::File())
    {
        setStatus (crate.engineLooksValid() ? "DIGGING THE FIRST RECORDS: A FEW MINUTES" : "NO ENGINE FOLDER: OPEN THE SETTINGS", 6000);
        return;
    }
    openRecord (f);
    replayNote.store (replay);
}

void DiggerProcessor::randomRecord()
{
    juce::File current;
    if (auto r = getRecord()) current = r->folder;
    auto f = crate.randomAny (current);
    if (f == juce::File()) { nextRecord(); return; }
    openRecord (f);
}

void DiggerProcessor::previousRecord()
{
    juce::File f;
    { const juce::ScopedLock sl (stateLock); if (history.isEmpty()) return; f = history.getLast(); history.removeLast(); }
    if (f.isDirectory()) loadRecord (f);
}

void DiggerProcessor::setPadDef (int pad, PadDef d)
{
    if (pad < 0 || pad >= kNumPads) return;
    {
        const juce::ScopedLock sl (stateLock);
        if (record != nullptr)
        {
            const int last = juce::jmax (1, record->numBeats() - 1);
            d.startBeat = juce::jlimit (0, juce::jmax (0, last - 1), d.startBeat);
            d.numBeats = juce::jlimit (1, juce::jmax (1, last - d.startBeat), d.numBeats);
        }
        padDefs[(size_t) pad] = d;
    }
    recVersion.fetch_add (1);
    markDirty();
}

void DiggerProcessor::scalePadLength (int pad, bool doubleIt)
{
    auto d = getPadDefs()[(size_t) pad];
    d.numBeats = doubleIt ? juce::jmin (32, d.numBeats * 2) : juce::jmax (1, d.numBeats / 2);
    setPadDef (pad, d);
}

void DiggerProcessor::pushFilters()
{
    DigFilters f;
    f.useBpm = filterBpm.load();
    f.bpm = hostBpm.load() + (double) pTrim->load();
    f.bpmRange = 6.0;
    if (filterKey.load() == 1) if (auto r = getRecord()) f.camelot = transposeCamelot (r->camelot, (int) std::lround (pPitch->load()));
    if (const int fs = filterSource.load(); fs > 0) f.source = sourceNames[fs];
    if (const int fe = filterEra.load(); fe > 0) f.era = eraNames[fe];
    crate.setFilters (f);
}

// ================================================================ thread di caricamento e render
void DiggerProcessor::run()
{
    while (! threadShouldExit())
    {
        wait (250);
        if (threadShouldExit()) break;

        // il vecchio audio dei pad si butta qui, mai nel thread audio
        { PadSet::Ptr drop; { const juce::SpinLock::ScopedLockType l (setLock); drop = trash; trash = nullptr; } }
        pushFilters();

        juce::File toLoad; bool keepDefs = false;
        { const juce::ScopedLock sl (stateLock); toLoad = pendingFolder; pendingFolder = juce::File(); keepDefs = pendingKeepDefs; }
        if (toLoad != juce::File())
        {
            juce::String err;
            auto r = Record::load (toLoad, err);
            {
                const juce::ScopedLock sl (stateLock);
                if (r != nullptr) { record = r; if (! keepDefs) padDefs = r->pads; }
            }
            if (r == nullptr) setStatus (err);
            else if (replayNote.exchange (false)) setStatus ("NO NEW RECORD READY YET: THIS ONE YOU ALREADY HEARD", 5000);
            else setStatus ({});
            if (r != nullptr) { crate.markSeen (toLoad); dirty.store (true); }
        }

        if (! dirty.exchange (false)) continue;
        wait (120);                                   // piccola attesa: se stanno arrivando altri cambi, si fa un render solo
        if (dirty.load() || threadShouldExit()) continue;

        std::shared_ptr<const Record> rec; std::array<PadDef, kNumPads> defs;
        { const juce::ScopedLock sl (stateLock); rec = record; defs = padDefs; }
        if (rec == nullptr) continue;
        rendering.store (true);
        auto set = renderAllPads (rec, defs, currentSettings(), &dirty);
        rendering.store (false);
        if (set != nullptr)
        {
            PadSet::Ptr old;
            { const juce::SpinLock::ScopedLockType l (setLock); old = incoming; incoming = set; }
        }
        recVersion.fetch_add (1);
    }
}

// ================================================================ audio
void DiggerProcessor::padOnFromUI (int pad)
{
    const auto s = uiFifo.write (1);
    if (s.blockSize1 > 0) uiEvents[(size_t) s.startIndex1] = { true, pad };
}

void DiggerProcessor::padOffFromUI (int pad)
{
    const auto s = uiFifo.write (1);
    if (s.blockSize1 > 0) uiEvents[(size_t) s.startIndex1] = { false, pad };
}

bool DiggerProcessor::padIsLatched (int pad) const
{
    for (auto& v : voices) if (v.active && ! v.releasing && v.pad == pad && v.loop && ! v.held) return true;
    return false;
}

void DiggerProcessor::releasePad (int pad)
{
    for (auto& v : voices) if (v.active && v.pad == pad) v.releasing = true;
}

void DiggerProcessor::startVoice (int pad, bool loop, bool held)
{
    releasePad (pad);
    Voice* slot = nullptr;
    for (auto& v : voices) if (! v.active) { slot = &v; break; }
    if (slot == nullptr) { slot = &voices[0]; for (auto& v : voices) if (v.age < slot->age) slot = &v; }
    *slot = Voice {};
    slot->active = true; slot->pad = pad; slot->loop = loop; slot->held = held; slot->age = ++voiceClock;
}

void DiggerProcessor::renderSegment (juce::AudioBuffer<float>& buffer, int start, int num)
{
    if (num <= 0 || live == nullptr) return;
    const float rate = (float) sr.load();
    const float attack = 1.0f / (0.002f * rate), release = 1.0f / (0.008f * rate), gainSlew = 1.0f / (0.01f * rate);

    bool anySolo = false;
    for (int s = 0; s < stem::count; ++s) anySolo = anySolo || pSolo[s]->load() > 0.5f;
    float target[stem::count];
    for (int s = 0; s < stem::count; ++s)
        target[s] = anySolo ? (pSolo[s]->load() > 0.5f ? 1.0f : 0.0f) : (pMute[s]->load() > 0.5f ? 0.0f : 1.0f);

    auto* outL = buffer.getWritePointer (0, start);
    auto* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, start) : nullptr;

    for (int i = 0; i < num; ++i)
    {
        for (int s = 0; s < stem::count; ++s)
            stemGain[s] += juce::jlimit (-gainSlew, gainSlew, target[s] - stemGain[s]);

        float l = 0.0f, r = 0.0f;
        for (auto& v : voices)
        {
            if (! v.active) continue;
            const auto& pa = live->pad[v.pad];
            if (pa.length <= 0) { v.active = false; continue; }
            int idx = (int) v.pos;
            if (idx >= pa.length)
            {
                if (v.loop && ! v.releasing) { v.pos = 0.0; idx = 0; }
                else { v.active = false; continue; }
            }
            if (v.releasing) { v.env -= release; if (v.env <= 0.0f) { v.active = false; continue; } }
            else if (v.env < 1.0f) v.env = juce::jmin (1.0f, v.env + attack);

            float sl = 0.0f, sr2 = 0.0f;
            for (int k = 0; k < pa.numLayers; ++k)
            {
                const float g = stemGain[pa.layerStem[k]];
                sl += g * pa.layers[k].getSample (0, idx);
                sr2 += g * pa.layers[k].getSample (1, idx);
            }
            l += sl * v.env; r += sr2 * v.env;
            v.pos += 1.0;
        }
        outL[i] += l;
        if (outR != nullptr) outR[i] += r;
    }
}

void DiggerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();

    // ---- tempo e posizione di Live
    double bpm = hostBpm.load(), ppq = 0.0; bool playing = false, hasPpq = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = *b;
            playing = pos->getIsPlaying();
            if (auto q = pos->getPpqPosition()) { ppq = *q; hasPpq = true; }
        }
    if (std::abs (bpm - hostBpm.load()) > 0.005) { hostBpm.store (bpm); dirty.store (true); }   // niente notify() qui: siamo nel thread audio
    const bool wasPlaying = hostPlaying.exchange (playing);

    // ---- nuovo audio dei pad, se il thread di render ne ha consegnato
    {
        const juce::SpinLock::ScopedTryLockType l (setLock);
        if (l.isLocked() && incoming != nullptr && trash == nullptr)
        {
            for (auto& v : voices)
                if (v.active && live != nullptr)
                {
                    const int oldLen = live->pad[v.pad].length, newLen = incoming->pad[v.pad].length;
                    if (oldLen > 0 && newLen > 0) v.pos = v.pos * newLen / oldLen;
                    else v.active = false;
                }
            trash = live; live = incoming; incoming = nullptr;
        }
    }

    // ---- eventi del blocco: MIDI, click dall'interfaccia, passi del sequencer
    struct Ev { int offset, type, pad; };       // type: 0 off, 1 on, 2 passo del sequencer, 3 tutto spento
    Ev evs[160]; int ne = 0;
    auto push = [&] (int off, int type, int pad) { if (ne < 160) evs[ne++] = { juce::jlimit (0, juce::jmax (0, n - 1), off), type, pad }; };

    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        const int pad = m.getNoteNumber() - kFirstNote;
        if (m.isNoteOn() && pad >= 0 && pad < kNumPads) push (meta.samplePosition, 1, pad);
        else if (m.isNoteOff() && pad >= 0 && pad < kNumPads) push (meta.samplePosition, 0, pad);
        else if (m.isAllNotesOff() || m.isAllSoundOff()) push (meta.samplePosition, 3, 0);
    }
    midi.clear();
    {
        const auto s = uiFifo.read (uiFifo.getNumReady());
        for (int i = 0; i < s.blockSize1; ++i) push (0, uiEvents[(size_t) (s.startIndex1 + i)].on ? 1 : 0, uiEvents[(size_t) (s.startIndex1 + i)].pad);
        for (int i = 0; i < s.blockSize2; ++i) push (0, uiEvents[(size_t) (s.startIndex2 + i)].on ? 1 : 0, uiEvents[(size_t) (s.startIndex2 + i)].pad);
    }

    const bool seqOn = pSeqOn->load() > 0.5f;
    if (playing && hasPpq && bpm > 1.0)
    {
        const double ppqPerSample = bpm / (60.0 * sr.load());
        const double ppqEnd = ppq + n * ppqPerSample;
        const double swing = (2.0 * juce::jlimit (0.5, 0.75, (double) pSwing->load() / 100.0) - 1.0) * 0.25;
        auto stepTime = [swing] (juce::int64 k) { return (double) k * 0.25 + ((k & 1) ? swing : 0.0); };
        const int steps = numSteps();

        // partenza, salto o loop di Live: si riparte dal primo passo che deve ancora arrivare
        if (! wasPlaying || std::abs (ppq - expectedPpq) > 0.02)
        {
            auto k = (juce::int64) std::floor (ppq / 0.25) - 2;
            while (stepTime (k + 1) < ppq - 1.0e-6) ++k;
            lastStepK = k;
        }
        expectedPpq = ppqEnd;

        for (auto k = lastStepK + 1; stepTime (k) < ppqEnd; ++k)
        {
            lastStepK = k;
            const int step = (int) (((k % steps) + steps) % steps);
            seqStepNow.store (step);
            if (! seqOn) continue;
            const int off = (int) ((stepTime (k) - ppq) / ppqPerSample);
            for (int p = 0; p < kNumPads; ++p)
                if (patterns[(size_t) p].load() & (1u << step)) push (off, 2, p);
        }
    }
    else { seqStepNow.store (-1); expectedPpq = -1.0e9; }

    if (wasPlaying && ! playing)        // Live si ferma: i colpi lanciati dal sequencer si spengono
        for (auto& v : voices) if (v.active && ! v.held && ! v.loop) v.releasing = true;

    std::sort (evs, evs + ne, [] (const Ev& a, const Ev& b) { return a.offset < b.offset; });

    const bool loopMode = pMode->load() < 0.5f, gate = pGate->load() > 0.5f;
    int cursor = 0;
    for (int e = 0; e < ne; ++e)
    {
        renderSegment (buffer, cursor, evs[e].offset - cursor);
        cursor = evs[e].offset;
        const int pad = evs[e].pad;
        switch (evs[e].type)
        {
            case 1:
                if (loopMode && ! gate) { if (padIsLatched (pad)) releasePad (pad); else startVoice (pad, true, false); }
                else startVoice (pad, loopMode, true);
                break;
            case 0:
                if (gate) for (auto& v : voices) if (v.active && v.pad == pad && v.held) v.releasing = true;
                break;
            case 2: startVoice (pad, false, false); break;
            default: for (auto& v : voices) v.releasing = true; break;
        }
    }
    renderSegment (buffer, cursor, n - cursor);

    // ---- tono (dark / bright) e livello d'uscita
    {
        const float t = pTone->load();
        const float hi = t < 0.5f ? juce::jmap (t * 2.0f, 0.08f, 1.0f) : juce::jmap ((t - 0.5f) * 2.0f, 1.0f, 2.2f);
        const float lo = t < 0.5f ? 1.0f : juce::jmap ((t - 0.5f) * 2.0f, 1.0f, 0.75f);
        const float a = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 700.0f / (float) sr.load());
        for (int c = 0; c < juce::jmin (2, buffer.getNumChannels()); ++c)
        {
            auto* d = buffer.getWritePointer (c);
            float z = toneState[c];
            for (int i = 0; i < n; ++i) { z += a * (d[i] - z); d[i] = 0.8f * (z * lo + (d[i] - z) * hi); }
            toneState[c] = z;
        }
    }

    // ---- per l'interfaccia: a che punto è ogni pad
    float posNow[kNumPads]; for (auto& p : posNow) p = -1.0f;
    if (live != nullptr)
        for (auto& v : voices)
            if (v.active && ! v.releasing && live->pad[v.pad].length > 0)
                posNow[v.pad] = (float) (v.pos / live->pad[v.pad].length);
    for (int p = 0; p < kNumPads; ++p) padPos[(size_t) p].store (posNow[p]);
}

// ================================================================ sequencer
int DiggerProcessor::numSteps() const                     { return pSeqBars->load() > 0.5f ? 32 : 16; }
bool DiggerProcessor::getStep (int pad, int step) const   { return (patterns[(size_t) pad].load() >> step) & 1u; }
void DiggerProcessor::toggleStep (int pad, int step)      { patterns[(size_t) pad].store (patterns[(size_t) pad].load() ^ (1u << step)); }
void DiggerProcessor::clearPattern (int pad)              { patterns[(size_t) pad].store (0); }

bool DiggerProcessor::padHasSteps (int pad) const
{
    const juce::uint32 mask = numSteps() == 32 ? 0xffffffffu : 0xffffu;
    return (patterns[(size_t) pad].load() & mask) != 0;
}

// ================================================================ file da trascinare
static juce::File dragFolder()
{
    auto d = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Paffetti Digger");
    d.createDirectory();
    return d;
}

static juce::String safeName (juce::String s)
{
    return s.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_").trim().substring (0, 60);
}

juce::File DiggerProcessor::writePadWav (int pad)
{
    auto rec = getRecord();
    if (rec == nullptr) return {};
    PadAudio pa;
    const auto def = getPadDefs()[(size_t) pad];
    const auto rs = currentSettings();
    renderPad (*rec, def, rs, pa);
    if (pa.length <= 0) return {};

    bool anySolo = false;
    for (int s = 0; s < stem::count; ++s) anySolo = anySolo || pSolo[s]->load() > 0.5f;
    juce::AudioBuffer<float> mix (2, pa.length);
    mix.clear();
    for (int k = 0; k < pa.numLayers; ++k)
    {
        const int s = pa.layerStem[k];
        const bool on = pa.numLayers == 1 ? true : (anySolo ? pSolo[s]->load() > 0.5f : pMute[s]->load() < 0.5f);
        if (on) for (int c = 0; c < 2; ++c) mix.addFrom (c, 0, pa.layers[k], c, 0, pa.length);
    }
    const double bpm = rs.lockTempo ? rs.targetBpm : rec->bpm;
    auto f = dragFolder().getChildFile (safeName (rec->title) + " - pad " + juce::String (pad + 1) + " " + stem::label (def.stem)
                                        + " " + juce::String (bpm, 1) + "bpm.wav");
    f.deleteFile();
    juce::WavAudioFormat wav;
    if (auto os = f.createOutputStream())
        if (auto* w = wav.createWriterFor (os.release(), rs.outRate, 2, 24, {}, 0))
        {
            std::unique_ptr<juce::AudioFormatWriter> writer (w);
            writer->writeFromAudioSampleBuffer (mix, 0, pa.length);
        }
    return f.existsAsFile() ? f : juce::File();
}

static juce::File writeMidi (const juce::File& f, const juce::MidiMessageSequence& seqIn, int lengthTicks)
{
    juce::MidiMessageSequence seq (seqIn);
    seq.addEvent (juce::MidiMessage::endOfTrack(), lengthTicks);
    seq.updateMatchedPairs();
    juce::MidiFile mf;
    mf.setTicksPerQuarterNote (960);
    mf.addTrack (seq);
    f.deleteFile();
    if (auto os = f.createOutputStream()) mf.writeTo (*os);
    return f.existsAsFile() ? f : juce::File();
}

juce::File DiggerProcessor::writePadMidi (int pad)
{
    auto rec = getRecord();
    if (rec == nullptr) return {};
    const auto def = getPadDefs()[(size_t) pad];
    const int len = def.numBeats * 960;
    juce::MidiMessageSequence seq;
    seq.addEvent (juce::MidiMessage::noteOn (1, kFirstNote + pad, (juce::uint8) 100), 0);
    seq.addEvent (juce::MidiMessage::noteOff (1, kFirstNote + pad), len - 10);
    return writeMidi (dragFolder().getChildFile (safeName (rec->title) + " - pad " + juce::String (pad + 1) + ".mid"), seq, len);
}

juce::File DiggerProcessor::writePatternMidi()
{
    auto rec = getRecord();
    const double swing = (2.0 * juce::jlimit (0.5, 0.75, (double) pSwing->load() / 100.0) - 1.0) * 0.25;
    auto tickOf = [swing] (int step) { return (int) std::lround ((step * 0.25 + ((step & 1) ? swing : 0.0)) * 960.0); };
    const auto defs = getPadDefs();
    const int steps = numSteps(), total = steps / 4 * 960;
    juce::MidiMessageSequence seq;
    bool any = false;
    for (int p = 0; p < kNumPads; ++p)
        for (int s = 0; s < steps; ++s)
            if (getStep (p, s))
            {
                int next = steps;
                for (int k = s + 1; k < steps; ++k) if (getStep (p, k)) { next = k; break; }
                const int on = tickOf (s);
                const int off = juce::jmin (next == steps ? total : tickOf (next), on + defs[(size_t) p].numBeats * 960) - 10;
                seq.addEvent (juce::MidiMessage::noteOn (1, kFirstNote + p, (juce::uint8) 100), on);
                seq.addEvent (juce::MidiMessage::noteOff (1, kFirstNote + p), juce::jmax (on + 30, off));
                any = true;
            }
    if (! any) return {};
    auto name = rec != nullptr ? safeName (rec->title) : juce::String ("Paffetti Digger");
    return writeMidi (dragFolder().getChildFile (name + " - sequence.mid"), seq, total);
}

// ================================================================ stato salvato col progetto
void DiggerProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree st ("PaffettiDigger");
    st.appendChild (apvts.copyState(), nullptr);
    {
        const juce::ScopedLock sl (stateLock);
        st.setProperty ("record", record != nullptr ? record->folder.getFullPathName() : juce::String(), nullptr);
        juce::StringArray d;
        for (auto& p : padDefs) d.add (juce::String (p.stem) + ":" + juce::String (p.startBeat) + ":" + juce::String (p.numBeats));
        st.setProperty ("pads", d.joinIntoString (","), nullptr);
    }
    juce::StringArray pt;
    for (auto& p : patterns) pt.add (juce::String ((juce::int64) p.load()));
    st.setProperty ("patterns", pt.joinIntoString (","), nullptr);
    st.setProperty ("selected", selectedPad, nullptr);
    st.setProperty ("uiScale", uiScale, nullptr);
    st.setProperty ("fBpm", filterBpm.load(), nullptr);  st.setProperty ("fKey", filterKey.load(), nullptr);
    st.setProperty ("fSource", filterSource.load(), nullptr);  st.setProperty ("fEra", filterEra.load(), nullptr);
    if (auto xml = st.createXml()) copyXmlToBinary (*xml, dest);
}

void DiggerProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr) return;
    auto st = juce::ValueTree::fromXml (*xml);
    if (! st.hasType ("PaffettiDigger")) return;
    auto params = st.getChildWithName (apvts.state.getType());
    if (params.isValid()) apvts.replaceState (params.createCopy());

    auto pt = juce::StringArray::fromTokens (st.getProperty ("patterns").toString(), ",", "");
    for (int i = 0; i < kNumPads && i < pt.size(); ++i) patterns[(size_t) i].store ((juce::uint32) pt[i].getLargeIntValue());
    selectedPad = juce::jlimit (0, kNumPads - 1, (int) st.getProperty ("selected", 0));
    uiScale = juce::jlimit (0.5f, 1.5f, (float) st.getProperty ("uiScale", 0.8f));
    filterBpm.store ((bool) st.getProperty ("fBpm", true));  filterKey.store ((int) st.getProperty ("fKey", 0));
    filterSource.store (juce::jlimit (0, sourceNames.size() - 1, (int) st.getProperty ("fSource", 0)));
    filterEra.store (juce::jlimit (0, eraNames.size() - 1, (int) st.getProperty ("fEra", 0)));

    juce::File folder (st.getProperty ("record").toString());
    auto d = juce::StringArray::fromTokens (st.getProperty ("pads").toString(), ",", "");
    bool keep = false;
    if (d.size() == kNumPads)
    {
        const juce::ScopedLock sl (stateLock);
        for (int i = 0; i < kNumPads; ++i)
        {
            auto t = juce::StringArray::fromTokens (d[i], ":", "");
            if (t.size() == 3) padDefs[(size_t) i] = { t[0].getIntValue(), t[1].getIntValue(), juce::jmax (1, t[2].getIntValue()) };
        }
        keep = true;
    }
    if (folder.isDirectory()) loadRecord (folder, keep);
}

juce::AudioProcessorEditor* DiggerProcessor::createEditor()   { return new DiggerEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()      { return new DiggerProcessor(); }
