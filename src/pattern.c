#include "crtcal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

const char *const PATTERN_NAMES[NPATTERNS] = {
    "1  SMPTE COLOR BARS + PLUGE",
    "2  4:3 OVERSCAN / GEOMETRY / LINEARITY",
    "3  CONVERGENCE CROSSHATCH / DOT MATRIX",
    "4  IRE GRAYSCALE STAIRCASE + RAMP",
    "5  SHARPNESS / FOCUS / MULTIBURST",
    "6  FULL-FIELD PURITY / DEGAUSS",
    "7  240P / 480I MOTION / SCROLL",
    "8  VCR BLUE SCREEN / VHS STATIC (SIMULATED)",
};

const char *const PATTERN_SPECS[NPATTERNS] = {
    "SMPTE EG 1-1990 75% + PLUGE",
    "1PX SQUARE GRID / 0-5-10% SAFE AREAS / 5 CIRCLES",
    "WHITE / R / G / B BEAMS + RGB OFFSET",
    "11 STEPS 0-100 IRE + CONTINUOUS RAMP",
    "MULTIBURST 1-8PX + CORNER/CENTER FOCUS TARGETS",
    "SOLID R / G / B / WHITE / 50% GRAY / BLACK",
    "60FPS SCROLLING CHECKERBOARD + 30HZ DROP SHADOW",
    "SIMULATED VHS FX - NOT A REFERENCE PATTERN",
};

void state_defaults(CrtState *st) {
    memset(st, 0, sizeof(*st));
    st->pattern = 0;
    st->hud = true;
    st->aspect = ASPECT_PILLARBOX;
    st->range = RANGE_FULL;
    st->tone = TONE_OFF;
}

Rect active_rect(const CrtState *st, int w, int h) {
    Rect r = { 0, 0, w, h };
    if (w <= 0 || h <= 0) return r;
    if (st->aspect == ASPECT_FILL) return r;
    /* Pillarbox / letterbox to a centered 4:3 frame. */
    if ((long)w * 3L > (long)h * 4L) {
        int aw = (int)(((long)h * 4L + 1L) / 3L);
        if (aw > w) aw = w;
        r.w = aw;
        r.x = (w - aw) / 2;
    } else if ((long)w * 3L < (long)h * 4L) {
        int ah = (int)(((long)w * 3L + 2L) / 4L);
        if (ah > h) ah = h;
        r.h = ah;
        r.y = (h - ah) / 2;
    }
    return r;
}

static uint8_t clamp8(double v) {
    if (!(v > 0.0)) return 0;
    if (v >= 255.0) return 255;
    return (uint8_t)(v + 0.5);
}

uint8_t ire_level(double ire, int range) {
    if (range == RANGE_STUDIO) {
        /* PLUGE pulses use the bench values from the alignment chart. */
        if (ire == -4.0) return 7;
        if (ire == 4.0) return 26;
        return clamp8(16.0 + ire * 219.0 / 100.0);
    }
    if (ire <= 0.0) return 0;
    return clamp8(ire * 255.0 / 100.0);
}

uint8_t range_from_full(uint8_t full, int range) {
    if (range != RANGE_STUDIO) return full;
    return clamp8(16.0 + (double)full * 219.0 / 255.0);
}

static RGB gray(uint8_t v) { RGB c = { v, v, v }; return c; }

static RGB map_rgb(RGB c, int range) {
    RGB o = { range_from_full(c.r, range), range_from_full(c.g, range), range_from_full(c.b, range) };
    return o;
}

void smpte_bands(int ah, int *top_end, int *mid_end) {
    int t = (int)(((long)ah * 2L + 1L) / 3L);          /* top 2/3 */
    int m = (int)(((long)ah * 3L + 2L) / 4L);          /* 75% -> bottom 25% */
    if (m < t) m = t;
    *top_end = t;
    *mid_end = m;
}

