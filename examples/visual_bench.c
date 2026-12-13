#include <stdio.h>
#include <string.h>

#include "sol_backend.h"

#define VB_HISTORY 120
#define VB_SPRITE_SZ 96
#define VB_SCENE_COUNT 6
#define VB_WARMUP_MS 400u
#define VB_MEASURE_MS 2000u

typedef struct vb_scene_stat {
    uint32_t frames;
    double total_ms;
    double avg_fps;
    double avg_ms;
    double avg_mpix;
    bool done;
} vb_scene_stat_t;

typedef struct vb_app {
    int32_t scene; /* 0..5 = active scenes, 6 = summary card */
    bool suite_running;
    bool summary_printed;
    uint64_t start_ms;
    uint64_t scene_start_ms;
    int32_t last_w;
    int32_t last_h;

    sol_font_t font;
    uint8_t fallback_bmp[64 * 8];

    uint32_t sprite_px[VB_SPRITE_SZ * VB_SPRITE_SZ];
    sol_surface_t sprite_surf;

    double frame_ms_hist[VB_HISTORY];
    int32_t hist_pos;
    double cur_fps;
    double cur_ms;
    double cur_mpix;

    vb_scene_stat_t stats[VB_SCENE_COUNT];
} vb_app_t;

static const char *const k_vb_names[VB_SCENE_COUNT] = {
    "1: DE Frame (Grad4 + Shadows + Blur)",
    "2: 48x AA Cards + Shadows",
    "3: Linear Gamma + Radial Glow",
    "4: 4x StackBlur Frosted Glass",
    "5: 24x Bilinear Affine Sprites",
    "6: 16x Fullscreen Alpha Overdraw",
};

static int32_t vb_max_i32(int32_t a, int32_t b) {
    return (a > b) ? a : b;
}

static int32_t vb_min_i32(int32_t a, int32_t b) {
    return (a < b) ? a : b;
}

static void vb_init_fallback_font(uint8_t table[64 * 8], sol_font_t *out_font) {
    size_t i;
    memset(table, 0, 64u * 8u);
    for (i = 33u; i < 96u; ++i) {
        size_t off = (i - 32u) * 8u;
        table[off + 1u] = 0x3Cu;
        table[off + 2u] = 0x66u;
        table[off + 3u] = 0x7Eu;
        table[off + 4u] = 0x66u;
        table[off + 5u] = 0x66u;
        table[off + 6u] = 0x3Cu;
    }
    sol_font_init_bitmap(out_font, table, 8, 8, 32u, 64u, true);
}

static void vb_init_assets(vb_app_t *app) {
    static const char *const k_font_paths[] = {
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    };
    size_t i;
    bool loaded = false;

    for (i = 0u; i < sizeof(k_font_paths) / sizeof(k_font_paths[0]); ++i) {
        if (sol_font_load_ttf_file(&app->font, k_font_paths[i], 16, NULL) == SOL_OK) {
            loaded = true;
            break;
        }
    }
    if (!loaded) {
        vb_init_fallback_font(app->fallback_bmp, &app->font);
    }

    sol_surface_init(&app->sprite_surf, app->sprite_px, VB_SPRITE_SZ, VB_SPRITE_SZ, VB_SPRITE_SZ);
    sol_clear(&app->sprite_surf, SOL_COLOR_TRANSPARENT);
    sol_fill_rounded_rect_aa(&app->sprite_surf, SOL_RECT(4, 4, VB_SPRITE_SZ - 8, VB_SPRITE_SZ - 8),
                             18, SOL_ARGB(230, 50, 90, 210));
    sol_fill_circle_aa(&app->sprite_surf, VB_SPRITE_SZ / 2, VB_SPRITE_SZ / 2, 24,
                       SOL_RGB(255, 195, 70));
    sol_draw_rounded_rect_aa(&app->sprite_surf, SOL_RECT(4, 4, VB_SPRITE_SZ - 8, VB_SPRITE_SZ - 8),
                             18, 2, SOL_COLOR_WHITE);
}

