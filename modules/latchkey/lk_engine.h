/* SPDX-License-Identifier: GPL-3.0-only */
/* LATCHKEY's sound: five instruments, two parts (DRONE, whose keys latch, and MELODY over it), a loop of both,
 * and the space they stand in. The panel (latchkey.c) is the only one that calls this.
 * Everything here runs in the audio interrupt but for lk_on .. lk_cmd, which leave word for it. */
#ifndef LK_ENGINE_H
#define LK_ENGINE_H
#include <stdint.h>

enum { LK_DRONE, LK_MELODY, LK_NPART };
enum { LK_TAPE, LK_PIANO, LK_ORGAN, LK_MOOG, LK_CHOIR, LK_NINST };

/* a part's own settings, all 0..32 but where it says */
enum { Q_INST, Q_OCT, Q_ATTACK, Q_RELEASE, Q_GLIDE, Q_MONO, Q_LFO, Q_RATE, Q_DRIFT, Q_PAN, Q_SPACE, Q_ECHO, Q_LEVEL, Q_N };
/* an instrument's: seven of its own and its level */
enum { TP_BLEND, TP_TONE, TP_WOW, TP_AGE, TP_SPREAD, TP_HALF, TP_PULL,
       PN_BRIGHT = 0, PN_SUSTAIN, PN_REPEAT, PN_DETUNE, PN_KNOCK, PN_WIDTH, PN_TOUCH,
       OR_BARS = 0, OR_PERC, OR_LESLIE, OR_DRIVE, OR_SUB, OR_CLICK, OR_VIB,
       MG_CUTOFF = 0, MG_RESO, MG_CONTOUR, MG_WAVE, MG_DETUNE, MG_SUB, MG_DECAY,
       CH_VOWEL = 0, CH_CHOIR, CH_SWELL, CH_MOVE, CH_THROAT, CH_HARMONY, CH_GHOST,
       I_LEVEL = 7, I_N = 8 };
enum { G_SPACE, G_DARK, G_TIME, G_FEEDBACK, G_TUNE, G_SPLIT, G_CHAN, G_MODE, G_N };
#define LK_SPACES 22                            /* G_SPACE: 0 dry, 1 .. 21: a tail of 1.5 s .. an hour */
#define LK_DARKS 16
typedef struct { uint8_t q[Q_N]; uint8_t i[LK_NINST][I_N]; } lk_part_t;
typedef struct { lk_part_t part[LK_NPART]; uint8_t g[G_N]; } lk_set_t;
extern lk_set_t lk;                             /* the panel writes it, a byte at a time */
uint32_t lk_hi(uint32_t inst, uint32_t k);      /* the most parameter k of an instrument goes to */
uint32_t lk_qhi(uint32_t q);
uint32_t lk_ghi(uint32_t g);
void lk_defaults(lk_set_t *s);
void lk_clean(lk_set_t *s);                     /* what came out of the flash, within its bounds */

/* the loop: the notes of both parts, in blocks of 5.8 ms. Each time round that added some is a layer */
#define LK_NLOOP 128u
#define LK_NLAYER 12u
#define LK_LOOP_MAX 20600u                      /* two minutes */
#define LK_BED 128u                             /* in note: one of DRONE's */
typedef struct { uint16_t at, len; uint8_t note, what; } lk_note_t;     /* what: the instrument << 5 | the velocity >> 2 */
typedef struct { uint16_t len; uint8_t n, layers; uint8_t top[LK_NLAYER]; lk_note_t note[LK_NLOOP]; } lk_loop_t;
enum { LK_EMPTY, LK_ARMED, LK_REC, LK_PLAY, LK_DUB, LK_STOP };
extern lk_loop_t lk_loop;
extern lk_loop_t lk_loop_in;                    /* LKC_LOAD takes this one */

typedef struct {                                /* how it goes, for the panel */
    volatile uint32_t loop, pos;                /* LK_EMPTY .., and where in the loop */
    volatile uint32_t handed;                   /* times that latched notes became the loop's */
    volatile uint32_t full;                     /* notes the loop had no room for */
    volatile uint32_t one_core, t_all, t_drone, t_wait, t_max;  /* ticks of 24 MHz a block */
    volatile float peak, gain;                  /* of the last block; the limiter's gain */
} lk_stat_t;
extern lk_stat_t lk_stat;
typedef struct { uint8_t part, inst, note, loop, gate; float amp; } lk_view_t;
#define LK_VOICES 22u
uint32_t lk_view(uint32_t i, lk_view_t *v);     /* voice i as it sounds just now; 0: it does not */
uint32_t lk_holds(uint32_t inst, uint32_t note);   /* DRONE has a voice at it, a key's and not the loop's (once lk_idle) */
uint32_t lk_sounding(void);                     /* voices */

typedef struct {
    int (*run)(void (*fn)(uint32_t), uint32_t arg);
    int (*wait)(void);
    uint32_t (*ticks)(void);
} lk_core_t;
void lk_engine_init(const lk_core_t *core);
void lk_engine_render(int32_t *out, uint32_t n);

/* word for the engine, from the main loop */
enum { LKC_REC = 1, LKC_PLAY, LKC_STOP, LKC_UNDO, LKC_CLEAR, LKC_LOAD, LKC_FREEZE, LKC_SLOW, LKC_OFF, LKC_HUSH };
void lk_on(uint32_t part, uint32_t inst, uint32_t note, uint32_t vel);
void lk_off(uint32_t part, uint32_t inst, uint32_t note);      /* inst LK_ANY: whichever plays it */
#define LK_ANY 7u
void lk_cmd(uint32_t what, uint32_t arg);       /* LKC_REC: arg 1, begin now and not with the first key. LKC_OFF: all keys of part arg & 1 are let go; arg & 2: silent at once */
uint32_t lk_idle(void);                         /* all that was said has been heard */
extern volatile float lk_bend[LK_NPART], lk_wheel[LK_NPART];    /* semitones; the mod wheel, 0..1 */
#endif