int smpte_bottom_edge(int aw, int k) {
    /* edges in 28ths: 0,5,10,15,20 then PLUGE thirds 20+4/3, 20+8/3, 24, 28 */
    long kk;
    switch (k) {
        case 0: kk = 0; break;
        case 1: kk = 15; break;   /* 5/28  * 3 = 15/84 */
        case 2: kk = 30; break;
        case 3: kk = 45; break;
        case 4: kk = 60; break;   /* 20/28 */
        case 5: kk = 64; break;
        case 6: kk = 68; break;
        case 7: kk = 72; break;   /* 24/28 */
        default: kk = 84; break;
    }
    return (int)(((long)aw * kk + 42L) / 84L);
}

static void fill_rect(Frame *f, int x0, int y0, int x1, int y1, RGB c) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > f->w) x1 = f->w;
    if (y1 > f->h) y1 = f->h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) fb_put(f, x, y, c);
}

static void hline(Frame *f, int x0, int x1, int y, RGB c) { fill_rect(f, x0, y, x1, y + 1, c); }
static void vline(Frame *f, int x, int y0, int y1, RGB c) { fill_rect(f, x, y0, x + 1, y1, c); }

/* ---------------- 1: SMPTE ---------------- */

static void pat_smpte(const CrtState *st, Frame *f, Rect a) {
    static const RGB bars[7] = {
        {191,191,191}, {191,191,0}, {0,191,191}, {0,191,0}, {191,0,191}, {191,0,0}, {0,0,191}
    };
    static const RGB cast[7] = {
        {0,0,191}, {0,0,0}, {191,0,191}, {0,0,0}, {0,191,191}, {0,0,0}, {191,191,191}
    };
    int top_end, mid_end;
    smpte_bands(a.h, &top_end, &mid_end);
    for (int i = 0; i < 7; i++) {
        int x0 = a.x + (int)(((long)a.w * i + 3L) / 7L);
        int x1 = a.x + (int)(((long)a.w * (i + 1) + 3L) / 7L);
        RGB cb = bars[i], cc = cast[i];
        if (cast[i].r == 0 && cast[i].g == 0 && cast[i].b == 0) cc = gray(ire_level(0.0, st->range));
        fill_rect(f, x0, a.y, x1, a.y + top_end, map_rgb(cb, st->range));
        fill_rect(f, x0, a.y + top_end, x1, a.y + mid_end, (cast[i].r | cast[i].g | cast[i].b) ? map_rgb(cc, st->range) : cc);
    }
    RGB black0 = gray(ire_level(0.0, st->range));
    /* SMPTE EG 1-1990 -I / +Q patches, exact code values per range. */
    RGB mi = st->range == RANGE_STUDIO ? (RGB){ 16, 70, 106 } : (RGB){ 0, 63, 105 };
    RGB pq = st->range == RANGE_STUDIO ? (RGB){ 72, 16, 118 } : (RGB){ 65, 0, 119 };
    RGB white = gray(range_from_full(255, st->range));
    RGB pl_m = gray(ire_level(-4.0, st->range));
    RGB pl_p = gray(ire_level(4.0, st->range));
    RGB seg[8] = { mi, white, pq, black0, pl_m, black0, pl_p, black0 };
    int y0 = a.y + mid_end, y1 = a.y + a.h;
    for (int k = 0; k < 8; k++) {
        int x0 = a.x + smpte_bottom_edge(a.w, k);
        int x1 = a.x + smpte_bottom_edge(a.w, k + 1);
        fill_rect(f, x0, y0, x1, y1, seg[k]);
    }
}

/* ---------------- 2: geometry grid ---------------- */

static void rect_outline(Frame *f, int x0, int y0, int x1, int y1, RGB c) {
    hline(f, x0, x1 + 1, y0, c);
    hline(f, x0, x1 + 1, y1, c);
    vline(f, x0, y0, y1 + 1, c);
    vline(f, x1, y0, y1 + 1, c);
}

