/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID JAM: a 303 and a 606 to jam on, after the web jam box. This file is the panel: keys, knobs,
 * lights, the screen, and what is kept in flash. The sound is aj_engine.c's.
 *
 * WRITE (REC once, on the bass) takes notes as a TB-303 does: a key writes its note and goes on to the
 * next step; accent, slide, up and down belong to the note just played; rest and tie are steps too.
 * Otherwise, white keys: the 16 steps. Black keys: bass A B C D, drums A B C D, then three to hold: bass echo,
 * drum echo, no kick. The four knobs belong to the page (ENV: 303, FX: effects, LFO: mix, GLO: clock,
 * EDIT: the step). README.md has the whole map. */
#include "hb_module.h"
#include "aj_606.h"
#include "aj_engine.h"

static const hb_host_t *H;

/* ---- what the player sees and holds */
enum { PG_303, PG_303B, PG_FX, PG_ECHO, PG_MIX, PG_CLOCK, PG_STEP, PG_PATTERN, PG_COUNT };
enum { F_BASS, F_DRUMS };
enum { K_STEPS, K_WRITE, K_PLAY, K_REC };                /* what the keys do */
#define NJAM 16u
static uint32_t page, focus, lane, cursor, keys_do, jam_no;
static int32_t octave;
static uint32_t step_held, step_used, step_was; /* a step key down: 1 + step; a knob turned meanwhile */
static uint32_t wr_key, wr_at;                  /* WRITE: 1 + the key down, and the step last written */
static uint32_t play_t, save_t, play_down, save_down;
static uint8_t key_note[27];                    /* the note + 1 a key plays, 0x80 | lane a drum */
static uint8_t last_step;                       /* what a new note copies */
static char msg[20];
static uint32_t msg_t;

/* ---- kept in flash: the jam as it stands (settings), and 16 saved ones (the bank) */
#define MAGIC 0xA1u
typedef struct { uint8_t magic, jam_no, pad[2]; aj_jam_t jam; } live_t;
typedef struct { uint8_t magic, pad[3]; aj_jam_t jam[NJAM]; } bank_t;
_Static_assert(sizeof(live_t) <= 240, "the settings record");
_Static_assert(sizeof(bank_t) <= HB_BANK_MAX, "the bank");
static live_t live_rec;
static bank_t bank;
static uint32_t dirty_t, seen_changed;          /* 0: nothing to keep */

static uint32_t dirty;                          /* what to draw again: a bit a part */
enum { D_HEAD = 1, D_SLOTS = 2, D_ROLL = 4, D_DRUMS = 8, D_KNOBS = 16, D_ALL = 31 };

static void touched(uint32_t what) { dirty |= what; dirty_t = H->ms() | 1u; }
static void say(const char *s)
{
    uint32_t i;
    for (i = 0; s[i] && i < sizeof msg - 1u; i++) msg[i] = s[i];
    msg[i] = 0;
    msg_t = H->ms() | 1u;
    dirty |= D_KNOBS;
}
static uint32_t seed(void) { return H->rand() ^ H->ticks(); }
static uint32_t bar(void) { return aj.p[P_TRIPLET] ? 12u : 16u; }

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
static const char NOTE_NAME[12][3] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char LANE_NAME[7][3] = {"BD", "SD", "LT", "HT", "CH", "OH", "CY"};

/* ---- the pages */
#define NOKNOB 0xFFu
static const uint8_t KN[PG_COUNT][4] = {
    {P_CUTOFF, P_RESO, P_ENV, P_DECAY}, {P_ACCENT, P_DRIVE, P_WAVE, P_TUNE},
    {P_DFILT, P_DDRIVE, P_CRUSH, P_REVERB}, {P_BDELAY, P_DDELAY, P_FEEDBACK, P_DIV},
    {P_BASS, P_DRUMS, NOKNOB, NOKNOB}, {P_BPM, P_SWING, P_ROOT, P_TRIPLET},
    {NOKNOB, NOKNOB, NOKNOB, NOKNOB}, {NOKNOB, NOKNOB, NOKNOB, NOKNOB},
};
static const char *const TITLE[PG_COUNT] = {"303", "303 MORE", "DRUM FX", "ECHO", "MIX", "CLOCK", "STEP", "PATTERN"};
static const char LABEL[PG_COUNT][4][7] = {
    {"CUTOFF", "RESO", "ENV", "DECAY"}, {"ACCENT", "DRIVE", "WAVE", "TUNE"},
    {"FILTER", "DRIVE", "CRUSH", "REVERB"}, {"BASS", "DRUMS", "REPEAT", "TIME"},
    {"BASS", "DRUMS", "LANE", "LEVEL"}, {"TEMPO", "SWING", "ROOT", "FEEL"},
    {"NOTE", "OCTAVE", "ACCENT", "SLIDE"}, {"LENGTH", "ROTATE", "BUSY", "SHIFT"},
};
static uint32_t shown_page(void) { return step_held && focus == F_BASS ? PG_STEP : page; }

static uint8_t *cur_bass(void) { return aj.bass[aj.bsel]; }
static uint32_t cx_knob(void) { return focus == F_BASS ? P_BCX : P_DCX; }

