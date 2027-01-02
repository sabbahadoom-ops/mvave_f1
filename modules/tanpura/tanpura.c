/* SPDX-License-Identifier: GPL-3.0-only */
/* TANPURA: an electronic tanpura box, laid out after the Raagini and sounding like the web tanpura box. This file
 * is the panel: keys, knobs, lights, the screen, and what is kept in flash. The sound is tp_engine.c's.
 *
 * There is one mode. PLAY switches it on and off; a key is the Sa; SEL picks the first string, PA, MA or NI;
 * SELECT tunes the Sa, ALGORITHM is the tempo, PRESETS goes through 16 songs. README.md has the whole map. */
#include "hb_module.h"
#include "aj_math.h"
#include "tp_engine.h"

static const hb_host_t *H;

/* ---- a song: all there is to set */
enum { FIRST_PA, FIRST_MA, FIRST_NI };
enum { K_TONE, K_JAWARI, K_SUSTAIN, K_REVERB, K_LV0, K_LV1, K_LV2, K_LV3, K_JIVA, K_HUMAN, K_FINE1, K_A4, K_N };
typedef struct {
    uint8_t key; int8_t oct;                    /* the Sa: a key 0..26, and OCT -1..1 */
    int8_t fine;                                /* cents */
    uint8_t first, even, cycle;                 /* the first string; the rhythm; a round in tenths of a second */
    int16_t k[K_N];                             /* the knobs */
} song_t;
static const int16_t LO[K_N] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -120, 415}, HI[K_N] = {100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 120, 466};
static const int16_t DEF[K_N] = {50, 70, 55, 30, 85, 80, 80, 100, 50, 40, 0, 440};
#define FINE_MAX 50
#define CYCLE_LO 24
#define CYCLE_HI 100
#define KEY0 41                                 /* the note of the lowest key at OCT 0: F2 */
#define NSONG 16u

static song_t cur;                              /* the song as it stands */
static uint32_t song_no;

/* ---- kept in flash: the song as it stands (settings), and 16 saved ones (the bank) */
#define MAGIC 0x71u
typedef struct { uint8_t magic, song_no, pad[2]; song_t song; } live_t;
typedef struct { uint8_t magic, pad[3]; song_t song[NSONG]; } bank_t;
_Static_assert(sizeof(live_t) <= 240, "the settings record");
_Static_assert(sizeof(bank_t) <= HB_BANK_MAX, "the bank");
static live_t live_rec;
static bank_t bank;
static uint32_t dirty_t;                        /* 0: nothing to keep */

/* ---- the panel */
enum { PG_SOUND, PG_STRINGS, PG_DETAIL };       /* the knobs' page */
static uint32_t page;
enum { NO_BTN = 255 };
static uint32_t hold_id = NO_BTN, hold_t;       /* a button with something to do when held */
static uint32_t pedal;
static char msg[20];
static uint32_t msg_t;
static uint32_t cpu0, cpu1;                     /* the most each core took for a block in the last half second, ticks */
static uint32_t dirty;                          /* what to draw again: a bit a part, first to last */
enum { D_SA = 1, D_FIRST = 2, D_HEAD = 4, D_KNOBS = 8, D_STRINGS = 16, D_ALL = 31 };

static void say(const char *s)
{
    uint32_t i;
    for (i = 0; s[i] && i < sizeof msg - 1u; i++) msg[i] = s[i];
    msg[i] = 0;
    msg_t = H->ms() | 1u;
    dirty |= D_KNOBS;
}

static void song_factory(song_t *s, uint32_t no)
{
    static const uint8_t F[9][2] = {{8, FIRST_PA}, {15, FIRST_PA}, {8, FIRST_MA}, {8, FIRST_NI},     /* C# G# C# C# */
        {11, FIRST_PA}, {9, FIRST_PA}, {7, FIRST_PA}, {6, FIRST_PA}, {4, FIRST_PA}};                 /* E D C B A */
    uint32_t i;
    if (no > 8u) no = 0;
    s->key = F[no][0]; s->first = F[no][1];
    s->oct = 0; s->fine = 0; s->even = 0; s->cycle = 48;
    for (i = 0; i < K_N; i++) s->k[i] = DEF[i];
}
static int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static void song_clean(song_t *s)               /* whatever flash or a computer put there */
{
    uint32_t i;
    s->key = (uint8_t)clamp(s->key, 0, 26); s->oct = (int8_t)clamp(s->oct, -1, 1);
    s->fine = (int8_t)clamp(s->fine, -FINE_MAX, FINE_MAX);
    s->first = (uint8_t)clamp(s->first, 0, 2); s->even = s->even != 0;
    s->cycle = (uint8_t)clamp(s->cycle, CYCLE_LO, CYCLE_HI);
    for (i = 0; i < K_N; i++) s->k[i] = (int16_t)clamp(s->k[i], LO[i], HI[i]);
}