static void circle(Frame *f, Rect a, double cx, double cy, double r, RGB c) {
    int x0 = (int)floor(cx - r - 2.0), x1 = (int)ceil(cx + r + 2.0);
    int y0 = (int)floor(cy - r - 2.0), y1 = (int)ceil(cy + r + 2.0);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            if (x < a.x || y < a.y || x >= a.x + a.w || y >= a.y + a.h) continue;
            double dx = (double)x + 0.5 - cx, dy = (double)y + 0.5 - cy;
            double d = sqrt(dx * dx + dy * dy);
            if (fabs(d - r) <= 0.5) fb_put(f, x, y, c);
        }
    }
}

static void pat_grid(const CrtState *st, Frame *f, Rect a) {
    (void)st;
    RGB bg = { 0, 0, 0 }, grid = { 96, 96, 96 }, white = { 255, 255, 255 };
    RGB red = { 255, 0, 0 }, cyan = { 0, 128, 160 }, circ = { 220, 220, 220 };
    fill_rect(f, a.x, a.y, a.x + a.w, a.y + a.h, bg);
    int rows = 12;
    int cols = (int)(((long)a.w * rows + a.h / 2) / (a.h > 0 ? a.h : 1));
    if (cols < 1) cols = 1;
    for (int i = 0; i <= cols; i++) {
        int x = a.x + (int)(((long)(a.w - 1) * i + cols / 2) / cols);
        vline(f, x, a.y, a.y + a.h, grid);
    }
    for (int j = 0; j <= rows; j++) {
        int y = a.y + (int)(((long)(a.h - 1) * j + rows / 2) / rows);
        hline(f, a.x, a.x + a.w, y, grid);
    }
    /* bold center crosshair, 3 px */
    /* bold center crosshair: 2 px when the dimension is even, 3 px when odd,
       so the cross stays exactly symmetric */
    if (a.w % 2 == 0) fill_rect(f, a.x + a.w / 2 - 1, a.y, a.x + a.w / 2 + 1, a.y + a.h, white);
    else fill_rect(f, a.x + a.w / 2 - 1, a.y, a.x + a.w / 2 + 2, a.y + a.h, white);
    if (a.h % 2 == 0) fill_rect(f, a.x, a.y + a.h / 2 - 1, a.x + a.w, a.y + a.h / 2 + 1, white);
    else fill_rect(f, a.x, a.y + a.h / 2 - 1, a.x + a.w, a.y + a.h / 2 + 2, white);

    /* safe-area rectangles: 0% outer edge, 5% action-safe, 10% title-safe */
    rect_outline(f, a.x, a.y, a.x + a.w - 1, a.y + a.h - 1, white);
    int ix5 = (int)(((long)a.w * 5L + 50L) / 100L), iy5 = (int)(((long)a.h * 5L + 50L) / 100L);
    int ix10 = (int)(((long)a.w * 10L + 50L) / 100L), iy10 = (int)(((long)a.h * 10L + 50L) / 100L);
    rect_outline(f, a.x + ix5, a.y + iy5, a.x + a.w - 1 - ix5, a.y + a.h - 1 - iy5, red);
    rect_outline(f, a.x + ix10, a.y + iy10, a.x + a.w - 1 - ix10, a.y + a.h - 1 - iy10, cyan);

    /* 5 true circles: large center + 4 corners, radius relative to height */
    double R = (double)a.h * 0.5 - 2.0;
    double rc = (double)a.h * 0.16;
    double ox = (double)a.w * 0.17, oy = (double)a.h * 0.20;
    double ax = (double)a.x, ay = (double)a.y;
    circle(f, a, ax + ox, ay + oy, rc, circ);
    circle(f, a, ax + (double)a.w - ox, ay + oy, rc, circ);
    circle(f, a, ax + ox, ay + (double)a.h - oy, rc, circ);
    circle(f, a, ax + (double)a.w - ox, ay + (double)a.h - oy, rc, circ);
    circle(f, a, ax + (double)a.w / 2.0, ay + (double)a.h / 2.0, R, white);
}

/* ---------------- 3: convergence ---------------- */

static RGB conv_rgb(int idx) {
    RGB w = { 255, 255, 255 }, r = { 255, 0, 0 }, g = { 0, 255, 0 }, b = { 0, 0, 255 };
    switch (idx) { case 1: return r; case 2: return g; case 3: return b; default: return w; }
}

