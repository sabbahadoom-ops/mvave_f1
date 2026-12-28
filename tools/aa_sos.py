#!/usr/bin/env python3
"""Open303's 12th-order elliptic quarter-band filter (direct form, 64-bit) as six biquads that
single precision can run. Prints the table in modules/acidjam/aj_303.c. Needs mpmath."""
from mpmath import mp, mpf, polyroots, re, im, fabs
mp.dps = 50
A = [1, "-9.1891604652189471", "40.177553696870497", "-110.11636661771178", "210.18506612078195", "-293.84744771903240",
     "308.16345558359234", "-244.06786780384243", "144.81877911392738", "-62.770692151724198", "18.867762095902137",
     "-3.5327094230551848", "0.31183189275203149"]
B = ["0.00013671732099945628", "-0.00055538501265606384", "0.0013681887636296387", "-0.0022158566490711852",
     "0.0028320091007278322", "-0.0029776933151090413", "0.0030283628243514991", "-0.0029776933151090413",
     "0.0028320091007278331", "-0.0022158566490711861", "0.0013681887636296393", "-0.00055538501265606384",
     "0.00013671732099945636"]
A = [mpf(x) for x in A]; B = [mpf(x) for x in B]
up = lambda c: [r for r in polyroots(c, maxsteps=500, extraprec=400) if im(r) > 0]
poles = sorted(up(A), key=lambda r: fabs(r)); zeros = up(B)
assert len(poles) == 6 and len(zeros) == 6
rows = [None] * 6
for i in reversed(range(6)):                    # the sharpest pole takes the zero nearest to it
    p = poles[i]; z = min(zeros, key=lambda q: fabs(q - p)); zeros.remove(z)
    rows[i] = [mpf(1), -2 * re(z), fabs(z) ** 2, -2 * re(p), fabs(p) ** 2]
g = B[0] ** (mpf(1) / 6)                        # the gain spread, so no stage runs hot or faint
for r in rows:
    print("    {" + ", ".join(mp.nstr(v, 10) + "f" for v in (r[0] * g, r[1] * g, r[2] * g, r[3], r[4])) + "},")
