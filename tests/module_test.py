#!/usr/bin/env python3
"""The whole module on a computer (tests/fm1_host.c): played by its keys, knobs and MIDI.
Usage: tests/module_test.py [--dock DIR] [--out DIR]     (gcc, numpy, pillow)
--dock: a checkout of konsumer/fm1-dock (default $FM1_DOCK, else ../fm1-dock); --out keeps demo.wav and the screens."""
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
WHITE = [0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26]
BLACK = [1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25]
SR, bad = 44100, 0
T = tempfile.mkdtemp()

def build(name, *flags):
    fw = A.dock + "/firmware"
    mods = [R + "/modules/acidjam/" + f for f in sorted(os.listdir(R + "/modules/acidjam")) if f.endswith(".c")]
    subprocess.run(["gcc", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Wdouble-promotion", "-Werror",
                    "-Wno-unused-function", "-Wno-missing-field-initializers", *flags, "-I", fw + "/dock", "-isystem", fw + "/src",
                    "-isystem", fw + "/gen", "-o", f"{T}/{name}", R + "/tests/fm1_host.c", *mods], check=True)
def tap(t, b, hold=20): return [f"{t} btn {b}", f"{t + hold} up {b}"]
def run(lines, state=None, exe="h", name="x"):
    lines = sorted(lines, key=lambda s: int(s.split()[0]))
    p = subprocess.run([f"{T}/{exe}", f"{T}/{name}.raw", *([state] if state else [])], input="\n".join(lines) + "\n",
                       capture_output=True, text=True)
    if p.returncode: raise SystemExit(f"host exit {p.returncode}: {p.stderr[-2000:]}")
    a = np.fromfile(f"{T}/{name}.raw", "i2").reshape(-1, 2).astype(float) / 32768
    return a, p.stdout
def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}")
def onsets(a, th=0.012, gap=4000):              # a kick's attack: the only steep thing in it
    out = []
    for i in np.flatnonzero(np.abs(np.diff(a[:, 0])) > th):
        if not out or i - out[-1] > gap: out.append(i)
    return np.array(out)
def rms(a, t0, t1): return float(np.sqrt((a[int(t0 * SR):int(t1 * SR)] ** 2).mean()))

