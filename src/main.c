#include "crtcal.h"
#include <SDL2/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

static volatile sig_atomic_t g_signal_quit = 0;
static void on_signal(int sig) { (void)sig; g_signal_quit = 1; }

/* ---------------- PNG writer ---------------- */
static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static bool write_chunk(FILE *fp, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    put_be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    if (fwrite(hdr, 1, 8, fp) != 8) return false;
    if (len && fwrite(data, 1, len, fp) != len) return false;
    uint32_t crc = (uint32_t)crc32(0L, (const Bytef *)type, 4);
    if (len) crc = (uint32_t)crc32(crc, data, len);
    uint8_t c[4];
    put_be32(c, crc);
    return fwrite(c, 1, 4, fp) == 4;
}

static bool save_png_rgb(const char *path, const uint8_t *rgb, int w, int h) {
    if (w <= 0 || h <= 0 || !rgb) return false;
    size_t stride = (size_t)w * 3u;
    size_t raw_len = (stride + 1u) * (size_t)h;
    uint8_t *raw = malloc(raw_len);
    if (!raw) return false;
    for (int y = 0; y < h; y++) {
        raw[(stride + 1u) * (size_t)y] = 0;
        memcpy(raw + (stride + 1u) * (size_t)y + 1u, rgb + stride * (size_t)y, stride);
    }
    uLongf clen = compressBound((uLong)raw_len);
    uint8_t *comp = malloc(clen);
    if (!comp) { free(raw); return false; }
    if (compress2(comp, &clen, raw, (uLong)raw_len, 9) != Z_OK) { free(raw); free(comp); return false; }
    free(raw);
    /* Refuse symlinks (O_NOFOLLOW) and anything that is not a regular file
       (O_NONBLOCK so a FIFO with no reader cannot hang the open). */
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0644);
    if (fd < 0) { free(comp); return false; }
    struct stat sb;
    if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode)) { close(fd); free(comp); return false; }
    FILE *fp = fdopen(fd, "wb");
    if (!fp) { close(fd); free(comp); return false; }
    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    bool ok = fwrite(sig, 1, 8, fp) == 8;
    uint8_t ihdr[13];
    put_be32(ihdr, (uint32_t)w);
    put_be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    ok = ok && write_chunk(fp, "IHDR", ihdr, 13);
    ok = ok && write_chunk(fp, "IDAT", comp, (uint32_t)clen);
    ok = ok && write_chunk(fp, "IEND", NULL, 0);
    if (fclose(fp) != 0) ok = false;
    free(comp);
    return ok;
}

/* ---------------- CLI ---------------- */
typedef struct {
    int pattern;          /* -1 = default */
    bool clean;
    int aspect;           /* -1 default */
    int range;            /* -1 default */
    bool fullscreen;
    const char *shot_path;
    const char *shot_pattern;
    int shot_hud;         /* -1 unset, 0 off, 1 on */
    bool self_test;
    int res_w, res_h;      /* --res WxH, 0 = default */
    bool help;
    char err[160];
} CliOpts;

static int parse_pattern(const char *s) {
    static const char *names[NPATTERNS] = { "smpte", "grid", "convergence", "ire", "focus", "purity", "scroll", "vcr" };
    if (!s || !*s) return -1;
    if (s[0] >= '1' && s[0] <= '8' && s[1] == '\0') return s[0] - '1';
    for (int i = 0; i < NPATTERNS; i++) if (strcmp(s, names[i]) == 0) return i;
    if (strcmp(s, "dots") == 0) return 2;
    return -1;
}

/* Parse "WxH" (also "WXH"); both dimensions 64..8192. */
static bool parse_res(const char *v, int *w, int *h) {
    if (!v || !*v) return false;
    char *end = NULL;
    errno = 0;
    long lw = strtol(v, &end, 10);
    if (errno != 0 || end == v || (*end != 'x' && *end != 'X')) return false;
    const char *hv = end + 1;
    if (*hv < '0' || *hv > '9') return false;
    errno = 0;
    long lh = strtol(hv, &end, 10);
    if (errno != 0 || *end != '\0') return false;
    if (lw < 64 || lw > 8192 || lh < 64 || lh > 8192) return false;
    *w = (int)lw; *h = (int)lh;
    return true;
}

static int parse_cli(int argc, char **argv, CliOpts *o) {
    memset(o, 0, sizeof(*o));
    o->pattern = -1; o->aspect = -1; o->range = -1; o->shot_hud = -1;
    bool pat_given = false, shotpat_given = false, shothud_given = false;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--self-test") == 0) o->self_test = true;
        else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) o->help = true;
        else if (strcmp(a, "--clean") == 0) o->clean = true;
        else if (strcmp(a, "--fullscreen") == 0) o->fullscreen = true;
        else if (strcmp(a, "--pattern") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --pattern needs a value"); return 2; }
            o->pattern = parse_pattern(argv[++i]); pat_given = true;
            if (o->pattern < 0) { snprintf(o->err, sizeof(o->err), "Error: --pattern must be 1..8 or smpte|grid|convergence|dots|ire|focus|purity|scroll|vcr"); return 2; }
        } else if (strcmp(a, "--aspect") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --aspect needs a value"); return 2; }
            const char *v = argv[++i];
            if (strcmp(v, "pillarbox") == 0) o->aspect = ASPECT_PILLARBOX;
            else if (strcmp(v, "fill") == 0) o->aspect = ASPECT_FILL;
            else { snprintf(o->err, sizeof(o->err), "Error: --aspect must be pillarbox or fill"); return 2; }
        } else if (strcmp(a, "--range") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --range needs a value"); return 2; }
            const char *v = argv[++i];
            if (strcmp(v, "full") == 0) o->range = RANGE_FULL;
            else if (strcmp(v, "studio") == 0) o->range = RANGE_STUDIO;
            else { snprintf(o->err, sizeof(o->err), "Error: --range must be full or studio"); return 2; }
        } else if (strcmp(a, "--screenshot") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --screenshot needs a path"); return 2; }
            o->shot_path = argv[++i];
            if (!o->shot_path[0]) { snprintf(o->err, sizeof(o->err), "Error: --screenshot path is empty"); return 2; }
        } else if (strcmp(a, "--screenshot-pattern") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --screenshot-pattern needs a value"); return 2; }
            o->shot_pattern = argv[++i]; shotpat_given = true;
            if (parse_pattern(o->shot_pattern) < 0) { snprintf(o->err, sizeof(o->err), "Error: --screenshot-pattern must be 1..8 or a pattern name"); return 2; }
        } else if (strcmp(a, "--res") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --res needs a value WxH"); return 2; }
            const char *v = argv[++i];
            if (!parse_res(v, &o->res_w, &o->res_h)) { snprintf(o->err, sizeof(o->err), "Error: --res must be WxH with W 64..8192 and H 64..8192 (e.g. 720x480)"); return 2; }
        } else if (strcmp(a, "--screenshot-hud") == 0) {
            if (i + 1 >= argc) { snprintf(o->err, sizeof(o->err), "Error: --screenshot-hud needs a value"); return 2; }
            const char *v = argv[++i]; shothud_given = true;
            if (strcmp(v, "on") == 0) o->shot_hud = 1;
            else if (strcmp(v, "off") == 0) o->shot_hud = 0;
            else { snprintf(o->err, sizeof(o->err), "Error: --screenshot-hud must be on or off"); return 2; }
        } else {
            snprintf(o->err, sizeof(o->err), "Error: unknown option %s", a);
            return 2;
        }
    }
    (void)pat_given;
    if ((shotpat_given || shothud_given) && !o->shot_path) {
        snprintf(o->err, sizeof(o->err), "Error: --screenshot-pattern/--screenshot-hud require --screenshot");
        return 2;
    }
    return 0;
}

