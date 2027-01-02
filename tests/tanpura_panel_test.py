#!/usr/bin/env python3
"""The whole tanpura module on a computer (tests/fm1_host.c): played by its keys, knobs and MIDI.
Usage: tests/tanpura_panel_test.py [--dock DIR] [--out DIR]     (gcc, numpy, pillow)
--dock: a checkout of joakimeriksson/fm1-dock (default $FM1_DOCK, else ../fm1-dock); --out keeps the demo and the screens."""
import argparse, os, random, struct, subprocess, sys, tempfile, wave
from concurrent.futures import ThreadPoolExecutor
import numpy as np
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser()
ap.add_argument("--dock", default=os.environ.get("FM1_DOCK", os.path.join(os.path.dirname(R), "fm1-dock")))
ap.add_argument("--out")
A = ap.parse_args()
OCTD, OCTU, FX, SEL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC = range(14)
ENC_SEL, ENC_ALG, K1, K2, K3, K4, PRESETS = range(7)
SR, bad, T = 44100, 0, tempfile.mkdtemp()

def build(name, *flags):
    fw = A.dock + "/firmware"; m = R + "/modules/tanpura/"
    subprocess.run(["gcc", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Wdouble-promotion", "-Werror", "-Wno-unused-function",
                    "-Wno-missing-field-initializers", *flags, "-I", R + "/modules/acidjam", "-I", fw + "/dock", "-isystem", fw + "/src",
                    "-isystem", fw + "/gen", "-o", f"{T}/{name}", R + "/tests/fm1_host.c", m + "tanpura.c", m + "tp_engine.c"], check=True)
def tap(t, b, hold=20): return [f"{t} btn {b}", f"{t + hold} up {b}"]
def key(t, k): return [f"{t} key {k} 90", f"{t + 30} off {k}"]
def run(lines, state=None, exe="h"):
    raw = tempfile.mktemp(dir=T)
    lines = sorted(lines, key=lambda s: int(s.split()[0]))
    p = subprocess.run([f"{T}/{exe}", raw, *([state] if state else [])], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if p.returncode: raise SystemExit(f"host exit {p.returncode}: {p.stderr[-2000:]}")
    a = np.fromfile(raw, "i2").reshape(-1, 2).astype(float) / 32768
    os.unlink(raw)
    return a, p.stdout
KN = "tone jawari sustain reverb lv0 lv1 lv2 lv3 jiva human fine1 a4".split()
def song(b): return dict(zip(["key", "oct", "fine", "first", "even", "cycle"] + KN, struct.unpack("<BbbBBB12h", b)))
def state(lines, end, st=None):                 # what is kept: the song as it stands, its number, the saved ones
    st = st or tempfile.mktemp(dir=T)
    a, s = run(lines + [f"{end} end"], st)
    b = open(st, "rb").read()
    n, m = struct.unpack("<I", b[:4])[0], struct.unpack("<I", b[244:248])[0]
    live = song(b[8:38]) if n else None
    return live, b[5] if n else None, [song(b[252 + 30 * i:282 + 30 * i]) for i in range(16)] if m else None, a, s
def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}")
def cut(a, t0, t1): return a[int(t0 * SR):int(t1 * SR)]
def rms(a, t0, t1): return float(np.sqrt((cut(a, t0, t1) ** 2).mean()))
def pitch(a, t0, t1, near):                     # the strongest partial within a semitone
    x = cut(a, t0, t1).sum(1); s = np.abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 21)); f = np.fft.rfftfreq(1 << 21, 1 / SR)
    m = (f > near * 2 ** (-1 / 12)) & (f < near * 2 ** (1 / 12))
    return f[m][s[m].argmax()]
def cents(f, g): return 1200 * np.log2(f / g)
def hz(n): return 440 * 2 ** ((n - 69) / 12)
def only(*lv): return tap(12, EDIT, 5) + [f"{14 + i} enc {K1 + i} -60" for i in range(4) if i not in lv] + tap(20, ENV, 5)      # the other strings rest
STILL = tap(1, GLO, 5) + [f"3 enc {K2} -60"] + tap(8, ENV, 2)                                                     # no human touch: the pitch alone