build("h")
build("san", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")

# only the kick: PLAY's black keys mute (1..7 the lanes, 8 the 303)
KICK = [f"1 key {BLACK[i]}" for i in range(1, 8)]
WR = tap(5, REC)                                # WRITE 303; with SEL, WRITE 606
W6 = tap(5, REC) + tap(30, SEL)
def note(t, k, hold=20): return [f"{t} key {k} 90", f"{t + hold} off {k}"]
print("clock")
a, _ = run(KICK + tap(50, PLAY) + ["8000 end"])
o = onsets(a); d = np.diff(o)
check("four on the floor at 125 BPM", len(o) >= 15 and abs(d - 21168).max() <= 2, f"{len(o)} kicks, a beat {d.min()}..{d.max()} samples (21168)")
a, _ = run(KICK + [f"30 enc {ENC_ALG} 75"] + tap(50, PLAY) + ["5000 end"])
d = np.diff(onsets(a)); check("ALGORITHM is the tempo: 200 BPM", abs(d - 13230).max() <= 2, f"{d.min()}..{d.max()} (13230)")
def hats(*ls):                                  # drums B: closed hats on 1 2 4 5 6 8 ..; alone
    a, _ = run([f"1 key {BLACK[i]}" for i in (0, 1, 2, 3, 5, 6, 7)] + [f"2 key {WHITE[5]}"] + list(ls) + tap(50, PLAY) + ["2000 end"])
    e = np.abs(a[:, 0]); e = np.convolve(e, np.ones(64) / 64)[::64]; up = [i for i in range(2, len(e)) if e[i] > .02 and e[i] > 3 * e[i - 2]]
    return [64 * i for n, i in enumerate(up) if not n or i - up[n - 1] > 8]
h0, h1 = hats(), hats(*tap(20, GLO), f"40 enc {K3} 50")
check("swing moves the second step", 5292 * .25 < (h1[1] - h1[0]) - (h0[1] - h0[0]) < 5292 * .4, f"{h0[1] - h0[0]} -> {h1[1] - h1[0]} samples")
mid = [f"{int(500 + i * 60000 / 100 / 24)} midi 0xF8 0 0" for i in range(1, 200)]
a, _ = run(KICK + [f"{max(1, int(500 - i * 25))} midi 0xF8 0 0" for i in range(1, 15)] + ["499 midi 0xFA 0 0", "500 midi 0xF8 0 0"] + mid + ["5000 midi 0xFC 0 0", "7000 end"])
d = np.diff(onsets(a)); check("follows a MIDI clock at 100 BPM", len(d) >= 6 and abs(d - 26460).max() < 700, f"{d.min()}..{d.max()} (26460, a block is 256)")
check("MIDI stop stops", len(onsets(a[:int(5.05 * SR)])) == len(onsets(a)) and rms(a, 6.5, 7) < 1e-4)

print("PLAY")
_, s = run(tap(50, PLAY) + [f"200 enc {PRESETS} 1"] + tap(300, SAVE) + ["600 end"])
check("pending preset cannot overwrite bank", "bank 0" in s)
for count in (24, 33):
    burst = [f"100 midi 0x90 {40 + i} 100" for i in range(count)]
    a, _ = run(["10 midi 0x90 45 100"] + burst + ["100 midi 0xB0 123 0", "2000 end"])
    check(f"release after {count} notes", rms(a, 1.5, 2) < .001)

a, _ = run(tap(50, PLAY) + tap(4000, PLAY) + ["7000 end"])
check("stop goes quiet", rms(a, 6.5, 7) < 2e-3, f"{rms(a, 6.5, 7):.5f}")
a, _ = run(KICK + tap(50, PLAY) + note(2500, WHITE[15]) + ["12000 end"])
o = onsets(a); check("ENDING: on the next bar's first beat", len(o) == 9, f"{len(o)} kicks in two bars and the last hit")
bar = 16 * 60 / 125 / 4
a, _ = run(KICK + tap(0, PLAY) + note(int(bar * 500), WHITE[6]) + [f"{int(bar * 3000)} end"])
o = onsets(a) / SR; check("a pattern waits for the bar", 4 == len(o[o < bar * 1.9]), f"C has no kick: {len(o)} kicks, the last at {o[-1]:.2f} s")
_, s = run(note(10, WHITE[2]) + note(40, WHITE[5]) + note(70, BLACK[0]) + ["100 leds", "200 end"])
L = s.split("\n")[0]; K = L[14:]
check("lights: picked patterns, a mute, what does nothing", [K[WHITE[i]] for i in range(16)] == list("2212" "2122" "0000" "2222")
      and [K[b] for b in BLACK] == list("21111111000") and L[LFO] == L[ARP] == L[OCTD] == L[OCTU] == "0", L)
_, s = run(WR + ["40 leds"] + tap(50, SEL) + ["90 leds"] + tap(100, HOME) + ["150 leds", f"200 btn {HOME}", f"1800 up {HOME}", "1900 end"])
L = s.split("\n")
check("REC and SEL light up, HOME is PLAY again", (L[0][REC], L[0][SEL], L[1][SEL], L[2][REC]) == ("1", "2", "1", "2"))

def state(lines, end=3000):                     # the live jam as it is kept
    st = tempfile.mktemp(dir=T)
    a, s = run(lines + [f"{end} end"], st)
    b = open(st, "rb").read()[8:244]
    return dict(bass=[list(b[16 * i:16 * i + 16]) for i in range(4)], len=list(b[64:68]),
                drum=[[b[68 + 16 * p + 2 * l] | b[69 + 16 * p + 2 * l] << 8 for l in range(8)] for p in range(4)], p=list(b[132:163])), a, s
REST, AC, SL, UP, DN = 15, 0x40, 0x80, 0x10, 0x20
C, Ds, F, Gh = 7, 10, 12, 26                    # keys: C2, D#2, F2, G3
print("WRITE 303")
j0, _, _ = state(tap(5, GLO) + [f"30 enc {K1} 1"])
j, _, s = state(WR + ["100 key 7 90", f"110 key {WHITE[0]}", f"115 off {WHITE[0]}", "150 off 7"]   # C, accented while it is down
    + note(200, Ds) + note(230, WHITE[1]) + tap(260, OCTU)                                        # D#, then slide and an octave up
    + note(300, F) + note(340, WHITE[3]) + note(380, WHITE[2])                                    # F, tied on, a rest
    + ["420 key 8 90", "440 key 9 90", "460 off 8", "480 off 9"]                                  # C# and D typed ahead
    + note(520, Gh) + tap(560, OCTU) + tap(590, OCTD) + tap(620, OCTD) + ["700 leds"])
w = j["bass"][0]
check("note, accent, slide, octaves, tie, rest, typing ahead", w[:8] == [AC, SL | UP | 3, SL | 5, 5, REST, 1, 2, DN | 7], " ".join(f"{x:02x}" for x in w[:8]))
check("the rest is left alone", w[8:] == j0["bass"][0][8:] and j["bass"][1:] == j0["bass"][1:] and j["drum"] == j0["drum"])
L = s.split("\n")[0][14:]
check("lights: the sign keys, the note, nothing on the left black ones", L[:7] == "2020202" and L[14] == "1" and L[7:].count("1") == 1, L)
j, _, _ = state(WR + [f"50 enc {ENC_SEL} 1"] * 3 + note(80, C) + note(110, WHITE[0]))
check("SELECT goes to a step to write it again", j["bass"][0][3] == AC and j["bass"][0][:3] == j0["bass"][0][:3])
j, _, _ = state(WR + note(50, C) + note(80, WHITE[3]) + [f"110 enc {ENC_SEL} -1", f"111 enc {ENC_SEL} 0"] + note(130, Ds))
check("writing over a tie lets go of it", j["bass"][0][:2] == [0, 3], str(j["bass"][0][:3]))
j, _, _ = state(WR + sum([note(50 + 40 * i, C + i % 5) for i in range(18)], []))
check("after step 16 comes step 1", j["bass"][0] == [(15 + i + 1 if i < 2 else i) % 5 if i >= 2 else (16 + i) % 5 for i in range(16)], str(j["bass"][0]))
j, _, _ = state(tap(5, PLAY) + note(300, WHITE[3]) + tap(400, REC) + note(450, C) + note(500, C))
check("a pattern picked is the one written, though it waits for the bar", j["bass"][3][:2] == [0, 0] and j["bass"][0] == j0["bass"][0])
j, _, _ = state(tap(5, EDIT) + [f"30 enc {K3} 5"] + tap(50, REC) + note(80, C))
check("in another key the C is still a C", j["p"][27] == 5 and j["bass"][0][0] == DN | 7, f"{j['bass'][0][0]:02x}")
quiet = [f"1 key {BLACK[i]}" for i in range(7)] + tap(0, FX) + [f"3 enc {K1} -50"]
a, _ = run(quiet + WR + ["100 key 12 100", "600 off 12", "1500 end"])
f = np.fft.rfftfreq(8192, 1 / SR)[np.abs(np.fft.rfft(a[int(.2 * SR):int(.2 * SR) + 8192, 0] * np.hanning(8192)))[:200].argmax()]
check("the keys play in tune", abs((f + 40) % 87.307 - 40) < 6, f"{f:.0f} Hz, a multiple of F2")
check("and let go", rms(a, 1.2, 1.5) < 1e-4)

print("WRITE 606")
j, a, s = state(W6 + ["60 leds"] + note(70, BLACK[1]) + note(300, WHITE[1]) + note(330, WHITE[4]) + ["400 leds"]
    + [f"410 enc {ENC_SEL} -1"] + note(430, WHITE[2]) + note(460, BLACK[7]) + note(490, WHITE[15]))
check("black keys and SELECT pick, white keys set and clear", [j["drum"][0][i] ^ j0["drum"][0][i] for i in range(8)] == [4, 18, 0, 0, 0, 0, 0, 0x8000])
check("the instrument sounds as it is picked", rms(a, .07, .15) > 1e-3)
L = s.split("\n"); check("lights: steps, beats, the instrument, TAP", [L[0][14 + k] for k in WHITE] == list("1000" * 4) and [L[1][14 + k] for k in BLACK] == list("21222222002")
      and [L[1][14 + k] for k in WHITE] == list("2100" "2000" "2000" "1000"))
t0 = 1000; step = 60000 / 125 / 4
at = lambda n, off=0: int(t0 + n * step + off)
j, a, _ = state([f"1 key {BLACK[i]}" for i in range(1, 8)] + W6 + note(40, BLACK[0]) + tap(300, EDIT, 700) + tap(t0, PLAY)
    + note(at(2, 30), BLACK[10]) + note(at(7, -30), BLACK[10]) + note(at(9, 20), BLACK[10]), at(16))
o = (onsets(a, gap=2000) / SR * 1000 - t0) / step
check("EDIT held clears", sum(j["drum"][0][1:]) == 0 and j["drum"][1:] == j0["drum"][1:])
check("TAP writes on the nearest step, and it sounds once", j["drum"][0][0] == 1 << 2 | 1 << 7 | 1 << 9 and len(o[o > 0]) == 3, f"{j['drum'][0][0]:016b}, heard at steps {np.round(o[o > 0], 2)}")

j, _, _ = state(tap(10, PLAY) + note(120, WHITE[5]) + tap(200, REC) + tap(250, SEL)
                + note(300, BLACK[0]) + note(730, BLACK[10]), 4300)
check("TAP writes the queued drum pattern", j["drum"][0] == j0["drum"][0]
      and j["drum"][1][0] == (j0["drum"][1][0] | (1 << 6)))

print("the pattern buttons")
j, _, _ = state(tap(5, SEQ)); check("SEQ varies the 303's pattern only", j["bass"][0] != j0["bass"][0] and j["bass"][1:] == j0["bass"][1:] and j["drum"] == j0["drum"])
j, _, _ = state(tap(5, SEL) + tap(50, SEQ, 700)); check("held, it writes a new one, the 606's after SEL", j["drum"][0] != j0["drum"][0] and j["bass"] == j0["bass"])
j, _, _ = state(tap(5, EDIT, 700)); check("EDIT held clears the 303's", j["bass"][0] == [REST] * 16 and j["bass"][1:] == j0["bass"][1:])
j, _, _ = state(tap(5, EDIT) + [f"40 enc {K2} 1", f"50 enc {K1} -4"]); check("EDIT: shift and length", j["bass"][0] == j0["bass"][0][-1:] + j0["bass"][0][:-1] and j["len"] == [15, 16, 16, 16])
j, _, _ = state(tap(5, SEQ, 700) + tap(900, SAVE, 700)); check("SAVE held brings the saved one back", j["bass"] == j0["bass"])
print("effects")
b0, _ = run(tap(50, PLAY) + ["4000 end"])
E6 = tap(0, SEL)
for n, ls in {"drum filter shut": E6 + [f"25 enc {K1} -25"], "drum drive": E6 + [f"25 enc {K2} 40"],
              "crusher": E6 + [f"25 enc {K3} 40"], "reverb": E6 + [f"25 enc {K4} 30"],
              "kick level": E6 + tap(22, ENV, 5) + [f"30 enc {K2} -50"], "echo time": tap(0, FX) + [f"25 enc {K4} 1"],
              "303 echo held": [f"100 key {WHITE[12]}"], "606 echo held": [f"100 key {WHITE[13]}"], "no kick": [f"100 key {WHITE[14]}"],
              "square": tap(0, ENV) + [f"30 enc {K2} 50"]}.items():
    a, _ = run(ls + tap(50, PLAY) + ["4000 end"])
    df = 20 * np.log10(np.sqrt(((a - b0) ** 2).mean()) / np.sqrt((b0 ** 2).mean()) + 1e-9)
    check(n, df > -30 and np.abs(a).max() <= 1, f"changes the sound by {df:.0f} dB, peak {np.abs(a).max():.2f}")
a, _ = run(E6 + [f"25 enc {K4} 50"] + tap(50, PLAY) + tap(3000, PLAY) + ["8000 end"])
check("the reverb rings on and dies", rms(a, 3.3, 3.8) > 2e-3 and rms(a, 7.5, 8) < 2e-3, f"{rms(a, 3.3, 3.8):.4f} -> {rms(a, 7.5, 8):.5f}")
c1, _ = run(["0 core1fail"] + tap(50, PLAY) + ["4000 end"])
check("the second core failing is survived", rms(c1, 1, 4) > .05 and np.abs(c1[SR:] - b0[SR:]).max() < 1.2, f"rms {rms(c1, 1, 4):.3f}")

print("memory")
st = T + "/state"
_, s = run(tap(0, GLO) + [f"25 enc {K1} -10"] + [f"30 enc {PRESETS} 1"] + tap(40, SEQ, 700) + tap(800, SAVE) + [f"900 enc {ENC_ALG} 7", "3000 leds", "3100 end"], st)
check("saved once each", "saves 1 bank 1" in s, s.split("\n")[-2])
raw = open(st, "rb").read(); live = raw[4:244]; bank = raw[248:]
n = struct.unpack("<I", raw[:4])[0]; jam = n - 4
check("the live jam and the saved one differ by the tempo only", sum(x != y for x, y in zip(live[4:n], bank[4 + jam:4 + 2 * jam])) == 1)
_, s = run(["100 end"], st); raw2 = open(st, "rb").read()
check("the next start has it", raw2 == raw)

def fuzz(seed):
    r = random.Random(seed); t = 0; ls = []
    for _ in range(1500):
        t += r.choice([0, 1, 5, 20, 60])
        k = r.random()
        ls.append(f"{t} " + (f"btn {r.randrange(14)}" if k < .15 else f"up {r.randrange(14)}" if k < .3 else f"enc {r.randrange(7)} {r.choice([-20, -3, -1, 1, 3, 20])}" if k < .6
                  else f"key {r.randrange(27)} {r.randrange(128)}" if k < .75 else f"off {r.randrange(27)}" if k < .88
                  else f"midi {r.choice([0x90, 0x80, 0x99, 0xB0, 0xF8, 0xF8, 0xFA, 0xFC, 0xE0])} {r.randrange(128)} {r.randrange(128)}"))
    a, _ = run(ls + [f"{t + 500} end"], exe="san", name=f"f{seed}")
    return np.abs(a).max()
print("fuzz (address and undefined-behaviour sanitizers)")
with ThreadPoolExecutor(os.cpu_count()) as ex: pk = list(ex.map(fuzz, range(24)))
check("24 x 1500 random moves", max(pk) <= 1, f"peaks {min(pk):.2f}..{max(pk):.2f}")

if A.out:
    from PIL import Image
    os.makedirs(A.out, exist_ok=True)
    B = int(bar * 1000); D = tap(0, PLAY); at = lambda b: int(b * B)
    D += [f"{2 * B + i * B // 12} enc {K1} 1" for i in range(24)]                                          # the cutoff opens
    D += note(at(3.4), WHITE[5], 90) + note(at(3.4), WHITE[1], 90) + [f"{at(3.6)} shot {T}/1.ppm"]           # B and B
    D += tap(at(5), SEL) + [f"{at(5.3) + i * 60} enc {K2} 1" for i in range(18)]                           # the 606 driven
    D += note(at(6.4), WHITE[6], 90) + [f"{at(6.75)} key {WHITE[13]}", f"{at(7)} off {WHITE[13]}"]           # the break, and an echo on it
    D += tap(at(7.1), SEL) + [f"{at(7.2) + i * 60} enc {K2} 1" for i in range(12)]
    D += note(at(8.4), WHITE[7], 90) + note(at(8.4), WHITE[2], 90)                                         # D and C
    D += tap(at(9.4), REC) + note(at(9.45), C) + note(at(9.5), WHITE[0]) + note(at(9.55), C) + note(at(9.6), Ds) + note(at(9.65), WHITE[1]) + [f"{at(9.7)} shot {T}/2.ppm"]
    D += tap(at(9.8), SEL) + note(at(9.9), BLACK[4]) + [f"{at(9.97)} shot {T}/3.ppm"] + tap(at(10.2), HOME) + tap(at(10.3), GLO) + [f"{at(10.6)} shot {T}/4.ppm"]
    D += [f"{at(11.75)} key {WHITE[12]}", f"{at(12) - 40} off {WHITE[12]}"] + note(at(11.3), WHITE[15]) + [f"{at(12) + 3500} end"]
    a, _ = run(D, name="demo")
    w = wave.open(A.out + "/demo.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes(open(T + "/demo.raw", "rb").read()); w.close()
    im = Image.new("RGB", (4 * 480 + 5 * 24, 528), (48, 48, 56))
    for i in range(4): im.paste(Image.open(f"{T}/{i + 1}.ppm").resize((480, 480), 0), (24 + i * 504, 24))
    im.save(A.out + "/screens.png")
sys.exit(bool(bad))
