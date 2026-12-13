#include "PadFx.h"

static inline float readLinear (const std::vector<float>& b, double pos)
{
    const int size = (int) b.size();
    while (pos < 0.0) pos += size;
    const int i0 = (int) pos % size, i1 = (i0 + 1) % size;
    const float f = (float) (pos - std::floor (pos));
    return b[(size_t) i0] + f * (b[(size_t) i1] - b[(size_t) i0]);
}

void PadFxChain::prepare (double sampleRate)
{
    sr = sampleRate > 1000.0 ? sampleRate : 44100.0;
    for (int c = 0; c < 2; ++c)
    {
        flBuf[c].assign ((size_t) (sr * 0.02) + 4, 0.0f);       // flanger: 20 ms
        dlBuf[c].assign ((size_t) (sr * 2.5) + 4, 0.0f);        // delay: fino a 2.5 s
        hist[c].assign ((size_t) (sr * 4.0) + 4, 0.0f);         // repeat: ultimi 4 s
    }
    lfoBuf.assign (8192, 0.0f);
    reset();
}

void PadFxChain::reset()
{
    for (auto& b : eq) for (int c = 0; c < 2; ++c) b.z1[c] = b.z2[c] = 0.0f;
    for (int k = 0; k < 3; ++k) { eqNow[k] = 0.0f; eqSet[k] = 99.0f; }
    compNow = 0.0f; lfoPhase = 0.0;
    for (int c = 0; c < 2; ++c) { cLp1[c] = cLp2[c] = cHp1[c] = cHpIn[c] = 0.0f; for (auto& e : cEnv) e[c] = 0.0f; }
    cutNow = 0.0f; modNow = 0.0f; dlyNow = 0.0f; tail = 0.0f; dlTimeNow = -1.0f;
    rptOn = false; rptMix = 0.0f; rptGridNow = -1;
    for (int c = 0; c < 2; ++c)
    {
        ic1[c] = ic2[c] = 0.0f; phFb[c] = flFb[c] = 0.0f; dlLp[c] = dlHp[c] = dlHpIn[c] = 0.0f;
        for (auto& s : apS[c]) s = 0.0f;
        std::fill (flBuf[c].begin(), flBuf[c].end(), 0.0f);
        std::fill (dlBuf[c].begin(), dlBuf[c].end(), 0.0f);
        std::fill (hist[c].begin(), hist[c].end(), 0.0f);
    }
}

bool PadFxChain::isBusy() const   { return rptOn || rptMix > 0.0f || tail > 1.0e-4f || dlyNow > 1.0e-4f; }