static void vb_start_suite(vb_app_t *app) {
    int i;
    app->scene = 0;
    app->suite_running = true;
    app->summary_printed = false;
    app->scene_start_ms = sol_time_ms();
    for (i = 0; i < VB_SCENE_COUNT; ++i) {
        memset(&app->stats[i], 0, sizeof(app->stats[i]));
    }
}

static void vb_scene_de_frame(sol_surface_t *surf, uint64_t tick) {
    int32_t w = surf->width;
    int32_t h = surf->height;
    int32_t half_w = (w - 48) / 2;
    int32_t pan_h = h - 40;
    int32_t ox = (int32_t)((tick / 12u) % 240u);
    int32_t fx = (w / 2 - 210) + ((ox < 120) ? (ox - 60) : (180 - ox));
    int32_t fy = h / 2 - 130;
    int i;

    sol_fill_rect_gradient_4(surf, SOL_RECT(0, 0, w, h), SOL_RGB(18, 28, 72), SOL_RGB(120, 35, 95),
                             SOL_RGB(45, 95, 130), SOL_RGB(18, 55, 78));

    sol_draw_box_shadow(surf, SOL_RECT(16, 20, half_w, pan_h), 12, 0, 8, 16, 0,
                        SOL_ARGB(140, 0, 0, 0));
    sol_fill_rounded_rect_aa(surf, SOL_RECT(16, 20, half_w, pan_h), 12,
                             SOL_ARGB(195, 22, 25, 44));

    sol_draw_box_shadow(surf, SOL_RECT(32 + half_w, 20, half_w, pan_h), 12, 0, 8, 16, 0,
                        SOL_ARGB(140, 0, 0, 0));
    sol_fill_rounded_rect_aa(surf, SOL_RECT(32 + half_w, 20, half_w, pan_h), 12,
                             SOL_ARGB(195, 22, 25, 44));

    for (i = 0; i < 20; ++i) {
        int32_t by = 36 + i * 36;
        if (by + 30 < h - 20) {
            sol_fill_rounded_rect_aa(surf, SOL_RECT(48 + half_w, by, half_w - 32, 28), 8,
                                     SOL_RGB(34, 38, 66));
        }
    }

    sol_draw_box_shadow(surf, SOL_RECT(fx, fy, 420, 260), 12, 0, 10, 20, 0, SOL_ARGB(160, 0, 0, 0));
    sol_blur_rounded_rect(surf, SOL_RECT(fx, fy, 420, 260), 12, 10);
    sol_fill_rounded_rect_aa(surf, SOL_RECT(fx, fy, 420, 260), 12, SOL_ARGB(175, 22, 25, 44));
    sol_draw_rounded_rect_aa(surf, SOL_RECT(fx, fy, 420, 260), 12, 1,
                             SOL_ARGB(130, 160, 190, 255));
}

static void vb_scene_cards_shadows(sol_surface_t *surf, uint64_t tick) {
    int i;
    int32_t wave = (int32_t)((tick / 10u) % 40u);
    int32_t shift = (wave < 20) ? wave : (40 - wave);

    sol_clear(surf, SOL_RGB(16, 18, 28));
    for (i = 0; i < 48; ++i) {
        int32_t col = i % 8;
        int32_t row = i / 8;
        int32_t cw = (surf->width - 100) / 8;
        int32_t ch = (surf->height - 100) / 6;
        sol_rect_t card = SOL_RECT(20 + col * (cw + 8) + (shift / 2), 20 + row * (ch + 8), cw, ch);
        sol_draw_box_shadow(surf, card, 12, 0, 6, 12, 0, SOL_ARGB(150, 0, 0, 0));
        sol_fill_rounded_rect_aa(
            surf, card, 12,
            SOL_ARGB(220, (uint8_t)(40 + col * 22), (uint8_t)(50 + row * 28), 110));
        sol_draw_rounded_rect_aa(surf, card, 12, 1, SOL_ARGB(80, 255, 255, 255));
    }
}

