#include "Crate.h"
#include "BinaryData.h"

static constexpr int kReadyTarget = 3;      // quanti dischi tenere pronti

// la cartella del motore, se non è stata ancora scelta: si guarda sui dischi collegati
static juce::File findEngineFolder()
{
    juce::Array<juce::File> places;
   #if JUCE_MAC
    for (auto& v : juce::File ("/Volumes").findChildFiles (juce::File::findDirectories, false)) places.add (v);
   #endif
    places.add (juce::File::getSpecialLocation (juce::File::userHomeDirectory));
    places.add (juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    for (auto& p : places)
    {
        auto e = p.getChildFile ("Paffetti Digger Motore");
        if (e.getChildFile ("motore.py").existsAsFile()) return e;
    }
    return {};
}

Crate::Crate() : juce::Thread ("Paffetti Digger crate"), alive (std::make_shared<std::atomic<bool>> (true))
{
    loadState();
    if (! engineLooksValid())
        if (auto found = findEngineFolder(); found != juce::File()) { const juce::ScopedLock sl (lock); engine = found; }
    updateEngineScript();
    rescan();
    startThread (juce::Thread::Priority::low);
}

Crate::~Crate()
{
    alive->store (false);
    signalThreadShouldExit();
    notify();
    stopThread (4000);
}

juce::File Crate::stateFile() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
#if JUCE_MAC
             .getChildFile ("Application Support")
#endif
             .getChildFile ("Black Loops").getChildFile ("Paffetti Digger").getChildFile ("state.json");
}

void Crate::loadState()
{
    auto v = juce::JSON::parse (stateFile());
    const juce::ScopedLock sl (lock);
    if (v.isObject())
    {
        engine = juce::File (v.getProperty ("engine", "").toString());
        if (auto* a = v.getProperty ("seen", juce::var()).getArray()) for (auto& s : *a) seen.add (s.toString());
        if (auto* a = v.getProperty ("kept", juce::var()).getArray()) for (auto& s : *a) kept.add (s.toString());
        autoDig.store ((bool) v.getProperty ("autoDig", true));
        fast.store ((bool) v.getProperty ("fast", false));
    }
}

void Crate::saveState() const
{
    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    {
        const juce::ScopedLock sl (lock);
        o->setProperty ("engine", engine.getFullPathName());
        juce::Array<juce::var> s, k;
        for (auto& x : seen) s.add (x);
        for (auto& x : kept) k.add (x);
        o->setProperty ("seen", s);
        o->setProperty ("kept", k);
        o->setProperty ("autoDig", autoDig.load());
        o->setProperty ("fast", fast.load());
    }
    auto f = stateFile();
    f.getParentDirectory().createDirectory();
    f.replaceWithText (juce::JSON::toString (juce::var (o.get())));
}

void Crate::notifyChange()
{
    auto flag = alive;
    juce::MessageManager::callAsync ([this, flag] { if (flag->load() && onChange) onChange(); });
}

// il plugin porta con sé l'ultima versione di motore.py: se nella cartella del motore ce n'è una più vecchia,
// la mette da parte (motore_vecchio.py) e scrive quella nuova. Così non serve sostituire file a mano.
static int scriptVersion (const juce::String& text)
{
    auto i = text.indexOf ("PD_MOTORE_VERSIONE");
    if (i < 0) return 1;
    return text.substring (i).fromFirstOccurrenceOf ("=", false, false).trim().getIntValue();
}

void Crate::updateEngineScript()
{
    auto e = getEngineFolder();
    auto f = e.getChildFile ("motore.py");
    if (! f.existsAsFile()) return;
    const juce::String bundled (juce::CharPointer_UTF8 (BinaryData::motore_py), (size_t) BinaryData::motore_pySize);
    if (scriptVersion (f.loadFileAsString()) >= scriptVersion (bundled)) return;
    auto backup = e.getChildFile ("motore_vecchio.py");
    backup.deleteFile();
    f.copyFileTo (backup);
    if (f.replaceWithText (bundled, false, false, "\n")) engineUpdated.store (1);
}

void Crate::setEngineFolder (const juce::File& f)
{
    { const juce::ScopedLock sl (lock); engine = f; }
    updateEngineScript();
    saveState();
    rescan();
}

juce::File Crate::getEngineFolder() const   { const juce::ScopedLock sl (lock); return engine; }
juce::File Crate::renderFolder() const      { return getEngineFolder().getChildFile ("render"); }

bool Crate::engineLooksValid() const
{
    auto e = getEngineFolder();
    return e.isDirectory() && e.getChildFile ("motore.py").existsAsFile()
        && e.getChildFile ("venv").getChildFile ("bin").getChildFile ("python").exists();
}

