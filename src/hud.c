#include "crtcal.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

typedef struct { char ch; uint8_t rows[7]; } Glyph5x7;

static const Glyph5x7 FONT_5X7[] = {
    {'A', {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'B', {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
    {'C', {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
    {'D', {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}},
    {'E', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
    {'F', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
    {'G', {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
    {'H', {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'I', {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}},
    {'J', {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
    {'K', {0x11,0x12,0x14,0x18,0x14,0x12,0x11}},
    {'L', {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
    {'M', {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
    {'N', {0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
    {'O', {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
    {'P', {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
    {'Q', {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},
    {'R', {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
    {'S', {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
    {'T', {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
    {'U', {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},
    {'V', {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
    {'W', {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}},
    {'X', {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
    {'Y', {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
    {'Z', {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
    {'0', {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
    {'1', {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
    {'2', {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}},
    {'3', {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}},
    {'4', {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
    {'5', {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
    {'6', {0x0E,0x10,0x10,0x1E,0x11,0x11,0x0E}},
    {'7', {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
    {'8', {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
    {'9', {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E}},
    {'.', {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
    {',', {0x00,0x00,0x00,0x00,0x00,0x04,0x08}},
    {':', {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}},
    {'-', {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},
    {'+', {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
    {'/', {0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
    {'!', {0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
    {'%', {0x18,0x19,0x02,0x04,0x08,0x13,0x03}},
    {'[', {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}},
    {']', {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}},
    {'(', {0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
    {')', {0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
    {'*', {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}},
    {'<', {0x02,0x04,0x08,0x10,0x08,0x04,0x02}},
    {'>', {0x08,0x04,0x02,0x01,0x02,0x04,0x08}},
    {'_', {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
    {'=', {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}},
    {' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
};

static const uint8_t *find_glyph(char c) {
    char u = (char)toupper((unsigned char)c);
    size_t n = sizeof(FONT_5X7) / sizeof(FONT_5X7[0]);
    for (size_t i = 0; i < n; i++) if (FONT_5X7[i].ch == u) return FONT_5X7[i].rows;
    return FONT_5X7[n - 1].rows;
}

int osd_text_width(const char *s, int scale) {
    size_t n = s ? strlen(s) : 0;
    if (n == 0 || scale <= 0) return 0;
    return (int)n * 6 * scale - scale;
}

/* Opaque pixel text (pattern 8 OSD and HUD labels). */
void osd_text(Frame *f, int x, int y, int scale, RGB c, const char *s) {
    if (!s || scale <= 0) return;
    int cx = x;
    for (; *s; s++) {
        const uint8_t *rows = find_glyph(*s);
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if (rows[row] & (1u << (4 - col))) {
                    for (int dy = 0; dy < scale; dy++)
                        for (int dx = 0; dx < scale; dx++)
                            fb_put(f, cx + col * scale + dx, y + row * scale + dy, c);
                }
            }
        }
        cx += 6 * scale;
    }
}

static void blend_px(Frame *f, int x, int y, RGB c, int alpha) {
    if (x < 0 || y < 0 || x >= f->w || y >= f->h) return;
    RGB d = fb_get(f, x, y);
    RGB o;
    o.r = (uint8_t)((c.r * alpha + d.r * (255 - alpha) + 127) / 255);
    o.g = (uint8_t)((c.g * alpha + d.g * (255 - alpha) + 127) / 255);
    o.b = (uint8_t)((c.b * alpha + d.b * (255 - alpha) + 127) / 255);
    fb_put(f, x, y, o);
}

static void panel(Frame *f, int x0, int y0, int x1, int y1, RGB c, int alpha) {
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) blend_px(f, x, y, c, alpha);
}

static void hud_text(Frame *f, int x, int y, int scale, RGB c, const char *s) {
    osd_text(f, x, y, scale, c, s);
}

static void hline_solid(Frame *f, int x0, int x1, int y, RGB c) {
    for (int x = x0; x < x1; x++) fb_put(f, x, y, c);
}

static const char *variant_label(const CrtState *st) {
    static const char *cc[5] = { "WHITE", "RED", "GREEN", "BLUE", "RGB OFFSET" };
    static const char *pu[6] = { "RED", "GREEN", "BLUE", "WHITE 100 IRE", "50% GRAY", "BLACK 0 IRE" };
    static const char *sc[3] = { "SCROLL HORIZONTAL", "SCROLL VERTICAL", "PAUSED" };
    static const char *vc[3] = { "VCR BLUE SCREEN (PLAY / SP)", "ROLLING ANALOG VHS STATIC", "VHS TRACKING TEST (SIMULATED)" };
    switch (st->pattern) {
        case 0: return st->blue_only ? "BLUE-ONLY GUN" : "COLOR";
        case 2: return cc[st->conv_color % 5];
        case 5: return pu[st->purity % 6];
        case 6: return sc[st->scroll_mode % 3];
        case 7: return vc[st->vcr_mode % 3];
        default: return "";
    }
}

void hud_draw(const CrtState *st, Frame *f, const Rect *ar) {
    if (!st->hud) return;
    RGB bg = { 0x04, 0x14, 0x10 };
    RGB sea = { 0x26, 0xF0, 0xA8 };
    RGB tele = { 0x72, 0xFF, 0xE0 };
    RGB amber = { 0xFF, 0xB0, 0x20 };
    RGB dim = { 0x14, 0x6A, 0x52 };
    int W = f->w, H = f->h;
    int s = H >= 600 ? 2 : 1;
    int top_h = 12 * s + 30 * s;
    int bot_h = 24 * s;

    panel(f, 0, 0, W, top_h, bg, 219);
    panel(f, 0, H - bot_h, W, H, bg, 219);
    hline_solid(f, 0, W, top_h, sea);
    hline_solid(f, 0, W, top_h + 1, dim);
    hline_solid(f, 0, W, H - bot_h - 1, sea);
    hline_solid(f, 0, W, H - bot_h - 2, dim);

    /* corner brackets, Section 9 terminal style */
    int bl = 10 * s;
    for (int i = 0; i < bl; i++) {
        fb_put(f, 3 * s + i, 2 * s, amber); fb_put(f, 3 * s, 2 * s + i, amber);
        fb_put(f, W - 1 - 3 * s - i, 2 * s, amber); fb_put(f, W - 1 - 3 * s, 2 * s + i, amber);
    }

    if (W <= 400) {
        /* Compact single-column layout for small outputs (e.g. 320x240):
           every line gets its own row so nothing overlaps. */
        const int cs = 1;
        const int lh = 9;
        char cbuf[128];
        const char *vl0 = variant_label(st);
        int lines = 7 + (vl0[0] ? 1 : 0);
        int ctop = 3 + lines * lh + 1;
        panel(f, 0, 0, W, ctop, bg, 219);
        hline_solid(f, 0, W, ctop, sea);
        int cx = 1, cy = 3;
        hud_text(f, cx, cy, cs, sea, "SECTION-09 // CRTCAL");
        cy += lh;
        snprintf(cbuf, sizeof(cbuf), "PATTERN %s", PATTERN_NAMES[st->pattern % NPATTERNS]);
        hud_text(f, cx, cy, cs, tele, cbuf);
        cy += lh;
        snprintf(cbuf, sizeof(cbuf), "SPEC %s", PATTERN_SPECS[st->pattern % NPATTERNS]);
        hud_text(f, cx, cy, cs, tele, cbuf);
        cy += lh;
        snprintf(cbuf, sizeof(cbuf), "OUT %dX%d FRAME %dX%d", W, H, ar->w, ar->h);
        hud_text(f, cx, cy, cs, tele, cbuf);
        cy += lh;
        snprintf(cbuf, sizeof(cbuf), "ASPECT %s  RANGE %s",
                 st->aspect == ASPECT_PILLARBOX ? "4:3 PILLAR" : "4:3 FILL",
                 st->range == RANGE_FULL ? "FULL" : "STUDIO");
        hud_text(f, cx, cy, cs, amber, cbuf);
        cy += lh;
        snprintf(cbuf, sizeof(cbuf), "BLUE-ONLY %s  TONE %s", st->blue_only ? "ON" : "OFF",
                 st->tone == TONE_1KHZ ? "1 KHZ" : st->tone == TONE_440HZ ? "440 HZ" : "OFF");
        hud_text(f, cx, cy, cs, st->blue_only ? amber : tele, cbuf);
        cy += lh;
        if (vl0[0]) {
            snprintf(cbuf, sizeof(cbuf), "MODE %s%s", vl0,
                     (st->pattern == 2) ? (st->conv_mode ? " DOTS" : " CROSSHATCH") : "");
            hud_text(f, cx, cy, cs, amber, cbuf);
            cy += lh;
        }
        /* bottom strip: three short rows */
        const char *b1 = "[1-8] PATTERN  [SPC] VARIANT  [H] HUD";
        const char *b2 = "[A] ASPECT  [B] BLUE-ONLY  [S] RANGE";
        const char *b3 = "[T] TONE  [F11] FULLSCREEN  [Q] QUIT";
        int cbot = 3 * lh + 5;
        panel(f, 0, H - cbot, W, H, bg, 219);
        hline_solid(f, 0, W, H - cbot - 1, sea);
        hud_text(f, (W - osd_text_width(b1, cs)) / 2, H - cbot + 2, cs, sea, b1);
        hud_text(f, (W - osd_text_width(b2, cs)) / 2, H - cbot + 2 + lh, cs, sea, b2);
        hud_text(f, (W - osd_text_width(b3, cs)) / 2, H - cbot + 2 + 2 * lh, cs, sea, b3);
        return;
    }

    int x = 6 * s, y = 4 * s;
    hud_text(f, x, y, s + 1, sea, "SECTION-09 // CRTCAL BENCH");
    char buf[128];
    snprintf(buf, sizeof(buf), "PATTERN %s", PATTERN_NAMES[st->pattern % NPATTERNS]);
    hud_text(f, x, y + 11 * s, s, tele, buf);
    snprintf(buf, sizeof(buf), "SPEC %s", PATTERN_SPECS[st->pattern % NPATTERNS]);
    hud_text(f, x, y + 20 * s, s, tele, buf);

    int rx = W / 2 + 10 * s;
    snprintf(buf, sizeof(buf), "OUTPUT %dX%d  FRAME %dX%d", W, H, ar->w, ar->h);
    hud_text(f, rx, y, s, tele, buf);
    snprintf(buf, sizeof(buf), "ASPECT %s", st->aspect == ASPECT_PILLARBOX ? "4:3 PILLARBOX" : "4:3 FILL");
    hud_text(f, rx, y + 9 * s, s, amber, buf);
    snprintf(buf, sizeof(buf), "RANGE %s", st->range == RANGE_FULL ? "FULL 0-255" : "STUDIO 16-235");
    hud_text(f, rx, y + 18 * s, s, tele, buf);
    snprintf(buf, sizeof(buf), "BLUE-ONLY %s   TONE %s", st->blue_only ? "ON" : "OFF",
             st->tone == TONE_1KHZ ? "1 KHZ" : st->tone == TONE_440HZ ? "440 HZ" : "OFF");
    hud_text(f, rx, y + 27 * s, s, st->blue_only ? amber : tele, buf);
    const char *vl = variant_label(st);
    if (vl[0]) {
        snprintf(buf, sizeof(buf), "MODE %s%s", vl,
                 (st->pattern == 2) ? (st->conv_mode ? " DOTS" : " CROSSHATCH") : "");
        hud_text(f, x, y + 29 * s, s, amber, buf);
    }

    /* bottom hotkey strip, wrapped onto two lines when narrow */
    const char *l1 = "[1-8] PATTERN  [SPC] VARIANT  [H] HIDE HUD  [A] ASPECT  [B] BLUE-ONLY";
    const char *l2 = "[S] IRE RANGE  [T] TONE  [F11] FULLSCREEN  [Q] QUIT";
    const char *all = "[1-8] PATTERN  [SPC] VARIANT  [H] HIDE HUD  [A] ASPECT  [B] BLUE-ONLY  [S] IRE RANGE  [T] TONE  [F11] FULLSCREEN  [Q] QUIT";
    int bs = s;
    while (bs > 1 && osd_text_width(all, bs) > W - 8 * s) bs--;
    if (osd_text_width(all, bs) <= W - 8 * s) {
        int tx = (W - osd_text_width(all, bs)) / 2;
        hud_text(f, tx, H - bot_h + (bot_h - 7 * bs) / 2, bs, sea, all);
    } else {
        hud_text(f, (W - osd_text_width(l1, bs)) / 2, H - bot_h + 3 * s, bs, sea, l1);
        hud_text(f, (W - osd_text_width(l2, bs)) / 2, H - bot_h + 12 * s, bs, sea, l2);
    }
}