static void set_knob(uint32_t k, int32_t clicks)
{
    int32_t v = aj.p[k], st = k == P_BPM || k == P_ROOT || k == P_TRIPLET || k == P_DIV ? 1 : 2;
    v += clicks * st;
    if (k == P_DFILT && ((aj.p[k] < 50 && v > 50) || (aj.p[k] > 50 && v < 50))) v = 50;    /* it catches at open */
    v = v < AJ_LO[k] ? AJ_LO[k] : v > AJ_HI[k] ? AJ_HI[k] : v;
    aj.p[k] = (uint8_t)v;
}
static uint32_t rot(uint32_t m, int32_t by, uint32_t n)
{
    uint32_t i, o = 0;
    for (i = 0; i < n; i++) if (m >> i & 1u) o |= 1u << ((i + (uint32_t)((int32_t)n + by)) % n);
    return o;
}
static void rotate(int32_t by)
{
    uint32_t i;
    by = by > 0 ? 1 : -1;
    if (focus == F_BASS) {
        uint32_t n = aj.len[aj.bsel];
        uint8_t t[16];
        for (i = 0; i < n; i++) t[(i + (uint32_t)((int32_t)n + by)) % n] = cur_bass()[i];
        for (i = 0; i < n; i++) cur_bass()[i] = t[i];
    } else {
        uint8_t *m = aj.drum[aj.dsel][lane];
        aj_mask_set(m, rot(aj_mask(m), by, bar()));
    }
}
static void value(char *t, uint32_t pg, uint32_t k);
static void turn(uint32_t knob, int32_t c)
{
    uint32_t pg = shown_page(), k = KN[pg][knob];
    int32_t dir = c > 0 ? 1 : -1, v;
    if (k != NOKNOB) {
        set_knob(k, c);
    } else if (pg == PG_MIX) {
        if (knob == 2u) lane = (uint32_t)((int32_t)lane + 7 + dir) % 7u;
        else set_knob(P_LV0 + lane, c);
    } else if (pg == PG_STEP) {
        uint8_t *s = &cur_bass()[cursor];
        uint32_t st = *s;
        step_used = 1;
        if (knob == 0u) {
            v = aj_is_note(st) ? aj_semi(st) + c : 0;
            v = v < -12 ? -12 : v > 24 ? 24 : v;
            st = (aj_is_note(st) ? st & (AJ_AC | AJ_SL) : 0u) | aj_step_of(v);
        } else if (aj_is_note(st)) {
            if (knob == 1u) {
                v = aj_semi(st) + 12 * dir;
                if (v >= -12 && v <= 24) st = (st & (AJ_AC | AJ_SL)) | aj_step_of(v);
            } else {
                uint32_t bit = knob == 2u ? AJ_AC : AJ_SL;
                st = c > 0 ? st | bit : st & ~bit;
            }
        }
        *s = last_step = (uint8_t)st;
    } else {                                    /* PATTERN */
        if (knob == 0u) {
            v = (int32_t)aj.len[aj.bsel] + dir;
            aj.len[aj.bsel] = (uint8_t)(v < 1 ? 1 : v > 16 ? 16 : v);
        } else if (knob == 1u) rotate(c);
        else if (knob == 2u) set_knob(cx_knob(), c);
        else {
            uint32_t i, ok = 1;
            for (i = 0; i < 16u; i++)
                if (aj_is_note(cur_bass()[i])) { v = aj_semi(cur_bass()[i]) + dir; if (v < -12 || v > 24) ok = 0; }
            for (i = 0; ok && i < 16u; i++)
                if (aj_is_note(cur_bass()[i]))
                    cur_bass()[i] = (uint8_t)((cur_bass()[i] & (AJ_AC | AJ_SL)) | aj_step_of(aj_semi(cur_bass()[i]) + dir));
        }
    }
    if (keys_do == K_WRITE) {                   /* the knobs are not on the screen there */
        char t[24];
        value(put(put(t, LABEL[pg][knob]), " "), pg, knob);
        say(t);
    }
    touched(D_ALL);
}