static void vb_scene_gradients(sol_surface_t *surf, uint64_t tick) {
    sol_gradient_stop_t stops[3] = {{0u, SOL_ARGB(240, 255, 255, 220)},
                                    {128u, SOL_ARGB(180, 90, 180, 255)},
                                    {255u, SOL_ARGB(0, 20, 20, 40)}};
    sol_gradient_stop_t sky[3] = {{0u, SOL_RGB(25, 15, 55)},
                                  {128u, SOL_RGB(185, 50, 110)},
                                  {255u, SOL_RGB(255, 190, 90)}};
    int32_t t = (int32_t)((tick / 6u) % 600u);
    int32_t osc = (t < 300) ? t : (600 - t);
    int32_t cx = surf->width / 2 + (osc - 150) * 2;
    int32_t cy = surf->height / 2;

    sol_fill_rect_gradient_linear(surf, SOL_RECT(0, 0, surf->width, surf->height), 0, 0,
                                  surf->width, surf->height, sky, 3u, true);
    sol_fill_rect_gradient_radial(surf, SOL_RECT(0, 0, surf->width, surf->height), cx, cy,
                                  surf->height / 2, stops, 3u, true);
}

static void vb_scene_blur_storm(sol_surface_t *surf, uint64_t tick) {
    int i;
    int32_t ox = (int32_t)((tick / 8u) % 200u);
    int32_t mv = (ox < 100) ? ox : (200 - ox);

    sol_fill_rect_gradient_4(surf, SOL_RECT(0, 0, surf->width, surf->height), SOL_RGB(30, 50, 140),
                             SOL_RGB(220, 60, 120), SOL_RGB(240, 180, 50), SOL_RGB(25, 160, 140));
    sol_fill_circle_aa(surf, surf->width / 3 + mv, surf->height / 2, 130, SOL_RGB(255, 90, 90));
    sol_fill_triangle_aa(surf, surf->width / 2 - mv, 80, surf->width - 120, surf->height - 80, 180,
                         surf->height - 100, SOL_RGB(70, 230, 160));

    for (i = 0; i < 4; ++i) {
        int32_t px = 40 + (i % 2) * (surf->width / 2 - 20) + mv / 2;
        int32_t py = 40 + (i / 2) * (surf->height / 2 - 20);
        int32_t pw = surf->width / 2 - 100;
        int32_t ph = surf->height / 2 - 80;
        sol_rect_t pane = SOL_RECT(px, py, pw, ph);
        sol_blur_rounded_rect(surf, pane, 16, 14);
        sol_fill_rounded_rect_aa(surf, pane, 16, SOL_ARGB(95, 20, 24, 42));
        sol_draw_rounded_rect_aa(surf, pane, 16, 1, SOL_ARGB(140, 255, 255, 255));
    }
}

static void vb_scene_blit_storm(sol_surface_t *surf, const vb_app_t *app, uint64_t tick) {
    int i;
    int32_t deg = (int32_t)((tick / 6u) % 360u);
    sol_clear(surf, SOL_RGB(14, 16, 26));

    for (i = 0; i < 24; ++i) {
        int32_t col = i % 6;
        int32_t row = i / 6;
        int32_t dx = 80 + col * ((surf->width - 160) / 6);
        int32_t dy = 80 + row * ((surf->height - 140) / 4);
        sol_mat2x3_t m = sol_mat2x3_mul(
            sol_mat2x3_translate(dx + VB_SPRITE_SZ / 2, dy + VB_SPRITE_SZ / 2),
            sol_mat2x3_mul(sol_mat2x3_rotate_deg(deg + i * 15),
                           sol_mat2x3_translate(-VB_SPRITE_SZ / 2, -VB_SPRITE_SZ / 2)));
        sol_blit_transformed(surf, &app->sprite_surf, SOL_RECT(0, 0, VB_SPRITE_SZ, VB_SPRITE_SZ), m,
                             true, SOL_BLEND_SRC_OVER);
    }
}

static void vb_scene_alpha_overdraw(sol_surface_t *surf, uint64_t tick) {
    int i;
    int32_t s = (int32_t)((tick / 10u) % 120u);
    sol_clear(surf, SOL_RGB(10, 12, 20));
    for (i = 0; i < 16; ++i) {
        int32_t inset = i * 12 + (s / 4);
        sol_fill_rect(surf, SOL_RECT(inset, inset, surf->width - inset * 2, surf->height - inset * 2),
                      SOL_ARGB(42, (uint8_t)(40 + i * 12), (uint8_t)(220 - i * 10), 255u));
    }
}