void PadFxChain::process (float* L, float* R, int n, const PadFxParams& p, double bpm, bool hasPpq, double ppqAtStart, double ppqPerSample)
{
    if (hist[0].empty() || n <= 0) return;
    float* ch[2] = { L, R };
    const float srf = (float) sr;
    const float smooth = 1.0f - std::exp (-1.0f / (0.02f * srf));       // 20 ms
    const double beatSec = 60.0 / juce::jlimit (30.0, 300.0, bpm);

    // ================= BEAT REPEAT (prima di tutto: le ripetizioni passano anche negli altri effetti)
    const int H = (int) hist[0].size();
    if (p.repeat && (! rptOn || rptGridNow != p.grid))
    {
        // si aggancia all'inizio del pezzetto di griglia in corso: il primo giro passa dritto, poi ripete
        rptLen = juce::jlimit (64, H / 2, (int) (gridBeats (p.grid) * beatSec * sr));
        int since = 0;
        if (hasPpq && ppqPerSample > 0.0)
        {
            const double g = gridBeats (p.grid);
            double ph = std::fmod (ppqAtStart, g); if (ph < 0.0) ph += g;
            since = juce::jlimit (0, rptLen - 1, (int) (ph / ppqPerSample));
        }
        rptStart = (hW - since + H) % H;
        rptPos = since;
        rptOn = true; rptGridNow = p.grid;
    }
    else if (! p.repeat) rptOn = false;
    const int fade = juce::jmin (48, rptLen / 4);
    for (int i = 0; i < n; ++i)
    {
        for (int c = 0; c < 2; ++c) hist[c][(size_t) hW] = ch[c][i];
        rptMix += ((rptOn ? 1.0f : 0.0f) - rptMix) * 0.01f;
        if (rptMix > 1.0e-4f)
        {
            const int k = rptPos % rptLen;
            float w = 1.0f;                                    // morbido all'inizio e alla fine di ogni ripetizione
            if (k < fade) w = (float) k / (float) fade;
            else if (k > rptLen - fade) w = (float) (rptLen - k) / (float) fade;
            const int idx = (rptStart + k) % H;
            for (int c = 0; c < 2; ++c) ch[c][i] = ch[c][i] * (1.0f - rptMix) + hist[c][(size_t) idx] * w * rptMix;
        }
        if (rptOn) ++rptPos;
        hW = (hW + 1) % H;
    }

    // ================= EQ 3 BANDE (220 Hz shelf, 1 kHz campana, 4.5 kHz shelf)
    {
        const float want[3] = { p.low, p.mid, p.high };
        bool any = false;
        for (int k = 0; k < 3; ++k)
        {
            eqNow[k] += (want[k] - eqNow[k]) * juce::jmin (1.0f, (float) n / (0.03f * srf));   // scivola in ~30 ms
            if (std::abs (want[k] - eqNow[k]) < 0.01f) eqNow[k] = want[k];
            any = any || std::abs (eqNow[k]) > 0.05f;
        }
        if (any)
        {
            for (int k = 0; k < 3; ++k)
            {
                if (std::abs (eqSet[k] - eqNow[k]) > 0.001f)
                {
                    eqSet[k] = eqNow[k];
                    const double A = std::pow (10.0, eqNow[k] / 40.0);
                    const double f0 = k == 0 ? 220.0 : (k == 1 ? 1000.0 : 4500.0);
                    const double w0 = juce::MathConstants<double>::twoPi * f0 / sr, cw = std::cos (w0), sw = std::sin (w0);
                    double b0, b1, b2, a0, a1, a2;
                    if (k == 1)
                    {
                        const double alpha = sw / (2.0 * 0.8);
                        b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
                    }
                    else
                    {
                        const double alpha = sw / 2.0 * std::sqrt (2.0), sA = 2.0 * std::sqrt (A) * alpha;
                        if (k == 0)
                        {
                            b0 = A * ((A + 1) - (A - 1) * cw + sA); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sA);
                            a0 = (A + 1) + (A - 1) * cw + sA; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - sA;
                        }
                        else
                        {
                            b0 = A * ((A + 1) + (A - 1) * cw + sA); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sA);
                            a0 = (A + 1) - (A - 1) * cw + sA; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sA;
                        }
                    }
                    auto& q = eq[k];
                    q.b0 = (float) (b0 / a0); q.b1 = (float) (b1 / a0); q.b2 = (float) (b2 / a0); q.a1 = (float) (a1 / a0); q.a2 = (float) (a2 / a0);
                }
            }
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                {
                    float x = ch[c][i];
                    for (auto& q : eq)
                    {
                        const float y = q.b0 * x + q.z1[c];
                        q.z1[c] = q.b1 * x - q.a1 * y + q.z2[c];
                        q.z2[c] = q.b2 * x - q.a2 * y;
                        x = y;
                    }
                    ch[c][i] = x;
                }
        }
        else for (auto& q : eq) for (int c = 0; c < 2; ++c) q.z1[c] = q.z2[c] = 0.0f;
    }

    // ================= COMP: tre bande (sotto 150 Hz, in mezzo, sopra 2.5 kHz), giù le punte e su il resto, poi saturazione
    {
        const float target = p.comp;
        const float lpA = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 150.0f / srf);
        const float hpA = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 2500.0f / srf);
        // poco COMP = attacco lento (il colpo passa: botta tipo MPC); tanto COMP = attacco veloce (schiaccia tutto)
        const float attMs = 0.0005f + 0.009f * (1.0f - target);
        const float att = 1.0f - std::exp (-1.0f / (attMs * srf)), rel = 1.0f - std::exp (-1.0f / ((0.05f + 0.05f * (1.0f - target)) * srf));
        for (int i = 0; i < n; ++i)
        {
            compNow += (target - compNow) * smooth;
            if (compNow < 0.003f) { for (int c = 0; c < 2; ++c) { cLp1[c] += lpA * (ch[c][i] - cLp1[c]); cLp2[c] += lpA * (cLp1[c] - cLp2[c]); cHp1[c] += hpA * (ch[c][i] - cHp1[c]); } continue; }
            const float amt = compNow;
            const float thrDown = -8.0f - 20.0f * amt, ratio = 2.0f + 10.0f * amt;        // giù sopra la soglia
            const float thrUp = -30.0f - 6.0f * amt, upMax = 14.0f * amt;               // su sotto la soglia (come OTT)
            // guadagno automatico: rimette quello che la compressione toglie (e un po' di più quando si spinge)
            const float makeup = juce::Decibels::decibelsToGain (-thrDown * (1.0f - 1.0f / ratio) * (0.55f + 0.25f * amt));
            const float drive = 1.0f + 2.5f * amt;
            for (int c = 0; c < 2; ++c)
            {
                const float x = ch[c][i];
                cLp1[c] += lpA * (x - cLp1[c]); cLp2[c] += lpA * (cLp1[c] - cLp2[c]);
                const float low = cLp2[c];
                cHp1[c] += hpA * (x - cHp1[c]);
                const float high = x - cHp1[c];
                const float mid = x - low - high;
                float band[3] = { low, mid, high };
                float y = 0.0f;
                for (int b = 0; b < 3; ++b)
                {
                    const float lvl = std::abs (band[b]);
                    float& e = cEnv[b][c];
                    e += (lvl > e ? att : rel) * (lvl - e);
                    const float db = juce::Decibels::gainToDecibels (e + 1.0e-6f, -100.0f);
                    float gdb = 0.0f;
                    if (db > thrDown) gdb = (thrDown - db) * (1.0f - 1.0f / ratio);
                    else if (db < thrUp && db > -70.0f) gdb = juce::jmin (upMax, (thrUp - db) * 0.5f);
                    y += band[b] * juce::Decibels::decibelsToGain (gdb);
                }
                y = std::tanh (y * makeup * drive) / std::tanh (drive) * 0.85f;     // satura e "crasha" senza superare ~0.85
                const float wet = juce::jmin (1.0f, amt * 2.5f);
                ch[c][i] = x * (1.0f - wet) + y * wet;
            }
        }
    }

    // ================= LFO: agganciato a Live (in fase con la griglia quando Live suona)
    if ((int) lfoBuf.size() < n) lfoBuf.resize ((size_t) n);
    {
        const double len = lfoBeats (p.lfoRate);
        const double step = ppqPerSample > 0.0 ? ppqPerSample / len : 1.0 / (beatSec * sr * len);
        if (hasPpq) { lfoPhase = std::fmod (ppqAtStart / len, 1.0); if (lfoPhase < 0.0) lfoPhase += 1.0; }
        for (int i = 0; i < n; ++i)
        {
            const float ph = (float) lfoPhase;
            float v;
            if (p.lfoShape == 1) v = 1.0f - 4.0f * std::abs (ph - 0.5f);                       // triangolo
            else if (p.lfoShape == 2) v = std::tanh (8.0f * std::sin (juce::MathConstants<float>::twoPi * ph)); // quadra morbida
            else v = std::sin (juce::MathConstants<float>::twoPi * ph);
            lfoBuf[(size_t) i] = v;
            lfoPhase += step; if (lfoPhase >= 1.0) lfoPhase -= 1.0;
        }
    }
    const bool lfoOnFilter = p.lfoFilter && p.lfoDepth > 0.005f, lfoOnMod = p.lfoMod && p.lfoDepth > 0.005f;

    // ================= FILTER: un potenziometro, sinistra passa basso, destra passa alto
    const float k = 1.0f / (0.6f + p.res * 5.0f);
    for (int i = 0; i < n; ++i)
    {
        cutNow += (p.cut - cutNow) * smooth;
        float eff = cutNow;
        if (lfoOnFilter)
        {
            // il cutoff si muove attorno al punto scelto; col filtro a OFF l'LFO apre e chiude un passa basso
            const float d = p.lfoDepth;
            if (std::abs (cutNow) < 0.01f) eff = -d * 0.85f * (0.5f + 0.5f * lfoBuf[(size_t) i]);
            else
            {
                const float s = cutNow < 0.0f ? -1.0f : 1.0f;
                eff = s * juce::jlimit (0.02f, 1.0f, std::abs (cutNow) + d * 0.6f * lfoBuf[(size_t) i]);
            }
        }
        const float a = std::abs (eff);
        if (a < 0.01f) continue;
        const bool low = eff < 0.0f;
        const float fc = low ? 18000.0f * std::pow (60.0f / 18000.0f, a) : 20.0f * std::pow (8000.0f / 20.0f, a);
        const float g = std::tan (juce::MathConstants<float>::pi * juce::jmin (fc, srf * 0.45f) / srf);
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        for (int c = 0; c < 2; ++c)
        {
            const float x = ch[c][i];
            const float v3 = x - ic2[c];
            const float v1 = a1 * ic1[c] + a2 * v3;
            const float v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
            ic1[c] = 2.0f * v1 - ic1[c];
            ic2[c] = 2.0f * v2 - ic2[c];
            const float y = low ? v2 : x - k * v1 - v2;
            const float wet = juce::jmin (1.0f, a * 12.0f);       // entra dolce appena giri
            ch[c][i] = x + (y - x) * wet;
        }
    }

    // ================= PHASER o FLANGER, stesso potenziometro
    const int FL = (int) flBuf[0].size();
    for (int i = 0; i < n; ++i)
    {
        modNow += (p.mod - modNow) * smooth;
        if (p.modType == 1 || modNow < 0.002f)
        {
            // il flanger tiene sempre il suo buffer aggiornato
            for (int c = 0; c < 2; ++c) flBuf[c][(size_t) flW] = ch[c][i] + flFb[c];
        }
        if (modNow >= 0.002f)
        {
            if (p.modType == 0)
            {
                phLfo += 0.35f / srf; if (phLfo > 1.0f) phLfo -= 1.0f;
                for (int c = 0; c < 2; ++c)
                {
                    const float lfo = lfoOnMod ? 0.5f + 0.5f * p.lfoDepth * lfoBuf[(size_t) i]
                                               : 0.5f + 0.5f * std::sin (juce::MathConstants<float>::twoPi * (phLfo + c * 0.25f));
                    const float f = 250.0f * std::pow (10.0f, lfo);
                    const float t = std::tan (juce::MathConstants<float>::pi * f / srf);
                    const float a = (t - 1.0f) / (t + 1.0f);
                    float y = ch[c][i] + phFb[c] * 0.55f * modNow;
                    for (auto& s : apS[c]) { const float o = a * y + s; s = y - a * o; y = o; }
                    phFb[c] = y;
                    const float mix = 0.5f * modNow;
                    ch[c][i] = ch[c][i] * (1.0f - mix) + y * mix;
                }
            }
            else
            {
                flLfo += 0.18f / srf; if (flLfo > 1.0f) flLfo -= 1.0f;
                for (int c = 0; c < 2; ++c)
                {
                    const float lfo = lfoOnMod ? 0.5f + 0.5f * p.lfoDepth * lfoBuf[(size_t) i]
                                               : 0.5f + 0.5f * std::sin (juce::MathConstants<float>::twoPi * (flLfo + c * 0.25f));
                    const double d = (0.0008 + 0.0055 * lfo) * sr;
                    const float y = readLinear (flBuf[c], flW - d);
                    flFb[c] = y * 0.6f * modNow;
                    const float mix = 0.5f * modNow;
                    ch[c][i] = ch[c][i] * (1.0f - mix) + y * mix;
                }
            }
        }
        else { flFb[0] = flFb[1] = 0.0f; }
        flW = (flW + 1) % FL;
    }

    // ================= TAPE DELAY: tempo agganciato a Live, ripetizioni scure e sporche come un nastro
    const int D = (int) dlBuf[0].size();
    const float target = (float) juce::jlimit (0.01, (D - 4) / sr - 0.01, delayBeats (p.time) * beatSec) * srf;
    if (dlTimeNow < 0.0f) dlTimeNow = target;
    const float lpK = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 3200.0f / srf);
    const float hpK = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 140.0f / srf);
    const float fb = juce::jlimit (0.0f, 0.9f, p.feedback);
    for (int i = 0; i < n; ++i)
    {
        dlyNow += (p.delay - dlyNow) * smooth;
        dlTimeNow += (target - dlTimeNow) * 0.0004f;               // cambio di tempo: scivola come un nastro
        wow += 0.55f / srf; if (wow > 1.0f) wow -= 1.0f;
        const double wowS = 0.0012 * sr * std::sin (juce::MathConstants<double>::twoPi * wow);
        float peak = 0.0f;
        for (int c = 0; c < 2; ++c)
        {
            const double d = dlTimeNow + wowS + (c == 1 ? 0.006 * sr : 0.0);
            float y = readLinear (dlBuf[c], dlW - d);
            // nel giro di feedback: meno acuti, meno bassi, un filo di saturazione
            dlLp[c] += lpK * (y - dlLp[c]);
            dlHp[c] += hpK * (dlLp[c] - dlHp[c]);
            float fbS = dlLp[c] - dlHp[c];
            fbS = std::tanh (fbS * 1.3f) / 1.3f;
            dlBuf[c][(size_t) dlW] = ch[c][i] * dlyNow + fbS * fb;
            ch[c][i] += y;                                          // le ripetizioni già partite finiscono da sole
            peak = juce::jmax (peak, std::abs (y));
        }
        tail = juce::jmax (peak, tail * 0.9999f);
        dlW = (dlW + 1) % D;
    }
}
