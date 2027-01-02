/* SPDX-License-Identifier: GPL-3.0-only */
/* Who plays what: the settings, the voices of the two parts, the loop, and a block of sound from it all. The DRONE part is
 * made on the second core when there is one, the MELODY and the space on the first. */
#include "lk_dsp.h"

lk_set_t lk;
lk_loop_t lk_loop, lk_loop_in;
lk_stat_t lk_stat;
volatile float lk_bend[LK_NPART], lk_wheel[LK_NPART];
part_t lk_w[LK_NPART];
voice_t lk_voice[NVOICE];
_Static_assert(NVOICE == LK_VOICES, "what the panel is told");
static lk_core_t core;

float lk_hz(float note) { return 440.0f * lk_exp2f((note - 69.0f) * (1.0f / 12.0f)); }

/* ---- the settings */
static const uint8_t DEF_I[LK_NINST][I_N] = {
    {16, 22, 10, 8, 14, 0, 0, 24},              /* TAPE WOW: TAPE TONE WOW AGE | SPREAD HALF PULL LEVEL */
    {18, 18, 0, 8, 14, 18, 16, 24},             /* BRIGHT SUSTAIN REPEAT DETUNE | KNOCK WIDTH TOUCH */
    {9, 0, 1, 10, 0, 8, 12, 24},                /* DRAWBAR PERC LESLIE DRIVE | SUB CLICK VIBRATO */
    {15, 8, 10, 16, 14, 12, 20, 24},            /* CUTOFF RESO CONTOUR WAVE | DETUNE SUB DECAY */
    {12, 20, 0, 16, 12, 0, 0, 24}};             /* VOWEL CHOIR SWELL MOVE | THROAT HARMONY GHOST */
static const uint8_t DEF_Q[LK_NPART][Q_N] = {
    {LK_CHOIR, 2, 24, 23, 0, 0, 6, 12, 10, 18, 20, 4, 20}, {LK_PIANO, 3, 0, 16, 0, 0, 0, 22, 5, 10, 14, 14, 24}};
static const uint8_t DEF_G[G_N] = {9, 0, 20, 14, 50, 12, 1, 0};
uint32_t lk_hi(uint32_t i, uint32_t k) { return i == LK_ORGAN && k == OR_LESLIE ? 2u : i == LK_TAPE && k == TP_HALF ? 1u : 32u; }
uint32_t lk_qhi(uint32_t q) { return q == Q_INST ? LK_NINST - 1u : q == Q_OCT ? 6u : q == Q_MONO ? 1u : 32u; }
uint32_t lk_ghi(uint32_t g)
{
    static const uint8_t HI[G_N] = {LK_SPACES - 1, LK_DARKS - 1, 32, 32, 100, 26, 15, 1};
    return HI[g];
}
void lk_defaults(lk_set_t *s)
{
    uint32_t p, i, k;
    for (p = 0; p < LK_NPART; p++) {
        for (k = 0; k < Q_N; k++) s->part[p].q[k] = DEF_Q[p][k];
        for (i = 0; i < LK_NINST; i++) for (k = 0; k < I_N; k++) s->part[p].i[i][k] = DEF_I[i][k];
    }
    s->part[LK_DRONE].i[LK_PIANO][PN_REPEAT] = 13; s->part[LK_DRONE].i[LK_PIANO][PN_SUSTAIN] = 24; s->part[LK_DRONE].i[LK_PIANO][I_LEVEL] = 32;      /* (or it dies) */
    s->part[LK_MELODY].i[LK_ORGAN][OR_PERC] = 18;
    s->part[LK_MELODY].i[LK_MOOG][MG_CUTOFF] = 18;
    s->part[LK_MELODY].i[LK_TAPE][TP_BLEND] = 4;
    for (k = 0; k < G_N; k++) s->g[k] = DEF_G[k];
}
void lk_clean(lk_set_t *s)
{
    uint32_t p, i, k;
    for (p = 0; p < LK_NPART; p++) {
        for (k = 0; k < Q_N; k++) if (s->part[p].q[k] > lk_qhi(k)) s->part[p].q[k] = DEF_Q[p][k];
        for (i = 0; i < LK_NINST; i++) for (k = 0; k < I_N; k++) if (s->part[p].i[i][k] > lk_hi(i, k)) s->part[p].i[i][k] = DEF_I[i][k];
    }
    for (k = 0; k < G_N; k++) if (s->g[k] > lk_ghi(k)) s->g[k] = DEF_G[k];
}

/* ---- word from the main loop: a ring, one writer and one reader */
#define NRING 256u
static volatile uint32_t ring[NRING], rin, rout;
static void tell(uint32_t x) { uint32_t i = rin; if (i - rout < NRING) { ring[i % NRING] = x; rin = i + 1u; } }
void lk_on(uint32_t part, uint32_t inst, uint32_t note, uint32_t vel) { tell(1u << 28 | part << 27 | inst << 24 | (note & 127u) << 8 | (vel & 127u)); }
void lk_off(uint32_t part, uint32_t inst, uint32_t note) { tell(2u << 28 | part << 27 | inst << 24 | (note & 127u) << 8); }
void lk_cmd(uint32_t what, uint32_t arg) { tell(3u << 28 | what << 16 | (arg & 0xFFFFu)); }
uint32_t lk_idle(void) { return rin == rout; }