static void vb_print_summary_console(const vb_app_t *app) {
    int i;
    double fps_sum = 0.0;
    printf("\n====================================================================\n");
    printf(" SolsticeSFG Live Visual Benchmark Summary (%dx%d)\n", app->last_w, app->last_h);
    printf(" Threads: %d (%s)  |  SIMD: %s\n", sol_mt_thread_count(),
           (sol_mt_thread_count() > 1) ? "MT" : "1T", sol_simd_backend_name());
    printf("====================================================================\n");
    for (i = 0; i < VB_SCENE_COUNT; ++i) {
        const vb_scene_stat_t *st = &app->stats[i];
        fps_sum += st->avg_fps;
        printf("  %-36s | %6.1f FPS | %6.2f ms | %6.0f MPix/s\n", k_vb_names[i], st->avg_fps,
               st->avg_ms, st->avg_mpix);
    }
    printf("--------------------------------------------------------------------\n");
    printf("  Overall Average                      | %6.1f FPS\n", fps_sum / VB_SCENE_COUNT);
    printf("====================================================================\n");
}

static void vb_draw_summary_screen(sol_surface_t *surf, vb_app_t *app) {
    int32_t cw = vb_min_i32(840, surf->width - 32);
    int32_t ch = vb_min_i32(430, surf->height - 32);
    sol_rect_t card = SOL_RECT((surf->width - cw) / 2, (surf->height - ch) / 2, cw, ch);
    sol_text_style_t st;
    char line[160];
    double fps_sum = 0.0;
    int i;

    sol_fill_rect_gradient_4(surf, SOL_RECT(0, 0, surf->width, surf->height), SOL_RGB(14, 18, 40),
                             SOL_RGB(48, 22, 62), SOL_RGB(20, 48, 72), SOL_RGB(12, 16, 28));

    sol_draw_box_shadow(surf, card, 14, 0, 10, 24, 0, SOL_ARGB(170, 0, 0, 0));
    sol_fill_rounded_rect_aa(surf, card, 14, SOL_ARGB(220, 18, 20, 34));
    sol_draw_rounded_rect_aa(surf, card, 14, 1, SOL_ARGB(140, 140, 180, 255));

    st = sol_text_style_default(SOL_COLOR_WHITE);
    st.px_height = 22;
    st.flags = SOL_TEXT_BOLD;
    sol_text_draw(surf, &app->font, card.x + 24, card.y + 20,
                  "SolsticeSFG Visual Benchmark Summary (Includes BitBlt Present)", (size_t)-1,
                  &st);

    snprintf(line, sizeof(line), "Resolution: %dx%d  |  Threads: %d (%s)  |  SIMD: %s",
             surf->width, surf->height, sol_mt_thread_count(),
             (sol_mt_thread_count() > 1) ? "MT ON" : "1T OFF", sol_simd_backend_name());
    st = sol_text_style_default(SOL_RGB(165, 205, 255));
    st.px_height = 14;
    sol_text_draw(surf, &app->font, card.x + 24, card.y + 52, line, (size_t)-1, &st);
    sol_draw_hline(surf, card.x + 24, card.y + 78, card.w - 48, SOL_ARGB(80, 255, 255, 255));

    for (i = 0; i < VB_SCENE_COUNT; ++i) {
        const vb_scene_stat_t *sc = &app->stats[i];
        int32_t ry = card.y + 92 + i * 40;
        sol_color_t row_bg = (i % 2 == 0) ? SOL_ARGB(80, 35, 42, 70) : SOL_ARGB(40, 25, 30, 52);
        sol_color_t col_fps = (sc->avg_fps >= 60.0)
                                  ? SOL_RGB(95, 245, 150)
                                  : ((sc->avg_fps >= 30.0) ? SOL_RGB(255, 210, 80)
                                                           : SOL_RGB(255, 95, 110));

        fps_sum += sc->avg_fps;
        sol_fill_rounded_rect_aa(surf, SOL_RECT(card.x + 24, ry, card.w - 48, 32), 6, row_bg);

        st = sol_text_style_default(SOL_RGB(230, 235, 250));
        st.px_height = 15;
        sol_text_draw(surf, &app->font, card.x + 36, ry + 7, k_vb_names[i], (size_t)-1, &st);

        snprintf(line, sizeof(line), "%6.1f FPS   |   %5.2f ms   |   %5.0f MPix/s", sc->avg_fps,
                 sc->avg_ms, sc->avg_mpix);
        st = sol_text_style_default(col_fps);
        st.px_height = 15;
        st.flags = SOL_TEXT_BOLD;
        sol_text_draw_box(surf, &app->font,
                          SOL_RECT(card.x + card.w - 390, ry, 354, 32), line, (size_t)-1, &st,
                          SOL_ALIGN_RIGHT, SOL_VALIGN_MIDDLE, SOL_WRAP_NONE);
    }

    sol_draw_hline(surf, card.x + 24, card.y + 342, card.w - 48, SOL_ARGB(80, 255, 255, 255));
    snprintf(line, sizeof(line), "Overall Mean: %.1f FPS", fps_sum / VB_SCENE_COUNT);
    st = sol_text_style_default(SOL_RGB(120, 255, 175));
    st.px_height = 18;
    st.flags = SOL_TEXT_BOLD;
    sol_text_draw(surf, &app->font, card.x + 24, card.y + 356, line, (size_t)-1, &st);

    st = sol_text_style_default(SOL_RGB(160, 170, 200));
    st.px_height = 13;
    sol_text_draw(surf, &app->font, card.x + 24, card.y + 390,
                  "[R] Re-run Full Pass   [1-6] Inspect Scene   [M] Toggle MT   [V] Toggle SIMD   "
                  "[ESC] Quit",
                  (size_t)-1, &st);
}

