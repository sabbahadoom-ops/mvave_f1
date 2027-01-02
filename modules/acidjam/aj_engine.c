/* SPDX-License-Identifier: GPL-3.0-only */
/* The signal path of the web jam box, its Web Audio
 * nodes written out:
 *   303 -> drive -> 9 kHz lowpass, 28 Hz highpass -> volume -> mute -+-> out
 *                                                                    +-> delay
 *   606 -> drive -> crusher -> DJ filter -> volume -> mute ----------+-> out, delay, reverb
 *   out -> compressor -> soft knee
 * The reverb is a small feedback network in place of the app's 2.4 s convolution. The drums (voices,
 * drive, crusher, filter) are the second core's when the host lends it. */
#include "aj_303.h"
#include "aj_606.h"
#include "aj_engine.h"
#include "aj_math.h"

#define SR 44100.0f
#define TINY 1.0e-20f
#define CHUNK 64u                               /* knobs move this often */

aj_jam_t aj, aj_next;
aj_ctl_t aj_ctl;
static aj_core_t core;
static aj_303_t tb;

static float bass[AJ_BLOCK], drum[AJ_BLOCK];
#define DL_N 65536u                             /* 1.48 s */
#define DL_Q 8192.0f
static union { int16_t d[DL_N]; float scratch[4 * AJ_WT_N]; } mem;
static uint32_t dl_w;
static float dl_time;

/* ---- filters */
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } bq_t;
static inline float bq(bq_t *f, float x)
{
    float y = f->b0 * x + f->z1 + TINY;
    f->z1 = f->b1 * x - f->a1 * y + f->z2;
    f->z2 = f->b2 * x - f->a2 * y;
    return y;
}
static void bq_set(bq_t *f, uint32_t high, float hz, float q)   /* the state is kept: it may move while it plays */
{
    float w = AJ_TAU * aj_minf(hz, 0.49f * SR) / SR, c = aj_cosf(w), al = aj_sinf(w) / (2.0f * q), k = 1.0f / (1.0f + al);
    if (high) { f->b0 = f->b2 = 0.5f * (1.0f + c) * k; f->b1 = -(1.0f + c) * k; }
    else { f->b0 = f->b2 = 0.5f * (1.0f - c) * k; f->b1 = (1.0f - c) * k; }
    f->a1 = -2.0f * c * k; f->a2 = (1.0f - al) * k;
}
static bq_t tone, rumble, df_lp, df_hp, dly_lp, dly_hp, rv_hp;

/* ---- the clock. All of it runs in the audio interrupt */
enum { E_TRIG, E_SLIDE, E_OFF };
typedef struct { uint16_t at; uint8_t kind, note, accent; } bev_t;
typedef struct { uint16_t at; uint8_t lane; float gain; } dev_t;
#define LQ 32u
#define EV_MAX (LQ + 8u)    /* live queue plus sequencer and transport events */
static bev_t bev[EV_MAX];
static dev_t dev[EV_MAX];
static uint32_t nbev, ndev;

static uint32_t dpos, bpos;                     /* the next step */
static float to_step, to_off, step_len, since;  /* samples; to_off < 0: no gate to close */
static uint32_t slid, ending, tapped;
static uint32_t clk_n, clk_seen, clk_due, ext_idle;     /* the MIDI clock */
static float clk_len, clk_since;

/* notes played by hand: a ring the main loop fills */
static volatile uint32_t lq[LQ], lq_w;
static volatile uint32_t lq_r, lq_overflow;
static uint8_t held[8];
static uint32_t nheld;

static const float TRIM[7] = {1.74f, 1.41f, 1.41f, 1.42f, 0.59f, 0.53f, 0.65f};

