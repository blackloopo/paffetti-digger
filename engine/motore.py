#!/usr/bin/env python3
"""
Paffetti Digger - Motore (versione 2)

Pesca un disco dal catalogo dello scanner (o un file preciso), prende una finestra di ~30 secondi,
la separa in 4 stem (drums, bass, vocals, other) con Demucs, ricava la griglia delle battute
precisa dentro la finestra e propone gli 8 pad (loop di lunghezze diverse dagli stem che suonano).

Scrive tutto in <out>/render/<nome disco>/ : vocals.wav drums.wav bass.wav other.wav info.json

Questo file lo aggiorna da solo il plugin quando ne porta una versione nuova
(la vecchia resta accanto come motore_vecchio.py).

Dalla versione 3 il catalogo dello scanner non è più necessario: se manca, il motore pesca
direttamente dalle cartelle della musica (PROMOS! e HYPE sui dischi collegati, oppure quelle
scritte una per riga in sorgenti.txt accanto al motore) e misura da solo BPM e tonalità.

Dalla versione 4: la separazione usa tutti i core e, se va, la scheda grafica del Mac (MPS);
--veloce scrive subito il disco col brano intero (suonabile in pochi secondi) e poi aggiunge gli stem;
--fast usa un modello solo (htdemucs) invece dei quattro di htdemucs_ft: circa 4 volte più veloce.

Uso (lo lancia il plugin, ma gira anche da solo):
  python motore.py --random
  python motore.py --random --bpm 118 130 --camelot 8A --contiene "PROMOS!" --anno 2021
  python motore.py --file "/percorso/disco.wav"
  python motore.py --autotest
"""
PD_MOTORE_VERSIONE = 4

import os, sys, json, time, random, argparse, sqlite3, tempfile, shutil, subprocess, warnings
for _v in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "VECLIB_MAXIMUM_THREADS", "NUMBA_NUM_THREADS"):
    os.environ.setdefault(_v, "1")
warnings.filterwarnings("ignore")

QUI = os.path.dirname(os.path.abspath(__file__))
SR = 44100
FINESTRA_SEC = 30.0
MODELLO = "htdemucs_ft"      # il modello più pulito, quello scelto da Riccardo
STEM = ["drums", "bass", "vocals", "other"]


class Errore(Exception):
    pass


# =========================================================================== catalogo
def trova_catalogo(indicato=None):
    if indicato and os.path.exists(indicato):
        return indicato
    puntatore = os.path.join(QUI, "catalogo_path.txt")
    if os.path.exists(puntatore):
        with open(puntatore, encoding="utf-8") as f:
            p = f.read().strip().strip('"')
        if p and os.path.exists(p):
            return p
    for c in (os.path.join(QUI, "catalogo.sqlite"),
              os.path.join(os.path.dirname(QUI), "Paffetti Digger", "catalogo.sqlite")):
        if os.path.exists(c):
            return os.path.abspath(c)
    return None


def nome_cartella(nome):
    return "".join(c if c.isalnum() or c in " -_" else "_" for c in nome)[:80].strip()


def pesca_disco(catalogo, out_base, bpm_min=None, bpm_max=None, camelot=None, contiene=None, anno=None):
    con = sqlite3.connect(catalogo)
    q = "SELECT percorso, nome, bpm, camelot, beats, durata FROM tracce WHERE errore IS NULL AND bpm IS NOT NULL"
    par = []
    if bpm_min is not None and bpm_max is not None:
        # lo scanner a volte legge il tempo doppio o dimezzato: si accettano anche quelli
        q += " AND ((bpm BETWEEN ? AND ?) OR (bpm*2 BETWEEN ? AND ?) OR (bpm/2 BETWEEN ? AND ?))"
        par += [bpm_min, bpm_max] * 3
    if camelot:
        q += " AND camelot = ?"; par.append(camelot)
    for c in (contiene or []):
        q += " AND percorso LIKE ?"; par.append("%" + c + "%")
    q += " ORDER BY RANDOM() LIMIT 400"
    righe = con.execute(q, par).fetchall()
    con.close()
    fatti = set()
    rd = os.path.join(out_base, "render")
    if os.path.isdir(rd):
        fatti = set(os.listdir(rd))
    for r in righe:
        percorso = r[0]
        if nome_cartella(r[1]) in fatti:
            continue                                # già preparato: se ne cerca un altro
        if not os.path.exists(percorso):
            continue                                # disco esterno non collegato o file spostato
        if anno:
            try:
                if time.localtime(os.path.getmtime(percorso)).tm_year != int(anno):
                    continue
            except (OSError, ValueError):
                continue
        return {"percorso": percorso, "nome": r[1], "bpm": r[2], "camelot": r[3],
                "beats": json.loads(r[4]) if r[4] else [], "durata": r[5]}
    return None