/* the song to the engine. again: the strings to let go (TP_LATER: more may follow), and start the round again */
static int32_t sa_note(void) { return KEY0 + 12 * cur.oct + cur.key; }
static void apply(uint32_t again)
{
    static const float RATIO[3] = {3.0f / 4.0f, 2.0f / 3.0f, 15.0f / 16.0f};
    uint32_t i;
    float sa = (float)cur.k[K_A4] * aj_exp2f((float)((sa_note() - 69) * 100 + cur.fine) * (1.0f / 1200.0f));
    if (again) tp_ctl.retune |= again;          /* first: what rings must not follow to the new pitch */
    tp.sa = sa;
    tp.first = sa * RATIO[cur.first] * aj_exp2f((float)cur.k[K_FINE1] * (1.0f / 1200.0f));
    for (i = 0; i < TP_STRINGS; i++) tp.level[i] = (float)cur.k[K_LV0 + i] * 0.01f;
    tp.cycle = (float)cur.cycle * 0.1f;
    tp.even = cur.even;
    tp.tone = (float)cur.k[K_TONE] * 0.01f;
    tp.jawari = (float)cur.k[K_JAWARI] * 0.01f;
    tp.sustain = (float)cur.k[K_SUSTAIN] * 0.01f;
    tp.reverb = (float)cur.k[K_REVERB] * 0.01f;
    tp.jiva = (float)cur.k[K_JIVA] * 0.01f;
    tp.human = (float)cur.k[K_HUMAN] * 0.01f;
}
static void touched(uint32_t again)
{
    apply(again);
    dirty = D_ALL;
    dirty_t = H->ms() | 1u;
}
static void song_load(uint32_t no)
{
    song_no = no;
    cur = bank.song[no];
    touched(15u | TP_LATER);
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
static char *tenths(char *p, int32_t v) { p = put(num(p, v / 10), "."); return num(p, v % 10); }
static char *cents(char *p, int32_t v) { if (v > 0) p = put(p, "+"); return num(p, v); }
static const char NOTE_NAME[12][3] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char FIRST_NAME[3][3] = {"PA", "MA", "NI"};

/* ---- the knobs */
typedef struct { char title[8]; uint8_t k; char label[4][8]; } page_t;
static const page_t PAGES[3] = {
    {"SOUND", K_TONE, {"TONE", "JAWARI", "SUSTAIN", "REVERB"}},
    {"STRINGS", K_LV0, {"1ST", "SA", "SA", "LOW SA"}},
    {"DETAIL", K_JIVA, {"JIVA", "HUMAN", "FINE 1", "A4"}},
};
static void turn(uint32_t knob, int32_t c)
{
    uint32_t k = PAGES[page].k + knob;
    cur.k[k] = (int16_t)clamp(cur.k[k] + c * (k == K_A4 || k == K_FINE1 ? 1 : 2), LO[k], HI[k]);
    touched(0);
}

/* ---- keys, buttons, encoders */
static void set_sa(int32_t key, int32_t oct)
{
    if (cur.key == key && cur.oct == oct) return;
    cur.key = (uint8_t)key; cur.oct = (int8_t)oct;
    touched(15);
}
static void set_on(uint32_t on) { tp_ctl.on = on; dirty |= D_HEAD | D_STRINGS; }
static void save_song(void)
{
    char t[20];
    song_t was = bank.song[song_no];
    bank.song[song_no] = cur;
    bank.magic = MAGIC;
    if (H->bank_save(&bank, sizeof bank)) { bank.song[song_no] = was; return; }     /* (the host says so) */
    num(put(t, "SAVED "), (int32_t)song_no + 1);
    say(t);
}
static void button(uint32_t id, uint32_t down)
{
    if (!down) {                                /* let go in time: what a tap does */
        if (id != hold_id) return;
        hold_id = NO_BTN;
        if (id == HB_BTN_SAVE) save_song();
        else page = PG_SOUND;                   /* HOME */
        dirty = D_ALL;
        return;
    }
    hold_id = NO_BTN;
    switch (id) {
    case HB_BTN_PLAY: set_on(!tp_ctl.on); break;
    case HB_BTN_SEL: cur.first = (uint8_t)((cur.first + 1u) % 3u); touched(1); break;
    case HB_BTN_SEQ: cur.even ^= 1u; say(cur.even ? "EVEN" : "1-1-1-2"); touched(0); break;
    case HB_BTN_OCT_DOWN: if (cur.oct > -1) set_sa(cur.key, cur.oct - 1); break;
    case HB_BTN_OCT_UP: if (cur.oct < 1) set_sa(cur.key, cur.oct + 1); break;
    case HB_BTN_ENV: page = PG_SOUND; break;
    case HB_BTN_EDIT: page = PG_STRINGS; break;
    case HB_BTN_GLO: page = PG_DETAIL; break;
    case HB_BTN_SAVE: case HB_BTN_HOME: hold_id = id; hold_t = H->ms(); break;
    default: return;
    }
    dirty |= D_KNOBS;
}
static void enc(uint32_t id, int32_t c)
{
    if (!c) return;
    if (id >= HB_ENC_KNOB1 && id <= HB_ENC_KNOB4) { turn(id - HB_ENC_KNOB1, c); return; }
    if (id == HB_ENC_SELECT) { cur.fine = (int8_t)clamp(cur.fine + c, -FINE_MAX, FINE_MAX); touched(0); }
    else if (id == HB_ENC_ALGORITHM) { cur.cycle = (uint8_t)clamp(cur.cycle - c, CYCLE_LO, CYCLE_HI); touched(0); }     /* to the right: faster */
    else if (id == HB_ENC_PRESETS) song_load((song_no + (c > 0 ? 1u : NSONG - 1u)) % NSONG);
}
static void ui(uint32_t ev, int32_t arg)
{
    uint32_t id = HB_EV_ID(ev);
    switch (HB_EV_KIND(ev)) {
    case HB_EV_BTN_DOWN: button(id, 1); break;
    case HB_EV_BTN_UP: button(id, 0); break;
    case HB_EV_ENC: enc(id, clamp(arg, -240, 240)); break;
    case HB_EV_KEY_DOWN: if (id < 27u) set_sa((int32_t)id, cur.oct); break;
    default: break;
    }
}

/* ---- MIDI, any channel but the drums': a note is the Sa, a program a song, the pedal switches it on and off */
static void midi_note(uint32_t n)
{
    int32_t k = (int32_t)n - KEY0, o = cur.oct;
    while (k < -12) k += 12;                    /* past what OCT reaches: the nearest one that is not */
    while (k > 38) k -= 12;
    while (k - 12 * o < 0) o--;
    while (k - 12 * o > 26) o++;
    set_sa(k - 12 * o, o);
}
static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (st >= 0xF0u || (st & 15u) == 9u) return;
    switch (st & 0xF0u) {
    case 0x90u: if (d2) midi_note(d1 & 127u); break;
    case 0xC0u: if (d1 < NSONG) song_load(d1); break;
    case 0xB0u:
        if (d1 == 64u) { if (d2 >= 64u && !pedal) set_on(!tp_ctl.on); pedal = d2 >= 64u; }
        else if (d1 == 120u || d1 == 123u) set_on(0);
        break;
    default: break;
    }
}
static void note(uint32_t ch, uint32_t n, uint32_t vel) { midi(0x90u | (ch & 15u), n, vel); }
static void cc(uint32_t ch, uint32_t n, uint32_t v) { midi(0xB0u | (ch & 15u), n, v); }

