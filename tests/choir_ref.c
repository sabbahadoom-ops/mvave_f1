/* SPDX-License-Identifier: GPL-3.0-only */
/* DR(.)NE's own choir, for tests/latchkey_test.py --drone DIR to hold LATCHKEY's against: the firmware itself on this
 * computer, by way of its plugin/drone_core.c (Matej Gyarfas, PHRAGMENTS; github.com/MatejGyarfas/drone-fm1).
 * choir_ref OUT.raw NOTE SECONDS VOWEL CHOIR SWELL MOVE THROAT: float32 stereo, the note held from the start */
#include <stdio.h>
#include <stdlib.h>
#include "drone_core.h"
int main(int c, char **v)
{
    static float l[441], r[441];
    int i, n = atoi(v[2]), s = atoi(v[3]);
    FILE *f = fopen(v[1], "wb");
    (void)c;
    drone_init();
    for (i = 0; i < 20; i++) drone_render(l, r, 441);
    drone_param_set(DRONE_P_ENGINE, 3);
    drone_param_set(DRONE_P_KNOB1, atoi(v[4])); drone_param_set(DRONE_P_KNOB2, atoi(v[5])); drone_param_set(DRONE_P_KNOB3, atoi(v[6]));
    drone_param_set(DRONE_P_KNOB4, atoi(v[7])); drone_param_set(DRONE_P_MORE1, atoi(v[8]));
    drone_param_set(DRONE_P_DRIFT, 0); drone_param_set(DRONE_P_ABYSS, 0); drone_param_set(DRONE_P_SPACE, 0); drone_param_set(DRONE_P_DOOM, 0);
    drone_param_set(DRONE_P_CHORALE, 0); drone_param_set(DRONE_P_ATTACK, 0);
    for (i = 0; i < 50; i++) drone_render(l, r, 441);
    drone_midi(0x90, (unsigned char)n, 100);
    for (i = 0; i < s * 100; i++) { drone_render(l, r, 441); for (int k = 0; k < 441; k++) { fwrite(&l[k], 4, 1, f); fwrite(&r[k], 4, 1, f); } }
    fclose(f);
    return 0;
}
