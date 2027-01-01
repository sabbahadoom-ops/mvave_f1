/* SPDX-License-Identifier: GPL-3.0-only */
/* LATCHKEY's engine alone on a computer. A script on stdin, a line each, times in blocks of 5.8 ms:
 *   T on PART INST NOTE VEL | T off PART INST NOTE | T cmd WHAT ARG | T q PART K V | T i PART INST K V | T g K V
 *   T bend PART SEMIS | T one (no second core from here) | T fail (it stops answering) | T end
 *   T slow N (its clock: N thousandths of what fm1-live measures; 0, as at the start: it takes no time)
 * Writes OUT.raw (int32 stereo, as render() adds it) and prints the loop's state at the end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lk_engine.h"
static uint32_t one, fail;
static uint32_t slow, two, look, now0, now1;    /* the clock: of a block with Moog voices only, each core's, as the engine looks at it */
static uint32_t took(uint32_t part)
{
    lk_view_t v;
    uint32_t i, n = 0;
    for (i = 0; i < LK_VOICES; i++) n += lk_view(i, &v) && v.part == part;
    return (14 + 58 * n) * slow * 139 / 1000;
}
static uint32_t ticks(void)
{
    switch (look++) {
    case 0: two = now0 = 0; break;
    case 1: now1 = now0; break;                 /* the drone's part begins, */
    case 2: if (two) return now1 += took(0); now0 += took(0); break;         /* ends; */
    case 3: now0 += took(1); if (!two) now0 += 160 * slow * 139 / 1000; break;
    case 4: break;                              /* (it has waited) */
    default: now0 += 160 * slow * 139 / 1000; break;
    }
    return now0;
}
static int run(void (*fn)(uint32_t), uint32_t a) { if (one) return 0; two = 1; fn(a); return 1; }
static int wait_(void) { if (now1 > now0) now0 = now1; if (!fail) return 0; one = 1; return -1; }      /* (once it has failed the host gives it no more) */
int main(int argc, char **argv)
{
    static int32_t out[512];
    static lk_core_t c = {run, wait_, ticks};
    char line[200], cmd[32];
    unsigned t, now = 0;
    int n, a, b, d, e;
    FILE *w = fopen(argv[1], "wb");
    (void)argc;
    lk_defaults(&lk);
    for (a = 0; a < 2; a++) { lk.part[a].q[Q_LEVEL] = 24; lk.part[a].q[Q_SPACE] = lk.part[a].q[Q_ECHO] = 0; }
    lk.g[G_SPACE] = 0;
    lk_engine_init(&c);
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "%u %31s %n", &t, cmd, &n) < 2) continue;
        for (; now < t; now++) { memset(out, 0, sizeof out); look = 0; lk_engine_render(out, 256); fwrite(out, 4, 512, w); }
        a = b = d = e = 0;
        sscanf(line + n, "%i %i %i %i", &a, &b, &d, &e);
        if (!strcmp(cmd, "on")) lk_on((uint32_t)a, (uint32_t)b, (uint32_t)d, (uint32_t)e);
        else if (!strcmp(cmd, "off")) lk_off((uint32_t)a, (uint32_t)b, (uint32_t)d);
        else if (!strcmp(cmd, "cmd")) lk_cmd((uint32_t)a, (uint32_t)b);
        else if (!strcmp(cmd, "q")) lk.part[a].q[b] = (uint8_t)d;
        else if (!strcmp(cmd, "i")) lk.part[a].i[b][d] = (uint8_t)e;
        else if (!strcmp(cmd, "g")) lk.g[a] = (uint8_t)b;
        else if (!strcmp(cmd, "bend")) lk_bend[a] = (float)atof(strchr(line + n, ' '));
        else if (!strcmp(cmd, "one")) one = 1;
        else if (!strcmp(cmd, "fail")) fail = 1;
        else if (!strcmp(cmd, "slow")) slow = (uint32_t)a;
        else if (!strcmp(cmd, "state")) printf("%u loop %u pos %u len %u n %u layers %u voices %u busy %u\n", now, lk_stat.loop, lk_stat.pos, lk_loop.len, lk_loop.n, lk_loop.layers, lk_sounding(), lk_stat.t_all * 10 / 1394);
        else if (!strcmp(cmd, "end")) break;
    }
    fclose(w);
    return 0;
}