/* ---- the voices */
static uint32_t clock_, places, frozen, slow, last_note;
static volatile uint32_t hush;
static float duck = 1.0f;
static uint32_t first(uint32_t part) { return part ? NV_DRONE : 0u; }
static uint32_t past(uint32_t part) { return part ? NVOICE : NV_DRONE; }

/* What a voice costs, in thousandths of a block (fm1-live with FM1_STRICT=1), what a part with the instrument costs beside
 * them (the transforms, the organ's cabinet), a part with nothing, and the effects. What is over room() goes, the faintest
 * first; with one core for both parts there is less. How much slower than that an FM-1 is, `real` learns from its clock:
 * it should go without a voice, not without a block (64 late ones in a row, and the host stops the module) */
static const uint8_t COST[LK_NINST] = {46, 13, 15, 58, 12};
static const uint8_t BASE[LK_NINST] = {5, 70, 70, 0, 85};
#define IDLE_COST 14u
#define FX_COST 160u
#define PER_MILLE (1000.0f / 139320.0f)         /* of a block, a tick */
static float real = 1.0f;
static uint32_t late;
static uint32_t room(void)
{
    if (lk_stat.one_core) return (uint32_t)lk_clampf((850.0f / real - (float)FX_COST) * 0.5f, 100.0f, 340.0f);
    return (uint32_t)lk_clampf(780.0f / real - (float)FX_COST, 150.0f, 560.0f);
}
static uint32_t load(uint32_t part)             /* what its voices should take */
{
    uint32_t i, sum = IDLE_COST, kinds = 0;
    for (i = first(part); i < past(part); i++) if (lk_voice[i].on) { sum += COST[lk_voice[i].inst]; kinds |= 1u << lk_voice[i].inst; }
    for (i = 0; i < LK_NINST; i++) if (kinds >> i & 1u) sum += BASE[i];
    return sum;
}

static void start(voice_t *v, uint32_t part, uint32_t inst, uint32_t note, uint32_t vel, uint32_t loop, uint32_t left)
{
    part_t *w = &lk_w[part];
    float x = (float)vel * (1.0f / 127.0f);
    v->inst = (uint8_t)inst; v->note = (uint8_t)note; v->vel = (uint8_t)vel; v->loop = (uint8_t)loop; v->left = left;
    v->gate = 1; v->mute = v->pend = v->held = 0; v->age = clock_++;
    v->e = v->amp = v->gl = v->gr = 0.0f;
    v->glide = 0.0f; v->was = 1.0f; v->pit = -1.0f;
    if (part && lk.part[part].q[Q_GLIDE] && last_note && !loop) v->glide = (float)((int32_t)last_note - (int32_t)note);
    if (part && !loop) last_note = note;
    v->lp = 0.0f; v->lr = 0.75f + 0.5f * (0.5f + 0.5f * rndf(w));
    v->dr = v->drt = rndf(w) * 0.5f;
    places++;
    v->px = 2.0f * turn1((float)(places & 255u) * 0.618034f + 0.382f) - 1.0f;
    v->v = x;
    switch (inst) {
    case LK_TAPE: lk_tape_on(w, v); break;
    case LK_PIANO: v->v = 1.0f - (float)lk.part[part].i[LK_PIANO][PN_TOUCH] * (1.0f / 24.0f) * (1.0f - x); v->v = lk_maxf(v->v, 0.2f); lk_piano_on(w, v, v->v); break;
    case LK_ORGAN: v->u.o.perc = 1.0f; v->u.o.click = 1.0f; break;
    case LK_MOOG: lk_moog_on(w, v, 0); break;
    default: lk_choir_on(w, v); break;
    }
    v->on = 1;
}
static voice_t *victim(uint32_t part)           /* who goes first: let go and faint, then the loop's, then the oldest */
{
    uint32_t i;
    voice_t *b = 0;
    float s, m = 1e9f;
    for (i = first(part); i < past(part); i++) {
        voice_t *v = &lk_voice[i];
        if (!v->on || v->mute) continue;
        s = !v->gate ? v->amp : v->loop ? 2.0f : 3.0f;
        s += 0.5f / (1.0f + (float)(clock_ - v->age));
        if (s < m) { m = s; b = v; }
    }
    return b;
}
static void begin(uint32_t part, uint32_t inst, uint32_t note, uint32_t vel, uint32_t loop, uint32_t left)
{
    uint32_t i, sum = IDLE_COST + COST[inst], kinds = 1u << inst, most = room();
    voice_t *v, *free_ = 0;
    for (i = first(part); i < past(part); i++) {
        v = &lk_voice[i];
        if (!v->on) { if (!free_) free_ = v; }
        else if (!v->mute || v->pend) { uint32_t in = v->mute ? v->pinst : v->inst; sum += COST[in]; kinds |= 1u << in; }
    }
    for (i = 0; i < LK_NINST; i++) if (kinds >> i & 1u) sum += BASE[i];
    while (sum > most && (v = victim(part)) != 0) {
        sum -= COST[v->inst];
        v->mute = 1; v->pend = 0;
        if (!free_) break;
    }
    if (free_) { start(free_, part, inst, note, vel, loop, left); return; }
    for (i = first(part), v = 0; i < past(part); i++) if (lk_voice[i].mute && !lk_voice[i].pend) v = &lk_voice[i];
    if (!v) v = victim(part);
    if (!v) return;
    v->mute = 1; v->pend = (uint8_t)(note + 1u); v->pinst = (uint8_t)inst; v->pvel = (uint8_t)vel; v->ploop = (uint8_t)loop; v->pleft = left;
}
static void let_go(uint32_t part, uint32_t inst, uint32_t note, uint32_t loop, uint32_t any)   /* any: whatever its note */
{
    uint32_t i;
    for (i = first(part); i < past(part); i++) {
        voice_t *v = &lk_voice[i];
        if (v->on && v->pend && v->ploop == loop && (any || (v->pend == note + 1u && (v->pinst == inst || inst == LK_ANY)))) v->pend = 0;
        if (v->on && v->gate && v->loop == loop && (any || (v->note == note && (v->inst == inst || inst == LK_ANY)))) v->gate = 0;
    }
}

