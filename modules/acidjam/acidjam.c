/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID JAM: a 303 and a 606 to jam on, after the web jam box. This file is the panel: keys, knobs,
 * lights, the screen, and what is kept in flash. The sound is aj_engine.c's.
 *
 * A button means the same thing everywhere. REC turns the keys over between PLAY and WRITE, as the pattern
 * switch of the old machines does; SEL picks the machine, 303 or 606, that ENV, EDIT, SEQ and WRITE are about.
 *   PLAY       white: 303 patterns A-D, 606 patterns A-D, -, and to hold: 303 echo, 606 echo, no kick; ending
 *              black: mutes, the 606's seven and the 303
 *   WRITE 303  the four white keys on the left: accent, slide, rest, tie; from C up: notes, one a step
 *   WRITE 606  white: the 16 steps; black: the instrument, and on the far right TAP
 * README.md has the whole map. */
#include "hb_module.h"
#include "aj_606.h"
#include "aj_engine.h"

static const hb_host_t *H;

/* ---- where the player is */
enum { F_BASS, F_DRUMS };                       /* the machine */
enum { PG_ENV, PG_ENV2, PG_FX, PG_GLO, PG_EDIT };       /* the knobs' page, as its button */
#define NJAM 16u
static uint32_t writing, focus, page, lane, jam_no;     /* lane: the 606's instrument, 7 its accent */
static uint32_t cursor, wr_at, wr_key;          /* WRITE 303: the step to write, the one ACCENT .. OCT are about, 1 + the key down */
static uint8_t key_note[27];                    /* the note + 1 a key plays */
static uint32_t tap_down;
enum { NO_BTN = 255 };
static uint32_t hold_id = NO_BTN, hold_t;       /* a button with something to do when held */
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

static uint32_t dirty;                          /* what to draw again: a bit a part, first to last */
enum { D_ROLL = 1, D_LOW = 2, D_KNOBS = 4, D_INFO = 8, D_HEAD = 16, D_ALL = 31 };

static void touched(void) { dirty = D_ALL; dirty_t = H->ms() | 1u; }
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
static uint32_t beat(void) { return aj.p[P_TRIPLET] ? 3u : 4u; }

/* the pattern the player means: the one just picked, though it may still wait for the bar */
static uint32_t slot_b(void) { int32_t w = aj_ctl.want_b; return w >= 0 ? (uint32_t)w & 3u : aj.bsel; }
static uint32_t slot_d(void) { int32_t w = aj_ctl.want_d; return w >= 0 ? (uint32_t)w & 3u : aj.dsel; }
static uint8_t *bass(void) { return aj.bass[slot_b()]; }
static uint32_t bass_len(void) { return aj.len[slot_b()]; }
static int32_t bass_at(void) { return slot_b() == aj.bsel ? aj_ctl.bstep : -1; }    /* the playhead in it */
static int32_t drum_at(void) { return slot_d() == aj.dsel ? aj_ctl.dstep : -1; }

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
static const char LANE_NAME[8][3] = {"BD", "SD", "LT", "HT", "CH", "OH", "CY", "AC"};
static const char LANE_LONG[8][11] = {"BASS DRUM", "SNARE", "LOW TOM", "HIGH TOM", "CLOSED HAT", "OPEN HAT", "CYMBAL", "ACCENT"};
static const char SLOT[4][2] = {"A", "B", "C", "D"};