# =========================================================================== senza catalogo
ESTENSIONI = (".wav", ".aif", ".aiff", ".mp3", ".flac", ".m4a", ".ogg")
NOMI_CARTELLE = ("PROMOS!", "HYPE")


def cartelle_musica():
    """Le cartelle da cui pescare: quelle in sorgenti.txt, altrimenti PROMOS! e HYPE sui dischi collegati."""
    out = []
    f = os.path.join(QUI, "sorgenti.txt")
    if os.path.exists(f):
        with open(f, encoding="utf-8") as fp:
            out = [r.strip().strip('"') for r in fp if r.strip() and os.path.isdir(r.strip().strip('"'))]
    if out:
        return out
    radici = [os.path.join("/Volumes", v) for v in (os.listdir("/Volumes") if os.path.isdir("/Volumes") else [])]
    # la cartella utente non si guarda: da dentro Live macOS chiederebbe permessi per Scrivania e Documenti
    for r in radici:
        try:
            livello1 = [os.path.join(r, x) for x in os.listdir(r)]
        except OSError:
            continue
        for d in livello1:
            if not os.path.isdir(d): continue
            if os.path.basename(d) in NOMI_CARTELLE:
                out.append(d); continue
            try:
                for x in os.listdir(d):
                    if x in NOMI_CARTELLE and os.path.isdir(os.path.join(d, x)):
                        out.append(os.path.join(d, x))
            except OSError:
                pass
    return out


def elenco_brani(cartelle):
    """Tutti i file audio delle cartelle, con l'anno del file. Tenuto in elenco_brani.json per un giorno."""
    cache = os.path.join(QUI, "elenco_brani.json")
    try:
        with open(cache) as fp:
            c = json.load(fp)
        if c.get("cartelle") == cartelle and time.time() - c.get("quando", 0) < 86400 and c.get("brani"):
            return c["brani"]
    except Exception:
        pass
    brani = []
    for base in cartelle:
        for radice, dirs, files in os.walk(base):
            dirs[:] = [d for d in dirs if not d.startswith(".")]
            for f in files:
                if f.startswith(".") or not f.lower().endswith(ESTENSIONI):
                    continue
                pp = os.path.join(radice, f)
                try:
                    st = os.stat(pp)
                except OSError:
                    continue
                if st.st_size < 500000:
                    continue                    # troppo piccolo per essere un brano
                brani.append([pp, time.localtime(st.st_mtime).tm_year])
    try:
        with open(cache, "w") as fp:
            json.dump({"cartelle": cartelle, "quando": time.time(), "brani": brani}, fp)
    except OSError:
        pass
    return brani


_PROFILO_MAG = [6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88]
_PROFILO_MIN = [6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17]
_CAMELOT_MAG = {0: "8B", 7: "9B", 2: "10B", 9: "11B", 4: "12B", 11: "1B", 6: "2B", 1: "3B", 8: "4B", 3: "5B", 10: "6B", 5: "7B"}
_CAMELOT_MIN = {9: "8A", 4: "9A", 11: "10A", 6: "11A", 1: "12A", 8: "1A", 3: "2A", 10: "3A", 5: "4A", 0: "5A", 7: "6A", 2: "7A"}


def tonalita(y, sr):
    """Tonalità (Krumhansl) in notazione Camelot."""
    import numpy as np, librosa
    c = librosa.feature.chroma_cqt(y=y, sr=sr).mean(axis=1)
    best = (-2, None)
    for k in range(12):
        for prof, tab in ((_PROFILO_MAG, _CAMELOT_MAG), (_PROFILO_MIN, _CAMELOT_MIN)):
            r = np.corrcoef(c, np.roll(prof, k))[0, 1]
            if r > best[0]:
                best = (r, tab[k])
    return best[1]