/* ---- the loop: what the keys did, in blocks. A note of DRONE's that is latched while it takes them is the loop's once that is over */
#define NOPEN 20u
static struct { uint8_t on, part, note, inst, at; } open_[NOPEN];       /* keys down (or latched) while it takes them, and which of its notes they are */
static void layer(void)
{
    lk_loop_t *l = &lk_loop;
    if (l->layers && l->top[l->layers - 1u] == l->n) return;    /* (the last one is still empty) */
    if (l->layers == LK_NLAYER) {
        /* Keep the newest undo boundaries, merging the oldest two passes. */
        for (uint32_t i = 1; i + 1u < LK_NLAYER; i++)
            l->top[i] = l->top[i + 1u];
        l->layers--;
    }
    l->top[l->layers++] = l->n;
}
static void roll(void)
{
    lk_stat.loop = LK_REC; lk_stat.pos = 0;
    lk_loop.n = lk_loop.layers = 0; lk_loop.len = 0;
    layer();
}
static void shut(uint32_t k, uint32_t pos)      /* one of open_: its length is known */
{
    lk_note_t *t = &lk_loop.note[open_[k].at];
    uint32_t n = pos >= t->at ? pos - t->at : pos + lk_loop.len - t->at;
    t->len = (uint16_t)(n ? n : lk_loop.len && open_[k].part ? lk_loop.len - 1u : 1u);
    open_[k].on = 0;
}
static void hand(uint32_t k, uint32_t len, uint32_t left)       /* a latched note becomes the loop's, and goes on sounding for left */
{
    uint32_t i, in = open_[k].inst, n = open_[k].note;
    lk_loop.note[open_[k].at].len = (uint16_t)len;
    open_[k].on = 0;
    for (i = 0; i < NV_DRONE; i++) {
        voice_t *v = &lk_voice[i];
        if (!v->on) continue;
        if (v->pend == n + 1u && v->pinst == in && !v->ploop) { v->ploop = 1; v->pleft = left; }
        else if (v->gate && !v->mute && !v->loop && v->note == n && v->inst == in) { v->loop = 1; v->left = left; }
    }
    lk_stat.handed++;
}
static void shut_part(uint32_t part, uint32_t pos) { uint32_t k; for (k = 0; k < NOPEN; k++) if (open_[k].on && open_[k].part == part) shut(k, pos); }
static void took(uint32_t part, uint32_t inst, uint32_t note, uint32_t vel)
{
    lk_loop_t *l = &lk_loop;
    uint32_t k, st = lk_stat.loop;
    if (st == LK_ARMED) { roll(); st = LK_REC; }
    if (st != LK_REC && st != LK_DUB) return;
    if (l->n >= LK_NLOOP) { lk_stat.full++; return; }
    l->note[l->n].at = (uint16_t)lk_stat.pos; l->note[l->n].len = 0;
    l->note[l->n].note = (uint8_t)(note | (part ? 0u : LK_BED)); l->note[l->n].what = (uint8_t)(inst << 5 | vel >> 2);
    for (k = 0; k < NOPEN && open_[k].on; k++) {}
    if (k == NOPEN) l->note[l->n].len = 20;
    else { open_[k].on = 1; open_[k].part = (uint8_t)part; open_[k].note = (uint8_t)note; open_[k].inst = (uint8_t)inst; open_[k].at = l->n; }
    l->n++;
}
static void took_off(uint32_t part, uint32_t inst, uint32_t note)
{
    lk_loop_t *l = &lk_loop;
    uint32_t k, n = 0, st = lk_stat.loop;
    for (k = 0; k < NOPEN; k++) if (open_[k].on && open_[k].part == part && open_[k].note == note && (open_[k].inst == inst || inst == LK_ANY)) { shut(k, lk_stat.pos); n++; }
    /* latched before it began, and let go now: each time round it is there from the start until here */
    if (part || n || (st != LK_REC && st != LK_DUB) || !lk_stat.pos || l->n >= LK_NLOOP || !lk_holds(inst, note)) return;
    for (k = 0; k < NV_DRONE; k++) if (lk_voice[k].on && lk_voice[k].note == note && lk_voice[k].inst == inst) n = lk_voice[k].vel;
    l->note[l->n].at = 0; l->note[l->n].len = (uint16_t)lk_stat.pos;
    l->note[l->n].note = (uint8_t)(note | LK_BED); l->note[l->n++].what = (uint8_t)(inst << 5 | n >> 2);
}
static void loop_on(const lk_note_t *t, uint32_t left)
{
    uint32_t i, in = t->what >> 5, n = t->note & 127u;
    if (in >= LK_NINST) return;
    if (t->note & LK_BED) for (i = 0; i < NV_DRONE; i++) {      /* it sounds still: it just goes on */
        voice_t *v = &lk_voice[i];
        if (v->on && v->gate && !v->mute && v->loop && v->note == n && v->inst == in) { if (v->left < left) v->left = left; return; }
    }
    begin(t->note & LK_BED ? LK_DRONE : LK_MELODY, in, n, (t->what & 31u) * 4u + 2u, 1, left);
}
static void loop_quiet(void) { let_go(LK_MELODY, 0, 0, 1, 1); let_go(LK_DRONE, 0, 0, 1, 1); }
static void loop_state(uint32_t st)
{
    uint32_t was = lk_stat.loop, k, len;
    if (was == LK_REC) {                        /* it is as long as this */
        len = lk_stat.pos < 20u ? 20u : lk_stat.pos;
        lk_loop.len = (uint16_t)len;
        shut_part(LK_MELODY, len);
        for (k = 0; k < NOPEN; k++) if (open_[k].on) {          /* latched at the start: all the way round. Later: until the start comes back */
            uint32_t at = lk_loop.note[open_[k].at].at;
            if (at < 172u && at < len / 4u) hand(k, len, at); else hand(k, at < len ? len - at : 1u, 0);
        }
        lk_stat.pos = len - 1u;                 /* (the next tick is its first) */
        if (!lk_loop.n) st = LK_EMPTY;
    } else if (was == LK_DUB) {
        shut_part(LK_MELODY, lk_stat.pos);
        for (k = 0; k < NOPEN; k++) if (open_[k].on) hand(k, lk_loop.len, lk_loop.len);
    }
    if (was == LK_STOP && (st == LK_PLAY || st == LK_DUB)) {
        lk_stat.pos = lk_loop.len - 1u;
        for (k = 0; k < lk_loop.n; k++) {       /* the bed that reaches over the end is there at once */
            const lk_note_t *t = &lk_loop.note[k];
            if (t->note & LK_BED && t->at && t->at < lk_loop.len && (uint32_t)t->at + t->len > lk_loop.len) loop_on(t, (uint32_t)t->at + t->len - lk_loop.len);
        }
    }
    if (st == LK_DUB) layer();
    if (st == LK_STOP || st == LK_EMPTY || st == LK_ARMED) { loop_quiet(); lk_stat.pos = 0; }
    lk_stat.loop = st;
}
static void loop_tick(void)
{
    lk_loop_t *l = &lk_loop;
    uint32_t i, st = lk_stat.loop, pos = lk_stat.pos + 1u;
    if (st == LK_REC) {
        lk_stat.pos = pos;
        if (pos >= LK_LOOP_MAX) loop_state(LK_PLAY);
        return;
    }
    if ((st != LK_PLAY && st != LK_DUB) || !l->len) return;
    if (pos >= l->len) { pos = 0; if (st == LK_DUB) layer(); }
    for (i = 0; i < NOPEN; i++)                 /* (held all the way round) */
        if (open_[i].on && l->note[open_[i].at].at == pos) {
            if (open_[i].part) { l->note[open_[i].at].len = (uint16_t)(l->len - 1u); open_[i].on = 0; } else hand(i, l->len, l->len);
        }
    lk_stat.pos = pos;
    for (i = 0; i < l->n; i++) if (l->note[i].at == pos && l->note[i].len) loop_on(&l->note[i], l->note[i].len);
}