/* ---- the lights: 0 off, 2 dim (it does something), 1 lit (it is on). Of the keys only the Sa */
static uint8_t lit[48];                         /* what each shows, + 1 */
static void led(uint32_t id, uint32_t v)
{
    if (id < sizeof lit && lit[id] != v + 1u) { lit[id] = (uint8_t)(v + 1u); H->led(id, v); }
}
static void lights(void)
{
    uint32_t k;
    for (k = 0; k < 27u; k++) led(HB_LED_KEY(k), k == cur.key);
    led(HB_BTN_PLAY, tp_ctl.on ? 1u : 2u);
    led(HB_BTN_ENV, page == PG_SOUND ? 1u : 2u);
    led(HB_BTN_EDIT, page == PG_STRINGS ? 1u : 2u);
    led(HB_BTN_GLO, page == PG_DETAIL ? 1u : 2u);
    led(HB_BTN_SEQ, cur.even ? 1u : 2u);
    led(HB_BTN_OCT_DOWN, cur.oct < 0 ? 1u : 2u); led(HB_BTN_OCT_UP, cur.oct > 0 ? 1u : 2u);
    led(HB_BTN_SEL, 2); led(HB_BTN_SAVE, 2); led(HB_BTN_HOME, 2);
    led(HB_BTN_FX, 0); led(HB_BTN_LFO, 0); led(HB_BTN_ARP, 0); led(HB_BTN_REC, 0);
}