def tempo_rapido(y, sr):
    import numpy as np, librosa
    env = librosa.onset.onset_strength(y=y, sr=sr)
    return normalizza_tempo(float(np.atleast_1d(librosa.feature.tempo(onset_envelope=env, sr=sr, start_bpm=122.0))[0]))


def pesca_da_cartelle(out_base, bpm_min=None, bpm_max=None, camelot=None, contiene=None, anno=None, tentativi=40):
    import librosa
    cartelle = cartelle_musica()
    if not cartelle:
        raise Errore("no catalog and no music folders found (PROMOS! / HYPE): is the music disk connected?")
    brani = elenco_brani(cartelle)
    if contiene:
        brani = [b for b in brani if all(c.lower() in b[0].lower() for c in contiene)]
    if anno:
        brani = [b for b in brani if str(b[1]) == str(anno)]
    if not brani:
        raise Errore("no track in the music folders matches the filters")
    fatti = set(os.listdir(os.path.join(out_base, "render"))) if os.path.isdir(os.path.join(out_base, "render")) else set()
    random.shuffle(brani)
    for percorso, _ in brani[:tentativi]:
        nome = os.path.splitext(os.path.basename(percorso))[0]
        if nome_cartella(nome) in fatti or not os.path.exists(percorso):
            continue
        try:
            dur = librosa.get_duration(path=percorso)
        except Exception:
            continue
        if dur < 60:
            continue
        inizio = random.uniform(0.22, 0.58) * (dur - FINESTRA_SEC)
        try:
            y, sr = librosa.load(percorso, sr=22050, mono=True, offset=inizio, duration=FINESTRA_SEC)
        except Exception:
            continue
        if len(y) < sr * 20:
            continue
        bpm = tempo_rapido(y, sr)
        if bpm_min is not None and bpm_max is not None and not (bpm_min <= bpm <= bpm_max):
            continue
        cam = tonalita(y, sr)
        if camelot and cam != camelot:
            continue
        return {"percorso": percorso, "nome": nome, "bpm": round(bpm, 2), "camelot": cam,
                "beats": [], "durata": dur, "inizio": inizio}
    raise Errore("no record matched the filters in %d tries: try wider filters" % tentativi)


def info_da_file(percorso):
    import librosa
    return {"percorso": percorso, "nome": os.path.splitext(os.path.basename(percorso))[0],
            "bpm": None, "camelot": None, "beats": [], "durata": librosa.get_duration(path=percorso)}


# =========================================================================== audio
def carica_finestra(percorso, inizio, durata):
    import numpy as np, librosa
    try:
        y, _ = librosa.load(percorso, sr=SR, mono=False, offset=inizio, duration=durata)
    except Exception:
        if not shutil.which("afconvert"):
            raise
        tmp = tempfile.NamedTemporaryFile(suffix=".wav", delete=False).name
        try:
            subprocess.run(["afconvert", "-f", "WAVE", "-d", "LEI16", percorso, tmp], check=True, capture_output=True, timeout=180)
            y, _ = librosa.load(tmp, sr=SR, mono=False, offset=inizio, duration=durata)
        finally:
            try: os.remove(tmp)
            except OSError: pass
    if y.ndim == 1:
        y = np.stack([y, y])
    return np.ascontiguousarray(y, dtype=np.float32)


def separa_demucs(wav_in, out_dir, modello=MODELLO):
    """Separa in 4 stem. Prova la scheda grafica (MPS); se non va, usa tutti i core del processore.
    Il dispositivo che funziona viene ricordato in dispositivo.txt."""
    env = dict(os.environ)
    core = str(os.cpu_count() or 8)
    for v in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "VECLIB_MAXIMUM_THREADS", "NUMBA_NUM_THREADS"):
        env[v] = core                       # la separazione deve usare tutti i core (prima ne usava uno solo)
    env["PYTORCH_ENABLE_MPS_FALLBACK"] = "1"
    memo = os.path.join(QUI, "dispositivo.txt")
    try:
        with open(memo) as fp:
            prima = fp.read().strip()
    except OSError:
        prima = ""
    dispositivi = ["cpu"] if prima == "cpu" else (["mps", "cpu"] if sys.platform == "darwin" else ["cpu"])
    errore = ""
    for d in dispositivi:
        cmd = [sys.executable, "-m", "demucs", "-n", modello, "-d", d, "-j", "1", "--out", out_dir, wav_in]
        t = time.time()
        p = subprocess.run(cmd, capture_output=True, text=True, env=env)
        base = os.path.splitext(os.path.basename(wav_in))[0]
        cartella = os.path.join(out_dir, modello, base)
        out = {s: os.path.join(cartella, s + ".wav") for s in STEM if os.path.exists(os.path.join(cartella, s + ".wav"))}
        if p.returncode == 0 and len(out) == 4:
            try:
                with open(memo, "w") as fp:
                    fp.write(d)
            except OSError:
                pass
            print(f"  stems on {d} in {time.time() - t:.0f}s", flush=True)
            return out
        errore = " | ".join((p.stderr or p.stdout or "").strip().splitlines()[-3:])
        print(f"  separation on {d} failed, trying the next way", flush=True)
    raise Errore("Demucs failed: " + errore)


