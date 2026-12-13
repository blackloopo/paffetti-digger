#include "Record.h"

namespace stem
{
    const char* label (int s)
    {
        switch (s)
        {
            case vox:   return "VOX";
            case drums: return "DRUMS";
            case bass:  return "BASS";
            case music: return "MUSIC";
            default:    return "FULL";
        }
    }

    int fromText (const juce::String& t)
    {
        auto s = t.trim().toLowerCase();
        if (s == "vox" || s == "vocals" || s == "vocal") return vox;
        if (s == "drums" || s == "drum")                 return drums;
        if (s == "bass")                                 return bass;
        if (s == "music" || s == "other")                return music;
        return full;
    }
}

static const char* kStemFiles[stem::count] = { "vocals.wav", "drums.wav", "bass.wav", "other.wav" };

double Record::beatTime (int i) const
{
    const int n = (int) beats.size();
    if (n == 0) return i * 60.0 / juce::jmax (1.0, bpm);
    if (i >= 0 && i < n) return beats[(size_t) i];
    const double period = 60.0 / juce::jmax (1.0, bpm);
    if (i < 0) return beats.front() + i * period;
    return beats.back() + (i - (n - 1)) * period;
}

int Record::beatSample (int i) const
{
    return juce::jlimit (0, numSamples, (int) std::llround (beatTime (i) * sampleRate));
}

static bool readStem (juce::AudioFormatManager& fm, const juce::File& f, juce::AudioBuffer<float>& out, double& sr)
{
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0) return false;
    const int n = (int) juce::jmin<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 120.0));
    out.setSize (2, n);
    r->read (&out, 0, n, 0, true, true);
    if (r->numChannels == 1) out.copyFrom (1, 0, out, 0, 0, n);
    sr = r->sampleRate;
    return true;
}

bool Record::hasStemFilesOnDisk() const
{
    for (auto* n : kStemFiles) if (! folder.getChildFile (n).existsAsFile()) return false;
    return true;
}