/* Mirror-symmetric lattice positions: both borders (0 and dim-1) are always
   included and interior lines step outward from the centre, so the set of
   positions is invariant under x -> dim-1-x. Even dimensions get a 2 px
   centre line (the two middle pixels), odd dimensions a 1 px centre line. */
static int lattice(int dim, int sp, int *pos, int maxn) {
    int n = 0;
    if (dim <= 0 || maxn < 2) return 0;
    if (sp < 1) sp = 1;
    pos[n++] = 0;
    if (dim > 1) pos[n++] = dim - 1;
    if (dim % 2 == 1) {
        int m = (dim - 1) / 2;
        if (m > 0 && m < dim - 1 && n < maxn) pos[n++] = m;
        for (int k = 1; n + 1 < maxn; k++) {
            int l = m - k * sp, r = m + k * sp;
            if (l <= 0 || r >= dim - 1) break;
            pos[n++] = l;
            pos[n++] = r;
        }
    } else {
        int ml = dim / 2 - 1, mr = dim / 2;
        for (int k = 0; n + 1 < maxn; k++) {
            int l = ml - k * sp, r = mr + k * sp;
            if (l <= 0 || r >= dim - 1) break;
            pos[n++] = l;
            pos[n++] = r;
        }
    }
    /* insertion sort */
    for (int i = 1; i < n; i++) {
        int v = pos[i], j = i - 1;
        while (j >= 0 && pos[j] > v) { pos[j + 1] = pos[j]; j--; }
        pos[j + 1] = v;
    }
    return n;
}

#define LATTICE_MAX 1024

static void hatch(Frame *f, Rect a, int sp, int off, RGB c) {
    int xs[LATTICE_MAX], ys[LATTICE_MAX];
    int nx = lattice(a.w, sp, xs, LATTICE_MAX);
    int ny = lattice(a.h, sp, ys, LATTICE_MAX);
    for (int i = 0; i < nx; i++) {
        int x = xs[i] + off;
        if (x >= 0 && x < a.w) vline(f, a.x + x, a.y, a.y + a.h, c);
    }
    for (int j = 0; j < ny; j++) {
        int y = ys[j] + off;
        if (y >= 0 && y < a.h) hline(f, a.x, a.x + a.w, a.y + y, c);
    }
}

/* Group sorted positions into runs of adjacent pixels (a 2 px centre line is
   one run). Returns run count; r0/r1 are inclusive run bounds. */
static int runs(const int *pos, int n, int *r0, int *r1) {
    int nr = 0;
    for (int i = 0; i < n; i++) {
        if (nr > 0 && pos[i] <= r1[nr - 1] + 1) { if (pos[i] > r1[nr - 1]) r1[nr - 1] = pos[i]; continue; }
        r0[nr] = pos[i]; r1[nr] = pos[i]; nr++;
    }
    return nr;
}

/* Dots sit on lattice intersections and extend one pixel past the line run on
   every side (3x3 on a 1 px line, 4x4 on a 2 px centre crossing), so the dot
   matrix is mirror-symmetric exactly like the crosshatch. */
static void dots(Frame *f, Rect a, int sp, int off, RGB c) {
    int xs[LATTICE_MAX], ys[LATTICE_MAX];
    int x0[LATTICE_MAX], x1[LATTICE_MAX], y0[LATTICE_MAX], y1[LATTICE_MAX];
    int nx = runs(xs, lattice(a.w, sp, xs, LATTICE_MAX), x0, x1);
    int ny = runs(ys, lattice(a.h, sp, ys, LATTICE_MAX), y0, y1);
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            int dx0 = x0[i] - 1 + off, dx1 = x1[i] + 2 + off;   /* exclusive end */
            int dy0 = y0[j] - 1 + off, dy1 = y1[j] + 2 + off;
            if (dx0 < 0) dx0 = 0;
            if (dy0 < 0) dy0 = 0;
            if (dx1 > a.w) dx1 = a.w;
            if (dy1 > a.h) dy1 = a.h;
            if (dx0 < dx1 && dy0 < dy1) fill_rect(f, a.x + dx0, a.y + dy0, a.x + dx1, a.y + dy1, c);
        }
    }
}