/* ---- the knobs: a page is its button's, and ENV and EDIT are the machine's */
enum { X_NONE = 0xF0, X_LANE, X_LEVEL, X_LEN, X_SHIFT };        /* what is not one of aj.p[] */
typedef struct { char title[12]; uint8_t k[4]; char label[4][8]; } page_t;
static const page_t PAGES[8] = {
    {"303 SOUND", {P_CUTOFF, P_RESO, P_ENV, P_DECAY}, {"CUTOFF", "RESO", "ENV MOD", "DECAY"}},
    {"303 SOUND 2", {P_ACCENT, P_WAVE, P_TUNE, P_DRIVE}, {"ACCENT", "WAVE", "TUNING", "DRIVE"}},
    {"606 SOUND", {P_DFILT, P_DDRIVE, P_CRUSH, P_REVERB}, {"FILTER", "DRIVE", "CRUSH", "REVERB"}},
    {"606 LEVELS", {X_LANE, X_LEVEL, X_NONE, X_NONE}, {"INSTR", "LEVEL", "", ""}},
    {"ECHO", {P_BDELAY, P_DDELAY, P_FEEDBACK, P_DIV}, {"303", "606", "REPEAT", "TIME"}},
    {"GLOBAL", {P_BASS, P_DRUMS, P_SWING, P_TRIPLET}, {"303 VOL", "606 VOL", "SWING", "SCALE"}},
    {"303 PATTERN", {X_LEN, X_SHIFT, P_ROOT, P_BCX}, {"LENGTH", "SHIFT", "KEY", "BUSY"}},
    {"606 PATTERN", {X_NONE, X_SHIFT, X_NONE, P_DCX}, {"", "SHIFT", "", "BUSY"}},
};
static const page_t *shown(void)
{
    uint32_t d = focus == F_DRUMS;
    return &PAGES[page <= PG_ENV2 ? page + 2u * d : page == PG_FX ? 4u : page == PG_GLO ? 5u : 6u + d];
}
static void set_knob(uint32_t k, int32_t clicks)
{
    int32_t v = aj.p[k], st = k == P_BPM || k == P_ROOT || k == P_TRIPLET || k == P_DIV ? 1 : 2;
    v += clicks * st;
    if (k == P_DFILT && ((aj.p[k] < 50 && v > 50) || (aj.p[k] > 50 && v < 50))) v = 50;    /* it catches at open */
    v = v < AJ_LO[k] ? AJ_LO[k] : v > AJ_HI[k] ? AJ_HI[k] : v;
    aj.p[k] = (uint8_t)v;
}
static void shift(int32_t by)                   /* the whole pattern, a step to either side */
{
    uint32_t i, l, n;
    if (focus == F_BASS) {
        uint8_t t[16], *s = bass();
        n = bass_len();
        for (i = 0; i < n; i++) t[(i + (by > 0 ? 1u : n - 1u)) % n] = s[i];
        for (i = 0; i < n; i++) s[i] = t[i];
        return;
    }
    n = bar();
    for (l = 0; l < 8u; l++) {
        uint8_t *d = aj.drum[slot_d()][l];
        uint32_t m = aj_mask(d) & ((1u << n) - 1u);
        m = by > 0 ? m << 1 | m >> (n - 1u) : m >> 1 | m << (n - 1u);
        aj_mask_set(d, m & ((1u << n) - 1u));
    }
}
static void turn(uint32_t knob, int32_t c)
{
    uint32_t k = shown()->k[knob];
    int32_t dir = c > 0 ? 1 : -1, v;
    switch (k) {
    case X_NONE: return;
    case X_LANE: lane = lane > 6u ? 0u : (uint32_t)((int32_t)lane + 7 + dir) % 7u; break;
    case X_LEVEL: if (lane < 7u) set_knob(P_LV0 + lane, c); break;
    case X_LEN:
        v = (int32_t)bass_len() + dir;
        aj.len[slot_b()] = (uint8_t)(v < 1 ? 1 : v > 16 ? 16 : v);
        break;
    case X_SHIFT: shift(dir); break;
    default: set_knob(k, c); break;
    }
    touched();
}

/* ---- the keys */
static const int8_t WHITE[27] = {0, -1, 1, -1, 2, -1, 3, 4, -1, 5, -1, 6, 7, -1, 8, -1, 9, -1, 10, 11, -1, 12, -1, 13, 14, -1, 15};
static const int8_t BLACK[27] = {-1, 0, -1, 1, -1, 2, -1, -1, 3, -1, 4, -1, -1, 5, -1, 6, -1, 7, -1, -1, 8, -1, 9, -1, -1, 10, -1};
enum { W_BTHROW = 12, W_DTHROW, W_NOKICK, W_END };      /* PLAY's last four white keys */
#define B_TAP 10

static void play_key(uint32_t k, uint32_t down)
{
    int32_t w = WHITE[k], b = BLACK[k];
    if (w == W_BTHROW) aj_ctl.bthrow = down;
    else if (w == W_DTHROW) aj_ctl.dthrow = down;
    else if (w == W_NOKICK) aj_ctl.nokick = down;
    else if (!down) return;
    else if (w == W_END) { if (aj_ctl.playing) { aj_ctl.end = !aj_ctl.end; say(aj_ctl.end ? "END AT BAR" : "GO ON"); } }
    else if (w >= 0 && w < 4) {
        if (aj_ctl.playing) aj_ctl.want_b = w == aj.bsel ? -1 : w;
        else aj.bsel = (uint8_t)w;
        touched();
    } else if (w >= 4 && w < 8) {
        w -= 4;
        if (aj_ctl.playing) aj_ctl.want_d = w == aj.dsel ? -1 : w;
        else aj.dsel = (uint8_t)w;
        touched();
    } else if (b >= 0 && b < 7) { aj.mute ^= (uint8_t)(1u << b); touched(); }
    else if (b == 7) { aj.bus ^= 1u; touched(); }
}