/* ---- the keys: what MONO makes of them */
static struct { uint8_t note, inst, vel; } held[10];
static uint32_t nheld;
static void played(uint32_t part, uint32_t inst, uint32_t note, uint32_t vel)
{
    uint32_t i;
    if (part == LK_MELODY && lk.part[part].q[Q_MONO]) {
        for (i = NV_DRONE; i < NVOICE; i++) {
            voice_t *v = &lk_voice[i];
            if (!v->on || !v->gate || v->loop || v->mute) continue;
            if (v->inst == inst && (inst == LK_MOOG || inst == LK_TAPE || inst == LK_CHOIR)) {  /* tied: it goes there */
                v->glide = lk.part[part].q[Q_GLIDE] ? v->glide + (float)((int32_t)v->note - (int32_t)note) : 0.0f;
                v->note = (uint8_t)note; last_note = note;
                if (inst == LK_MOOG) lk_moog_on(&lk_w[part], v, 1);
                for (uint32_t j = i + 1u; j < NVOICE; j++)
                    if (!lk_voice[j].loop) lk_voice[j].gate = 0;
                return;
            }
            v->gate = 0;
        }
    }
    begin(part, inst, note, vel, 0, 0);
}
static void key_on(uint32_t part, uint32_t inst, uint32_t note, uint32_t vel)
{
    took(part, inst, note, vel);
    if (part == LK_MELODY) {
        uint32_t i, n = 0;
        for (i = 0; i < nheld; i++) if (held[i].note != note) held[n++] = held[i];
        if (n == 10u) { for (i = 1; i < 10u; i++) held[i - 1u] = held[i]; n = 9; }
        held[n].note = (uint8_t)note; held[n].inst = (uint8_t)inst; held[n].vel = (uint8_t)vel;
        nheld = n + 1u;
    }
    let_go(part, inst, note, 0, 0);             /* (the same key again) */
    played(part, inst, note, vel);
}
static void key_off(uint32_t part, uint32_t inst, uint32_t note)
{
    took_off(part, inst, note);
    if (part == LK_MELODY) {
        uint32_t i, n = 0, top = nheld && held[nheld - 1u].note == note;
        for (i = 0; i < nheld; i++) if (held[i].note != note) held[n++] = held[i];
        nheld = n;
        if (lk.part[part].q[Q_MONO] && n) {     /* back to the key still down */
            /* A POLY voice can still be gated when MONO is enabled mid-chord. */
            if (!top) let_go(part, inst, note, 0, 0);
            if (top) played(part, held[n - 1u].inst, held[n - 1u].note, held[n - 1u].vel);
            return;
        }
    }
    let_go(part, inst, note, 0, 0);
}
static void command(uint32_t what, uint32_t arg)
{
    uint32_t st = lk_stat.loop, i;
    switch (what) {
    case LKC_REC:
        if (arg && (st == LK_EMPTY || st == LK_ARMED)) roll();
        else loop_state(st == LK_EMPTY ? LK_ARMED : st == LK_ARMED ? LK_EMPTY : st == LK_DUB ? LK_PLAY : LK_DUB);
        break;
    case LKC_PLAY:
        if (st == LK_ARMED || st == LK_EMPTY) loop_state(LK_EMPTY);
        else loop_state(st == LK_STOP || st == LK_REC ? LK_PLAY : LK_STOP);
        break;
    case LKC_STOP: if (st == LK_PLAY || st == LK_DUB || st == LK_REC) { if (st == LK_REC) loop_state(LK_PLAY); loop_state(LK_STOP); } break;
    case LKC_UNDO: {
        lk_loop_t *l = &lk_loop;
        if (st == LK_REC) {
            for (i = 0; i < NOPEN; i++) open_[i].on = 0;
            loop_state(LK_EMPTY); l->n = l->layers = 0; l->len = 0; lk_stat.loop = LK_ARMED; break; }
        while (l->layers) { uint32_t n = l->top[--l->layers]; if (n < l->n) { l->n = (uint8_t)n; break; } }
        for (i = 0; i < NOPEN; i++)
            if (open_[i].at >= l->n) open_[i].on = 0;
        let_go(LK_MELODY, 0, 0, 1, 1);
        for (i = 0; i < NV_DRONE; i++) {        /* of the bed only what is not in it any more */
            uint32_t k;
            for (k = 0; k < l->n && (l->note[k].note != (lk_voice[i].note | LK_BED) || l->note[k].what >> 5 != lk_voice[i].inst); k++) {}
            if (lk_voice[i].on && lk_voice[i].loop && k == l->n) lk_voice[i].gate = 0;
            if (lk_voice[i].on && lk_voice[i].pend && lk_voice[i].ploop) lk_voice[i].pend = 0;
        }
        if (!l->n) { l->layers = 0; l->len = 0; lk_stat.loop = LK_EMPTY; lk_stat.pos = 0; }
        else if (st == LK_DUB) layer();
        break;
    }
    case LKC_CLEAR:
        for (i = 0; i < NOPEN; i++) open_[i].on = 0;
        lk_stat.loop = LK_STOP; loop_state(LK_EMPTY);
        lk_loop.n = lk_loop.layers = 0; lk_loop.len = 0;
        break;
    case LKC_LOAD:
        for (i = 0; i < NOPEN; i++) open_[i].on = 0;
        lk_stat.loop = LK_STOP; loop_state(LK_EMPTY);
        lk_loop = lk_loop_in;
        if (lk_loop.n > LK_NLOOP || lk_loop.layers > LK_NLAYER || lk_loop.len > LK_LOOP_MAX || (lk_loop.n && lk_loop.len < 20u)) lk_loop.n = 0;
        if (!lk_loop.n) { lk_loop.layers = 0; lk_loop.len = 0; break; }
        lk_stat.loop = LK_STOP;
        if (arg) loop_state(LK_PLAY);
        break;
    case LKC_FREEZE: frozen = arg; break;
    case LKC_SLOW: slow = arg; break;
    case LKC_HUSH: hush = arg; break;
    case LKC_OFF: {
        uint32_t p = arg & 1u;
        let_go(p, 0, 0, 0, 1);
        if (p) { nheld = 0; if (st == LK_REC || st == LK_DUB) shut_part(LK_MELODY, lk_stat.pos); }
        for (i = first(p); i < past(p) && arg & 2u; i++) if (lk_voice[i].on) { lk_voice[i].mute = 1; lk_voice[i].pend = 0; }
        break;
    }
    default: break;
    }
}

