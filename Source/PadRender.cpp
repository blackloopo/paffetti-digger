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

void renderPad (const Record& rec, const PadDef& def, const RenderSettings& rsIn, PadAudio& out)
{
    auto rs = rsIn;
    rs.semitones = juce::jlimit (-24, 24, rsIn.semitones + def.pitch);
    rs.tape = rsIn.tape || def.tape;
    const int len = rec.beatSample (def.startBeat + def.numBeats) - rec.beatSample (def.startBeat);
    const int s0 = juce::jlimit (0, juce::jmax (0, rec.numSamples - len), rec.beatSample (def.startBeat) + (int) std::lround (def.nudge * rec.sampleRate));
    const int s1 = s0 + len;
    const double tempoRatio = rs.lockTempo ? rs.targetBpm / juce::jmax (1.0, rec.bpm) : 1.0;
    out.beats = def.numBeats;
    out.length = 0;
    if (rec.mixOnly)
    {
        out.numLayers = 1;
        out.layerStem[0] = kMixLayer;
        renderLayer (rec.mix, rec.sampleRate, s0, s1, tempoRatio, rs, out.layers[0]);
        out.length = out.layers[0].getNumSamples();
    }
    else if (def.stem == stem::full)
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

    // fette automatiche: un colpo ogni sedicesimo al massimo
    const int sixteenth = (int) (out.length / juce::jmax (1.0, out.beats * 4.0));
    out.autoSlices = findSlicePoints (out.layers, out.numLayers, out.length, juce::jmax (64, sixteenth * 9 / 10), 16);
}

// inviluppo d'ampiezza su 1 ms (mono, somma degli strati)
static std::vector<float> envelopeOf (const juce::AudioBuffer<float>* layers, int numLayers, int a, int b, int hop)
{
    std::vector<float> env;
    for (int i = a; i + hop <= b; i += hop)
    {
        float pk = 0.0f;
        for (int j = i; j < i + hop; ++j)
        {
            float v = 0.0f;
            for (int l = 0; l < numLayers; ++l) v += layers[l].getSample (0, j) + layers[l].getSample (1, j);
            pk = juce::jmax (pk, std::abs (v));
        }
        env.push_back (pk);
    }
    return env;
}

std::vector<float> findSlicePoints (const juce::AudioBuffer<float>* layers, int numLayers, int length, int minGap, int maxSlices)
{
    std::vector<float> pts { 0.0f };
    if (length < 2048 || numLayers <= 0) return pts;
    const int hop = 64;
    auto env = envelopeOf (layers, numLayers, 0, length, hop);
    const int n = (int) env.size();
    float top = 1.0e-6f;
    for (auto v : env) top = juce::jmax (top, v);
    // forza dell'attacco: salita rispetto alla media dei 6 ms prima
    struct Cand { float s; int i; };
    std::vector<Cand> c;
    for (int i = 6; i < n - 1; ++i)
    {
        float before = 0.0f;
        for (int k = i - 6; k < i; ++k) before += env[(size_t) k];
        before /= 6.0f;
        const float rise = env[(size_t) i] - before;
        if (rise > top * 0.12f && env[(size_t) i] > before * 1.8f && env[(size_t) i] >= env[(size_t) i - 1]) c.push_back ({ rise, i });
    }
    std::sort (c.begin(), c.end(), [] (const Cand& x, const Cand& y) { return x.s > y.s; });
    std::vector<int> chosen { 0 };
    for (auto& k : c)
    {
        if ((int) chosen.size() >= maxSlices) break;
        int pos = k.i * hop;
        // all'indietro fino all'inizio vero dell'attacco
        int j = k.i;
        while (j > 0 && env[(size_t) j - 1] > env[(size_t) k.i] * 0.25f && k.i - j < 8) --j;
        pos = j * hop;
        bool far = true;
        for (int q : chosen) far = far && std::abs (q - pos) >= minGap;
        if (far) chosen.push_back (pos);
    }
    std::sort (chosen.begin(), chosen.end());
    pts.clear();
    for (int q : chosen) pts.push_back ((float) q / (float) length);
    return pts;
}