static void pat_conv(const CrtState *st, Frame *f, Rect a) {
    fill_rect(f, a.x, a.y, a.x + a.w, a.y + a.h, gray(0));
    int sp = a.h / 12;
    if (sp < 4) sp = 4;
    if (st->conv_color == 4) {
        int off = 2;
        if (st->conv_mode == 0) {
            hatch(f, a, sp, -off, conv_rgb(1));
            hatch(f, a, sp, 0, conv_rgb(2));
            hatch(f, a, sp, off, conv_rgb(3));
        } else {
            dots(f, a, sp, -off, conv_rgb(1));
            dots(f, a, sp, 0, conv_rgb(2));
            dots(f, a, sp, off, conv_rgb(3));
        }
        return;
    }
    RGB c = conv_rgb(st->conv_color);
    if (st->conv_mode == 0) hatch(f, a, sp, 0, c);
    else dots(f, a, sp, 0, c);
}

/* ---------------- 4: IRE staircase + ramp ---------------- */

static void pat_ire(const CrtState *st, Frame *f, Rect a) {
    int half = a.h / 2;
    for (int i = 0; i < 11; i++) {
        int x0 = a.x + (int)(((long)a.w * i + 5L) / 11L);
        int x1 = a.x + (int)(((long)a.w * (i + 1) + 5L) / 11L);
        fill_rect(f, x0, a.y, x1, a.y + half, gray(ire_level((double)i * 10.0, st->range)));
    }
    int ramp_h = (a.h - half) * 2 / 3;
    for (int x = 0; x < a.w; x++) {
        double ire = a.w > 1 ? 100.0 * (double)x / (double)(a.w - 1) : 0.0;
        vline(f, a.x + x, a.y + half, a.y + half + ramp_h, gray(ire_level(ire, st->range)));
    }
    /* 50% gray reference strip with black and white end blocks */
    int ys = a.y + half + ramp_h;
    fill_rect(f, a.x, ys, a.x + a.w, a.y + a.h, gray(ire_level(50.0, st->range)));
    fill_rect(f, a.x, ys, a.x + a.w / 8, a.y + a.h, gray(ire_level(0.0, st->range)));
    fill_rect(f, a.x + a.w - a.w / 8, ys, a.x + a.w, a.y + a.h, gray(ire_level(100.0, st->range)));
}

/* ---------------- 5: sharpness / focus / multiburst ---------------- */

static void focus_target(Frame *f, int cx, int cy, int s, Rect a) {
    /* fine checkerboard square with a crosshair through it */
    int x0 = cx - s, y0 = cy - s;
    for (int y = y0; y < cy + s; y++) {
        for (int x = x0; x < cx + s; x++) {
            if (x < a.x || y < a.y || x >= a.x + a.w || y >= a.y + a.h) continue;
            int chk = ((x - x0) / 2 + (y - y0) / 2) & 1;
            fb_put(f, x, y, chk ? gray(255) : gray(0));
        }
    }
    int arm = s * 2;
    hline(f, cx - arm, cx + arm, cy, gray(255));
    vline(f, cx, cy - arm, cy + arm, gray(255));
    hline(f, cx - arm, cx + arm, cy - 1, gray(0));
    hline(f, cx - arm, cx + arm, cy + 1, gray(0));
}