static void usage(void) {
    printf("crtcal %s - CRT & VHS test-pattern generator (Section-09 bench)\n", CRTCAL_VERSION);
    printf("Usage: crtcal [options]\n");
    printf("  --pattern <1..8|smpte|grid|convergence|dots|ire|focus|purity|scroll|vcr>\n");
    printf("  --clean                 start with the HUD hidden\n");
    printf("  --aspect <pillarbox|fill>\n");
    printf("  --range <full|studio>\n");
    printf("  --fullscreen            start fullscreen (HUD hidden unless toggled)\n");
    printf("  --res <WxH>             windowed / screenshot size (default 1280x720)\n");
    printf("  --screenshot <file.png> [--screenshot-pattern <name>] [--screenshot-hud <on|off>]\n");
    printf("  --self-test             run the deterministic self-test\n");
    printf("  --help\n");
}

/* ---------------- audio ---------------- */
static SDL_AudioDeviceID g_audio = 0;
static ToneGen g_tone;
static volatile int g_tone_mode = TONE_OFF;

static void audio_cb(void *ud, Uint8 *stream, int len) {
    (void)ud;
    int16_t *out = (int16_t *)(void *)stream;
    int n = len / (int)sizeof(int16_t);
    int mode = g_tone_mode;
    for (int i = 0; i < n; i++) out[i] = mode == TONE_OFF ? 0 : tone_next(&g_tone);
}

static void audio_init(void) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return;
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audio_cb;
    g_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (g_audio) {
        tone_init(&g_tone, 1000.0, have.freq, 0.20);
        SDL_PauseAudioDevice(g_audio, 0);
    }
}

static void audio_set(int mode) {
    if (g_audio) SDL_LockAudioDevice(g_audio);
    if (mode == TONE_1KHZ) g_tone.freq = 1000.0;
    if (mode == TONE_440HZ) g_tone.freq = 440.0;
    g_tone_mode = mode;
    if (g_audio) SDL_UnlockAudioDevice(g_audio);
}

static void audio_shutdown(void) {
    if (g_audio) { SDL_CloseAudioDevice(g_audio); g_audio = 0; }
}

/* ---------------- SDL_Renderer present (no OpenGL) ----------------
   Pure SDL_Renderer + 32-bit streaming texture. Works on the Buster legacy
   DispmanX driver (SDL_VIDEODRIVER=rpi), KMSDRM, X11/Wayland and dummy. */
typedef struct {
    SDL_Renderer *ren;
    SDL_Texture *tex;
    SDL_PixelFormat *fmt;
    int w, h;
} Presenter;

static SDL_Renderer *create_renderer(SDL_Window *win, bool vsync) {
    SDL_Renderer *ren = NULL;
    if (vsync) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    return ren;
}

static void presenter_drop_texture(Presenter *pr) {
    if (pr->tex) { SDL_DestroyTexture(pr->tex); pr->tex = NULL; }
    pr->w = 0; pr->h = 0;
}

static bool presenter_init(Presenter *pr, SDL_Window *win, bool vsync) {
    memset(pr, 0, sizeof(*pr));
    /* Nearest-neighbor, pixel-exact scaling (must be set before textures exist). */
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    pr->ren = create_renderer(win, vsync);
    if (!pr->ren) return false;
    pr->fmt = SDL_AllocFormat(SDL_PIXELFORMAT_ARGB8888);
    if (!pr->fmt) { SDL_DestroyRenderer(pr->ren); pr->ren = NULL; return false; }
    return true;
}

static void presenter_shutdown(Presenter *pr) {
    presenter_drop_texture(pr);
    if (pr->fmt) { SDL_FreeFormat(pr->fmt); pr->fmt = NULL; }
    if (pr->ren) { SDL_DestroyRenderer(pr->ren); pr->ren = NULL; }
}

/* Output size in real pixels (falls back to the window size). */
static void output_size(const Presenter *pr, SDL_Window *win, int *w, int *h) {
    int ow = 0, oh = 0;
    if (!pr->ren || SDL_GetRendererOutputSize(pr->ren, &ow, &oh) != 0 || ow <= 0 || oh <= 0)
        SDL_GetWindowSize(win, &ow, &oh);
    *w = ow; *h = oh;
}

/* Pack the RGB24 CPU framebuffer into the locked 32-bit streaming texture. */
static bool presenter_upload(Presenter *pr, const Frame *f) {
    if (!pr->tex || pr->w != f->w || pr->h != f->h) {
        presenter_drop_texture(pr);
        pr->tex = SDL_CreateTexture(pr->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, f->w, f->h);
        if (!pr->tex) return false;
        pr->w = f->w; pr->h = f->h;
    }
    void *pixels = NULL;
    int pitch = 0;
    if (SDL_LockTexture(pr->tex, NULL, &pixels, &pitch) != 0) {
        /* Texture may have been lost on a device reset: recreate once. */
        presenter_drop_texture(pr);
        pr->tex = SDL_CreateTexture(pr->ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, f->w, f->h);
        if (!pr->tex) return false;
        pr->w = f->w; pr->h = f->h;
        if (SDL_LockTexture(pr->tex, NULL, &pixels, &pitch) != 0) return false;
    }
    if (pitch < f->w * 4) { SDL_UnlockTexture(pr->tex); return false; }
    for (int y = 0; y < f->h; y++) {
        uint8_t *dst = (uint8_t *)pixels + (size_t)y * (size_t)pitch;
        const uint8_t *src = f->px + (size_t)y * (size_t)f->w * 3u;
        for (int x = 0; x < f->w; x++) {
            Uint32 v = SDL_MapRGB(pr->fmt, src[0], src[1], src[2]);
            memcpy(dst + (size_t)x * 4u, &v, 4u);
            src += 3;
        }
    }
    SDL_UnlockTexture(pr->tex);
    return true;
}

static bool present(Presenter *pr, const Frame *f) {
    if (!presenter_upload(pr, f)) return false;
    SDL_SetRenderDrawColor(pr->ren, 0, 0, 0, 255);
    SDL_RenderClear(pr->ren);
    /* 1:1 when the texture matches the output; nearest scaling otherwise. */
    if (SDL_RenderCopy(pr->ren, pr->tex, NULL, NULL) != 0) return false;
    SDL_RenderPresent(pr->ren);
    return true;
}

static bool frame_resize(Frame *f, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (f->px && f->w == w && f->h == h) return true;
    size_t n = (size_t)w * (size_t)h * 3u;
    uint8_t *p = realloc(f->px, n);
    if (!p) return false;
    f->px = p; f->w = w; f->h = h;
    return true;
}

/* ---------------- self test ---------------- */
static int g_pass = 0, g_fail = 0;
static void check(bool cond, const char *msg) {
    if (cond) g_pass++;
    else { g_fail++; printf("FAIL: %s\n", msg); }
}

static bool rgb_eq(RGB c, int r, int g, int b) { return c.r == r && c.g == g && c.b == b; }

static Frame mkframe(int w, int h) {
    Frame f = { w, h, NULL };
    f.px = calloc((size_t)w * (size_t)h * 3u, 1);
    return f;
}

static bool frames_equal(const Frame *a, const Frame *b) {
    if (a->w != b->w || a->h != b->h) return false;
    return memcmp(a->px, b->px, (size_t)a->w * (size_t)a->h * 3u) == 0;
}