/* WRITE 303. A tie is the same note again, slid into: held on */
#define KEY_C 7u                                /* the first key that is a note, C2 (36) */
static uint32_t prev_step(uint32_t i) { uint32_t n = bass_len(); return (i + n - 1u) % n; }
static uint32_t is_tie(uint32_t i)
{
    const uint8_t *s = bass();
    uint32_t p = prev_step(i);
    return p != i && aj_is_note(s[i]) && aj_is_note(s[p]) && (s[p] & AJ_SL) && aj_semi(s[p]) == aj_semi(s[i]);
}
static void step_on(void) { cursor = (cursor + 1u) % bass_len(); }
static void in_range(void)                      /* the length may have shrunk */
{
    if (cursor >= bass_len()) cursor = 0;
    if (wr_at >= bass_len()) wr_at = 0;
}
static void put_step(uint32_t v)                /* at the cursor */
{
    uint32_t p = prev_step(cursor);
    if (wr_at != p && is_tie(cursor)) bass()[p] &= (uint8_t)~AJ_SL;     /* what was tied to it is let go */
    bass()[cursor] = (uint8_t)v;
    wr_at = cursor;
}
static void write_key(uint32_t k, uint32_t vel)
{
    uint8_t *s = bass();
    in_range();
    if (k >= KEY_C) {
        uint32_t n = 36u + k - KEY_C;
        if (vel) {
            if (wr_key) step_on();              /* the last key is still down: typing ahead */
            wr_key = 1u + k;
            put_step(aj_step_of((int32_t)n - 36 - aj.p[P_ROOT]));
            aj_live_note(n, vel);
            key_note[k] = (uint8_t)(n + 1u);
        } else {
            if (key_note[k]) { aj_live_note(key_note[k] - 1u, 0); key_note[k] = 0; }
            if (wr_key != 1u + k) return;
            wr_key = 0;
            step_on();
        }
    } else {
        if (!vel) return;
        if (WHITE[k] == 0 || WHITE[k] == 1) {
            if (aj_is_note(s[wr_at])) s[wr_at] ^= WHITE[k] ? AJ_SL : AJ_AC;
        } else if (WHITE[k] >= 0) {
            uint32_t p = prev_step(cursor);
            if (wr_key) return;                 /* let go of the note first: it has not moved on yet */
            if (WHITE[k] == 3 && p != cursor && aj_is_note(s[p])) {
                s[cursor] = s[p] & (uint8_t)~(AJ_SL | AJ_AC);
                s[p] |= AJ_SL;
                wr_at = cursor;
            } else {
                put_step(AJ_REST);
            }
            step_on();
        } else return;
    }
    touched();
}
static void write_octave(int32_t d)
{
    uint8_t *s = bass();
    int32_t v;
    in_range();
    if (!aj_is_note(s[wr_at])) return;
    v = aj_semi(s[wr_at]) + 12 * d;
    if (v >= -12 && v <= 24) s[wr_at] = (uint8_t)((s[wr_at] & (AJ_AC | AJ_SL)) | aj_step_of(v));
    touched();
}

static void step_key(uint32_t k, uint32_t down, uint32_t vel)   /* WRITE 606 */
{
    int32_t w = WHITE[k], b = BLACK[k];
    if (b == B_TAP) { tap_down = down; if (down) aj_live_drum(lane, vel, 1); return; }
    if (!down) return;
    if (w >= 0) {
        uint8_t *m = aj.drum[slot_d()][lane];
        if ((uint32_t)w >= bar()) return;
        aj_mask_set(m, aj_mask(m) ^ 1u << w);
        touched();
    } else if (b < 8) {
        lane = (uint32_t)b;
        aj_live_drum(lane, vel, 0);
        dirty = D_ALL;
    }
}
static void keys_off(void)                      /* before the keys mean something else */
{
    uint32_t k;
    for (k = 0; k < 27u; k++) key_note[k] = 0;
    aj_live_off();
    aj_ctl.bthrow = aj_ctl.dthrow = aj_ctl.nokick = 0;
    wr_key = tap_down = 0;
}
static void key(uint32_t k, uint32_t down, uint32_t vel)
{
    if (k > 26u) return;
    if (down && !vel) vel = 90;                 /* a key whose force is not sensed */
    if (!writing) play_key(k, down);
    else if (focus == F_BASS) write_key(k, down ? vel : 0u);
    else step_key(k, down, vel);
}

