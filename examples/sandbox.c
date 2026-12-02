#include <stdio.h>

#include "sol_backend.h"

#define AIM_TARGET_SIZE 96
#define AIM_MAX_WAVES 10

typedef struct aim_wave {
    bool active;
    bool is_hit;
    int32_t x;
    int32_t y;
    uint64_t start_ms;
} aim_wave_t;

typedef struct aim_state {
    bool initialized;
    uint32_t rng;
    int32_t pos_x_fp8;
    int32_t pos_y_fp8;
    int32_t vel_x_fp8;
    int32_t vel_y_fp8;
    uint64_t next_change_ms;
    uint64_t next_jump_ms;
    uint32_t hover_blend; /* 0..255 */
    uint32_t hits;
    uint32_t misses;
    aim_wave_t waves[AIM_MAX_WAVES];

    uint32_t normal_px[AIM_TARGET_SIZE * AIM_TARGET_SIZE];
    uint32_t green_px[AIM_TARGET_SIZE * AIM_TARGET_SIZE];
    uint32_t work_px[AIM_TARGET_SIZE * AIM_TARGET_SIZE];
    sol_surface_t normal_surf;
    sol_surface_t green_surf;
    sol_surface_t work_surf;
} aim_state_t;

static uint32_t aim_rand(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0u) {
        x = 0x9E3779B9u;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int32_t aim_rand_range(uint32_t *state, int32_t lo, int32_t hi) {
    if (hi <= lo) {
        return lo;
    }
    return lo + (int32_t)(aim_rand(state) % (uint32_t)(hi - lo + 1));
}

static void aim_build_fallback_png(sol_image_t *out_img) {
    enum { SRC_SZ = 128 };
    uint32_t tmp_px[SRC_SZ * SRC_SZ];
    uint8_t png_buf[SRC_SZ * SRC_SZ * 5 + 256];
    sol_surface_t tmp_surf;
    size_t png_len = 0u;

    sol_surface_init(&tmp_surf, tmp_px, SRC_SZ, SRC_SZ, SRC_SZ);
    sol_fill_rect_gradient_4(&tmp_surf, SOL_RECT(0, 0, SRC_SZ, SRC_SZ), SOL_RGB(255, 80, 90),
                             SOL_RGB(255, 200, 60), SOL_RGB(70, 140, 255), SOL_RGB(190, 70, 240));
    sol_fill_circle_aa(&tmp_surf, 64, 64, 52, SOL_ARGB(220, 25, 28, 45));
    sol_fill_circle_aa(&tmp_surf, 64, 64, 38, SOL_RGB(255, 110, 70));
    sol_fill_circle_aa(&tmp_surf, 64, 64, 22, SOL_COLOR_WHITE);
    sol_fill_circle_aa(&tmp_surf, 64, 64, 10, SOL_RGB(255, 60, 80));
    sol_draw_rounded_rect_aa(&tmp_surf, SOL_RECT(2, 2, SRC_SZ - 4, SRC_SZ - 4), 18, 4,
                             SOL_COLOR_WHITE);

    if (sol_image_encode_png(&tmp_surf, png_buf, sizeof(png_buf), &png_len) == SOL_OK) {
        if (sol_image_load_png_mem(out_img, png_buf, png_len, NULL) == SOL_OK) {
            return;
        }
    }

    /* Ultra-safe emergency fallback */
    out_img->pixels = NULL;
    out_img->owns_memory = false;
}

static void aim_randomize_velocity(aim_state_t *aim) {
    /* Random speed in [2..9] px/tick (~120..560 px/sec) in random direction */
    int32_t speed_fp8 = aim_rand_range(&aim->rng, 380, 1850);
    int32_t vx = aim_rand_range(&aim->rng, -1000, 1000);
    int32_t vy = aim_rand_range(&aim->rng, -1000, 1000);
    int64_t len2;

    if (vx == 0 && vy == 0) {
        vx = 700;
        vy = -500;
    }

    len2 = (int64_t)vx * (int64_t)vx + (int64_t)vy * (int64_t)vy;
    /* Normalize via integer sqrt approx */
    {
        uint32_t d = 1u;
        uint64_t bit = (uint64_t)1 << 30;
        uint64_t n = (uint64_t)len2;
        uint64_t res = 0u;
        while (bit > n) {
            bit >>= 2;
        }
        while (bit != 0u) {
            if (n >= res + bit) {
                n -= res + bit;
                res = (res >> 1) + bit;
            } else {
                res >>= 1;
            }
            bit >>= 2;
        }
        d = (res > 0u) ? (uint32_t)res : 1u;
        aim->vel_x_fp8 = (int32_t)(((int64_t)vx * (int64_t)speed_fp8) / (int64_t)d);
        aim->vel_y_fp8 = (int32_t)(((int64_t)vy * (int64_t)speed_fp8) / (int64_t)d);
    }
}

static void aim_init(aim_state_t *aim, const char *png_path, uint64_t now_ms) {
    sol_image_t img;
    bool loaded = false;
    size_t i;

    aim->rng = (uint32_t)(now_ms ^ 0xA5A55A5Aull);
    if (aim->rng == 0u) {
        aim->rng = 0x13572468u;
    }

    aim->pos_x_fp8 = 350 * 256;
    aim->pos_y_fp8 = 230 * 256;
    aim_randomize_velocity(aim);
    aim->next_change_ms = now_ms + 600u;
    aim->next_jump_ms = now_ms + 2400u;
    aim->hover_blend = 0u;
    aim->hits = 0u;
    aim->misses = 0u;

    for (i = 0u; i < AIM_MAX_WAVES; ++i) {
        aim->waves[i].active = false;
    }

    sol_surface_init(&aim->normal_surf, aim->normal_px, AIM_TARGET_SIZE, AIM_TARGET_SIZE,
                     AIM_TARGET_SIZE);
    sol_surface_init(&aim->green_surf, aim->green_px, AIM_TARGET_SIZE, AIM_TARGET_SIZE,
                     AIM_TARGET_SIZE);
    sol_surface_init(&aim->work_surf, aim->work_px, AIM_TARGET_SIZE, AIM_TARGET_SIZE,
                     AIM_TARGET_SIZE);

    if (png_path != NULL) {
        sol_status_t st = sol_image_load_file(&img, png_path, NULL);
        if (st == SOL_OK) {
            loaded = true;
            printf("[Aim] Loaded '%s' (%dx%d)\n", png_path, img.surface.width, img.surface.height);
        } else {
            fprintf(stderr, "[Aim] Failed to load '%s' (status=%d)\n", png_path, (int)st);
        }
    }
    if (!loaded && sol_image_load_file(&img, "target.png", NULL) == SOL_OK) {
        loaded = true;
        printf("[Aim] Loaded 'target.png' (%dx%d)\n", img.surface.width, img.surface.height);
    }
    if (!loaded) {
        aim_build_fallback_png(&img);
        loaded = (img.pixels != NULL);
    }

    if (loaded) {
        /* Force-scale any PNG dimensions to exact AIM_TARGET_SIZE x AIM_TARGET_SIZE */
        sol_clear(&aim->normal_surf, SOL_COLOR_TRANSPARENT);
        sol_blit_scaled(&aim->normal_surf, SOL_RECT(0, 0, AIM_TARGET_SIZE, AIM_TARGET_SIZE),
                        &img.surface, SOL_RECT(0, 0, img.surface.width, img.surface.height), true,
                        SOL_BLEND_NONE);
        sol_image_destroy(&img);
    } else {
        sol_clear(&aim->normal_surf, SOL_COLOR_RED);
    }

    /* Precompute green-hue shifted version (hue = 120 deg) preserving value, saturation & alpha */
    for (i = 0u; i < (size_t)(AIM_TARGET_SIZE * AIM_TARGET_SIZE); ++i) {
        uint32_t c = aim->normal_px[i];
        uint16_t h = 0u;
        uint8_t s = 0u;
        uint8_t v = 0u;
        uint8_t green_s;
        sol_color_to_hsv(c, &h, &s, &v);
        green_s = (s < 120u) ? 140u : s;
        aim->green_px[i] = sol_color_from_hsv(120u, green_s, v, SOL_COLOR_A(c));
    }

    aim->initialized = true;
}

static void aim_spawn_wave(aim_state_t *aim, int32_t x, int32_t y, bool is_hit, uint64_t now_ms) {
    size_t i;
    size_t oldest_idx = 0u;
    uint64_t oldest_ms = UINT64_MAX;

    for (i = 0u; i < AIM_MAX_WAVES; ++i) {
        if (!aim->waves[i].active) {
            aim->waves[i].active = true;
            aim->waves[i].is_hit = is_hit;
            aim->waves[i].x = x;
            aim->waves[i].y = y;
            aim->waves[i].start_ms = now_ms;
            return;
        }
        if (aim->waves[i].start_ms < oldest_ms) {
            oldest_ms = aim->waves[i].start_ms;
            oldest_idx = i;
        }
    }

    aim->waves[oldest_idx].active = true;
    aim->waves[oldest_idx].is_hit = is_hit;
    aim->waves[oldest_idx].x = x;
    aim->waves[oldest_idx].y = y;
    aim->waves[oldest_idx].start_ms = now_ms;
}

static void aim_update_and_click(aim_state_t *aim, sol_surface_t *surf, int32_t mx, int32_t my,
                                 bool clicked, uint64_t now_ms) {
    int32_t min_x = 12;
    int32_t min_y = 64;
    int32_t max_x = surf->width - AIM_TARGET_SIZE - 12;
    int32_t max_y = surf->height - AIM_TARGET_SIZE - 12;
    if (max_x <= min_x) {
        max_x = min_x + 1;
    }
    if (max_y <= min_y) {
        max_y = min_y + 1;
    }
    sol_rect_t target_rect;
    bool hovered;

    if (now_ms >= aim->next_change_ms) {
        aim_randomize_velocity(aim);
        aim->next_change_ms = now_ms + (uint64_t)aim_rand_range(&aim->rng, 250, 950);
    }

    if (now_ms >= aim->next_jump_ms) {
        aim->pos_x_fp8 = aim_rand_range(&aim->rng, min_x, max_x) * 256;
        aim->pos_y_fp8 = aim_rand_range(&aim->rng, min_y, max_y) * 256;
        aim_randomize_velocity(aim);
        aim->next_jump_ms = now_ms + (uint64_t)aim_rand_range(&aim->rng, 1600, 3200);
    }

    aim->pos_x_fp8 += aim->vel_x_fp8;
    aim->pos_y_fp8 += aim->vel_y_fp8;

    if (aim->pos_x_fp8 < min_x * 256) {
        aim->pos_x_fp8 = min_x * 256;
        aim->vel_x_fp8 = -aim->vel_x_fp8;
    } else if (aim->pos_x_fp8 > max_x * 256) {
        aim->pos_x_fp8 = max_x * 256;
        aim->vel_x_fp8 = -aim->vel_x_fp8;
    }

    if (aim->pos_y_fp8 < min_y * 256) {
        aim->pos_y_fp8 = min_y * 256;
        aim->vel_y_fp8 = -aim->vel_y_fp8;
    } else if (aim->pos_y_fp8 > max_y * 256) {
        aim->pos_y_fp8 = max_y * 256;
        aim->vel_y_fp8 = -aim->vel_y_fp8;
    }

    target_rect =
        SOL_RECT(aim->pos_x_fp8 >> 8, aim->pos_y_fp8 >> 8, AIM_TARGET_SIZE, AIM_TARGET_SIZE);
    hovered = sol_rect_contains_point(target_rect, mx, my);

    if (hovered) {
        aim->hover_blend = (aim->hover_blend + 48u > 255u) ? 255u : (aim->hover_blend + 48u);
    } else {
        aim->hover_blend = (aim->hover_blend < 32u) ? 0u : (aim->hover_blend - 32u);
    }

    if (clicked && my > 52) {
        if (hovered) {
            aim->hits++;
            aim_spawn_wave(aim, target_rect.x + AIM_TARGET_SIZE / 2,
                           target_rect.y + AIM_TARGET_SIZE / 2, true, now_ms);
            aim_randomize_velocity(aim);
            aim->next_change_ms = now_ms + (uint64_t)aim_rand_range(&aim->rng, 250, 800);
        } else {
            aim->misses++;
            aim_spawn_wave(aim, mx, my, false, now_ms);
        }
    }
}

static void render_scene_aim_test(sol_surface_t *surf, aim_state_t *aim, int32_t mx, int32_t my,
                                  uint64_t now_ms) {
    int32_t tx = aim->pos_x_fp8 >> 8;
    int32_t ty = aim->pos_y_fp8 >> 8;
    size_t i;

    /* Subtle dark aim-trainer grid arena */
    sol_fill_rect_gradient_v(surf, SOL_RECT(0, 53, surf->width, surf->height - 53),
                             SOL_RGB(12, 14, 24), SOL_RGB(20, 24, 38));
    {
        int32_t gx;
        int32_t gy;
        for (gx = 0; gx < surf->width; gx += 48) {
            sol_draw_vline(surf, gx, 53, surf->height - 53, SOL_ARGB(20, 255, 255, 255));
        }
        for (gy = 53; gy < surf->height; gy += 48) {
            sol_draw_hline(surf, 0, gy, surf->width, SOL_ARGB(20, 255, 255, 255));
        }
    }

    /* Render shockwaves behind & around the target */
    for (i = 0u; i < AIM_MAX_WAVES; ++i) {
        if (!aim->waves[i].active) {
            continue;
        }
        {
            uint64_t elapsed = now_ms - aim->waves[i].start_ms;
            uint64_t dur = aim->waves[i].is_hit ? 520u : 260u;
            if (elapsed >= dur) {
                aim->waves[i].active = false;
                continue;
            }

            {
                uint32_t t255 = (uint32_t)((elapsed * 255u) / dur);
                uint8_t alpha = (uint8_t)(((255u - t255) * (255u - t255)) >> 8);

                if (aim->waves[i].is_hit) {
                    int32_t r1 = (AIM_TARGET_SIZE / 2) + (int32_t)((t255 * 95u) / 255u);
                    int32_t r2 = (AIM_TARGET_SIZE / 2) + (int32_t)((t255 * 55u) / 255u);
                    sol_draw_circle_aa(surf, aim->waves[i].x, aim->waves[i].y, r1, 4,
                                       SOL_ARGB((uint8_t)((alpha * 180u) / 255u), 90, 255, 150));
                    sol_draw_circle_aa(surf, aim->waves[i].x, aim->waves[i].y, r2, 2,
                                       SOL_ARGB((uint8_t)((alpha * 130u) / 255u), 200, 255, 220));
                } else {
                    int32_t r = 6 + (int32_t)((t255 * 22u) / 255u);
                    sol_draw_circle_aa(surf, aim->waves[i].x, aim->waves[i].y, r, 2,
                                       SOL_ARGB((uint8_t)((alpha * 160u) / 255u), 255, 80, 90));
                }
            }
        }
    }

    /* Soft shadow behind the target + force-scaled PNG with smooth HSV green hue shift */
    sol_draw_box_shadow(surf, SOL_RECT(tx, ty, AIM_TARGET_SIZE, AIM_TARGET_SIZE), 12, 0, 8, 18, 0,
                        SOL_ARGB(140, 0, 0, 0));

    if (aim->hover_blend == 0u) {
        sol_blit(surf, tx, ty, &aim->normal_surf);
    } else if (aim->hover_blend == 255u) {
        sol_blit(surf, tx, ty, &aim->green_surf);
    } else {
        uint8_t t = (uint8_t)aim->hover_blend;
        for (i = 0u; i < (size_t)(AIM_TARGET_SIZE * AIM_TARGET_SIZE); ++i) {
            aim->work_px[i] = sol_color_lerp(aim->normal_px[i], aim->green_px[i], t);
        }
        sol_blit(surf, tx, ty, &aim->work_surf);
    }

    if (aim->hover_blend > 0u) {
        sol_draw_rounded_rect_aa(surf,
                                 SOL_RECT(tx - 2, ty - 2, AIM_TARGET_SIZE + 4, AIM_TARGET_SIZE + 4),
                                 10, 2, SOL_ARGB((uint8_t)aim->hover_blend, 100, 255, 140));
    }

    /* Precision aim crosshair on cursor */
    if (my > 52) {
        sol_color_t ch_col = (aim->hover_blend > 128u) ? SOL_RGB(100, 255, 140) : SOL_COLOR_WHITE;
        sol_draw_circle_aa(surf, mx, my, 10, 2, SOL_ARGB(200, 255, 255, 255));
        sol_draw_line(surf, mx - 16, my, mx - 5, my, ch_col);
        sol_draw_line(surf, mx + 5, my, mx + 16, my, ch_col);
        sol_draw_line(surf, mx, my - 16, mx, my - 5, ch_col);
        sol_draw_line(surf, mx, my + 5, mx, my + 16, ch_col);
    }
}

static void draw_topbar(sol_surface_t *surf, int32_t active_tab, int32_t mouse_x, int32_t mouse_y) {
    int32_t i;
    sol_color_t tab_colors[7] = {SOL_RGB(90, 140, 255),  SOL_RGB(255, 110, 120),
                                 SOL_RGB(70, 210, 160),  SOL_RGB(255, 185, 60),
                                 SOL_RGB(185, 110, 255), SOL_RGB(80, 235, 120),
                                 SOL_RGB(255, 125, 200)};

    sol_fill_rect(surf, SOL_RECT(0, 0, surf->width, 52), SOL_ARGB(235, 18, 20, 32));
    sol_draw_hline(surf, 0, 52, surf->width, SOL_ARGB(90, 255, 255, 255));

    for (i = 0; i < 7; ++i) {
        sol_rect_t tab = SOL_RECT(12 + i * 110, 10, 100, 32);
        bool hovered = sol_rect_contains_point(tab, mouse_x, mouse_y);
        bool active = (i == active_tab);
        sol_color_t bg =
            active ? tab_colors[i] : (hovered ? SOL_RGB(52, 58, 84) : SOL_RGB(34, 38, 56));

        sol_fill_rounded_rect_aa(surf, tab, 8, bg);
        if (active) {
            sol_draw_rounded_rect_aa(surf, tab, 8, 1, SOL_COLOR_WHITE);
        }

        if (i == 0) {
            sol_fill_circle_aa(surf, tab.x + 50, tab.y + 16, 7, SOL_COLOR_WHITE);
        } else if (i == 1) {
            sol_fill_circle_aa(surf, tab.x + 45, tab.y + 16, 6, SOL_ARGB(190, 255, 255, 255));
            sol_fill_circle_aa(surf, tab.x + 55, tab.y + 16, 6, SOL_ARGB(190, 255, 255, 255));
        } else if (i == 2) {
            sol_fill_rect_gradient_h(surf, SOL_RECT(tab.x + 32, tab.y + 10, 36, 12),
                                     SOL_COLOR_WHITE, SOL_RGB(40, 40, 80));
        } else if (i == 3) {
            sol_draw_rect(surf, SOL_RECT(tab.x + 38, tab.y + 9, 24, 14), SOL_COLOR_WHITE);
            sol_fill_rect(surf, SOL_RECT(tab.x + 43, tab.y + 13, 14, 6), SOL_COLOR_WHITE);
        } else if (i == 4) {
            sol_fill_rounded_rect_aa(surf, SOL_RECT(tab.x + 36, tab.y + 8, 28, 16), 4,
                                     SOL_ARGB(150, 255, 255, 255));
            sol_draw_rounded_rect_aa(surf, SOL_RECT(tab.x + 36, tab.y + 8, 28, 16), 4, 1,
                                     SOL_COLOR_WHITE);
        } else if (i == 5) {
            sol_draw_circle_aa(surf, tab.x + 50, tab.y + 16, 7, 2, SOL_COLOR_WHITE);
            sol_draw_line(surf, tab.x + 40, tab.y + 16, tab.x + 60, tab.y + 16, SOL_COLOR_WHITE);
            sol_draw_line(surf, tab.x + 50, tab.y + 6, tab.x + 50, tab.y + 26, SOL_COLOR_WHITE);
        } else {
            /* Tab 7: 'A' glyph icon for Typography */
            sol_draw_line_thick_aa(surf, tab.x + 42, tab.y + 24, tab.x + 50, tab.y + 8, 2,
                                   SOL_CAP_ROUND, SOL_COLOR_WHITE);
            sol_draw_line_thick_aa(surf, tab.x + 50, tab.y + 8, tab.x + 58, tab.y + 24, 2,
                                   SOL_CAP_ROUND, SOL_COLOR_WHITE);
            sol_draw_line_aa(surf, tab.x + 45, tab.y + 19, tab.x + 55, tab.y + 19, SOL_COLOR_WHITE);
        }
    }
}

static void render_scene_shapes(sol_surface_t *surf, int32_t mx, int32_t my, int32_t radius,
                                uint64_t tick) {
    int32_t w = surf->width;
    int32_t h = surf->height;
    int32_t pulse = (int32_t)((tick / 20u) % 60u);
    int32_t anim = (pulse < 30) ? pulse : (60 - pulse);

    sol_fill_rect_gradient_v(surf, SOL_RECT(0, 53, w, h - 53), SOL_RGB(16, 18, 34),
                             SOL_RGB(38, 22, 54));

    sol_fill_rounded_rect(surf, SOL_RECT(24, 72, 270, 170), 16, SOL_ARGB(200, 28, 34, 54));
    sol_draw_rounded_rect(surf, SOL_RECT(24, 72, 270, 170), 16, SOL_RGB(110, 140, 255));

    sol_fill_rect_gradient_h(surf, SOL_RECT(44, 92, 230, 24), SOL_RGB(255, 95, 109),
                             SOL_RGB(255, 195, 113));
    sol_fill_rect(surf, SOL_SQUARE(44, 134, 64), SOL_RGB(70, 200, 160));
    sol_draw_rect_thick(surf, SOL_SQUARE(128, 134, 64), 4, SOL_COLOR_WHITE);

    sol_fill_circle(surf, 460 - anim / 2, 145, 62, SOL_ARGB(170, 255, 70, 90));
    sol_fill_circle(surf, 520 + anim / 2, 145, 62, SOL_ARGB(170, 70, 230, 140));
    sol_fill_circle(surf, 490, 200 + anim / 3, 62, SOL_ARGB(170, 70, 140, 255));

    sol_fill_triangle(surf, 90, 390, 190, 265, 290, 390, SOL_ARGB(220, 255, 165, 40));
    sol_draw_triangle(surf, 90, 390, 190, 265, 290, 390, SOL_COLOR_WHITE);

    sol_fill_ellipse(surf, 490, 345, 115, 46, SOL_ARGB(180, 40, 190, 230));
    sol_draw_ellipse(surf, 490, 345, 115, 46, SOL_COLOR_CYAN);

    if (my > 52) {
        sol_fill_circle(surf, mx, my, radius, SOL_ARGB(90, 255, 255, 255));
        sol_draw_circle(surf, mx, my, radius, SOL_ARGB(200, 255, 220, 100));
        sol_draw_line(surf, mx - 12, my, mx + 12, my, SOL_COLOR_WHITE);
        sol_draw_line(surf, mx, my - 12, mx, my + 12, SOL_COLOR_WHITE);
    }
}

static void render_scene_blending(sol_surface_t *surf, int32_t mx, int32_t my, int32_t radius) {
    sol_blend_mode_t modes[5] = {SOL_BLEND_SRC_OVER, SOL_BLEND_ADD, SOL_BLEND_MULTIPLY,
                                 SOL_BLEND_SCREEN, SOL_BLEND_OVERLAY};
    int32_t i;

    sol_fill_rect_gradient_4(surf, SOL_RECT(0, 53, surf->width, surf->height - 53),
                             SOL_RGB(40, 70, 180), SOL_RGB(220, 60, 110), SOL_RGB(250, 200, 60),
                             SOL_RGB(30, 180, 140));

    for (i = 0; i < 5; ++i) {
        sol_rect_t box = SOL_RECT(24 + i * 146, 110, 130, 240);
        sol_fill_rect_blend(surf, box, SOL_ARGB(180, 110, 190, 255), modes[i]);
        sol_draw_rect(surf, box, SOL_COLOR_WHITE);
    }

    if (my > 52) {
        sol_fill_rect_blend(surf, SOL_RECT(mx - radius, my - radius, radius * 2, radius * 2),
                            SOL_ARGB(180, 255, 120, 60), SOL_BLEND_ADD);
        sol_draw_rect(surf, SOL_RECT(mx - radius, my - radius, radius * 2, radius * 2),
                      SOL_COLOR_WHITE);
    }
}

static void render_scene_gradients(sol_surface_t *surf, int32_t mx, int32_t my, int32_t radius) {
    sol_gradient_stop_t sunset[4] = {{0u, SOL_RGB(25, 15, 55)},
                                     {90u, SOL_RGB(170, 45, 110)},
                                     {180u, SOL_RGB(255, 130, 60)},
                                     {255u, SOL_RGB(255, 235, 140)}};
    sol_gradient_stop_t glow[3] = {{0u, SOL_ARGB(240, 255, 255, 220)},
                                   {100u, SOL_ARGB(180, 90, 180, 255)},
                                   {255u, SOL_ARGB(0, 20, 20, 40)}};

    sol_fill_rect(surf, SOL_RECT(0, 53, surf->width, surf->height - 53), SOL_RGB(14, 16, 28));

    sol_fill_rect_gradient_linear(surf, SOL_RECT(24, 76, 350, 220), 24, 76, 374, 296, sunset, 4u,
                                  true);
    sol_draw_rect(surf, SOL_RECT(24, 76, 350, 220), SOL_COLOR_WHITE);

    sol_fill_rect_gradient_4(surf, SOL_RECT(400, 76, 350, 220), SOL_COLOR_RED, SOL_COLOR_GREEN,
                             SOL_COLOR_WHITE, SOL_COLOR_BLUE);
    sol_draw_rect(surf, SOL_RECT(400, 76, 350, 220), SOL_COLOR_WHITE);

    sol_fill_rect_gradient_radial(surf, SOL_RECT(24, 316, surf->width - 48, surf->height - 340), mx,
                                  my, radius * 3, glow, 3u, false);
    sol_draw_rect(surf, SOL_RECT(24, 316, surf->width - 48, surf->height - 340),
                  SOL_ARGB(140, 255, 255, 255));
}

static void render_scene_subviews(sol_surface_t *surf, uint64_t tick) {
    sol_surface_t panel;
    sol_clip_stack_t stack;
    int32_t anim_x = (int32_t)((tick / 6u) % 420u) - 40;

    sol_fill_rect(surf, SOL_RECT(0, 53, surf->width, surf->height - 53), SOL_RGB(20, 24, 32));

    if (sol_surface_subview(&panel, surf, SOL_RECT(60, 90, 340, 280)) == SOL_OK) {
        sol_clear(&panel, SOL_RGB(34, 42, 60));
        sol_clip_stack_init(&stack);

        sol_push_clip(&panel, &stack, SOL_RECT(20, 20, 300, 240));
        sol_fill_rect(&panel, SOL_RECT(0, 0, 340, 280), SOL_RGB(48, 60, 86));
        sol_fill_circle_aa(&panel, anim_x, 120, 65, SOL_ARGB(210, 255, 110, 90));
        sol_fill_rounded_rect_aa(&panel, SOL_RECT(140, 90, 180, 180), 20,
                                 SOL_ARGB(180, 70, 220, 160));
        sol_pop_clip(&panel, &stack);

        sol_draw_rect(&panel, SOL_RECT(0, 0, panel.width, panel.height), SOL_COLOR_CYAN);
    }

    if (sol_surface_subview(&panel, surf, SOL_RECT(430, 90, 310, 280)) == SOL_OK) {
        sol_clear(&panel, SOL_RGB(48, 30, 52));
        sol_fill_triangle_aa(&panel, anim_x, 40, 280, 240, 30, 220, SOL_RGB(255, 190, 60));
        sol_draw_rect(&panel, SOL_RECT(0, 0, panel.width, panel.height), SOL_COLOR_MAGENTA);
    }
}

static void render_scene_aa_glass(sol_surface_t *surf, int32_t mx, int32_t my, int32_t radius,
                                  uint64_t tick) {
    sol_rect_t glass = SOL_RECT(mx - 150, my - 100, 300, 200);
    int32_t spin = (int32_t)((tick / 8u) % 360u);

    sol_fill_rect_gradient_4(surf, SOL_RECT(0, 53, surf->width, surf->height - 53),
                             SOL_RGB(20, 30, 80), SOL_RGB(180, 45, 110), SOL_RGB(240, 160, 50),
                             SOL_RGB(30, 170, 160));

    sol_fill_circle_aa(surf, 200, 260, 95, SOL_RGB(255, 85, 110));
    sol_fill_triangle_aa(surf, 480, 380, 620, 140, 720, 380, SOL_RGB(90, 230, 170));
    sol_draw_line_thick_aa(surf, 60, 440, 740, 110, 12, SOL_CAP_ROUND,
                           SOL_ARGB(200, 255, 255, 255));
    sol_draw_circle_aa(surf, 200, 260, 115, 6, SOL_COLOR_WHITE);
    sol_fill_pie(surf, 620, 160, 48, spin, spin + 240, SOL_ARGB(220, 255, 230, 80));

    if (glass.y < 58) {
        glass.y = 58;
    }
    sol_draw_box_shadow(surf, glass, 18, 0, 12, 24, 2, SOL_ARGB(140, 0, 0, 0));
    sol_blur_rounded_rect(surf, glass, 18, (radius / 3) + 4);
    sol_fill_rounded_rect_aa(surf, glass, 18, SOL_ARGB(110, 25, 32, 52));
    sol_fill_rounded_rect_ex_aa(surf, SOL_RECT(glass.x, glass.y, glass.w, 36),
                                SOL_CORNERS(18, 18, 0, 0), SOL_ARGB(130, 255, 255, 255));
    sol_draw_rounded_rect_aa(surf, glass, 18, 2, SOL_ARGB(180, 255, 255, 255));
    sol_draw_line_dashed(surf, glass.x + 20, glass.y + 100, glass.x + glass.w - 20, glass.y + 100,
                         8, 5, SOL_ARGB(180, 255, 255, 255));
}

/* ============================================================================
 * Scene 7: Typography & Rich Text Showcase (TTF/OTF/TTC + Gradients + Hit-Test)
 * ============================================================================ */

typedef struct txt_showcase_state {
    sol_font_t ui_font;
    sol_font_t cjk_font;
    sol_font_t mono_font;
    bool has_cjk;
    bool has_mono;
    uint8_t bmp_fallback[64 * 8];

    size_t cursor_byte;
    size_t sel_anchor;
    size_t sel_active;
    bool dragging;
    int32_t box_w;
} txt_showcase_state_t;

static void txt_init_fallback_bmp(uint8_t table[64 * 8], sol_font_t *out_font) {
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

static bool txt_try_load_any(sol_font_t *font, const char *const *paths, size_t count,
                             int32_t px_height) {
    size_t i;
    for (i = 0u; i < count; ++i) {
        if (sol_font_load_ttf_file(font, paths[i], px_height, NULL) == SOL_OK) {
            printf("[Text] Loaded font '%s'\n", paths[i]);
            return true;
        }
    }
    return false;
}

static void txt_showcase_init(txt_showcase_state_t *ts) {
    static const char *const k_ui_paths[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    static const char *const k_cjk_paths[] = {
        "C:\\Windows\\Fonts\\msgothic.ttc",
        "C:\\Windows\\Fonts\\YuGothR.ttc",
        "C:\\Windows\\Fonts\\meiryo.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    };
    static const char *const k_mono_paths[] = {
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\lucon.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    };

    memset(ts, 0, sizeof(*ts));
    ts->box_w = 340;
    ts->cursor_byte = 6u;
    ts->sel_anchor = 0u;
    ts->sel_active = 0u;

    if (!txt_try_load_any(&ts->ui_font, k_ui_paths, sizeof(k_ui_paths) / sizeof(k_ui_paths[0]),
                          24)) {
        txt_init_fallback_bmp(ts->bmp_fallback, &ts->ui_font);
        printf("[Text] Using built-in 8x8 fallback bitmap font\n");
    }

    ts->has_cjk = txt_try_load_any(&ts->cjk_font, k_cjk_paths,
                                   sizeof(k_cjk_paths) / sizeof(k_cjk_paths[0]), 24);
    if (ts->has_cjk) {
        sol_font_set_fallback(&ts->ui_font, &ts->cjk_font);
    }

    ts->has_mono = txt_try_load_any(&ts->mono_font, k_mono_paths,
                                    sizeof(k_mono_paths) / sizeof(k_mono_paths[0]), 18);
    if (ts->has_mono && ts->has_cjk) {
        sol_font_set_fallback(&ts->mono_font, &ts->cjk_font);
    }
}

static void txt_showcase_destroy(txt_showcase_state_t *ts) {
    sol_font_destroy(&ts->ui_font);
    if (ts->has_cjk) {
        sol_font_destroy(&ts->cjk_font);
    }
    if (ts->has_mono) {
        sol_font_destroy(&ts->mono_font);
    }
}

static const char *const k_txt_editable =
    "Click or drag here! \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 "
    "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E UTF-8";

static sol_rect_t txt_edit_inner_rect(void) {
    return SOL_RECT(40, 412, 720, 62);
}

static void txt_handle_mouse(txt_showcase_state_t *ts, sol_event_type_t ev_type, int32_t mx,
                             int32_t my) {
    sol_rect_t box = txt_edit_inner_rect();
    sol_font_t *f = ts->has_mono ? &ts->mono_font : &ts->ui_font;
    sol_text_style_t st = sol_text_style_default(SOL_COLOR_WHITE);
    st.px_height = 20;

    if (ev_type == SOL_EVENT_MOUSE_DOWN && sol_rect_contains_point(box, mx, my)) {
        size_t idx = sol_text_hit_test(f, k_txt_editable, (size_t)-1, &st, box.w - 24,
                                       SOL_WRAP_NONE, mx - (box.x + 12), my - (box.y + 18));
        ts->cursor_byte = idx;
        ts->sel_anchor = idx;
        ts->sel_active = idx;
        ts->dragging = true;
    } else if (ev_type == SOL_EVENT_MOUSE_MOVE && ts->dragging) {
        size_t idx = sol_text_hit_test(f, k_txt_editable, (size_t)-1, &st, box.w - 24,
                                       SOL_WRAP_NONE, mx - (box.x + 12), my - (box.y + 18));
        ts->cursor_byte = idx;
        ts->sel_active = idx;
    } else if (ev_type == SOL_EVENT_MOUSE_UP) {
        ts->dragging = false;
    }
}

static void render_scene_typography(sol_surface_t *surf, txt_showcase_state_t *ts, int32_t radius,
                                    uint64_t tick) {
    sol_gradient_stop_t rainbow[5] = {{0u, SOL_RGB(255, 85, 115)},
                                      {64u, SOL_RGB(255, 200, 75)},
                                      {128u, SOL_RGB(80, 240, 170)},
                                      {192u, SOL_RGB(90, 175, 255)},
                                      {255u, SOL_RGB(255, 85, 115)}};
    sol_gradient_stop_t sunset[2] = {{0u, SOL_RGB(255, 120, 90)}, {255u, SOL_RGB(160, 110, 255)}};
    sol_text_style_t st;
    sol_rect_t wrap_card;
    sol_rect_t edit_box;
    int32_t wrap_w;

    sol_fill_rect_gradient_v(surf, SOL_RECT(0, 53, surf->width, surf->height - 53),
                             SOL_RGB(14, 16, 28), SOL_RGB(26, 20, 42));

    /* 1. Hero animated shimmering rainbow title with crisp outline + drop shadow */
    st = sol_text_style_default(SOL_COLOR_WHITE);
    st.px_height = 34;
    st.flags = SOL_TEXT_BOLD;
    st.gradient_stops = rainbow;
    st.gradient_stop_count = 5u;
    st.gradient_offset = (uint8_t)((tick / 12u) & 255u);
    st.shadow_color = SOL_ARGB(180, 0, 0, 0);
    st.shadow_x = 2;
    st.shadow_y = 3;
    st.outline_color = SOL_ARGB(200, 12, 14, 24);
    st.outline_px = 1;
    sol_text_draw_box(surf, &ts->ui_font, SOL_RECT(24, 68, surf->width - 48, 48),
                      "SolsticeSFG Typography Engine (C99)", (size_t)-1, &st, SOL_ALIGN_CENTER,
                      SOL_VALIGN_MIDDLE, SOL_WRAP_NONE);

    /* 2. Left card: Multi-language (ASCII + Cyrillic + Japanese) + Styles */
    sol_fill_rounded_rect_aa(surf, SOL_RECT(24, 128, 370, 260), 14, SOL_ARGB(210, 24, 28, 46));
    sol_draw_rounded_rect_aa(surf, SOL_RECT(24, 128, 370, 260), 14, 1, SOL_ARGB(90, 255, 255, 255));

    st = sol_text_style_default(SOL_RGB(170, 220, 255));
    st.px_height = 20;
    sol_text_draw(surf, &ts->ui_font, 40, 144,
                  "\xD0\x9A\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0 + "
                  "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E (UTF-8)",
                  (size_t)-1, &st);

    st = sol_text_style_default(SOL_RGB(255, 195, 100));
    st.px_height = 22;
    st.flags = SOL_TEXT_BOLD | SOL_TEXT_ITALIC;
    sol_text_draw(surf, &ts->ui_font, 40, 180, "Synthetic Bold & Italic Slant", (size_t)-1, &st);

    st = sol_text_style_default(SOL_RGB(110, 240, 180));
    st.px_height = 20;
    st.flags = SOL_TEXT_UNDERLINE;
    sol_text_draw(surf, &ts->ui_font, 40, 218, "Underlined crisp baseline text", (size_t)-1, &st);

    st = sol_text_style_default(SOL_RGB(255, 120, 130));
    st.px_height = 20;
    st.flags = SOL_TEXT_STRIKETHROUGH;
    sol_text_draw(surf, &ts->ui_font, 40, 254, "Strikethrough + Vertical Grad:", (size_t)-1, &st);

    st = sol_text_style_default(SOL_COLOR_WHITE);
    st.px_height = 28;
    st.gradient_stops = sunset;
    st.gradient_stop_count = 2u;
    st.gradient_vertical = true;
    st.shadow_color = SOL_ARGB(140, 0, 0, 0);
    st.shadow_x = 2;
    st.shadow_y = 2;
    sol_text_draw(surf, &ts->ui_font, 40, 292, "EquantOS / Windows DE", (size_t)-1, &st);

    if (ts->has_mono) {
        st = sol_text_style_default(SOL_RGB(190, 200, 220));
        st.px_height = 15;
        sol_text_draw(surf, &ts->mono_font, 40, 342, "Consolas 15px: uint32_t *fb = pixels;",
                      (size_t)-1, &st);
    }

    /* 3. Right card: Live resizable Word-Wrap & Ellipsis box (mouse wheel changes width!) */
    wrap_w = 180 + (radius * 12) / 10;
    if (wrap_w > 356) {
        wrap_w = 356;
    }
    wrap_card = SOL_RECT(414, 128, wrap_w, 260);
    sol_fill_rounded_rect_aa(surf, wrap_card, 14, SOL_ARGB(210, 24, 28, 46));
    sol_draw_rounded_rect_aa(surf, wrap_card, 14, 1, SOL_RGB(110, 150, 255));

    st = sol_text_style_default(SOL_RGB(230, 235, 250));
    st.px_height = 18;
    st.line_spacing = 4;
    st.flags = SOL_TEXT_ELLIPSIS;
    sol_text_draw_box(
        surf, &ts->ui_font,
        SOL_RECT(wrap_card.x + 14, wrap_card.y + 14, wrap_card.w - 28, wrap_card.h - 28),
        "Scroll mouse wheel to resize this word-wrapped box live! SolsticeSFG wraps UTF-8 words "
        "without heap allocations and cleanly clips overflow with ellipsis...",
        (size_t)-1, &st, SOL_ALIGN_LEFT, SOL_VALIGN_TOP, SOL_WRAP_WORD);

    /* 4. Bottom card: Interactive Hit-Test + Drag Selection + Blinking Caret */
    edit_box = txt_edit_inner_rect();
    sol_fill_rounded_rect_aa(surf, edit_box, 12, SOL_RGB(20, 24, 38));
    sol_draw_rounded_rect_aa(surf, edit_box, 12, 2, SOL_RGB(95, 210, 175));

    {
        sol_font_t *ef = ts->has_mono ? &ts->mono_font : &ts->ui_font;
        size_t s0 = (ts->sel_anchor < ts->sel_active) ? ts->sel_anchor : ts->sel_active;
        size_t s1 = (ts->sel_anchor > ts->sel_active) ? ts->sel_anchor : ts->sel_active;
        sol_rect_t caret;

        st = sol_text_style_default(SOL_COLOR_WHITE);
        st.px_height = 20;
        st.selection_bg = SOL_ARGB(190, 70, 130, 240);
        st.sel_start = s0;
        st.sel_end = s1;

        sol_text_draw_box(surf, ef, SOL_RECT(edit_box.x + 12, edit_box.y + 18, edit_box.w - 24, 28),
                          k_txt_editable, (size_t)-1, &st, SOL_ALIGN_LEFT, SOL_VALIGN_TOP,
                          SOL_WRAP_NONE);

        caret = sol_text_cursor_rect(ef, k_txt_editable, (size_t)-1, &st, edit_box.w - 24,
                                     SOL_WRAP_NONE, ts->cursor_byte);
        if (((tick / 450u) & 1u) == 0u) {
            sol_fill_rect(
                surf, SOL_RECT(edit_box.x + 12 + caret.x, edit_box.y + 18 + caret.y, 2, caret.h),
                SOL_RGB(100, 255, 180));
        }
    }
}

int main(int argc, char **argv) {
    sol_window_t *win = sol_window_create("SolsticeSFG Sandbox — Typography", 800, 520);
    const char *custom_png = (argc > 1) ? argv[1] : NULL;
    sol_event_t ev;
    bool running = true;
    int32_t active_tab = 6; /* Start on Scene 7 (Typography Showcase) */
    int32_t mouse_x = 400;
    int32_t mouse_y = 280;
    int32_t radius = 96;
    uint64_t start_ms = sol_time_ms();
    uint64_t fps_timer = start_ms;
    uint32_t frames = 0;
    static aim_state_t s_aim;
    static txt_showcase_state_t s_txt;

    if (win == NULL) {
        fprintf(stderr, "Failed to open SolsticeSFG window\n");
        return 1;
    }

    aim_init(&s_aim, custom_png, start_ms);
    txt_showcase_init(&s_txt);

    while (running) {
        bool clicked = false;

        while (sol_window_poll_event(win, &ev)) {
            switch (ev.type) {
            case SOL_EVENT_QUIT:
                running = false;
                break;
            case SOL_EVENT_MOUSE_MOVE:
                mouse_x = ev.x;
                mouse_y = ev.y;
                if (active_tab == 6) {
                    txt_handle_mouse(&s_txt, SOL_EVENT_MOUSE_MOVE, ev.x, ev.y);
                }
                break;
            case SOL_EVENT_MOUSE_DOWN:
                mouse_x = ev.x;
                mouse_y = ev.y;
                if (ev.button == SOL_MOUSE_LEFT) {
                    if (ev.y >= 10 && ev.y <= 42) {
                        int32_t i;
                        for (i = 0; i < 7; ++i) {
                            if (sol_rect_contains_point(SOL_RECT(12 + i * 110, 10, 100, 32), ev.x,
                                                        ev.y)) {
                                active_tab = i;
                            }
                        }
                    } else {
                        clicked = true;
                        if (active_tab == 6) {
                            txt_handle_mouse(&s_txt, SOL_EVENT_MOUSE_DOWN, ev.x, ev.y);
                        }
                    }
                }
                break;
            case SOL_EVENT_MOUSE_UP:
                if (active_tab == 6 && ev.button == SOL_MOUSE_LEFT) {
                    txt_handle_mouse(&s_txt, SOL_EVENT_MOUSE_UP, ev.x, ev.y);
                }
                break;
            case SOL_EVENT_MOUSE_WHEEL:
                radius += ev.wheel_delta * 8;
                if (radius < 16) {
                    radius = 16;
                }
                if (radius > 160) {
                    radius = 160;
                }
                break;
            case SOL_EVENT_KEY_DOWN:
                if (ev.keycode == 27u) { /* ESC */
                    running = false;
                } else if (ev.keycode >= '1' && ev.keycode <= '7') {
                    active_tab = (int32_t)(ev.keycode - '1');
                } else if (ev.keycode == 'R') {
                    s_aim.hits = 0u;
                    s_aim.misses = 0u;
                }
                break;
            default:
                break;
            }
        }

        {
            sol_surface_t *surf = sol_window_surface(win);
            uint64_t now = sol_time_ms();
            uint64_t tick = now - start_ms;

            if (surf != NULL) {
                sol_surface_set_clip(surf, SOL_RECT(0, 53, surf->width, surf->height - 53));

                if (active_tab == 0) {
                    render_scene_shapes(surf, mouse_x, mouse_y, radius, tick);
                } else if (active_tab == 1) {
                    render_scene_blending(surf, mouse_x, mouse_y, radius);
                } else if (active_tab == 2) {
                    render_scene_gradients(surf, mouse_x, mouse_y, radius);
                } else if (active_tab == 3) {
                    render_scene_subviews(surf, tick);
                } else if (active_tab == 4) {
                    render_scene_aa_glass(surf, mouse_x, mouse_y, radius, tick);
                } else if (active_tab == 5) {
                    aim_update_and_click(&s_aim, surf, mouse_x, mouse_y, clicked, now);
                    render_scene_aim_test(surf, &s_aim, mouse_x, mouse_y, now);
                } else {
                    render_scene_typography(surf, &s_txt, radius, tick);
                }

                sol_surface_reset_clip(surf);
                draw_topbar(surf, active_tab, mouse_x, mouse_y);
                sol_window_present(win);
            }

            frames++;
            if (now - fps_timer >= 500u) {
                char title[160];
                uint32_t fps = (uint32_t)((frames * 1000u) / (now - fps_timer));
                if (active_tab == 5) {
                    uint32_t total = s_aim.hits + s_aim.misses;
                    uint32_t acc = (total > 0u) ? ((s_aim.hits * 100u) / total) : 100u;
                    snprintf(title, sizeof(title),
                             "SolsticeSFG Aim Test | Hits: %u | Misses: %u | Acc: %u%% (R=reset) | "
                             "%u FPS",
                             (unsigned int)s_aim.hits, (unsigned int)s_aim.misses,
                             (unsigned int)acc, (unsigned int)fps);
                } else if (active_tab == 6) {
                    snprintf(title, sizeof(title),
                             "SolsticeSFG Typography | Cursor: %u | Wheel=wrap width | %u FPS",
                             (unsigned int)s_txt.cursor_byte, (unsigned int)fps);
                } else {
                    snprintf(title, sizeof(title),
                             "SolsticeSFG Sandbox | Scene %d (keys 1-7, ESC=quit) | %u FPS",
                             (int)(active_tab + 1), (unsigned int)fps);
                }
                sol_window_set_title(win, title);
                frames = 0;
                fps_timer = now;
            }
        }

        sol_sleep_ms(8u);
    }

    txt_showcase_destroy(&s_txt);
    sol_window_destroy(win);
    return 0;
}