build("h"); build("san", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")
print("switching on, and the Sa")
a, s = run(["10 leds"] + tap(50, PLAY) + ["100 leds"] + tap(6000, PLAY) + ["6100 leds", "20000 end"])
L = s.split("\n")
check("silent until PLAY, then it plays, then it dies away", abs(cut(a, 0, .05)).max() == 0 and rms(a, 1, 6) > .05 and rms(a, 15, 20) < 1e-4)
loud = np.flatnonzero(np.ptp(a[:len(a) // 256 * 256].reshape(-1, 256, 2), axis=1).max(1) > 32 / 32768)[-1] * 256 / SR
check("quiet enough for the host to write the settings", loud - 6 < 8, f"{loud - 6:.1f} s after PLAY (and 1.5 s more)")
check("PLAY lights up", (L[0][PLAY], L[1][PLAY], L[2][PLAY]) == ("2", "1", "2"))
check("of the keys only the Sa's, C#3, is lit", [i for i in range(27) if L[0][14 + i] != "0"] == [8])
check("FX, LFO, ARP and REC are dark, ENV is the page", L[0][FX] == L[0][LFO] == L[0][ARP] == L[0][REC] == "0" and (L[0][ENV], L[0][EDIT], L[0][GLO]) == ("1", "2", "2"))
a, _ = run(tap(10, PLAY) + [f"{t} midi 0x90 49 100" for t in range(10, 3000, 20)] + ["3000 end"])
check("repeated Sa keeps the strings playing", rms(a, 1, 2.9) > .01)
for nm, ls, n in (("a key", key(40, 11), 52), ("the lowest key", key(40, 0), 41), ("the highest, an octave up", key(40, 26) + tap(80, OCTU), 79), ("an octave down", tap(40, OCTD), 37),
                  ("a MIDI note", ["40 midi 0x90 45 90", "50 midi 0x80 45 0"], 45), ("a MIDI note out of reach", ["40 midi 0x90 100 90"], 76), ("a MIDI note an octave lower", ["40 midi 0x90 33 90"], 33)):
    l, _, _, a, s = state(STILL + only(1) + ls + tap(300, PLAY) + ["1900 leds"], 6000)
    f = pitch(a, 1.6, 5.9, hz(n)); k = l["key"]
    check(f"{nm} is the Sa", 41 + 12 * l["oct"] + k == n and abs(cents(f, hz(n))) < 2 and s[14:41].count("1") == 1 and s[14 + k] == "1", f"{f:.2f} Hz, {cents(f, hz(n)):+.1f} cents")
a, _ = run(STILL + only(1, 2, 3) + tap(50, PLAY) + key(5000, 11) + ["9000 end"])
s1 = np.abs(np.fft.rfft(cut(a, 5.6, 8.9).sum(1) * np.hanning(len(cut(a, 5.6, 8.9))), 1 << 20)); f = np.fft.rfftfreq(1 << 20, 1 / SR)
at = lambda x: 20 * np.log10(s1[(f > x * .99) & (f < x * 1.01)].max())
check("another key while it plays: the old Sa goes", at(hz(52)) - at(hz(49)) > 30, f"{at(hz(52)) - at(hz(49)):.0f} dB under the new one")

print("the first string, tuning, tempo")
ls = STILL + only(0) + tap(50, PLAY) + tap(5000, SEL) + tap(10000, SEL) + tap(15000, SEL) + ["20000 end"]
a, _ = run(ls)
r = [pitch(a, t + .5, t + 4.5, hz(49) * q) / hz(49) for t, q in ((0, .75), (5, 2 / 3), (10, 15 / 16), (15, .75))]
check("SEL: PA, MA, NI, PA, heard at once", max(abs(cents(x, q)) for x, q in zip(r, (.75, 2 / 3, 15 / 16, .75))) < 2, " ".join(f"{x:.4f}" for x in r))
a, _ = run(STILL + only(1) + tap(50, PLAY) + [f"2000 enc {ENC_SEL} 25", "4900 end"])
f0, f1 = pitch(a, 1.2, 1.95, hz(49)), pitch(a, 2.2, 4.8, hz(49))
check("SELECT tunes the string while it rings", abs(cents(f1, f0) - 25) < 2, f"{cents(f1, f0):+.1f} cents for 25 clicks")
l, _, _, a, _ = state(STILL + only(0) + tap(40, SEL) + tap(70, SEL) + tap(100, GLO) + [f"130 enc {K3} -92"] + tap(200, PLAY), 6000)
check("DETAIL, knob 3: NI down to the flat one", l["fine1"] == -92 and abs(cents(pitch(a, .5, 5, hz(49) * 8 / 9), hz(49) * 8 / 9)) < 2)
l, _, _, a, _ = state(STILL + only(1) + tap(40, GLO) + [f"60 enc {K4} 100"] + tap(200, PLAY), 6000)
check("A4 stops at 466", l["a4"] == 466 and abs(cents(pitch(a, 1.4, 5.9, hz(49) * 466 / 440), hz(49) * 466 / 440)) < 2)
def onsets(a):                                  # a pluck: the finger's noise and all that is new above 5 kHz
    h = np.diff(a[:, 0], 3); e = np.sqrt(np.convolve(h ** 2, np.ones(128) / 128)[::64]); o = []
    for i in range(8, len(e)):
        if e[i] > 2.5 * e[i - 8] and e[i] > 1e-4 and (not o or i - o[-1] > 200): o.append(i)
    return np.array(o) * 64 / SR
gap = {}
for nm, ls in (("as it comes", []), ("ALGORITHM to the right", [f"30 enc {ENC_ALG} 10"]), ("SEQ", tap(30, SEQ))):
    a, _ = run(STILL + [f"20 enc {K3} -100", f"21 enc {K4} -100", f"22 enc {K1} -100", f"23 enc {K2} -100"] + ls + tap(50, PLAY) + ["11000 end"]); gap[nm] = np.diff(onsets(a))
g = gap["as it comes"]; check("1 1 1 2 in 4.8 s", len(g) > 7 and abs(g[:8] - np.tile([.96, .96, .96, 1.92], 2)).max() < .03, " ".join(f"{x:.2f}" for x in g))
g = gap["ALGORITHM to the right"]; check("ALGORITHM to the right is faster: 3.8 s", abs(g[:4].sum() - 3.8) < .03, " ".join(f"{x:.2f}" for x in g[:4]))
g = gap["SEQ"]; check("SEQ: all alike", abs(g[:7] - 1.2).max() < .03, " ".join(f"{x:.2f}" for x in g[:7]))

print("the knobs")
ls = []
for i, b in enumerate((ENV, EDIT, GLO)): ls += tap(10 + 40 * i, b) + [f"{35 + 40 * i + k} enc {K1 + k} {-1 - k}" for k in range(4)]
l, _, _, _, _ = state(ls, 2500)
check("each page's four", [l[k] for k in KN] == [48, 66, 49, 22, 83, 76, 74, 92, 48, 36, -3, 436], str([l[k] for k in KN]))
b0, _ = run(tap(50, PLAY) + ["6000 end"])
for nm, k, c in (("TONE to LADIES", K1, -50), ("TONE to GENTS", K1, 50), ("JAWARI", K2, -50), ("SUSTAIN", K3, -50), ("REVERB", K4, 40)):
    a, _ = run([f"25 enc {k} {c}"] + tap(50, PLAY) + ["6000 end"])
    s = [np.abs(np.fft.rfft(cut(x, 1, 6).sum(1))) ** 2 for x in (a, b0)]; f = np.fft.rfftfreq(5 * SR, 1 / SR); hi = [10 * np.log10(x[(f > 3500) & (f < 9000)].sum()) for x in s]
    check(nm, abs(cut(a - b0, 1, 6)).max() > .02 and abs(a).max() < 1 and (k != K1 or (hi[0] - hi[1]) * c < -100), f"over 3.5 kHz {hi[0] - hi[1]:+.1f} dB, peak {abs(a).max():.2f}")
a, _ = run(only(3) + tap(50, PLAY) + tap(4000, EDIT) + [f"4030 enc {K4} -100", "7000 end"])
check("a string turned down goes at once", rms(a, 6.4, 7) < .1 * rms(a, 3.5, 4))

print("songs and memory")
st = T + "/state"
l, n, bank, _, s = state([f"10 enc {PRESETS} 1"] + key(100, 9) + tap(200, SAVE) + [f"400 enc {ENC_ALG} 8"], 4000, st)
check("SAVE: a tap saves the song, what changes after is only kept", bank[1]["key"] == 9 and bank[1]["cycle"] == 48 and (n, l["key"], l["cycle"]) == (1, 9, 40) and "bank 1" in s)
check("the songs it comes with", [(x["key"], x["first"]) for x in bank[2:10]] == [(8, 1), (8, 2), (11, 0), (9, 0), (7, 0), (6, 0), (4, 0), (8, 0)])
l, n, _, _, _ = state(["10 leds"], 3000, st); check("the next start has it", (n, l["key"], l["cycle"]) == (1, 9, 40))
l, n, _, _, _ = state(tap(20, SAVE, 700), 3000, st); check("SAVE held: back to the saved one", (n, l["key"], l["cycle"]) == (1, 9, 48))
l, n, _, _, _ = state(["20 midi 0xC0 3 0"], 3000); check("a MIDI program is a song", (n, l["first"]) == (3, 2))
l, n, _, _, _ = state([f"{20 + 40 * i} enc {PRESETS} -1" for i in range(3)], 3000); check("PRESETS goes round", n == 13)
a, _ = run(tap(50, PLAY) + [f"{3000 + 60 * i} enc {PRESETS} 1" for i in range(8)] + ["8000 end"])
check("through the songs while it plays: only the last one is plucked", len([x for x in onsets(a) if 2.95 < x < 3.8]) == 1 and abs(a).max() < 1)

print("pedal, HOME, the second core")
_, s = run(["10 midi 0xB0 64 127", "20 midi 0xB0 64 127", "30 leds", "40 midi 0xB0 64 0", "50 leds", "60 midi 0xB2 64 90", "70 leds", "80 midi 0xB9 64 0", "81 midi 0xB9 64 127", "90 leds", "100 end"])
check("each time the pedal goes down: on, off", [x[PLAY] for x in s.split("\n")[:4]] == list("1122"))
_, s = run(tap(10, GLO) + ["50 leds"] + tap(60, HOME) + ["100 leds"] + tap(110, EDIT) + ["140 leds", f"150 btn {HOME}", f"1700 up {HOME}", "1750 leds", "1800 end"])
check("HOME is the SOUND page, held it is the dock's", [x[ENV] for x in s.split("\n")[:4]] == list("2122"))
a, _ = run(tap(50, PLAY) + ["5000 end"]); c, _ = run(["0 core1fail"] + tap(50, PLAY) + ["5000 end"])
check("the second core failing: the same sound", abs(a - c).max() < 3e-4, f"differs by {abs(a - c).max():.5f}")

def fuzz(seed):
    r = random.Random(seed); t = 0; ls = []
    for _ in range(1200):
        t += r.choice([0, 1, 5, 20, 60]); k = r.random()
        ls.append(f"{t} " + (f"btn {r.randrange(14)}" if k < .2 else f"up {r.randrange(14)}" if k < .35 else f"enc {r.randrange(7)} {r.choice([-300, -20, -3, -1, 1, 3, 20, 300])}" if k < .65
                  else f"key {r.randrange(27)} {r.randrange(128)}" if k < .8 else f"off {r.randrange(27)}" if k < .88
                  else f"midi {r.choice([0x90, 0x80, 0x99, 0xB0, 0xC0, 0xE0, 0xF8])} {r.choice([64, 123, r.randrange(128), r.randrange(16)])} {r.randrange(128)}"))
    a, _ = run(ls + [f"{t + 500} end"], exe="san")
    return abs(a).max()
print("fuzz (address and undefined-behaviour sanitizers)")
with ThreadPoolExecutor(os.cpu_count()) as ex: pk = list(ex.map(fuzz, range(16)))
check("16 x 1200 random moves", max(pk) < 1, f"peaks {min(pk):.2f}..{max(pk):.2f}")

if A.out:
    from PIL import Image
    os.makedirs(A.out, exist_ok=True)
    D = tap(100, PLAY) + [f"7300 shot {T}/1.ppm"] + key(14000, 11) + [f"{20000 + 25 * i} enc {K1} -1" for i in range(40)]           # C#, E, towards LADIES
    D += [f"26000 enc {PRESETS} 1", f"26040 enc {PRESETS} 1", f"26080 enc {PRESETS} 1"] + tap(27000, EDIT) + tap(30000, GLO) + [f"31500 shot {T}/2.ppm"]    # marwa: NI
    D += tap(39000, HOME) + tap(40000, PLAY) + [f"43000 enc {PRESETS} -1"] + tap(43500, SAVE) + [f"43900 shot {T}/3.ppm", "46000 end"]
    subprocess.run([f"{T}/h", f"{T}/demo.raw"], input="\n".join(sorted(D, key=lambda s: int(s.split()[0]))) + "\n", text=True, check=True, capture_output=True)
    w = wave.open(A.out + "/tanpura-demo.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(open(T + "/demo.raw", "rb").read()); w.close()
    im = Image.new("RGB", (3 * 480 + 4 * 24, 528), (48, 48, 56))
    for i in range(3): im.paste(Image.open(f"{T}/{i + 1}.ppm").resize((480, 480), 0), (24 + i * 504, 24))
    im.save(A.out + "/tanpura-screens.png")
sys.exit(bool(bad))
