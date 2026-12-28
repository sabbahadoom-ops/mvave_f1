/* SPDX-License-Identifier: GPL-3.0-only */
/* The tanpura engine on a computer: settings and events as text, float (strings) or 16-bit stereo (box) out.
 * tp_host strings|box out.raw seconds seed [name=value ..] [@seconds:name=value ..]   (tests/tanpura_test.py) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/tanpura/tp_engine.h"

static int fail_at = -1, blocks, twice;
static void (*job_f)(uint32_t);
static uint32_t job_a;
static int run(void (*f)(uint32_t), uint32_t a) { job_f = f; job_a = a; return 1; }
static int wait_(void) { if (twice) job_f(job_a); job_f(job_a); return blocks == fail_at ? -1 : 0; }
static void set(const char *s)
{
    static const struct { const char *n; float *p; } F[] = {
        {"sa", &tp.sa}, {"first", &tp.first}, {"l0", &tp.level[0]}, {"l1", &tp.level[1]}, {"l2", &tp.level[2]}, {"l3", &tp.level[3]},
        {"cycle", &tp.cycle}, {"jawari", &tp.jawari}, {"jiva", &tp.jiva}, {"sustain", &tp.sustain}, {"human", &tp.human},
        {"reverb", &tp.reverb}, {"tone", &tp.tone}};
    const char *e = strchr(s, '=');
    float v = e ? (float)atof(e + 1) : 0.0f;
    size_t n = e ? (size_t)(e - s) : strlen(s);
    unsigned i;
    for (i = 0; i < sizeof F / sizeof F[0]; i++) if (strlen(F[i].n) == n && !strncmp(F[i].n, s, n)) { *F[i].p = v; return; }
    if (!strncmp(s, "on=", 3)) tp_ctl.on = (uint32_t)v;
    else if (!strncmp(s, "even=", 5)) tp.even = (uint32_t)v;
    else if (!strncmp(s, "pluck=", 6)) tp_ctl.pluck = (uint32_t)v;
    else if (!strncmp(s, "retune=", 7)) tp_ctl.retune = (uint32_t)v;
    else if (!strncmp(s, "fail=", 5)) fail_at = (int)v;
    else if (!strncmp(s, "twice=", 6)) twice = 1;
    else { fprintf(stderr, "? %s\n", s); exit(2); }
}
int main(int argc, char **argv)
{
    static float l[TP_BLOCK], r[TP_BLOCK];
    static int32_t o[2 * TP_BLOCK];
    tp_core_t c = {run, wait_, 0};
    int i, box = !strcmp(argv[1], "box"), n = (int)(atof(argv[3]) * 44100.0 / TP_BLOCK), top = 0;
    FILE *w = fopen(argv[2], "wb");
    if (getenv("ONE")) c.run = 0;
    for (i = 5; i < argc; i++) if (argv[i][0] != '@') set(argv[i]);
    tp_engine_init(&c, (uint32_t)atoi(argv[4]));
    for (blocks = 0; blocks < n; blocks++) {
        for (i = 5; i < argc; i++) if (argv[i][0] == '@' && (int)(atof(argv[i] + 1) * 44100.0 / TP_BLOCK) == blocks) set(strchr(argv[i], ':') + 1);
        if (box) {
            int16_t q[2 * TP_BLOCK];
            memset(o, 0, sizeof o);
            tp_engine_render(o, TP_BLOCK);
            for (i = 0; i < (int)(2 * TP_BLOCK); i++) {
                if (o[i] > 32767 || o[i] < -32768) { fprintf(stderr, "over\n"); return 3; }
                q[i] = (int16_t)o[i];
            }
            fwrite(q, 2, 2 * TP_BLOCK, w);
        } else {
            tp_engine_strings(l, r, TP_BLOCK);
            for (i = 0; i < (int)TP_BLOCK; i++) { fwrite(&l[i], 4, 1, w); fwrite(&r[i], 4, 1, w); }
        }
        if ((int)tp_ctl.partials > top) top = (int)tp_ctl.partials;
    }
    fclose(w);
    printf("%d %u %u %u %u\n", top, tp_ctl.count[0], tp_ctl.count[1], tp_ctl.count[2], tp_ctl.count[3]);
    return 0;
}