static int run_self_test(void) {
    char tmpl[] = "/tmp/crtcal_selftest_XXXXXX";
    char *dir = mkdtemp(tmpl);
    check(dir != NULL, "mkdtemp scratch dir");

    const int W = 1280, H = 720;
    Frame f = mkframe(W, H), g = mkframe(W, H);
    check(f.px && g.px, "frame alloc");
    if (!f.px || !g.px) { printf("crtcal self-test: %d/%d passed\n", g_pass, g_pass + g_fail); return 1; }

    CrtState st;
    state_defaults(&st);
    st.hud = false;

    /* defaults */
    check(st.pattern == 0, "default pattern SMPTE");
    check(st.tone == TONE_OFF, "tone muted by default");
    check(st.range == RANGE_FULL, "default range full");
    check(st.aspect == ASPECT_PILLARBOX, "default aspect pillarbox");

    /* active rect */
    Rect a = active_rect(&st, W, H);
    check(a.w == 960 && a.h == 720 && a.x == 160 && a.y == 0, "1280x720 pillarbox is centered 960x720");
    st.aspect = ASPECT_FILL;
    a = active_rect(&st, W, H);
    check(a.w == W && a.h == H && a.x == 0, "fill uses whole output");
    st.aspect = ASPECT_PILLARBOX;
    a = active_rect(&st, 640, 480);
    check(a.w == 640 && a.h == 480 && a.x == 0 && a.y == 0, "640x480 pillarbox fills 4:3 output");
    a = active_rect(&st, 320, 240);
    check(a.w == 320 && a.h == 240, "320x240 pillarbox fills");
    a = active_rect(&st, 800, 800);
    check(a.w == 800 && a.h == 600 && a.y == 100, "tall output letterboxes to 4:3");

    /* IRE mapping */
    check(ire_level(0, RANGE_FULL) == 0 && ire_level(100, RANGE_FULL) == 255, "full range 0/100 IRE");
    check(ire_level(50, RANGE_FULL) == 128, "full range 50 IRE = 128");
    check(ire_level(0, RANGE_STUDIO) == 16 && ire_level(100, RANGE_STUDIO) == 235, "studio 0/100 IRE");
    check(ire_level(-4, RANGE_STUDIO) == 7 && ire_level(4, RANGE_STUDIO) == 26, "studio PLUGE -4/+4 = 7/26");
    check(ire_level(-4, RANGE_FULL) == 0 && ire_level(4, RANGE_FULL) == 10, "full PLUGE clips -4 to 0, +4 = 10");
    check(range_from_full(191, RANGE_FULL) == 191, "75% bars unchanged in full range");
    check(range_from_full(255, RANGE_STUDIO) == 235 && range_from_full(0, RANGE_STUDIO) == 16, "studio remap endpoints");
    check(range_from_full(191, RANGE_STUDIO) == 180, "studio 75% = 180");

    /* SMPTE geometry */
    int te, me;
    smpte_bands(720, &te, &me);
    check(te == 480, "SMPTE top band ends at 2/3");
    check(me == 540, "SMPTE bottom 25% starts at 75%");
    check(smpte_bottom_edge(960, 0) == 0 && smpte_bottom_edge(960, 8) == 960, "bottom edges span frame");
    check(smpte_bottom_edge(1120, 1) == 200, "bottom -I ends at 5/28");
    check(smpte_bottom_edge(1120, 4) == 800, "PLUGE region starts at 20/28");
    check(smpte_bottom_edge(1120, 7) == 960, "PLUGE region ends at 24/28");

    /* SMPTE pixel colors, pillarbox 1280x720 */
    render_pattern(&st, &f);
    a = active_rect(&st, W, H);
    static const int bar_rgb[7][3] = {
        {191,191,191},{191,191,0},{0,191,191},{0,191,0},{191,0,191},{191,0,0},{0,0,191}
    };
    for (int i = 0; i < 7; i++) {
        int x = a.x + (int)(((long)a.w * (2 * i + 1)) / 14L);
        RGB c = fb_get(&f, x, a.y + 200);
        char msg[80];
        snprintf(msg, sizeof(msg), "SMPTE top bar %d exact 75%% color", i);
        check(rgb_eq(c, bar_rgb[i][0], bar_rgb[i][1], bar_rgb[i][2]), msg);
    }
    static const int cast_rgb[7][3] = {
        {0,0,191},{16,16,16},{191,0,191},{16,16,16},{0,191,191},{16,16,16},{191,191,191}
    };
    /* castellations black is 0 IRE: full range -> 0 */
    for (int i = 0; i < 7; i++) {
        int x = a.x + (int)(((long)a.w * (2 * i + 1)) / 14L);
        RGB c = fb_get(&f, x, a.y + 510);
        int er = cast_rgb[i][0], eg = cast_rgb[i][1], eb = cast_rgb[i][2];
        if (i % 2 == 1) { er = eg = eb = 0; }
        char msg[80];
        snprintf(msg, sizeof(msg), "SMPTE castellation %d", i);
        check(rgb_eq(c, er, eg, eb), msg);
    }
    int by = a.y + 640;
    struct { int k; int r, g, b; const char *n; } bseg[] = {
        { 0, 0, 63, 105, "-I" }, { 1, 255, 255, 255, "100% white" }, { 2, 65, 0, 119, "+Q" },
        { 3, 0, 0, 0, "black" }, { 4, 0, 0, 0, "PLUGE -4 (full clips)" }, { 5, 0, 0, 0, "PLUGE 0" },
        { 6, 10, 10, 10, "PLUGE +4" }, { 7, 0, 0, 0, "trailing black" }
    };
    for (int i = 0; i < 8; i++) {
        int x0 = smpte_bottom_edge(a.w, bseg[i].k), x1 = smpte_bottom_edge(a.w, bseg[i].k + 1);
        RGB c = fb_get(&f, a.x + (x0 + x1) / 2, by);
        char msg[80];
        snprintf(msg, sizeof(msg), "SMPTE bottom %s", bseg[i].n);
        check(rgb_eq(c, bseg[i].r, bseg[i].g, bseg[i].b), msg);
    }
    /* pillarbox bars are pure black */
    bool pb = true;
    for (int y = 0; y < H; y += 7) { RGB c = fb_get(&f, 10, y); if (c.r | c.g | c.b) pb = false; c = fb_get(&f, W - 10, y); if (c.r | c.g | c.b) pb = false; }
    check(pb, "pillarbox side bars are black");

    /* studio range SMPTE PLUGE exact values */
    st.range = RANGE_STUDIO;
    render_pattern(&st, &g);
    for (int i = 4; i <= 6; i++) {
        int x0 = smpte_bottom_edge(a.w, i), x1 = smpte_bottom_edge(a.w, i + 1);
        RGB c = fb_get(&g, a.x + (x0 + x1) / 2, by);
        int want = i == 4 ? 7 : i == 5 ? 16 : 26;
        char msg[80];
        snprintf(msg, sizeof(msg), "studio PLUGE segment %d = %d", i, want);
        check(c.r == want && c.g == want && c.b == want, msg);
    }
    {
        RGB c = fb_get(&g, a.x + a.w / 14, a.y + 200);
        check(c.r == 180 && c.g == 180 && c.b == 180, "studio 75% gray bar = 180");
        int x0 = smpte_bottom_edge(a.w, 3), x1 = smpte_bottom_edge(a.w, 4);
        c = fb_get(&g, a.x + (x0 + x1) / 2, by);
        check(c.r == 16, "studio bottom black = 16");
    }
    st.range = RANGE_FULL;

    /* blue-only: pure blue (black, black, c.b) in both ranges, all patterns */
    for (int rng = 0; rng < 2; rng++) {
        int black = rng ? 16 : 0;
        st.range = rng;
        for (int p = 0; p < NPATTERNS; p++) {
            st.pattern = p;
            st.blue_only = false;
            render_pattern(&st, &f);
            st.blue_only = true;
            render_pattern(&st, &g);
            bool pure = true, kept_b = true;
            size_t npx = (size_t)W * (size_t)H;
            for (size_t i = 0; i < npx; i++) {
                if (g.px[i*3] != black || g.px[i*3+1] != black) pure = false;
                if (g.px[i*3+2] != f.px[i*3+2]) kept_b = false;
            }
            char msg[96];
            snprintf(msg, sizeof(msg), "blue-only pattern %d %s: R=G=black level %d", p + 1, rng ? "studio" : "full", black);
            check(pure, msg);
            snprintf(msg, sizeof(msg), "blue-only pattern %d %s: blue channel preserved", p + 1, rng ? "studio" : "full");
            check(kept_b, msg);
        }
    }
    st.pattern = 0;
    st.range = RANGE_FULL;
    st.blue_only = true;
    render_pattern(&st, &g);
    {
        RGB bluebar = fb_get(&g, a.x + a.w - a.w / 14, a.y + 200);
        RGB redbar = fb_get(&g, a.x + (int)(((long)a.w * 11) / 14L), a.y + 200);
        RGB yel = fb_get(&g, a.x + (int)(((long)a.w * 3) / 14L), a.y + 200);
        RGB wht = fb_get(&g, a.x + a.w / 14, a.y + 200);
        check(rgb_eq(bluebar, 0, 0, 191), "blue-only keeps blue bar pure blue 191");
        check(rgb_eq(redbar, 0, 0, 0), "blue-only turns red bar black");
        check(rgb_eq(yel, 0, 0, 0), "blue-only turns yellow bar black");
        check(rgb_eq(wht, 0, 0, 191), "blue-only gray bar becomes pure blue 191");
    }
    st.range = RANGE_STUDIO;
    render_pattern(&st, &g);
    {
        RGB wht = fb_get(&g, a.x + a.w / 14, a.y + 200);
        RGB yel = fb_get(&g, a.x + (int)(((long)a.w * 3) / 14L), a.y + 200);
        check(rgb_eq(wht, 16, 16, 180), "studio blue-only gray bar is (16,16,180)");
        check(rgb_eq(yel, 16, 16, 16), "studio blue-only yellow bar is studio black (16,16,16)");
    }
    st.range = RANGE_FULL;
    st.blue_only = false;

    /* exact SMPTE EG 1-1990 -I / +Q in studio range */
    st.pattern = 0;
    st.range = RANGE_STUDIO;
    render_pattern(&st, &g);
    {
        int x0 = smpte_bottom_edge(a.w, 0), x1 = smpte_bottom_edge(a.w, 1);
        RGB c = fb_get(&g, a.x + (x0 + x1) / 2, by);
        check(rgb_eq(c, 16, 70, 106), "studio -I = (16,70,106)");
        x0 = smpte_bottom_edge(a.w, 2); x1 = smpte_bottom_edge(a.w, 3);
        c = fb_get(&g, a.x + (x0 + x1) / 2, by);
        check(rgb_eq(c, 72, 16, 118), "studio +Q = (72,16,118)");
    }
    st.range = RANGE_FULL;
    render_pattern(&st, &g);
    {
        int x0 = smpte_bottom_edge(a.w, 0), x1 = smpte_bottom_edge(a.w, 1);
        RGB c = fb_get(&g, a.x + (x0 + x1) / 2, by);
        check(rgb_eq(c, 0, 63, 105), "full -I = (0,63,105)");
        x0 = smpte_bottom_edge(a.w, 2); x1 = smpte_bottom_edge(a.w, 3);
        c = fb_get(&g, a.x + (x0 + x1) / 2, by);
        check(rgb_eq(c, 65, 0, 119), "full +Q = (65,0,119)");
    }

    /* grid symmetry */
    st.pattern = 1;
    render_pattern(&st, &f);
    {
        bool sym_h = true, sym_v = true;
        for (int y = a.y; y < a.y + a.h; y++) {
            for (int x = a.x; x < a.x + a.w; x++) {
                RGB c1 = fb_get(&f, x, y);
                RGB c2 = fb_get(&f, a.x + a.w - 1 - (x - a.x), y);
                RGB c3 = fb_get(&f, x, a.y + a.h - 1 - (y - a.y));
                if (!rgb_eq(c1, c2.r, c2.g, c2.b)) sym_h = false;
                if (!rgb_eq(c1, c3.r, c3.g, c3.b)) sym_v = false;
            }
        }
        check(sym_h, "grid is left/right symmetric");
        check(sym_v, "grid is top/bottom symmetric");
        RGB edge = fb_get(&f, a.x, a.y + 100);
        check(rgb_eq(edge, 255, 255, 255), "grid outer edge white");
        int ix5 = (int)(((long)a.w * 5L + 50L) / 100L);
        RGB r5 = fb_get(&f, a.x + ix5, a.y + a.h / 2 - 100);
        check(rgb_eq(r5, 255, 0, 0), "5% safe border red");
        int iy10 = (int)(((long)a.h * 10L + 50L) / 100L);
        RGB c10 = fb_get(&f, a.x + a.w / 2 - 200, a.y + iy10);
        check(rgb_eq(c10, 0, 128, 160), "10% title-safe border dim cyan");
        /* center crosshair bold */
        RGB cc = fb_get(&f, a.x + a.w / 2, a.y + 20);
        check(rgb_eq(cc, 255, 255, 255), "center vertical crosshair white");
        RGB cc2 = fb_get(&f, a.x + a.w / 2 - 1, a.y + 20);
        check(rgb_eq(cc2, 255, 255, 255), "center crosshair is bold (2px, symmetric)");
        /* circle: center circle radius ~0.5h, sample rightmost point */
        double R = (double)a.h * 0.5 - 2.0;
        int px = (int)((double)a.x + (double)a.w / 2.0 + R);
        bool found = false;
        for (int dx = -2; dx <= 2; dx++) { RGB c = fb_get(&f, px + dx, a.y + a.h / 2); if (c.r > 200 && c.g > 200) found = true; }
        check(found, "center geometry circle present at radius");
        /* circle roundness: top point at same radius */
        int py = (int)((double)a.y + (double)a.h / 2.0 - R);
        found = false;
        for (int dy = -2; dy <= 2; dy++) { RGB c = fb_get(&f, a.x + a.w / 2, py + dy); if (c.r > 200) found = true; }
        check(found, "center circle reaches same radius vertically");
    }

    /* convergence colors */
    st.pattern = 2;
    static const int prim[4][3] = { {255,255,255},{255,0,0},{0,255,0},{0,0,255} };
    for (int mode = 0; mode < 2; mode++) {
        for (int col = 0; col < 4; col++) {
            st.conv_mode = mode; st.conv_color = col;
            render_pattern(&st, &g);
            bool only = true, any = false;
            for (int y = a.y; y < a.y + a.h; y++) {
                for (int x = a.x; x < a.x + a.w; x++) {
                    RGB c = fb_get(&g, x, y);
                    if (!(c.r | c.g | c.b)) continue;
                    any = true;
                    if (!rgb_eq(c, prim[col][0], prim[col][1], prim[col][2])) only = false;
                }
            }
            char msg[80];
            snprintf(msg, sizeof(msg), "convergence %s color %d pure", mode ? "dots" : "hatch", col);
            check(any && only, msg);
        }
    }
    st.conv_color = 4; st.conv_mode = 0;
    render_pattern(&st, &g);
    {
        bool r = false, gg = false, b = false, other = false;
        for (size_t i = 0; i < (size_t)W * (size_t)H; i++) {
            RGB c = { g.px[i*3], g.px[i*3+1], g.px[i*3+2] };
            if (!(c.r | c.g | c.b)) continue;
            if (rgb_eq(c, 255, 0, 0)) r = true;
            else if (rgb_eq(c, 0, 255, 0)) gg = true;
            else if (rgb_eq(c, 0, 0, 255)) b = true;
            else other = true;
        }
        check(r && gg && b, "RGB offset test contains R, G and B lines");
        check(!other, "RGB offset test has no mixed colors");
    }
    st.conv_color = 0;

    /* IRE staircase monotonic */
    st.pattern = 3;
    for (int rng = 0; rng < 2; rng++) {
        st.range = rng;
        render_pattern(&st, &g);
        int prev = -1;
        bool mono = true, exact = true;
        for (int i = 0; i < 11; i++) {
            int x = a.x + (int)(((long)a.w * (2 * i + 1)) / 22L);
            RGB c = fb_get(&g, x, a.y + a.h / 4);
            if (c.r <= prev) mono = false;
            prev = c.r;
            if (c.r != ire_level(i * 10.0, rng) || c.r != c.g || c.g != c.b) exact = false;
        }
        check(mono, rng ? "studio staircase strictly increasing" : "full staircase strictly increasing");
        check(exact, rng ? "studio staircase exact levels" : "full staircase exact levels");
        RGB first = fb_get(&g, a.x + 2, a.y + a.h / 4);
        RGB last = fb_get(&g, a.x + a.w - 3, a.y + a.h / 4);
        check(first.r == (rng ? 16 : 0), "staircase starts at 0 IRE");
        check(last.r == (rng ? 235 : 255), "staircase ends at 100 IRE");
        /* ramp monotonic */
        bool rmono = true;
        int pv = -1;
        int ry = a.y + a.h / 2 + (a.h - a.h / 2) / 3;
        for (int x = a.x; x < a.x + a.w; x++) {
            RGB c = fb_get(&g, x, ry);
            if (c.r < pv) rmono = false;
            pv = c.r;
        }
        check(rmono, rng ? "studio ramp monotonic" : "full ramp monotonic");
        RGB rl = fb_get(&g, a.x, ry), rr = fb_get(&g, a.x + a.w - 1, ry);
        check(rl.r == (rng ? 16 : 0) && rr.r == (rng ? 235 : 255), "ramp spans 0..100 IRE");
    }
    st.range = RANGE_FULL;

    /* focus pattern has black and white */
    st.pattern = 4;
    render_pattern(&st, &g);
    {
        long nb = 0, nw = 0;
        for (size_t i = 0; i < (size_t)W * (size_t)H; i++) {
            if (g.px[i*3] == 0 && g.px[i*3+1] == 0 && g.px[i*3+2] == 0) nb++;
            if (g.px[i*3] == 255 && g.px[i*3+1] == 255 && g.px[i*3+2] == 255) nw++;
        }
        check(nb > 1000 && nw > 1000, "focus/multiburst has black and white detail");
        /* 1px burst: adjacent pixels alternate in first group */
        int band_y = a.y + a.h / 2 - 100;
        int margin = a.w / 16;
        int x0 = a.x + margin;
        RGB p0 = fb_get(&g, x0, band_y), p1 = fb_get(&g, x0 + 1, band_y), p2 = fb_get(&g, x0 + 2, band_y);
        check(p0.r == 255 && p1.r == 0 && p2.r == 255, "multiburst first group alternates every pixel");
    }

    /* purity uniformity */
    st.pattern = 5;
    static const int pur[6][3] = { {255,0,0},{0,255,0},{0,0,255},{255,255,255},{128,128,128},{0,0,0} };
    for (int p = 0; p < 6; p++) {
        st.purity = p;
        render_pattern(&st, &g);
        bool uni = true;
        for (int y = a.y; y < a.y + a.h; y++)
            for (int x = a.x; x < a.x + a.w; x++) {
                RGB c = fb_get(&g, x, y);
                if (!rgb_eq(c, pur[p][0], pur[p][1], pur[p][2])) uni = false;
            }
        char msg[64];
        snprintf(msg, sizeof(msg), "purity field %d uniform exact color", p);
        check(uni, msg);
    }
    st.purity = 0;

    /* scroll animates, pause freezes */
    st.pattern = 6;
    st.scroll_mode = 0; st.frame = 0;
    render_pattern(&st, &f);
    st.frame = 5;
    render_pattern(&st, &g);
    check(!frames_equal(&f, &g), "horizontal scroll changes between frames");
    st.scroll_mode = 2; st.frame = 0;
    render_pattern(&st, &f);
    st.frame = 9;
    render_pattern(&st, &g);
    check(frames_equal(&f, &g), "paused scroll is static");
    st.scroll_mode = 1; st.frame = 0;
    render_pattern(&st, &f);
    st.frame = 3;
    render_pattern(&st, &g);
    check(!frames_equal(&f, &g), "vertical scroll changes between frames");
    st.scroll_mode = 0; st.frame = 0;

    /* VCR modes */
    st.pattern = 7;
    for (int v = 0; v < 3; v++) {
        st.vcr_mode = v;
        render_pattern(&st, &g);
        long nonblack = 0;
        for (int y = a.y; y < a.y + a.h; y += 2)
            for (int x = a.x; x < a.x + a.w; x += 2) { RGB c = fb_get(&g, x, y); if (c.r | c.g | c.b) nonblack++; }
        char msg[64];
        snprintf(msg, sizeof(msg), "VCR mode %d renders content", v);
        check(nonblack > 1000, msg);
    }
    st.vcr_mode = 0;
    render_pattern(&st, &g);
    {
        RGB c = fb_get(&g, a.x + a.w / 2, a.y + a.h / 2);
        check(rgb_eq(c, 0x0A, 0x24, 0xB8), "VCR blue screen is royal blue #0A24B8");
    }
    st.vcr_mode = 1;
    st.frame = 0; render_pattern(&st, &f);
    st.frame = 7; render_pattern(&st, &g);
    check(!frames_equal(&f, &g), "VHS static animates");
    {
        bool mono = true;
        for (size_t i = 0; i < (size_t)W * (size_t)H; i++)
            if (g.px[i*3] != g.px[i*3+1] || g.px[i*3+1] != g.px[i*3+2]) mono = false;
        check(mono, "VHS static is monochrome");
    }
    st.vcr_mode = 0; st.frame = 0;

    /* HUD bleed: HUD off must equal a render that never had HUD, for every pattern */
    for (int p = 0; p < NPATTERNS; p++) {
        CrtState s1, s2;
        state_defaults(&s1);
        s1.hud = false; s1.pattern = p; s1.frame = 12;
        s2 = s1;
        render_pattern(&s1, &f);
        s2.hud = false;
        render_pattern(&s2, &g);
        char msg[80];
        snprintf(msg, sizeof(msg), "pattern %d HUD off is deterministic", p + 1);
        check(frames_equal(&f, &g), msg);
        s2.hud = true;
        render_pattern(&s2, &g);
        snprintf(msg, sizeof(msg), "pattern %d HUD on differs from HUD off", p + 1);
        check(!frames_equal(&f, &g), msg);
        /* HUD only touches top and bottom bands: middle rows identical */
        bool mid_same = true;
        int top_limit = 12 * 2 + 30 * 2 + 2;
        int bot_limit = H - (24 * 2) - 3;
        for (int y = top_limit; y < bot_limit && mid_same; y++) {
            if (memcmp(f.px + (size_t)y * (size_t)W * 3u, g.px + (size_t)y * (size_t)W * 3u, (size_t)W * 3u) != 0) mid_same = false;
        }
        snprintf(msg, sizeof(msg), "pattern %d HUD confined to top/bottom chrome", p + 1);
        check(mid_same, msg);
    }
    /* explicit: hud flag false draws nothing even if called through hud_draw */
    {
        state_defaults(&st);
        st.hud = false; st.pattern = 1;
        render_pattern(&st, &f);
        Rect ar = active_rect(&st, W, H);
        hud_draw(&st, &f, &ar);
        render_pattern(&st, &g);
        check(frames_equal(&f, &g), "hud_draw is a no-op when HUD is off");
    }

    /* tone generator */
    {
        ToneGen t;
        tone_init(&t, 1000.0, 48000, 0.2);
        int16_t s0 = tone_next(&t);
        check(s0 == 0, "tone starts at zero crossing");
        int16_t mx = 0;
        int crossings = 0;
        int16_t prev = s0;
        int N = 48000;
        for (int i = 1; i < N; i++) {
            int16_t s = tone_next(&t);
            if (s > mx) mx = s;
            if (prev < 0 && s >= 0) crossings++;
            prev = s;
        }
        check(crossings >= 998 && crossings <= 1000, "1 kHz tone has ~1000 cycles per second");
        check(mx > 6400 && mx < 6700, "tone amplitude about 0.2 full scale");
        tone_init(&t, 440.0, 48000, 0.2);
        crossings = 0; prev = tone_next(&t);
        for (int i = 1; i < N; i++) { int16_t s = tone_next(&t); if (prev < 0 && s >= 0) crossings++; prev = s; }
        check(crossings >= 438 && crossings <= 440, "440 Hz tone has ~440 cycles per second");
        tone_init(&t, 1000.0, 48000, 0.2);
        bool bounded = true;
        for (int i = 0; i < 10000; i++) { int v = tone_next(&t); if (v > 7000 || v < -7000) bounded = false; }
        check(bounded, "tone samples stay bounded");
    }

    /* CLI validation */
    {
        CliOpts o;
        char *t1[] = { "crtcal", "--pattern", "9", NULL };
        check(parse_cli(3, t1, &o) == 2, "bad --pattern rejected");
        char *td[] = { "crtcal", "--pattern", "dots", NULL };
        check(parse_cli(3, td, &o) == 0 && o.pattern == 2, "--pattern dots alias accepted");
        char *t2[] = { "crtcal", "--pattern", "smpte", NULL };
        check(parse_cli(3, t2, &o) == 0 && o.pattern == 0, "--pattern smpte accepted");
        char *t3[] = { "crtcal", "--pattern", "vcr", NULL };
        check(parse_cli(3, t3, &o) == 0 && o.pattern == 7, "--pattern vcr accepted");
        char *t4[] = { "crtcal", "--pattern", "8", NULL };
        check(parse_cli(3, t4, &o) == 0 && o.pattern == 7, "--pattern 8 accepted");
        char *t5[] = { "crtcal", "--pattern", "0", NULL };
        check(parse_cli(3, t5, &o) == 2, "--pattern 0 rejected");
        char *t6[] = { "crtcal", "--pattern", NULL };
        check(parse_cli(2, t6, &o) == 2, "missing --pattern value rejected");
        char *t7[] = { "crtcal", "--aspect", "wide", NULL };
        check(parse_cli(3, t7, &o) == 2, "bad --aspect rejected");
        char *t8[] = { "crtcal", "--aspect", "fill", NULL };
        check(parse_cli(3, t8, &o) == 0 && o.aspect == ASPECT_FILL, "--aspect fill accepted");
        char *t9[] = { "crtcal", "--range", "limited", NULL };
        check(parse_cli(3, t9, &o) == 2, "bad --range rejected");
        char *t10[] = { "crtcal", "--range", "studio", NULL };
        check(parse_cli(3, t10, &o) == 0 && o.range == RANGE_STUDIO, "--range studio accepted");
        char *t11[] = { "crtcal", "--screenshot-hud", "maybe", "--screenshot", "x.png", NULL };
        check(parse_cli(5, t11, &o) == 2, "bad --screenshot-hud rejected");
        char *t12[] = { "crtcal", "--screenshot-pattern", "nope", "--screenshot", "x.png", NULL };
        check(parse_cli(5, t12, &o) == 2, "bad --screenshot-pattern rejected");
        char *t13[] = { "crtcal", "--screenshot-hud", "off", NULL };
        check(parse_cli(3, t13, &o) == 2, "--screenshot-hud without --screenshot rejected");
        char *t14[] = { "crtcal", "--bogus", NULL };
        check(parse_cli(2, t14, &o) == 2, "unknown option rejected");
        char *t15[] = { "crtcal", "--clean", "--fullscreen", NULL };
        check(parse_cli(3, t15, &o) == 0 && o.clean && o.fullscreen, "--clean and --fullscreen accepted");
        char *t16[] = { "crtcal", "--screenshot", "x.png", "--screenshot-pattern", "grid", "--screenshot-hud", "on", NULL };
        check(parse_cli(7, t16, &o) == 0 && o.shot_hud == 1 && parse_pattern(o.shot_pattern) == 1, "screenshot options accepted");
        char *t17[] = { "crtcal", "--pattern", "12", NULL };
        check(parse_cli(3, t17, &o) == 2, "--pattern 12 rejected");
        char *t18[] = { "crtcal", "--pattern", "1x", NULL };
        check(parse_cli(3, t18, &o) == 2, "--pattern 1x rejected");
        for (int p = 1; p <= 8; p++) {
            char num[16]; snprintf(num, sizeof(num), "%d", p);
            char *tp[] = { "crtcal", "--pattern", num, NULL };
            char msg[48]; snprintf(msg, sizeof(msg), "--pattern %d accepted", p);
            check(parse_cli(3, tp, &o) == 0 && o.pattern == p - 1, msg);
        }
        static const char *nm[8] = { "smpte", "grid", "convergence", "ire", "focus", "purity", "scroll", "vcr" };
        for (int p = 0; p < 8; p++) {
            char *tp[] = { "crtcal", "--pattern", (char *)nm[p], NULL };
            char msg[64]; snprintf(msg, sizeof(msg), "--pattern %s accepted", nm[p]);
            check(parse_cli(3, tp, &o) == 0 && o.pattern == p, msg);
        }
    }

    /* PNG write + failure */
    if (dir) {
        char path[512];
        snprintf(path, sizeof(path), "%s/shot.png", dir);
        state_defaults(&st); st.hud = false; st.pattern = 0;
        render_pattern(&st, &f);
        check(save_png_rgb(path, f.px, W, H), "PNG screenshot written");
        FILE *fp = fopen(path, "rb");
        check(fp != NULL, "PNG file exists");
        if (fp) {
            uint8_t sig[8];
            size_t n = fread(sig, 1, 8, fp);
            fclose(fp);
            static const uint8_t psig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
            check(n == 8 && memcmp(sig, psig, 8) == 0, "PNG signature correct");
        }
        check(!save_png_rgb("/nonexistent-dir-crtcal/x.png", f.px, W, H), "PNG write failure reported");

        /* symlink refusal: existing target untouched, dangling target not created */
        char target[512], linkp[512], dangling[512], dtarget[512], fifop[512], dirp[512];
        snprintf(target, sizeof(target), "%s/target.bin", dir);
        snprintf(linkp, sizeof(linkp), "%s/link.png", dir);
        snprintf(dangling, sizeof(dangling), "%s/dangling.png", dir);
        snprintf(dtarget, sizeof(dtarget), "%s/missing.bin", dir);
        snprintf(fifop, sizeof(fifop), "%s/fifo.png", dir);
        snprintf(dirp, sizeof(dirp), "%s/adir", dir);
        {
            FILE *tf = fopen(target, "wb");
            if (tf) { fputs("KEEP", tf); fclose(tf); }
            check(symlink(target, linkp) == 0, "create symlink to existing file");
            check(!save_png_rgb(linkp, f.px, W, H), "screenshot refuses symlink to existing file");
            FILE *rf = fopen(target, "rb");
            char kb[8] = {0};
            size_t kn = rf ? fread(kb, 1, sizeof(kb), rf) : 0;
            if (rf) fclose(rf);
            check(kn == 4 && memcmp(kb, "KEEP", 4) == 0, "symlink target content unchanged");
            struct stat lst;
            check(lstat(linkp, &lst) == 0 && S_ISLNK(lst.st_mode), "symlink itself left in place");
            check(symlink(dtarget, dangling) == 0, "create dangling symlink");
            check(!save_png_rgb(dangling, f.px, W, H), "screenshot refuses dangling symlink");
            check(lstat(dtarget, &lst) != 0, "dangling symlink target not created");
        }
        /* FIFO refusal without hanging */
        {
            check(mkfifo(fifop, 0644) == 0, "create FIFO");
            alarm(10);
            bool fifo_res = save_png_rgb(fifop, f.px, W, H);
            alarm(0);
            check(!fifo_res, "screenshot refuses FIFO without hanging");
        }
        check(mkdir(dirp, 0755) == 0, "create directory at screenshot path");
        check(!save_png_rgb(dirp, f.px, W, H), "screenshot refuses directory");

        unlink(path);
        unlink(linkp);
        unlink(target);
        unlink(dangling);
        unlink(fifop);
        rmdir(dirp);
        check(rmdir(dir) == 0, "scratch dir removed cleanly");
    }

    /* small outputs don't crash */
    {
        static const int sizes[][2] = { {320,240},{640,480},{64,48},{1920,1080},{100,300} };
        bool ok = true;
        for (size_t i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
            Frame s = mkframe(sizes[i][0], sizes[i][1]);
            if (!s.px) { ok = false; continue; }
            for (int p = 0; p < NPATTERNS; p++) {
                CrtState q; state_defaults(&q); q.pattern = p; q.hud = (p & 1) != 0;
                q.aspect = (p & 2) ? ASPECT_FILL : ASPECT_PILLARBOX;
                q.conv_color = 4; q.vcr_mode = p % 3; q.frame = 33;
                render_pattern(&q, &s);
            }
            free(s.px);
        }
        check(ok, "renders at assorted sizes without failure");
    }


    /* convergence crosshatch + dot matrix mirror symmetry, borders included */
    {
        static const int csizes[][2] = { {1280,720},{960,720},{640,480},{320,240},{641,481},{333,251},{1920,1080},{800,600} };
        for (size_t si = 0; si < sizeof(csizes)/sizeof(csizes[0]); si++) {
            Frame c1 = mkframe(csizes[si][0], csizes[si][1]);
            if (!c1.px) { check(false, "convergence frame alloc"); continue; }
            for (int mode = 0; mode < 2; mode++) {
                for (int col = 0; col < 4; col++) {
                    CrtState q; state_defaults(&q);
                    q.hud = false; q.pattern = 2; q.aspect = ASPECT_FILL;
                    q.conv_mode = mode; q.conv_color = col;
                    render_pattern(&q, &c1);
                    bool sym_h = true, sym_v = true;
                    for (int y = 0; y < c1.h; y++) {
                        for (int x = 0; x < c1.w; x++) {
                            RGB c = fb_get(&c1, x, y);
                            RGB mh = fb_get(&c1, c1.w - 1 - x, y);
                            RGB mv = fb_get(&c1, x, c1.h - 1 - y);
                            if (!rgb_eq(c, mh.r, mh.g, mh.b)) sym_h = false;
                            if (!rgb_eq(c, mv.r, mv.g, mv.b)) sym_v = false;
                        }
                    }
                    char msg[128];
                    snprintf(msg, sizeof(msg), "convergence %s color %d %dx%d left/right mirror symmetric", mode ? "dots" : "crosshatch", col, c1.w, c1.h);
                    check(sym_h, msg);
                    snprintf(msg, sizeof(msg), "convergence %s color %d %dx%d top/bottom mirror symmetric", mode ? "dots" : "crosshatch", col, c1.w, c1.h);
                    check(sym_v, msg);
                    if (mode == 0) {
                        bool lb = true, rb = true, tb = true, bb = true;
                        for (int y = 0; y < c1.h; y++) {
                            RGB l = fb_get(&c1, 0, y), rr = fb_get(&c1, c1.w - 1, y);
                            if (!rgb_eq(l, prim[col][0], prim[col][1], prim[col][2])) lb = false;
                            if (!rgb_eq(rr, prim[col][0], prim[col][1], prim[col][2])) rb = false;
                        }
                        for (int x = 0; x < c1.w; x++) {
                            RGB t = fb_get(&c1, x, 0), b = fb_get(&c1, x, c1.h - 1);
                            if (!rgb_eq(t, prim[col][0], prim[col][1], prim[col][2])) tb = false;
                            if (!rgb_eq(b, prim[col][0], prim[col][1], prim[col][2])) bb = false;
                        }
                        snprintf(msg, sizeof(msg), "crosshatch color %d %dx%d draws all four border lines", col, c1.w, c1.h);
                        check(lb && rb && tb && bb, msg);
                    } else {
                        RGB tl = fb_get(&c1, 0, 0), tr = fb_get(&c1, c1.w - 1, 0);
                        RGB bl = fb_get(&c1, 0, c1.h - 1), br = fb_get(&c1, c1.w - 1, c1.h - 1);
                        snprintf(msg, sizeof(msg), "dot matrix color %d %dx%d has dots in all four corners", col, c1.w, c1.h);
                        check(rgb_eq(tl, prim[col][0], prim[col][1], prim[col][2]) && rgb_eq(tr, prim[col][0], prim[col][1], prim[col][2]) &&
                              rgb_eq(bl, prim[col][0], prim[col][1], prim[col][2]) && rgb_eq(br, prim[col][0], prim[col][1], prim[col][2]), msg);
                    }
                }
            }
            free(c1.px);
        }
        /* pillarboxed 1280x720: symmetry inside the active 4:3 frame */
        for (int mode = 0; mode < 2; mode++) {
            CrtState q; state_defaults(&q);
            q.hud = false; q.pattern = 2; q.conv_mode = mode;
            render_pattern(&q, &f);
            Rect pa = active_rect(&q, W, H);
            bool sym_h = true, sym_v = true;
            for (int y = pa.y; y < pa.y + pa.h; y++) {
                for (int x = pa.x; x < pa.x + pa.w; x++) {
                    RGB c = fb_get(&f, x, y);
                    RGB mh = fb_get(&f, pa.x + pa.w - 1 - (x - pa.x), y);
                    RGB mv = fb_get(&f, x, pa.y + pa.h - 1 - (y - pa.y));
                    if (!rgb_eq(c, mh.r, mh.g, mh.b)) sym_h = false;
                    if (!rgb_eq(c, mv.r, mv.g, mv.b)) sym_v = false;
                }
            }
            check(sym_h, mode ? "pillarbox dot matrix left/right symmetric" : "pillarbox crosshatch left/right symmetric");
            check(sym_v, mode ? "pillarbox dot matrix top/bottom symmetric" : "pillarbox crosshatch top/bottom symmetric");
        }
    }

    /* compact HUD at 320x240 */
    {
        Frame h1 = mkframe(320, 240), h2 = mkframe(320, 240);
        check(h1.px && h2.px, "320x240 frame alloc");
        if (h1.px && h2.px) {
            for (int p = 0; p < NPATTERNS; p++) {
                CrtState q; state_defaults(&q);
                q.hud = true; q.pattern = p; q.vcr_mode = 2;
                render_pattern(&q, &h1);
                q.hud = false;
                render_pattern(&q, &h2);
                int last_diff_top = -1, first_diff_bot = -1;
                for (int y = 0; y < 120; y++)
                    if (memcmp(h1.px + (size_t)y * 320u * 3u, h2.px + (size_t)y * 320u * 3u, 320u * 3u) != 0) last_diff_top = y;
                for (int y = 120; y < 240; y++)
                    if (memcmp(h1.px + (size_t)y * 320u * 3u, h2.px + (size_t)y * 320u * 3u, 320u * 3u) != 0) { first_diff_bot = y; break; }
                char msg[96];
                snprintf(msg, sizeof(msg), "320x240 pattern %d compact HUD header stays in top band", p + 1);
                check(last_diff_top > 0 && last_diff_top < 100, msg);
                snprintf(msg, sizeof(msg), "320x240 pattern %d compact HUD bottom strip stays in bottom band", p + 1);
                check(first_diff_bot > 190, msg);
            }
        }
        free(h1.px);
        free(h2.px);
    }


    /* --fullscreen --screenshot keeps the HUD off unless --screenshot-hud on */
    {
        char tmpl2[] = "/tmp/crtcal_selftest_XXXXXX";
        char *fdir = mkdtemp(tmpl2);
        check(fdir != NULL, "mkdtemp fullscreen scratch dir");
        if (fdir) {
            char exe[1024];
            ssize_t en = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
            check(en > 0, "locate own executable for screenshot subprocess");
            char shot_def[600], shot_off[600], shot_on[600], cmd[2048];
            snprintf(shot_def, sizeof(shot_def), "%s/fs_default.png", fdir);
            snprintf(shot_off, sizeof(shot_off), "%s/fs_off.png", fdir);
            snprintf(shot_on, sizeof(shot_on), "%s/fs_on.png", fdir);
            if (en > 0) {
                exe[en] = '\0';
                snprintf(cmd, sizeof(cmd), "ASAN_OPTIONS=detect_leaks=0 timeout 30 '%s' --fullscreen --screenshot '%s' --screenshot-pattern smpte >/dev/null 2>&1", exe, shot_def);
                int r1 = system(cmd);
                snprintf(cmd, sizeof(cmd), "ASAN_OPTIONS=detect_leaks=0 timeout 30 '%s' --fullscreen --screenshot '%s' --screenshot-pattern smpte --screenshot-hud off >/dev/null 2>&1", exe, shot_off);
                int r2 = system(cmd);
                snprintf(cmd, sizeof(cmd), "ASAN_OPTIONS=detect_leaks=0 timeout 30 '%s' --fullscreen --screenshot '%s' --screenshot-pattern smpte --screenshot-hud on >/dev/null 2>&1", exe, shot_on);
                int r3 = system(cmd);
                check(r1 == 0 && r2 == 0 && r3 == 0, "fullscreen screenshot subprocesses exit 0");
                FILE *fa = fopen(shot_def, "rb"), *fb = fopen(shot_off, "rb"), *fc = fopen(shot_on, "rb");
                check(fa && fb && fc, "fullscreen screenshots written");
                if (fa && fb && fc) {
                    fseek(fa, 0, SEEK_END); long la = ftell(fa); fseek(fa, 0, SEEK_SET);
                    fseek(fb, 0, SEEK_END); long lb = ftell(fb); fseek(fb, 0, SEEK_SET);
                    fseek(fc, 0, SEEK_END); long lc = ftell(fc); fseek(fc, 0, SEEK_SET);
                    uint8_t *ba = malloc((size_t)(la > 0 ? la : 1)), *bb = malloc((size_t)(lb > 0 ? lb : 1)), *bc = malloc((size_t)(lc > 0 ? lc : 1));
                    bool rd = ba && bb && bc && fread(ba, 1, (size_t)la, fa) == (size_t)la && fread(bb, 1, (size_t)lb, fb) == (size_t)lb && fread(bc, 1, (size_t)lc, fc) == (size_t)lc;
                    check(rd, "fullscreen screenshots readable");
                    if (rd) {
                        check(la == lb && memcmp(ba, bb, (size_t)la) == 0, "--fullscreen --screenshot without --screenshot-hud matches HUD off (0 HUD pixels)");
                        check(la != lc || memcmp(ba, bc, (size_t)la) != 0, "--fullscreen --screenshot-hud on still draws the HUD");
                    }
                    free(ba); free(bb); free(bc);
                }
                if (fa) fclose(fa);
                if (fb) fclose(fb);
                if (fc) fclose(fc);
            }
            unlink(shot_def); unlink(shot_off); unlink(shot_on);
            check(rmdir(fdir) == 0, "fullscreen scratch dir removed cleanly");
        }
    }

    free(f.px);
    free(g.px);
    printf("crtcal self-test: %d/%d passed\n", g_pass, g_pass + g_fail);
    return g_fail ? 1 : 0;
}