static void pat_focus(const CrtState *st, Frame *f, Rect a) {
    (void)st;
    fill_rect(f, a.x, a.y, a.x + a.w, a.y + a.h, gray(0));
    static const int widths[6] = { 1, 2, 3, 4, 6, 8 };
    int band_top = a.y + a.h / 4, band_bot = a.y + a.h * 3 / 4;
    int margin = a.w / 16;
    int total = a.w - 2 * margin;
    int gap = a.w / 40;
    int gw = (total - gap * 5) / 6;
    for (int g = 0; g < 6; g++) {
        int x0 = a.x + margin + g * (gw + gap);
        int wpx = widths[g];
        for (int x = x0; x < x0 + gw; x++) {
            int k = ((x - x0) / wpx) & 1;
            vline(f, x, band_top, band_bot, k ? gray(0) : gray(255));
        }
    }
    int s = a.h / 18;
    if (s < 4) s = 4;
    int inset_x = a.w / 9, inset_y = a.h / 9;
    focus_target(f, a.x + inset_x, a.y + inset_y, s, a);
    focus_target(f, a.x + a.w - inset_x, a.y + inset_y, s, a);
    focus_target(f, a.x + inset_x, a.y + a.h - inset_y, s, a);
    focus_target(f, a.x + a.w - inset_x, a.y + a.h - inset_y, s, a);
    focus_target(f, a.x + a.w / 2, a.y + a.h / 2, s, a);
}

/* ---------------- 6: purity ---------------- */

static void pat_purity(const CrtState *st, Frame *f, Rect a) {
    RGB r = { 255, 0, 0 }, g = { 0, 255, 0 }, b = { 0, 0, 255 };
    RGB c;
    switch (st->purity) {
        case 0: c = r; break;
        case 1: c = g; break;
        case 2: c = b; break;
        case 3: c = gray(ire_level(100.0, st->range)); break;
        case 4: c = gray(ire_level(50.0, st->range)); break;
        default: c = gray(ire_level(0.0, st->range)); break;
    }
    fill_rect(f, a.x, a.y, a.x + a.w, a.y + a.h, c);
}

/* ---------------- 7: motion / scroll ---------------- */

static void pat_scroll(const CrtState *st, Frame *f, Rect a) {
    int cell = a.h / 15;
    if (cell < 2) cell = 2;
    long fr = st->scroll_mode == 2 ? st->hold_frame : st->frame;
    int offx = 0, offy = 0;
    if (st->scroll_mode == 0) offx = (int)(fr % (2L * cell));
    else if (st->scroll_mode == 1) offy = (int)(fr % (2L * cell));
    RGB dark = { 24, 24, 40 }, light = { 200, 200, 210 };
    for (int y = a.y; y < a.y + a.h; y++) {
        for (int x = a.x; x < a.x + a.w; x++) {
            int gx = (x - a.x + offx) / cell, gy = (y - a.y + offy) / cell;
            fb_put(f, x, y, ((gx + gy) & 1) ? light : dark);
        }
    }
    /* drop-shadow sprite box: moves horizontally, shadow flips side every frame
       (30 Hz alternation) so field timing / phosphor persistence shows up */
    int bw = a.w / 8, bh = a.h / 6;
    int span = a.w - bw - 8;
    int bx = a.x + 4 + (span > 0 ? (int)((fr * 3L) % span) : 0);
    int by = a.y + a.h / 2 - bh / 2;
    int sh = (fr & 1L) ? 6 : -6;
    fill_rect(f, bx + sh, by + 6, bx + sh + bw, by + 6 + bh, gray(0));
    fill_rect(f, bx, by, bx + bw, by + bh, gray(255));
    rect_outline(f, bx, by, bx + bw - 1, by + bh - 1, (fr & 1L) ? (RGB){ 255, 40, 40 } : (RGB){ 40, 80, 255 });
}

/* ---------------- 8: VCR ---------------- */

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

/* chunky OSD text using the HUD font is drawn by hud.c helpers; declare here */
void osd_text(Frame *f, int x, int y, int scale, RGB c, const char *s);
int osd_text_width(const char *s, int scale);

static void vcr_counter(char *buf, size_t n, long frame) {
    long secs = frame / 60;
    long hh = (secs / 3600) % 100, mm = (secs / 60) % 60, ss = secs % 60;
    buf[0] = (char)('0' + hh / 10); buf[1] = (char)('0' + hh % 10); buf[2] = ':';
    buf[3] = (char)('0' + mm / 10); buf[4] = (char)('0' + mm % 10); buf[5] = ':';
    buf[6] = (char)('0' + ss / 10); buf[7] = (char)('0' + ss % 10); buf[8] = '\0';
    (void)n;
}