std::shared_ptr<Record> Record::load (const juce::File& folder, juce::String& error)
{
    auto infoFile = folder.getChildFile ("info.json");
    if (! infoFile.existsAsFile()) { error = "INFO.JSON NOT FOUND IN " + folder.getFileName().toUpperCase(); return {}; }
    auto info = juce::JSON::parse (infoFile);
    if (! info.isObject()) { error = "CANNOT READ INFO.JSON IN " + folder.getFileName().toUpperCase(); return {}; }

    auto rec = std::make_shared<Record>();
    rec->folder = folder;

    // ---- nome: "Artista - Titolo" quando il file si chiama così
    auto name = info.getProperty ("nome", folder.getFileName()).toString();
    if (name.contains (" - "))
    {
        rec->artist = name.upToFirstOccurrenceOf (" - ", false, false).trim();
        rec->title  = name.fromFirstOccurrenceOf (" - ", false, false).trim();
    }
    else rec->title = name;

    juce::File src (info.getProperty ("percorso", "").toString());
    if (src.getFullPathName().isNotEmpty())
    {
        auto p1 = src.getParentDirectory();
        auto p2 = p1.getParentDirectory();
        rec->source = p2.getFileName().isNotEmpty() ? p2.getFileName() + " / " + p1.getFileName() : p1.getFileName();
    }
    rec->camelot = info.getProperty ("camelot", "").toString();
    rec->key = info.getProperty ("tonalita", "").toString();
    if (rec->key.isEmpty()) rec->key = camelotToKeyName (rec->camelot);
    rec->bpm = (double) info.getProperty ("bpm", 120.0);
    if (rec->bpm < 40.0 || rec->bpm > 260.0) rec->bpm = 120.0;
    rec->trackSeconds = (double) info.getProperty ("durata_brano", 0.0);

    rec->infoTime = infoFile.getLastModificationTime();

    // ---- stem (oppure, finché il motore li sta ancora separando, il brano intero)
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    int loaded = 0, maxLen = 0;
    if ((bool) info.getProperty ("solo_mix", false))
    {
        double sr = 0;
        if (readStem (fm, folder.getChildFile ("mix.wav"), rec->mix, sr))
        {
            rec->mixOnly = true;
            rec->sampleRate = sr;
            maxLen = rec->mix.getNumSamples();
            for (int s = 0; s < stem::count; ++s) { rec->stems[s].setSize (2, maxLen); rec->stems[s].clear(); }
            loaded = 1;
        }
    }
    if (! rec->mixOnly)
    for (int s = 0; s < stem::count; ++s)
    {
        double sr = 0;
        if (readStem (fm, folder.getChildFile (kStemFiles[s]), rec->stems[s], sr))
        {
            rec->sampleRate = sr; ++loaded;
            maxLen = juce::jmax (maxLen, rec->stems[s].getNumSamples());
        }
    }
    if (loaded == 0) { error = "NO STEM FILES IN " + folder.getFileName().toUpperCase(); return {}; }
    rec->numSamples = maxLen;
    for (int s = 0; s < stem::count; ++s)
    {
        auto& b = rec->stems[s];
        if (b.getNumSamples() != maxLen) b.setSize (2, maxLen, true, true, false);
        rec->stemEmpty[s] = rec->mixOnly || b.getRMSLevel (0, 0, maxLen) < 0.004f;
    }

    // ---- griglia dei battiti
    if (auto* arr = info.getProperty ("beats", juce::var()).getArray())
        for (auto& v : *arr) rec->beats.push_back ((double) v);
    if (rec->beats.size() >= 8)
    {
        // tempo vero = pendenza della retta che passa per i battiti (la musica elettronica ha tempo fisso)
        const int n = (int) rec->beats.size();
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (int i = 0; i < n; ++i) { sx += i; sy += rec->beats[(size_t) i]; sxx += (double) i * i; sxy += i * rec->beats[(size_t) i]; }
        const double period = (n * sxy - sx * sy) / (n * sxx - sx * sx);
        if (period > 0.2 && period < 1.5) rec->bpm = 60.0 / period;
    }
    else
    {
        rec->beats.clear();
        const double period = 60.0 / rec->bpm;
        for (double t = 0.0; t < rec->seconds() - 0.01; t += period) rec->beats.push_back (t);
    }

    // ---- pad proposti dal motore, o disposizione di riserva
    bool gotPads = false;
    if (auto* arr = info.getProperty ("pads", juce::var()).getArray())
    {
        int i = 0;
        for (auto& v : *arr)
        {
            if (i >= kNumPads) break;
            auto& p = rec->pads[(size_t) i++];
            p.stem = stem::fromText (v.getProperty ("stem", "full").toString());
            p.startBeat = (int) v.getProperty ("start", 0);
            p.numBeats = juce::jlimit (1, 32, (int) v.getProperty ("beats", 4));
            p.nudge = juce::jlimit (-1.0, 1.0, (double) v.getProperty ("nudge", 0.0));
        }
        gotPads = i == kNumPads;
    }
    if (! gotPads)
    {
        const int bars = juce::jmax (1, (rec->numBeats() - 1) / 4);
        auto bar = [bars] (int b) { return (b % bars) * 4; };
        auto pick = [rec] (int wanted, int fallback) { return rec->stemEmpty[wanted] ? fallback : wanted; };
        rec->pads = { PadDef { stem::full, bar (0), 16 },
                      PadDef { pick (stem::vox, stem::music), bar (6), 4 },
                      PadDef { pick (stem::vox, stem::music), bar (8), 8 },
                      PadDef { stem::music, bar (4), 4 },
                      PadDef { stem::music, bar (10), 8 },
                      PadDef { stem::drums, bar (5), 4 },
                      PadDef { stem::drums, bar (12), 8 },
                      PadDef { stem::bass, bar (2), 8 } };
    }
    for (auto& p : rec->pads)
    {
        const int last = juce::jmax (1, rec->numBeats() - 1);
        p.startBeat = juce::jlimit (0, juce::jmax (0, last - 1), p.startBeat);
        p.numBeats = juce::jlimit (1, juce::jmax (1, last - p.startBeat), p.numBeats);
    }

    // ---- forma d'onda grande
    const int cols = 480;
    rec->overview.assign ((size_t) cols, 0.0f);
    for (int c = 0; c < cols; ++c)
    {
        const int a = (int) ((juce::int64) c * maxLen / cols), b = (int) ((juce::int64) (c + 1) * maxLen / cols);
        float pk = 0.0f;
        for (int i = a; i < b; i += 8)
        {
            float v = 0.0f;
            if (rec->mixOnly) v = rec->mix.getSample (0, i);
            else for (int s = 0; s < stem::count; ++s) v += rec->stems[s].getSample (0, i);
            pk = juce::jmax (pk, std::abs (v));
        }
        rec->overview[(size_t) c] = pk;
    }
    return rec;
}

// ---------------------------------------------------------------- tonalità
static const char* kMaj[12] = { "B", "F#", "C#", "G#", "D#", "A#", "F", "C", "G", "D", "A", "E" };   // 1B..12B
static const char* kMin[12] = { "G#", "D#", "A#", "F", "C", "G", "D", "A", "E", "B", "F#", "C#" };   // 1A..12A

juce::String camelotToKeyName (const juce::String& c)
{
    const int n = c.getIntValue();
    if (n < 1 || n > 12) return {};
    const bool minor = c.endsWithIgnoreCase ("A");
    return juce::String (minor ? kMin[n - 1] : kMaj[n - 1]) + (minor ? " MIN" : " MAJ");
}

juce::String transposeCamelot (const juce::String& c, int semitones)
{
    const int n = c.getIntValue();
    if (n < 1 || n > 12) return c;
    // un semitono in su = 7 passi sulla ruota Camelot
    const int m = ((n - 1 + 7 * semitones) % 12 + 12) % 12 + 1;
    return juce::String (m) + (c.endsWithIgnoreCase ("A") ? "A" : "B");
}
