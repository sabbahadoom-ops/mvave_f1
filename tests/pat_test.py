#!/usr/bin/env python3
"""The module's pattern writers against the web app's own: the same seeds must give the same patterns.
Usage: tests/pat_test.py [APP.html]
Without the app, 60,000 patterns are held against the digests of what it gave (gcc). With its app.html,
its functions run again next to the module's and the first difference is shown (gcc, node)."""
import hashlib, os, subprocess, sys, tempfile
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
JS = """
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const DRUMS = ['bd', 'sd', 'lt', 'ht', 'ch', 'oh', 'cy'], LANES = [...DRUMS, 'ac'];
%s
const h = (v, n) => v.toString(16).padStart(n, '0'), out = [];
const pb = p => out.push(p.s.map(t => h(t.n === null ? 15 : t.n | t.up << 4 | t.dn << 5 | t.ac << 6 | t.sl << 7, 2)).join(''));
const pd = p => out.push(LANES.map(l => h(p.lanes[l].reduce((m, v, i) => m | v << i, 0), 4)).join(''));
for (const c of [0, 0.125, 0.25, 0.5, 0.75, 1]) for (let s = 1; s <= 2000; s++) {
  const b = genBass(s * 7919, c); pb(b); mutateBass(b, s * 31, c); pb(b);
  const d = genDrums(s * 104729, c, 16); pd(d); mutateDrums(d, s * 17, c); pd(d); pd(genDrums(s, c, 12));
}
console.log(out.join('\\n'));
"""
WANT = ["000de6014fc58f53", "9b13d7f7397aeb0a", "41063d5674c3e0b0", "df0e22d0c6144e14", "5c98fce41ca55b9f"]
kinds = ["bass new", "bass vary", "drums new", "drums vary", "drums triplet"]
with tempfile.TemporaryDirectory() as t:
    subprocess.run(["gcc", "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Werror", "-Wdouble-promotion", "-o", t + "/p",
                    R + "/tests/pat_host.c", R + "/modules/acidjam/aj_pat.c"], check=True)
    a = subprocess.run([t + "/p"], capture_output=True, text=True, check=True).stdout.split()
    if len(sys.argv) < 2:
        ok = 1
        for i, k in enumerate(kinds):
            same = hashlib.sha256("\n".join(a[i::5]).encode()).hexdigest()[:16] == WANT[i]
            ok &= same
            print(f"  {'ok  ' if same else 'FAIL'} {k}: {len(a[i::5])} patterns as the web app writes them")
        sys.exit(not ok)
    app = open(sys.argv[1]).read()
    open(t + "/p.js", "w").write(JS % app[app.index("function mulberry32"):app.index("function defaults()")].rsplit("/*", 1)[0])
    b = subprocess.run(["node", t + "/p.js"], capture_output=True, text=True, check=True).stdout.split()
bad = [0] * 5
for i, (x, y) in enumerate(zip(a, b)):
    if x != y:
        if not bad[i % 5]: print("first difference:", kinds[i % 5], i, x, y)
        bad[i % 5] += 1
print(len(a), "patterns;", ", ".join(f"{k}: {n} differ" for k, n in zip(kinds, bad)))
sys.exit(len(a) != len(b) or any(bad))