/* ---- the buttons */
static void save_jam(void)
{
    char t[20];
    if (aj_ctl.want_jam) { say("WAIT FOR BAR"); return; }
    aj_jam_t was = bank.jam[jam_no];
    bank.jam[jam_no] = aj;
    bank.magic = MAGIC;
    if (H->bank_save(&bank, sizeof bank)) { bank.jam[jam_no] = was; return; }    /* (the host says so) */
    num(put(t, "SAVED "), (int32_t)jam_no + 1);
    say(t);
}
static void ask_jam(uint32_t no, uint32_t what)
{
    aj_ctl.want_jam = 0;
    aj_next = bank.jam[no];
    if (what == 1u) jam_no = no;
    aj_ctl.want_jam = what;
    touched();
}
static void compose(uint32_t vary)
{
    if (focus == F_BASS) {
        float cx = (float)aj.p[P_BCX] * 0.01f;
        if (vary) aj_bass_vary(bass(), bass_len(), seed(), cx);
        else { aj_bass_new(bass(), seed(), cx); aj.len[slot_b()] = 16; }
    } else {
        float cx = (float)aj.p[P_DCX] * 0.01f;
        if (vary) aj_drum_vary(aj.drum[slot_d()], seed(), cx);
        else aj_drum_new(aj.drum[slot_d()], seed(), cx, bar());
    }
    say(vary ? "VARIED" : "NEW");
    touched();
}
static void clear(void)
{
    uint32_t i;
    if (focus == F_BASS) { for (i = 0; i < 16u; i++) bass()[i] = AJ_REST; cursor = wr_at = 0; }
    else for (i = 0; i < 8u; i++) aj_mask_set(aj.drum[slot_d()][i], 0);
    say("CLEARED");
    touched();
}
static void held(uint32_t id)                   /* all three put something else in a pattern's place */
{
    if (id == HB_BTN_SAVE) { ask_jam(jam_no, 2); say("BACK TO SAVED"); }
    else if (id == HB_BTN_SEQ) compose(0);
    else if (id == HB_BTN_EDIT) clear();
}
static void button(uint32_t id, uint32_t down)
{
    if (!down) {                                /* let go in time: what a tap does */
        if (id != hold_id) return;
        hold_id = NO_BTN;
        if (id == HB_BTN_SAVE) save_jam();
        else if (id == HB_BTN_SEQ) compose(1);
        else if (id == HB_BTN_HOME) { if (writing) keys_off(); writing = 0; page = PG_ENV; }
        dirty = D_ALL;
        return;
    }
    hold_id = NO_BTN;
    switch (id) {
    case HB_BTN_PLAY: if (aj_ctl.playing) aj_ctl.stop = 1; else aj_ctl.start = 1; break;
    case HB_BTN_REC: keys_off(); writing = !writing; cursor = wr_at = 0; break;
    case HB_BTN_SEL: keys_off(); focus ^= 1u; if (page == PG_ENV2) page = PG_ENV; break;
    case HB_BTN_ENV: page = page == PG_ENV ? PG_ENV2 : PG_ENV; break;
    case HB_BTN_FX: page = PG_FX; break;
    case HB_BTN_GLO: page = PG_GLO; break;
    case HB_BTN_EDIT: page = PG_EDIT; break;
    case HB_BTN_OCT_DOWN: case HB_BTN_OCT_UP:
        if (writing && focus == F_BASS) write_octave(id == HB_BTN_OCT_UP ? 1 : -1);
        break;
    default: break;
    }
    if (id == HB_BTN_EDIT || id == HB_BTN_SAVE || id == HB_BTN_SEQ || id == HB_BTN_HOME) { hold_id = id; hold_t = H->ms(); }
    dirty = D_ALL;
}
static void enc(uint32_t id, int32_t c)
{
    char t[20];
    if (!c) return;
    if (id >= HB_ENC_KNOB1 && id <= HB_ENC_KNOB4) { turn(id - HB_ENC_KNOB1, c); return; }
    if (id == HB_ENC_SELECT) {
        if (focus == F_DRUMS) {
            lane = (lane + (c > 0 ? 1u : 7u)) & 7u;
            if (!writing) say(LANE_LONG[lane]);
        } else if (writing) {
            in_range();
            cursor = c > 0 ? (cursor + 1u) % bass_len() : prev_step(cursor);
            wr_at = cursor;
        }
    } else if (id == HB_ENC_ALGORITHM) {
        set_knob(P_BPM, c);
        num(put(t, "TEMPO "), aj.p[P_BPM]);
        say(t);
        touched();
    } else if (id == HB_ENC_PRESETS) {
        ask_jam((jam_no + (c > 0 ? 1u : NJAM - 1u)) % NJAM, 1);
    }
    dirty = D_ALL;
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
    for (i = 0; i < sizeof GM / sizeof GM[0]; i++) if (GM[i][0] == n) aj_live_drum(GM[i][1], vel, 0);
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
        if (MAP[i][0] == num_) { aj.p[MAP[i][1]] = (uint8_t)((val * 100u + 63u) / 127u); dirty |= D_KNOBS; dirty_t = H->ms() | 1u; }
}
static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (st >= 0xF8u) { aj_engine_midi_rt(st); return; }
    if ((st & 0xF0u) == 0x90u) note(st & 15u, d1, d2);
    else if ((st & 0xF0u) == 0x80u) note(st & 15u, d1, 0);
    else if ((st & 0xF0u) == 0xB0u) cc(st & 15u, d1, d2);
}

