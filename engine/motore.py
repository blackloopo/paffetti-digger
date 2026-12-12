#!/usr/bin/env python3
"""
Paffetti Digger - Motore (versione 2)

Pesca un disco dal catalogo dello scanner (o un file preciso), prende una finestra di ~30 secondi,
la separa in 4 stem (drums, bass, vocals, other) con Demucs, ricava la griglia delle battute
precisa dentro la finestra e propone gli 8 pad (loop di lunghezze diverse dagli stem che suonano).

Scrive tutto in <out>/render/<nome disco>/ : vocals.wav drums.wav bass.wav other.wav info.json

Questo file lo aggiorna da solo il plugin quando ne porta una versione nuova
(la vecchia resta accanto come motore_vecchio.py).

Uso (lo lancia il plugin, ma gira anche da solo):
  python motore.py --random
  python motore.py --random --bpm 118 130 --camelot 8A --contiene "PROMOS!" --anno 2021
  python motore.py --file "/percorso/disco.wav"
  python motore.py --autotest
"""
PD_MOTORE_VERSIONE = 2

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


def separa_demucs(wav_in, out_dir):
    cmd = [sys.executable, "-m", "demucs", "-n", MODELLO, "-d", "cpu", "--out", out_dir, wav_in]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        coda = (p.stderr or p.stdout or "").strip().splitlines()[-3:]
        raise Errore("Demucs failed: " + " | ".join(coda))
    base = os.path.splitext(os.path.basename(wav_in))[0]
    cartella = os.path.join(out_dir, MODELLO, base)
    return {s: os.path.join(cartella, s + ".wav") for s in STEM if os.path.exists(os.path.join(cartella, s + ".wav"))}


# =========================================================================== griglia
def normalizza_tempo(t):
    while t < 80: t *= 2
    while t > 165: t /= 2
    return t


def griglia(colpi, armonia, sr, bpm_catalogo=None):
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
    best = (-1, guess, 0.0)
    for bpm in np.arange(guess - 2.0, guess + 2.0001, 0.02):
        per = 60.0 / bpm
        k = np.arange(0, int(dur / per) - 1)
        for f in np.arange(0, per, 0.004):
            pos = ((f + k * per) * fps).astype(int)
            pos = pos[pos < n]
            sc = env[pos].sum() / max(1, len(pos))
            if sc > best[0]:
                best = (sc, bpm, f)
    _, bpm, fase = best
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
def rendi(disco, out_base, verbose=True):
    import numpy as np, soundfile as sf, librosa
    t0 = time.time()
    dur = float(disco.get("durata") or 0) or librosa.get_duration(path=disco["percorso"])
    if dur < FINESTRA_SEC + 2:
        inizio = 0.0
    else:
        inizio = random.uniform(0.22, 0.58) * (dur - FINESTRA_SEC)
    nome = disco["nome"]
    dest = os.path.join(out_base, "render", nome_cartella(nome))
    tmp = tempfile.mkdtemp(prefix="digmot_")
    lavoro = dest + ".parziale"
    try:
        y = carica_finestra(disco["percorso"], inizio, FINESTRA_SEC)
        mix_wav = os.path.join(tmp, "mix.wav")
        sf.write(mix_wav, y.T, SR)
        if verbose: print(f"  window {inizio:.1f}s, separating stems...", flush=True)
        stem_f = separa_demucs(mix_wav, tmp)
        if len(stem_f) < 4:
            raise Errore("Demucs produced only: " + ", ".join(stem_f))

        stems_mono = {s: librosa.to_mono(sf.read(f, dtype="float32")[0].T) for s, f in stem_f.items()}
        mono = librosa.to_mono(y)
        tamburi = stems_mono.get("drums")
        if tamburi is None or float(np.sqrt(np.mean(tamburi ** 2))) < float(np.sqrt(np.mean(mono ** 2))) * 0.08:
            tamburi = mono                                   # niente batteria: si ascolta tutto il mix
        armonia = stems_mono.get("other", mono) + stems_mono.get("bass", 0 * mono)
        r = lambda x: librosa.resample(x, orig_sr=SR, target_sr=22050)
        bpm, beats = griglia(r(tamburi), r(armonia), 22050, disco.get("bpm"))
        pad, vivi = proponi_pad(stems_mono, beats, SR)

        shutil.rmtree(lavoro, ignore_errors=True)
        os.makedirs(lavoro, exist_ok=True)
        for s, f in stem_f.items():
            shutil.copy(f, os.path.join(lavoro, s + ".wav"))
        info = {"versione_motore": PD_MOTORE_VERSIONE, "nome": nome, "percorso": disco["percorso"],
                "bpm": round(bpm, 3), "bpm_catalogo": disco.get("bpm"), "camelot": disco.get("camelot"),
                "inizio": round(inizio, 3), "durata_brano": round(dur, 2), "beats": beats, "pads": pad,
                "stem_presenti": vivi, "secondi": round(time.time() - t0, 1)}
        with open(os.path.join(lavoro, "info.json"), "w") as fp:
            json.dump(info, fp, indent=1)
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
    print("catalogo:", cat)
    if not cat: return 1
    d = pesca_disco(cat, out_base)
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
    args = ap.parse_args()
    try:
        if args.autotest:
            sys.exit(autotest(args.out))
        if args.file:
            disco = info_da_file(args.file)
        else:
            cat = trova_catalogo(args.catalogo)
            if not cat:
                raise Errore("catalog not found: check catalogo_path.txt in the engine folder")
            bpm = args.bpm or (None, None)
            disco = pesca_disco(cat, args.out, bpm[0], bpm[1], args.camelot, args.contiene, args.anno)
            if not disco:
                raise Errore("no record matches the filters (or the music disk is not connected)")
        print(f"Record: {disco['nome']}", flush=True)
        rendi(disco, args.out)
    except Errore as e:
        print("ERROR: " + str(e), flush=True)
        sys.exit(2)
    except Exception as e:
        print("ERROR: " + type(e).__name__ + ": " + str(e)[:200], flush=True)
        sys.exit(3)


if __name__ == "__main__":
    main()