# =========================================================================== griglia
def normalizza_tempo(t):
    while t < 80: t *= 2
    while t > 165: t /= 2
    return t


def griglia(colpi, armonia, sr, bpm_catalogo=None, primo_battito=None):
    """Battiti regolari dentro la finestra, con tempo e fase precisi.
    colpi: audio da cui leggere i colpi (lo stem della batteria, se c'è); armonia: audio per capire dove inizia la battuta.
    Il primo battito restituito è (per quanto si può stimare) l'inizio di una battuta."""
    import numpy as np, librosa
    hop = 128
    fps = sr / hop
    S = np.abs(librosa.stft(colpi, n_fft=1024, hop_length=hop))
    freqs = librosa.fft_frequencies(sr=sr, n_fft=1024)
    low = S[freqs < 150].sum(axis=0)
    on_low = np.maximum(0, np.diff(np.log1p(low * 10), prepend=0))
    on_all = librosa.onset.onset_strength(y=colpi, sr=sr, hop_length=hop, n_fft=1024)
    n = min(len(on_low), len(on_all))
    env = on_low[:n] / (on_low[:n].max() + 1e-9) + 0.3 * on_all[:n] / (on_all[:n].max() + 1e-9)

    guess = librosa.feature.tempo(onset_envelope=env, sr=sr, hop_length=hop,
                                  start_bpm=normalizza_tempo(bpm_catalogo) if bpm_catalogo else 122.0)[0]
    guess = normalizza_tempo(float(guess))
    if bpm_catalogo:
        bc = normalizza_tempo(float(bpm_catalogo))
        if abs(bc - guess) < 4: guess = (guess + bc) / 2

    # 1) periodo e fase che fanno cadere più colpi sulla griglia
    dur = len(colpi) / sr
    def cerca(bpms, fasi_di):
        migliore = (-1, guess, 0.0)
        for bpm in bpms:
            per = 60.0 / bpm
            k = np.arange(0, int(dur / per) - 1)
            fasi = fasi_di(per)
            pos = ((fasi[:, None] + k[None, :] * per) * fps).astype(int)       # tutte le fasi insieme
            pos = np.minimum(pos, n - 1)
            sc = env[pos].mean(axis=1)
            i = int(np.argmax(sc))
            if sc[i] > migliore[0]:
                migliore = (float(sc[i]), float(bpm), float(fasi[i]))
        return migliore
    # prima grossa, poi fine attorno al migliore
    _, b0, f0 = cerca(np.arange(guess - 2.0, guess + 2.0001, 0.1), lambda per: np.arange(0, per, 0.008))
    _, bpm, fase = cerca(np.arange(b0 - 0.12, b0 + 0.1201, 0.01), lambda per: (np.arange(f0 - 0.012, f0 + 0.0121, 0.002)) % per)
    per = 60.0 / bpm

    # 2) rifinitura al millisecondo sull'attacco vero dei colpi (inviluppo a 2 ms, non a finestre lunghe)
    a = np.abs(colpi)
    w = max(1, int(sr * 0.002))
    inv = np.convolve(a, np.ones(w) / w, mode="same")
    scarti = []
    for b in np.arange(fase, dur - per, per):
        i0, i1 = int((b - 0.04) * sr), int((b + 0.04) * sr)
        if i0 < 0 or i1 >= len(inv): continue
        seg = inv[i0:i1]
        pk = seg.max()
        if pk < 1e-4 or pk < np.median(inv) * 3: continue
        j = int(np.argmax(seg >= pk * 0.3))
        scarti.append((i0 + j) / sr - b)
    if len(scarti) >= 8:
        fase += float(np.median(scarti))
    while fase < 0: fase += per
    while fase >= per: fase -= per
    beats = np.arange(fase, dur - 0.01, per)

    # 3) inizio di battuta: dove cambia l'armonia (media su ogni battito) e dove picchiano i colpi più forti
    C = librosa.feature.chroma_stft(y=armonia, sr=sr, hop_length=512)
    fr = (beats * sr / 512).astype(int).clip(0, C.shape[1] - 1)
    cb = librosa.util.sync(C, list(fr), aggregate=np.mean)[:, 1:]     # colonna j = media sul battito j
    cambio = np.r_[0.0, np.linalg.norm(np.diff(cb, axis=1), axis=0)]
    m = min(len(cambio), len(beats))
    forza = env[(beats[:m] * fps).astype(int).clip(0, n - 1)]
    punteggi = [cambio[k:m:4].mean() / (cambio[:m].mean() + 1e-9) + 0.2 * forza[k::4].mean() / (forza.mean() + 1e-9) for k in range(4)]
    k = int(np.argmax(punteggi))
    if primo_battito is not None:
        # la prima griglia (fatta sul brano intero) ha già deciso dove inizia la battuta: si resta lì
        k = int(np.argmin(np.abs(beats[:4] - primo_battito))) if len(beats) >= 4 else 0
    beats = beats[k:]
    return float(bpm), [round(float(x), 5) for x in beats]