static void bass_ev(uint32_t at, uint32_t kind, uint32_t note, uint32_t accent)
{
    if (nbev < EV_MAX) bev[nbev++] = (bev_t){(uint16_t)at, (uint8_t)kind, (uint8_t)note, (uint8_t)accent};
}
static void drum_ev(uint32_t at, uint32_t lane, float g)
{
    if (ndev < EV_MAX) dev[ndev++] = (dev_t){(uint16_t)at, (uint8_t)lane, g * TRIM[lane]};
}
static float knob(uint32_t k) { return (float)aj.p[k] * 0.01f; }
static uint32_t bar_len(void) { return aj.p[P_TRIPLET] ? 12u : 16u; }
static uint32_t clocks(void) { return aj.p[P_TRIPLET] ? 8u : 6u; }
static float step_base(void)
{
    if (aj_ctl.ext && clk_len > 0.0f) return clk_len * (float)clocks();
    return SR * 60.0f / ((float)aj.p[P_BPM] * (aj.p[P_TRIPLET] ? 3.0f : 4.0f));
}
static float swing(void) { return aj.p[P_TRIPLET] ? 0.0f : knob(P_SWING) * 0.33f; }

static void take_pending(void)
{
    if (aj_ctl.want_jam) {
        uint32_t i;
        if (aj_ctl.want_jam == 1u) {
            aj = aj_next;
        } else {
            const uint8_t *s = (const uint8_t *)&aj_next;
            uint8_t *d = (uint8_t *)&aj;
            for (i = 0; i < __builtin_offsetof(aj_jam_t, p); i++) d[i] = s[i];
        }
        aj_ctl.want_jam = 0;
        bpos = 0;
        aj_ctl.changed++;
    }
    if (aj_ctl.want_b >= 0) { aj.bsel = (uint8_t)aj_ctl.want_b; aj_ctl.want_b = -1; bpos = 0; aj_ctl.changed++; }
    if (aj_ctl.want_d >= 0) { aj.dsel = (uint8_t)aj_ctl.want_d; aj_ctl.want_d = -1; aj_ctl.changed++; }
}
static void step(uint32_t at)
{
    uint32_t l, i, st, len, d = dpos;
    if (!d) take_pending();
    float base = step_base(), sw = swing();
    if (d >= bar_len()) d = dpos = 0;
    if (!d && ending) {                         /* one last hit, and the echoes ring out */
        if (!(aj.mute & 1u)) drum_ev(at, AJ_BD, knob(P_LV0));
        if (!(aj.mute >> AJ_CY & 1u)) drum_ev(at, AJ_CY, knob(P_LV6));
        bass_ev(at, E_TRIG, 36u + aj.p[P_ROOT], 1);
        to_off = (float)at + 4.0f * base;
        ending = aj_ctl.end = aj_ctl.playing = 0;
        slid = 0;
        aj_ctl.bstep = aj_ctl.dstep = -1;
        return;
    }
    step_len = base * (d & 1u ? 1.0f - sw : 1.0f + sw);
    {
        uint8_t (*L)[2] = aj.drum[aj.dsel];
        float a = aj_mask(L[AJ_ACC_LANE]) >> d & 1u ? 1.0f : 0.68f;
        for (l = 0; l < AJ_LANES; l++)
            if ((aj_mask(L[l]) >> d & 1u) && !(aj.mute >> l & 1u) && !(l == AJ_BD && aj_ctl.nokick) && !(tapped >> l & 1u))
                drum_ev(at, l, knob(P_LV0 + l) * a);
    }
    tapped = 0;
    len = aj.len[aj.bsel];
    i = bpos % len;
    st = aj.bass[aj.bsel][i];
    if (!nheld) {                               /* (a hand on the keys has the voice) */
        if (!aj_is_note(st)) {
            if (slid) bass_ev(at, E_OFF, 0, 0);
            slid = 0;
        } else {
            uint32_t out = (st & AJ_SL) && aj_is_note(aj.bass[aj.bsel][(i + 1u) % len]);
            bass_ev(at, slid ? E_SLIDE : E_TRIG, (uint32_t)(36 + aj.p[P_ROOT] + aj_semi(st)), !!(st & AJ_AC));
            to_off = out ? -1.0f : (float)at + 0.5f * step_len;
            slid = out;
        }
    }
    aj_ctl.dstep = (int32_t)d;
    aj_ctl.bstep = (int32_t)i;
    since = -(float)at;
    dpos = (d + 1u) % bar_len();
    bpos = (i + 1u) % len;
}
static void tap(uint32_t lane)                  /* the 606's TAP: onto the nearest step */
{
    uint32_t late = since > 0.5f * step_len, i = ((uint32_t)aj_ctl.dstep + late) % bar_len();
    uint32_t slot = aj_ctl.want_d >= 0 ? (uint32_t)aj_ctl.want_d : aj.dsel;
    uint8_t *m = aj.drum[slot][lane];
    if (late && (slot == aj.dsel || !i)) tapped |= 1u << lane;             /* that step has sounded already */
    aj_mask_set(m, aj_mask(m) | 1u << i);
    aj_ctl.changed++;
}
static void live(void)
{
    const uint32_t end = lq_w;
    if (lq_overflow) {
        lq_r = end;
        lq_overflow = 0;
        nheld = 0;
        bass_ev(0, E_OFF, 0, 0);
        return;
    }
    while (lq_r != end) {
        uint32_t e = lq[lq_r % LQ], note = e & 127u, vel = e >> 8 & 127u, i, k;
        lq_r++;
        if (e >> 16 == 1u) {                    /* a drum */
            if (note < AJ_LANES) drum_ev(0, note, knob(P_LV0 + note) * (vel >= 100u ? 1.0f : 0.68f));
            if ((e >> 15 & 1u) && aj_ctl.playing && aj_ctl.dstep >= 0) tap(note);
        } else if (e >> 16 == 2u) {
            nheld = 0;
            bass_ev(0, E_OFF, 0, 0);
        } else {
            for (i = k = 0; i < nheld; i++) if (held[i] != note) held[k++] = held[i];
            i = nheld; nheld = k;
            if (vel) {
                if (nheld == sizeof held) nheld--;
                held[nheld++] = (uint8_t)note;
                bass_ev(0, i ? E_SLIDE : E_TRIG, note, vel >= 100u);
                to_off = -1.0f; slid = 0;
            } else if (!nheld) {
                if (i) bass_ev(0, E_OFF, 0, 0);
            } else if (i != k) {
                bass_ev(0, E_SLIDE, held[nheld - 1u], 0);
            }
        }
    }
}
static void sequence(uint32_t n)
{
    float fn = (float)n;
    nbev = ndev = 0;
    if (aj_ctl.stop) {
        aj_ctl.stop = aj_ctl.start = aj_ctl.playing = aj_ctl.end = ending = 0;
        aj_ctl.bstep = aj_ctl.dstep = -1;
        slid = 0; to_off = -1.0f;
        bass_ev(0, E_OFF, 0, 0);
    }
    if (aj_ctl.start) {
        aj_ctl.start = 0; aj_ctl.playing = 1;
        dpos = bpos = 0; to_step = 0.0f; ending = tapped = 0;
        clk_n = 0; clk_due = 1;
    }
    if (!aj_ctl.playing) take_pending();
    live();
    if (aj_ctl.ext) {                           /* a clock a block at most: at 200 BPM one comes every 551 samples */
        clk_since += fn;
        ext_idle += n;
        if (ext_idle > 44100u) { aj_ctl.ext = 0; clk_len = 0.0f; }
    }
    if (to_off >= 0.0f) {
        if (to_off < fn) { bass_ev((uint32_t)to_off, E_OFF, 0, 0); to_off = -1.0f; }
        else to_off -= fn;
    }
    if (aj_ctl.playing) {
        ending = aj_ctl.end;
        since += fn;
        if (aj_ctl.ext) {
            if (clk_due) { clk_due = 0; to_step = dpos & 1u ? step_base() * swing() : 0.0f; }
        }
        if (to_step >= 0.0f && to_step < fn) {
            uint32_t at = (uint32_t)to_step;
            step(at);
            if (to_off >= 0.0f) {
                if (to_off < fn) { bass_ev((uint32_t)to_off, E_OFF, 0, 0); to_off = -1.0f; }
                else to_off -= fn;
            }
            since += fn;                        /* step() counted it from this block's start */
            to_step = aj_ctl.ext ? -1.0f : to_step + step_len - fn;
        } else if (to_step >= 0.0f) {
            to_step -= fn;
        } else if (!aj_ctl.ext) {
            to_step = 0.0f;                     /* the clock went away: go on alone */
        }
    }
}
void aj_engine_midi_rt(uint32_t st)
{
    if (st == 0xF8u) {
        if (aj_ctl.ext && clk_seen && clk_since > 200.0f)
            clk_len = clk_len > 0.0f ? clk_len + 0.1f * (clk_since - clk_len) : clk_since;
        clk_since = 0.0f; clk_seen = 1; ext_idle = 0;
        aj_ctl.ext = 1;
        if (aj_ctl.playing && ++clk_n >= clocks()) { clk_n = 0; clk_due = 1; }
    } else if (st == 0xFAu || st == 0xFBu) {    /* the clock after it is the first step's */
        if (st == 0xFAu) dpos = bpos = 0;
        ending = aj_ctl.end = aj_ctl.start = 0;
        aj_ctl.playing = aj_ctl.ext = 1;
        ext_idle = 0; clk_seen = 0;
        clk_n = clocks() - 1u; clk_due = 0; to_step = -1.0f;
    } else if (st == 0xFCu) {
        aj_ctl.stop = 1;
    }
}
static void lq_put(uint32_t e)
{
    if (lq_w - lq_r >= LQ) {
        lq_overflow = 1;
        return;
    }
    lq[lq_w % LQ] = e;
    lq_w++;
}
void aj_live_note(uint32_t note, uint32_t vel) { lq_put((note & 127u) | (vel & 127u) << 8); }
void aj_live_drum(uint32_t lane, uint32_t vel, uint32_t write)
{
    if (lane < 8u && vel) lq_put(lane | (vel & 127u) << 8 | (write ? 1u << 15 : 0u) | 1u << 16);
}
void aj_live_off(void) { lq_put(2u << 16); }