/* ---- the lights: 0 off (the key does nothing here), 2 dim (it does), 1 lit (it is on) */
static uint8_t lit[48];                         /* what each shows, + 1 */
static void led(uint32_t id, uint32_t v)
{
    if (id < sizeof lit && lit[id] != v + 1u) { lit[id] = (uint8_t)(v + 1u); H->led(id, v); }
}
static uint32_t light_play(int32_t w, int32_t b, uint32_t blink)
{
    if (w >= 0 && w < 4) return w == aj_ctl.want_b ? blink : w == aj.bsel ? 1u : 2u;
    if (w >= 4 && w < 8) return w - 4 == aj_ctl.want_d ? blink : w - 4 == aj.dsel ? 1u : 2u;
    if (w == W_BTHROW) return aj_ctl.bthrow ? 1u : 2u;
    if (w == W_DTHROW) return aj_ctl.dthrow ? 1u : 2u;
    if (w == W_NOKICK) return aj_ctl.nokick ? 1u : 2u;
    if (w == W_END) return aj_ctl.end ? blink : 2u;
    if (b >= 0 && b < 7) return aj.mute >> b & 1u ? 2u : 1u;    /* lit: it is heard */
    if (b == 7) return aj.bus & 1u ? 2u : 1u;
    return 0;
}
static uint32_t light_303(uint32_t k, uint32_t st)
{
    if (k < KEY_C) {
        switch (WHITE[k]) {
        case 0: return aj_is_note(st) && (st & AJ_AC) ? 1u : 2u;
        case 1: return aj_is_note(st) && (st & AJ_SL) ? 1u : 2u;
        case 2: return aj_is_note(st) ? 2u : 1u;
        case 3: return is_tie(wr_at) ? 1u : 2u;
        default: return 0;
        }
    }
    if (key_note[k]) return 1;
    if (aj_is_note(st)) {                       /* the step's note, on the key it can be played on */
        int32_t n = aj.p[P_ROOT] + aj_semi(st);
        while (n < 0) n += 12;
        while (n > 19) n -= 12;
        if (k - KEY_C == (uint32_t)n) return 1;
    }
    return 2;
}
static uint32_t light_606(int32_t w, int32_t b)
{
    if (w >= 0) {
        uint32_t on = aj_mask(aj.drum[slot_d()][lane]) >> w & 1u;
        if ((uint32_t)w >= bar()) return 0;
        if (w == drum_at()) return !on;         /* the playhead turns it over */
        return on ? 1u : (uint32_t)w % beat() ? 0u : 2u;
    }
    if (b == B_TAP) return tap_down ? 1u : 2u;
    return b < 8 ? (uint32_t)b == lane ? 1u : 2u : 0u;
}
static void lights(void)
{
    uint32_t k, blink = H->ms() >> 7 & 1u, w303 = writing && focus == F_BASS;
    if (w303) in_range();
    for (k = 0; k < 27u; k++)
        led(HB_LED_KEY(k), !writing ? light_play(WHITE[k], BLACK[k], blink)
                           : w303 ? light_303(k, bass()[wr_at]) : light_606(WHITE[k], BLACK[k]));
    led(HB_BTN_PLAY, aj_ctl.playing ? 1u : 2u);
    led(HB_BTN_REC, writing ? 1u : 2u);
    led(HB_BTN_SEL, focus == F_DRUMS ? 1u : 2u);
    led(HB_BTN_ENV, page <= PG_ENV2 ? 1u : 2u);
    led(HB_BTN_FX, page == PG_FX ? 1u : 2u);
    led(HB_BTN_GLO, page == PG_GLO ? 1u : 2u);
    led(HB_BTN_EDIT, page == PG_EDIT ? 1u : 2u);
    led(HB_BTN_SEQ, 2); led(HB_BTN_SAVE, 2); led(HB_BTN_HOME, 2);
    led(HB_BTN_LFO, 0); led(HB_BTN_ARP, 0);
    led(HB_BTN_OCT_DOWN, w303 ? 2u : 0u); led(HB_BTN_OCT_UP, w303 ? 2u : 0u);
}

/* ---- the screen: 0 the head, 22 what is picked, 50 the patterns, 172 the knobs. In each mode the parts
 * between them cover the same rows, so nothing of the other mode is left */
#define C_BG HB_RGB(8, 8, 12)
#define C_CELL HB_RGB(24, 24, 32)
#define C_BEAT HB_RGB(40, 40, 52)
#define C_NOW HB_RGB(80, 80, 104)
#define C_TEXT HB_RGB(236, 236, 236)
#define C_SOFT HB_RGB(140, 140, 156)
#define C_ACID HB_RGB(196, 255, 48)             /* the 303 */
#define C_ACID2 HB_RGB(88, 128, 24)
#define C_HOT HB_RGB(255, 236, 96)              /* an accent */
#define C_DRUM HB_RGB(255, 128, 48)             /* the 606 */
#define C_DRUM2 HB_RGB(136, 64, 24)
#define C_DRUM3 HB_RGB(72, 40, 24)