# =========================================================================== pad proposti
def proponi_pad(stems, beats, sr):
    """8 loop: FULL 4 battute, VOX 1 e 2, MUSIC 1 e 2, DRUMS 1 e 2, BASS 2. Stem vuoti: sostituiti."""
    import numpy as np
    nbeat = len(beats)
    nbar = max(1, (nbeat - 1) // 4)
    def bar_rms(y):
        out = []
        for b in range(nbar):
            a, e = int(beats[b * 4] * sr), int(beats[min(nbeat - 1, b * 4 + 4)] * sr)
            seg = y[a:e]
            out.append(float(np.sqrt(np.mean(seg ** 2))) if len(seg) else 0.0)
        return np.array(out)
    energia = {s: bar_rms(stems[s]) for s in stems}
    mix = sum(stems.values())
    e_mix = bar_rms(mix)
    soglia = max(1e-4, float(e_mix.mean()) * 0.12)
    vivo = {s: float(np.median(energia[s])) > soglia * 0.5 or float(energia[s].max()) > soglia * 2 for s in energia}

    usati = set()
    def migliore(s, lunghezza_bar):
        en = energia.get(s, e_mix)
        cand = []
        for b in range(0, max(1, nbar - lunghezza_bar + 1)):
            if lunghezza_bar >= 2 and b % 2: continue
            fine = min(nbar, b + lunghezza_bar)
            seg = en[b:fine]
            if len(seg) == 0: continue
            cand.append((float(seg.min()) * 0.6 + float(seg.mean()) * 0.4, b))
        cand.sort(reverse=True)
        for _, b in cand:
            if (s, b) not in usati:
                usati.add((s, b)); return b
        return cand[0][1] if cand else 0

    nomi = {"vocals": "vocals", "other": "other", "drums": "drums", "bass": "bass"}
    def scegli(s, riserva):
        return s if vivo.get(s, False) else (riserva if vivo.get(riserva, False) else "full")
    piano = [("full", 4), (scegli("vocals", "other"), 1), (scegli("vocals", "other"), 2), (scegli("other", "vocals"), 1),
             (scegli("other", "vocals"), 2), (scegli("drums", "other"), 1), (scegli("drums", "other"), 2), (scegli("bass", "other"), 2)]
    pad = []
    for s, bars in piano:
        bars = min(bars, nbar)
        b = migliore(s if s != "full" else "__mix__", bars) if s != "full" else 0
        if s == "full":
            # FULL: le 4 battute dove suonano più stem insieme
            best, bb = -1, 0
            for c in range(0, max(1, nbar - bars + 1), 2):
                v = sum(float(energia[x][c:c + bars].min()) / (float(energia[x].max()) + 1e-9) for x in energia)
                if v > best: best, bb = v, c
            b = bb
        pad.append({"stem": nomi.get(s, "full"), "start": int(b * 4), "beats": int(bars * 4)})
    return pad, {s: bool(v) for s, v in vivo.items()}


# =========================================================================== rendi
def pad_veloci(beats):
    """Pad per il disco suonabile subito (ancora senza stem): tutti FULL, lunghezze e punti diversi."""
    nbar = max(1, (len(beats) - 1) // 4)
    piano = [(0, 4), (0, 1), (1, 1), (2, 1), (2, 2), (4, 2), (5, 1), (6, 1)]
    out = []
    for b, l in piano:
        l = min(l, nbar); b = min(b, max(0, nbar - l))
        out.append({"stem": "full", "start": b * 4, "beats": l * 4})
    return out


def scrivi_json(percorso, dati):
    tmp = percorso + ".tmp"
    with open(tmp, "w") as fp:
        json.dump(dati, fp, indent=1)
    os.replace(tmp, percorso)              # il plugin non legge mai un info.json scritto a metà


def rendi(disco, out_base, verbose=True, veloce=False, fast=False, cartella=None):
    import numpy as np, soundfile as sf, librosa
    t0 = time.time()
    dur = float(disco.get("durata") or 0) or librosa.get_duration(path=disco["percorso"])
    if disco.get("inizio") is not None:
        inizio = float(disco["inizio"])
    elif dur < FINESTRA_SEC + 2:
        inizio = 0.0
    else:
        inizio = random.uniform(0.22, 0.58) * (dur - FINESTRA_SEC)
    nome = disco["nome"]
    dest = os.path.join(out_base, "render", cartella or nome_cartella(nome))
    tmp = tempfile.mkdtemp(prefix="digmot_")
    lavoro = dest + ".parziale"
    modello = "htdemucs" if fast else MODELLO
    r = lambda x: librosa.resample(x, orig_sr=SR, target_sr=22050)
    base = {"versione_motore": PD_MOTORE_VERSIONE, "nome": nome, "percorso": disco["percorso"],
            "bpm_catalogo": disco.get("bpm"), "camelot": disco.get("camelot"),
            "inizio": round(inizio, 3), "durata_brano": round(dur, 2), "modello": modello}
    try:
        y = carica_finestra(disco["percorso"], inizio, FINESTRA_SEC)
        mono = librosa.to_mono(y)
        mix_wav = os.path.join(tmp, "mix.wav")
        sf.write(mix_wav, y.T, SR)
        if base["camelot"] is None:
            base["camelot"] = tonalita(r(mono), 22050)

        primo = None
        if veloce:
            # ---- subito: il brano intero, a tempo, suonabile mentre si separano gli stem
            bpm0, beats0 = griglia(r(mono), r(mono), 22050, disco.get("bpm"))
            primo = beats0[0] if beats0 else None
            shutil.rmtree(dest, ignore_errors=True)
            os.makedirs(dest, exist_ok=True)
            shutil.copy(mix_wav, os.path.join(dest, "mix.wav"))
            scrivi_json(os.path.join(dest, "info.json"), dict(base, bpm=round(bpm0, 3), beats=beats0, pads=pad_veloci(beats0),
                                                              solo_mix=True, secondi=round(time.time() - t0, 1)))
            print(f"  PLAYABLE in {time.time() - t0:.1f}s, now separating the stems...", flush=True)

        if verbose: print(f"  window {inizio:.1f}s, separating stems ({modello})...", flush=True)
        stem_f = separa_demucs(mix_wav, tmp, modello)
        stems_mono = {s: librosa.to_mono(sf.read(f, dtype="float32")[0].T) for s, f in stem_f.items()}
        tamburi = stems_mono.get("drums")
        if tamburi is None or float(np.sqrt(np.mean(tamburi ** 2))) < float(np.sqrt(np.mean(mono ** 2))) * 0.08:
            tamburi = mono                                   # niente batteria: si ascolta tutto il mix
        armonia = stems_mono.get("other", mono) + stems_mono.get("bass", 0 * mono)
        bpm, beats = griglia(r(tamburi), r(armonia), 22050, disco.get("bpm"), primo)
        pad, vivi = proponi_pad(stems_mono, beats, SR)
        info = dict(base, bpm=round(bpm, 3), beats=beats, pads=pad, stem_presenti=vivi, secondi=round(time.time() - t0, 1))

        if veloce and os.path.isdir(dest):
            # ---- gli stem si aggiungono al disco già aperto: prima i file, poi info.json
            for s, f in stem_f.items():
                shutil.copy(f, os.path.join(dest, s + ".wav.tmp"))
                os.replace(os.path.join(dest, s + ".wav.tmp"), os.path.join(dest, s + ".wav"))
            scrivi_json(os.path.join(dest, "info.json"), info)
            try: os.remove(os.path.join(dest, "mix.wav"))
            except OSError: pass
        else:
            shutil.rmtree(lavoro, ignore_errors=True)
            os.makedirs(lavoro, exist_ok=True)
            for s, f in stem_f.items():
                shutil.copy(f, os.path.join(lavoro, s + ".wav"))
            scrivi_json(os.path.join(lavoro, "info.json"), info)
            # la cartella compare col suo nome solo quando è completa: il plugin non vede mai un disco a metà
            shutil.rmtree(dest, ignore_errors=True)
            os.rename(lavoro, dest)
        if verbose:
            print(f"  DONE in {info['secondi']}s - {bpm:.2f} BPM - {len(beats)} beats - {dest}", flush=True)
        return info
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
        shutil.rmtree(lavoro, ignore_errors=True)


def autotest(out_base):
    print("=== AUTOTEST MOTORE v%d ===" % PD_MOTORE_VERSIONE, flush=True)
    import numpy, librosa
    import torch, demucs
    print(f"numpy {numpy.__version__}, torch {torch.__version__}, librosa {librosa.__version__}")
    cat = trova_catalogo()
    print("catalogo:", cat or "none (picking from the music folders)")
    print("cartelle:", cartelle_musica())
    d = pesca_disco(cat, out_base) if cat else pesca_da_cartelle(out_base)
    if not d:
        print("nessun disco trovato (il disco esterno è collegato?)"); return 1
    print("disco:", d["nome"])
    rendi(d, out_base)
    print("TUTTO OK")
    return 0


def main():
    ap = argparse.ArgumentParser(description="Paffetti Digger - Motore v%d" % PD_MOTORE_VERSIONE)
    ap.add_argument("--file")
    ap.add_argument("--random", action="store_true")
    ap.add_argument("--bpm", nargs=2, type=float, metavar=("MIN", "MAX"))
    ap.add_argument("--camelot")
    ap.add_argument("--contiene", action="append", help="pezzo di percorso, es. PROMOS!")
    ap.add_argument("--anno", help="anno del file, es. 2021")
    ap.add_argument("--catalogo")
    ap.add_argument("--out", default=QUI)
    ap.add_argument("--autotest", action="store_true")
    ap.add_argument("--veloce", action="store_true", help="scrive subito il disco col brano intero, poi gli stem")
    ap.add_argument("--fast", action="store_true", help="modello più veloce (htdemucs), un po' meno pulito")
    ap.add_argument("--cartella", help="nome della cartella in render/ (lo sceglie il plugin)")
    args = ap.parse_args()
    try:
        if args.autotest:
            sys.exit(autotest(args.out))
        if args.file:
            disco = info_da_file(args.file)
            if disco["durata"] > FINESTRA_SEC + 2:
                disco["inizio"] = 0.3 * (disco["durata"] - FINESTRA_SEC)
        else:
            cat = trova_catalogo(args.catalogo)
            bpm = args.bpm or (None, None)
            disco = pesca_disco(cat, args.out, bpm[0], bpm[1], args.camelot, args.contiene, args.anno) if cat else None
            if not disco:
                # niente catalogo (o nessun risultato): si pesca direttamente dalle cartelle della musica
                disco = pesca_da_cartelle(args.out, bpm[0], bpm[1], args.camelot, args.contiene, args.anno)
        print(f"Record: {disco['nome']}", flush=True)
        rendi(disco, args.out, veloce=args.veloce, fast=args.fast, cartella=args.cartella)
    except Errore as e:
        print("ERROR: " + str(e), flush=True)
        sys.exit(2)
    except Exception as e:
        print("ERROR: " + type(e).__name__ + ": " + str(e)[:200], flush=True)
        sys.exit(3)


if __name__ == "__main__":
    main()