/* ---- the drums: a job for either core. It touches only what is below, dev[] and the kit */
static struct { float drive, crush, filter, vol; } dk;  /* the knobs, 0..1, set before the job */
static struct { float drive, crush, filter, gain, ph, hold, set; } ds;

static void drum_job(uint32_t n)
{
    uint32_t i = 0, e = 0, c, t0 = core.ticks ? core.ticks() : 0;
    while (i < n) {                             /* the voices, split where one is hit */
        uint32_t to = n;
        for (; e < ndev && dev[e].at <= i; e++) aj_606_hit(dev[e].lane, dev[e].gain);
        if (e < ndev && dev[e].at < n) to = dev[e].at;
        aj_606_render(drum + i, to - i);
        i = to;
    }
    for (c = 0; c < n; c += CHUNK) {
        uint32_t end = c + CHUNK < n ? c + CHUNK : n;
        float v, k, post, sat, f;
        ds.drive += 0.11f * (dk.drive - ds.drive);
        ds.crush += 0.11f * (dk.crush - ds.crush);
        ds.filter += 0.07f * (dk.filter - ds.filter);
        if (aj_absf(dk.crush - ds.crush) < 0.001f) ds.crush = dk.crush;
        if (aj_absf(dk.filter - ds.filter) < 0.0005f) ds.filter = dk.filter;
        v = ds.drive;
        if (v > 0.002f) {
            k = 1.0f + v * 9.0f;
            sat = v * 2.0f / aj_tanhf(2.0f * k);
            post = 1.0f / (1.0f + v * 4.0f);
            for (i = c; i < end; i++) {
                float x = aj_clampf(drum[i], -2.0f, 2.0f);
                drum[i] = ((1.0f - v) * x + sat * aj_tanhf(k * x)) * post;
            }
        }
        if (ds.crush > 0.002f) {
            float rate = 1.0f / (1.0f + ds.crush * ds.crush * 30.0f), q = 2.0f * aj_exp2f(ds.crush * 12.0f - 16.0f), iq = 1.0f / q;
            for (i = c; i < end; i++) {
                ds.ph += rate;
                if (ds.ph >= 1.0f) {
                    float x = drum[i] * iq;
                    ds.ph -= 1.0f;
                    ds.hold = (float)(int32_t)(x + (x < 0.0f ? -0.5f : 0.5f)) * q;
                }
                drum[i] = ds.hold;
            }
        }
        f = ds.filter;
        if (f != ds.set) {
            ds.set = f;
            bq_set(&df_lp, 0, f < 0.48f ? 20000.0f * aj_exp2f(-7.0588937f * (0.48f - f) / 0.48f) : 20000.0f, f < 0.48f ? 2.0f : 0.7071f);
            bq_set(&df_hp, 1, f > 0.52f ? 10.0f * aj_exp2f(8.2288187f * (f - 0.52f) / 0.48f) : 10.0f, f > 0.52f ? 2.0f : 0.7071f);
        }
        if (f < 0.48f) for (i = c; i < end; i++) drum[i] = bq(&df_lp, drum[i]);
        else if (f > 0.52f) for (i = c; i < end; i++) drum[i] = bq(&df_hp, drum[i]);
    }
    {
        float g = ds.gain, dg = (dk.vol - g) / (float)n;
        for (i = 0; i < n; i++) { g += dg; drum[i] *= g; }
        ds.gain = dk.vol;
    }
    if (core.ticks) aj_ctl.t_drums = core.ticks() - t0;
}