static void play_triangle(Frame *f, int x, int y, int s, RGB c) {
    /* right-pointing triangle, height 7*s */
    int hgt = 7 * s;
    for (int row = 0; row < hgt; row++) {
        int d = row < hgt / 2 ? row : hgt - 1 - row;
        int wdt = d + 1;   /* width grows 1 px per row: a proper play glyph */
        fill_rect(f, x, y + row, x + wdt, y + row + 1, c);
    }
}

static void pat_vcr(const CrtState *st, Frame *f, Rect a) {
    RGB white = { 240, 240, 240 }, green = { 120, 255, 140 };
    int sc = a.h / 180;
    if (sc < 1) sc = 1;
    char ctr[16];
    vcr_counter(ctr, sizeof(ctr), st->frame);
    if (st->vcr_mode == 0) {
        RGB blue = { 0x0A, 0x24, 0xB8 };
        fill_rect(f, a.x, a.y, a.x + a.w, a.y + a.h, blue);
        int x = a.x + a.w / 10, y = a.y + a.h / 8;
        osd_text(f, x, y, sc * 2, white, "PLAY");
        play_triangle(f, x + osd_text_width("PLAY", sc * 2) + 2 * sc, y, sc * 2, white);
        osd_text(f, a.x + a.w - a.w / 10 - osd_text_width("SP", sc * 2), y, sc * 2, white, "SP");
        osd_text(f, x, y + 22 * sc, sc * 2, green, ctr);
        osd_text(f, x, a.y + a.h - a.h / 8 - 14 * sc, sc * 2, white, "CH 03");
        osd_text(f, a.x + a.w - a.w / 10 - osd_text_width("TRACKING", sc * 2), a.y + a.h - a.h / 8 - 14 * sc, sc * 2, green, "TRACKING");
        return;
    }
    if (st->vcr_mode == 1) {
        long fr = st->frame;
        int roll = (int)((fr * 2L) % (a.h > 0 ? a.h : 1));
        int tear_y = (int)((fr * 5L) % (a.h > 0 ? a.h : 1));
        int head = a.h / 24;
        for (int y = 0; y < a.h; y++) {
            int yy = (y + roll) % a.h;
            int band = (yy > tear_y - a.h / 40 && yy < tear_y + a.h / 40);
            int shift = band ? (int)(hash32((uint32_t)fr * 31u + (uint32_t)y) % 23u) - 11 : 0;
            for (int x = 0; x < a.w; x++) {
                uint32_t hv = hash32((uint32_t)(x + shift) * 2654435761u ^ (uint32_t)y * 40503u ^ (uint32_t)fr * 69069u);
                uint8_t v = (uint8_t)(hv >> 24);
                if (band) v = (uint8_t)(128 + v / 2);
                if (y >= a.h - head) v = (uint8_t)(hash32(hv ^ 0xABCDu) >> 24); /* head-switching noise */
                fb_put(f, a.x + x, a.y + y, gray(v));
            }
        }
        if (a.h - head > 0) hline(f, a.x, a.x + a.w, a.y + a.h - head - 1, gray(20));
        osd_text(f, a.x + a.w / 10, a.y + a.h / 8, sc * 2, (RGB){ 235, 235, 235 }, "NO SIGNAL");
        osd_text(f, a.x + a.w - a.w / 10 - osd_text_width("CH 03", sc * 2), a.y + a.h / 8, sc * 2, white, "CH 03");
        return;
    }
    /* tracking test: SMPTE bars with simulated chroma bleed + head-switching bar */
    CrtState tmp = *st;
    tmp.pattern = 0;
    tmp.blue_only = false;
    pat_smpte(&tmp, f, a);
    /* horizontal chroma bleed: average color over a small window, keep luma-ish */
    int bleed = a.w / 90 + 2;
    uint8_t *row = malloc((size_t)a.w * 3u);
    if (row) {
        for (int y = a.y; y < a.y + a.h; y++) {
            for (int x = 0; x < a.w; x++) {
                RGB c = fb_get(f, a.x + x, y);
                row[x * 3] = c.r; row[x * 3 + 1] = c.g; row[x * 3 + 2] = c.b;
            }
            int wob = (int)(hash32((uint32_t)y * 77u + (uint32_t)st->frame / 3u) % 5u) - 2;
            for (int x = 0; x < a.w; x++) {
                int xs = x - bleed + wob;
                if (xs < 0) xs = 0;
                if (xs >= a.w) xs = a.w - 1;
                RGB src = fb_get(f, a.x + x, y);
                /* luma from original, chroma from delayed sample */
                int l0 = (299 * src.r + 587 * src.g + 114 * src.b) / 1000;
                int r2 = row[xs * 3], g2 = row[xs * 3 + 1], b2 = row[xs * 3 + 2];
                int l2 = (299 * r2 + 587 * g2 + 114 * b2) / 1000;
                RGB o = { clamp8(l0 + (r2 - l2)), clamp8(l0 + (g2 - l2)), clamp8(l0 + (b2 - l2)) };
                fb_put(f, a.x + x, y, o);
            }
        }
        free(row);
    }
    int head = a.h / 22;
    long fr = st->frame;
    for (int y = a.h - head; y < a.h; y++) {
        int skew = (y - (a.h - head)) * 2;
        for (int x = 0; x < a.w; x++) {
            uint32_t hv = hash32((uint32_t)(x + skew) * 2246822519u ^ (uint32_t)y * 3266489917u ^ (uint32_t)fr);
            RGB c = fb_get(f, a.x + x, a.y + y);
            uint8_t n = (uint8_t)(hv >> 25);
            RGB o = { (uint8_t)(c.r / 2 + n), (uint8_t)(c.g / 2 + n), (uint8_t)(c.b / 2 + n) };
            fb_put(f, a.x + x, a.y + y, o);
        }
    }
    osd_text(f, a.x + a.w / 2 - osd_text_width("SIMULATED VHS FX", sc * 2) / 2, a.y + a.h / 2 - 7 * sc, sc * 2, (RGB){ 255, 255, 255 }, "SIMULATED VHS FX");
}

