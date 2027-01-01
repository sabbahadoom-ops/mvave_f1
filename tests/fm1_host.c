/* SPDX-License-Identifier: GPL-3.0-only */
/* The module on a computer: fm1-dock's own drawing code and font, a fake panel, the second core as a
 * plain call. Reads a script from stdin, one line each, times in ms:
 *   T btn ID | T up ID | T enc ID CLICKS | T key K [VEL] | T off K | T midi ST D1 D2 | T shot FILE.ppm
 *   T leds | T core1fail | T trans N (TRANSPOSE) | T arp 0/1 (the host takes the keys) | T play NOTE VEL (its arpeggio plays) | T end
 * Writes OUT.raw (int16 stereo, 44.1 kHz, block after block) and prints the lights asked for.
 * Build (tests/module_test.py does): -I fm1-dock/firmware/{src,gen,dock} */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint16_t fb[240 * 240];
static void lcd_sync(void) {}
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{ for (uint32_t j = y; j < y + h && j < 240; j++) for (uint32_t i = x; i < x + w && i < 240; i++) fb[j * 240 + i] = c; }
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px)
{ for (uint32_t j = 0; j < h; j++) for (uint32_t i = 0; i < w; i++) if (x + i < 240 && y + j < 240) {
    uint16_t c = px[j * w + i]; fb[(y + j) * 240 + x + i] = (uint16_t)(c >> 8 | c << 8); } }
#include "gfx.c"
#include "hb_module.h"
extern const hb_module_t hb_module;

static uint32_t now, leds[64], c1fail, cv_big;
static uint8_t rec[240], bnk[8176];
static uint32_t rec_n, bnk_n, saves, bank_saves;
static uint32_t h_ms(void) { return now; }
static uint32_t h_ticks(void) { return now * 24000u; }
static void h_log(const char *s) { fprintf(stderr, "log: %s\n", s); }
static void h_logu(const char *s, uint32_t v) { fprintf(stderr, "log: %s %x\n", s, v); }
static void h_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { lcd_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, c); }
static void h_text(int32_t x, int32_t y, int32_t w, uint32_t b, const char *s, uint16_t f, uint32_t c) { (void)x; (void)y; (void)w; (void)b; (void)s; (void)f; (void)c; }
static void h_cvb(int32_t w, int32_t h, uint16_t bg) { if (w > 240 || h > 96) { fprintf(stderr, "canvas too big\n"); exit(3); } cv_big++; cv_begin((uint32_t)w, (uint32_t)h, bg); }
static void h_px(int32_t x, int32_t y, uint16_t c) { cv_pset(x, y, c); }
static void h_cvt(int32_t x, int32_t y, uint32_t b, const char *s, uint16_t f)
{ const felucca_font_t *ft = b ? &FONT_L : &FONT_S;
  if (x < 0 || x + text_w(ft, s) > 240) { fprintf(stderr, "text off the screen: %s\n", s); exit(4); } cv_text(x, y, ft, s, f); }