/* ---- the bass */
static struct { float cutoff, reso, env, drive, wave, gain, x1; } bs;

static inline float shape(float x)              /* tanh(2.5 x) / tanh(2.5), flat past 1 */
{
    return aj_tanhf(2.5f * aj_clampf(x, -1.0f, 1.0f)) * 1.0135673f;
}
static void bass_block(uint32_t n)
{
    uint32_t i = 0, e = 0, c;
    float g, dg, target = aj.bus & 1u ? 0.0f : knob(P_BASS) * 1.1f;
    aj_303_decay(&tb, 200.0f * aj_exp2f(3.3219281f * knob(P_DECAY)));
    aj_303_accent(&tb, (float)aj.p[P_ACCENT]);
    tb.tuning = 440.0f * aj_exp2f((knob(P_TUNE) - 0.5f) * (1.0f / 6.0f));
    for (c = 0; c < n; c += CHUNK) {
        uint32_t end = c + CHUNK < n ? c + CHUNK : n;
        float pre, post;
        bs.cutoff += 0.114f * (knob(P_CUTOFF) - bs.cutoff);
        bs.reso += 0.114f * ((float)aj.p[P_RESO] - bs.reso);
        bs.env += 0.114f * ((float)aj.p[P_ENV] - bs.env);
        bs.drive += 0.114f * (knob(P_DRIVE) - bs.drive);
        bs.wave += 0.114f * (knob(P_WAVE) - bs.wave);
        aj_303_cutoff(&tb, 314.0f * aj_exp2f(2.9306373f * bs.cutoff));
        aj_303_env(&tb, bs.env);
        aj_303_reso(&tb, bs.reso);
        tb.blend = bs.wave;
        for (i = c; i < end;) {
            uint32_t to = end;
            for (; e < nbev && bev[e].at <= i; e++) {
                if (bev[e].kind == E_TRIG) aj_303_trigger(&tb, bev[e].note, bev[e].accent);
                else if (bev[e].kind == E_SLIDE) aj_303_slide(&tb, bev[e].note, bev[e].accent);
                else aj_303_release(&tb);
            }
            if (e < nbev && bev[e].at < end) to = bev[e].at;
            aj_303_render(&tb, bass + i, to - i);
            i = to;
        }
        pre = 0.35f + bs.drive * bs.drive * 7.0f;
        post = 0.6f / shape(aj_minf(1.0f, pre * 0.6f));
        for (i = c; i < end; i++) {             /* the curve twice a sample: half the aliasing */
            float x = bass[i] * pre, y = 0.5f * (shape(0.5f * (x + bs.x1)) + shape(x));
            bs.x1 = x;
            bass[i] = bq(&rumble, bq(&tone, y * post));
        }
    }
    g = bs.gain;
    dg = (target - g) / (float)n;
    for (i = 0; i < n; i++) { g += dg; bass[i] *= g; }
    bs.gain = target;
}