/* ---- the screen: 0 the head, 22 the Sa, 72 the first string, 102 the strings, 170 the knobs */
#define C_BG HB_RGB(8, 8, 12)
#define C_CELL HB_RGB(24, 24, 32)
#define C_LINE HB_RGB(56, 56, 72)
#define C_TEXT HB_RGB(236, 236, 236)
#define C_SOFT HB_RGB(140, 140, 156)
#define C_GOLD HB_RGB(255, 176, 64)
#define C_GOLD2 HB_RGB(150, 92, 30)
#define C_HOT HB_RGB(255, 236, 160)

static void right(int32_t x, int32_t y, const char *t, uint16_t c) { H->cv_text(x - H->text_w(0, t), y, 0, t, c); }

static void draw_head(void)
{
    char t[16];
    int32_t i;
    uint32_t on = tp_ctl.on;
    H->cv_begin(240, 22, C_BG);
    if (on) for (i = 0; i < 10; i++) H->cv_rect(6 + i, 5 + i / 2, 1, 10 - 2 * (i / 2), C_GOLD);
    else H->cv_rect(6, 5, 10, 10, C_SOFT);
    H->cv_text(22, 2, 0, on ? "ON" : "OFF", on ? C_GOLD : C_SOFT);
    put(tenths(t, cur.cycle), "s");
    H->cv_text(72, 2, 0, t, C_TEXT);
    num(put(t, "SONG "), (int32_t)song_no + 1);
    right(236, 2, t, C_TEXT);
    H->cv_blit(0, 0);
}
static void draw_sa(void)
{
    char t[16];
    int32_t n = sa_note();
    const char *name = NOTE_NAME[(uint32_t)n % 12u];
    H->cv_begin(240, 50, C_BG);
    H->cv_rect(3, 1, 234, 48, C_CELL);
    H->cv_text(12, 16, 0, "SA", C_GOLD);
    H->cv_text(46, 6, 1, name, C_TEXT);
    num(t, n / 12 - 1);
    H->cv_text(49 + H->text_w(1, name), 24, 0, t, C_SOFT);
    put(tenths(t, (int32_t)(tp.sa * 10.0f + 0.5f)), " Hz");
    right(230, 6, t, C_TEXT);
    cents(put(t, "FINE "), cur.fine);
    right(230, 26, t, cur.fine ? C_GOLD : C_SOFT);
    H->cv_blit(0, 22);
}
static void draw_first(void)
{
    int32_t i;
    H->cv_begin(240, 30, C_BG);
    H->cv_text(6, 7, 0, "1ST STRING", C_SOFT);
    for (i = 0; i < 3; i++) {
        int32_t x = 114 + i * 42;
        uint32_t on = (uint32_t)i == cur.first;
        H->cv_rect(x, 3, 38, 24, on ? C_GOLD : C_LINE);
        if (!on) H->cv_rect(x + 2, 5, 34, 20, C_BG);
        H->cv_text(x + (38 - H->text_w(0, FIRST_NAME[i])) / 2, 7, 0, FIRST_NAME[i], on ? C_BG : C_SOFT);
    }
    H->cv_blit(0, 72);
}
static struct { uint32_t count, t; float amp; } vis[TP_STRINGS];    /* what the screen makes of each string */
static uint32_t see(uint32_t now, uint32_t dt)  /* 1: something moves */
{
    uint32_t i, moves = 0;
    float die = aj_expf(-(float)dt * (tp_ctl.on ? 0.0005f : 0.004f));
    for (i = 0; i < TP_STRINGS; i++) {
        uint32_t c = tp_ctl.count[i];
        if (c != vis[i].count) { vis[i].count = c; vis[i].t = now; vis[i].amp = 0.4f + 0.6f * tp.level[i]; }
        else vis[i].amp *= die;
        if (vis[i].amp > 0.05f) moves = 1; else vis[i].amp = 0.0f;
    }
    return moves;
}
static void draw_strings(uint32_t now)
{
    int32_t i, k;
    H->cv_begin(240, 68, C_BG);
    for (k = 0; k < (int32_t)TP_STRINGS; k++) {
        int32_t y = 9 + k * 17;
        float a = vis[k].amp, s, c, ds, dc, step = 0.24f - 0.02f * (float)k;
        uint32_t hot = a > 0.0f && now - vis[k].t < 350u;
        uint16_t ink = hot ? C_HOT : a > 0.0f ? C_GOLD : C_SOFT;
        H->cv_text(6, y - 8, 0, k ? "SA" : FIRST_NAME[cur.first], ink);
        if (a <= 0.0f) { H->cv_rect(36, y, 198, 1, C_LINE); continue; }
        s = aj_sinf((float)(now % 6283u) * (0.017f + 0.002f * (float)k)); c = aj_sqrtf(1.0f - s * s);
        ds = aj_sinf(step); dc = aj_cosf(step);
        for (i = 0; i < 198; i++) {             /* a wave under the arch the string swings in */
            float x = (float)i * (1.0f / 99.0f) - 1.0f, e = a * 6.4f * (1.0f - x * x), z;
            int32_t h = (int32_t)(e + 0.5f), w = (int32_t)(e * s + 8.0f) - 8;
            if (h > 0) { H->cv_rect(36 + i, y - h, 1, 2 * h + 1, C_CELL); H->cv_rect(36 + i, y + w, 1, 2, ink); }
            else H->cv_rect(36 + i, y, 1, 1, C_GOLD2);
            z = s * dc + c * ds; c = c * dc - s * ds; s = z;
        }
        if (hot) H->cv_rect(235, y - 4, 4, 9, C_HOT);
    }
    H->cv_blit(0, 102);
}
static void value(char *t, uint32_t k)
{
    int32_t v = cur.k[k];
    if (k == K_TONE && (v == 0 || v == 100)) put(t, v ? "GENTS" : "LADIES");
    else if (k >= K_LV0 && k <= K_LV3 && !v) put(t, "OFF");
    else if (k == K_FINE1) cents(t, v);
    else num(t, v);
}
static void draw_knobs(void)
{
    const page_t *pg = &PAGES[page];
    uint32_t i;
    char t[24], *p;
    H->cv_begin(240, 70, C_BG);
    H->cv_text(4, 1, 0, pg->title, C_GOLD);
    t[0] = 0;
    if (msg_t) put(t, msg);
    else if (page == PG_DETAIL) {               /* 5.8 ms is all there is */
        p = num(put(t, "CPU "), (int32_t)(cpu0 * 100u / 139320u));
        if (tp_ctl.one_core) put(p, "% 1 CORE");
        else put(num(put(p, " + "), (int32_t)(cpu1 * 100u / 139320u)), "%");
    }
    right(236, 1, t, msg_t ? C_HOT : C_SOFT);
    for (i = 0; i < 4u; i++) {
        uint32_t k = pg->k + i;
        int32_t x = (int32_t)i * 60 + 3, w = (cur.k[k] - LO[k]) * 54 / (HI[k] - LO[k]);
        H->cv_text(x, 21, 0, pg->label[i], C_SOFT);
        value(t, k);
        H->cv_text(x, 39, 0, t, C_TEXT);
        H->cv_rect(x, 59, 54, 5, C_CELL);
        if (k == K_FINE1) H->cv_rect(x + (w < 27 ? w : 27), 59, w < 27 ? 28 - w : w - 26, 5, C_GOLD);
        else H->cv_rect(x, 59, w, 5, C_GOLD);
    }
    H->cv_blit(0, 170);
}

