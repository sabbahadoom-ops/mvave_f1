#!/usr/bin/env python3
"""LATCHKEY on a computer: its engine alone (tests/lk_host.c), then the whole module, played by its keys, knobs
and MIDI (tests/fm1_host.c). Usage: tests/latchkey_test.py [--dock DIR] [--drone DIR] [--out DIR] [-k WORD]
--dock: a checkout of fm1-dock (default $FM1_DOCK, else ../fm1-dock); --drone: one of drone-fm1, to hold the choir
against the one it is a port of; --out keeps the demo and the screens; -k: only the groups with WORD in their name.
Needs gcc, numpy, scipy, pillow."""
import argparse, os, random, shutil, subprocess, sys, tempfile, threading, wave
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from scipy import signal
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser()
ap.add_argument("--dock", default=os.environ.get("FM1_DOCK", os.path.join(os.path.dirname(R), "fm1-dock")))
ap.add_argument("--drone")
ap.add_argument("--out")
ap.add_argument("-k", default="")
A = ap.parse_args()
T = tempfile.mkdtemp()
SR, B = 44100, 44100 / 256                      # samples, blocks a second
OCTD, OCTU, FX, SEL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC = range(14)
E_SPACE, E_LEVEL, K1, K2, K3, K4, PRESETS = range(7)
WHITE = [0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26]
TAPE, PIANO, ORGAN, MOOG, CHOIR = range(5)
NAME = ["tape", "piano", "organ", "moog", "choir"]
DRONE, MELODY = 0, 1
Q_INST, Q_OCT, Q_ATTACK, Q_RELEASE, Q_GLIDE, Q_MONO, Q_LFO, Q_RATE, Q_DRIFT, Q_PAN, Q_SPACE, Q_ECHO, Q_LEVEL = range(13)
G_SPACE, G_DARK, G_TIME, G_FEEDBACK, G_TUNE, G_SPLIT, G_CHAN, G_MODE = range(8)
REC_, PLAY_, STOP_, UNDO_, CLEAR_, LOAD_, FREEZE_, SLOW_, OFF_, HUSH_ = range(1, 11)
MOD = R + "/modules/latchkey/"
SRC = [MOD + f for f in sorted(os.listdir(MOD)) if f.endswith(".c")]
WARN = ["-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Wdouble-promotion", "-Werror", "-I", MOD]
SAN = ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]

def build(name, *flags):
    fw = A.dock + "/firmware"
    if name.startswith("e"): c = [R + "/tests/lk_host.c", *[s for s in SRC if not s.endswith("latchkey.c")]]
    else: c = ["-Wno-unused-function", "-Wno-missing-field-initializers", "-I", fw + "/dock", "-isystem", fw + "/src", "-isystem", fw + "/gen",
               R + "/tests/fm1_host.c", *SRC]
    subprocess.run(["gcc", *WARN, *flags, "-o", f"{T}/{name}", *c], check=True)
