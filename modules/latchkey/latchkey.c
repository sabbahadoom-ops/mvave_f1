/* SPDX-License-Identifier: GPL-3.0-only */
/* LATCHKEY: keys that stay down for a bed of sound, and melodies over it, one on another. Five instruments: a Mellotron,
 * a grand piano, a Hammond, a Moog, and the choir of DR(.)NE. This file is the panel: keys, knobs, lights, the screen, and
 * what is kept in flash. The sound is lk_engine.c's.
 *
 * Two parts, each with an instrument of its own. DRONE's keys latch: pressed, a note stays; pressed again, it goes. MELODY's
 * sound as long as they are held. REC puts what both play on a loop, layer on layer. ARP says whose the keys and
 * the knobs are, SEQ splits the keys between the two. README.md has the whole map. */
#include "hb_module.h"
#include "lk_engine.h"
#include "lk_math.h"

static const hb_host_t *H;

/* ---- where the player is */
enum { PG_HOME, PG_EDIT, PG_ENV, PG_LFO, PG_FX, PG_GLO };
#define NSCENE 8u
#define NLATCH 8u
#define NOBODY 255u
static uint32_t part, page, scene, picking, froze;      /* part: whose the keys and knobs are; picking: the white keys are scenes */
typedef struct { uint8_t note, inst, key; } latch_t;    /* key: the note of the key that latched it, before the host's TRANSPOSE */
static latch_t latch[NLATCH];
static uint32_t nlatch;
static uint8_t key_note[27], key_inst[27];      /* what a key down plays in MELODY: the note + 1 */
static int32_t shift;                           /* what the host's TRANSPOSE made of the last key */
static uint32_t arp_keys;
static uint32_t arp_mute;                       /* its arpeggio has taken a key of DRONE's: that one latches, no more */
static uint32_t hold_id = NOBODY, hold_t, stored;       /* a button with something to do when held; SAVE was held over a key */
static uint32_t save_t, want;                   /* the bank is to be written (the sound goes down first); 1 + the scene to come */
static uint32_t pedal;
static uint8_t pend_off[16];                    /* notes the pedal still holds, a bit each */
static char msg[20];
static uint32_t msg_t;

/* ---- kept in flash: the settings as they stand, and eight scenes: settings, the notes latched, the loop */
#define MAGIC 0xB1u
typedef struct { uint8_t magic, scene, part, pad; lk_set_t set; } live_t;
typedef struct { char name[10]; uint8_t n, pad; latch_t latch[NLATCH]; lk_set_t set; lk_loop_t loop; } scene_t;
typedef struct { uint8_t magic, pad[3]; scene_t s[NSCENE]; } bank_t;
_Static_assert(sizeof(live_t) <= 240, "the settings record");
_Static_assert(sizeof(bank_t) <= HB_BANK_MAX, "the bank");
static live_t live_rec;
static bank_t bank;
static uint32_t dirty_t;                        /* 0: nothing to keep */

static uint32_t dirty;                          /* what to draw again: a bit a part, first to last */
enum { D_BED = 1, D_LOOP = 2, D_KNOBS = 4, D_HEAD = 8, D_ALL = 15 };
static void touched(void) { dirty |= D_KNOBS | D_HEAD; dirty_t = H->ms() | 1u; }
static void say(const char *s)
{
    uint32_t i;
    for (i = 0; s[i] && i < sizeof msg - 1u; i++) msg[i] = s[i];
    msg[i] = 0;
    msg_t = H->ms() | 1u;
    dirty |= D_KNOBS;
}