static void keep(void)                          /* the song as it stands, a while after the last change */
{
    live_rec.magic = MAGIC;
    live_rec.song_no = (uint8_t)song_no;
    live_rec.song = cur;
    H->save(&live_rec, sizeof live_rec);
    dirty_t = 0;
}
static void draw(uint32_t full)
{
    static uint32_t was_sec, was_vis, moving;
    uint32_t now = H->ms();
    if (full) {
        uint32_t i;
        for (i = 0; i < sizeof lit; i++) lit[i] = 0;
        H->fill(0, 0, 240, 240, C_BG);
        dirty = D_ALL;
    }
    hb_key0(H, KEY0 + 12 * cur.oct);
    if (hold_id == HB_BTN_SAVE && now - hold_t > 600u) { hold_id = NO_BTN; song_load(song_no); say("BACK TO SAVED"); }
    if (hold_id == HB_BTN_HOME && now - hold_t > 1200u) hold_id = NO_BTN;           /* on its way to the dock's list */
    if (msg_t && (int32_t)(now - msg_t) > 1200) { msg_t = 0; dirty |= D_KNOBS; }
    if (was_sec != now >> 9) {
        was_sec = now >> 9;
        cpu0 = tp_ctl.t_block; cpu1 = tp_ctl.t_core1;
        tp_ctl.t_block = tp_ctl.t_core1 = 0;
        if (page == PG_DETAIL) dirty |= D_KNOBS;
    }
    if (now - was_vis >= 60u) {                 /* the strings swing: 16 pictures a second */
        uint32_t m = see(now, now - was_vis);
        was_vis = now;
        if (m | moving) dirty |= D_STRINGS;     /* (once more when they come to rest) */
        moving = m;
    }
    if (dirty_t && (int32_t)(now - dirty_t) > 1500) keep();                         /* (signed: | 1 may be a ms ahead) */
    lights();
    if (dirty & D_SA) { dirty &= ~(uint32_t)D_SA; draw_sa(); }                      /* one part a pass: the keys come first */
    else if (dirty & D_FIRST) { dirty &= ~(uint32_t)D_FIRST; draw_first(); }
    else if (dirty & D_HEAD) { dirty &= ~(uint32_t)D_HEAD; draw_head(); }
    else if (dirty & D_KNOBS) { dirty &= ~(uint32_t)D_KNOBS; draw_knobs(); }
    else if (dirty & D_STRINGS) { dirty &= ~(uint32_t)D_STRINGS; draw_strings(now); }
}