static void vb_draw_hud(sol_surface_t *surf, vb_app_t *app, uint64_t elapsed_ms) {
    sol_rect_t hud = SOL_RECT(surf->width - 436, 16, 420, 236);
    sol_text_style_t st;
    char line[160];
    int i;
    sol_color_t fps_col = (app->cur_fps >= 60.0)
                              ? SOL_RGB(95, 245, 150)
                              : ((app->cur_fps >= 30.0) ? SOL_RGB(255, 210, 80)
                                                        : SOL_RGB(255, 95, 110));

    sol_draw_box_shadow(surf, hud, 12, 0, 6, 14, 0, SOL_ARGB(170, 0, 0, 0));
    sol_fill_rounded_rect_aa(surf, hud, 12, SOL_ARGB(215, 16, 18, 30));
    sol_draw_rounded_rect_aa(surf, hud, 12, 1, SOL_ARGB(130, 140, 180, 255));

    st = sol_text_style_default(SOL_COLOR_WHITE);
    st.px_height = 15;
    st.flags = SOL_TEXT_BOLD;
    sol_text_draw(surf, &app->font, hud.x + 14, hud.y + 12, k_vb_names[app->scene], (size_t)-1,
                  &st);

    snprintf(line, sizeof(line), "%.1f FPS  |  %.2f ms  |  %.0f MPix/s", app->cur_fps, app->cur_ms,
             app->cur_mpix);
    st = sol_text_style_default(fps_col);
    st.px_height = 20;
    st.flags = SOL_TEXT_BOLD;
    sol_text_draw(surf, &app->font, hud.x + 14, hud.y + 36, line, (size_t)-1, &st);

    snprintf(line, sizeof(line), "[M] Threads: %d (%s)   [V] SIMD: %s", sol_mt_thread_count(),
             (sol_mt_thread_count() > 1) ? "MT ON" : "1T OFF", sol_simd_backend_name());
    st = sol_text_style_default(SOL_RGB(180, 215, 255));
    st.px_height = 14;
    sol_text_draw(surf, &app->font, hud.x + 14, hud.y + 66, line, (size_t)-1, &st);

    if (app->suite_running) {
        uint64_t total_dur = VB_WARMUP_MS + VB_MEASURE_MS;
        int32_t pct = (int32_t)((elapsed_ms * 100u) / total_dur);
        if (pct > 100) {
            pct = 100;
        }
        snprintf(line, sizeof(line), "AUTO PASS: Scene %d/%d (%d%%) | %dx%d",
                 (int)(app->scene + 1), VB_SCENE_COUNT, (int)pct, surf->width, surf->height);
        st = sol_text_style_default(SOL_RGB(255, 210, 95));
    } else {
        snprintf(line, sizeof(line), "%dx%d | [R] Run Suite | [1-6] Scene | [M/V] Toggle",
                 surf->width, surf->height);
        st = sol_text_style_default(SOL_RGB(160, 170, 200));
    }
    st.px_height = 13;
    sol_text_draw(surf, &app->font, hud.x + 14, hud.y + 88, line, (size_t)-1, &st);

    if (app->suite_running) {
        int32_t bar_w = hud.w - 28;
        int32_t fill_w = (int32_t)(((uint64_t)bar_w * elapsed_ms) / (VB_WARMUP_MS + VB_MEASURE_MS));
        if (fill_w > bar_w) {
            fill_w = bar_w;
        }
        sol_fill_rounded_rect_aa(surf, SOL_RECT(hud.x + 14, hud.y + 109, bar_w, 6), 3,
                                 SOL_RGB(35, 40, 62));
        if (fill_w > 0) {
            sol_fill_rounded_rect_aa(surf, SOL_RECT(hud.x + 14, hud.y + 109, fill_w, 6), 3,
                                     SOL_RGB(95, 220, 165));
        }
    }

    {
        sol_rect_t gr = SOL_RECT(hud.x + 14, hud.y + 124, hud.w - 28, 96);
        int32_t y_60fps = gr.y + gr.h - (int32_t)((16.66 / 33.33) * gr.h);
        sol_fill_rect(surf, gr, SOL_RGB(10, 12, 22));
        sol_draw_hline(surf, gr.x, y_60fps, gr.w, SOL_ARGB(100, 95, 245, 150));

        for (i = 0; i < VB_HISTORY; ++i) {
            int idx = (app->hist_pos + i) % VB_HISTORY;
            double ms = app->frame_ms_hist[idx];
            int32_t bx = gr.x + (i * gr.w) / VB_HISTORY;
            int32_t bw = vb_max_i32(1, gr.w / VB_HISTORY);
            int32_t bh;
            sol_color_t bar_c;

            if (ms <= 0.0) {
                continue;
            }
            if (ms > 33.33) {
                ms = 33.33;
            }
            bh = (int32_t)((ms / 33.33) * (double)(gr.h - 2));
            if (bh < 1) {
                bh = 1;
            }
            bar_c = (ms <= 16.66) ? SOL_RGB(90, 235, 150) : SOL_RGB(255, 130, 90);
            sol_fill_rect(surf, SOL_RECT(bx, gr.y + gr.h - bh, bw, bh), bar_c);
        }
        sol_draw_rect(surf, gr, SOL_ARGB(90, 255, 255, 255));
    }
}

