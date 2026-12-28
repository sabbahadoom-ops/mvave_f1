/* SPDX-License-Identifier: GPL-3.0-only */
/* Renders the reference scores of the web jam box with the module's own DSP: raw floats, 48 kHz.
 *   dsp_host 303|606 EVENTS OUT FRAMES */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/acidjam/aj_303.h"
#include "../modules/acidjam/aj_606.h"
static float scratch[4 * AJ_WT_N];
int main(int c, char **a)
{
    static struct { long at; char k[16], p[16]; float v; int n; } ev[256];
    static const char *L[] = {"bd", "sd", "lt", "ht", "ch", "oh", "cy"};
    int bass = !strcmp(a[1], "303"), ne = 0, e = 0;
    long N = atol(a[4]), i;
    char l[128];
    FILE *f = fopen(a[2], "r"), *o = fopen(a[3], "wb");
    aj_303_t v;
    int held[16], nh = 0;
    (void)c;
    while (fgets(l, sizeof l, f)) {
        if (l[0] == '#' || l[0] == '\n') continue;
        if (bass) {
            if (sscanf(l, "%ld %15s %15s %f", &ev[ne].at, ev[ne].k, ev[ne].p, &ev[ne].v) == 4) { ev[ne].n = atoi(ev[ne].p); ne++; }
        } else {
            double t;
            if (sscanf(l, "%lf %15s %f", &t, ev[ne].k, &ev[ne].v) == 3) { ev[ne].at = (long)(t * 48000 + 0.5); ne++; }
        }
    }
    aj_303_tables(scratch); aj_303_init(&v, 48000.0f); aj_606_init(48000.0f);
    v.slew_c = __builtin_expf(-1000.0f / (48000.0f * 60.0f));   /* the reference slides at the plugin's default */
    for (i = 0; i < N; i++) {
        float y;
        for (; e < ne && ev[e].at <= i; e++) {
            float x = ev[e].v;
            const char *p = ev[e].p;
            int k;
            if (!bass) { for (k = 0; k < 7; k++) if (!strcmp(L[k], ev[e].k)) aj_606_hit((uint32_t)k, x); continue; }
            if (!strcmp(ev[e].k, "param")) {
                if (!strcmp(p, "cutoff")) aj_303_cutoff(&v, x);
                else if (!strcmp(p, "resonance")) aj_303_reso(&v, x);
                else if (!strcmp(p, "envmod")) aj_303_env(&v, x);
                else if (!strcmp(p, "decay")) aj_303_decay(&v, x);
                else if (!strcmp(p, "accent")) aj_303_accent(&v, x);
                else if (!strcmp(p, "waveform")) v.blend = x;
                else if (!strcmp(p, "volume")) v.amp = __builtin_powf(10.0f, x / 20.0f);
                else fprintf(stderr, "? %s\n", p);
            } else if (x > 0) {
                if (nh) aj_303_slide(&v, ev[e].n, x >= 100); else aj_303_trigger(&v, ev[e].n, x >= 100);
                held[nh++] = ev[e].n;
            } else {
                int j = 0;
                for (k = 0; k < nh; k++) if (held[k] != ev[e].n) held[j++] = held[k];
                nh = j;
                if (!nh) aj_303_release(&v); else v.freq = 440.0f * __builtin_powf(2.0f, (held[nh - 1] - 69) / 12.0f);
            }
        }
        if (bass) aj_303_render(&v, &y, 1); else aj_606_render(&y, 1);
        fwrite(&y, 4, 1, o);
    }
    return 0;
}