/* ---- the keys */
static const int8_t WHITE[27] = {0, -1, 1, -1, 2, -1, 3, 4, -1, 5, -1, 6, 7, -1, 8, -1, 9, -1, 10, 11, -1, 12, -1, 13, 14, -1, 15};
static const uint8_t BLACK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static void pick_slot(uint32_t f, uint32_t i)
{
    if (f == F_BASS) {
        if (aj_ctl.playing) aj_ctl.want_b = i == aj.bsel ? -1 : (int32_t)i;
        else aj.bsel = (uint8_t)i;
    } else {
        if (aj_ctl.playing) aj_ctl.want_d = i == aj.dsel ? -1 : (int32_t)i;
        else aj.dsel = (uint8_t)i;
    }
    touched(D_ALL);
}
static void step_key(uint32_t i, uint32_t down)
{
    if (page == PG_MIX && !step_held) {         /* here the first nine are mutes */
        if (!down) return;
        if (i < 7u) { aj.mute ^= (uint8_t)(1u << i); lane = i; }
        else if (i < 9u) aj.bus ^= (uint8_t)(1u << (i - 7u));
        touched(D_ALL);
        return;
    }
    if (focus == F_DRUMS) {
        uint8_t *m = aj.drum[aj.dsel][lane];
        if (down && i < bar()) { aj_mask_set(m, aj_mask(m) ^ 1u << i); touched(D_ALL); }
        return;
    }
    if (down) {
        cursor = i;
        step_was = aj_is_note(cur_bass()[i]);
        if (!step_was) cur_bass()[i] = aj_is_note(last_step) ? last_step & (uint8_t)~(AJ_SL | AJ_AC) : 0;
        else last_step = cur_bass()[i];
        step_held = 1u + i; step_used = 0;
    } else if (step_held == 1u + i) {
        step_held = 0;
        if (step_was && !step_used) cur_bass()[i] = AJ_REST;     /* a tap on a note clears it */
    }
    touched(D_ALL);
}
static void play_key(uint32_t k, uint32_t vel)
{
    if (vel) {
        if (focus == F_DRUMS) {
            if (WHITE[k] < 0) return;
            lane = (uint32_t)WHITE[k] % 7u;
            aj_live_drum(lane, vel);
            dirty |= D_ALL;
        } else {
            int32_t n = 41 + 12 * octave + (int32_t)k;
            aj_live_note((uint32_t)n, vel);
            key_note[k] = (uint8_t)(n + 1);
        }
    } else if (key_note[k]) {
        aj_live_note(key_note[k] - 1u, 0);
        key_note[k] = 0;
    }
}
/* ---- WRITE, the 303's way */
static void wr_next(void) { cursor = (cursor + 1u) % aj.len[aj.bsel]; }
static void write_key(uint32_t k, uint32_t vel)
{
    uint32_t n = 29u + k;                       /* F1 .. G3: the C in the middle is the 303's low C */
    if (vel) {
        if (wr_key) wr_next();                  /* the last key is still down: typing ahead */
        if (cursor >= aj.len[aj.bsel]) cursor = 0;
        wr_key = 1u + k; wr_at = cursor;
        cur_bass()[cursor] = (uint8_t)aj_step_of((int32_t)n - 36 - aj.p[P_ROOT]);
        aj_live_note(n, vel);
        key_note[k] = (uint8_t)(n + 1u);
    } else {
        if (key_note[k]) { aj_live_note(key_note[k] - 1u, 0); key_note[k] = 0; }
        if (wr_key == 1u + k) { wr_key = 0; wr_next(); }
    }
    touched(D_ALL);
}
static uint32_t write_button(uint32_t id)       /* 1: it was one of WRITE's */
{
    uint8_t *s = cur_bass();
    uint32_t len = aj.len[aj.bsel], prev;
    int32_t v;
    if (cursor >= len) cursor = 0;
    if (wr_at >= len) wr_at = 0;
    prev = (cursor + len - 1u) % len;
    switch (id) {
    case HB_BTN_ENV: if (aj_is_note(s[wr_at])) s[wr_at] ^= AJ_AC; break;
    case HB_BTN_LFO: if (aj_is_note(s[wr_at])) s[wr_at] ^= AJ_SL; break;
    case HB_BTN_OCT_DOWN: case HB_BTN_OCT_UP:
        if (!aj_is_note(s[wr_at])) break;
        v = aj_semi(s[wr_at]) + (id == HB_BTN_OCT_UP ? 12 : -12);
        if (v >= -12 && v <= 24) s[wr_at] = (uint8_t)((s[wr_at] & (AJ_AC | AJ_SL)) | aj_step_of(v));
        break;
    case HB_BTN_ARP: case HB_BTN_SEQ:
        if (wr_key) break;
        if (id == HB_BTN_SEQ && prev != cursor && aj_is_note(s[prev])) {
            s[cursor] = s[prev] & (uint8_t)~AJ_SL;      /* held on: the same note, slid into */
            s[prev] |= AJ_SL;
        } else {
            s[cursor] = AJ_REST;
        }
        wr_at = cursor;
        wr_next();
        break;
    default: return 0;
    }
    touched(D_ALL);
    return 1;
}
static void keys_off(void)
{
    uint32_t k;
    for (k = 0; k < 27u; k++) key_note[k] = 0;
    aj_live_off();
    aj_ctl.bthrow = aj_ctl.dthrow = aj_ctl.nokick = 0;
    step_held = 0; wr_key = 0;
}
static void key(uint32_t k, uint32_t down, uint32_t vel)
{
    uint32_t b;
    if (k > 26u) return;
    if (keys_do == K_WRITE) { write_key(k, down ? (vel ? vel : 90u) : 0u); return; }
    if (keys_do != K_STEPS) { play_key(k, down ? (vel ? vel : 90u) : 0u); return; }
    if (WHITE[k] >= 0) { step_key((uint32_t)WHITE[k], down); return; }
    for (b = 0; BLACK[b] != k; b++) {}
    if (b < 8u) { if (down) pick_slot(b < 4u ? F_BASS : F_DRUMS, b & 3u); }
    else if (b == 8u) aj_ctl.bthrow = down;
    else if (b == 9u) aj_ctl.dthrow = down;
    else aj_ctl.nokick = down;
    dirty |= D_SLOTS;
}