static void h_blt(int32_t x, int32_t y) { cv_blit((uint32_t)x, (uint32_t)y); }
static void h_led(uint32_t id, uint32_t on) { if (id >= 64) exit(5); leds[id] = on; }
static uint32_t h_rand(void) { static uint32_t s = 12345; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
static int h_load(void *p, uint32_t n) { if (n != rec_n) return -1; memcpy(p, rec, n); return 0; }
static void h_save(const void *p, uint32_t n) { if (n > 240) exit(6); memcpy(rec, p, n); rec_n = n; saves++; }
static void h_send(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
static uint32_t h_master(void) { return 4096; }
static void h_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *p) { lcd_blit((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, p); }
static int32_t h_tw(uint32_t b, const char *s) { return text_w(b ? &FONT_L : &FONT_S, s); }
static int h_bl(void *p, uint32_t n) { if (n != bnk_n) return -1; memcpy(p, bnk, n); return 0; }
static int h_bs(const void *p, uint32_t n) { if (n > 8176) exit(7); memcpy(bnk, p, n); bnk_n = n; bank_saves++; return 0; }
static int h_bln(uint32_t i, void *p, uint32_t n) { (void)i; (void)p; (void)n; return -1; }
static int h_bsn(uint32_t i, const void *p, uint32_t n) { (void)i; (void)p; (void)n; return -1; }
static uint32_t h_bfree(void) { return 0; }
static const void *h_pack(const char *s, uint32_t *n) { (void)s; *n = 0; return 0; }
static int trans, arp;
static uint8_t asked[27];                       /* what a key was given, + 1 (255: nothing), until it is up again */
static uint32_t h_knote(uint32_t n, uint32_t k, uint32_t v)
{ if (k > 26) exit(9); if (v && !asked[k]) asked[k] = (uint8_t)(arp || n + (uint32_t)trans > 127 ? 255 : n + (uint32_t)trans + 1);
  return asked[k] == 255 ? HB_NO_NOTE : asked[k] ? asked[k] - 1u : n; }
static void (*play_)(uint32_t, uint32_t);
static void h_pentry(void (*f)(uint32_t, uint32_t)) { play_ = f; }
static void h_kch(uint32_t c) { (void)c; }
static char sname[64];
static void h_sname(const char *s) { snprintf(sname, sizeof sname, "%s", s); }
static int h_run(void (*fn)(uint32_t), uint32_t a) { fn(a); return 1; }
static int h_wait(void) { return c1fail ? -1 : 0; }
static void h_kb(uint32_t n) { if (n > 127) exit(8); }
static const hb_host_t HOST = {.abi = HB_ABI, .size = sizeof(hb_host_t), .ms = h_ms, .ticks = h_ticks, .log = h_log, .log_u32 = h_logu,
    .fill = h_fill, .text = h_text, .cv_begin = h_cvb, .cv_rect = cv_rect, .cv_line = cv_line, .cv_pixel = h_px, .cv_text = h_cvt,
    .bank_load_n = h_bln, .bank_save_n = h_bsn, .bank_free = h_bfree, .pack_find = h_pack, .key_note = h_knote, .play_entry = h_pentry,
    .key_ch = h_kch, .sound_name = h_sname,
    .cv_blit = h_blt, .led = h_led, .rand = h_rand, .load = h_load, .save = h_save, .midi_send = h_send, .master = h_master,
    .blit = h_blit, .text_w = h_tw, .bank_load = h_bl, .bank_save = h_bs, .c1_run = h_run, .c1_wait = h_wait, .key_base = h_kb};

static void shot(const char *name)
{
    FILE *f = fopen(name, "wb");
    fprintf(f, "P6\n240 240\n255\n");
    for (int i = 0; i < 240 * 240; i++) {
        uint16_t c = fb[i];
        uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)((c >> 5 & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}
int main(int argc, char **argv)
{
    static int32_t out[512];
    static int16_t o16[512];
    char line[256], cmd[32], a[128];
    unsigned t;
    int n, x, y, z;
    uint64_t frames = 0;
    FILE *w = fopen(argv[1], "wb"), *st = argc > 2 ? fopen(argv[2], "rb") : 0;
    if (st) { if (fread(&rec_n, 4, 1, st) && fread(rec, 1, 240, st) && fread(&bnk_n, 4, 1, st) && fread(bnk, 1, 8176, st)) {} fclose(st); }
    if (hb_module.init(&HOST)) return 2;
    hb_module.draw(1);
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "%u %31s %n", &t, cmd, &n) < 2) continue;
        for (;;) {                              /* a block, and what the main loop does meanwhile */
            now = (uint32_t)(frames * 1000 / 44100);
            if (now >= t) break;
            memset(out, 0, sizeof out);
            hb_module.render(out, 256);
            for (int i = 0; i < 512; i++) o16[i] = (int16_t)(out[i] > 32767 ? 32767 : out[i] < -32768 ? -32768 : out[i]);
            fwrite(o16, 2, 512, w);
            frames += 256;
            hb_module.draw(0); hb_module.draw(0);
        }
        x = y = z = 0; a[0] = 0;
        sscanf(line + n, "%127s", a);
        sscanf(line + n, "%i %i %i", &x, &y, &z);
        if (!strcmp(cmd, "btn")) hb_module.ui(HB_EV_BTN_DOWN | (uint32_t)x, 0);
        else if (!strcmp(cmd, "up")) hb_module.ui(HB_EV_BTN_UP | (uint32_t)x, 0);
        else if (!strcmp(cmd, "enc")) hb_module.ui(HB_EV_ENC | (uint32_t)x, y);
        else if (!strcmp(cmd, "key")) hb_module.ui(HB_EV_KEY_DOWN | (uint32_t)x, y);
        else if (!strcmp(cmd, "off")) { hb_module.ui(HB_EV_KEY_UP | (uint32_t)x, 0); if (x >= 0 && x < 27) asked[x] = 0; }
        else if (!strcmp(cmd, "midi")) hb_module.midi((uint32_t)x, (uint32_t)y, (uint32_t)z);
        else if (!strcmp(cmd, "core1fail")) c1fail = 1;
        else if (!strcmp(cmd, "trans")) trans = x;
        else if (!strcmp(cmd, "arp")) arp = x;
        else if (!strcmp(cmd, "play")) { if (play_) play_((uint32_t)x, (uint32_t)y); }
        else if (!strcmp(cmd, "shot")) { for (int i = 0; i < 8; i++) hb_module.draw(0); shot(a); }
        else if (!strcmp(cmd, "leds")) { hb_module.draw(0); for (int i = 0; i < 41; i++) putchar('0' + (int)leds[i]); putchar('\n'); }
        else if (!strcmp(cmd, "end")) break;
    }
    hb_module.release();
    printf("saves %u bank %u\n", saves, bank_saves);
    fclose(w);
    if (argc > 2) { st = fopen(argv[2], "wb"); fwrite(&rec_n, 4, 1, st); fwrite(rec, 1, 240, st); fwrite(&bnk_n, 4, 1, st); fwrite(bnk, 1, 8176, st); fclose(st); }
    return 0;
}