static uint16_t ink(void) { return focus == F_BASS ? C_ACID : C_DRUM; }
static void right(int32_t x, int32_t y, const char *t, uint16_t c) { H->cv_text(x - H->text_w(0, t), y, 0, t, c); }

static void draw_head(void)
{
    char t[24];
    int32_t w;
    H->cv_begin(240, 22, C_BG);
    if (aj_ctl.playing) {
        int32_t i;
        for (i = 0; i < 10; i++) H->cv_rect(6 + i, 5 + i / 2, 1, 10 - 2 * (i / 2), C_ACID);
    } else {
        H->cv_rect(6, 5, 10, 10, C_SOFT);
    }
    num(t, aj.p[P_BPM]);
    H->cv_text(22, 2, 0, aj_ctl.ext ? "EXT" : t, C_TEXT);
    num(put(t, "JAM "), (int32_t)jam_no + 1);
    H->cv_text(60, 2, 0, t, C_TEXT);
    H->cv_text(120, 2, 0, NOTE_NAME[aj.p[P_ROOT]], C_SOFT);
    put(put(t, writing ? "WRITE " : "PLAY "), focus == F_BASS ? "303" : "606");
    w = H->text_w(0, t);
    if (writing) H->cv_rect(230 - w, 1, w + 8, 18, ink());
    H->cv_text(234 - w, 2, 0, t, writing ? C_BG : ink());
    H->cv_blit(0, 0);
}
static void box(int32_t x, uint32_t s, uint32_t full, uint16_t c, uint16_t dim)
{
    H->cv_rect(x, 2, 22, 22, full ? c : dim);
    if (!full) H->cv_rect(x + 2, 4, 18, 18, C_BG);
    H->cv_text(x + 7, 5, 0, SLOT[s], full ? C_BG : c);
}
static void draw_info(void)
{
    uint32_t i, blink = H->ms() >> 7 & 1u;
    char t[24], *p;
    H->cv_begin(240, 28, C_BG);
    if (!writing) {                             /* the patterns of both */
        for (i = 0; i < 4u; i++) {
            uint32_t wb = (int32_t)i == aj_ctl.want_b, wd = (int32_t)i == aj_ctl.want_d;
            box(29 + (int32_t)i * 23, i, wb ? blink : i == aj.bsel, C_ACID, C_ACID2);
            box(149 + (int32_t)i * 23, i, wd ? blink : i == aj.dsel, C_DRUM, C_DRUM2);
        }
        H->cv_text(2, 5, 0, "303", aj.bus & 1u ? C_NOW : C_ACID);
        H->cv_text(122, 5, 0, "606", C_DRUM);
    } else if (focus == F_BASS) {
        uint32_t st;
        in_range();
        st = bass()[wr_at];
        box(3, slot_b(), 1, C_ACID, C_ACID);
        num(put(t, "STEP "), (int32_t)cursor + 1);
        H->cv_text(34, 5, 0, t, C_TEXT);
        p = put(num(t, (int32_t)wr_at + 1), ": ");      /* what ACCENT .. OCT are about */
        if (aj_is_note(st)) {
            int32_t n = 36 + aj.p[P_ROOT] + aj_semi(st);
            num(put(p, NOTE_NAME[n % 12]), n / 12 - 1);
        } else put(p, "REST");
        right(234, 5, t, aj_is_note(st) && (st & AJ_AC) ? C_HOT : C_ACID);
    } else {
        box(3, slot_d(), 1, C_DRUM, C_DRUM);
        H->cv_text(34, 5, 0, LANE_LONG[lane], lane == AJ_ACC_LANE ? C_HOT : C_TEXT);
        right(234, 5, LANE_NAME[lane], C_SOFT);
    }
    H->cv_blit(0, 22);
}
static void draw_roll(void)                     /* the 303's pattern: 64 rows, or 90 to write in */
{
    const uint8_t *s = bass();
    uint32_t i, n = bass_len(), big = writing;
    int32_t now = bass_at(), h = big ? 90 : 64, root = big ? 53 : 40;
    uint32_t off = aj.bus & 1u;
    H->cv_begin(240, (uint32_t)h, C_BG);
    for (i = 0; i < 16u; i++) {
        int32_t x = 1 + (int32_t)i * 15, y;
        uint32_t st = s[i];
        H->cv_rect(x, 0, 13, h - 2, i >= n ? C_BG : (int32_t)i == now ? C_NOW : i % beat() ? C_CELL : C_BEAT);
        H->cv_rect(x, root, 13, 1, C_ACID2);
        if (i < n && aj_is_note(st)) {
            y = big ? 51 - 2 * aj_semi(st) : 38 - (aj_semi(st) * 3) / 2;
            if (st & AJ_SL) H->cv_rect(x + 10, y + 1, 6, 3, off ? C_NOW : C_ACID2);
            H->cv_rect(x, y, st & AJ_SL ? 13 : 10, 5, off ? C_SOFT : st & AJ_AC ? C_HOT : C_ACID);
            if (st & AJ_AC) H->cv_rect(x, h - 6, 10, 3, off ? C_SOFT : C_HOT);
        }
        if (big && i == cursor) {
            H->cv_rect(x - 1, 0, 15, 2, C_TEXT); H->cv_rect(x - 1, h - 4, 15, 2, C_TEXT);
            H->cv_rect(x - 1, 0, 1, h - 2, C_TEXT); H->cv_rect(x + 13, 0, 1, h - 2, C_TEXT);
        }
    }
    H->cv_blit(0, 50);
}
static void draw_drums(void)                    /* PLAY: the 606's pattern, small */
{
    uint32_t l, i, n = bar();
    int32_t now = drum_at();
    H->cv_begin(240, 58, C_BG);
    for (l = 0; l < 8u; l++) {
        uint32_t m = aj_mask(aj.drum[slot_d()][l]), off = l < 7u && (aj.mute >> l & 1u);
        for (i = 0; i < n; i++)
            H->cv_rect(1 + (int32_t)i * 15, (int32_t)l * 7, 13, 6,
                       m >> i & 1u ? (off ? C_NOW : l == AJ_ACC_LANE ? C_HOT : C_DRUM)
                                   : (int32_t)i == now ? C_NOW : i % beat() ? C_CELL : C_BEAT);
    }
    H->cv_blit(0, 114);
}
static void draw_grid(uint32_t half)            /* WRITE 606: four lanes at a time */
{
    uint32_t r, i, n = bar();
    int32_t now = drum_at();
    H->cv_begin(240, 61, C_BG);
    for (r = 0; r < 4u; r++) {
        uint32_t l = r + 4u * half, m = aj_mask(aj.drum[slot_d()][l]), here = l == lane, off = l < 7u && (aj.mute >> l & 1u);
        int32_t y = (int32_t)r * 15;
        uint16_t c = l == AJ_ACC_LANE ? C_HOT : C_DRUM;
        if (here) H->cv_rect(0, y, 21, 14, c);
        H->cv_text(3, y - 1, 0, LANE_NAME[l], here ? C_BG : off ? C_NOW : c);
        for (i = 0; i < n; i++)
            H->cv_rect(25 + (int32_t)i * 13 + (int32_t)(i / beat()) * 2, y, 11, 13,
                       m >> i & 1u ? (off ? C_NOW : here ? C_TEXT : c)
                                   : (int32_t)i == now ? C_NOW : here ? C_DRUM3 : i % beat() ? C_CELL : C_BEAT);
    }
    H->cv_blit(0, 50 + (int32_t)half * 61);
}
static void draw_signs(void)                    /* WRITE 303: the four keys on the left, and what the step has */
{
    static const char T[4][7] = {"ACCENT", "SLIDE", "REST", "TIE"};
    static const uint8_t KEY[4] = {0, 2, 4, 6};
    uint32_t i;
    in_range();
    H->cv_begin(240, 32, C_BG);
    for (i = 0; i < 4u; i++) {
        uint32_t on = light_303(KEY[i], bass()[wr_at]) == 1u;
        int32_t x = 2 + (int32_t)i * 60;
        H->cv_rect(x, 2, 56, 24, on ? C_HOT : C_BEAT);
        H->cv_text(x + 28 - H->text_w(0, T[i]) / 2, 6, 0, T[i], on ? C_BG : C_TEXT);
    }
    H->cv_blit(0, 140);
}
static void value(char *t, uint32_t id)
{
    int32_t v = id < P_N ? aj.p[id] : 0;
    t[0] = 0;
    switch (id) {
    case X_NONE: break;
    case X_LANE: put(t, LANE_NAME[lane]); break;
    case X_LEVEL: if (lane < 7u) num(t, aj.p[P_LV0 + lane]); else put(t, "-"); break;
    case X_LEN: num(t, (int32_t)bass_len()); break;
    case X_SHIFT: put(t, "<  >"); break;
    case P_DFILT: if (v == 50) put(t, "OPEN"); else num(put(t, v < 50 ? "LP " : "HP "), v < 50 ? 50 - v : v - 50); break;
    case P_WAVE: put(t, v == 0 ? "SAW" : v == 100 ? "SQUARE" : "MIX"); break;
    case P_TUNE: num(t, 2 * v - 100); break;
    case P_DIV: put(t, v == 0 ? "1/8" : v == 1 ? "3/16" : "1/4"); break;
    case P_ROOT: put(t, NOTE_NAME[v]); break;
    case P_TRIPLET: put(t, v ? "TRIPLET" : "16TH"); break;
    default: num(t, v); break;
    }
}
static void draw_knobs(void)
{
    const page_t *pg = shown();
    uint32_t k;
    char t[24], *p;
    uint16_t c = page == PG_FX || page == PG_GLO ? C_TEXT : ink();
    H->cv_begin(240, 68, C_BG);
    H->cv_text(4, 1, 0, pg->title, c);
    t[0] = 0;
    if (msg_t) put(t, msg);
    else if (page == PG_GLO) {                  /* what the FM-1's two cores do with a block: 5.8 ms is all of it */
        p = num(put(t, "CPU "), (int32_t)(aj_ctl.t_block * 100u / 139320u));
        if (aj_ctl.one_core) put(p, "% 1 CORE");
        else put(num(put(p, " + "), (int32_t)(aj_ctl.t_drums * 100u / 139320u)), "%");
    }
    right(236, 1, t, msg_t ? C_HOT : C_SOFT);
    for (k = 0; k < 4u; k++) {
        uint32_t id = pg->k[k];
        int32_t x = (int32_t)k * 60 + 3, w;
        H->cv_text(x, 21, 0, pg->label[k], C_SOFT);
        value(t, id);
        H->cv_text(x, 39, 0, t, C_TEXT);
        if (id == X_LEVEL && lane < 7u) id = P_LV0 + lane;
        if (id >= P_N) continue;
        w = (int32_t)(aj.p[id] - AJ_LO[id]) * 54 / (AJ_HI[id] - AJ_LO[id]);
        H->cv_rect(x, 59, 54, 5, C_CELL);
        if (id == P_DFILT || id == P_TUNE) H->cv_rect(x + (w < 27 ? w : 27), 59, w < 27 ? 27 - w + 1 : w - 27 + 1, 5, c);
        else H->cv_rect(x, 59, w, 5, c);
    }
    H->cv_blit(0, 172);
}

