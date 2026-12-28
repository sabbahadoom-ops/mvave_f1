#!/usr/bin/env python3
"""The tanpura's sound against the web tanpura box (third-octave energies of its renders, fixtures/tanpura-reference.json:
the strings alone, averaged over 24 plucks, and the whole box for 24 s), then what a machine must not do.
Usage: tests/tanpura_test.py [--wav FILE]     (gcc, numpy)     --wav keeps a minute of it"""
import argparse, json, os, subprocess, tempfile, sys, wave
from concurrent.futures import ThreadPoolExecutor
import numpy as np
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser(); ap.add_argument("--wav"); A = ap.parse_args()
SR, bad, T = 44100, 0, tempfile.mkdtemp()
ED = 100 * 2 ** (np.arange(0, 21) / 3)
BASE = dict(sa=138.59, first=103.94, l0=.85, l1=.8, l2=.8, l3=1, cycle=4.8, jawari=.7, jiva=.5, sustain=.55, human=.4, reverb=.3, tone=.5)

def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}")
def bands(x):
    s = (np.abs(np.fft.rfft(x * np.hanning(len(x))[:, None], axis=0)) ** 2).sum(1)
    f = np.fft.rfftfreq(len(x), 1 / SR)
    return np.array([s[(f >= a) & (f < b)].sum() for a, b in zip(ED[:-1], ED[1:])]) + 1e-12
def run(kind, sec, seed, *more, exe="h", env=None, **p):
    f = tempfile.mktemp(dir=T)
    r = subprocess.run([f"{T}/{exe}", kind, f, str(sec), str(seed), *(f"{k}={v}" for k, v in {**BASE, **p}.items()), *more],
                       capture_output=True, text=True, env={**os.environ, **(env or {})})
    if r.returncode: raise SystemExit(f"host exit {r.returncode}: {r.stderr[-2000:]}")
    a = np.fromfile(f, "f4" if kind == "strings" else "i2").reshape(-1, 2).astype(float)
    os.unlink(f)
    return (a if kind == "strings" else a / 32768), [int(x) for x in r.stdout.split()]
def cut(a, t0, t1): return a[int(t0 * SR):int(t1 * SR)]
def db(x): return 20 * np.log10(np.sqrt((x ** 2).mean()) + 1e-12)
def build(exe, *flags):
    subprocess.run(["gcc", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Werror", *flags, "-I", R + "/modules/acidjam", "-o", f"{T}/{exe}",
                    R + "/tests/tp_host.c", R + "/modules/tanpura/tp_engine.c", "-lm"], check=True)