double findAttackNudge (const Record& rec, const PadDef& d)
{
    if (rec.numSamples <= 0) return 0.0;
    const double sr = rec.sampleRate;
    const double t0 = rec.beatTime (d.startBeat);
    const int a = juce::jmax (0, (int) ((t0 - 0.08) * sr)), b = juce::jmin (rec.numSamples, (int) ((t0 + 0.08) * sr));
    if (b - a < 1000) return 0.0;

    // sorgente: il brano intero, lo stem del pad, o (FULL / batteria) le basse frequenze dove sta la cassa
    juce::AudioBuffer<float> src (2, b - a);
    src.clear();
    if (rec.mixOnly) for (int c = 0; c < 2; ++c) src.copyFrom (c, 0, rec.mix, c, a, b - a);
    else if (d.stem != stem::full) for (int c = 0; c < 2; ++c) src.copyFrom (c, 0, rec.stems[d.stem], c, a, b - a);
    else for (int c = 0; c < 2; ++c) src.copyFrom (c, 0, rec.stems[stem::drums].getRMSLevel (0, 0, rec.numSamples) > 0.004f ? rec.stems[stem::drums] : rec.stems[stem::music], c, a, b - a);
    if (rec.mixOnly || d.stem == stem::full || d.stem == stem::drums)
    {
        const float k = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 180.0f / (float) sr);
        for (int c = 0; c < 2; ++c)
        {
            float z = 0.0f; auto* p = src.getWritePointer (c);
            for (int i = 0; i < src.getNumSamples(); ++i) { z += k * (p[i] - z); p[i] = z; }
        }
    }
    const int hop = juce::jmax (16, (int) (sr * 0.001));
    auto env = envelopeOf (&src, 1, 0, src.getNumSamples(), hop);
    const int n = (int) env.size();
    float top = 1.0e-6f, floorV = 0.0f;
    for (auto v : env) { top = juce::jmax (top, v); floorV += v; }
    floorV /= (float) juce::jmax (1, n);
    if (top < 0.01f || top < floorV * 2.0f) return 0.0;           // nessun colpo chiaro: si resta sulla griglia

    int best = -1; float bestRise = 0.0f;
    for (int i = 4; i < n; ++i)
    {
        const float before = (env[(size_t) i - 4] + env[(size_t) i - 3]) * 0.5f;
        const float rise = env[(size_t) i] - before;
        // vale di più il colpo vicino al battito
        const float dist = std::abs ((float) (a + i * hop) / (float) sr - (float) t0);
        const float w = rise * (1.0f - juce::jmin (0.6f, dist / 0.08f * 0.6f));
        if (w > bestRise) { bestRise = w; best = i; }
    }
    if (best < 0 || bestRise < top * 0.3f) return 0.0;
    int j = best;
    while (j > 0 && env[(size_t) j - 1] > env[(size_t) best] * 0.2f && best - j < 10) --j;
    const double onset = (a + j * hop) / sr - 0.0015;                 // un filo prima dell'attacco
    return juce::jlimit (-0.08, 0.08, onset - t0);
}

PadSet::Ptr renderAllPads (const std::array<std::shared_ptr<const Record>, kNumPads>& recs, std::shared_ptr<const Record> main,
                           const std::array<PadDef, kNumPads>& defs, const RenderSettings& rs, const std::atomic<bool>* cancel,
                           const std::array<std::vector<int>, kNumPads>* sliceSemis)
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
        if (sliceSemis != nullptr)
            for (int st : (*sliceSemis)[(size_t) i])
            {
                if (cancel != nullptr && cancel->load()) return nullptr;
                auto d = defs[(size_t) i];
                d.pitch += st; d.tape = false;
                auto s2 = s; s2.tape = false;                   // le fette restano sempre a tempo
                set->variants.push_back ({ i, st, {} });
                renderPad (*rec, d, s2, set->variants.back().audio);
            }
    }
    return set;
}