/* ---- the buttons */
static void go(uint32_t a, uint32_t b) { page = page == a ? b : a; dirty |= D_ALL; }
static void save_jam(void)
{
    char t[20];
    aj_jam_t was = bank.jam[jam_no];
    bank.jam[jam_no] = aj;
    bank.magic = MAGIC;
    if (H->bank_save(&bank, sizeof bank)) { bank.jam[jam_no] = was; return; }    /* (the host says so) */
    put(num(put(t, "SAVED "), (int32_t)jam_no + 1), "");
    say(t);
    dirty |= D_ALL;
}
static void ask_jam(uint32_t no, uint32_t what)
{
    aj_ctl.want_jam = 0;
    aj_next = bank.jam[no];
    if (what == 1u) jam_no = no;
    aj_ctl.want_jam = what;
    touched(D_ALL);
}
static void write_new(uint32_t vary)
{
    float cx = (float)aj.p[cx_knob()] * 0.01f;
    if (focus == F_BASS) {
        if (vary) aj_bass_vary(cur_bass(), aj.len[aj.bsel], seed(), cx);
        else { aj_bass_new(cur_bass(), seed(), cx); aj.len[aj.bsel] = 16; }
    } else {
        if (vary) aj_drum_vary(aj.drum[aj.dsel], seed(), cx);
        else aj_drum_new(aj.drum[aj.dsel], seed(), cx, bar());
    }
    say(vary ? "VARIED" : "NEW");
    touched(D_ALL);
}
static void button(uint32_t id, uint32_t down)
{
    uint32_t now = H->ms();
    if (id == HB_BTN_PLAY) {                    /* a tap starts and stops; held, it stops at the bar with a last hit */
        if (down) {
            play_t = now; play_down = 1;
            if (!aj_ctl.playing) { aj_ctl.start = 1; play_down = 0; }
        } else if (play_down) {
            play_down = 0;
            aj_ctl.stop = 1;
        }
        dirty |= D_HEAD;
        return;
    }
    if (id == HB_BTN_SAVE) {                    /* a tap saves; held, back to the saved patterns at the bar */
        if (down) { save_t = now; save_down = 1; }
        else if (save_down) { save_down = 0; save_jam(); }
        return;
    }
    if (!down) return;
    if (keys_do == K_WRITE && write_button(id)) return;
    switch (id) {
    case HB_BTN_ENV: go(PG_303, PG_303B); break;
    case HB_BTN_FX: go(PG_FX, PG_ECHO); break;
    case HB_BTN_LFO: page = PG_MIX; break;
    case HB_BTN_GLO: page = PG_CLOCK; break;
    case HB_BTN_EDIT: go(PG_STEP, PG_PATTERN); break;
    case HB_BTN_HOME: page = PG_303; keys_do = K_STEPS; keys_off(); break;
    case HB_BTN_SEL: keys_off(); focus ^= 1u; if (keys_do == K_WRITE) keys_do = K_STEPS; break;
    case HB_BTN_SEQ: write_new(0); break;
    case HB_BTN_ARP: write_new(1); break;
    case HB_BTN_REC:
        keys_off();
        keys_do = (keys_do + 1u) % 4u;
        if (keys_do == K_WRITE && focus == F_DRUMS) keys_do = K_PLAY;   /* (the 606 way is the step keys) */
        if (keys_do == K_WRITE) { cursor = wr_at = 0; if (page >= PG_MIX) page = PG_303; }
        say(keys_do == K_STEPS ? "KEYS: STEPS" : keys_do == K_WRITE ? "WRITE NOTES" : keys_do == K_PLAY ? "KEYS: PLAY" : "KEYS: RECORD");
        break;
    case HB_BTN_OCT_DOWN: case HB_BTN_OCT_UP: {
        int32_t d = id == HB_BTN_OCT_UP ? 1 : -1;
        if (keys_do != K_STEPS) { keys_off(); octave += d; octave = octave < -1 ? -1 : octave > 3 ? 3 : octave; }
        else { aj.p[P_ROOT] = (uint8_t)((aj.p[P_ROOT] + 12 + d) % 12); touched(0); }
        break;
    }
    default: break;
    }
    aj_ctl.rec = keys_do == K_REC;
    dirty |= D_ALL;
}
static void enc(uint32_t id, int32_t c)
{
    if (!c) return;
    if (id >= HB_ENC_KNOB1 && id <= HB_ENC_KNOB4) { turn(id - HB_ENC_KNOB1, c); return; }
    if (id == HB_ENC_SELECT) {
        char t[20];
        if (focus == F_DRUMS || page == PG_MIX) lane = (uint32_t)((int32_t)lane + 8 + (c > 0 ? 1 : -1)) % 8u;
        else {
            uint32_t len = aj.len[aj.bsel];
            cursor = (cursor % len + len + (c > 0 ? 1u : ~0u)) % len;
            wr_at = cursor;
        }
        if (page == PG_MIX && lane > 6u) lane = c > 0 ? 0 : 6;
        if (focus == F_BASS && page != PG_MIX && keys_do != K_WRITE) { num(put(t, "STEP "), (int32_t)cursor + 1); say(t); }
    } else if (id == HB_ENC_ALGORITHM) {
        char t[20];
        set_knob(P_BPM, c);
        num(put(t, "TEMPO "), aj.p[P_BPM]);
        say(t);
        touched(0);
    } else if (id == HB_ENC_PRESETS) {
        ask_jam((jam_no + NJAM + (c > 0 ? 1u : ~0u)) % NJAM, 1);
    }
    dirty |= D_ALL;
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

/* ---- MIDI: channel 10 is the drums, any other the bass */
static void note(uint32_t ch, uint32_t n, uint32_t vel)
{
    static const uint8_t GM[][2] = {{36, AJ_BD}, {35, AJ_BD}, {38, AJ_SD}, {40, AJ_SD}, {41, AJ_LT}, {43, AJ_LT}, {45, AJ_LT},
        {47, AJ_HT}, {48, AJ_HT}, {50, AJ_HT}, {42, AJ_CH}, {44, AJ_CH}, {46, AJ_OH}, {49, AJ_CY}, {51, AJ_CY}, {57, AJ_CY}};
    uint32_t i;
    if (ch != 9u) { aj_live_note(n, vel); return; }
    for (i = 0; i < sizeof GM / sizeof GM[0]; i++) if (GM[i][0] == n) aj_live_drum(GM[i][1], vel);
}
static void cc(uint32_t ch, uint32_t num_, uint32_t val)
{
    static const uint8_t MAP[][2] = {{74, P_CUTOFF}, {71, P_RESO}, {81, P_ENV}, {75, P_DECAY}, {16, P_ACCENT}, {17, P_DRIVE},
        {70, P_WAVE}, {7, P_BASS}, {80, P_DFILT}, {82, P_DDRIVE}, {83, P_CRUSH}, {91, P_REVERB}, {85, P_DRUMS},
        {94, P_BDELAY}, {95, P_DDELAY}, {93, P_FEEDBACK}};
    uint32_t i;
    (void)ch;
    if (num_ == 120u || num_ == 123u) { aj_live_off(); return; }
    for (i = 0; i < sizeof MAP / sizeof MAP[0]; i++)
        if (MAP[i][0] == num_) { aj.p[MAP[i][1]] = (uint8_t)((val * 100u + 63u) / 127u); touched(D_KNOBS); }
}
static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (st >= 0xF8u) { aj_engine_midi_rt(st); return; }
    if ((st & 0xF0u) == 0x90u) note(st & 15u, d1, d2);
    else if ((st & 0xF0u) == 0x80u) note(st & 15u, d1, 0);
    else if ((st & 0xF0u) == 0xB0u) cc(st & 15u, d1, d2);
}