static void vb_render_frame(sol_window_t *win, vb_app_t *app) {
    sol_surface_t *surf = sol_window_surface(win);
    uint64_t now_ms = sol_time_ms();
    uint64_t t0 = sol_time_ns();
    uint64_t tick = now_ms - app->start_ms;
    uint64_t t1;
    double ms;

    if (surf == NULL) {
        return;
    }

    if (surf->width != app->last_w || surf->height != app->last_h) {
        app->last_w = surf->width;
        app->last_h = surf->height;
        if (app->suite_running && app->scene < VB_SCENE_COUNT) {
            memset(&app->stats[app->scene], 0, sizeof(app->stats[app->scene]));
            app->scene_start_ms = now_ms;
        }
    }

    if (app->scene >= VB_SCENE_COUNT) {
        vb_draw_summary_screen(surf, app);
        sol_window_present(win);
        return;
    }

    switch (app->scene) {
    case 0:
        vb_scene_de_frame(surf, tick);
        break;
    case 1:
        vb_scene_cards_shadows(surf, tick);
        break;
    case 2:
        vb_scene_gradients(surf, tick);
        break;
    case 3:
        vb_scene_blur_storm(surf, tick);
        break;
    case 4:
        vb_scene_blit_storm(surf, app, tick);
        break;
    default:
        vb_scene_alpha_overdraw(surf, tick);
        break;
    }

    vb_draw_hud(surf, app, now_ms - app->scene_start_ms);
    sol_window_present(win);

    t1 = sol_time_ns();
    ms = (double)(t1 - t0) / 1e6;
    if (ms < 0.05) {
        ms = 0.05;
    }
    app->cur_ms = app->cur_ms * 0.85 + ms * 0.15;
    app->cur_fps = 1000.0 / app->cur_ms;
    app->cur_mpix = ((double)surf->width * (double)surf->height) / (app->cur_ms * 1000.0);
    app->frame_ms_hist[app->hist_pos] = ms;
    app->hist_pos = (app->hist_pos + 1) % VB_HISTORY;

    if (app->suite_running) {
        uint64_t elapsed = now_ms - app->scene_start_ms;
        if (elapsed >= VB_WARMUP_MS) {
            vb_scene_stat_t *st = &app->stats[app->scene];
            st->frames++;
            st->total_ms += ms;
        }
        if (elapsed >= VB_WARMUP_MS + VB_MEASURE_MS) {
            vb_scene_stat_t *st = &app->stats[app->scene];
            if (st->frames > 0u && st->total_ms > 0.0) {
                st->avg_ms = st->total_ms / (double)st->frames;
                st->avg_fps = 1000.0 / st->avg_ms;
                st->avg_mpix = ((double)surf->width * (double)surf->height) / (st->avg_ms * 1000.0);
            }
            st->done = true;
            app->scene++;
            app->scene_start_ms = now_ms;
            if (app->scene >= VB_SCENE_COUNT) {
                app->suite_running = false;
                if (!app->summary_printed) {
                    app->summary_printed = true;
                    vb_print_summary_console(app);
                }
            }
        }
    }
}

