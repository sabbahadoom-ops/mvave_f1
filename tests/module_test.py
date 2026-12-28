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

# only the kick: the bass and the other lanes muted on the MIX page (white keys 1..7 the lanes, 8 the bass)
KICK = [f"0 btn {LFO}", f"0 up {LFO}"] + [f"1 key {WHITE[i]}" for i in (1, 2, 3, 4, 5, 6, 7)]
print("clock")
a, _ = run(KICK + tap(50, PLAY) + ["8000 end"])
o = onsets(a); d = np.diff(o)
check("four on the floor at 125 BPM", len(o) >= 15 and abs(d - 21168).max() <= 2, f"{len(o)} kicks, a beat {d.min()}..{d.max()} samples (21168)")
a, _ = run(KICK + tap(20, GLO) + [f"30 enc {K1} 75"] + tap(50, PLAY) + ["5000 end"])
d = np.diff(onsets(a)); check("200 BPM", abs(d - 13230).max() <= 2, f"{d.min()}..{d.max()} (13230)")
sw = KICK + tap(20, LFO) + [f"25 key {WHITE[0]}", f"26 key {WHITE[4]}"] + [f"{27} key {BLACK[5]}"] + tap(30, GLO) + [f"40 enc {K2} 50"]
a, _ = run(sw + tap(50, PLAY) + ["4000 end"])
check("swing plays", rms(a, .5, 4) > 1e-3)
mid = [f"{int(500 + i * 60000 / 100 / 24)} midi 0xF8 0 0" for i in range(1, 200)]
a, _ = run(KICK + [f"{max(1, int(500 - i * 25))} midi 0xF8 0 0" for i in range(1, 15)] + ["499 midi 0xFA 0 0", "500 midi 0xF8 0 0"] + mid + ["5000 midi 0xFC 0 0", "7000 end"])
d = np.diff(onsets(a)); check("follows a MIDI clock at 100 BPM", len(d) >= 6 and abs(d - 26460).max() < 700, f"{d.min()}..{d.max()} (26460, a block is 256)")
check("MIDI stop stops", len(onsets(a[:int(5.05 * SR)])) == len(onsets(a)) and rms(a, 6.5, 7) < 1e-4)

print("transport")
a, _ = run(tap(50, PLAY) + tap(4000, PLAY) + ["7000 end"])
check("stop goes quiet", rms(a, 6.5, 7) < 2e-3, f"{rms(a, 6.5, 7):.5f}")
a, _ = run(KICK + [f"50 btn {PLAY}", f"70 up {PLAY}", f"2500 btn {PLAY}", f"3200 up {PLAY}", "12000 end"])
o = onsets(a); check("held PLAY ends on the next bar's first beat", len(o) == 9, f"{len(o)} kicks in two bars and the last hit")
bar = 16 * 60 / 125 / 4
a, _ = run(KICK + tap(0, PLAY) + [f"{int(bar * 500)} key {BLACK[6]}", f"{int(bar * 500) + 9} off {BLACK[6]}", f"{int(bar * 3000)} end"])
o = onsets(a) / SR; check("a pattern waits for the bar", 4 == len(o[o < bar * 1.9]), f"C has no kick: {len(o)} kicks, the last at {o[-1]:.2f} s")

print("keys")
_, s0 = run(["10 leds", f"20 key {WHITE[1]}", f"40 off {WHITE[1]}", "60 leds", f"70 key {WHITE[1]}", f"90 off {WHITE[1]}", "110 leds",
             f"120 key {WHITE[0]}", f"130 enc {K1} 3", f"150 off {WHITE[0]}", "160 leds", "200 end"])
L = s0.split("\n"); k = 14 + WHITE[1]
check("a tap sets a step, a tap clears it", L[0][k] == "0" and L[1][k] == "1" and L[2][k] == "0")
check("a step turned while held stays", L[3][14 + WHITE[0]] == "1")
rec = tap(5, SEL) + tap(8, REC) + tap(29, REC)
a, s = run(tap(0, EDIT) + rec + tap(60, SEL) + tap(90, PLAY) + ["2010 key 7 90", "2100 off 7", "3000 leds"] + tap(3100, HOME) + ["3200 leds", "3300 end"])
check("REC lights its button", s.split("\n")[0][REC] == "1")
quiet = tap(0, LFO) + [f"5 key {WHITE[8]}"] + tap(8, FX) + tap(30, FX) + [f"60 enc {K1} -25"] + tap(70, HOME)     # drums and echo off
a, _ = run(quiet + tap(92, REC, 1) + tap(95, REC, 1) + ["100 key 12 100", "600 off 12", "1500 end"])
f = np.fft.rfftfreq(8192, 1 / SR)[np.abs(np.fft.rfft(a[int(.2 * SR):int(.2 * SR) + 8192, 0] * np.hanning(8192)))[:200].argmax()]
check("the keys play in tune", abs(f % 87.307 - 0) < 6 or abs(f % 87.307 - 87.307) < 6, f"{f:.0f} Hz, a multiple of F2")
check("and let go", rms(a, 1.2, 1.5) < 1e-4)

st = T + "/write"
a, s = run(tap(5, REC) + ["100 key 7 90", f"120 btn {ENV}", f"130 up {ENV}", "150 off 7"]           # C2 accented
           + ["200 key 10 90", "250 off 10"] + tap(260, LFO) + tap(300, OCTU) + ["400 key 12 90", "450 off 12"]   # D#3 sliding, F2
           + tap(500, SEQ) + tap(560, ARP) + ["600 key 6 90", "650 key 8 90", "680 off 6", "700 off 8"]           # a tie, a rest, B1 and C#2 typed ahead
           + [f"800 enc {ENC_ALG} 5", "3000 leds", f"3100 shot {T}/write.ppm", "3200 end"], st)