/* ---- the lights */
static uint8_t lit[48];                         /* what each shows, + 1 */
static void led(uint32_t id, uint32_t v)
{
    if (id < sizeof lit && lit[id] != v + 1u) { lit[id] = (uint8_t)(v + 1u); H->led(id, v); }
}
static void lights(void)
{
    uint32_t k, b, blink = H->ms() >> 7 & 1u, pg = page;
    int32_t at = focus == F_BASS ? aj_ctl.bstep : aj_ctl.dstep;
    for (k = 0; k < 27u; k++) {
        uint32_t v = 0;
        if (keys_do == K_WRITE) {               /* the C's, and the note of the step last written */
            uint32_t st = cur_bass()[wr_at];
            v = (k + 5u) % 12u == 0u ? 2u : 0u;
            if (key_note[k] || (aj_is_note(st) && 36 + aj.p[P_ROOT] + aj_semi(st) == 29 + (int32_t)k)) v = 1;
        } else if (keys_do != K_STEPS) {
            v = focus == F_BASS ? (k + 5u + 12u - aj.p[P_ROOT]) % 12u == 0u ? 2u : 0u
                                : WHITE[k] >= 0 && WHITE[k] < 7 ? 2u : 0u;
            if (key_note[k]) v = 1;
        } else if (WHITE[k] >= 0) {
            uint32_t i = (uint32_t)WHITE[k];
            if (page == PG_MIX && !step_held)
                v = i < 7u ? (aj.mute >> i & 1u ? 0u : 1u) : i < 9u ? (aj.bus >> (i - 7u) & 1u ? 0u : 1u) : 0u;
            else {
                v = focus == F_BASS ? aj_is_note(cur_bass()[i]) && i < aj.len[aj.bsel] : aj_mask(aj.drum[aj.dsel][lane]) >> i & 1u;
                if ((int32_t)i == at) v = v ? 0u : 1u;      /* the playhead turns it over */
                else if (!v && !(i & 3u)) v = 2;
            }
        }
        if (keys_do == K_STEPS && WHITE[k] < 0) {
            for (b = 0; BLACK[b] != k; b++) {}
            if (b < 4u) v = b == aj.bsel ? 1u : (int32_t)b == aj_ctl.want_b ? blink : 2u;
            else if (b < 8u) v = b - 4u == aj.dsel ? 1u : (int32_t)(b - 4u) == aj_ctl.want_d ? blink : 2u;
            else v = (b == 8u ? aj_ctl.bthrow : b == 9u ? aj_ctl.dthrow : aj_ctl.nokick) ? 1u : 2u;
        }
        led(HB_LED_KEY(k), v);
    }
    led(HB_BTN_PLAY, aj_ctl.playing ? (aj_ctl.end ? blink : 1u) : 2u);
    led(HB_BTN_REC, keys_do == K_REC || keys_do == K_WRITE ? 1u : keys_do == K_PLAY ? 2u : 0u);
    if (keys_do != K_WRITE) led(HB_BTN_ENV, pg <= PG_303B ? 1u : 2u);
    led(HB_BTN_FX, pg == PG_FX || pg == PG_ECHO ? 1u : 2u);
    if (keys_do != K_WRITE) led(HB_BTN_LFO, pg == PG_MIX ? 1u : 2u);
    led(HB_BTN_GLO, pg == PG_CLOCK ? 1u : 2u);
    led(HB_BTN_EDIT, pg >= PG_STEP ? 1u : 2u);
    led(HB_BTN_SEL, focus == F_DRUMS ? 1u : 2u);
    if (keys_do == K_WRITE) {
        uint32_t st = cur_bass()[wr_at];
        led(HB_BTN_ENV, aj_is_note(st) && (st & AJ_AC) ? 1u : 2u);
        led(HB_BTN_LFO, aj_is_note(st) && (st & AJ_SL) ? 1u : 2u);
    }
    led(HB_BTN_SEQ, 2); led(HB_BTN_ARP, 2); led(HB_BTN_SAVE, 2); led(HB_BTN_HOME, 2);
    led(HB_BTN_OCT_DOWN, 2); led(HB_BTN_OCT_UP, 2);
}

