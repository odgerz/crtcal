#ifndef CRTCAL_H
#define CRTCAL_H

#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CRTCAL_VERSION "1.0.1"
#define NPATTERNS 8

typedef enum { ASPECT_PILLARBOX = 0, ASPECT_FILL = 1 } AspectMode;
typedef enum { RANGE_FULL = 0, RANGE_STUDIO = 1 } RangeMode;
typedef enum { TONE_OFF = 0, TONE_1KHZ = 1, TONE_440HZ = 2 } ToneMode;

typedef struct { uint8_t r, g, b; } RGB;

typedef struct {
    int w, h;          /* full output size */
    uint8_t *px;       /* RGB, top-left origin, w*h*3 */
} Frame;

typedef struct {
    int pattern;       /* 0..7 */
    bool hud;          /* HUD visible */
    int aspect;        /* AspectMode */
    int range;         /* RangeMode */
    bool blue_only;    /* blue-gun filter: pure blue (black, black, b) on every pattern */
    int conv_mode;     /* 0 crosshatch, 1 dots */
    int conv_color;    /* 0 white, 1 red, 2 green, 3 blue, 4 rgb offset */
    int purity;        /* 0 R, 1 G, 2 B, 3 white, 4 50% gray, 5 black */
    int scroll_mode;   /* 0 horizontal, 1 vertical, 2 paused */
    int vcr_mode;      /* 0 blue screen, 1 rolling static, 2 tracking test */
    int tone;          /* ToneMode */
    long frame;        /* animation frame counter (60 fps) */
    long hold_frame;   /* frame frozen when scroll is paused */
} CrtState;

typedef struct { int x, y, w, h; } Rect;

void state_defaults(CrtState *st);

/* Active 4:3 (or full) pattern rectangle inside the output. */
Rect active_rect(const CrtState *st, int w, int h);

/* Level mapping. */
uint8_t ire_level(double ire, int range);          /* IRE -> code value */
uint8_t range_from_full(uint8_t full, int range);  /* remap a full-range code */

/* SMPTE geometry helpers (fractions of the active frame). */
void smpte_bands(int ah, int *top_end, int *mid_end);
int smpte_bottom_edge(int aw, int k);              /* k = 0..28 in 28ths */

/* Render pattern (+HUD if st->hud) into f. */
void render_pattern(const CrtState *st, Frame *f);
void hud_draw(const CrtState *st, Frame *f, const Rect *ar);

/* Audio tone sample generator (pure math, used by the SDL callback and self-test). */
typedef struct { double phase; double freq; int rate; double amp; } ToneGen;
void tone_init(ToneGen *t, double freq, int rate, double amp);
int16_t tone_next(ToneGen *t);

/* Frame helpers */
static inline void fb_put(Frame *f, int x, int y, RGB c) {
    if (x < 0 || y < 0 || x >= f->w || y >= f->h) return;
    size_t i = ((size_t)y * (size_t)f->w + (size_t)x) * 3u;
    f->px[i] = c.r; f->px[i + 1] = c.g; f->px[i + 2] = c.b;
}
static inline RGB fb_get(const Frame *f, int x, int y) {
    RGB c = { 0, 0, 0 };
    if (x < 0 || y < 0 || x >= f->w || y >= f->h) return c;
    size_t i = ((size_t)y * (size_t)f->w + (size_t)x) * 3u;
    c.r = f->px[i]; c.g = f->px[i + 1]; c.b = f->px[i + 2];
    return c;
}

extern const char *const PATTERN_NAMES[NPATTERNS];
extern const char *const PATTERN_SPECS[NPATTERNS];

#endif