static void vb_paint_cb(sol_window_t *win, void *user_data) {
    vb_render_frame(win, (vb_app_t *)user_data);
}

int main(void) {
    sol_window_t *win;
    static vb_app_t app;
    sol_event_t ev;
    bool running = true;

    memset(&app, 0, sizeof(app));
    app.start_ms = sol_time_ms();
    app.cur_ms = 16.0;
    app.cur_fps = 60.0;

    sol_mt_init(0);
    vb_init_assets(&app);

    win = sol_window_create("SolsticeSFG Live Visual Benchmark (v1.0.0)", 1280, 720);
    if (win == NULL) {
        fprintf(stderr, "Failed to create benchmark window\n");
        sol_font_destroy(&app.font);
        sol_mt_shutdown();
        return 1;
    }
    sol_window_set_paint_cb(win, vb_paint_cb, &app);
    vb_start_suite(&app);

    while (running) {
        while (sol_window_poll_event(win, &ev)) {
            if (ev.type == SOL_EVENT_QUIT) {
                running = false;
            } else if (ev.type == SOL_EVENT_KEY_DOWN) {
                if (ev.key == SOL_KEY_ESCAPE) {
                    running = false;
                } else if (ev.key == SOL_KEY_R) {
                    vb_start_suite(&app);
                } else if (ev.key >= SOL_KEY_1 && ev.key <= SOL_KEY_6) {
                    app.scene = (int32_t)(ev.key - SOL_KEY_1);
                    app.suite_running = false;
                } else if (ev.key == SOL_KEY_M) {
                    if (sol_mt_thread_count() > 1) {
                        sol_mt_shutdown();
                    } else {
                        sol_mt_init(0);
                    }
                    if (app.suite_running) {
                        vb_start_suite(&app);
                    }
                } else if (ev.key == SOL_KEY_V) {
                    sol_simd_set_enabled(!sol_simd_is_enabled());
                    if (app.suite_running) {
                        vb_start_suite(&app);
                    }
                }
            }
        }

        vb_render_frame(win, &app);
        sol_sleep_ms(0u);
    }

    sol_window_destroy(win);
    sol_font_destroy(&app.font);
    sol_mt_shutdown();
    return 0;
}