w = open(st, "rb").read()[8:24]
check("WRITE: note, accent, slide, up, tie, rest, typing ahead", list(w[:7]) == [0x40, 0x9F & 0x80 | 0x10 | 3, 0x85, 0x05, 0x0F, 0x2B, 0x01],
      w[:8].hex(" "))
check("ALGORITHM is the tempo", open(st, "rb").read()[4 + 4 + 64 + 4 + 64 + 25] == 130)
print("effects")
b0, _ = run(tap(50, PLAY) + ["4000 end"])
for n, ls in {"drum filter shut": tap(0, FX) + [f"5 enc {K1} -25"], "drum drive": tap(0, FX) + [f"5 enc {K2} 40"],
              "crusher": tap(0, FX) + [f"5 enc {K3} 40"], "reverb": tap(0, FX) + [f"5 enc {K4} 30"],
              "echo time": tap(0, FX) + tap(30, FX) + [f"60 enc {K4} 1"], "bass throw": [f"100 key {BLACK[8]}"],
              "drum throw": [f"100 key {BLACK[9]}"], "no kick": [f"100 key {BLACK[10]}"], "square": tap(0, ENV) + [f"30 enc {K3} 50"]}.items():
    a, _ = run(ls + tap(50, PLAY) + ["4000 end"])
    df = 20 * np.log10(np.sqrt(((a - b0) ** 2).mean()) / np.sqrt((b0 ** 2).mean()) + 1e-9)
    check(n, df > -30 and np.abs(a).max() <= 1, f"changes the sound by {df:.0f} dB, peak {np.abs(a).max():.2f}")
a, _ = run(tap(0, FX) + [f"5 enc {K4} 50"] + tap(50, PLAY) + tap(3000, PLAY) + ["8000 end"])
check("the reverb rings on and dies", rms(a, 3.3, 3.8) > 2e-3 and rms(a, 7.5, 8) < 2e-3, f"{rms(a, 3.3, 3.8):.4f} -> {rms(a, 7.5, 8):.5f}")
c1, _ = run(["0 core1fail"] + tap(50, PLAY) + ["4000 end"])
check("the second core failing is survived", rms(c1, 1, 4) > .05 and np.abs(c1[SR:] - b0[SR:]).max() < 1.2, f"rms {rms(c1, 1, 4):.3f}")

print("memory")
st = T + "/state"
_, s = run(tap(0, LFO) + [f"5 enc {K1} -10"] + [f"10 enc {PRESETS} 1"] + tap(20, SEQ) + tap(60, SAVE) + tap(200, GLO) + [f"230 enc {K1} 7", "3000 leds", "3100 end"], st)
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
    B = int(bar * 1000); D = tap(0, PLAY)
    for i in range(48): D.append(f"{2 * B + i * B // 24} enc {K1} 1" if i % 2 else f"{2 * B + i * B // 24} enc {K2} 0")
    D += [f"{int(3.4 * B)} key {BLACK[5]}", f"{int(3.4 * B) + 90} off {BLACK[5]}", f"{int(3.4 * B)} key {BLACK[1]}", f"{int(3.4 * B) + 90} off {BLACK[1]}"]
    D += [f"{int(3.2 * B)} shot {T}/1.ppm"] + tap(int(5 * B), FX) + [f"{int(5.3 * B) + i * 60} enc {K2} 1" for i in range(18)] + [f"{int(5.8 * B)} shot {T}/2.ppm"]
    D += [f"{int(6.75 * B)} key {BLACK[9]}", f"{int(7 * B)} off {BLACK[9]}", f"{int(6.4 * B)} key {BLACK[6]}", f"{int(6.4 * B) + 90} off {BLACK[6]}"]
    D += tap(int(7.1 * B), ENV) + [f"{int(7.2 * B) + i * 60} enc {K2} 1" for i in range(12)] + [f"{int(7.2 * B) + i * 70} enc {K3} 1" for i in range(12)]
    D += [f"{int(8.4 * B)} key {BLACK[7]}", f"{int(8.4 * B) + 90} off {BLACK[7]}", f"{int(8.4 * B)} key {BLACK[2]}", f"{int(8.4 * B) + 90} off {BLACK[2]}"]
    D += tap(int(9.5 * B), SEL) + [f"{int(9.6 * B)} shot {T}/3.ppm"] + tap(int(10.5 * B), LFO) + [f"{int(10.6 * B)} shot {T}/4.ppm"]
    D += [f"{int(11.75 * B)} key {BLACK[8]}", f"{int(12 * B) - 40} off {BLACK[8]}", f"{int(11.3 * B)} btn {PLAY}", f"{int(11.3 * B) + 600} up {PLAY}", f"{int(12 * B) + 3500} end"]
    a, _ = run(D, name="demo")
    w = wave.open(A.out + "/demo.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes(open(T + "/demo.raw", "rb").read()); w.close()
    im = Image.new("RGB", (4 * 480 + 5 * 24, 528), (48, 48, 56))
    for i in range(4): im.paste(Image.open(f"{T}/{i + 1}.ppm").resize((480, 480), 0), (24 + i * 504, 24))
    im.save(A.out + "/screens.png")
sys.exit(bool(bad))
