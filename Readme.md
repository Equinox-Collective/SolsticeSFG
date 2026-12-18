# SolsticeSFG

[![CI](https://github.com/Hidotu-Labs/SolsticeSFG/actions/workflows/ci.yml/badge.svg)](https://github.com/Hidotu-Labs/SolsticeSFG/actions/workflows/ci.yml)

SolsticeSFG (Solstice Single-File Graphics) is a pure C99 software 2D rasterizer, vector font engine, and tree-based UI toolkit. It compiles with zero mandatory external dependencies and renders directly into caller-provided `ARGB8888` (`uint32_t *`) pixel buffers.

The repository is structured for modular development (`include/`, `src/`, `backends/`, `tests/`) and distributed as an automatically generated single-header file (`dist/solsticesfg.h`).

## Design Constraints

- **Standard:** Strict C99 (`-std=c99 -Wall -Wextra -Werror -pedantic`). Tested on GCC, Clang, and MSVC (`/std:c11 /W4 /WX`).
- **Freestanding support:** Core rendering and layout compile under `-ffreestanding -nostdlib` (`SOL_FREESTANDING`, `SOL_NO_STDIO`) with overridable allocator/memory macros and pure-C fallbacks.
- **No hidden global state:** All drawing and UI state operates on explicit context and surface structs (`sol_surface_t`, `sol_ui_ctx_t`, `sol_arena_t`).
- **Deterministic pixel output:** Fixed-point geometry and integer SDF/scanline coverage. Scalar C99 paths act as the reference baseline for SIMD kernels.
- **OS isolation:** Core code never includes OS or windowing headers. Platform layers live strictly in `backends/`.

## Quickstart

### Option 1: Single-Header (`dist/solsticesfg.h`)

Copy `dist/solsticesfg.h` into your project. Define `SOL_IMPLEMENTATION` in one `.c` translation unit before including it:

```c
#define SOL_IMPLEMENTATION
#include "solsticesfg.h"

#include <stdint.h>

int main(void) {
    static uint32_t pixels[320 * 240];
    sol_surface_t surf;

    if (sol_surface_init(&surf, pixels, 320, 240, 320) != SOL_OK) {
        return 1;
    }

    sol_clear(&surf, SOL_RGB(18, 20, 32));
    sol_fill_rounded_rect_aa(&surf, SOL_RECT(24, 24, 272, 192), 14, SOL_RGB(40, 50, 82));
    sol_fill_circle_aa(&surf, 160, 120, 48, SOL_ARGB(220, 145, 95, 255));

    sol_image_save_file(&surf, "out.png", SOL_IMG_PNG);
    return 0;
}
```

### Option 2: Modular Build

Compile the files in `src/` directly into your target or build the static/shared library via Make:

```sh
make            # builds libsolsticesfg.a and regenerates dist/solsticesfg.h
make shared     # builds libsolsticesfg.so / .dylib / solsticesfg.dll
```

## Subsystems

| Module | Purpose |
| --- | --- |
| `sol_core.c` | Surface initialization, scissor clip stack, zero-copy subviews, dirty-rectangle tracker, integer geometry |
| `sol_alloc.c` | Bump/arena allocator (`sol_arena_t`), freestanding `memcpy`/`memset`/`memmove`/`memcmp` fallbacks |
| `sol_format.c` | Row/buffer conversion across 11 pixel formats (`XRGB8888`, `RGBA8888`, `BGRA8888`, `RGB888`, `RGB565`, `GRAY8`, `A8`, etc.) + 8x8 Bayer dithering |
| `sol_blend.c` | Porter-Duff compositing modes, premultiplied alpha, HSV/HSL/Hex, WCAG contrast, sRGB/Linear gamma, multi-stop linear/radial/4-corner gradients |
| `sol_draw.c` | Clipped spans, Bresenham/dashed lines, hard-edged rects, circles, ellipses, arcs, pies, rings, scanline triangles |
| `sol_aa.c` | Xiaolin Wu AA lines, thick capped AA lines, SDF AA rounded rects (per-corner radii), AA circles/ellipses/triangles |
| `sol_path.c` | Arena-backed vector paths (`move_to`, `line_to`, `quad_to`, `cubic_to`, `arc_to`), even-odd and non-zero polygon fill, miter/bevel/round strokes |
| `sol_fx.c` | StackBlur (rectangular and rounded), analytic rounded-box drop shadows, deterministic noise grain |
| `sol_blit.c` | Clipped blit (overlap-safe self-blit), tinting, alpha mask blit, 9-slice, nearest and premultiplied bilinear scaling, 2x3 affine transforms |
| `sol_image.c`, `sol_png.c` | Zero-dependency loaders/writers for PNG (RFC 1950/1951 INFLATE, 5 filters, PLTE/tRNS, Adam7), QOI, BMP, TGA, PPM/PGM/PBM |
| `sol_utf8.c` | Strict UTF-8 decoder/encoder, UTF-16 conversion, codepoint space/break/CJK-width classification |
| `sol_font.c` | 1bpp raw bitmap tables, PSF1/PSF2 console fonts with Unicode maps, Unifont `.hex`, BDF, fallback chains |
| `sol_ttf.c` | Pure-C99 TrueType (`.ttf`, `.ttc`) and OpenType CFF (`.otf`) vector rasterizer (`cmap` 0/4/6/12, compound glyphs, `kern`, LRU glyph atlas) |
| `sol_text.c` | Text measurement, word/char wrapping, alignment, ellipsis truncation, gradients, shadows, outlines, bold/italic/underline/strike, hit-testing |
| `sol_layout.c` | Tree-based Flexbox layout solver (`sol_node_t`), `px`/`%`/`auto`/`grow` sizing, height-for-width measurement, floating nodes |
| `sol_ui.c` | Retained/hybrid widget tree (`Box`, `Label`, `Button`, `Checkbox`, `Toggle`, `Radio`, `Slider`, `Progress`, `TextInput`, `Scroll`, `Tabs`, `Window`, `Modal`, `Menu`, `Dock`, `Workspaces`, `TrayIcon`, `Canvas`) |
| `sol_simd.c` | Runtime CPUID dispatch (`AVX2`, `SSE2`, `NEON`) with scalar fallback for fills, spans, blitting, and 32-bit swizzles |

## Platform Backends (`backends/`)

Optional windowing, input, clipboard, and presentation drivers share a single interface (`backends/sol_backend.h`).

| Platform | File | Notes | Link Flags |
| --- | --- | --- | --- |
| Windows | `backends/sol_backend_win32.c` | DIB `BitBlt`, `WS_EX_LAYERED` per-pixel alpha (`UpdateLayeredWindow`), AppBar docking, hotkeys, window enum, DPI, drop files, UTF-16 clipboard | `-lgdi32 -luser32 -lshell32` |
| Linux / FreeBSD (X11) | `backends/linux/sol_backend_x11.c` | MIT-SHM with `XPutImage` fallback, EWMH/Motif hints, XIM UTF-8 input, X11 clipboard | `-lX11 -lXext` |
| Linux (Wayland) | `backends/linux/sol_backend_wayland.c` | `wl_shm` + `xdg-shell` double-buffered pools, `wl_seat` input, output scale | `-lwayland-client` |
| Linux / FreeBSD (KMS/DRM) | `backends/linux/sol_backend_drm.c` | Direct dumb buffers + `drmModePageFlip` with `SetCrtc` fallback + `evdev` mouse/tablet/keyboard | `-ldrm` |
| Linux (`/dev/fb0`) | `backends/linux/sol_backend_fbdev.c` | Auto-detected pixel layout via `fb_var_screeninfo` + `evdev` input | `-lm` |
| macOS | `backends/macos/sol_backend_cocoa.m` | Cocoa + Metal (`CAMetalLayer` / `MTLTexture`) with `CGImage` fallback, Retina DPI, drag-and-drop | `-framework Cocoa -framework Metal -framework QuartzCore` |
| Bare-Metal / Freestanding | `backends/sol_backend_fb_raw.c` | Attaches to Limine/UEFI GOP/VESA linear framebuffers, SPSC event ringbuffer, zero libc | none |

### OpenGL GPU Rendering

Linux/X11 can execute `sol_cmd_list_t` on desktop OpenGL 3.3 or newer through GLX.
The optional backend accelerates 2D primitives, gradients, shadows, rounded blur,
image blits, and glyph masks. It uses shader-based antialiasing and blur, so results
can differ from the software rasterizer. The core and single-header builds retain
their existing dependency requirements.

Install the X11, Xext, and OpenGL development packages, then run the visual
benchmark from an X11 or XWayland session with GLX support:

```sh
make MODE=release visual-bench-gpu
make test-opengl  # optional headless test with EGL and Mesa software rendering
```

Press **G** to switch between OpenGL and software rendering. If GLX initialization
fails, the benchmark starts in software mode. On Windows the same benchmark target
uses Direct3D 11.

To embed the X11 GPU backend, compile `sol_backend_x11.c`, `sol_gpu_glx.c`, and
`sol_gpu_gl.c` alongside the core library and link with `-lX11 -lXext -lGL`.
Create the window normally, call `sol_gpu_create(win)` from `backends/gpu/sol_gpu.h`,
then use `sol_gpu_exec(gpu, &commands, width, height)` followed by
`sol_gpu_present(gpu, vsync)` on success. Use the window thread for these calls and
destroy the GPU executor before destroying its window.

## Compile-Time Configuration

Define these before including `solsticesfg.h` (or pass via `-D`):

- `SOL_FREESTANDING`: Disables `stdlib.h` / `string.h` / `stdio.h` and enables internal pure-C99 memory fallbacks (`sol__memcpy`, `sol__memset`, `sol__memmove`, `sol__memcmp`). Allocator macros (`SOL_MALLOC`, `SOL_REALLOC`, `SOL_FREE`) can be overridden independently.
- `SOL_NO_STDIO`: Compiles out file-path helpers (`sol_image_load_file`, `sol_image_save_file`, `sol_font_load_*_file`) while keeping all in-memory APIs enabled.
- `SOL_NO_SIMD`: Forces the scalar C99 code paths and omits SIMD intrinsics headers.
- `SOL_BUILD_SHARED`: Exports `SOL_API` symbols for `.dll` / `.so` / `.dylib` builds.

## Benchmarks

Live visual benchmark (`examples/visual_bench.c`, `make MODE=release visual-bench-gpu`) measured in borderless fullscreen `1920x1080` on Windows (MinGW-w64 GCC `-O3`, AMD Ryzen 5 3600, NVIDIA GeForce RTX 3050). Frame times include full presentation (`BitBlt`, `SwapBuffers`, or `IDXGISwapChain::Present`).

### Fullscreen 1920x1080 Summary (FPS / ms)

| Scene | CPU 1T (SSE2) | CPU 12T (SSE2) | GPU OpenGL 3.3 | GPU Direct3D 11 |
| --- | --- | --- | --- | --- |
| 1: DE Frame (Grad4 + Shadows + Blur) | 73.9 FPS (13.53 ms) | 191.9 FPS (5.21 ms) | 2204.3 FPS (0.45 ms) | 3132.7 FPS (0.32 ms) |
| 2: 48x AA Cards + Shadows | 67.1 FPS (14.91 ms) | 67.8 FPS (14.75 ms) | 2326.3 FPS (0.43 ms) | 4184.3 FPS (0.24 ms) |
| 3: Linear Gamma + Radial Glow | 49.5 FPS (20.20 ms) | 190.8 FPS (5.24 ms) | 2535.4 FPS (0.39 ms) | 4297.3 FPS (0.23 ms) |
| 4: 4x StackBlur Frosted Glass | 27.5 FPS (36.34 ms) | 97.6 FPS (10.25 ms) | 1500.0 FPS (0.67 ms) | 1754.5 FPS (0.57 ms) |
| 5: 24x Bilinear Sprites | 113.3 FPS (8.83 ms) | 112.9 FPS (8.86 ms) | 2601.1 FPS (0.38 ms) | 4247.0 FPS (0.24 ms) |
| 6: 16x Fullscreen Alpha Overdraw | 83.4 FPS (11.99 ms) | 84.9 FPS (11.78 ms) | 1281.7 FPS (0.78 ms) | 1942.3 FPS (0.51 ms) |
| **Overall Average** | **69.1 FPS** | **124.3 FPS** | **2074.8 FPS** | **3259.7 FPS** |

### Peak Throughput (1920x1080)

- **CPU 12T (SSE2):** `398 MPix/s` (DE Frame), `396 MPix/s` (Radial Glow), `202 MPix/s` (4x StackBlur).
- **GPU OpenGL 3.3 (WGL):** `5394 MPix/s` (Sprites), `5257 MPix/s` (Radial Glow), `4571 MPix/s` (DE Frame).
- **GPU Direct3D 11:** `8911 MPix/s` (Radial Glow), `8807 MPix/s` (Sprites), `8677 MPix/s` (48x AA Cards + Shadows), `6496 MPix/s` (DE Frame).

Notes:
- CPU scene 3 uses `sol_fill_rect_gradient_linear` and `sol_fill_rect_gradient_radial` with `linear_gamma = true`; GPU mode uses `SOL_CMD_GRADIENT_4` plus two layered analytic `SOL_CMD_BOX_SHADOW` glow passes.
- CPU scene 5 uses `sol_blit_scaled` with premultiplied bilinear filtering; GPU mode samples hardware bilinear `BGRA8` textures.
- On MinGW-w64 GCC without `-mavx2`, the CPU path uses SSE2 (128-bit) to avoid GCC Windows x64 stack-alignment issues with `target("avx2")`.

## Building, Testing & Tooling

```sh
make all                 # static library + dist/solsticesfg.h amalgamation
make test                # runs 14 test suites both modularly and via dist/solsticesfg.h
make test-san            # runs tests with ASan + UBSan
make test-freestanding   # compiles core and tests with -ffreestanding -nostdlib
make test-no-stdio       # runs tests with -DSOL_NO_STDIO
make fuzz-smoke          # builds and runs standalone parser fuzz targets (tests/fuzz/)
make bench               # runs benchmarks/bench_all.c in release mode
make check-rawfb         # verifies freestanding raw framebuffer backend compilation
make check-backends-linux
make check-backends-freebsd
make check-backends-macos
make lint                # runs cppcheck static analysis
make format-check        # verifies .clang-format compliance
make MODE=release sandbox
```

## Contributing

Read `Documents/Contributing.md` before opening a pull request:

- Target `dev` (direct PRs to `master` are rejected).
- Sign off commits with `git commit -s`.
- New behavior requires tests in `tests/` passing both modular and amalgamated builds with zero warnings.

## License

SolsticeSFG is dual-licensed under either the **zlib License** or the **MIT License** (`SPDX-License-Identifier: Zlib OR MIT`). See `LICENSE` for full texts.