/* ---- the screen: 0 head, 22 slots, 50 the bass, 114 the drums, 172 the page */
#define C_BG HB_RGB(8, 8, 12)
#define C_CELL HB_RGB(24, 24, 32)
#define C_BEAT HB_RGB(40, 40, 52)
#define C_NOW HB_RGB(80, 80, 104)
#define C_TEXT HB_RGB(236, 236, 236)
#define C_SOFT HB_RGB(140, 140, 156)
#define C_ACID HB_RGB(196, 255, 48)             /* the bass */
#define C_ACID2 HB_RGB(88, 128, 24)
#define C_HOT HB_RGB(255, 236, 96)              /* an accent */
#define C_DRUM HB_RGB(255, 128, 48)
#define C_DRUM2 HB_RGB(136, 64, 24)
#define C_RED HB_RGB(255, 64, 64)

static void draw_head(void)
{
    char t[24];
    char *p;
    H->cv_begin(240, 20, C_BG);
    if (aj_ctl.playing) {
        uint32_t i;
        for (i = 0; i < 10u; i++) H->cv_rect(6 + (int32_t)i, 5 + (int32_t)(i / 2u), 1, 10 - 2 * (int32_t)(i / 2u), C_ACID);
    } else {
        H->cv_rect(6, 5, 10, 10, C_SOFT);
    }
    p = num(t, aj.p[P_BPM]);
    H->cv_text(22, 2, 0, aj_ctl.ext ? "EXT" : t, C_TEXT);
    p = put(t, NOTE_NAME[aj.p[P_ROOT]]);
    H->cv_text(60, 2, 0, t, C_SOFT);
    p = num(put(t, "JAM "), (int32_t)jam_no + 1);
    H->cv_text(94, 2, 0, t, C_TEXT);
    p = put(t, keys_do == K_STEPS ? (focus == F_BASS ? "BASS" : "DRUMS") : keys_do == K_WRITE ? "WRITE" : keys_do == K_PLAY ? "PLAY" : "REC");
    (void)p;
    H->cv_text(234 - H->text_w(0, t), 2, 0, t, keys_do == K_REC || keys_do == K_WRITE ? C_RED : focus == F_BASS ? C_ACID : C_DRUM);
    H->cv_blit(0, 0);
}
static void draw_slots(void)
{
    static const char L[4][2] = {"A", "B", "C", "D"};
    uint32_t i, blink = H->ms() >> 7 & 1u;
    H->cv_begin(240, 26, C_BG);
    for (i = 0; i < 8u; i++) {
        uint32_t s = i & 3u, d = i >> 2, sel = s == (d ? aj.dsel : aj.bsel), off = aj.bus >> d & 1u;
        uint32_t want = (int32_t)s == (d ? aj_ctl.want_d : aj_ctl.want_b);
        int32_t x = (int32_t)(4u + i * 29u + d * 4u);
        uint16_t c = d ? C_DRUM : C_ACID, dim = d ? C_DRUM2 : C_ACID2;
        H->cv_rect(x, 2, 26, 22, off ? C_CELL : sel ? c : want && blink ? c : dim);
        if (!sel || off) H->cv_rect(x + 2, 4, 22, 18, C_BG);
        H->cv_text(x + 13 - H->text_w(0, L[s]) / 2, 5, 0, L[s], off ? C_SOFT : sel ? C_BG : c);
    }
    H->cv_blit(0, 22);
}
static void draw_roll(void)
{
    const uint8_t *s = cur_bass();
    uint32_t i, n = aj.len[aj.bsel];
    int32_t now = aj_ctl.bstep;
    H->cv_begin(240, 62, C_BG);
    for (i = 0; i < 16u; i++) {
        int32_t x = 1 + (int32_t)i * 15, y;
        uint32_t st = s[i];
        H->cv_rect(x, 0, 13, 62, i >= n ? C_BG : (int32_t)i == now ? C_NOW : i & 3u ? C_CELL : C_BEAT);
        H->cv_rect(x, 40, 13, 1, C_ACID2);      /* the root */
        if (i >= n || !aj_is_note(st)) continue;
        y = 38 - (aj_semi(st) * 3) / 2;
        if (st & AJ_SL) H->cv_rect(x + 13, y + 1, 3, 3, C_SOFT);
        H->cv_rect(x, y, st & AJ_SL ? 13 : 10, 5, st & AJ_AC ? C_HOT : C_ACID);
        if (st & AJ_AC) H->cv_rect(x, 58, 10, 3, C_HOT);
    }
    if (focus == F_BASS && keys_do <= K_WRITE) {
        int32_t x = 1 + (int32_t)cursor * 15;
        H->cv_rect(x, 0, 13, 1, C_TEXT); H->cv_rect(x, 61, 13, 1, C_TEXT);
    }
    H->cv_blit(0, 50);
}
static void draw_drums(void)
{
    uint32_t l, i, n = bar();
    H->cv_begin(240, 56, C_BG);
    for (l = 0; l < 8u; l++) {
        uint32_t m = aj_mask(aj.drum[aj.dsel][l]), here = focus == F_DRUMS && l == lane, off = l < 7u && (aj.mute >> l & 1u);
        for (i = 0; i < n; i++) {
            uint32_t on = m >> i & 1u;
            uint16_t c = on ? (off ? C_NOW : l == AJ_ACC_LANE ? C_HOT : here ? C_TEXT : C_DRUM)
                            : (int32_t)i == aj_ctl.dstep ? C_NOW : here ? HB_RGB(72, 40, 24) : i & 3u ? C_CELL : C_BEAT;
            H->cv_rect(1 + (int32_t)i * 15, (int32_t)l * 7, 13, 6, c);
        }
    }
    H->cv_blit(0, 114);
}
static void value(char *t, uint32_t pg, uint32_t k)
{
    uint32_t id = KN[pg][k], st = cur_bass()[cursor];
    int32_t v = id != NOKNOB ? aj.p[id] : 0;
    if (id == P_DFILT) { if (v == 50) put(t, "OPEN"); else num(put(t, v < 50 ? "LP " : "HP "), v < 50 ? 50 - v : v - 50); }
    else if (id == P_WAVE) put(t, v == 0 ? "SAW" : v == 100 ? "SQUARE" : "MIX");
    else if (id == P_TUNE) num(t, 2 * v - 100);
    else if (id == P_DIV) put(t, v == 0 ? "1/8" : v == 1 ? "3/16" : "1/4");
    else if (id == P_ROOT) put(t, NOTE_NAME[v]);
    else if (id == P_TRIPLET) put(t, v ? "TRIPL" : "16TH");
    else if (id != NOKNOB) num(t, v);
    else if (pg == PG_MIX) { if (k == 2u) put(t, LANE_NAME[lane % 7u]); else num(t, aj.p[P_LV0 + lane % 7u]); }
    else if (pg == PG_STEP) {
        if (!aj_is_note(st)) put(t, k ? "-" : "REST");
        else if (k == 0u) put(t, NOTE_NAME[(uint32_t)(aj_semi(st) + 12 + aj.p[P_ROOT]) % 12u]);
        else if (k == 1u) num(t, (aj_semi(st) + 12) / 12 - 1);
        else put(t, st & (k == 2u ? AJ_AC : AJ_SL) ? "ON" : "OFF");
    } else if (k == 0u) num(t, aj.len[aj.bsel]);
    else if (k == 2u) num(t, aj.p[cx_knob()]);
    else put(t, "<  >");
}
static void draw_write(void)
{
    static const char B[4][4] = {"ENV", "LFO", "ARP", "SEQ"}, F[4][7] = {"ACCENT", "SLIDE", "REST", "TIE"};
    uint32_t k, st = cur_bass()[wr_at];
    char t[24], *p;
    H->cv_begin(240, 66, C_BG);
    num(put(t, "STEP "), (int32_t)cursor + 1);
    H->cv_text(4, 0, 0, t, C_TEXT);
    if (msg_t) put(t, msg);
    else {                                      /* what the four lamps and OCT are about */
        p = put(num(t, (int32_t)wr_at + 1), ":");
        if (aj_is_note(st)) {
            int32_t n = 36 + aj.p[P_ROOT] + aj_semi(st);
            num(put(p, NOTE_NAME[n % 12]), n / 12 - 1);
        } else put(p, "REST");
    }
    H->cv_text(236 - H->text_w(0, t), 0, 0, t, msg_t ? C_HOT : C_ACID);
    for (k = 0; k < 4u; k++) {
        int32_t x = (int32_t)k * 60 + 3;
        uint32_t on = k == 0u ? aj_is_note(st) && (st & AJ_AC) : k == 1u ? aj_is_note(st) && (st & AJ_SL) : k == 2u && !aj_is_note(st);
        H->cv_text(x, 20, 0, B[k], C_SOFT);
        H->cv_text(x, 38, 0, F[k], on ? C_HOT : C_TEXT);
        H->cv_rect(x, 58, 54, 5, on ? C_HOT : C_CELL);
    }
    H->cv_blit(0, 172);
}
static void draw_knobs(void)
{
    uint32_t pg = shown_page(), k;
    char t[24], *p;
    uint16_t c = pg == PG_FX || (pg == PG_PATTERN && focus == F_DRUMS) ? C_DRUM : C_ACID;
    if (keys_do == K_WRITE) { draw_write(); return; }
    H->cv_begin(240, 66, C_BG);
    p = put(t, TITLE[pg]);
    if (pg == PG_STEP) num(put(p, " "), (int32_t)cursor + 1);
    H->cv_text(4, 0, 0, t, C_TEXT);
    if (msg_t) put(t, msg);
    else if (pg == PG_CLOCK) {                  /* what the FM-1's two cores do with a block: 5.8 ms is all of it */
        p = num(put(t, "CPU "), (int32_t)(aj_ctl.t_block * 100u / 139320u));
        if (aj_ctl.one_core) put(p, "% 1 CORE");
        else put(num(put(p, " + "), (int32_t)(aj_ctl.t_drums * 100u / 139320u)), "%");
    }
    else if (focus == F_DRUMS) put(put(t, "LANE "), lane == AJ_ACC_LANE ? "ACCENT" : LANE_NAME[lane]);
    else t[0] = 0;
    H->cv_text(236 - H->text_w(0, t), 0, 0, t, msg_t ? C_HOT : C_SOFT);
    for (k = 0; k < 4u; k++) {
        uint32_t id = KN[pg][k];
        int32_t x = (int32_t)k * 60 + 3, w = 0;
        if (pg == PG_MIX && k == 3u) id = P_LV0 + lane % 7u;
        if (pg == PG_PATTERN && k == 2u) id = cx_knob();
        H->cv_text(x, 20, 0, LABEL[pg][k], C_SOFT);
        value(t, pg, k);
        H->cv_text(x, 38, 0, t, C_TEXT);
        if (id == NOKNOB) continue;
        w = (int32_t)(aj.p[id] - AJ_LO[id]) * 54 / (AJ_HI[id] - AJ_LO[id]);
        H->cv_rect(x, 58, 54, 5, C_CELL);
        if (id == P_DFILT || id == P_TUNE) H->cv_rect(x + (w < 27 ? w : 27), 58, w < 27 ? 27 - w + 1 : w - 27 + 1, 5, c);
        else H->cv_rect(x, 58, w, 5, c);
    }
    H->cv_blit(0, 172);
}

