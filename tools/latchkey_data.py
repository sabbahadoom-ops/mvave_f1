#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Makes modules/latchkey/lk_data.c: the two tapes of LATCHKEY's Mellotron and the partials and hammers of its grand
piano, from recordings in the public domain (CC0 1.0). Needs numpy, scipy, and checkouts of
  https://github.com/sgossner/VSCO-2-CE   (flute, violin and cello sections; Versilian Studios)
  https://github.com/sgossner/VCSL        (Grand Piano, Steinway B)
Usage: tools/latchkey_data.py VSCO_DIR VCSL_DIR [--wav DIR]     (--wav: what was made, to listen to)

No recording of a Mellotron is used: the ones that go round may be given away but not sold, which the GPL cannot
carry. These are sections and a flute recorded as the tapes were (one note, held), put through what a tape and its
head do to them: no lows, no highs, a little pressed together, level."""
import argparse, os, struct, sys, wave
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from scipy import signal, optimize

ap = argparse.ArgumentParser()
ap.add_argument("vsco"); ap.add_argument("vcsl"); ap.add_argument("--wav")
A = ap.parse_args()
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TR = 14700                                      # the tapes' rate: 7.3 kHz is all an M400's head gives
HR = 22050                                      # the module's half rate

def rd(path):
    b = open(path, "rb").read(); i = 12
    while i + 8 <= len(b):
        k, n = b[i:i + 4], struct.unpack("<I", b[i + 4:i + 8])[0]; d = b[i + 8:i + 8 + n]
        if k == b"fmt ": _, ch, sr, _, _, bits = struct.unpack("<HHIIHH", d[:16])
        if k == b"data":
            if bits == 16: x = np.frombuffer(d[:n // 2 * 2], "<i2") / 32768
            elif bits == 24:
                a = np.frombuffer(d[:n // 3 * 3], "u1").reshape(-1, 3).astype(np.int32)
                x = (((a[:, 0] | a[:, 1] << 8 | a[:, 2] << 16) ^ 0x800000) - 0x800000) / 8388608
            else: raise SystemExit(f"{path}: {bits} bits")
            return x[:len(x) // ch * ch].reshape(-1, ch), sr
        i += 8 + n + (n & 1)

# ---- IMA ADPCM, 4 bits a sample, the low half of a byte first
STEP = [int(x) for x in """7 8 9 10 11 12 13 14 16 17 19 21 23 25 28 31 34 37 41 45 50 55 60 66 73 80 88 97 107 118 130 143 157
173 190 209 230 253 279 307 337 371 408 449 494 544 598 658 724 796 876 963 1060 1166 1282 1411 1552 1707 1878 2066 2272 2499
2749 3024 3327 3660 4026 4428 4871 5358 5894 6484 7132 7845 8630 9493 10442 11487 12635 13899 15289 16818 18500 20350 22385
24623 27086 29794 32767""".split()]
IDX = [-1, -1, -1, -1, 2, 4, 6, 8]
def one(c, p, i):
    s = STEP[i]; d = (s >> 3) + (s if c & 4 else 0) + (s >> 1 if c & 2 else 0) + (s >> 2 if c & 1 else 0)
    p = p - d if c & 8 else p + d
    return max(-32768, min(32767, p)), max(0, min(88, i + IDX[c & 7]))
def adpcm(x, mark=-1, i=0):                     # the codes, and the decoder's state before sample `mark`; two samples looked ahead
    v = np.clip(np.round(x * 32767), -32768, 32767).astype(int).tolist() + [0]
    p, out, st = 0, [], (0, 0)
    def near(t, p, i):
        d = t - p; s = STEP[i]; m = min(7, abs(d) * 4 // s); sg = 8 if d < 0 else 0
        return [sg | c for c in {max(0, m - 1), m, min(7, m + 1)}]
    for n in range(len(v) - 1):
        if n == mark: st = (p, i)
        best = None
        for c in near(v[n], p, i):
            p1, i1 = one(c, p, i)
            e = (p1 - v[n]) ** 2 + min((one(c2, p1, i1)[0] - v[n + 1]) ** 2 for c2 in near(v[n + 1], p1, i1))
            if best is None or e < best[0]: best = (e, c, p1, i1)
        _, c, p, i = best; out.append(c)
    if len(out) & 1: out.append(0)
    return bytes(out[k] | out[k + 1] << 4 for k in range(0, len(out), 2)), st
def decode(b, n, i=0):
    p, o = 0, []
    for k in range(n):
        p, i = one(b[k >> 1] >> (4 * (k & 1)) & 15, p, i); o.append(p)
    return np.array(o) / 32768

# ---- the tapes
STR = A.vsco + "/Strings/"
STRINGS = [(43, STR + "Cello Section/susvib/susvib_G1_v3_1.wav"), (50, STR + "Cello Section/susvib/susvib_D2_v3_1.wav"),
           (57, STR + "Violin Section/susVib/VlnEns_susVib_A2_v2.wav"), (62, STR + "Violin Section/susVib/VlnEns_susVib_D3_v2.wav"),
           (69, STR + "Violin Section/susVib/VlnEns_susVib_A3_v2.wav"), (76, STR + "Violin Section/susVib/VlnEns_susVib_E4_v2.wav")]
FLT = A.vsco + "/Woodwinds/Flute/susvib/LDFlute_susvib_"
FLUTE = [(60, FLT + "C3_v1_1.wav"), (69, FLT + "A3_v1_1.wav"), (76, FLT + "E4_v1_1.wav"), (84, FLT + "C5_v1_1.wav")]

def pitch(x, sr, note, secs=2):                         # the real one, within half a semitone of note: the strongest sum of its harmonics
    f = 440 * 2 ** ((note - 69) / 12); n = min(len(x), secs * sr)
    X = np.abs(np.fft.rfft(x[:n] * np.hanning(n), 1 << 19)); df = sr / (1 << 19)
    c = f * 2 ** (np.linspace(-50, 50, 401) / 1200)
    s = sum(np.array([X[int(round(q * h / df))] for q in c]) for h in range(1, 7) if f * h < 6000)
    return c[s.argmax()]
def mean_pitch(x, sr, hz):                      # cents off hz, as the ear averages a vibrato: how fast its first harmonics turn, by how loud they are
    t = np.arange(len(x)) / sr; num = den = 0.0
    for h in (1, 2, 3):
        if h * hz > .42 * sr: break
        z = x * np.exp(-2j * np.pi * h * hz * t); sos = signal.butter(4, min(.045 * h * hz, .3 * hz), "low", fs=sr, output="sos")
        z = signal.sosfilt(sos, z.real) + 1j * signal.sosfilt(sos, z.imag); q = z[1:] * np.conj(z[:-1])
        num += (np.angle(q) * np.abs(q)).sum() * sr / (2 * np.pi) / h; den += np.abs(q).sum()
    return 1200 * np.log2(1 + num / den / hz)
def tape(path, note, off, secs, lead, xf, hp, lp, strings):
    x, sr = rd(path); m = x.mean(1)
    a = np.abs(m); on = int(np.argmax(a > (.12 if strings else .05) * np.percentile(a, 99)))
    m = m[max(0, on - int(.008 * sr)):][:int(9 * sr)]
    f = pitch(m[int(.6 * sr):], sr, note)
    f *= 2 ** (off / 1200)
    to = TR * f / (440 * 2 ** ((note - 69) / 12))                # in tune: resampled by what it is off
    g = np.gcd(int(round(to)), sr); m = signal.resample_poly(m, int(round(to)) // g, sr // g)
    m = signal.sosfilt(signal.butter(2, hp, "high", fs=TR, output="sos"), m)
    m = signal.sosfilt(signal.butter(2, lp, "low", fs=TR, output="sos"), m)
    e = np.sqrt(signal.sosfiltfilt(signal.butter(1, 2.5 if strings else 1.2, "low", fs=TR, output="sos"), m ** 2).clip(1e-12))
    ref = np.median(e[TR // 2:4 * TR]); gain = np.clip(ref / e, .4, 4 if strings else 2.)   # level, as they played to a meter
    m = m * gain
    m = m / np.sqrt((m[TR // 2:3 * TR] ** 2).mean()) * .16
    m = np.tanh(m * 1.6) / 1.6                                  # the tape
    n, q = int(secs * TR), int(xf * TR)
    best = (-9, 0, 0)                           # where the loop's end sounds most like its start
    for s in range(int(lead * TR), int((lead + .25) * TR), 7):
        ref_ = m[s - q:s]; lo = n - int(.2 * TR) if n - int(.2 * TR) > s + TR // 2 else s + TR // 2
        seg = m[lo - q:n]
        c = signal.correlate(seg, ref_, "valid", method="fft"); en = np.sqrt(np.convolve(seg ** 2, np.ones(q), "valid") * (ref_ ** 2).sum())
        k = int((c / en).argmax()); r = float((c / en)[k])
        if r > best[0]: best = (r, s, lo + k)
    r, s, e_ = best
    o = m[:e_].copy(); w = np.linspace(0, 1, q)
    a_, b_ = np.cos(w * np.pi / 2), np.sin(w * np.pi / 2)
    if r > 0: nrm = np.sqrt(a_ ** 2 + b_ ** 2 + 2 * a_ * b_ * r); a_, b_ = a_ / nrm, b_ / nrm     # as loud through the seam
    o[e_ - q:e_] = m[e_ - q:e_] * a_ + m[s - q:s] * b_
    o[:30] *= np.linspace(0, 1, 30)
    o *= .7 / max(.7, np.abs(o).max())
    return o, s, e_, r, f

blob, rows, listen = bytearray(), [], {}
def put(b):
    at = len(blob); blob.extend(b)
    while len(blob) & 3: blob.append(0)
    return at
def made(name, note, path, cfg):                 # one tape, in tune as it goes round and not only as it was recorded
    off = 0.0; to = 440 * 2 ** ((note - 69) / 12)
    best = None
    for _ in range(6):                          # (each time the loop falls elsewhere: the one that is nearest)
        c = tape(path, note, off, **cfg); o, s = c[0], c[1]
        err = mean_pitch(np.concatenate([o] + [o[s:]] * 4)[int(.3 * TR):int(4.3 * TR)], TR, to)
        if best is None or abs(err) < best[0]: best = (abs(err), c)
        if abs(err) < .5: break
        off += err
    o, s, e, r, f = best[1]
    b, st = adpcm(o, s); d = decode(b, len(o))
    print(f"{name:8s} {note} was {1200 * np.log2(f / to):+5.1f} cents, loop {s / TR:.2f}..{e / TR:.2f} s, seam r {r:.2f}, {len(b)} bytes, "
          f"{10 * np.log10((o ** 2).mean() / ((d - o) ** 2).mean()):.0f} dB over the coding noise, rms {np.sqrt((o[s:] ** 2).mean()):.3f}", file=sys.stderr)
    return name, note, b, s, e, st, d
FL = dict(secs=1.45, lead=.45, xf=.12, hp=150, lp=5200, strings=False)
ST = dict(secs=2.55, lead=.55, xf=.35, hp=110, lp=6200, strings=True)
with ProcessPoolExecutor() as ex:
    for name, note, b, s, e, st, d in ex.map(made, *zip(*[("FLUTE", n, p, FL) for n, p in FLUTE] + [("STRINGS", n, p, ST) for n, p in STRINGS])):
        rows.append((name, note, put(b), s, e, st[0], st[1])); listen[f"{name}_{note}"] = (np.concatenate([d] + [d[s:]] * 3), TR)

# ---- the grand piano: what each partial of a string does, as two decaying turns (a string's two polarisations and its
# neighbours: one goes fast, one stays, and they beat), and the hammer, what is left when the partials are taken out
PNO = A.vcsl + "/Chordophones/Zithers/Grand Piano, Steinway B/Sus/JHPiano_Sus_Close_%s_vl3_rr1.wav"
ROOTS = [(24, "C1"), (30, "F#1"), (36, "C2"), (42, "F#2"), (48, "C3"), (54, "F#3"), (60, "C4"), (66, "F#4"), (72, "C5"),
         (78, "F#5"), (84, "C6"), (90, "F#6"), (96, "C7")]
NP = 30                                         # partials, at most
DEC = 441                                       # the partials' amplitudes, 100 a second

def partials(note, name):
    x, sr = rd(PNO % name); x = x[:sr * 12]
    m = x.mean(1); on = max(40, int(np.argmax(np.abs(m) > .05 * np.abs(m).max()))) - 40
    LEAD = int(.25 * sr); pre = np.zeros((LEAD, 2)); k = min(on, LEAD); pre[LEAD - k:] = x[on - k:on]; x = x[on:]; m = x.mean(1)
    n = min(len(m) - 2000, int(1.6 * sr)); X = np.abs(np.fft.rfft(m[2000:2000 + n] * np.hanning(n), 1 << 19)); df = sr / (1 << 19)
    def peak(f, w):
        lo, hi = int((f - w) / df), int((f + w) / df) + 1; k = lo + int(X[lo:hi].argmax()); return k * df
    f0 = pitch(m[2000:], sr, note); B, fs = 1.2e-4 * 2 ** (max(0, note - 48) / 7), {}
    for k in range(1, NP + 1):                  # up the series, the stretch fitted as it goes
        g = k * f0 * np.sqrt((1 + B * k * k) / (1 + B))
        if g > 9300: break
        fs[k] = peak(g, min(.3 * f0, 6 + .004 * g if k < 2 or len(fs) > 5 else 6 + .012 * g))
        if k >= 4:
            ks = np.array([q for q in fs if X[int(fs[q] / df)] > 1e-3 * X.max()], float); y = np.array([fs[int(q)] / q for q in ks]) ** 2
            if len(ks) > 2:
                w = X[(np.array([fs[int(q)] for q in ks]) / df).astype(int)] ** .25
                c = np.polyfit(ks ** 2, y, 1, w=w)
                if c[0] > 0 and c[1] > 0: B = min(c[0] / c[1], .02); f0 = np.sqrt(c[1] * (1 + B))
    long = np.vstack([pre, x]); t = np.arange(-LEAD, len(m)) / sr; out, res = [], m.copy()   # (filters that begin on the blow itself splash)
    bw = min(f0 * .35, 45.)
    sos = signal.butter(3, bw, "low", fs=sr, output="sos")
    for k, f in fs.items():
        rot = np.exp(-2j * np.pi * f * t); c = []
        for ch in range(2):
            z = long[:, ch] * rot
            c.append(2 * (signal.sosfiltfilt(sos, z.real) + 1j * signal.sosfiltfilt(sos, z.imag))[LEAD:])
        res -= ((c[0] + c[1]) / 2 * np.conj(rot[LEAD:])).real
        s0 = int(.03 * sr); d = np.array([q[s0:int(7 * sr)][::DEC] for q in c]); dt = DEC / sr
        fl = np.abs(d[:, -60:]).mean() * 1.5; env = np.abs(d).mean(0)
        L = max(40, min(d.shape[1], int(np.argmax(env < max(fl, env.max() * 3e-3))) or d.shape[1])); d = d[:, :L]
        M = L // 3; H = np.hstack([np.lib.stride_tricks.sliding_window_view(q, M + 1).T for q in d])   # a matrix pencil, both sides at once
        U = np.linalg.svd(H, full_matrices=False)[0][:, :2]
        z = np.linalg.eigvals(np.linalg.pinv(U[:-1]) @ U[1:]); z = np.where(np.abs(z) > .9999, z / np.abs(z) * .9999, z)
        z = np.where(np.abs(z) < .6, .6 * z / np.maximum(np.abs(z), 1e-9), z)
        V = z[None, :] ** np.arange(L)[:, None]; a = np.array([np.linalg.lstsq(V, q, rcond=None)[0] for q in d])
        err = np.linalg.norm(d - a @ V.T) / np.linalg.norm(d)
        a = a * z[None, :] ** (-s0 / sr / dt)    # back to the blow
        sgm = -np.log(np.abs(z)) / dt; dfr = np.angle(z) / (2 * np.pi * dt)
        off = np.abs(dfr) > 2.5 + .002 * f; a[:, off] = 0; dfr[off] = 0   # (something else's tone, not this string's)
        sgm = np.maximum(sgm, .12)              # (a minute to -60 dB: no string holds longer)
        o = np.argsort(-np.abs(a).sum(0)); out.append((k, f, a[:, o], sgm[o], dfr[o], err))
    return f0, B, out, res, x, sr
def resynth(parts, n, sr):
    t = np.arange(n) / sr; y = np.zeros((n, 2))
    for k, f, a, s, d, _ in parts:
        for q in range(2):
            e = np.exp((-s[q] + 2j * np.pi * (f + d[q])) * t)
            y += (a[:, q][None, :] * e[:, None]).real
    return y * np.minimum(1, t / .003)[:, None]

ptab, knocks = [], []
with ProcessPoolExecutor() as ex: done = list(ex.map(partials, *zip(*ROOTS)))
for (note, name), (f0, B, parts, res, x, sr) in zip(ROOTS, done):
    y = resynth(parts, min(len(x), 3 * sr), sr)
    nn = sr // 2; lv = np.sqrt((y[:nn] ** 2).sum(1).mean() / 2)     # the first half second is what one hears as its level
    top = max(np.abs(p[2]).sum(1).max() for p in parts)
    parts = [p for p in parts if np.abs(p[2]).sum(1).max() > top * 1e-3 and abs(p[1] / (p[0] * f0) - 1) < .5]
    ptab.append((note, f0, lv, parts))
    print(f"PIANO {name:4s} f0 {f0:7.2f} ({1200 * np.log2(f0 / (440 * 2 ** ((note - 69) / 12))):+5.1f} c) B {B:.5f}, {len(parts)} partials, fit error "
          f"{np.mean([p[5] for p in parts[:8]]):.2f}, level {20 * np.log10(lv):.1f} dB", file=sys.stderr)
    listen["piano_%d_model" % note] = (y.mean(1) * .1 / lv, sr); listen["piano_%d_real" % note] = (x[:3 * sr].mean(1) * .1 / lv, sr)
    if note in (36, 48, 60, 72, 84):            # the hammer and the case
        h = res[:40 + int(.2 * sr)].copy(); h[:40] = 0; h[40:100] *= np.linspace(0, 1, 60)   # (before the blow: only what the partials' filters smear)
        h = signal.resample_poly(h[36:36 + int(.2 * sr)], 1, 2); h = signal.sosfilt(signal.butter(2, 90, "high", fs=HR, output="sos"), h)
        w = np.ones(len(h)); q = int(.13 * HR); w[-q:] = np.cos(np.linspace(0, np.pi / 2, q)) ** 2; h = h * w / lv
        knocks.append((note, h))

# ---- the C file
def arr(b, per=32): return "\n".join("    " + ",".join(str(x) for x in b[i:i + per]) + "," for i in range(0, len(b), per))
kn, KI = [], 50                                 # (a knock starts at once: so does the decoder's step)
for note, h in knocks:
    pk = np.abs(h).max() * 1.05; b, _ = adpcm(h / pk, i=KI); d = decode(b, len(h), KI)
    print(f"KNOCK {note} {len(h)} samples, {10 * np.log10((h ** 2).mean() / ((d * pk - h) ** 2).mean()):.0f} dB over the coding noise, rms {np.sqrt((h ** 2).mean()):.2f}", file=sys.stderr)
    kn.append((put(b), len(h), pk, note))
roots, pt = [], []
for note, f0, lv, parts in ptab:
    w = np.array([np.abs(p[2]).sum() ** 2 if p[0] <= 8 else 0 for p in parts])
    ref = sum(a * p[1] / p[0] for a, p in zip(w, parts)) / w.sum()   # in tune is what its strongest low partials say together
    print(f"PIANO {note} in tune at {1200 * np.log2(ref / (440 * 2 ** ((note - 69) / 12))):+.1f} cents", file=sys.stderr)
    roots.append((note, len(pt), len(parts)))
    for k, f, a, sg, df, _ in parts:
        g = np.abs(a).max() / lv; q = np.round(np.array([[[z.real, z.imag] for z in side] for side in a]) / lv / g * 32767).astype(int)
        pt.append((g / 32767, f / ref, q.reshape(-1).tolist(), [int(min(65535, round(v * 256))) for v in sg], [int(np.clip(round(v * 1024), -32767, 32767)) for v in df]))
c = open(f"{R}/modules/latchkey/lk_data.c", "w")
c.write("""/* SPDX-License-Identifier: GPL-3.0-only */
/* GENERATED by tools/latchkey_data.py from recordings in the public domain (CC0 1.0): VSCO 2 Community Edition and the
 * Versilian Community Sample Library, both by Versilian Studios. Do not edit. */