/* ---------------- main ---------------- */
int main(int argc, char **argv) {
    CliOpts o;
    int prc = parse_cli(argc, argv, &o);
    if (prc != 0) { fprintf(stderr, "%s\n", o.err); return prc; }
    if (o.help) { usage(); return 0; }
    if (o.self_test) return run_self_test();

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    CrtState st;
    state_defaults(&st);
    if (o.pattern >= 0) st.pattern = o.pattern;
    if (o.aspect >= 0) st.aspect = o.aspect;
    if (o.range >= 0) st.range = o.range;
    if (o.clean || o.fullscreen) st.hud = false;

    if (o.shot_path) {
        if (o.shot_pattern) st.pattern = parse_pattern(o.shot_pattern);
        if (o.shot_hud >= 0) st.hud = o.shot_hud == 1;
        else if (!o.clean && !o.fullscreen) st.hud = true;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    int win_w = o.res_w > 0 ? o.res_w : 1280;
    int win_h = o.res_h > 0 ? o.res_h : 720;
    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN;
    if (o.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    SDL_Window *win = SDL_CreateWindow("CRTCAL - Section-09 CRT & VHS Bench", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, flags);
    if (!win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    Presenter pr;
    if (!presenter_init(&pr, win, !o.shot_path)) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    /* Never leave the mouse pointer sitting on the CRT glass. */
    SDL_ShowCursor(SDL_DISABLE);

    Frame f = { 0, 0, NULL };
    int rc = 0;

    if (o.shot_path) {
        int cw, ch;
        output_size(&pr, win, &cw, &ch);
        if (!frame_resize(&f, cw, ch)) { fprintf(stderr, "Out of memory\n"); rc = 1; }
        else {
            st.frame = 90;
            render_pattern(&st, &f);
            /* Pixel-exact: the PNG is written straight from the CPU buffer
               that gets blitted, with no GPU readback. */
            bool ok = save_png_rgb(o.shot_path, f.px, f.w, f.h);
            if (!ok) { fprintf(stderr, "Failed to write screenshot %s\n", o.shot_path); rc = 1; }
            present(&pr, &f);
        }
        free(f.px);
        presenter_shutdown(&pr);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return rc;
    }

    audio_init();
    bool running = true;
    bool is_fs = o.fullscreen;
    Uint64 prev = SDL_GetPerformanceCounter();
    double freq = (double)SDL_GetPerformanceFrequency();
    double accum = 0.0;

    while (running && !g_signal_quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = false;
            if (ev.type == SDL_RENDER_TARGETS_RESET || ev.type == SDL_RENDER_DEVICE_RESET)
                presenter_drop_texture(&pr);   /* recreated on the next upload */
            if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                SDL_Keycode k = ev.key.keysym.sym;
                if (k == SDLK_q || k == SDLK_ESCAPE) running = false;
                else if (k >= SDLK_1 && k <= SDLK_8) st.pattern = (int)(k - SDLK_1);
                else if (k == SDLK_RIGHT) st.pattern = (st.pattern + 1) % NPATTERNS;
                else if (k == SDLK_LEFT) st.pattern = (st.pattern + NPATTERNS - 1) % NPATTERNS;
                else if (k == SDLK_h) st.hud = !st.hud;
                else if (k == SDLK_a || k == SDLK_r) st.aspect = st.aspect == ASPECT_PILLARBOX ? ASPECT_FILL : ASPECT_PILLARBOX;
                else if (k == SDLK_b) st.blue_only = !st.blue_only;
                else if (k == SDLK_s) st.range = st.range == RANGE_FULL ? RANGE_STUDIO : RANGE_FULL;
                else if (k == SDLK_t) { st.tone = (st.tone + 1) % 3; audio_set(st.tone); }
                else if (k == SDLK_c) st.conv_mode ^= 1;
                else if (k == SDLK_SPACE) {
                    if (st.pattern == 2) st.conv_color = (st.conv_color + 1) % 5;
                    else if (st.pattern == 5) st.purity = (st.purity + 1) % 6;
                    else if (st.pattern == 6) { st.scroll_mode = (st.scroll_mode + 1) % 3; if (st.scroll_mode == 2) st.hold_frame = st.frame; }
                    else if (st.pattern == 7) st.vcr_mode = (st.vcr_mode + 1) % 3;
                    else if (st.pattern == 0) st.blue_only = !st.blue_only;
                } else if (k == SDLK_F11) {
                    is_fs = !is_fs;
                    SDL_SetWindowFullscreen(win, is_fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    if (is_fs) st.hud = false;
                }
            }
        }
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - prev) / freq;
        prev = now;
        if (dt > 0.25) dt = 0.25;
        accum += dt;
        while (accum >= 1.0 / 60.0) { st.frame++; accum -= 1.0 / 60.0; }

        int cw, ch;
        output_size(&pr, win, &cw, &ch);
        if (!frame_resize(&f, cw, ch)) { running = false; rc = 1; break; }
        render_pattern(&st, &f);
        if (!present(&pr, &f)) {
            fprintf(stderr, "Present failed: %s\n", SDL_GetError());
            running = false; rc = 1; break;
        }
    }

    audio_shutdown();
    free(f.px);
    presenter_shutdown(&pr);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
