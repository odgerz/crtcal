# CRTCAL

A bench-grade **CRT & VHS test-pattern generator** with a cyberpunk-retro-future *Ghost in the Shell* (1995 / SAC) Section-09 tactical HUD. Patterns are rasterized pixel-exactly on the CPU and presented 1:1 through SDL2's `SDL_Renderer` with nearest-neighbor scaling, so every calibration level lands on the glass as the exact code value.

Built for calibrating a Philips **13PR10** 13" NTSC set and small 5" CRTs, fed from composite / RF / a scan converter.

## Build

```sh
make
./crtcal
```

Dependencies: `gcc`, `make`, SDL2, libm, zlib (PNG screenshots). No OpenGL or Mesa development packages are needed.

```sh
sudo apt install gcc make libsdl2-dev zlib1g-dev
```

Audio falls back to silence if no device is available.

```sh
make test        # ./crtcal --self-test
```

## Patterns

| Key | Pattern | Notes |
| --- | --- | --- |
| 1 | 75% SMPTE color bars + PLUGE (SMPTE EG 1-1990) | Top 2/3: seven 75% bars. Middle 8%: blue / black / magenta / black / cyan / black / gray castellations. Bottom 25%: -I, 100% white, +Q, black, PLUGE (-4 / 0 / +4 IRE), black. `B` toggles blue-only gun mode (pure blue, not grayscale). |
| 2 | 4:3 overscan, geometry & linearity grid | 1 px square grid, bold center crosshair, white outer edge, red 5% action-safe border, dim cyan 10% title-safe border, large center circle + 4 corner circles. |
| 3 | Convergence crosshatch & dot matrix | Mirror-symmetric lattice with lines / dots on all four borders (including the right and bottom edges). `C` toggles crosshatch / dots. `Space` cycles white, red, green, blue, RGB offset. |
| 4 | IRE grayscale staircase & ramp | 11 steps 0..100 IRE, continuous ramp, 50% gray reference strip with black/white ends. `S` switches full / studio mapping. |
| 5 | Sharpness, focus & multiburst | 1, 2, 3, 4, 6, 8 px bursts plus corner and center checkerboard focus targets. |
| 6 | Full-field purity & degauss | `Space` cycles red, green, blue, white, 50% gray, black. |
| 7 | 240p / 480i motion, scroll & drop shadow | 60 fps scrolling checkerboard; `Space` cycles horizontal, vertical, paused. Drop-shadow box flips shadow side every frame (30 Hz). |
| 8 | VCR blue screen & VHS static (simulated) | `Space` cycles blue screen PLAY / SP, rolling analog static, VHS tracking test. Simulated FX only, not a reference pattern. |

Left / Right cycle patterns.

## Hotkeys

| Key | Action |
| --- | --- |
| 1-8 | Select pattern |
| Left / Right | Previous / next pattern |
| Space | Pattern variant |
| C | Crosshatch / dots (pattern 3) |
| H | Hide / show HUD (hides every HUD pixel) |
| A or R | 4:3 pillarbox / 4:3 fill |
| B | Blue-only filter: pure blue output `(black, black, blue)`, R and G guns at black level (0 full / 16 studio). Applies to every pattern, like a broadcast monitor blue-only switch. |
| S | IRE range: full 0-255 / studio 16-235 |
| T | Tone: off -> 1 kHz -> 440 Hz (muted by default) |
| F11 | Fullscreen (HUD hides when entering fullscreen) |
| Q / Esc | Quit |

At widths of 400 px or less (such as 320x240) the HUD switches to a compact single-column layout so its labels never overlap. Windowed mode starts with the HUD on. `--clean` and `--fullscreen` start with the HUD hidden. With the HUD off, calibration patterns contain no chrome, text, scanlines or vignette.

## CLI

```
--pattern <1..8|smpte|grid|convergence|dots|ire|focus|purity|scroll|vcr>
--clean
--aspect <pillarbox|fill>
--range <full|studio>
--fullscreen
--res <WxH>             windowed / screenshot size (default 1280x720)
--screenshot <file.png> [--screenshot-pattern <name>] [--screenshot-hud <on|off>]
--self-test
--help
```

Invalid arguments print an error and exit 2. A screenshot that cannot be written exits 1. `--pattern dots` is an alias for the convergence pattern (pattern 3).