/* ---- the module */
static int init(const hb_host_t *h)
{
    tp_core_t core = {0, 0, h->ticks};
    uint32_t i;
    H = h;
    if (HB_HOST_HAS(H, c1_wait)) { core.run = H->c1_run; core.wait = H->c1_wait; }
    if (H->bank_load(&bank, sizeof bank) || bank.magic != MAGIC)
        for (i = 0; i < NSONG; i++) song_factory(&bank.song[i], i);
    for (i = 0; i < NSONG; i++) song_clean(&bank.song[i]);
    if (H->load(&live_rec, sizeof live_rec) || live_rec.magic != MAGIC) { cur = bank.song[0]; song_no = 0; }
    else { cur = live_rec.song; song_no = live_rec.song_no % NSONG; }
    song_clean(&cur);
    apply(0);
    tp_engine_init(&core, H->rand() ^ H->ticks());
    H->log("tanpura: ready");
    return 0;
}
static void release(void)
{
    if (dirty_t) keep();
    tp_ctl.on = 0;
}
static void render(int32_t *out, uint32_t n) { tp_engine_render(out, n); }

HB_DESC = {HB_ABI, "TANPURA", init, release, note, cc, render, ui, draw, 0, 0, HB_F_SCREEN | HB_F_PANEL, midi};