/* ---- the reverb: two all-passes into four lines that feed each other */
static const uint16_t RV_N[4] = {1447, 1801, 2203, 2671}, AP_N[2] = {241, 577};
#define RV_Q 8192.0f
static int16_t rv_d[4][2672], ap_d[2][578], pre_d[512];
static uint32_t rv_i[4], ap_i[2], pre_i;
static float rv_lp[4], rv_g[4], rv_open;

static inline int16_t q16(float x) { return (int16_t)aj_clampf(x, -32767.0f, 32767.0f); }
static inline float reverb(float x, float *right)
{
    float v[4], s, y;
    uint32_t i;
    y = (float)pre_d[pre_i];
    pre_d[pre_i] = q16(x * RV_Q);
    pre_i = (pre_i + 1u) & 511u;
    x = y;
    for (i = 0; i < 2u; i++) {
        float d = (float)ap_d[i][ap_i[i]], w = x + 0.6f * d;
        ap_d[i][ap_i[i]] = q16(w);
        if (++ap_i[i] == AP_N[i]) ap_i[i] = 0;
        x = d - 0.6f * w;
    }
    for (i = 0; i < 4u; i++) {                  /* each darkens as it goes round */
        rv_lp[i] += 0.55f * ((float)rv_d[i][rv_i[i]] * rv_g[i] - rv_lp[i]) + TINY;
        v[i] = rv_lp[i];
    }
    s = 0.5f * (v[0] + v[1] + v[2] + v[3]);
    for (i = 0; i < 4u; i++) {
        rv_d[i][rv_i[i]] = q16(x * 0.5f + s - v[i]);
        if (++rv_i[i] == RV_N[i]) rv_i[i] = 0;
    }
    *right = (v[1] - v[3]) * (1.0f / RV_Q);
    return (v[0] - v[2]) * (1.0f / RV_Q);
}