/* ---------------- top level ---------------- */

void render_pattern(const CrtState *st, Frame *f) {
    Rect a = active_rect(st, f->w, f->h);
    fill_rect(f, 0, 0, f->w, f->h, gray(0));
    switch (st->pattern) {
        case 0: pat_smpte(st, f, a); break;
        case 1: pat_grid(st, f, a); break;
        case 2: pat_conv(st, f, a); break;
        case 3: pat_ire(st, f, a); break;
        case 4: pat_focus(st, f, a); break;
        case 5: pat_purity(st, f, a); break;
        case 6: pat_scroll(st, f, a); break;
        default: pat_vcr(st, f, a); break;
    }
    if (st->hud) hud_draw(st, f, &a);
    if (st->blue_only) {
        /* Blue-gun check: R and G driven to black level, B kept, so the output
           is pure blue (real chroma) for Color / Tint on composite / RF. */
        uint8_t black = st->range == RANGE_STUDIO ? 16 : 0;
        size_t n = (size_t)f->w * (size_t)f->h;
        for (size_t i = 0; i < n; i++) {
            f->px[i * 3u] = black;
            f->px[i * 3u + 1u] = black;
        }
    }
}

void tone_init(ToneGen *t, double freq, int rate, double amp) {
    t->phase = 0.0;
    t->freq = freq;
    t->rate = rate > 0 ? rate : 48000;
    t->amp = amp;
}

int16_t tone_next(ToneGen *t) {
    const double two_pi = 6.283185307179586;
    double v = sin(t->phase) * t->amp;
    t->phase += two_pi * t->freq / (double)t->rate;
    if (t->phase >= two_pi) t->phase -= two_pi;
    if (v > 1.0) v = 1.0;
    if (v < -1.0) v = -1.0;
    return (int16_t)lrint(v * 32767.0);
}