void Crate::rescan()
{
    juce::Array<juce::File> found;
    auto r = renderFolder();
    if (r.isDirectory())
        for (auto& d : r.findChildFiles (juce::File::findDirectories, false))
            if (d.getChildFile ("info.json").existsAsFile() && ! d.getFileName().endsWith (".parziale")) found.add (d);
    std::sort (found.begin(), found.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getChildFile ("info.json").getLastModificationTime() < b.getChildFile ("info.json").getLastModificationTime();
    });
    { const juce::ScopedLock sl (lock); records = found; }
    notifyChange();
}

int Crate::numRecords() const   { const juce::ScopedLock sl (lock); return records.size(); }
int Crate::numKept() const      { const juce::ScopedLock sl (lock); return kept.size(); }

int Crate::numReady() const
{
    const juce::ScopedLock sl (lock);
    int n = 0;
    for (auto& r : records) if (! seen.contains (r.getFileName())) ++n;
    return n;
}

juce::File Crate::takeNext()
{
    juce::File out;
    {
        const juce::ScopedLock sl (lock);
        for (auto& r : records)
            if (! seen.contains (r.getFileName())) { out = r; seen.add (r.getFileName()); break; }
    }
    if (out != juce::File()) { saveState(); notify(); notifyChange(); }
    return out;
}

juce::File Crate::randomAny (const juce::File& notThis)
{
    const juce::ScopedLock sl (lock);
    if (records.isEmpty()) return {};
    juce::Random rnd;
    for (int tries = 0; tries < 12; ++tries)
    {
        auto f = records[rnd.nextInt (records.size())];
        if (f != notThis || records.size() == 1) return f;
    }
    return records.getFirst();
}

void Crate::markSeen (const juce::File& f)
{
    bool changed = false;
    { const juce::ScopedLock sl (lock); if (! seen.contains (f.getFileName())) { seen.add (f.getFileName()); changed = true; } }
    if (changed) { saveState(); notify(); notifyChange(); }
}

void Crate::clearSeen()
{
    { const juce::ScopedLock sl (lock); seen.clear(); }
    saveState(); notify(); notifyChange();
}

bool Crate::isKept (const juce::File& f) const   { const juce::ScopedLock sl (lock); return kept.contains (f.getFileName()); }

void Crate::setKept (const juce::File& f, bool k)
{
    {
        const juce::ScopedLock sl (lock);
        if (k) kept.addIfNotAlreadyThere (f.getFileName()); else kept.removeString (f.getFileName());
    }
    saveState();
    notifyChange();
}

juce::Array<juce::File> Crate::keptRecords() const
{
    const juce::ScopedLock sl (lock);
    juce::Array<juce::File> out;
    for (auto& r : records) if (kept.contains (r.getFileName())) out.add (r);
    return out;
}

void Crate::setFast (bool b)                    { fast.store (b); saveState(); notifyChange(); }

void Crate::requestFile (const juce::File& f, const juce::String& name)
{
    { const juce::ScopedLock sl (lock); pendingFile = f; pendingName = name; }
    notify();
}

void Crate::setAutoDig (bool b)                 { autoDig.store (b); saveState(); notify(); }
void Crate::setFilters (const DigFilters& f)    { const juce::ScopedLock sl (lock); filters = f; }
juce::String Crate::lastMessage() const         { const juce::ScopedLock sl (lock); return message; }
juce::String Crate::lastErrorDetail() const     { const juce::ScopedLock sl (lock); return errorDetail; }

double Crate::digProgress() const
{
    if (! digging.load()) return 0.0;
    const double el = (juce::Time::getMillisecondCounterHiRes() - digStartMs.load()) / 1000.0;
    return juce::jlimit (0.0, 0.97, el / juce::jmax (30.0, expectedSec.load()));
}