/* ---- the mix */
static struct { float bsend, dsend, rsend, fb, env, gain; } mx;

void aj_engine_init(const aj_core_t *c)
{
    uint32_t i;
    core = *c;
    aj_303_tables(mem.scratch);
    for (i = 0; i < DL_N; i++) mem.d[i] = 0;
    aj_303_init(&tb, SR);
    aj_606_init(SR);
    bq_set(&tone, 0, 9000.0f, 1.0593f);         /* (Web Audio gives a Q in dB: 0.5) */
    bq_set(&rumble, 1, 28.0f, 1.0839f);
    bq_set(&dly_lp, 0, 4200.0f, 1.0593f);
    bq_set(&dly_hp, 1, 180.0f, 1.0593f);
    bq_set(&rv_hp, 1, 160.0f, 1.0839f);
    for (i = 0; i < 4u; i++) rv_g[i] = aj_expf(-6.9077553f * (float)RV_N[i] / (2.6f * SR));
    bs.cutoff = knob(P_CUTOFF); bs.reso = (float)aj.p[P_RESO]; bs.env = (float)aj.p[P_ENV];
    ds.filter = 0.5f; ds.set = -1.0f;
    mx.gain = 1.0f;
    to_off = -1.0f; step_len = 5512.0f;
    aj_ctl.want_b = aj_ctl.want_d = -1;
    aj_ctl.bstep = aj_ctl.dstep = -1;
    dl_time = 3.0f * 5292.0f;
}