/* ---- text */
static char *put(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *num(char *p, int32_t v)
{
    char t[12];
    uint32_t n = 0, u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0) *p++ = '-';
    do { t[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}
static char *secs(char *p, float s)             /* 120 MS, 1.4 S, 24 S, 6 MIN */
{
    if (s < 0.995f) return put(num(p, (int32_t)(s * 1000.0f + 0.5f)), " MS");
    if (s < 9.95f) { int32_t d = (int32_t)(s * 10.0f + 0.5f); p = put(num(p, d / 10), "."); return put(num(p, d % 10), " S"); }
    if (s < 119.0f) return put(num(p, (int32_t)(s + 0.5f)), " S");
    return put(num(p, (int32_t)(s / 60.0f + 0.5f)), " MIN");
}
static const char NOTE_NAME[12][3] = {"C", "C#", "D", "EB", "E", "F", "F#", "G", "G#", "A", "BB", "B"};
static char *note_name(char *p, uint32_t n) { return num(put(p, NOTE_NAME[n % 12u]), (int32_t)(n / 12u) - 1); }
static const char INST[LK_NINST][10] = {"MELLOTRON", "PIANO", "HAMMOND", "MOOG", "CHOIR"};
static const char PART[LK_NPART][7] = {"DRONE", "MELODY"};

/* ---- the knobs. A knob is a byte: of the part (Q), of its instrument (I), or of everything (G) */
enum { K_NONE, K_Q = 0x20, K_I = 0x40, K_G = 0x60 };
typedef struct { uint8_t k[4]; char label[4][8]; } knobs_t;
static const knobs_t P_INST[LK_NINST][2] = {
    {{{K_I, K_I + 1, K_I + 2, K_I + 3}, {"TAPE", "TONE", "WOW", "AGE"}}, {{K_I + 4, K_I + 5, K_I + 6, K_I + 7}, {"SPREAD", "HALF", "PULL", "LEVEL"}}},
    {{{K_I, K_I + 1, K_I + 2, K_I + 3}, {"BRIGHT", "RING", "REPEAT", "DETUNE"}}, {{K_I + 4, K_I + 5, K_I + 6, K_I + 7}, {"KNOCK", "WIDTH", "TOUCH", "LEVEL"}}},
    {{{K_I, K_I + 1, K_I + 2, K_I + 3}, {"BARS", "PERC", "LESLIE", "DRIVE"}}, {{K_I + 4, K_I + 5, K_I + 6, K_I + 7}, {"SUB", "CLICK", "VIB", "LEVEL"}}},
    {{{K_I, K_I + 1, K_I + 2, K_I + 3}, {"CUTOFF", "RESO", "ENV", "WAVE"}}, {{K_I + 4, K_I + 5, K_I + 6, K_I + 7}, {"DETUNE", "SUB", "DECAY", "LEVEL"}}},
    {{{K_I, K_I + 1, K_I + 2, K_I + 3}, {"VOWEL", "CHOIR", "SWELL", "MOVE"}}, {{K_I + 4, K_I + 5, K_I + 6, K_I + 7}, {"THROAT", "HARM", "GHOST", "LEVEL"}}}};
static const knobs_t P_ENV[LK_NPART] = {{{K_Q + Q_ATTACK, K_Q + Q_RELEASE, K_NONE, K_NONE}, {"ATTACK", "RELEASE", "", ""}},
                                        {{K_Q + Q_ATTACK, K_Q + Q_RELEASE, K_Q + Q_GLIDE, K_Q + Q_MONO}, {"ATTACK", "RELEASE", "GLIDE", "VOICES"}}};
static const knobs_t P_LFO[LK_NPART] = {{{K_Q + Q_LFO, K_Q + Q_RATE, K_Q + Q_DRIFT, K_Q + Q_PAN}, {"SWELL", "RATE", "DRIFT", "PAN"}},
                                        {{K_Q + Q_LFO, K_Q + Q_RATE, K_Q + Q_DRIFT, K_Q + Q_PAN}, {"VIBRATO", "RATE", "DRIFT", "PAN"}}};
static const knobs_t P_FX = {{K_Q + Q_SPACE, K_Q + Q_ECHO, K_G + G_TIME, K_G + G_FEEDBACK}, {"SPACE", "ECHO", "TIME", "REPEATS"}};
static const knobs_t P_GLO = {{K_G + G_DARK, K_G + G_SPLIT, K_G + G_CHAN, K_G + G_TUNE}, {"DARK", "SPLIT", "DRONE", "TUNE"}};
static uint32_t inst(void) { return lk.part[part].q[Q_INST]; }
static const knobs_t *shown(void)
{
    switch (page) {
    case PG_HOME: case PG_EDIT: return &P_INST[inst()][page];
    case PG_ENV: return &P_ENV[part];
    case PG_LFO: return &P_LFO[part];
    case PG_FX: return &P_FX;
    default: return &P_GLO;
    }
}
static uint8_t *knob(uint32_t k, uint32_t *hi)
{
    uint32_t i = k & 31u;
    if (k >= K_G) { *hi = lk_ghi(i); return &lk.g[i]; }
    if (k >= K_I) { *hi = lk_hi(inst(), i); return &lk.part[part].i[inst()][i]; }
    *hi = lk_qhi(i);
    return &lk.part[part].q[i];
}
static void nudge(uint8_t *p, uint32_t hi, int32_t c)
{
    int32_t v = *p + (hi < 3u ? (c > 0 ? 1 : -1) : c);
    *p = (uint8_t)(v < 0 ? 0 : v > (int32_t)hi ? (int32_t)hi : v);
}
static void turn(uint32_t n, int32_t c)
{
    uint32_t k = shown()->k[n], hi;
    uint8_t *p;
    if (k == K_NONE) return;
    p = knob(k, &hi);
    nudge(p, hi, c);
    touched();
}
static const uint16_t TAIL[LK_SPACES] = {0, 15, 20, 26, 34, 45, 59, 77, 101, 133, 175, 230, 302, 397, 521, 685, 900, 1800, 3600, 7200, 15000, 36000};
static void value(char *t, uint32_t k)
{
    static const char SPIN[3][5] = {"OFF", "SLOW", "FAST"};
    static const char VOW[5][2] = {"U", "O", "A", "E", "I"};
    uint32_t hi, i = k & 31u, in = inst();
    int32_t v;
    t[0] = 0;
    if (k == K_NONE) return;
    v = *knob(k, &hi);
    if (k >= K_G) {
        if (i == G_TIME) secs(t, 0.06f * lk_exp2f((float)v * (4.3f / 32.0f)));
        else if (i == G_TUNE) num(put(t, v > 50 ? "+" : ""), v - 50);
        else if (i == G_SPLIT) note_name(t, 53u + (uint32_t)v);
        else if (i == G_CHAN) num(put(t, "CH "), v + 1);
        else if (i == G_DARK) { if (!v) put(t, "OPEN"); else { float f = 12000.0f * lk_exp2f(-0.5163f * (float)(v - 1)); if (f < 1000.0f) put(num(t, (int32_t)f), " HZ"); else put(num(t, (int32_t)(f * 0.001f + 0.5f)), " KHZ"); } }
        else put(num(t, v * 100 / (int32_t)hi), "%");
        return;
    }
    if (k >= K_I) {
        if (in == LK_ORGAN && i == OR_LESLIE) { put(t, SPIN[v]); return; }
        if (in == LK_TAPE && i == TP_HALF) { put(t, v ? "ON" : "OFF"); return; }
        if (in == LK_TAPE && i == TP_BLEND) { if (!v) put(t, "FLUTE"); else if (v == 32) put(t, "STRING"); else put(num(t, v * 100 / 32), "% ST"); return; }
        if (in == LK_CHOIR && i == CH_VOWEL) { uint32_t a = (uint32_t)v / 8u, f = (uint32_t)v & 7u; if (f) put(put(put(t, VOW[a]), "-"), VOW[a + 1u]); else put(t, VOW[a]); return; }
        if (in == LK_PIANO && i == PN_REPEAT) { if (!v) put(t, "OFF"); else secs(t, 18.0f * lk_exp2f((float)v * (-5.0f / 32.0f))); return; }
        if (in == LK_PIANO && i == PN_SUSTAIN && v == 32) { put(t, "EVER"); return; }
        if (in == LK_MOOG && i == MG_WAVE) { put(t, !v ? "TRI" : v == 16 ? "SAW" : v == 32 ? "PULSE" : v < 16 ? "TR-SW" : "SW-PU"); return; }
    } else {
        if (i == Q_ATTACK) { secs(t, 0.004f * lk_exp2f((float)v * (11.3f / 32.0f))); return; }
        if (i == Q_RELEASE) { secs(t, 0.03f * lk_exp2f((float)v * (9.5f / 32.0f))); return; }
        if (i == Q_MONO) { put(t, v ? "MONO" : "POLY"); return; }
        if (i == Q_GLIDE && !v) { put(t, "OFF"); return; }
        if (i == Q_RATE) { float s = part ? 1.5f * lk_exp2f((float)v * (2.6f / 32.0f)) : 1.0f / (0.015f * lk_exp2f((float)v * (7.0f / 32.0f)));
                           if (part) put(num(t, (int32_t)(s + 0.5f)), " HZ"); else secs(t, s); return; }
    }
    num(t, v * 100 / (int32_t)hi);
}

/* ---- DRONE's keys: what is latched */
static uint32_t find(uint32_t note, uint32_t in, uint32_t k)   /* k: by its key, else by what sounds */
{
    uint32_t i;
    for (i = 0; i < nlatch; i++) if ((k ? latch[i].key : latch[i].note) == note && latch[i].inst == in) return i;
    return NOBODY;
}
static void drop(uint32_t i)
{
    lk_off(LK_DRONE, latch[i].inst, latch[i].note);
    for (nlatch--; i < nlatch; i++) latch[i] = latch[i + 1u];
}
static void add(uint32_t note, uint32_t in, uint32_t k, uint32_t vel)
{
    if (nlatch == NLATCH) drop(0);              /* eight are held: the oldest gives its place */
    latch[nlatch].note = (uint8_t)note; latch[nlatch].key = (uint8_t)k; latch[nlatch++].inst = (uint8_t)in;
    lk_on(LK_DRONE, in, note, vel);
}
static void still_there(void);
static void toggle(uint32_t note, uint32_t k, uint32_t vel)
{
    uint32_t in = lk.part[LK_DRONE].q[Q_INST], i;
    still_there();
    i = find(k, in, 1);
    if (i == NOBODY) i = find(note, in, 0);
    if (i != NOBODY) drop(i); else add(note, in, k, vel);
    dirty |= D_BED;
}
static void drop_all(void) { while (nlatch) drop(nlatch - 1u); dirty |= D_BED; }
static void still_there(void)                   /* what the loop has taken over, or the engine had no time for, is not latched any more */
{
    static uint32_t handed;
    uint32_t i, j, h = lk_stat.handed, took = h != handed;
    if (!lk_idle()) return;
    handed = h;
    for (i = 0; i < nlatch;) {
        if (lk_holds(latch[i].inst, latch[i].note)) { i++; continue; }
        for (nlatch--, j = i; j < nlatch; j++) latch[j] = latch[j + 1u];
        if (!took) say("CPU FULL");
        dirty |= D_BED;
    }
}

/* ---- MELODY's */
static void sound(uint32_t note, uint32_t vel)  /* without a key of its own: MIDI's, the host's */
{
    uint32_t in = lk.part[LK_MELODY].q[Q_INST];
    if (note > 127u) return;
    if (vel) { pend_off[note >> 3] &= (uint8_t)~(1u << (note & 7u)); lk_on(LK_MELODY, in, note, vel); }
    else if (pedal) pend_off[note >> 3] |= (uint8_t)(1u << (note & 7u));
    else lk_off(LK_MELODY, LK_ANY, note);       /* (the instrument may have changed since) */
}
static void pedal_to(uint32_t on)
{
    uint32_t n;
    if (pedal && !on) for (n = 0; n < 128u; n++) if (pend_off[n >> 3] >> (n & 7u) & 1u) lk_off(LK_MELODY, LK_ANY, n);
    for (n = 0; n < 16u && !on; n++) pend_off[n] = 0;
    pedal = on;
}
static void played(uint32_t note, uint32_t vel) { if (!vel || !arp_mute) sound(note, vel); }        /* by the host's arpeggio and steps */

/* ---- scenes */
static const int8_t WHITE[27] = {0, -1, 1, -1, 2, -1, 3, 4, -1, 5, -1, 6, 7, -1, 8, -1, 9, -1, 10, 11, -1, 12, -1, 13, 14, -1, 15};
static void store(uint32_t n)
{
    scene_t *s = &bank.s[n];
    uint32_t i, st = lk_stat.loop;
    char t[20];
    num(put(s->name, "SCENE "), (int32_t)n + 1);
    s->set = lk;
    s->n = (uint8_t)nlatch;
    for (i = 0; i < NLATCH; i++) s->latch[i] = latch[i];
    s->loop = lk_loop;
    if (st == LK_EMPTY || st == LK_ARMED || st == LK_REC) { s->loop.n = s->loop.layers = 0; s->loop.len = 0; }
    scene = n;
    bank.magic = MAGIC;
    lk_cmd(LKC_HUSH, 1);                        /* (writing the flash stops the sound for a tenth of a second: it goes down and comes back) */
    save_t = H->ms() | 1u;
    num(put(t, "SAVING "), (int32_t)n + 1);
    say(t);
    touched();
}
static void recall(uint32_t n)
{
    const scene_t *s = &bank.s[n];
    uint32_t i, j, tune = lk.g[G_TUNE], chan = lk.g[G_CHAN];
    lk_cmd(LKC_CLEAR, 0);                       /* (or it would take what follows) */
    for (i = 0; i < nlatch;) {                  /* what both have stays as it is */
        for (j = 0; j < s->n; j++) if (s->latch[j].note == latch[i].note && s->latch[j].inst == latch[i].inst) break;
        if (j == s->n) drop(i); else i++;
    }
    lk_cmd(LKC_SLOW, 400);                      /* the knobs glide there, in two seconds */
    lk = s->set;
    lk.g[G_TUNE] = (uint8_t)tune; lk.g[G_CHAN] = (uint8_t)chan;      /* (the unit's, not the scene's) */
    for (i = 0; i < s->n; i++) if (find(s->latch[i].note, s->latch[i].inst, 0) == NOBODY) add(s->latch[i].note, s->latch[i].inst, s->latch[i].key, 100);
    lk_loop_in = s->loop;
    lk_cmd(LKC_LOAD, 1);
    scene = n;
    say(s->name);
    touched();
    dirty = D_ALL;
}
typedef struct { char name[10]; uint8_t inst[2], oct[2], n, l[6][2]; uint8_t set[14][3]; } factory_t;  /* set: part 0/1 (or 2: everything), K_ and which, value */
static const factory_t FACT[NSCENE] = {
    {"CATHEDRAL", {LK_CHOIR, LK_PIANO}, {2, 4}, 5, {{38, LK_CHOIR}, {45, LK_CHOIR}, {53, LK_CHOIR}, {57, LK_CHOIR}, {64, LK_CHOIR}},
     {{0, K_I + CH_SWELL, 14}, {0, K_I + CH_GHOST, 10}, {1, K_Q + Q_SPACE, 20}, {1, K_Q + Q_RELEASE, 22}, {2, K_G + G_SPACE, 11}}},
    {"TAPES", {LK_TAPE, LK_TAPE}, {2, 4}, 5, {{36, LK_TAPE}, {43, LK_TAPE}, {51, LK_TAPE}, {58, LK_TAPE}, {62, LK_TAPE}},
     {{0, K_I + TP_BLEND, 32}, {0, K_I + TP_WOW, 14}, {0, K_I + TP_SPREAD, 20}, {0, K_Q + Q_LFO, 12}, {1, K_I + TP_BLEND, 0}, {1, K_I + TP_WOW, 14}, {1, K_Q + Q_RELEASE, 18},
      {1, K_Q + Q_ECHO, 18}, {1, K_Q + Q_SPACE, 18}, {2, K_G + G_SPACE, 9}, {2, K_G + G_TIME, 25}, {2, K_G + G_FEEDBACK, 17}}},
    {"GRAND", {LK_PIANO, LK_CHOIR}, {3, 4}, 6, {{41, LK_PIANO}, {48, LK_PIANO}, {57, LK_PIANO}, {64, LK_PIANO}, {67, LK_PIANO}, {72, LK_PIANO}},
     {{0, K_Q + Q_ATTACK, 0}, {0, K_Q + Q_LEVEL, 16}, {0, K_I + PN_BRIGHT, 15}, {0, K_Q + Q_PAN, 24}, {0, K_Q + Q_ECHO, 14}, {1, K_Q + Q_ATTACK, 16},
      {1, K_Q + Q_RELEASE, 21}, {1, K_I + CH_VOWEL, 9}, {2, K_G + G_SPACE, 11}, {2, K_G + G_TIME, 29}}},
    {"VESPERS", {LK_ORGAN, LK_TAPE}, {2, 4}, 4, {{43, LK_ORGAN}, {50, LK_ORGAN}, {57, LK_ORGAN}, {59, LK_ORGAN}},
     {{0, K_I + OR_SUB, 14}, {0, K_I + OR_BARS, 6}, {0, K_I + OR_VIB, 16}, {0, K_Q + Q_LFO, 14}, {0, K_Q + Q_ATTACK, 20}, {1, K_I + TP_BLEND, 20}, {1, K_Q + Q_ATTACK, 14},
      {1, K_Q + Q_RELEASE, 20}, {2, K_G + G_SPACE, 12}}},
    {"VOYAGE", {LK_MOOG, LK_MOOG}, {2, 4}, 4, {{40, LK_MOOG}, {47, LK_MOOG}, {55, LK_MOOG}, {62, LK_MOOG}},
     {{0, K_I + MG_CUTOFF, 12}, {0, K_I + MG_RESO, 12}, {0, K_I + MG_DETUNE, 20}, {0, K_Q + Q_LFO, 18}, {0, K_Q + Q_PAN, 24}, {1, K_Q + Q_MONO, 1}, {1, K_Q + Q_GLIDE, 15},
      {1, K_Q + Q_LFO, 11}, {1, K_Q + Q_ECHO, 20}, {1, K_I + MG_CUTOFF, 17}, {1, K_I + MG_RESO, 14}, {1, K_Q + Q_RELEASE, 15}, {2, K_G + G_TIME, 24}, {2, K_G + G_FEEDBACK, 19}}},
    {"MONKS", {LK_CHOIR, LK_TAPE}, {1, 4}, 3, {{33, LK_CHOIR}, {40, LK_CHOIR}, {45, LK_CHOIR}},
     {{0, K_I + CH_VOWEL, 5}, {0, K_I + CH_HARMONY, 18}, {0, K_I + CH_SWELL, 18}, {0, K_I + CH_THROAT, 6}, {1, K_I + TP_HALF, 1}, {1, K_I + TP_BLEND, 0}, {1, K_I + TP_AGE, 14},
      {1, K_Q + Q_RELEASE, 21}, {1, K_Q + Q_SPACE, 22}, {2, K_G + G_SPACE, 14}}},
    {"ALL FIVE", {LK_TAPE, LK_MOOG}, {2, 4}, 6, {{36, LK_MOOG}, {43, LK_ORGAN}, {55, LK_CHOIR}, {59, LK_CHOIR}, {64, LK_TAPE}, {71, LK_PIANO}},
     {{0, K_Q + Q_LFO, 16}, {1, K_Q + Q_MONO, 1}, {1, K_Q + Q_GLIDE, 14}, {1, K_Q + Q_LFO, 10}, {1, K_Q + Q_ECHO, 18}, {1, K_Q + Q_SPACE, 18}, {1, K_Q + Q_RELEASE, 17}, {2, K_G + G_SPACE, 10}}},
    {"BLANK", {LK_CHOIR, LK_PIANO}, {2, 3}, 0, {{0, 0}}, {{0, 0, 0}}}};
static void factory(scene_t *s, uint32_t n)
{
    const factory_t *f = &FACT[n];
    uint32_t i, p;
    uint8_t *z = (uint8_t *)s;
    for (i = 0; i < sizeof *s; i++) z[i] = 0;
    put(s->name, f->name);
    lk_defaults(&s->set);
    for (p = 0; p < LK_NPART; p++) { s->set.part[p].q[Q_INST] = f->inst[p]; s->set.part[p].q[Q_OCT] = f->oct[p]; }
    if (n == 6u) { s->set.part[0].i[LK_ORGAN][OR_BARS] = 5; s->set.part[0].i[LK_MOOG][MG_CUTOFF] = 11; }
    for (i = 0; i < 14u && f->set[i][1]; i++) {
        uint32_t k = f->set[i][1], v = f->set[i][2];
        p = f->set[i][0];
        if (k >= K_G) s->set.g[k & 31u] = (uint8_t)v;
        else if (k >= K_I) s->set.part[p].i[f->inst[p]][k & 31u] = (uint8_t)v;
        else s->set.part[p].q[k & 31u] = (uint8_t)v;
    }
    s->n = f->n;
    for (i = 0; i < f->n; i++) { s->latch[i].note = s->latch[i].key = f->l[i][0]; s->latch[i].inst = f->l[i][1]; }
}

/* ---- the keys */
static uint32_t is_drone(uint32_t k) { return lk.g[G_MODE] ? k < lk.g[G_SPLIT] : part == LK_DRONE; }
static uint32_t note_of(uint32_t k, uint32_t p) { return (uint32_t)(53 + 12 * ((int32_t)lk.part[p].q[Q_OCT] - 3) + (int32_t)k); }
static void key(uint32_t k, uint32_t down, uint32_t vel)
{
    uint32_t n, d, raw;
    if (k > 26u) return;
    if (!down) {
        arp_keys &= ~(1u << k);
        if (!key_note[k]) return;
        n = key_note[k] - 1u;
        key_note[k] = 0;
        if (pedal) pend_off[n >> 3] |= (uint8_t)(1u << (n & 7u)); else lk_off(LK_MELODY, key_inst[k], n);
        return;
    }
    if (!vel) vel = 100;                        /* a key whose force is not sensed */
    if (picking || hold_id == HB_BTN_SAVE) {
        int32_t w = WHITE[k];
        if (w < 0 || w >= (int32_t)NSCENE) return;
        if (hold_id == HB_BTN_SAVE) { stored = 1; if (!save_t) store((uint32_t)w); } else want = (uint32_t)w + 1u;
        picking = 0;
        dirty = D_ALL;
        return;
    }
    d = is_drone(k);
    raw = note_of(k, d ? LK_DRONE : LK_MELODY);
    /* Leave the host arpeggio on the held melody keys in split mode. */
    if (d && lk.g[G_MODE] && arp_keys) {
        n = (uint32_t)((int32_t)raw + shift);
        if (n <= 127u) toggle(n, raw, vel);
        return;
    }
    n = hb_key_note(H, raw, k, vel);            /* TRANSPOSE, the scale lock and the arpeggio are the host's */
    if (n <= 127u) shift = (int32_t)n - (int32_t)raw;
    if (d) {
        if (n > 127u) { arp_mute = 1; n = (uint32_t)((int32_t)raw + shift); }
        if (n <= 127u) toggle(n, raw, vel);
        return;
    }
    arp_mute = 0;
    if (n > 127u) { arp_keys |= 1u << k; return; }
    key_inst[k] = lk.part[LK_MELODY].q[Q_INST];
    key_note[k] = (uint8_t)(n + 1u);
    pend_off[n >> 3] &= (uint8_t)~(1u << (n & 7u));
    lk_on(LK_MELODY, key_inst[k], n, vel);
}

/* ---- the buttons */
static void to_part(uint32_t p) { part = p; picking = 0; dirty = D_ALL; dirty_t = H->ms() | 1u; }
static void held(uint32_t id)
{
    if (id == HB_BTN_ARP) { drop_all(); say("ALL OFF"); }
    else if (id == HB_BTN_SEL) { lk_cmd(LKC_CLEAR, 0); say("LOOP CLEARED"); dirty |= D_LOOP; }
    else if (id == HB_BTN_FX) { froze = !froze; lk_cmd(LKC_FREEZE, froze); say(froze ? "FROZEN" : "UNFROZEN"); dirty |= D_HEAD; }
}
static void octave(int32_t d)                   /* the keys' octave: split, they are both parts', which move together and keep their distance */
{
    char t[20];
    uint32_t p;
    int32_t o = lk.part[part].q[Q_OCT] + d, u = lk.part[part ^ 1u].q[Q_OCT] + d;
    if (o < 0 || o > 6 || (lk.g[G_MODE] && (u < 0 || u > 6))) { say("NO FURTHER"); return; }
    for (p = 0; p < LK_NPART; p++) if (p == part || lk.g[G_MODE]) lk.part[p].q[Q_OCT] = (uint8_t)(lk.part[p].q[Q_OCT] + d);
    num(put(t, o > 3 ? "OCTAVE +" : "OCTAVE "), o - 3);
    say(t);
    touched();
}
static void button(uint32_t id, uint32_t down)
{
    uint32_t st = lk_stat.loop, i;
    if (!down) {                                /* let go in time: what a tap does */
        if (id != hold_id) return;
        hold_id = NOBODY;
        switch (id) {
        case HB_BTN_ARP: to_part(part ^ 1u); break;
        case HB_BTN_SEL: if (lk_loop.n || st == LK_REC) { lk_cmd(LKC_UNDO, 0); say("UNDONE"); } break;
        case HB_BTN_FX: page = PG_FX; break;
        case HB_BTN_SAVE: picking = !stored && !picking && H->ms() - hold_t < 600u; break;    /* (held, and no key: it was not meant) */
        case HB_BTN_HOME: page = PG_HOME; picking = 0; break;
        default: break;
        }
        dirty = D_ALL;
        return;
    }
    hold_id = NOBODY;
    switch (id) {
    case HB_BTN_ENV: page = PG_ENV; break;
    case HB_BTN_LFO: page = PG_LFO; break;
    case HB_BTN_EDIT: page = PG_EDIT; break;
    case HB_BTN_GLO: page = PG_GLO; break;
    case HB_BTN_SEQ: lk.g[G_MODE] ^= 1u; say(lk.g[G_MODE] ? "SPLIT" : "WHOLE KEYBOARD"); touched(); break;
    case HB_BTN_OCT_DOWN: octave(-1); break;
    case HB_BTN_OCT_UP: octave(1); break;
    case HB_BTN_REC:
        i = part == LK_DRONE && nlatch && (st == LK_EMPTY || st == LK_ARMED);   /* a bed that sounds is its beginning */
        lk_cmd(LKC_REC, i);
        say(i ? "RECORDING" : st == LK_EMPTY ? "PLAY TO START" : st == LK_ARMED ? "NO LOOP" : st == LK_DUB ? "LOOP PLAYS" : st == LK_REC ? "LOOP SET, ADD" : "ADD A LAYER");
        break;
    case HB_BTN_PLAY: lk_cmd(LKC_PLAY, 0); if (st == LK_EMPTY) say("NO LOOP YET: REC"); break;
    case HB_BTN_ARP: case HB_BTN_SEL: case HB_BTN_FX: case HB_BTN_SAVE: case HB_BTN_HOME: hold_id = id; hold_t = H->ms(); stored = 0; break;
    default: break;
    }
    dirty = D_ALL;
}
static void enc(uint32_t id, int32_t c)
{
    char t[20];
    if (!c) return;
    if (id >= HB_ENC_KNOB1 && id <= HB_ENC_KNOB4) { turn(id - HB_ENC_KNOB1, c); return; }
    if (id == HB_ENC_SELECT) {
        nudge(&lk.g[G_SPACE], lk_ghi(G_SPACE), c);
        if (lk.g[G_SPACE]) secs(put(t, "TAIL "), (float)TAIL[lk.g[G_SPACE]] * 0.1f); else put(t, "DRY");
        say(t);
    } else if (id == HB_ENC_ALGORITHM) {
        nudge(&lk.part[part].q[Q_LEVEL], 32, c);
        put(num(put(put(t, PART[part]), " "), lk.part[part].q[Q_LEVEL] * 100 / 32), "%");
        say(t);
    } else if (id == HB_ENC_PRESETS) {
        uint8_t *p = &lk.part[part].q[Q_INST];
        *p = (uint8_t)((*p + (c > 0 ? 1u : LK_NINST - 1u)) % LK_NINST);
        dirty = D_ALL;
    }
    touched();
}
static void ui(uint32_t ev, int32_t arg)
{
    uint32_t id = HB_EV_ID(ev);
    switch (HB_EV_KIND(ev)) {
    case HB_EV_BTN_DOWN: button(id, 1); break;
    case HB_EV_BTN_UP: button(id, 0); break;
    case HB_EV_ENC: enc(id, arg); break;
    case HB_EV_KEY_DOWN: key(id, 1, arg > 0 ? (uint32_t)arg : 0u); break;
    case HB_EV_KEY_UP: key(id, 0, 0); break;
    default: break;
    }
}

/* ---- MIDI: one channel latches (2, unless GLO says another), all the others play the melody */
static void note(uint32_t ch, uint32_t n, uint32_t vel)
{
    if (n > 127u) return;
    if (ch == lk.g[G_CHAN]) { if (vel) toggle(n, n, vel); }
    else sound(n, vel);
}
static void cc(uint32_t ch, uint32_t k, uint32_t v)
{
    uint32_t p = ch != lk.g[G_CHAN], in = lk.part[p].q[Q_INST], hi;
    lk_part_t *s = &lk.part[p];
    if (k == 1u) lk_wheel[p] = (float)v * (1.0f / 127.0f);
    else if (k == 7u) s->q[Q_LEVEL] = (uint8_t)((v * 32u + 63u) / 127u);
    else if (k == 64u) { if (p) pedal_to(v >= 64u); }
    else if (k == 91u) s->q[Q_SPACE] = (uint8_t)((v * 32u + 63u) / 127u);
    else if (k == 94u) s->q[Q_ECHO] = (uint8_t)((v * 32u + 63u) / 127u);
    else if (k >= 20u && k < 28u) { hi = lk_hi(in, k - 20u); s->i[in][k - 20u] = (uint8_t)((v * hi + 63u) / 127u); }
    else if (k == 120u || k == 123u) {          /* all sound off, all notes off */
        if (p) pedal_to(0); else drop_all();
        lk_cmd(LKC_OFF, p | (k == 120u ? 2u : 0u));
        return;
    }
    else return;
    if (k != 1u && k != 64u) touched();
}
static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t k = st & 0xF0u, ch = st & 15u;
    if (k == 0x90u) note(ch, d1, d2);
    else if (k == 0x80u) note(ch, d1, 0);
    else if (k == 0xB0u) cc(ch, d1, d2);
    else if (k == 0xE0u) lk_bend[ch != lk.g[G_CHAN]] = (float)((int32_t)(d1 | d2 << 7) - 8192) * (2.0f / 8192.0f);
}

/* ---- the lights: 0 off, 2 dim, 1 lit */
static uint8_t lit[48];                         /* what each shows, + 1 */
static void led(uint32_t id, uint32_t v)
{
    if (id < sizeof lit && lit[id] != v + 1u) { lit[id] = (uint8_t)(v + 1u); H->led(id, v); }
}
static void lights(void)
{
    uint32_t k, i, now = H->ms(), blink = now >> 8 & 1u, st = lk_stat.loop, in = lk.part[LK_DRONE].q[Q_INST];
    uint8_t loop[LK_NPART][16] = {{0}};
    lk_view_t v;
    for (i = 0; i < LK_VOICES; i++) if (lk_view(i, &v) && v.loop && v.gate) loop[v.part & 1u][v.note >> 3 & 15u] |= (uint8_t)(1u << (v.note & 7u));
    for (k = 0; k < 27u; k++) {
        uint32_t on = 0, n;
        if (picking || hold_id == HB_BTN_SAVE) {
            int32_t w = WHITE[k];
            on = w < 0 || w >= (int32_t)NSCENE ? 0u : (uint32_t)w == scene ? (hold_id == HB_BTN_SAVE ? blink : 1u) : 2u;
        } else if (is_drone(k)) {               /* lit: latched with the instrument at hand; dim: with another, or the loop plays it */
            n = note_of(k, LK_DRONE);
            for (i = 0; i < nlatch; i++) if (latch[i].key == n && on != 1u) on = latch[i].inst == in ? 1u : 2u;
            n = (uint32_t)((int32_t)n + shift) & 127u;
            if (!on && loop[LK_DRONE][n >> 3] >> (n & 7u) & 1u) on = 2;
        } else {                                /* lit: held; dim: the loop plays it */
            n = (uint32_t)((int32_t)note_of(k, LK_MELODY) + shift) & 127u;
            on = key_note[k] ? 1u : loop[LK_MELODY][n >> 3] >> (n & 7u) & 1u ? 2u : 0u;
        }
        led(HB_LED_KEY(k), on);
    }
    led(HB_BTN_HOME, page == PG_HOME ? 1u : 2u);
    led(HB_BTN_EDIT, page == PG_EDIT ? 1u : 2u);
    led(HB_BTN_ENV, page == PG_ENV ? 1u : 2u);
    led(HB_BTN_LFO, page == PG_LFO ? 1u : 2u);
    led(HB_BTN_FX, froze ? blink : page == PG_FX ? 1u : 2u);
    led(HB_BTN_GLO, page == PG_GLO ? 1u : 2u);
    led(HB_BTN_SAVE, picking ? 1u : 2u);
    led(HB_BTN_ARP, part == LK_MELODY ? 1u : 2u);
    led(HB_BTN_SEQ, lk.g[G_MODE] ? 1u : 2u);
    led(HB_BTN_REC, st == LK_ARMED ? blink : st == LK_REC || st == LK_DUB ? 1u : 2u);
    led(HB_BTN_PLAY, st == LK_PLAY || st == LK_DUB ? 1u : st == LK_STOP ? 2u : 0u);
    led(HB_BTN_SEL, lk_loop.n ? 2u : 0u);
    led(HB_BTN_OCT_DOWN, lk.part[part].q[Q_OCT] < 3u ? 1u : 2u);
    led(HB_BTN_OCT_UP, lk.part[part].q[Q_OCT] > 3u ? 1u : 2u);
}

/* ---- the screen: 0 the head, 24 the bed, 120 the loop, 150 the knobs */
#define C_BG HB_RGB(8, 8, 14)
#define C_CELL HB_RGB(28, 28, 40)
#define C_LINE HB_RGB(52, 52, 72)
#define C_TEXT HB_RGB(236, 236, 240)
#define C_SOFT HB_RGB(140, 140, 160)
#define C_DIM HB_RGB(100, 100, 120)
#define C_HOT HB_RGB(255, 236, 120)
static const uint8_t RGB[LK_NINST][3] = {{255, 176, 64}, {196, 220, 255}, {255, 96, 72}, {112, 232, 136}, {184, 136, 255}};
static uint16_t shade(uint32_t in, uint32_t q)  /* an instrument's colour, q of 16 */
{
    return HB_RGB(8u + (RGB[in][0] - 8u) * q / 16u, 8u + (RGB[in][1] - 8u) * q / 16u, 14u + (RGB[in][2] - 14u) * q / 16u);
}
static void right(int32_t x, int32_t y, const char *t, uint16_t c) { H->cv_text(x - H->text_w(0, t), y, 0, t, c); }
static void draw_head(void)
{
    uint32_t p;
    int32_t x = 2, w;
    char t[20];
    H->cv_begin(240, 24, C_BG);
    for (p = 0; p < LK_NPART; p++) {
        uint16_t c = shade(lk.part[p].q[Q_INST], 16);
        w = H->text_w(0, PART[p]) + 12;
        H->cv_rect(x, 2, w, 19, p == part ? c : C_CELL);
        H->cv_text(x + 6, 3, 0, PART[p], p == part ? C_BG : c);
        x += w + 3;
    }
    if (lk.g[G_MODE]) { note_name(t, note_of(lk.g[G_SPLIT], LK_MELODY)); H->cv_text(x + 4, 3, 0, "SPLIT", C_SOFT); }
    if (picking || hold_id == HB_BTN_SAVE) right(238, 3, picking ? "LOAD?" : "SAVE?", C_HOT);
    else if (froze) right(238, 3, "FROZEN", C_HOT);
    else if (!lk.g[G_MODE]) right(238, 3, bank.s[scene].name, C_SOFT);
    else { num(t, (int32_t)scene + 1); right(238, 3, t, C_SOFT); }
    H->cv_blit(0, 0);
}
static int32_t at(uint32_t n) { int32_t x = ((int32_t)n - 21) * 240 / 91; return x < 3 ? 3 : x > 236 ? 236 : x; }
static void draw_bed(void)                      /* every voice a light where its note is, and the notes that are latched */
{
    uint32_t i, j, n, in = inst();
    int32_t x = 4, w;
    latch_t bed[16];
    lk_view_t v;
    char t[12];
    H->cv_begin(240, 96, C_BG);
    if (picking || hold_id == HB_BTN_SAVE) {    /* the scenes, as the white keys have them */
        for (i = 0; i < NSCENE; i++) {
            x = 4 + (int32_t)(i >> 2) * 120; w = (int32_t)(i & 3u) * 23 + 3;
            H->cv_rect(x - 2, w, 16, 19, i == scene ? C_HOT : C_CELL);
            num(t, (int32_t)i + 1);
            H->cv_text(x + 2, w + 1, 0, t, i == scene ? C_BG : C_TEXT);
            H->cv_text(x + 20, w + 1, 0, bank.s[i].name, i == scene ? C_HOT : C_TEXT);
        }
        H->cv_blit(0, 24);
        return;
    }
    for (i = 24; i <= 108u; i += 12u) H->cv_rect(at(i), 72, 1, 4, C_LINE);
    H->cv_rect(0, 76, 240, 1, C_LINE);
    for (i = 0; i < LK_VOICES; i++) {
        int32_t h, c;
        if (!lk_view(i, &v)) continue;
        c = at(v.note);
        h = (int32_t)(v.amp * 44.0f) + 1;
        H->cv_rect(c - 3, 75 - h / 2, 7, h / 2, shade(v.inst, 4));
        H->cv_rect(c - 2, 75 - h * 3 / 4, 5, h * 3 / 4, shade(v.inst, 8));
        H->cv_rect(c - 1, 75 - h, 3, h, shade(v.inst, v.loop ? 11u : 16u));
    }
    for (i = 0; i < nlatch; i++) H->cv_rect(at(latch[i].note) - 2, 74, 5, 4, shade(latch[i].inst, 16));
    H->cv_text(4, -2, 1, INST[in], shade(in, 16));
    if (lk.part[part].q[Q_OCT] != 3u) {
        int32_t o = (int32_t)lk.part[part].q[Q_OCT] - 3;
        num(put(t, o > 0 ? "+" : ""), o);
        right(236, 4, t, C_SOFT);
    }
    for (n = 0; n < nlatch; n++) bed[n] = latch[n];     /* what is latched, and (key 1) what the loop holds just now */
    for (i = 0; i < nlatch; i++) bed[i].key = 0;
    for (i = 0; i < LK_VOICES && n < 16u; i++) if (lk_view(i, &v) && !v.part && v.loop && v.gate) { bed[n].note = v.note; bed[n].inst = v.inst; bed[n++].key = 1; }
    for (i = 0; i < n; i++) {              /* low to high */
        uint32_t lo = NOBODY;
        for (j = 0; j < n; j++) {
            uint32_t k, r = 0;
            for (k = 0; k < n; k++) r += bed[k].note < bed[j].note || (bed[k].note == bed[j].note && k < j);
            if (r == i) lo = j;
        }
        if (lo == NOBODY) continue;
        note_name(t, bed[lo].note);
        w = H->text_w(0, t);
        if (x + w > 238) break;
        H->cv_text(x, 79, 0, t, shade(bed[lo].inst, bed[lo].key ? 10u : 16u));
        x += w + 6;
    }
    if (!n) H->cv_text(4, 79, 0, part == LK_DRONE || lk.g[G_MODE] ? "PRESS KEYS: THEY STAY" : "NOTHING LATCHED", part == LK_DRONE ? C_SOFT : C_DIM);
    H->cv_blit(0, 24);
}
static void draw_loop(void)
{
    static const char ST[6][10] = {"NO LOOP", "WAITING", "REC", "PLAY", "ADD", "STOP"};
    uint32_t i, j, st = lk_stat.loop, len = st == LK_REC ? (lk_stat.pos < 1723u ? 1723u : lk_stat.pos) : lk_loop.len, n = lk_loop.n;
    char t[24];
    H->cv_begin(240, 28, C_BG);
    H->cv_text(4, 0, 0, ST[st], st == LK_REC || st == LK_DUB || st == LK_ARMED ? C_HOT : st == LK_EMPTY ? C_DIM : C_TEXT);
    if (n && st != LK_EMPTY) {
        uint32_t l = lk_loop.layers;
        if (l > 1u && lk_loop.top[l - 1u] == n) l--;
        put(num(t, (int32_t)l), l == 1u ? " LAYER" : " LAYERS");
        if (n >= LK_NLOOP) put(t, "FULL");
        right(150, 0, t, n >= LK_NLOOP ? C_HOT : C_SOFT);
    }
    if (len && st != LK_EMPTY) { secs(t, (float)(st == LK_REC ? lk_stat.pos : len) * (256.0f / 44100.0f)); right(236, 0, t, C_SOFT); }
    H->cv_rect(2, 17, 236, 9, C_CELL);
    if (len && st != LK_ARMED) {
        for (i = 0; i < n && i < LK_NLOOP; i++) {
            const lk_note_t *o = &lk_loop.note[i];
            uint32_t a = o->at * 236u / len, b = (uint32_t)o->len * 236u / len;
            for (j = 0; j + 1u < lk_loop.layers && lk_loop.top[j + 1u] <= i; j++) {}
            if (a > 234u) a = 234;
            if (a + b > 236u) b = 236u - a;
            H->cv_rect(2 + (int32_t)a, 18 + (int32_t)((127u - (o->note & 127u)) % (o->note & LK_BED ? 6u : 7u)), (int32_t)(b < 2u ? 2u : b), o->note & LK_BED ? 2 : 1, shade(o->what >> 5 < LK_NINST ? o->what >> 5 : 0u, j & 1u ? 11u : 16u));
        }
        j = lk_stat.pos * 236u / len;
        H->cv_rect(2 + (int32_t)(j > 234u ? 234u : j), 16, 2, 11, C_TEXT);
    }
    H->cv_blit(0, 120);
}
static void draw_knobs(void)
{
    static const char NAME[6][8] = {"SOUND", "SOUND 2", "SHAPE", "MOTION", "SPACE", "GLOBAL"};
    const knobs_t *pg = shown();
    uint32_t k, hi;
    char t[24], *p;
    uint16_t c = page == PG_GLO ? C_TEXT : shade(inst(), 16);
    H->cv_begin(240, 90, C_BG);
    H->cv_rect(0, 0, 240, 1, C_LINE);
    H->cv_text(4, 5, 0, NAME[page], c);
    t[0] = 0;
    if (msg_t) put(t, msg);
    else if (page == PG_GLO) {                  /* what the FM-1's two cores do with a block: 5.8 ms is all of it */
        p = num(put(t, "CPU "), (int32_t)(lk_stat.t_all * 100u / 139320u));
        if (lk_stat.one_core) put(p, "% 1 CORE");
        else put(num(put(p, " + "), (int32_t)(lk_stat.t_drone * 100u / 139320u)), "%");
    } else put(put(t, PART[part]), "");
    right(236, 5, t, msg_t ? C_HOT : C_SOFT);
    for (k = 0; k < 4u; k++) {
        int32_t x = (int32_t)k * 60 + 3, w, m;
        uint32_t id = pg->k[k];
        if (id == K_NONE) continue;
        H->cv_text(x, 28, 0, pg->label[k], C_SOFT);
        value(t, id);
        H->cv_text(x, 47, 0, t, C_TEXT);
        w = *knob(id, &hi) * 54;
        w /= (int32_t)hi;
        H->cv_rect(x, 70, 54, 6, C_CELL);
        if (id == K_G + G_TUNE) { m = w < 27 ? w : 27; H->cv_rect(x + m, 70, w < 27 ? 28 - w : w - 26, 6, c); }
        else H->cv_rect(x, 70, w, 6, c);
    }
    H->cv_blit(0, 150);
}

static void keep(void)                          /* the settings as they stand, a while after the last change */
{
    live_rec.magic = MAGIC;
    live_rec.scene = (uint8_t)scene; live_rec.part = (uint8_t)part;
    live_rec.set = lk;
    H->save(&live_rec, sizeof live_rec);
    dirty_t = 0;
}
static void draw(uint32_t full)
{
    static uint32_t was_loop, was_pos, bed_t, was_sec, was_in = 99;
    uint32_t now = H->ms(), st = lk_stat.loop, i;
    if (full) {
        for (i = 0; i < sizeof lit; i++) lit[i] = 0;
        H->fill(0, 0, 240, 240, C_BG);
        dirty = D_ALL;
    }
    hb_key0(H, (int32_t)note_of(0, is_drone(0) ? LK_DRONE : LK_MELODY));
    if (hold_id != NOBODY && now - hold_t > 600u) {
        uint32_t id = hold_id;
        if (id == HB_BTN_ARP || id == HB_BTN_SEL || id == HB_BTN_FX) { hold_id = NOBODY; held(id); }
        else if (id == HB_BTN_HOME && now - hold_t > 1200u) hold_id = NOBODY;       /* on its way to the dock's list */
    }
    if (want && lk_idle() && !save_t) { i = want - 1u; want = 0; recall(i); }
    if (save_t && (int32_t)(now - save_t) > 60 && lk_idle()) {
        char t[20];
        save_t = 0;
        i = (uint32_t)H->bank_save(&bank, sizeof bank);         /* (what failed the host says itself) */
        lk_cmd(LKC_HUSH, 0);
        if (!i) { num(put(t, "SAVED "), (int32_t)scene + 1); say(t); }
    }
    if (msg_t && (int32_t)(now - msg_t) > 1400) { msg_t = 0; dirty |= D_KNOBS; }
    i = lk_stat.pos >> 3;
    if (was_loop != st || was_pos != i) { was_loop = st; was_pos = i; dirty |= D_LOOP; }
    if (page == PG_GLO && was_sec != now >> 9) { was_sec = now >> 9; dirty |= D_KNOBS; }
    i = lk.part[part].q[Q_INST] | part << 4;
    if (was_in != i) { was_in = i; if (HB_HOST_HAS(H, sound_name) && H->sound_name) H->sound_name(INST[i & 15u]); }
    if (now - bed_t > 70u) { bed_t = now; still_there(); dirty |= D_BED; }
    if (dirty_t && (int32_t)(now - dirty_t) > 1500) keep();     /* (signed: | 1 may be a ms ahead) */
    lights();
    /* one part a pass: the keys come first */
    if (dirty & D_KNOBS) { dirty &= ~(uint32_t)D_KNOBS; draw_knobs(); }
    else if (dirty & D_HEAD) { dirty &= ~(uint32_t)D_HEAD; draw_head(); }
    else if (dirty & D_BED) { dirty &= ~(uint32_t)D_BED; draw_bed(); }
    else if (dirty & D_LOOP) { dirty &= ~(uint32_t)D_LOOP; draw_loop(); }
}

/* ---- the module */
static int init(const hb_host_t *h)
{
    lk_core_t core = {0, 0, h->ticks};
    uint32_t i, j;
    H = h;
    if (HB_HOST_HAS(H, c1_wait)) { core.run = H->c1_run; core.wait = H->c1_wait; }
    if (H->bank_load(&bank, sizeof bank) || bank.magic != MAGIC)
        for (i = 0; i < NSCENE; i++) factory(&bank.s[i], i);
    for (i = 0; i < NSCENE; i++) {              /* within its bounds, whatever the flash says */
        scene_t *s = &bank.s[i];
        lk_clean(&s->set);
        s->name[9] = 0;
        for (j = 0; j < 9u; j++) if (s->name[j] && (s->name[j] < 32 || s->name[j] > 126)) s->name[j] = ' ';
        if (s->n > NLATCH) s->n = 0;
        for (j = 0; j < s->n; j++) if (s->latch[j].note > 127u || s->latch[j].key > 127u || s->latch[j].inst >= LK_NINST) s->n = 0;
    }
    if (H->load(&live_rec, sizeof live_rec) || live_rec.magic != MAGIC) { lk_defaults(&lk); scene = NSCENE - 1u; part = LK_DRONE; }
    else { lk = live_rec.set; lk_clean(&lk); scene = live_rec.scene % NSCENE; part = live_rec.part & 1u; }
    lk_engine_init(&core);
    hb_play_entry(H, played);
    H->log("latchkey: ready");
    return 0;
}
static void release(void)
{
    uint32_t i;
    if (dirty_t) keep();
    for (i = 0; i < 41u; i++) led(i, 0);
}
static void render(int32_t *out, uint32_t n) { lk_engine_render(out, n); }

HB_DESC = {HB_ABI, "LATCHKEY", init, release, note, cc, render, ui, draw, 0, 0, HB_F_SCREEN | HB_F_PANEL | HB_F_ASK, midi};