static void keep(void)                          /* the jam as it stands, a while after the last change */
{
    live_rec.magic = MAGIC;
    live_rec.jam_no = (uint8_t)jam_no;
    live_rec.jam = aj;
    H->save(&live_rec, sizeof live_rec);
    dirty_t = 0;
}
static void draw(uint32_t full)
{
    static int32_t was_b, was_d;
    static uint32_t was_play, was_blink, was_sec;
    uint32_t now = H->ms(), play = aj_ctl.playing | aj_ctl.end << 1 | aj_ctl.ext << 2, blink = now >> 7;
    if (full) {
        uint32_t i;
        for (i = 0; i < sizeof lit; i++) lit[i] = 0;
        H->fill(0, 0, 240, 240, C_BG);
        dirty = D_ALL;
    }
    if (play_down && now - play_t > 500u) { play_down = 0; aj_ctl.end = !aj_ctl.end; say(aj_ctl.end ? "END AT BAR" : "GO ON"); }
    if (save_down && now - save_t > 600u) { save_down = 0; ask_jam(jam_no, 2); say("BACK TO SAVED"); }
    if (msg_t && now - msg_t > 1200u) { msg_t = 0; dirty |= D_KNOBS; }
    if (seen_changed != aj_ctl.changed) { seen_changed = aj_ctl.changed; touched(D_ALL); }
    if (was_b != aj_ctl.bstep) { was_b = aj_ctl.bstep; dirty |= D_ROLL; }
    if (was_d != aj_ctl.dstep) { was_d = aj_ctl.dstep; dirty |= D_DRUMS; }
    if (was_play != play) { was_play = play; dirty |= D_HEAD; }
    if (was_blink != blink) { was_blink = blink; if (aj_ctl.want_b >= 0 || aj_ctl.want_d >= 0) dirty |= D_SLOTS; }
    if (page == PG_CLOCK && was_sec != now >> 9) { was_sec = now >> 9; dirty |= D_KNOBS; }
    if (dirty_t && now - dirty_t > 1500u) keep();
    lights();
    if (dirty & D_ROLL) { dirty &= ~(uint32_t)D_ROLL; draw_roll(); }        /* one part a pass: the keys come first */
    else if (dirty & D_DRUMS) { dirty &= ~(uint32_t)D_DRUMS; draw_drums(); }
    else if (dirty & D_KNOBS) { dirty &= ~(uint32_t)D_KNOBS; draw_knobs(); }
    else if (dirty & D_SLOTS) { dirty &= ~(uint32_t)D_SLOTS; draw_slots(); }
    else if (dirty & D_HEAD) { dirty &= ~(uint32_t)D_HEAD; draw_head(); }
}