count = [0]; lock = threading.Lock()
def host(exe, lines, dtype, state=None):
    with lock: count[0] += 1; raw = f"{T}/{count[0]}.raw"
    lines = sorted(lines, key=lambda s: int(s.split()[0]))
    p = subprocess.run([f"{T}/{exe}", raw, *([state] if state else [])], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if p.returncode: raise SystemExit(f"{exe} exit {p.returncode}: {p.stderr[-3000:]}")
    a = np.fromfile(raw, dtype).reshape(-1, 2) / 32768.0
    os.remove(raw)
    return a, p.stdout
def eng(lines, exe="e"): return host(exe, lines, "i4")
def mod(lines, state=None, exe="m"): return host(exe, lines, "i2", state)
def bk(s): return int(round(s * B))
def rms(a, t0, t1, off=0.0): return float(np.sqrt((a[int((t0 + off) * SR):int((t1 + off) * SR)] ** 2).mean()))
def db(x): return 20 * np.log10(max(float(x), 1e-9))
def hz(n): return 440 * 2 ** ((n - 69) / 12)
def cents(x, f):                                # the mean instantaneous frequency of the first harmonics, off f
    t = np.arange(len(x)) / SR; num = den = 0.0
    for h in (1, 2, 3):
        if h * f > 9000: break
        z = x * np.exp(-2j * np.pi * h * f * t); sos = signal.butter(4, min(.045 * h * f, .3 * f), fs=SR, output="sos")
        z = signal.sosfilt(sos, z.real) + 1j * signal.sosfilt(sos, z.imag); q = z[1:] * np.conj(z[:-1])
        num += (np.angle(q) * np.abs(q)).sum() * SR / (2 * np.pi) / h; den += np.abs(q).sum()
    return 1200 * np.log2(1 + num / den / f)
def level_at(x, f, width=.03):                  # how much of x is at f
    t = np.arange(len(x)) / SR
    return abs((x * np.hanning(len(x)) * np.exp(-2j * np.pi * f * t)).sum()) / len(x) * 4
def onsets(x, th, gap=.05):                     # where it gets louder at once, in seconds
    e = np.sqrt(np.convolve(x ** 2, np.ones(256) / 256)[::64]); out = []
    for i in range(8, len(e)):
        if e[i] > th and e[i] > 2.5 * e[i - 8] and (not out or i * 64 / SR - out[-1] > gap): out.append(i * 64 / SR)
    return out
D0 = 200                                        # notes start here: the settings have glided to what the script sets
OFF = D0 / B
class Group:
    def __init__(self): self.lines = []; self.bad = 0
    def __call__(self, name, ok, detail=""):
        self.bad += not ok
        self.lines.append(f"  {'ok  ' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}")
GROUPS = []
def group(f): GROUPS.append(f); return f

# ---- the engine
PLAIN = {TAPE: [(2, 0), (3, 0), (4, 0), (0, 0)], PIANO: [(3, 0)], ORGAN: [(1, 0), (2, 0), (6, 0)], MOOG: [(4, 0)], CHOIR: [(1, 0)]}
def plain(p, i): return [f"0 q {p} {Q_LFO} 0", f"0 q {p} {Q_DRIFT} 0", f"0 q {p} {Q_PAN} 0"] + [f"0 i {p} {i} {k} {v}" for k, v in PLAIN[i]]
def notes(i):
    def go(c):
        def one(n):
            x, _ = eng([f"{D0} on 1 {i} {n} 100", f"{D0 + bk(4)} end"]); y, _ = eng(plain(1, i) + [f"{D0} on 1 {i} {n} 100", f"{D0 + bk(4)} end"])
            x, y = x[D0 * 256:], y[D0 * 256:]
            return db(rms(x, .3, 3.5)), np.abs(x).max(), cents(y[int(.3 * SR):].mean(1), hz(n))
        r = [one(n) for n in (36, 48, 60, 72, 84)]
        lim = 9 if i == PIANO else 4
        c("in tune, 36..84", all(abs(v[2]) < lim for v in r), " ".join(f"{v[2]:+.1f}" for v in r) + " cents")
        c("as loud as the others", all(-32 < v[0] < -17 for v in r), " ".join(f"{v[0]:.0f}" for v in r) + f" dB, crest {max(v[1] for v in r):.2f}")
    go.__name__ = "engine: the " + NAME[i]
    return go
for _i in range(5): group(notes(_i))

@group
def engine_spectrum(c):
    """what the inverse transforms put beside the partials they are asked for"""
    x, _ = eng(plain(1, ORGAN) + ["0 i 1 2 0 0", "0 i 1 2 3 0", "0 i 1 2 5 0", f"{D0} on 1 {ORGAN} 60 100", f"{D0 + bk(4)} end"])
    x = x[int((OFF + 1) * SR):int((OFF + 3.5) * SR)].mean(1); s = np.abs(np.fft.rfft(x * signal.windows.blackmanharris(len(x)))); f = np.fft.rfftfreq(len(x), 1 / SR)
    top = s.max(); m = np.ones(len(s), bool)
    for k in signal.find_peaks(s, height=top * 10 ** (-62 / 20), distance=40)[0]: m[max(0, k - 25):k + 26] = False if abs(f[k] / hz(60) * 2 - round(f[k] / hz(60) * 2)) < .03 else m[max(0, k - 25):k + 26]
    k = np.argmax(np.where(m, s, 0))
    c("the organ's wheels and nothing else", s[k] < top * 10 ** (-58 / 20), f"the strongest stranger {db(s[k] / top):.0f} dB at {f[k]:.0f} Hz")
    x, _ = eng(plain(1, CHOIR) + ["0 i 1 4 3 0", f"{D0} on 1 {CHOIR} 57 100", f"{D0 + bk(6)} end"])
    x = x[int((OFF + 3) * SR):int((OFF + 5.9) * SR)].mean(1); s = np.abs(np.fft.rfft(x * signal.windows.blackmanharris(len(x)))) ** 2; f = np.fft.rfftfreq(len(x), 1 / SR)
    r = 2 * f / hz(57); near = np.abs(r - np.round(r)) < .12 * np.maximum(1, r / 12)       # (its basses sing an octave under it)
    c("the choir stands on its harmonics", s[near].sum() > 10 * s[~near].sum(), f"{10 * np.log10(s[near].sum() / s[~near].sum()):.0f} dB over the rest")

@group
def engine_choir(c):
    """the choir against DR(.)NE's own, harmonic by harmonic over 40 seconds"""
    if not A.drone: c.lines.append("  skip (--drone DIR)"); return
    d = A.drone; subprocess.run(["gcc", "-O2", "-w", *["-I" + d + "/" + i for i in ("firmware/hal", "firmware/src", "firmware/gen", "plugin")], "-o", T + "/ref", R + "/tests/choir_ref.c", d + "/plugin/drone_core.c", "-lm"], check=True)
    for n, vw, ch, th in ((45, 12, 10, 6), (57, 20, 16, 8), (57, 0, 4, 8), (69, 32, 8, 10)):
        raw = f"{T}/ref{n}{vw}.raw"; subprocess.run([T + "/ref", raw, *map(str, (n, 42, vw, ch, 0, 0, th))], check=True); x = np.fromfile(raw, "f4").reshape(-1, 2)[2 * SR:]
        y, _ = eng(plain(1, CHOIR) + [f"0 i 1 4 {k} {v}" for k, v in enumerate((vw, 2 * ch, 0, 0, 2 * th))] + [f"{D0} on 1 {CHOIR} {n} 100", f"{D0 + bk(42)} end"]); y = y[int((OFF + 2) * SR):]
        f, p = signal.welch(x.T, SR, nperseg=16384); f, q = signal.welch(y.T, SR, nperseg=16384); p, q = p.sum(0), q.sum(0); h = hz(n) / 2; L = []
        for k in range(1, int(5500 / h)):
            m = np.abs(f - k * h) < .5 * h; w = lambda s: np.sqrt((((f[m] - (f[m] * s[m]).sum() / s[m].sum()) ** 2) * s[m]).sum() / s[m].sum()); L.append((10 * np.log10(p[m].sum()), 10 * np.log10(q[m].sum()), w(q) / w(p)))
        L = np.array(L); L = L[L[:, 0] > L[:, 0].max() - 40]; e = L[:, 1] - L[:, 0]; e -= 10 * np.log10(q.sum() / p.sum())
        c(f"note {n}, VOWEL {vw}, CHOIR {ch}", np.sqrt((e ** 2).mean()) < 1.5 and .9 < L[:, 2].mean() < 1.1, f"{len(L)} harmonics, off by {np.sqrt((e ** 2).mean()):.1f} dB, as wide x{L[:, 2].mean():.2f}")

@group
def engine_ends(c):
    """every voice ends, and a chord is not as loud as its notes together"""
    L = [f"0 q {p} {Q_RELEASE} 8" for p in (0, 1)]; t = D0
    for i in range(5): L += [f"{t} on {p} {i} {n} 100" for p in (0, 1) for n in (48, 55, 60, 64)] + [f"{t + bk(.5)} off {p} {i} {n}" for p in (0, 1) for n in (48, 55, 60, 64)]; t += bk(1.5)
    x, s = eng(L + [f"{t + bk(2)} state", f"{t + bk(2)} end"])
    c("all let go, silence", np.abs(x[-int(.5 * SR):]).max() < 2e-4 and "voices 0" in s, s.strip())
    for i in range(5):
        a = [rms(eng([f"{D0} on 0 {i} {n} 100" for n in ch] + [f"{D0 + bk(6)} end"])[0], 3, 6, OFF) for ch in ((48,), (48, 52, 55, 59, 62, 65, 69, 72))]
        c(f"eight notes of {NAME[i]} on one", -4 < db(a[1] / a[0]) < 8, f"{db(a[1] / a[0]):+.1f} dB")
    v = [db(rms(eng(plain(1, ORGAN) + [f"0 i 1 2 1 0", f"0 i 1 2 3 {d}"] + [f"{D0} on 1 2 {n} 100" for n in ch] + [f"{D0 + bk(3)} end"])[0], 1, 3, OFF)) for d in (0, 10, 20, 32) for ch in ((60,), (60, 64, 67, 72))]
    c("DRIVE drives the organ, and leaves its level", max(v) - min(v) < 8 and all(-2 < v[2 * k + 1] - v[2 * k] < 7 for k in range(4)), " ".join(f"{a:.0f}" for a in v) + " dB")
    x, s = eng([f"{D0} on {p} {i} {n} 100" for p in (0, 1) for i, n in ((CHOIR, 50), (MOOG, 57))] + [f"{D0 + 100} cmd {OFF_} 2", f"{D0 + 102} state", f"{D0 + 200} cmd {OFF_} 3", f"{D0 + 202} state", f"{D0 + 400} cmd {OFF_} 1", f"{D0 + 500} end"])
    c("all sound off: each part by itself, at once", "voices 2" in s.split("\n")[0] and "voices 0" in s.split("\n")[1] and np.abs(x[(D0 + 300) * 256:]).max() < 1e-4)
    x, _ = eng(["0 g 0 12"] + [f"0 q {p} {Q_SPACE} 32" for p in (0, 1)] + [f"{D0 + 5 * k} on {k & 1} {k % 5} {36 + 3 * k} 127" for k in range(18)] + [f"{D0 + bk(6)} end"])
    c("eighteen notes at once stay under full scale", .5 < np.abs(x).max() <= .985, f"crest {np.abs(x).max():.3f}")

@group
def engine_loop(c):
    """what the melody's keys did, layer on layer"""
    P = [f"0 i 1 {ORGAN} 1 0", f"0 i 1 {ORGAN} 2 0", f"0 i 1 {ORGAN} 6 0", f"0 q 1 {Q_RELEASE} 0", f"0 q 1 {Q_DRIFT} 0", f"0 q 1 {Q_ATTACK} 0"]
    def key(t, n, l=40, i=ORGAN): return [f"{t} on 1 {i} {n} 100", f"{t + l} off 1 {i} {n}"]
    L = P + [f"{D0 - 50} cmd {REC_} 0"] + key(D0, 60) + key(D0 + 100, 64) + key(D0 + 200, 67) + [f"{D0 + 400} cmd {REC_} 0", f"{D0 + 401} state"] + key(D0 + 400 + 300, 76)
    L += [f"{D0 + 800} cmd {REC_} 0", f"{D0 + 801} state", f"{D0 + 1600} cmd {UNDO_} 0", f"{D0 + 1601} state", f"{D0 + 2000} cmd {PLAY_} 0", f"{D0 + 2001} state",
          f"{D0 + 2200} cmd {PLAY_} 0", f"{D0 + 2600} cmd {UNDO_} 0", f"{D0 + 2601} state", f"{D0 + 2900} end"]
    x, s = eng(L); s = [l.split() for l in s.strip().split("\n")]; st = lambda i, k: int(s[i][s[i].index(k) + 1])
    c("REC ends the first round and goes on adding", st(0, "len") == 400 and st(0, "loop") == 4 and st(0, "n") == 3, " ".join(s[0][1:]))
    c("then it plays, a layer more", st(1, "loop") == 3 and st(1, "layers") == 2 and st(1, "n") == 4, " ".join(s[1][1:]))
    c("undo takes the last layer only", st(2, "layers") == 1 and st(2, "n") == 3 and st(2, "loop") == 3, " ".join(s[2][1:]))
    c("PLAY stops it; undo of the last layer empties it", st(3, "loop") == 5 and st(4, "loop") == 0 and st(4, "n") == 0)
    seg = lambda r, a=0, b=400: x[(D0 + 400 * r + a) * 256:(D0 + 400 * r + b) * 256].mean(1)
    lev = lambda r, t, n: level_at(seg(r, t + 5, t + 35), hz(n))
    want = [(0, 60), (100, 64), (200, 67)]
    c("each round as it was played, to the block", all(.7 < lev(r, t, n) / lev(0, t, n) < 1.4 for r in (1, 2, 3) for t, n in want) and
      all(rms(seg(r, t - 20, t - 6)[:, None], 0, 1) < .01 for r in (1, 2, 3) for t in (100, 200)))
    c("the second layer comes back, until undone", lev(1, 300, 76) > .05 and .7 < lev(2, 300, 76) / lev(1, 300, 76) < 1.4 and lev(4, 300, 76) < .003)
    c("stopped it is silent, played again it begins again", rms(seg(5, 60, 190)[:, None], 0, 1) < 1e-3 and lev(5, 200, 60) > .05)
    L = P + [f"{D0 - 50} cmd {REC_} 0"] + [l for k in range(150) for l in key(D0 + 8 * k, 48 + k % 24, 6)] + [f"{D0 + 1200} cmd {PLAY_} 0", f"{D0 + 1201} state", f"{D0 + 1600} cmd {CLEAR_} 0", f"{D0 + 1601} state", f"{D0 + 1800} end"]
    x, s = eng(L); c("full at 128 notes, and still plays", "n 128" in s.split("\n")[0] and rms(x, 7, 8, OFF) > .01); c("cleared", "loop 0 pos 0 len 0 n 0" in s.split("\n")[1])
    x, s = eng(P + [f"{D0 - 50} cmd {REC_} 0", f"{D0} on 1 {ORGAN} 60 100", f"{D0 + 200} cmd {REC_} 0", f"{D0 + 250} off 1 {ORGAN} 60", f"{D0 + 300} cmd {REC_} 0", f"{D0 + 300} state", f"{D0 + 900} end"])
    c("a note held over the end is the whole round long", "len 200 n 1" in s and min(rms(x, (210 + 20 * k) / B, (225 + 20 * k) / B, OFF) for k in range(8, 30)) > .01)
    y, _ = eng(P + [f"{D0 - 50} cmd {REC_} 0", *key(D0, 60), f"{D0 + 100} cmd {PLAY_} 0", f"{D0 + 200} on 1 {ORGAN} 60 100", f"{D0 + 290} off 1 {ORGAN} 60", f"{D0 + 400} end"])
    c("the same note by hand does not cut the loop's", level_at(y[(D0 + 305) * 256:(D0 + 335) * 256].mean(1), hz(60)) > .05)

@group
def engine_space(c):
    """echo, space, FREEZE, DARK"""
    hit = [f"{D0} on 1 {ORGAN} 72 100", f"{D0 + 6} off 1 {ORGAN} 72"]; P = [f"0 i 1 {ORGAN} 2 0", f"0 q 1 {Q_RELEASE} 0", f"0 q 1 {Q_ATTACK} 0", f"0 i 1 {ORGAN} 1 0"]
    x, _ = eng(P + [f"0 q 1 {Q_ECHO} 32", "0 g 2 20", "0 g 3 16"] + hit + [f"{D0 + bk(4)} end"]); t = .06 * 2 ** (20 * 4.3 / 32)
    o = [v - OFF for v in onsets(x.mean(1), .004)]; c("the echo's second head, its first, and again", len(o) > 3 and abs(o[1] - t * .667) < .02 and abs(o[2] - t) < .02, " ".join(f"{v:.3f}" for v in o[:5]) + f" s (time {t:.3f})")
    for g, want in ((5, 4.5), (9, 13.3), (14, 52.1)):
        x, _ = eng(P + [f"0 q 1 {Q_SPACE} 32", f"0 g 0 {g}"] + [f"{D0} on 1 {ORGAN} 57 100", f"{D0 + bk(1)} off 1 {ORGAN} 57", f"{D0 + bk(10)} end"])
        a, b = (2, min(2 + want / 2, 7)); d = db(rms(x, a, a + .8, OFF) / rms(x, b, b + .8, OFF)); rt = 60 * (b - a) / max(d, .1)
        c(f"a tail of {want} s", .6 < rt / want < 1.5, f"{rt:.1f} s")
    x, _ = eng(P + [f"0 q 1 {Q_SPACE} 32", "0 g 0 6", f"{D0} on 1 {ORGAN} 57 100", f"{D0 + bk(2)} cmd {FREEZE_} 1", f"{D0 + bk(2.2)} off 1 {ORGAN} 57", f"{D0 + bk(24)} cmd {FREEZE_} 0", f"{D0 + bk(36)} end"])
    a, b, e = rms(x, 5, 7, OFF), rms(x, 20, 23, OFF), rms(x, 33, 35.5, OFF); c("FREEZE holds it, and lets it go", abs(db(b / a)) < 2.5 and e < a * .02, f"{db(b / a):+.1f} dB in 15 s, then {db(e / a):.0f}")
    x, _ = eng(P + [f"0 i 1 {MOOG} 0 32", "0 g 1 12", f"{D0} on 1 {MOOG} 48 100", f"{D0 + bk(2)} g 1 0", f"{D0 + bk(4)} end"])
    hi = lambda a, b: np.sqrt((signal.sosfilt(signal.butter(4, 2000, "high", fs=SR, output="sos"), x[int((OFF + a) * SR):int((OFF + b) * SR), 0]) ** 2).mean())
    c("DARK takes the top", db(hi(.5, 1.8) / hi(2.6, 3.8)) < -25, f"{db(hi(.5, 1.8) / hi(2.6, 3.8)):.0f} dB over 2 kHz")
    x, _ = eng([f"{D0} on 1 {MOOG} 48 100", f"{D0 + bk(1)} cmd {HUSH_} 1", f"{D0 + bk(1.5)} cmd {HUSH_} 0", f"{D0 + bk(2)} end"])
    c("HUSH is silent in 60 ms and comes back", np.abs(x[int((OFF + 1.08) * SR):int((OFF + 1.45) * SR)]).max() == 0 and rms(x, 1.8, 2, OFF) > .02)

@group
def engine_play(c):
    """one voice, glide, bend, the mod wheel, the piano's own repeats"""
    P = plain(1, MOOG) + [f"0 q 1 {Q_MONO} 1", f"0 q 1 {Q_RELEASE} 4", "0 i 1 3 1 0", "0 i 1 3 3 16", "0 i 1 3 5 0"]
    def f0(x, t, d=.12):                       # of a saw: the best of a comb
        s = x[int((OFF + t) * SR):int((OFF + t + d) * SR)].mean(1); w = np.hanning(len(s)); c_ = 2 ** (np.arange(-1500, 1501, 5) / 1200) * hz(60); k = np.arange(len(s)) / SR
        return 1200 * np.log2(c_[np.argmax([sum(abs((s * w * np.exp(-2j * np.pi * h * v * k)).sum()) for h in (1, 2, 3, 4, 5)) for v in c_])] / hz(60))
    x, _ = eng(P + [f"{D0} on 1 3 60 100", f"{D0 + bk(.6)} on 1 3 67 100", f"{D0 + bk(1.2)} off 1 3 67", f"{D0 + bk(1.8)} off 1 3 60", f"{D0 + bk(2.5)} end"])
    v = [f0(x, t) for t in (.4, 1.0, 1.6)]; c("MONO: the last key, and back to the one still down", np.allclose(v, [0, 700, 0], atol=8) and rms(x, 2.3, 2.5, OFF) < 1e-3, str([int(a) for a in v]))
    x, _ = eng(P + [f"0 q 1 {Q_GLIDE} 24", f"{D0} on 1 3 60 100", f"{D0 + bk(1)} on 1 3 72 100", f"{D0 + bk(4)} end"]); v = [f0(x, t, .06) for t in (.8, 1.1, 1.3, 3.5)]
    c("GLIDE goes there by way of what is between", abs(v[0]) < 10 and 60 < v[1] < v[2] < 1190 and abs(v[3] - 1200) < 12, str([int(a) for a in v]))
    x, _ = eng(P + [f"{D0} on 1 3 60 100", f"{D0 + bk(.5)} bend 1 2.0", f"{D0 + bk(1.5)} end"]); c("the bend wheel", abs(f0(x, 1) - 200) < 8)
    x, _ = eng([f"0 q 0 {Q_ATTACK} 0", "0 i 0 1 2 20", "0 i 0 1 1 12", f"{D0} on 0 1 60 100", f"{D0 + bk(14)} end"]); o = onsets(x.mean(1), .01, .2)
    gap = np.diff(o); want = 18 * 2 ** (-5 * 20 / 32); c("a latched piano note strikes again by itself", len(o) > 4 and .6 * want < gap.mean() < 1.5 * want, f"{len(o)} times in 14 s, {gap.mean():.1f} s apart ({want:.1f})")
    x, _ = eng([f"0 q 0 {Q_ATTACK} 0", "0 i 0 1 2 0", "0 i 0 1 1 32", f"{D0} on 0 1 48 100", f"{D0 + bk(40)} end"]); c("RING at the end: it never dies", db(rms(x, 36, 40, OFF) / rms(x, 2, 4, OFF)) > -14, f"{db(rms(x, 36, 40, OFF) / rms(x, 2, 4, OFF)):+.1f} dB after 36 s")

@group
def engine_smooth(c):
    """no clicks: what there is over 7 kHz for a moment only"""
    hp = signal.butter(6, 7000, "high", fs=SR, output="sos")
    def worst(x, t0, t1):                       # the loudest 0.7 ms over 7 kHz against the 150 ms about it, where it can be heard
        y = signal.sosfiltfilt(hp, x[:, 0]); e = np.sqrt(np.convolve(y ** 2, np.ones(32) / 32, "same"))[::16]; m = signal.medfilt(e, 401) + 2e-6
        k = slice(int((t0 + OFF) * SR / 16), int((t1 + OFF) * SR / 16)); q = np.where(e[k] / m[k] > 6, e[k], 0); return db(q.max())
    for n in (48, 60, 72, 84):
        x, _ = eng([f"{D0} on 1 {PIANO} {n} 100", f"{D0 + bk(.5)} end"]); v = db(np.abs(signal.sosfilt(hp, x[:, 0])[D0 * 256:D0 * 256 + 900]).max()); c(f"the piano's blow is a thud, not a tick: note {n}", v < -38, f"{v:.0f} dB")
    for i in range(5):
        x, _ = eng([f"0 q 0 {Q_ATTACK} 12"] + [f"{D0 + 10 * k} on 0 {i} {40 + 3 * k} 100" for k in range(14)] + [f"{D0 + bk(4)} end"]); v = worst(x, .05, 3.9)
        y, _ = eng([f"{D0} on 1 {i} 57 100", f"{D0 + bk(1)} off 1 {i} 57", f"{D0 + bk(3)} end"]); w = worst(y, .05, 2.9); c(f"{NAME[i]}: notes that take others' places, and an end", max(v, w) < -55, f"{max(v, -99):.0f} {max(w, -99):.0f} dB")
    L = [f"{D0} on 0 {CHOIR} 50 100"] + [f"{D0 + bk(1 + k)} {a}" for k, a in enumerate(("g 1 12", "g 1 0", f"cmd {FREEZE_} 1", f"cmd {FREEZE_} 0", "g 0 18", "g 0 0", f"cmd {HUSH_} 1", f"cmd {HUSH_} 0", "g 2 32", "g 2 0"))]
    x, _ = eng([f"0 q 0 {Q_SPACE} 20", f"0 q 0 {Q_ECHO} 20", "0 g 0 9"] + L + [f"{D0 + bk(12)} end"]); v = worst(x, .5, 11.9); c("DARK, FREEZE, the space, HUSH and the echo's time turned", v < -50, f"{max(v, -99):.0f} dB")
    x, _ = eng([f"0 i 1 2 3 0", "0 i 1 2 6 0", f"{D0} on 1 {ORGAN} 57 100"] + [f"{D0 + bk(.5) + 60 * k} i 1 2 {(3, 6)[k % 2]} {3 * (1 - (k // 2 & 1))}" for k in range(8)] + [f"{D0 + bk(4)} end"]); v = worst(x, .1, 3.9); c("the organ's valve and scanner come in by degrees", v < -62, f"{max(v, -99):.0f} dB")

@group
def engine_blows(c):
    """a latched piano note is struck again and again: no hole before a blow, and with a slow ATTACK no blow to be heard"""
    hp = signal.butter(4, 2500, "high", fs=SR, output="sos")
    for a in (0, 12, 20, 32):
        down, up, hits = [], [], []
        for n in (60, 67, 76):
            x, _ = eng(plain(0, PIANO) + [f"0 q 0 {Q_ATTACK} {a}", f"0 i 0 {PIANO} 2 20", f"{D0} on 0 {PIANO} {n} 100", f"{D0 + bk(14)} end"]); x = x[D0 * 256:].mean(1)
            e = 10 * np.log10((x[:len(x) // 220 * 220].reshape(-1, 220) ** 2).mean(1) + 1e-12); d = (e[4:] - e[:-4])[300 if a < 32 else 1000:]; down.append(d.min()); up.append(d.max())
            y = signal.sosfilt(hp, x)[int(1.5 * SR):]; hits.append(len(onsets(y, 1.5 * np.sqrt((y ** 2).mean()))))
        v = f"in 20 ms {min(down):.1f} .. {max(up):+.1f} dB, blows heard {hits}"
        c(f"struck again at ATTACK {a}", min(down) > -6 and (min(hits) >= 2 if a == 0 else max(up) < 6 and max(hits) == 0 if a > 12 else True), v)

@group
def engine_cores(c):
    """with one core it is the same sound; with one that fails it goes on"""
    L = ["0 g 0 9", f"0 q 1 {Q_SPACE} 20"] + [f"{D0} on 0 {i} {n} 100" for i, n in ((CHOIR, 48), (MOOG, 43), (TAPE, 60), (PIANO, 64))] + [f"{D0 + 50} on 1 {PIANO} 72 90", f"{D0 + 90} on 1 {TAPE} 76 90", f"{D0 + bk(3)} end"]
    a, _ = eng(L); b, _ = eng(["0 one"] + L); c("one core, bit for bit", np.array_equal(a, b))
    b, _ = eng([f"{D0 + 100} fail"] + L); c("a core that fails: no break", np.isfinite(b).all() and abs(db(rms(b, 2, 3, OFF) / rms(a, 2, 3, OFF))) < 4 and np.abs(np.diff(b[:, 0])).max() < 3 * np.abs(np.diff(a[:, 0])).max())

@group
def engine_pace(c):
    """an FM-1 slower than it was made for: fewer voices, no late blocks"""
    def many(t, top=12): return [f"{t + k} on 0 {MOOG} {36 + 3 * k} 100" for k in range(8)] + [f"{t + 10 + k} on 1 {MOOG} {60 + k} 100" for k in range(top)]
    for one in (0, 1):
        v = []
        for slow in (0, 1000, 1300, 1700, 2300):
            x, s = eng([f"0 slow {slow}"] + (["0 one"] if one else []) + many(D0) + [f"{D0 + k} state" for k in (150, 400)] + [f"{D0 + 400} on 1 {PIANO} 84 127", f"{D0 + 500} end"])
            w = s.strip().split("\n")[-1].split(); v.append((int(w[w.index("voices") + 1]), int(w[w.index("busy") + 1]), rms(x, 2, 2.3, OFF) > .02))
        c(("one core" if one else "two cores") + ": under 90 % of a block, as fast as the emulator or not", all(b < 900 and a >= 3 and z for a, b, z in v) and v[0][0] > v[-1][0], ", ".join(f"{a} voices {b / 10:.0f} %" for a, b, _ in v))
    x, s = eng(["0 slow 2300"] + many(D0) + [f"{D0 + 300} slow 500"] + [f"{D0 + 400 + k} off 1 {MOOG} {60 + k}" for k in range(12)] + many(D0 + 2500) + [f"{D0 + 2700} state", f"{D0 + 2700} end"])
    c("and all of them again when it can", int(s.split()[s.split().index("voices") + 1]) >= 16, s.strip())

@group
def engine_loop_bed(c):
    """what is latched while it takes notes goes round too"""
    P = [f"0 i 0 {ORGAN} {k} 0" for k in (1, 2, 4, 5, 6)] + [f"0 q 0 {q} 0" for q in (Q_RELEASE, Q_DRIFT, Q_ATTACK, Q_LFO)]
    on = lambda t, n: f"{t} on 0 {ORGAN} {n} 100"
    off = lambda t, n: f"{t} off 0 {ORGAN} {n}"
    def run(L, end): x, s = eng(P + L + [f"{D0 + end} end"]); return (lambda t, n: level_at(x[(D0 + t) * 256:(D0 + t + 40) * 256].mean(1), hz(n))), s, x
    # two chords: the first comes back, the second (never let go) makes room for it
    lev, s, x = run([f"{D0 - 50} cmd {REC_} 0", on(D0, 48), on(D0 + 200, 54), off(D0 + 200, 48), f"{D0 + 400} cmd {REC_} 0", f"{D0 + 410} cmd {REC_} 0", f"{D0 + 411} state", f"{D0 + 1700} cmd {PLAY_} 0"], 2000)
    c("chords change as they were latched, each time round", "len 400 n 2" in s and all(lev(400 * r + 100, 48) > .05 > 20 * lev(400 * r + 100, 54) and lev(400 * r + 300, 54) > .05 > 20 * lev(400 * r + 300, 48) for r in range(4)), s.strip())
    c("PLAY stops the loop's bed", rms(x, 1850 / B, 1990 / B, OFF) < 1e-3)
    # latched at the start and left: no seam
    lev, s, x = run([f"{D0 - 50} cmd {REC_} 0", on(D0, 48), on(D0 + 10, 54), f"{D0 + 300} cmd {REC_} 0", f"{D0 + 310} cmd {REC_} 0"], 1500)
    e = [rms(x, t / B, (t + 8) / B, OFF) for t in range(40, 1480, 4)]; c("what stays latched goes on without a seam", min(e) > .6 * max(e), f"{db(min(e) / max(e)):.1f} dB")
    # a bed that was there: let go while it records, it is back at the start
    lev, s, x = run([on(D0 - 100, 48), f"{D0} cmd {REC_} 1", off(D0 + 200, 48), on(D0 + 200, 54), f"{D0 + 400} cmd {REC_} 0", f"{D0 + 410} cmd {REC_} 0"], 1300)
    c("a bed that was there before comes back", lev(500, 48) > .05 and lev(700, 48) < .003 and lev(700, 54) > .05 and lev(900, 48) > .05 and lev(900, 54) < .003)
    lev, s, x = run([on(D0 - 100, 48), f"{D0} cmd {REC_} 1", on(D0 + 200, 54), off(D0 + 300, 54), f"{D0 + 400} cmd {REC_} 0", f"{D0 + 600} cmd {CLEAR_} 0"], 1000)
    c("what was not touched is not the loop's", lev(900, 48) > .05 and lev(900, 54) < .003)
    # over a melody: added, goes on, undone alone; stopped and played it is there at once
    lev, s, x = run([f"{D0 - 50} cmd {REC_} 0", f"{D0} on 1 {ORGAN} 72 100", f"{D0 + 40} off 1 {ORGAN} 72", f"{D0 + 400} cmd {REC_} 0", on(D0 + 600, 48), f"{D0 + 700} cmd {REC_} 0", f"{D0 + 1000} cmd {PLAY_} 0", f"{D0 + 1200} cmd {PLAY_} 0", f"{D0 + 1700} cmd {UNDO_} 0", f"{D0 + 1701} state"], 2100)
    c("a bed added over a melody stays", lev(750, 48) > .05 and lev(900, 48) > .05); c("stops with it, and is there at once when it plays", lev(1100, 48) < .003 and lev(1230, 48) > .05 and lev(1550, 48) > .05)
    c("undo takes the bed and leaves the melody", lev(1800, 48) < .003 and "n 1 layers 1" in s and lev(2002, 72) > .01, s.strip())
    lev, s, x = run([f"{D0 - 50} cmd {REC_} 0", on(D0, 48), f"{D0 + 400} cmd {REC_} 0", f"{D0 + 500} on 1 {ORGAN} 72 100", f"{D0 + 540} off 1 {ORGAN} 72", f"{D0 + 650} cmd {UNDO_} 0"], 900)
    c("undo of a melody does not touch the bed under it", lev(700, 48) > .05 and lev(780, 48) > .05)

def fuzz_engine(seed):
    r = random.Random(seed); t = 0; L = []
    for p in (0, 1):
        for i in range(5): L += [f"0 i {p} {i} {k} {r.choice((0, 1, r.randint(0, 32), 32))}" for k in range(8)]
    for _ in range(260):
        t += r.choice((0, 0, 1, 2, 5, 20)); k = r.random(); p = r.randint(0, 1); i = r.randint(0, 4)
        L.append(f"{t} on {p} {i} {r.choice((0, 127, r.randint(20, 108), r.randint(36, 84)))} {r.randint(1, 127)}" if k < .4 else f"{t} off {p} {i} {r.randint(36, 84)}" if k < .55 else
                 f"{t} q {p} {r.randint(1, 12)} {r.randint(0, 32)}" if k < .68 else f"{t} i {p} {i} {r.randint(0, 7)} {r.randint(0, 32)}" if k < .8 else f"{t} g {r.randint(0, 3)} {r.randint(0, 32)}" if k < .86 else
                 f"{t} bend {p} {r.uniform(-12, 12):.2f}" if k < .9 else f"{t} cmd {r.randint(1, 10)} {r.choice((0, 1, 40))}")
    L = [l.replace(" q 0 1 ", " q 0 4 ").replace(" q 1 5 ", " q 1 2 ") for l in L]
    x, _ = eng(L + [f"{t} g 4 50", f"{t + 40} end"], "es"); return np.abs(x).max()
def fuzz_piano(seed):                           # latched pianos, struck again and again while ATTACK, RING, REPEAT and DETUNE turn
    r = random.Random(seed); t = 0; L = [f"0 q 0 {Q_ATTACK} {r.randint(0, 32)}", f"0 i 0 {PIANO} 2 {r.randint(18, 32)}"] + [f"{k} on 0 {PIANO} {r.randint(21, 108)} {r.randint(1, 127)}" for k in range(r.randint(2, 8))]
    for _ in range(60):
        t += r.randint(1, 80); n = r.randint(21, 108); L.append(r.choice([f"{t} q 0 {Q_ATTACK} {r.randint(0, 32)}", f"{t} on 0 {PIANO} {n} 100", f"{t} off 0 {PIANO} {n}"] + [f"{t} i 0 {PIANO} {k} {r.randint(0, 32)}" for k in (1, 2, 3)]))
    x, _ = eng(L + [f"{t + 40} end"], "es"); return np.abs(x).max()
def _fz(k):
    def go(c): v = [fuzz_engine(100 * k + s) for s in range(6)]; c("6 x 260 random moves under the sanitizers", max(v) <= .985, "crests " + " ".join(f"{a:.2f}" for a in v))
    go.__name__ = f"engine: fuzz {k}"; return go
for _k in range(3): group(_fz(_k))
def _fp(k):
    def go(c): v = [fuzz_piano(1000 + 16 * k + s) for s in range(16)]; c("16 beds of struck pianos under the sanitizers", max(v) <= .985, f"crest {max(v):.2f}")
    go.__name__ = f"engine: fuzz, pianos {k}"; return go
for _k in range(2): group(_fp(_k))

# ---- the module
def tap(t, b, h=20): return [f"{t} btn {b}", f"{t + h} up {b}"]
def note(t, k, h=60, v=100): return [f"{t} key {k} {v}", f"{t + h} off {k}"]
def leds(s, n=0): return s.split("\n")[n]
def keys(s, n=0): return leds(s, n)[14:]
LOUD = .01

@group
def panel_latch(c):
    """DRONE's keys stay, MELODY's do not"""
    a, s = mod(note(100, 0) + note(200, 7) + ["3000 leds"] + note(3100, 0) + ["5000 leds"] + note(5100, 7) + ["5300 leds", "26000 end"])
    c("a tap latches, a tap lets go", keys(s, 0)[0] == "1" and keys(s, 0)[7] == "1" and keys(s, 1)[0] == "0" and keys(s, 1)[7] == "1" and "1" not in keys(s, 2)); c("it sounds on, then fades", rms(a, 2, 3) > LOUD and rms(a, 4.5, 5) > LOUD / 2 and rms(a, 25, 26) < 5e-3, f"{rms(a, 2, 3):.3f} {rms(a, 25, 26):.5f}")
    a, s = mod(note(100, 3) + ["200 enc 6 1"] + note(300, 9) + ["400 leds"] + note(500, 3) + ["600 leds"] + note(700, 3) + ["750 enc 6 -1", "800 leds"] + note(900, 3) + ["1000 leds", "1100 end"])
    c("a note keeps its instrument: lit, or dim for another's", (keys(s, 0)[3], keys(s, 0)[9]) == ("2", "1") and keys(s, 1)[3] == "1" and keys(s, 2)[3] == "1" and keys(s, 2)[9] == "2" and keys(s, 3)[3] == "0")
    a, s = mod([l for k in range(10) for l in note(100 + 50 * k, k)] + ["700 leds"] + [f"800 btn {ARP}", "1500 leds", f"1600 up {ARP}", "1700 leds", "1800 end"]); c("eight at most, the oldest goes", keys(s)[:11] == "00111111110", keys(s)[:11]); c("ARP held lets go of all, and is no tap", "1" not in keys(s, 1) and leds(s, 2)[ARP] == "2")
    a, s = mod(["10 enc 6 -1"] + [l for k in range(5) for l in note(100 + 50 * k, k)] + ["400 enc 6 -1"] + note(450, 5) + ["550 enc 6 -1"] + note(600, 6) + ["700 leds", "710 enc 6 -1", "720 enc 6 -1"] + note(750, 7) + ["1000 leds", "1100 end"])
    c("what there is no time for is not latched any more", keys(s, 0)[:8] == "22222210" and keys(s, 1)[:8] == "02222221", keys(s, 1)[:8])
    a, s = mod(tap(50, ARP) + note(200, 12, 400) + ["400 leds", "700 leds", "9000 end"]); c("MELODY sounds while held", keys(s, 0)[12] == "1" and keys(s, 1)[12] == "0" and rms(a, .25, .6) > LOUD and rms(a, 8, 9) < 2e-3)
    a, s = mod(tap(20, SEQ) + note(100, 2, 1000) + note(150, 20, 1000) + ["400 leds", "1500 leds", "1600 end"]); c("SEQ splits: low keys latch, high ones play", (keys(s, 0)[2], keys(s, 0)[20], keys(s, 1)[2], keys(s, 1)[20]) == ("1", "1", "1", "0") and leds(s)[SEQ] == "1")
    a, s = mod(tap(20, OCTU) + note(100, 0) + ["200 leds"] + tap(250, OCTD) + ["300 leds"] + tap(320, OCTU) + ["400 leds", "500 end"]); c("the lights follow OCT", [keys(s, n)[0] for n in range(3)] == ["1", "0", "1"] and keys(s, 1)[12] == "1")
    a, s = mod(tap(20, ARP) + [f"100 key 10 100"] + tap(200, ARP) + note(300, 3) + ["400 leds", "500 off 10", "600 leds"] + tap(650, ARP) + ["700 leds", "9000 end"]); c("a melody note held while the keys go over to DRONE", keys(s, 2)[10] == "0" and keys(s, 1)[3] == "1")

@group
def panel_split_octave(c):
    """split, OCT moves both sides"""
    def pk(pre, k, hold):
        a, _ = mod(tap(5, SEQ) + pre + note(600, k, hold) + ["2400 end"]); y = a[int(1.2 * SR):int(1.7 * SR)].mean(1)
        return float(np.fft.rfftfreq(1 << 17, 1 / SR)[np.argmax(np.abs(np.fft.rfft(y * np.hanning(len(y)), 1 << 17)))])
    octs = lambda pre: [int(round(12 * np.log2(pk(pre, k, h) / b))) for k, h, b in ((2, 100, base[0]), (20, 1500, base[1]))]
    # (the loudest partial can be another one in another octave: modulo 12)
    base = [pk([], 2, 100), pk([], 20, 1500)]
    up = ["30 trans 3"]; c("TRANSPOSE reaches both sides", [v % 12 for v in octs(up)] == [3, 3], str(octs(up)))
    for name, pre in (("DRONE", []), ("MELODY", tap(40, ARP))):
        lo = [pk(pre + tap(100, o), 20, 1500) for o in (OCTD, OCTU)]; dr = [pk(pre + tap(100, o), 2, 100) for o in (OCTD, OCTU)]
        c(f"OCT moves both sides with {name} at hand", lo[1] > 1.9 * lo[0] and dr[1] > 1.9 * dr[0], f"high {lo[0]:.0f} -> {lo[1]:.0f} Hz, low {dr[0]:.0f} -> {dr[1]:.0f} Hz")
    apart = tap(40, SEQ) + tap(80, ARP) + tap(120, OCTU) + tap(160, SEQ)
    ups = lambda n, k, h: pk(apart + [l for i in range(n) for l in tap(200 + 40 * i, OCTU)], k, h)
    v = [ups(n, k, h) for k, h in ((2, 100), (20, 1500)) for n in (2, 5)]
    c("they keep their distance at the end of the range", abs(v[1] / v[0] - 1) < .01 and abs(v[3] / v[2] - 1) < .01, " ".join(f"{x:.0f}" for x in v))
    one = [pk(tap(40, SEQ) + tap(100, OCTU) + tap(200, SEQ), 20, 1500), base[1]]; c("whole keyboard: OCT is the part's at hand", abs(one[0] / one[1] - 1) < .01, str(one))

@group
def panel_host(c):
    """the host's TRANSPOSE and arpeggio, MIDI"""
    split = tap(20, SEQ) + ["70 arp 1", "100 key 20 100"] + note(200, 2) + note(350, 2)
    a, _ = mod(split + ["1800 play 70 100", "2300 play 70 0", "2400 off 20", "2500 end"])
    c("split drone taps preserve held melody arpeggio", rms(a, 1.9, 2.25) > .03)
    P = tap(20, ARP) + ["40 enc 6 -1"] * 3 + [f"45 btn {HOME}", f"46 up {HOME}", f"50 enc {K2} -40", f"50 enc {K3} -40"]      # the organ
    P = tap(20, ARP) + ["40 enc 6 1", f"50 enc {K2} -40", f"50 enc {K3} -3"]
    def peak(a, t): s = a[int(t * SR):int((t + .5) * SR)].mean(1); f = np.fft.rfftfreq(1 << 17, 1 / SR); return f[np.argmax(np.abs(np.fft.rfft(s * np.hanning(len(s)), 1 << 17)))]
    a, _ = mod(P + note(1500, 7, 800) + ["2400 trans 3"] + note(4500, 7, 800) + ["6000 end"]); r = 12 * np.log2(peak(a, 4.7) / peak(a, 1.7)); c("TRANSPOSE reaches the melody", abs((r + 3) % 12 - 6) < .05, f"{r:.2f}")      # (or an octave off: another drawbar the strongest)
    a, s = mod(["10 trans 3"] + note(100, 5) + ["300 leds"] + note(400, 5) + ["600 leds", "700 end"]); c("and the drone: the key's own light", keys(s, 0)[5] == "1" and "1" not in keys(s, 1))
    a, s = mod(["10 arp 1"] + note(100, 5) + ["150 play 70 100", "300 leds", "400 play 70 0"] + tap(500, ARP) + ["600 key 7 100", "650 play 70 100", "900 play 70 0", "910 off 7", "1000 end"])
    c("the arpeggio leaves the drone its keys", keys(s)[5] == "1"); c("and plays the melody", rms(a, .7, .9) > 1.3 * rms(a, .4, .55), f"{rms(a, .4, .55):.3f} {rms(a, .7, .9):.3f}")
    a, s = mod(["100 midi 0x91 50 100", "200 midi 0x81 50 0", "3000 leds", "3100 midi 0x91 50 100", "3200 leds", "30000 end"]); c("channel 2 latches", rms(a, 2, 3) > LOUD and rms(a, 29, 30) < 2e-3)
    a, _ = mod(["100 midi 0x90 60 100", "1000 midi 0x80 60 0", "9000 end"]); b, _ = mod(["100 midi 0x90 60 100", "200 midi 0xB0 64 127", "1000 midi 0x80 60 0", "3000 midi 0xB0 64 0", "12000 end"])
    c("the others play; the pedal holds", rms(a, .2, .9) > LOUD and rms(a, 2.6, 3) < .5 * rms(b, 2.6, 3) and rms(b, 11, 12) < 2e-3, f"{rms(a, 2.6, 3):.4f} {rms(b, 2.6, 3):.4f}")
    a, _ = mod(["100 midi 0x90 60 100", "200 midi 0x91 48 100", "3000 midi 0xB0 123 0", "3000 midi 0xB1 123 0", "30000 end"]); c("all notes off", rms(a, 2, 3) > LOUD and rms(a, 29, 30) < 2e-3, f"{rms(a, 2, 3):.3f} {rms(a, 29, 30):.5f}")
    a, _ = mod(["50 midi 0xB0 64 127"] + [f"{100 + 5 * k} midi 0x90 {30 + k} 90" for k in range(70)] + [f"{600 + k} midi 0x80 {30 + k} 0" for k in range(70)] + ["1000 midi 0xB0 64 0", "20000 end"]); c("the pedal lets go of seventy at once", rms(a, .8, 1) > LOUD and rms(a, 18, 20) < 2e-3)

@group
def panel_loop(c):
    """REC, PLAY, SEL"""
    L = tap(20, ARP) + tap(50, REC) + ["80 leds"] + note(500, 7, 200) + note(1000, 11, 200) + ["1100 leds"] + tap(1500, REC) + note(2000, 14, 200) + tap(2500, REC) + ["2700 leds"]
    a, s = mod(L + tap(6000, PLAY) + ["6300 leds"] + [f"7000 btn {SEL}", f"8000 up {SEL}", "8100 leds", "12000 end"]); c("REC leaves the keys with their part, blinks, records from the first key", leds(s)[ARP] == "1" and leds(s, 1)[REC] == "1" and leds(s, 1)[PLAY] == "0")
    c("plays by itself; PLAY stops, SEL held clears", leds(s, 2)[PLAY] == "1" and rms(a, 4.5, 6) > LOUD / 2 and leds(s, 3)[PLAY] == "2" and leds(s, 4)[SEL] == "0" and leds(s, 4)[PLAY] == "0" and rms(a, 11, 12) < 3e-3)
    a, s = mod(tap(50, REC) + note(300, 0) + note(2000, 0) + note(2050, 7) + tap(4000, REC) + ["4300 leds"] + tap(4400, REC) + ["6900 leds", "8300 leds", f"8400 btn {SEL}", f"9200 up {SEL}", "9300 leds", "30000 end"])
    c("DRONE's keys are taken too: the loop has them, dim", leds(s)[ARP] == "2" and [keys(s, n)[0] + keys(s, n)[7] for n in range(4)] == ["20", "02", "20", "00"], " ".join(keys(s, n)[:8] for n in range(4)))
    c("and with the loop they go", rms(a, 6, 8) > LOUD and rms(a, 29, 30) < 3e-3)
    a, s = mod(note(100, 0) + tap(500, REC) + ["700 leds"] + note(1500, 0) + note(1520, 7) + tap(2500, REC) + tap(2600, REC) + ["3000 leds", "4200 leds", "4300 end"])
    c("with a bed that sounds REC begins at once", leds(s)[REC] == "1" and keys(s)[0] == "1" and keys(s, 1)[0] + keys(s, 1)[7] == "20" and keys(s, 2)[0] + keys(s, 2)[7] == "02", keys(s, 1)[:8] + " " + keys(s, 2)[:8])
    st = f"{T}/bedloop"; mod(tap(50, REC) + note(300, 0) + note(1300, 0) + note(1320, 7) + tap(2300, REC) + tap(2400, REC) + [f"2500 btn {SAVE}", *note(2700, WHITE[0]), f"2900 up {SAVE}", "4500 end"], st)
    a, s = mod(tap(100, SAVE) + note(200, WHITE[0]) + ["1000 leds", "2000 leds", "2100 end"], st); c("a scene keeps it", keys(s)[0] + keys(s)[7] == "20" and keys(s, 1)[0] + keys(s, 1)[7] == "02", keys(s)[:8] + " " + keys(s, 1)[:8])

@group
def panel_scenes(c):
    """SAVE, and what the flash keeps"""
    st = f"{T}/state"
    for w in range(8):
        a, s = mod(tap(50, SAVE) + note(200, WHITE[w]) + ["5000 leds", "7000 end"])
        c(f"factory scene {w + 1}", (rms(a, 4, 7) > LOUD) == (w < 7) and np.abs(a).max() <= .985 and (w == 7 or "1" in leds(s)), f"{db(rms(a, 4, 7)):.0f} dB, crest {np.abs(a).max():.2f}")
    a, s = mod(note(100, 4) + [f"500 btn {SAVE}", f"1400 up {SAVE}", "1500 leds"] + note(1600, 0) + ["1900 leds"] + tap(2000, SAVE) + ["2100 leds"] + tap(2200, SAVE) + ["2300 leds", "2400 end"])
    c("SAVE held and let go: nothing; tapped twice: nothing", leds(s)[SAVE] == "2" and keys(s, 1)[0] == "1" and keys(s, 1)[4] == "1" and leds(s, 2)[SAVE] == "1" and leds(s, 3)[SAVE] == "2" and keys(s, 3)[4] == "1" and "bank 0" in s)
    L = note(100, 4) + note(150, 9) + [f"200 enc {K1} 5"] + tap(250, ARP) + tap(300, REC) + note(500, 12, 200) + note(900, 16, 200) + tap(1400, REC) + tap(1500, REC) + [f"2000 btn {SAVE}", *note(2200, WHITE[2]), f"2600 up {SAVE}", "4000 leds", "6000 end"]
    a, s = mod(L, st); c("SAVE held and a white key keeps it", "bank 1" in s and leds(s)[SAVE] == "2", s.split("\n")[1])
    q = np.abs(a[int(2.2 * SR):int(2.6 * SR)]).max(1); q = np.convolve(q < 1e-4, np.ones(441))[:-440]; c("the sound goes down for the flash and comes back", q.max() == 441 and rms(a, 3, 4) > LOUD)
    a, s = mod(["1000 leds"] + tap(1100, SAVE) + note(1200, WHITE[2]) + ["3500 leds"] + tap(3600, ARP) + ["3700 leds", "7000 end"], st)
    c("the next start is silent, with the settings", rms(a, .2, 1) < 1e-4 and "1" not in keys(s)); c("and has the scene: its notes and its loop", leds(s, 1)[PLAY] == "1" and keys(s, 2)[4] == "1" and keys(s, 2)[9] == "1" and rms(a, 3, 7) > LOUD, keys(s, 2))
    b = bytearray(open(st, "rb").read()); r = random.Random(5)
    for k in range(3):
        e = bytearray(b)
        for _ in range(900): e[r.randrange(8, len(e))] = r.randrange(256)
        e[4], e[248] = 0xB1, 0xB1; open(st + str(k), "wb").write(e)
        a, s = mod([l for w in range(8) for l in tap(100 + 1000 * w, SAVE) + note(200 + 1000 * w, WHITE[w])] + ["9000 end"], st + str(k), "ms")
    c("a damaged flash does no harm", np.abs(a).max() <= 1)

def fuzz_module(seed):
    r = random.Random(seed); t = 10; L = []
    for _ in range(420):
        t += r.choice((1, 5, 12, 30, 80, 250 if r.random() < .1 else 10)); k = r.random()
        if k < .3: L += note(t, r.randint(0, 26), r.choice((5, 50, 400)), r.choice((0, 40, 127)))
        elif k < .5: L += tap(t, r.randint(0, 13), r.choice((10, 10, 30, 700)))
        elif k < .75: L.append(f"{t} enc {r.randint(0, 6)} {r.choice((-20, -3, -1, 1, 2, 9, 40))}")
        elif k < .97: L.append(f"{t} midi {r.choice((0x90, 0x80, 0xB0, 0xE0, 0x91, 0xB1)):#x} {r.randint(0, 127)} {r.randint(0, 127)}")
        else: L.append(f"{t} {r.choice(('trans 5', 'trans -7', 'arp 1', 'arp 0', 'play 64 90', 'play 64 0'))}")
    x, _ = mod(L + [f"{t + 300} end"], f"{T}/fz{seed}", "ms"); return np.abs(x).max()
def _fm(k):
    def go(c): v = [fuzz_module(100 * k + s) for s in range(4)]; c("4 x 420 random moves under the sanitizers", max(v) <= .985, "crests " + " ".join(f"{a:.2f}" for a in v))
    go.__name__ = f"panel: fuzz {k}"; return go
for _k in range(4): group(_fm(_k))

# ---- what it is for, played on the panel alone: a bed, four layers over it, three scenes
def demo(out):
    from PIL import Image
    r = random.Random(3); L = []; beat = 60000 / 66; oct_ = {DRONE: 2, MELODY: 3}; pics = []
    def play(t, n, beats, p=MELODY, v=92):      # note n, on the key that has it
        k = n - 53 - 12 * (oct_[p] - 3); assert 0 <= k <= 26, (n, p); t += r.uniform(-8, 8) * (t > 0)
        L.extend([f"{int(t)} key {k} {v + r.randint(-7, 7)}", f"{int(t + beats * beat) - 25} off {k}"])
    def octave(t, p, d): oct_[p] += d; L.extend(tap(int(t), OCTU if d > 0 else OCTD, 40))
    def press(t, *b): [L.extend(tap(int(t) + 120 * i, x, 50)) for i, x in enumerate(b)]
    def turn(t, e, n, every=35): L.extend(f"{int(t + i * every)} enc {e} {1 if n > 0 else -1}" for i in range(abs(n)))
    def line(t, notes, v=92): [play(t + a * beat, n, l, v=v) for a, n, l in notes]
    def shot(t): pics.append(f"{T}/shot{len(pics)}.ppm"); L.append(f"{int(t)} shot {pics[-1]}")
    # the choir, key by key
    octave(100, DRONE, -1); play(500, 38, .5, DRONE); play(2300, 45, .5, DRONE); octave(3000, DRONE, 1)
    for i, n in enumerate((53, 60, 64)): play(3900 + 1500 * i, n, .5, DRONE)
    shot(8600); press(8700, ARP, FX); turn(9000, K3, 6); press(9400, HOME, REC)
    # REC: the piano sets the round, four bars; the Mellotron, the Moog and the organ come over it
    t = 10000; bar = 4 * beat
    line(t + 9, [(0, 74, 2), (2, 69, 1), (3, 72, 1), (4, 76, 3), (7, 74, 1), (8, 77, 2), (10, 76, 1), (11, 72, 1), (12, 69, 3.6)])
    shot(t + 3.1 * bar); press(t + 4 * bar, REC); turn(t + 4 * bar + 80, PRESETS, -1); octave(t + 4 * bar + 200, MELODY, 1)
    line(t + 4 * bar, [(1, 81, 3.6), (5, 79, 2.6), (8, 77, 3.6), (12, 76, 3.4)], 84)
    t += 8 * bar; turn(t - 300, PRESETS, -2); octave(t - 250, MELODY, -1); octave(t - 180, MELODY, -1)
    line(t, [(i, n, .7) for i, n in enumerate((50, 57, 62, 64, 48, 55, 60, 64, 46, 53, 58, 62, 45, 52, 57, 60))], 96)
    shot(t + 2.6 * bar); t += 4 * bar; press(t - 60, REC); turn(t - 200, PRESETS, -1); octave(t - 250, MELODY, 1); octave(t - 180, MELODY, 1)
    line(t, [(a + .04 * j, n, 3.7) for a, c in ((0, (74, 81)), (4, (72, 79)), (8, (74, 77)), (12, (72, 76))) for j, n in enumerate(c)], 76)
    t += 4 * bar; press(t, PLAY); L += [f"{int(t) + 700} btn {ARP}", f"{int(t) + 1500} up {ARP}"]
    # scenes: a tap of SAVE, a white key
    def scene(t, w, octs): press(t, SAVE); shot(t + 200); L.extend(note(int(t) + 300, WHITE[w])); oct_.update({DRONE: octs[0], MELODY: octs[1]})
    t += 7000; scene(t, 1, (2, 4)); line(t + 4500, [(0, 79, 1.4), (1.5, 82, .5), (2, 81, 1.8), (4, 77, 1.4), (5.5, 74, .5), (6, 75, 3.5), (10, 70, 1.4), (11.5, 74, .5), (12, 72, 3.5)])
    t += 20500; scene(t, 4, (2, 4)); turn(t + 4000, K1, 7, 420)
    line(t + 4300, [(0, 71, 1.5), (1.5, 74, .6), (2, 76, 2.1), (4, 79, .6), (4.5, 78, .6), (5, 74, 2.2), (7, 71, 1.1), (8, 69, .6), (8.5, 71, .6), (9, 67, 2.1), (11, 69, .6), (11.5, 66, .6), (12, 67, 4)])
    t += 21000; scene(t, 5, (1, 4)); line(t + 5500, [(0, 76, 2.2), (2, 74, 1.2), (3, 71, 3.2), (6, 72, 2.2), (8, 69, 4)]); shot(t + 9000)
    t += 15500; L += [f"{int(t)} btn {ARP}", f"{int(t) + 900} up {ARP}", f"{int(t) + 9500} end"]
    a, _ = mod(L); n = int(1.5 * SR); a[-n:] *= np.linspace(1, 0, n)[:, None] ** 2
    os.makedirs(out, exist_ok=True); w = wave.open(out + "/demo.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(a, -1, 1) * 32767).astype("<i2").tobytes()); w.close()
    im = Image.new("RGB", (4 * 480 + 5 * 24, 528), (48, 48, 56))
    for i, k in enumerate((0, 2, 4, 6)): im.paste(Image.open(pics[k]).resize((480, 480), 0), (24 + i * 504, 24))
    im.save(out + "/screens.png"); print(f"{out}/demo.wav: {len(a) / SR:.0f} s, crest {np.abs(a).max():.2f}; {out}/screens.png")

def main():
    with ThreadPoolExecutor(4) as ex: list(ex.map(lambda a: build(*a), [("e",), ("m",), ("es", *SAN), ("ms", *SAN)]))
    todo = [g for g in GROUPS if A.k in g.__name__]
    def go(g):
        c = Group()
        try: g(c)
        except BaseException as e: c("ran", False, f"{type(e).__name__}: {e}")
        return c
    bad = n = 0
    with ThreadPoolExecutor(os.cpu_count()) as ex:
        for g, c in zip(todo, ex.map(go, todo)):
            print(g.__name__.replace("_", ": ", 1) + (f" ({g.__doc__})" if g.__doc__ else "")); print("\n".join(c.lines), flush=True); bad += c.bad; n += len(c.lines)
    print(f"{n - bad} of {n} checks passed")
    if A.out: demo(A.out)
    shutil.rmtree(T)
    sys.exit(bad > 0)
if __name__ == "__main__": main()