void aj_engine_render(int32_t *out, uint32_t n)
{
    uint32_t i, t0 = core.ticks ? core.ticks() : 0, on1, pk = aj_ctl.peak;
    float bs1, ds1, rs1, fb1, k = 1.0f / (float)n, want;
    if (n > AJ_BLOCK) n = AJ_BLOCK;
    sequence(n);
    dk.drive = knob(P_DDRIVE); dk.crush = knob(P_CRUSH); dk.filter = knob(P_DFILT);
    dk.vol = knob(P_DRUMS) * 1.25f;
    on1 = core.run && core.run(drum_job, n);
    if (!on1) drum_job(n);
    aj_ctl.one_core = !on1;
    bass_block(n);
    if (on1 && core.wait()) {                   /* core 1 is held from now on */
        core.run = 0;
        drum_job(n);
    }
    bs1 = aj_ctl.bthrow ? 1.0f : knob(P_BDELAY);
    ds1 = aj_ctl.dthrow ? 1.3f : knob(P_DDELAY) * 1.2f;
    rs1 = knob(P_REVERB) * 0.9f;
    fb1 = knob(P_FEEDBACK) * 0.9f;
    bs1 = (bs1 - mx.bsend) * k; ds1 = (ds1 - mx.dsend) * k; rs1 = (rs1 - mx.rsend) * k; fb1 = (fb1 - mx.fb) * k;
    want = (float)(int32_t)aj_clampf(step_base() * (float)(2u + aj.p[P_DIV]), 441.0f, (float)(DL_N - 2u));
    if (rs1 != 0.0f || mx.rsend > 0.0f) rv_open = 6.0f * SR;    /* it rings on after the send closes */
    for (i = 0; i < n; i++) {
        float b = bass[i], d = drum[i], w, l, r, a, x;
        uint32_t q;
        mx.bsend += bs1; mx.dsend += ds1; mx.rsend += rs1; mx.fb += fb1;
        dl_time += aj_clampf(0.0005f * (want - dl_time), -0.5f, 0.5f);
        if (aj_absf(want - dl_time) < 0.01f) dl_time = want;
        q = (uint32_t)dl_time;
        a = (float)mem.d[(dl_w - q) & (DL_N - 1u)];
        a += (dl_time - (float)q) * ((float)mem.d[(dl_w - q - 1u) & (DL_N - 1u)] - a);
        w = bq(&dly_hp, bq(&dly_lp, a * (1.0f / DL_Q)));
        mem.d[dl_w & (DL_N - 1u)] = q16((b * mx.bsend + d * mx.dsend + w * mx.fb) * DL_Q);
        dl_w++;
        l = r = b + d + 0.75f * w;
        if (rv_open > 0.0f) {
            float rr, rl = reverb(bq(&rv_hp, d * mx.rsend), &rr);
            l += 2.2f * rl; r += 2.2f * rr;
            rv_open -= 1.0f;
        }
        l *= 0.56f; r *= 0.56f;                 /* the app's 0.7 of headroom and its MASTER at 80 % */
        a = aj_maxf(aj_absf(l), aj_absf(r));
        mx.env += (a > mx.env ? 0.0076f : 0.00015f) * (a - mx.env);
        if (!(i & 15u)) {                       /* over -6 dB, 4 : 1, with a knee of 6 dB */
            float db = 6.0206f * aj_log2f(mx.env + 1.0e-6f), over = db + 6.0f, cut;
            cut = over <= 0.0f ? 0.0f : over < 6.0f ? 0.0625f * over * over : 0.75f * over - 2.25f;
            mx.gain = aj_exp2f(-0.16609640f * cut) * 1.3f;
        }
        l *= mx.gain; r *= mx.gain;
        a = aj_absf(l);
        if (a > 0.7f) { x = 0.7f + 0.3f * aj_tanhf((a - 0.7f) * 3.3333333f); l = l < 0.0f ? -x : x; }
        a = aj_absf(r);
        if (a > 0.7f) { x = 0.7f + 0.3f * aj_tanhf((a - 0.7f) * 3.3333333f); r = r < 0.0f ? -x : x; }
        a = aj_maxf(aj_absf(l), aj_absf(r)) * 32767.0f;
        if (a > (float)pk) pk = (uint32_t)a;
        out[2u * i] += (int32_t)(l * 32767.0f);
        out[2u * i + 1u] += (int32_t)(r * 32767.0f);
    }
    aj_ctl.peak = pk;
    if (core.ticks) aj_ctl.t_block = core.ticks() - t0;
}
