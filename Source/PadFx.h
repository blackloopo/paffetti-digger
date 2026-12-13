#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

// Gli effetti di un pad (ogni pad ha la sua catena, non c'è niente sul master):
// BEAT REPEAT -> EQ 3 BANDE -> COMP -> FILTER (+ LFO) (DJ: sinistra passa basso, destra passa alto) -> PHASER o FLANGER -> TAPE DELAY
struct PadFxParams
{
    float cut = 0.0f;          // -1 .. +1, 0 = spento
    float res = 0.2f;          // 0 .. 1
    int modType = 0;           // 0 phaser, 1 flanger
    float mod = 0.0f;          // 0 .. 1
    float delay = 0.0f;        // 0 .. 1 quantità del delay
    float feedback = 0.45f;    // 0 .. 0.9
    int time = 1;              // 0 = 1/16, 1 = 1/8, 2 = 1/8 puntato, 3 = 1/4
    bool repeat = false;
    int grid = 2;              // 0 = 1/4, 1 = 1/8, 2 = 1/16, 3 = 1/32
    float low = 0.0f, mid = 0.0f, high = 0.0f;   // EQ a tre bande, dB (-24 .. +12)
    float comp = 0.0f;         // 0 .. 1: poco = colla e botta, tanto = schiacciato (tre bande, tipo OTT / MPC)
    int lfoRate = 2;           // 0 = 1/16, 1 = 1/8, 2 = 1/4, 3 = 1/2, 4 = 1 battuta, 5 = 2, 6 = 4
    float lfoDepth = 0.0f;     // 0 .. 1
    int lfoShape = 0;          // 0 sine, 1 tri, 2 square
    bool lfoFilter = true, lfoMod = false;
};

class PadFxChain
{
public:
    void prepare (double sampleRate);
    void reset();
    // L e R vengono modificati sul posto. ppq e ppqPerSample servono per agganciare delay e repeat al tempo di Live.
    void process (float* L, float* R, int n, const PadFxParams&, double bpm, bool hasPpq, double ppqAtStart, double ppqPerSample);
    bool isBusy() const;       // c'è ancora coda di delay o repeat attivo

    static double delayBeats (int t)    { static const double b[4] { 0.25, 0.5, 0.75, 1.0 }; return b[juce::jlimit (0, 3, t)]; }
    static double lfoBeats (int r)      { static const double b[7] { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0 }; return b[juce::jlimit (0, 6, r)]; }
    static double gridBeats (int g)     { static const double b[4] { 1.0, 0.5, 0.25, 0.125 }; return b[juce::jlimit (0, 3, g)]; }

private:
    double sr = 44100.0;
    // EQ: tre biquad (shelf basso, campana, shelf alto)
    struct Biquad { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2] {}, z2[2] {}; };
    Biquad eq[3];
    float eqNow[3] {}, eqSet[3] { 99.0f, 99.0f, 99.0f };
    // compressore a tre bande
    float cLp1[2] {}, cLp2[2] {}, cHp1[2] {}, cHpIn[2] {};
    float cEnv[3][2] {};
    float compNow = 0.0f;
    // LFO
    std::vector<float> lfoBuf; double lfoPhase = 0.0;
    // filtro (SVF)
    float cutNow = 0.0f, ic1[2] {}, ic2[2] {};
    // phaser
    float apS[2][6] {}, phFb[2] {}, phLfo = 0.0f;
    // flanger
    std::vector<float> flBuf[2]; int flW = 0; float flLfo = 0.0f, flFb[2] {};
    float modNow = 0.0f;
    // tape delay
    std::vector<float> dlBuf[2]; int dlW = 0; float dlTimeNow = -1.0f, dlLp[2] {}, dlHp[2] {}, dlHpIn[2] {}, wow = 0.0f, dlyNow = 0.0f, tail = 0.0f;
    // beat repeat
    std::vector<float> hist[2]; int hW = 0; bool rptOn = false; int rptStart = 0, rptLen = 1, rptPos = 0, rptGridNow = -1; float rptMix = 0.0f;
};