/* ---- a part's block */
static const float CAL[LK_NINST] = {0.72f, 0.165f, 0.062f, 0.40f, 0.155f};
static void part_run(uint32_t pi)
{
    part_t *w = &lk_w[pi];
    const lk_part_t *set = &lk.part[pi];
    float ka, kr, kg, lfo, rate, drift, pan, sum = 0.0f, tune = ((float)lk.g[G_TUNE] - 50.0f) * 0.01f, k = slow ? 0.008f : 0.09f, lev0 = w->gain, lev, sp, ec;
    uint32_t i, j, used = 0;
    for (i = 0; i < 2u * H; i++) w->h[i] = 0.0f;
    for (i = 0; i < 2u * BLK; i++) w->f[i] = 0.0f;
    w->moog = 0;
    for (i = 0; i < LK_NINST; i++) for (j = 0; j < I_N; j++) w->s[i][j] += ((float)set->i[i][j] - w->s[i][j]) * k;
    for (i = 0; i < Q_N; i++) w->q[i] += ((float)set->q[i] - w->q[i]) * k;
    w->s[LK_ORGAN][OR_LESLIE] = (float)set->i[LK_ORGAN][OR_LESLIE]; w->s[LK_TAPE][TP_HALF] = (float)set->i[LK_TAPE][TP_HALF];  /* (switches) */
    w->bend += (lk_bend[pi] - w->bend) * 0.3f;
    w->atk = 0.004f * lk_exp2f(w->q[Q_ATTACK] * (11.3f / 32.0f));
    ka = 1.0f - lk_expf(-1.61f / (w->atk * BLKS));
    kr = lk_expf(-3.0f / (0.03f * lk_exp2f(w->q[Q_RELEASE] * (9.5f / 32.0f)) * BLKS));
    kg = set->q[Q_GLIDE] ? lk_expf(-1.0f / (0.006f * lk_exp2f(w->q[Q_GLIDE] * (7.0f / 32.0f)) * BLKS)) : 0.0f;
    lfo = w->q[Q_LFO] * (1.0f / 32.0f);
    rate = (pi ? 1.5f * lk_exp2f(w->q[Q_RATE] * (2.6f / 32.0f)) : 0.015f * lk_exp2f(w->q[Q_RATE] * (7.0f / 32.0f))) / BLKS;
    if (pi) { lfo = lfo * lfo + 0.35f * lk_wheel[pi]; }
    drift = w->q[Q_DRIFT] * (1.0f / 32.0f); drift *= drift * 0.4f;
    pan = w->q[Q_PAN] * (1.0f / 32.0f);
    lk_spec_clear(w);
    for (i = first(pi); i < past(pi); i++) if (lk_voice[i].on) used |= 1u << lk_voice[i].inst;
    if (used >> LK_CHOIR & 1u) lk_choir_part(w); else w->ready = 0;
    if (used >> LK_TAPE & 1u) { lk_tape_motor(w); w->hiss = 1.0f; }
    for (i = first(pi); i < past(pi); i++) {
        voice_t *v = &lk_voice[i];
        float g, gl, gr, pit, p, c, s;
        uint32_t in = v->inst;
        if (!v->on) continue;
        if (v->loop && v->gate && !v->left--) { v->gate = 0; v->left = 0; }
        if (v->gate) {
            v->e += (1.25f - v->e) * ka;
            if (v->e > 1.0f || (in == LK_PIANO && set->q[Q_ATTACK] < 4u)) v->e = 1.0f;
            v->amp = v->e * v->e * (3.0f - 2.0f * v->e);
        } else v->amp *= kr;
        sum += v->amp * v->amp;
        v->lp = turn1(v->lp + rate * (pi ? 1.0f : v->lr));
        cis(v->lp, &c, &s);
        g = v->mute ? 0.0f : v->amp;
        pit = (float)v->note + tune + w->bend;
        if (v->held < 200u) v->held++;
        if (pi) pit += lfo * lk_clampf((float)v->held * 0.008f - 0.4f, 0.0f, 1.0f) * s;
        else g *= 1.0f - lfo * (0.5f - 0.5f * c);
        if (!(rnd(w) & 127u)) v->drt = rndf(w);
        v->dr += (v->drt - v->dr) * 0.0105f;
        pit += v->dr * drift;
        if (v->glide != 0.0f) { v->glide *= kg; if (lk_absf(v->glide) < 0.002f) v->glide = 0.0f; pit += v->glide; }
        v->was = v->pit < 0.0f ? 1.0f : lk_exp2f((v->pit - pit) * (1.0f / 12.0f));
        v->pit = pit;
        p = pan * (v->px * 0.8f + 0.2f * s);
        g *= CAL[in] * w->norm * w->s[in][I_LEVEL] * w->s[in][I_LEVEL] * (1.0f / 576.0f);
        if (in == LK_TAPE || in == LK_CHOIR) g *= 0.55f + 0.45f * v->v;
        else if (in == LK_MOOG) g *= 0.4f + 0.6f * v->v;
        cis(0.125f + 0.125f * p, &c, &s);
        gl = g * c * 1.41421f; gr = g * s * 1.41421f;
        switch (in) {
        case LK_TAPE: lk_tape(w, v, v->gl, gl, v->gr, gr); break;
        case LK_PIANO: lk_piano(w, v, gl, gr, !pi); break;
        case LK_ORGAN: lk_organ_voice(w, v, v->mute ? 0.0f : v->amp); break;
        case LK_MOOG: lk_moog(w, v, v->gl, gl, v->gr, gr); break;
        default: lk_choir(w, v, gl, gr); break;
        }
        v->gl = gl; v->gr = gr;
    }
    lk_frame(w, 0, used & (1u << LK_CHOIR | 1u << LK_PIANO));
    if (used >> LK_ORGAN & 1u) { lk_spec_clear(w); lk_organ_part(w); w->cab = 40; }
    if (w->cab) {
        w->cab--;
        lk_frame(w, 1, used >> LK_ORGAN & 1u);
        lk_organ_cab(w, CAL[LK_ORGAN] * w->s[LK_ORGAN][I_LEVEL] * w->s[LK_ORGAN][I_LEVEL] * (1.0f / 576.0f), w->norm);
    }
    if (used >> LK_TAPE & 1u) w->tapes = 60;
    if (w->tapes) { w->tapes--; lk_tape_part(w); }
    for (i = first(pi); i < past(pi); i++) {    /* who has ended, and who waited for a place */
        voice_t *v = &lk_voice[i];
        if (!v->on) continue;
        if (v->mute) {
            v->on = 0;
            if (v->pend) start(v, pi, v->pinst, v->pend - 1u, v->pvel, v->ploop, v->pleft);
        } else if (!v->gate && v->amp < 6e-5f) v->on = 0;
    }
    /* a chord is louder than a note, but not as much as its notes together */
    sum = sum > 1.0f ? lk_exp2f(lk_log2f(sum) * (pi ? -0.22f : -0.38f)) : 1.0f;
    w->norm += (sum - w->norm) * 0.06f;
    lev = w->q[Q_LEVEL] * w->q[Q_LEVEL] * (1.0f / 576.0f);
    w->gain = lev;
    sp = w->q[Q_SPACE] * w->q[Q_SPACE] * (1.0f / 576.0f); ec = w->q[Q_ECHO] * w->q[Q_ECHO] * (1.0f / 1024.0f);
    lev = (lev - lev0) * (1.0f / (float)H);
    for (i = 0; i < H; i++) {
        float l, r;
        lev0 += lev;
        l = w->h[2u * i] *= lev0; r = w->h[2u * i + 1u] *= lev0;
        if (w->moog) {
            float *f = w->f + 4u * i;
            f[0] *= lev0; f[1] *= lev0; f[2] *= lev0; f[3] *= lev0;
            l += 0.5f * (f[0] + f[2]); r += 0.5f * (f[1] + f[3]);
        }
        w->rv[2u * i] = l * sp; w->rv[2u * i + 1u] = r * sp;
        w->ec[i] = 0.5f * (l + r) * ec;
    }
}
static void drone_job(uint32_t arg)
{
    uint32_t t = core.ticks();
    part_run(arg);
    lk_stat.t_drone = core.ticks() - t;
}

