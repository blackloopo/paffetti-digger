#include "PadRender.h"
#include "signalsmith-stretch.h"

// interpolazione Catmull-Rom: ricampiona src (n campioni) leggendo ogni "step" campioni
static void resampleChannel (const float* src, int n, double step, float* dst, int m)
{
    for (int i = 0; i < m; ++i)
    {
        const double pos = i * step;
        const int i1 = (int) pos;
        const float t = (float) (pos - i1);
        auto at = [src, n] (int k) { return src[juce::jlimit (0, n - 1, k)]; };
        const float p0 = at (i1 - 1), p1 = at (i1), p2 = at (i1 + 1), p3 = at (i1 + 2);
        dst[i] = p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
    }
}

static void edgeFades (juce::AudioBuffer<float>& b)
{
    const int n = b.getNumSamples(), f = juce::jmin (96, n / 4);
    if (f <= 0) return;
    b.applyGainRamp (0, f, 0.0f, 1.0f);
    b.applyGainRamp (n - f, f, 1.0f, 0.0f);
}

// un pezzo di uno stem [s0, s1) portato a tempo e intonato; uscita al sample rate dell'host
static void renderLayer (const juce::AudioBuffer<float>& src, double srcRate, int s0, int s1,
                         double tempoRatio, const RenderSettings& rs, juce::AudioBuffer<float>& out)
{
    const int total = src.getNumSamples();
    s0 = juce::jlimit (0, total, s0); s1 = juce::jlimit (s0, total, s1);
    const int n = s1 - s0;
    if (n < 256) { out.setSize (2, 0); return; }
    const double rateFix = srcRate / rs.outRate;          // da sample rate del file a quello dell'host

    const bool needStretch = ! rs.tape && (std::abs (tempoRatio - 1.0) > 0.0005 || rs.semitones != 0);
    if (! needStretch)
    {
        // nastro (o nessuna modifica): solo ricampionamento
        const double speed = rs.tape ? tempoRatio * std::pow (2.0, rs.semitones / 12.0) : 1.0;
        const double step = speed * rateFix;
        const int m = juce::jmax (1, (int) std::llround (n / step));
        out.setSize (2, m);
        for (int c = 0; c < 2; ++c) resampleChannel (src.getReadPointer (c, s0), n, step, out.getWritePointer (c), m);
        edgeFades (out);
        return;
    }

    // time-stretch: si dà al motore anche un po' di audio prima e dopo, così i bordi del loop restano puliti
    const int ctx = (int) (srcRate * 0.2);
    const int pre = juce::jmin (ctx, s0), post = juce::jmin (ctx, total - s1);
    const int inN = pre + n + post;
    const int outN = (int) std::llround (inN / tempoRatio);
    const int cutA = (int) std::llround (pre / tempoRatio);
    const int cutN = juce::jmax (1, (int) std::llround (n / tempoRatio));

    std::vector<std::vector<float>> in (2, std::vector<float> ((size_t) inN)), st (2, std::vector<float> ((size_t) outN + 16, 0.0f));
    for (int c = 0; c < 2; ++c) std::copy_n (src.getReadPointer (c, s0 - pre), inN, in[(size_t) c].begin());

    signalsmith::stretch::SignalsmithStretch<float> stretch (1234);
    stretch.presetDefault (2, (float) srcRate);
    stretch.setTransposeSemitones ((float) rs.semitones);
    const bool ok = stretch.exact (in, inN, st, outN);

    juce::AudioBuffer<float> cut (2, cutN);
    if (ok)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < cutN; ++i) cut.setSample (c, i, st[(size_t) c][(size_t) juce::jmin (outN - 1, cutA + i)]);
    }
    else
    {
        // loop troppo corto per lo stretch: si ripiega sul ricampionamento
        for (int c = 0; c < 2; ++c) resampleChannel (src.getReadPointer (c, s0), n, tempoRatio, cut.getWritePointer (c), cutN);
    }

    if (std::abs (rateFix - 1.0) < 1.0e-6) out = cut;
    else
    {
        const int m = juce::jmax (1, (int) std::llround (cutN / rateFix));
        out.setSize (2, m);
        for (int c = 0; c < 2; ++c) resampleChannel (cut.getReadPointer (c), cutN, rateFix, out.getWritePointer (c), m);
    }
    edgeFades (out);
}

void renderPad (const Record& rec, const PadDef& def, const RenderSettings& rs, PadAudio& out)
{
    const int len = rec.beatSample (def.startBeat + def.numBeats) - rec.beatSample (def.startBeat);
    const int s0 = juce::jlimit (0, juce::jmax (0, rec.numSamples - len), rec.beatSample (def.startBeat) + (int) std::lround (def.nudge * rec.sampleRate));
    const int s1 = s0 + len;
    const double tempoRatio = rs.lockTempo ? rs.targetBpm / juce::jmax (1.0, rec.bpm) : 1.0;
    out.beats = def.numBeats;
    out.length = 0;
    if (def.stem == stem::full)
    {
        out.numLayers = stem::count;
        for (int s = 0; s < stem::count; ++s)
        {
            out.layerStem[s] = s;
            renderLayer (rec.stems[s], rec.sampleRate, s0, s1, tempoRatio, rs, out.layers[s]);
            out.length = juce::jmax (out.length, out.layers[s].getNumSamples());
        }
    }
    else
    {
        out.numLayers = 1;
        out.layerStem[0] = def.stem;
        renderLayer (rec.stems[def.stem], rec.sampleRate, s0, s1, tempoRatio, rs, out.layers[0]);
        out.length = out.layers[0].getNumSamples();
    }
    // tutti gli strati lunghi uguale
    for (int l = 0; l < out.numLayers; ++l)
        if (out.layers[l].getNumSamples() != out.length) out.layers[l].setSize (2, out.length, true, true, false);
}

PadSet::Ptr renderAllPads (const std::array<std::shared_ptr<const Record>, kNumPads>& recs, std::shared_ptr<const Record> main,
                           const std::array<PadDef, kNumPads>& defs, const RenderSettings& rs, const std::atomic<bool>* cancel)
{
    PadSet::Ptr set = new PadSet();
    set->settings = rs;
    set->record = main;
    for (int i = 0; i < kNumPads; ++i)
    {
        if (cancel != nullptr && cancel->load()) return nullptr;
        const auto& rec = recs[(size_t) i];
        if (rec == nullptr) continue;
        auto s = rs;
        // RECORD'S TEMPO: un pad tenuto da un altro disco va portato al tempo del disco sul piatto
        if (! rs.lockTempo && main != nullptr && rec != main) { s.lockTempo = true; s.targetBpm = main->bpm; }
        renderPad (*rec, defs[(size_t) i], s, set->pad[i]);
    }
    return set;
}
