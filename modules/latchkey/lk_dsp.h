/* SPDX-License-Identifier: GPL-3.0-only */
/* What the engine's files share. Times: a block is 256 frames (5.8 ms) at 44.1 kHz, H = 128 at the half rate, where all
 * is made but the Moog. */
#ifndef LK_DSP_H
#define LK_DSP_H
#include "lk_engine.h"
#include "lk_math.h"
#include "lk_data.h"
#define BLK 256u
#define H 128u
#define FS 44100.0f
#define HS 22050.0f
#define BLKS (FS / 256.0f)                      /* blocks a second: 172.27 */

/* one voice is one note */
#define CBANDS 76u                              /* of the choir, a note */
typedef struct { float p[CBANDS], si[CBANDS], sq[CBANDS], dz[6], dzt[6], deg[3]; uint8_t dht[3]; } choir_t;
typedef struct {
    float p[LK_NPARTIAL], q[LK_NPARTIAL][4];    /* each partial: its phase, and how far its two turns have come */
    float off[LK_NPARTIAL];                     /* DETUNE's share, -1 .. 1 */
    const lk_root_t *root;
    uint32_t strike, since;                     /* blocks till the next blow, and since the last */
    float vel, to, up, ka;                      /* the velocity; the last blow's, how far it has come (0 .. 1), and how fast it does */
    const lk_knock_t *kn; uint32_t kat; int32_t kp, ki; float kg;
} piano_t;
typedef struct { const lk_tape_t *t; uint32_t n; float fr, h[4]; int32_t p, i; } head_t;      /* a head over a tape */
typedef struct { head_t hd[2][2]; float spin, lvl, lvt; } tape_t;      /* [flute, strings][first, second] */
typedef struct { float perc, click; } organ_t;
typedef struct { float ph[3], sub, z[4], fe, g, d, k, pw; uint32_t peak; } moog_t;
typedef struct {
    uint8_t on, gate, inst, note;
    uint8_t loop, mute, vel, pend;              /* mute: goes this block, then plays what pend says (note + 1) */
    uint8_t pinst, pvel, ploop, held;           /* held: blocks it has been held, to 200: VIBRATO comes late */
    uint32_t age, left, pleft;                  /* left: blocks a looped note still has */
    float e, amp, gl, gr, v;                    /* the envelope; the gains this block ends on; the velocity */
    float glide, pit, was;                      /* semitones to go; the pitch, and a block ago over now */
    float lp, lr, dr, drt, px;                  /* the LFO's phase and rate; DRIFT; the place left to right */
    union { choir_t c; piano_t p; tape_t t; organ_t o; moog_t m; } u;
} voice_t;
#define NV_DRONE 10u
#define NV_MELODY 12u
#define NVOICE (NV_DRONE + NV_MELODY)
extern voice_t lk_voice[NVOICE];

/* what each part works in: one core each */
#define NBIN 236u                               /* of 43 Hz: to 10 kHz */
#define BINS (NBIN + 8u)
typedef struct {
    float l[2u * BINS], r[2u * BINS], m[2u * BINS];     /* the spectrum, re im, from bin -4: left, right, the middle */
    float z[1024];                              /* the transform */
    float tail[2][2u * H];                      /* what the last frame leaves for this block: [voices, organ] */
    uint8_t ring[2];                            /* there is some */
    float h[2u * H], f[2u * BLK];               /* out: the half rate and, for the Moog, the full one */
    float rv[2u * H], ec[H];                    /* into the space and the echo */
    float tp[2u * H], w[H];                     /* the tapes; the organ before its cabinet */
    uint32_t moog, cab, tapes;                  /* f has something; blocks the cabinet and the tapes' amplifier still have to run */
    uint32_t seed;
    float s[LK_NINST][I_N], q[Q_N];             /* the settings, gliding */
    float norm, bend, atk, gain;                /* a chord's share; semitones; ATTACK in seconds; the part's level */
    /* the choir's throats */
    float curve[2][128], dpp[2], dmt[2], dmv[2]; uint32_t ci, ready;
    /* the organ: 91 wheels, a scanner, a cabinet */
    float wp[91], wg[91], scan[64], horn[64]; uint32_t sw;
    float sph, hph, dph, hsp, dsp, x1, x2, hpf, clickg, odc;
    /* the tapes' one motor */
    float wow[3], wowt, wowv, tl[4], hiss;      /* (tl: the tone's two states, the speed a block ago and now) */
} part_t;
extern part_t lk_w[LK_NPART];

static inline uint32_t rnd(part_t *w) { uint32_t s = w->seed; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return w->seed = s; }
static inline float rndf(part_t *w) { return (float)(int32_t)rnd(w) * (1.0f / 2147483648.0f); }        /* -1 .. 1 */

extern float lk_sin[641];                       /* 512 a turn */
static inline void cis(float p, float *c, float *s)     /* p: turns, 0 .. 1 */
{
    float x = p * 512.0f, f;
    int32_t i = (int32_t)x;
    f = x - (float)i;
    *s = lk_sin[i] + f * (lk_sin[i + 1] - lk_sin[i]);
    *c = lk_sin[i + 128] + f * (lk_sin[i + 129] - lk_sin[i + 128]);
}
static inline float turn1(float p) { return p - (float)(int32_t)p; }      /* p >= 0 */
float lk_hz(float note);

void lk_spec_init(void);
void lk_spec_clear(part_t *w);
void lk_frame(part_t *w, uint32_t which, uint32_t any); /* the spectrum as a block: into h (0) or w (1) */
void lk_choir_part(part_t *w);                  /* the throats, once a block */
void lk_choir_on(part_t *w, voice_t *v);
void lk_choir(part_t *w, voice_t *v, float gl, float gr);
void lk_piano_on(part_t *w, voice_t *v, float vel);
void lk_piano(part_t *w, voice_t *v, float gl, float gr, uint32_t latched);
void lk_organ_voice(part_t *w, voice_t *v, float g);
void lk_organ_part(part_t *w);
void lk_tape_on(part_t *w, voice_t *v);
void lk_tape(part_t *w, voice_t *v, float gl0, float gl1, float gr0, float gr1);
void lk_tape_motor(part_t *w);
void lk_tape_part(part_t *w);
void lk_moog_on(part_t *w, voice_t *v, uint32_t legato);
void lk_moog(part_t *w, voice_t *v, float gl0, float gl1, float gr0, float gr1);
void lk_organ_cab(part_t *w, float gain, float nrm);
void lk_fx_init(void);
void lk_fx(int32_t *out, uint32_t frozen, float duck0, float duck1);
#endif