static void learn(uint32_t ticks, uint32_t should)      /* (of little it learns only that it is not so slow) */
{
    float r = (float)ticks * PER_MILLE / (float)should;
    if (should > 60u && (r < real || should > 250u)) real = lk_clampf(real + (r - real) * (r > real ? 0.02f : 0.003f), 1.0f, 2.5f);
}
static void pace(uint32_t c0, uint32_t c1)      /* a block is done: its time, against what the two parts should have taken */
{
    uint32_t part = lk_stat.one_core ? c1 > c0 : (float)lk_stat.t_wait * PER_MILLE < 15.0f;     /* the later one */
    if (lk_stat.one_core) learn(lk_stat.t_all, c0 + c1 + FX_COST);
    else { learn(lk_stat.t_drone, c0); learn(lk_stat.t_all - lk_stat.t_wait, c1 + FX_COST); }
    if ((float)lk_stat.t_all * PER_MILLE < 880.0f) late = 0;
    else if (++late == 4u) {                    /* and if that was not enough */
        voice_t *v = victim(part);
        late = 0;
        if (!v) v = victim(part ^ 1u);
        if (v) { v->mute = 1; v->pend = 0; }
    }
}

void lk_engine_render(int32_t *out, uint32_t n)
{
    uint32_t t0 = core.ticks(), t1, d, c0, c1;
    float d0 = duck;
    if (n != BLK) return;
    while (rout != rin) {
        uint32_t x = ring[rout % NRING], part = x >> 27 & 1u, inst = x >> 24 & 7u, note = x >> 8 & 127u;
        rout++;
        if (x >> 28 == 3u) command(x >> 16 & 255u, x & 0xFFFFu);
        else if (x >> 28 == 2u) key_off(part, inst, note);
        else if (inst < LK_NINST) key_on(part, inst, note, x & 127u);
    }
    loop_tick();
    if (slow) slow--;
    c0 = load(LK_DRONE); c1 = load(LK_MELODY);
    if (core.run && core.run(drone_job, LK_DRONE)) {
        part_run(LK_MELODY);
        t1 = core.ticks();
        if (core.wait()) { part_run(LK_DRONE); lk_stat.one_core = 1; } else lk_stat.one_core = 0;
        lk_stat.t_wait = core.ticks() - t1;
    } else {
        drone_job(LK_DRONE);
        part_run(LK_MELODY);
        lk_stat.one_core = 1;
    }
    duck += ((hush ? 0.0f : 1.0f) - duck) * (hush ? 0.6f : 0.15f);
    if (hush && duck < 0.002f) duck = 0.0f;
    lk_fx(out, frozen, d0, duck);
    d = core.ticks() - t0;
    lk_stat.t_all = d;
    if (d > lk_stat.t_max) lk_stat.t_max = d;
    pace(c0, c1);
}

