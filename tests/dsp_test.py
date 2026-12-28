#!/usr/bin/env python3
"""The module's 303 and 606 against the web jam box's references (renders of the original C++).
Usage: tests/dsp_test.py   (gcc, numpy)"""
import os, subprocess, sys, tempfile
import numpy as np
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
F = os.path.join(R, "tests/fixtures")
M = os.path.join(R, "modules/acidjam")
bad = 0

def db(e, r): return 10 * np.log10((e ** 2).sum() / (r ** 2).sum() + 1e-30)
def check(name, value, limit, unit="dB"):
    global bad
    ok = value <= limit
    bad += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {name}: {value:.2f} {unit} (limit {limit})")
def bands(x):                                   # third-octave energies
    s = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    f = np.fft.rfftfreq(len(x), 1 / 48000)
    c = 2000 * 2 ** (np.arange(0, 10) / 3)
    return np.array([s[(f >= a) & (f < a * 2 ** (1 / 3))].sum() for a in c])

with tempfile.TemporaryDirectory() as d:
    exe = d + "/h"
    subprocess.run(["gcc", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Werror", "-Wdouble-promotion", "-o", exe,
                    f"{R}/tests/dsp_host.c", f"{M}/aj_303.c", f"{M}/aj_606.c", "-lm"], check=True)
    subprocess.run([exe, "303", f"{F}/events.txt", d + "/b", "144000"], check=True)
    subprocess.run([exe, "606", f"{F}/super606-events.txt", d + "/d", "153600"], check=True)
    b = np.fromfile(d + "/b", "f4").astype(float)
    k = np.fromfile(d + "/d", "f4").astype(float)
rb = np.fromfile(F + "/open303-reference.f64")
rk = np.fromfile(F + "/super606-reference.f32", "f4").astype(float)
print("303")
check("saw, difference", db(b[:72000] - rb[:72000], rb[:72000]), -35)
check("square, both, full resonance, difference", db(b[72000:] - rb[72000:], rb[72000:]), -25)
print("606")
for n, t, lim in (("bd", 0, -80), ("sd", .25, -50), ("lt", .7, -80), ("ht", .82, -80)):
    i = int(t * 48000)
    check(f"{n}, difference", db(k[i:i + 2400] - rk[i:i + 2400], rk[i:i + 2400]), lim)
for n, t, ln in (("ch", .125, .1), ("oh", .375, .12), ("ch", .55, .14), ("cy", 1, .19), ("oh", 1.5, .45)):
    i, j = int(t * 48000), int((t + ln) * 48000)
    check(f"{n}, level", abs(10 * np.log10((k[i:j] ** 2).sum() / (rk[i:j] ** 2).sum())), 0.5)
    check(f"{n}, worst third-octave from 2 kHz", np.abs(10 * np.log10(bands(k[i:j]) / bands(rk[i:j]))).max(), 2.5)
sys.exit(bool(bad))