build("h"); build("san", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")
ref = json.load(open(R + "/tests/fixtures/tanpura-reference.json"))

with ThreadPoolExecutor(os.cpu_count()) as ex:
    print("the strings, one pluck, against the web's")
    for c in ref["strings"]:
        n = 24
        got = [np.zeros(20) for _ in c["windows"]]
        for a, _ in ex.map(lambda k: run("strings", 8, k + 1, f"pluck={1 << c['pluck']}", **c["p"]), range(n)):
            for g, w in zip(got, c["windows"]): g += bands(cut(a, *w)) / n
        lv, rm = [], []
        for g, b in zip(got, c["bands_db"]):
            b = np.array(b); d = 10 * np.log10(g) - b; ok = b > b.max() - 50
            lv.append(10 * np.log10(g.sum() / (10 ** (b / 10)).sum())); rm.append(np.sqrt((d[ok] ** 2).mean()))
        check(c["name"], max(map(abs, lv)) < 0.5 and max(rm) < 2, f"level within {max(map(abs, lv)):.2f} dB, third-octaves {max(rm):.1f} dB rms at worst")
    print("the whole box, playing, against the web's")
    for c in ref["box"]:
        g = sum(bands(cut(a, 5, 29)) for a, _ in ex.map(lambda k: run("box", 30, k, "on=1", **c["p"]), range(3, 9))) / 6
        d = 10 * np.log10(g) - np.array(c["bands_db"]); d -= d.mean()
        check(c["name"], np.sqrt((d ** 2).mean()) < c["limit"], f"third-octaves {np.sqrt((d ** 2).mean()):.1f} dB rms (limit {c['limit']}), worst {abs(d).max():.1f}")

print("the machine")
a, n = run("box", 122, 5, "on=1")
check("a round of 4.8 s, four strings", all(abs(x - 25.5) < 1 for x in n[1:]), f"{n[1:]} plucks in 122 s; at most {n[0]} partials")
check("loud enough, never clipped", -18 < db(cut(a, 5, 120)) < -12 and abs(a).max() < 0.97, f"{db(cut(a, 5, 120)):.1f} dB rms, peak {abs(a).max():.2f}")
b, _ = run("box", 20, 5, "on=1", env={"ONE": "1"})
check("one core or two: the same", db(b - a[:len(b)]) < -95, f"{db(b - a[:len(b)]):.0f} dB")
b, _ = run("box", 20, 5, "on=1", "twice=1", "fail=900")
check("core 1 fails: goes on", db(b - a[:len(b)]) < -95, f"{db(b - a[:len(b)]):.0f} dB")
a, _ = run("strings", 12, 5, "on=1", "@6:on=0")
check("off: rings out in 1.5 s", db(cut(a, 6.0, 6.4)) > -40 and abs(cut(a, 7.6, 12)).max() == 0)
a, _ = run("box", 20, 5, "on=1", "@6:on=0")
check("off: the room dies away", db(cut(a, 16, 20)) < -80, f"{db(cut(a, 16, 20)):.0f} dB after 10 s")
a, _ = run("strings", 12, 5, "on=1", "@6:retune=15", "@6:sa=164.81", "@6:first=123.47")
s = np.abs(np.fft.rfft(cut(a, 7.5, 11.5).sum(1) * np.hanning(4 * SR), 1 << 20)); f = np.fft.rfftfreq(1 << 20, 1 / SR)
def at(x): return 10 * np.log10((s[(f > x * .995) & (f < x * 1.005)] ** 2).max())
check("a new Sa: the old one is gone", at(164.81) - at(138.59) > 40, f"{at(164.81) - at(138.59):.0f} dB apart")
h = np.diff(a.sum(1), 2); q = abs(h[int(5 * SR):int(5.95 * SR)]).max()
check("a new Sa: no click", abs(h[int(5.99 * SR):int(6.04 * SR)]).max() < 1.5 * q)
for sa in (46.25, 138.59, 392.0):               # the played pitch, from a long quiet string
    a, _ = run("strings", 8, 3, "pluck=2", sa=sa, human=0)
    s = np.abs(np.fft.rfft(cut(a, 1, 7).sum(1) * np.hanning(6 * SR), 1 << 22)); f = np.fft.rfftfreq(1 << 22, 1 / SR)
    m = (f > sa * .97) & (f < sa * 1.03); p = f[m][s[m].argmax()]
    check(f"in tune at {sa} Hz", abs(1200 * np.log2(p / sa)) < 1.2, f"{1200 * np.log2(p / sa):+.2f} cents")
for k, p in enumerate((dict(sa=43.65, first=32.7, cycle=2.4, jawari=1, jiva=1, sustain=1, human=1, reverb=1, tone=0), dict(sa=415, first=392, cycle=10, jawari=0, jiva=0, sustain=0, human=0, reverb=0, tone=1))):
    a, n = run("box", 30, 5, "on=1", "@8:retune=15", "@12:pluck=15", "@12.2:pluck=15", "@20:on=0", "@20.5:on=1", exe="san", **p)
    check(f"all knobs at one end, under the sanitizers ({k + 1})", abs(a).max() < 1 and db(a) > -40, f"at most {n[0]} partials, peak {abs(a).max():.2f}")
if A.wav:
    a, _ = run("box", 60, 11, "on=1", "@52:on=0")
    w = wave.open(A.wav, "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes((a * 32767).astype("<i2").tobytes()); w.close()
sys.exit(bool(bad))