static void keep(void)                          /* the jam as it stands, a while after the last change */
{
    if (aj_ctl.want_jam) return;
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
    uint32_t now = H->ms(), play = aj_ctl.playing | aj_ctl.ext << 2, blink = now >> 7, w303 = writing && focus == F_BASS;
    if (full) {
        uint32_t i;
        for (i = 0; i < sizeof lit; i++) lit[i] = 0;
        H->fill(0, 0, 240, 240, C_BG);
        dirty = D_ALL;
    }
    if (hold_id != NO_BTN && now - hold_t > 600u) {
        uint32_t id = hold_id;
        if (id != HB_BTN_HOME) { hold_id = NO_BTN; held(id); }
        else if (now - hold_t > 1200u) hold_id = NO_BTN;        /* on its way to the dock's list */
    }
    if (msg_t && (int32_t)(now - msg_t) > 1200) { msg_t = 0; dirty |= D_KNOBS; }
    if (seen_changed != aj_ctl.changed) { seen_changed = aj_ctl.changed; touched(); }
    if (was_b != aj_ctl.bstep) { was_b = aj_ctl.bstep; if (!writing || w303) dirty |= D_ROLL; }
    if (was_d != aj_ctl.dstep) { was_d = aj_ctl.dstep; if (!w303) dirty |= writing ? D_ROLL | D_LOW : D_LOW; }
    if (was_play != play) { was_play = play; dirty |= D_HEAD; }
    if (was_blink != blink) { was_blink = blink; if (!writing && (aj_ctl.want_b >= 0 || aj_ctl.want_d >= 0)) dirty |= D_INFO; }
    if (page == PG_GLO && was_sec != now >> 9) { was_sec = now >> 9; dirty |= D_KNOBS; }
    if (dirty_t && (int32_t)(now - dirty_t) > 1500)       /* (signed: | 1 may be a ms ahead) */
        keep();
    lights();
    if (dirty & D_ROLL) {                       /* one part a pass: the keys come first */
        dirty &= ~(uint32_t)D_ROLL;
        if (writing && focus == F_DRUMS) draw_grid(0); else draw_roll();
    } else if (dirty & D_LOW) {
        dirty &= ~(uint32_t)D_LOW;
        if (!writing) draw_drums(); else if (w303) draw_signs(); else draw_grid(1);
    }
    else if (dirty & D_KNOBS) { dirty &= ~(uint32_t)D_KNOBS; draw_knobs(); }
    else if (dirty & D_INFO) { dirty &= ~(uint32_t)D_INFO; draw_info(); }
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