#include "lk_data.h"
""")
for name in ("FLUTE", "STRINGS"):
    rs = [r for r in rows if r[0] == name]
    c.write(f"const lk_tape_t LK_{name}[{len(rs)}] = {{\n" + "".join(f"    {{{at}u, {s}u, {e}u, {pr}, {ix}, {note}}},\n" for _, note, at, s, e, pr, ix in rs) + "};\n")
c.write(f"const lk_knock_t LK_KNOCK[{len(kn)}] = {{\n" + "".join(f"    {{{at}u, {n}u, {g / 32768:.6e}f, {note}}},\n" for at, n, g, note in kn) + "};\n")
c.write(f"const lk_root_t LK_ROOT[{len(roots)}] = {{\n" + "".join(f"    {{{a}, {b}, {n}}},\n" for a, b, n in roots) + "};\n")
c.write(f"const lk_partial_t LK_PARTIAL[{len(pt)}] = {{\n" + "".join(
    f"    {{{g:.5e}f, {r:.6f}f, {{{','.join(map(str, a))}}}, {{{sg[0]}, {sg[1]}}}, {{{df[0]}, {df[1]}}}}},\n" for g, r, a, sg, df in pt) + "};\n")
c.write(f"const uint8_t LK_BLOB[{len(blob)}] __attribute__((aligned(4))) = {{\n" + arr(blob) + "\n};\n"); c.close()
h = open(f"{R}/modules/latchkey/lk_data.h", "w")
h.write(f"""/* SPDX-License-Identifier: GPL-3.0-only */
/* GENERATED by tools/latchkey_data.py. Do not edit. */
#ifndef LK_DATA_H
#define LK_DATA_H
#include <stdint.h>
#define LK_TAPE_RATE {TR}.0f
#define LK_NFLUTE {len(FLUTE)}
#define LK_NSTRINGS {len(STRINGS)}
#define LK_NKNOCK {len(kn)}
#define LK_KNOCK_IDX {KI}                        /* where the decoder of a knock starts */
#define LK_NROOT {len(roots)}
#define LK_NPARTIAL {NP}                         /* of a string, at most */
typedef struct {{ uint32_t at, loop, end; int16_t pred; uint8_t idx, note; }} lk_tape_t;   /* samples; the decoder's state at the loop's start */
typedef struct {{ uint32_t at, n; float g; uint32_t note; }} lk_knock_t;
typedef struct {{ uint16_t note, at, n; }} lk_root_t;
typedef struct {{
    float g, r;                                 /* a's scale (the note's level is 1), the pitch over the note's */
    int16_t a[8];                               /* left: turn 0 re im, turn 1 re im; right: the same */
    uint16_t sg[2];                             /* how fast each turn dies, 1/256 a second */
    int16_t df[2];                              /* how far off each turns, 1/1024 Hz */
}} lk_partial_t;
extern const lk_tape_t LK_FLUTE[LK_NFLUTE], LK_STRINGS[LK_NSTRINGS];
extern const lk_knock_t LK_KNOCK[LK_NKNOCK];
extern const lk_root_t LK_ROOT[LK_NROOT];
extern const lk_partial_t LK_PARTIAL[];
extern const uint8_t LK_BLOB[];
#endif
"""); h.close()

if A.wav:
    os.makedirs(A.wav, exist_ok=True)
    for k, (x, sr) in listen.items():
        w = wave.open(f"{A.wav}/{k}.wav", "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
        w.writeframes((np.clip(x, -1, 1) * 32767).astype("<i2").tobytes()); w.close()
print(len(blob), "bytes", file=sys.stderr)