Screenshots never follow symlinks and refuse FIFOs, directories and other non-regular files (exit 1). `--screenshot` draws the HUD by default in windowed mode; with `--fullscreen` the HUD stays off unless `--screenshot-hud on` is given. The mouse pointer is always hidden inside the calibration window. `--res WxH` (each side 64..8192) sets the windowed size; in fullscreen the display mode decides the size. Screenshots are written straight from the CPU framebuffer, so they are pixel-exact on every video driver, including `dummy`.

## Raspberry Pi Zero (Raspbian Buster legacy composite & KMSDRM)

`crtcal` 1.0.1 draws with a plain `SDL_Renderer` and a 32-bit (`ARGB8888`) streaming texture, nearest-neighbor, with hardware VSync when the driver offers it. It links only SDL2, libm and zlib, with no OpenGL. The renderer is tried in this order: accelerated + VSync, accelerated, then software. No X11 is required on the console drivers.

**Raspbian Buster, legacy DispmanX / VideoCore IV driver.** In `/boot/config.txt`, leave the KMS overlays commented out so the legacy firmware driver is used, and set composite output:

```
#dtoverlay=vc4-kms-v3d
#dtoverlay=vc4-fkms-v3d
enable_tvout=1
sdtv_mode=16    # progressive NTSC (240p); use sdtv_mode=0 for interlaced NTSC (480i)
```

The `rpi` video driver (DispmanX) is only in SDL2 builds configured with `--enable-video-rpi`. If `SDL_VIDEODRIVER=rpi ./crtcal` reports that the video driver is unavailable, build SDL2 from source with that option. Then, from the console:

```sh
SDL_VIDEODRIVER=rpi ./crtcal --fullscreen
```

For 240p, `--aspect fill` (`A`) maps the patterns 1:1 onto the 320x240 frame.

**Raspberry Pi OS Bullseye / Bookworm, KMSDRM.** From the console, with no desktop running:

```sh
SDL_VIDEODRIVER=kmsdrm ./crtcal --fullscreen
```

**Desktop X11 / Wayland.** Just run `./crtcal`; SDL picks the driver.

## CRT calibration quick guide (Philips 13PR10 / 5" CRTs)

Use **fill** aspect (`A`) when the output is a real 4:3 mode such as 640x480 or 320x240, and hide the HUD (`H`) before touching any pot. Let the set warm up for 15-20 minutes. On the 13PR10 the user picture menu holds brightness, contrast, color and tint; geometry and focus live on the chassis and flyback, so unplug the set and discharge the tube before opening it.

1. **Purity (6):** show full red. Degauss, then check for blotches or tint shifts in the corners. Repeat with green and blue.
2. **Black level (1):** studio range (`S`) shows the PLUGE triplet. Raise brightness until the +4 IRE bar is just visible, then lower it until the -4 and 0 IRE bars look identical and the +4 bar is barely visible.
3. **Contrast / drive (4):** set contrast so the 100 IRE step is bright but not blooming, and the steps stay evenly spaced.
4. **Color & tint (1 + B):** blue-only mode (pure blue: red and green guns off, so the bars carry real chroma over composite / RF). Adjust color until the outer blue bar matches the blue castellation below it, and tint until the center blue bars match their castellations.
5. **Geometry (2):** adjust H/V size and position so the white outer edge is just at or slightly beyond the bezel (small overscan), circles are round, and grid cells are square and evenly spaced. Pincushion or barrel shows as bowed edges; keystone shows as a trapezoid.
6. **Convergence (3):** white crosshatch. Look for red, green or blue fringes, especially near corners. The RGB offset variant separates the beams deliberately for comparison.
7. **Focus (5):** adjust the flyback focus pot until the corner and center checkerboards and the finest 1 px burst are crisp.
8. **Motion (7):** check for interlace twitter, tearing or smearing on the scrolling checkerboard and the alternating drop shadow.

On a 5" CRT the same patterns work at 320x240; the grid, circles and PLUGE stay usable, and the finest multiburst still resolves single pixels.

## Levels

| Signal | Full 0-255 | Studio 16-235 |
| --- | --- | --- |
| 0 IRE | 0 | 16 |
| 50 IRE | 128 | 126 |
| 75% bars | 191 | 180 |
| 100 IRE | 255 | 235 |
| PLUGE -4 IRE | 0 (clipped) | 7 |
| PLUGE +4 IRE | 10 | 26 |
| SMPTE -I patch | (0, 63, 105) | (16, 70, 106) |
| SMPTE +Q patch | (65, 0, 119) | (72, 16, 118) |
| Blue-only black (R = G) | 0 | 16 |

## License

MIT. See `LICENSE`.