void Crate::run()
{
    // avanzi di lavori interrotti
    for (auto& d : renderFolder().findChildFiles (juce::File::findDirectories, false, "*.parziale")) d.deleteRecursively();

    while (! threadShouldExit())
    {
        juce::File userFile; juce::String userName;
        { const juce::ScopedLock sl (lock); userFile = pendingFile; userName = pendingName; pendingFile = juce::File(); }
        const bool isUser = userFile != juce::File();
        if (! isUser)
        {
            wait (2500);
            if (threadShouldExit()) break;
            { const juce::ScopedLock sl (lock); if (pendingFile != juce::File()) continue; }
            if (! autoDig.load() || ! engineLooksValid() || numReady() >= kReadyTarget) continue;
        }
        if (! engineLooksValid()) continue;

        auto e = getEngineFolder();
        DigFilters f;
        { const juce::ScopedLock sl (lock); f = filters; }
        juce::StringArray cmd;
        cmd.add (e.getChildFile ("venv").getChildFile ("bin").getChildFile ("python").getFullPathName());
        cmd.add (e.getChildFile ("motore.py").getFullPathName());
        cmd.add ("--out"); cmd.add (e.getFullPathName());
        if (fast.load()) cmd.add ("--fast");
        if (isUser)
        {
            cmd.add ("--file"); cmd.add (userFile.getFullPathName());
            cmd.add ("--veloce");
            cmd.add ("--cartella"); cmd.add (userName);
        }
        else
        {
            cmd.add ("--random");
            {
                // il catalogo dello scanner, se c'è (il motore funziona anche senza)
                const auto cat = e.getChildFile ("catalogo_path.txt").loadFileAsString().trim();
                if (cat.isNotEmpty() && juce::File::isAbsolutePath (cat) && juce::File (cat).existsAsFile()) { cmd.add ("--catalogo"); cmd.add (cat); }
            }
            if (f.useBpm && f.bpm > 40.0)
            {
                cmd.add ("--bpm");
                cmd.add (juce::String (f.bpm - f.bpmRange, 1));
                cmd.add (juce::String (f.bpm + f.bpmRange, 1));
            }
            if (f.camelot.isNotEmpty()) { cmd.add ("--camelot"); cmd.add (f.camelot); }
            if (f.source.isNotEmpty())  { cmd.add ("--contiene"); cmd.add (f.source); }
            if (f.era.isNotEmpty())     { cmd.add ("--anno"); cmd.add (f.era); }
        }

        // sul T7 (exFAT) macOS crea file nascosti "._qualcosa" accanto ai file veri: dentro il venv di Python
        // fanno fallire l'avvio (site.py li legge come .pth). Si tolgono prima di ogni lancio.
        for (auto& x : e.getChildFile ("venv").findChildFiles (juce::File::findFiles, true, "._*"))
            x.deleteFile();
        for (auto& x : e.findChildFiles (juce::File::findFiles, false, "._*"))
            x.deleteFile();

        juce::ChildProcess proc;
        if (! proc.start (cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
        {
            { const juce::ScopedLock sl (lock); message = "engine did not start"; }
            notifyChange();
            wait (15000);
            continue;
        }
        digging.store (true);
        yours.store (isUser);
        digStartMs.store (juce::Time::getMillisecondCounterHiRes());
        notifyChange();

        juce::String output;
        bool interrupted = false;
        while (proc.isRunning() && ! threadShouldExit())
        {
            char buf[512];
            const int n = proc.readProcessOutput (buf, sizeof (buf) - 1);
            if (n > 0) { buf[n] = 0; output += juce::String::fromUTF8 (buf, n); }
            else wait (300);
            if (! isUser)
            {
                // hai scelto un disco con LOAD: quello in sottofondo si ferma, il tuo passa davanti
                const juce::ScopedLock sl (lock);
                if (pendingFile != juce::File()) { interrupted = true; break; }
            }
        }
        if (threadShouldExit() || interrupted)
        {
            proc.kill();
            digging.store (false); yours.store (false);
            for (auto& d : renderFolder().findChildFiles (juce::File::findDirectories, false, "*.parziale")) d.deleteRecursively();
            notifyChange();
            if (threadShouldExit()) break;
            continue;
        }
        output += proc.readAllProcessOutput();
        const auto code = proc.getExitCode();
        const double took = (juce::Time::getMillisecondCounterHiRes() - digStartMs.load()) / 1000.0;
        digging.store (false); yours.store (false);
        if (code == 0 && took > 10.0 && ! isUser) expectedSec.store (0.5 * expectedSec.load() + 0.5 * took);
        {
            const juce::ScopedLock sl (lock);
            if (code == 0) { message = {}; errorDetail = {}; }
            else
            {
                auto lines = juce::StringArray::fromLines (output.trim());
                lines.removeEmptyStrings();
                while (lines.size() > 14) lines.remove (0);
                errorDetail = lines.joinIntoString ("\n");
                message = lines.isEmpty() ? juce::String ("the engine stopped (code " + juce::String ((int) code) + ")") : lines[lines.size() - 1];
                e.getChildFile ("ultimo_errore.txt").replaceWithText (juce::Time::getCurrentTime().toString (true, true) + "\n" + juce::String (cmd.joinIntoString (" ")) + "\n\n" + output);
            }
        }
        rescan();
        if (code != 0 && ! isUser) wait (20000);      // se il motore dà errore non si insiste a raffica
    }
}