/* ---- the module */
static int init(const hb_host_t *h)
{
    aj_core_t core = {0, 0, h->ticks};
    uint32_t i;
    H = h;
    if (HB_HOST_HAS(H, c1_wait)) { core.run = H->c1_run; core.wait = H->c1_wait; }
    if (H->bank_load(&bank, sizeof bank) || bank.magic != MAGIC)
        for (i = 0; i < NJAM; i++) aj_jam_factory(&bank.jam[i], i);
    for (i = 0; i < NJAM; i++) aj_jam_clean(&bank.jam[i]);
    if (H->load(&live_rec, sizeof live_rec) || live_rec.magic != MAGIC) { aj = bank.jam[0]; jam_no = 0; }
    else { aj = live_rec.jam; jam_no = live_rec.jam_no % NJAM; }
    aj_jam_clean(&aj);
    aj_engine_init(&core);
    H->log("acidjam: ready");
    return 0;
}
static void release(void)
{
    if (dirty_t) keep();
    aj_ctl.stop = 1;
}
static void render(int32_t *out, uint32_t n) { aj_engine_render(out, n); }

HB_DESC = {HB_ABI, "ACID JAM", init, release, note, cc, render, ui, draw, 0, 0,
           HB_F_SCREEN | HB_F_PANEL | HB_F_MIDI_RT, midi};