/* ---- for the panel */
uint32_t lk_view(uint32_t i, lk_view_t *o)
{
    const voice_t *v = &lk_voice[i];
    if (!v->on) return 0;
    o->part = i >= NV_DRONE; o->inst = v->inst; o->note = v->note; o->loop = v->loop; o->gate = v->gate;
    o->amp = v->amp;
    if (v->inst == LK_PIANO) {                  /* (its strings die by themselves) */
        float a = lk_absf(v->u.p.q[1][0]) + lk_absf(v->u.p.q[1][1]), b = lk_absf(v->u.p.q[1][2]) + lk_absf(v->u.p.q[1][3]);
        o->amp *= lk_minf(1.0f, lk_maxf(a, b));
    }
    return 1;
}
uint32_t lk_holds(uint32_t inst, uint32_t note)
{
    uint32_t i;
    for (i = 0; i < NV_DRONE; i++) {
        const voice_t *v = &lk_voice[i];
        if (v->on && ((v->gate && !v->mute && !v->loop && v->note == note && v->inst == inst) || (v->pend == note + 1u && v->pinst == inst && !v->ploop))) return 1;
    }
    return 0;
}
uint32_t lk_sounding(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < NVOICE; i++) n += lk_voice[i].on;
    return n;
}
void lk_engine_init(const lk_core_t *c)
{
    uint32_t p, i, j;
    core = *c;
    lk_spec_init();
    lk_fx_init();
    for (p = 0; p < LK_NPART; p++) {
        part_t *w = &lk_w[p];
        w->seed = 0x1234567u + p * 0x9E3779B9u;
        w->norm = 1.0f;
        for (i = 0; i < LK_NINST; i++) for (j = 0; j < I_N; j++) w->s[i][j] = (float)lk.part[p].i[i][j];
        for (i = 0; i < Q_N; i++) w->q[i] = (float)lk.part[p].q[i];
        for (i = 0; i < 91u; i++) w->wp[i] = 0.5f + 0.4999f * rndf(w);
        w->tl[2] = w->tl[3] = 1.0f;
    }
}
