#include "sol_test.h"

/* Minimal 8x8 bitmap font covering space(32)..'Z'(90) for core glyphs (' ', '.', 'A', 'B', 'C') */
static void build_test_bmp_font(uint8_t table[64 * 8], sol_font_t *out_font) {
    size_t i;
    TEST_MEMZERO(table, 64u * 8u);

    /* '.' (46 - 32 = 14) */
    table[14u * 8u + 6u] = 0x18u;
    table[14u * 8u + 7u] = 0x18u;

    /* 'A'..'Z' solid recognizable glyph blocks */
    for (i = 'A'; i <= 'Z'; ++i) {
        size_t idx = i - 32u;
        table[idx * 8u + 1u] = 0x3Cu;
        table[idx * 8u + 2u] = 0x66u;
        table[idx * 8u + 3u] = 0x7Eu;
        table[idx * 8u + 4u] = 0x66u;
        table[idx * 8u + 5u] = 0x66u;
        table[idx * 8u + 6u] = 0x66u;
    }

    TEST_ASSERT(sol_font_init_bitmap(out_font, table, 8, 8, 32u, 64u, true) == SOL_OK);
}

static void test_measure_wrap_and_ellipsis(void) {
    uint8_t bmp_table[64 * 8];
    sol_font_t font;
    sol_text_style_t st;
    sol_text_metrics_t m;

    build_test_bmp_font(bmp_table, &font);
    st = sol_text_style_default(SOL_COLOR_WHITE);

    /* "AB CD" -> 5 chars * 8px = 40px */
    sol_text_measure(&font, "AB CD", (size_t)-1, &st, 0, SOL_WRAP_NONE, &m);
    TEST_ASSERT(m.width == 40 && m.line_count == 1);

    /* Word wrap at max_width=24px -> "AB" (16px) / "CD" (16px) = 2 lines */
    sol_text_measure(&font, "AB CD", (size_t)-1, &st, 24, SOL_WRAP_WORD, &m);
    TEST_ASSERT(m.line_count == 2 && m.width == 16);

    /* Scaled 2x (px_height=16 on 8x8 font): "AB" = 32px */
    st.px_height = 16;
    sol_text_measure(&font, "AB", (size_t)-1, &st, 0, SOL_WRAP_NONE, &m);
    TEST_ASSERT(m.width == 32 && m.height >= 16);
}

static void test_gradient_styles_shadow_and_selection(void) {
    uint8_t bmp_table[64 * 8];
    sol_font_t font;
    uint32_t buf[96 * 48];
    sol_surface_t surf;
    sol_text_style_t st;
    sol_gradient_stop_t stops[2];
    sol_color_t left_c = 0u;
    sol_color_t right_c = 0u;
    int32_t x;
    int32_t y;

    build_test_bmp_font(bmp_table, &font);
    TEST_ASSERT(sol_surface_init(&surf, buf, 96, 48, 96) == SOL_OK);

    stops[0].pos = 0u;
    stops[0].color = SOL_COLOR_RED;
    stops[1].pos = 255u;
    stops[1].color = SOL_COLOR_BLUE;

    st = sol_text_style_default(SOL_COLOR_WHITE);
    st.px_height = 16;
    st.flags = SOL_TEXT_BOLD | SOL_TEXT_ITALIC | SOL_TEXT_UNDERLINE;
    st.gradient_stops = stops;
    st.gradient_stop_count = 2u;
    st.shadow_color = SOL_ARGB(160, 0, 0, 0);
    st.shadow_x = 2;
    st.shadow_y = 2;
    st.outline_color = SOL_COLOR_GREEN;
    st.outline_px = 1;
    st.selection_bg = SOL_RGB(40, 60, 120);
    st.sel_start = 0u;
    st.sel_end = 2u;

    sol_clear(&surf, SOL_COLOR_BLACK);
    sol_text_draw_box(&surf, &font, SOL_RECT(4, 4, 88, 40), "AAAA", (size_t)-1, &st, SOL_ALIGN_LEFT,
                      SOL_VALIGN_TOP, SOL_WRAP_NONE);

    /* Selection background must appear behind first 2 chars */
    TEST_ASSERT(sol_get_pixel(&surf, 4, 4) == SOL_RGB(40, 60, 120));
    /* Right edge of box has no selection */
    TEST_ASSERT(sol_get_pixel(&surf, 80, 4) == SOL_COLOR_BLACK);

    /* Gradient shifts from Red-dominant on the left to Blue-dominant on the right */
    for (y = 6; y < 20; ++y) {
        for (x = 4; x < 30; ++x) {
            sol_color_t c = sol_get_pixel(&surf, x, y);
            if (SOL_COLOR_R(c) > 180u && SOL_COLOR_B(c) < 80u) {
                left_c = c;
            }
        }
        for (x = 50; x < 72; ++x) {
            sol_color_t c = sol_get_pixel(&surf, x, y);
            if (SOL_COLOR_B(c) > 180u && SOL_COLOR_R(c) < 80u) {
                right_c = c;
            }
        }
    }
    TEST_ASSERT(left_c != 0u && right_c != 0u);

    /* Ellipsis truncation check */
    sol_clear(&surf, SOL_COLOR_BLACK);
    st = sol_text_style_default(SOL_COLOR_WHITE);
    st.flags = SOL_TEXT_ELLIPSIS;
    sol_text_draw_box(&surf, &font, SOL_RECT(0, 0, 32, 16), "ABCDEFGH", (size_t)-1, &st,
                      SOL_ALIGN_LEFT, SOL_VALIGN_TOP, SOL_WRAP_NONE);
    /* Pixels beyond max box width 32 must stay untouched */
    TEST_ASSERT(sol_get_pixel(&surf, 36, 4) == SOL_COLOR_BLACK);
}

static void test_utf8_hit_test_and_cursor_rect(void) {
    /* Mix ASCII + Cyrillic U+0416 (PSF2) + Japanese U+3042 (HEX) */
    static const uint8_t k_psf2[] = {
        0x72, 0xB5, 0x4A, 0x86, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00,
        0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81,
        0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF, 0xD0, 0x96, 0xFF};
    static const uint8_t k_hex[] =
        "3042:010001007FFE0100020007E00A1012082208220822101C200000000000000000\n";
    uint8_t bmp_table[64 * 8];
    uint8_t arena_mem[8192];
    sol_arena_t arena;
    sol_font_t f_bmp;
    sol_font_t f_psf;
    sol_font_t f_hex;
    sol_text_style_t st;
    /* "A" (1 byte, adv 8) + "Ж" (2 bytes, adv 8) + "あ" (3 bytes, adv 16) */
    const char *mixed = "A\xD0\x96\xE3\x81\x82";
    size_t idx0;
    size_t idx1;
    size_t idx2;
    size_t idx_end;
    sol_rect_t rc;

    build_test_bmp_font(bmp_table, &f_bmp);
    TEST_ASSERT(sol_arena_init(&arena, arena_mem, sizeof(arena_mem)) == SOL_OK);
    TEST_ASSERT(sol_font_load_psf_mem(&f_psf, k_psf2, sizeof(k_psf2), &arena) == SOL_OK);
    TEST_ASSERT(sol_font_load_hex_mem(&f_hex, k_hex, sizeof(k_hex) - 1u, &arena) == SOL_OK);

    sol_font_set_fallback(&f_bmp, &f_psf);
    sol_font_set_fallback(&f_psf, &f_hex);

    st = sol_text_style_default(SOL_COLOR_WHITE);

    idx0 = sol_text_hit_test(&f_bmp, mixed, (size_t)-1, &st, 0, SOL_WRAP_NONE, 1, 2);
    idx1 = sol_text_hit_test(&f_bmp, mixed, (size_t)-1, &st, 0, SOL_WRAP_NONE, 9, 2);
    idx2 = sol_text_hit_test(&f_bmp, mixed, (size_t)-1, &st, 0, SOL_WRAP_NONE, 18, 2);
    idx_end = sol_text_hit_test(&f_bmp, mixed, (size_t)-1, &st, 0, SOL_WRAP_NONE, 100, 2);

    TEST_ASSERT(idx0 == 0u);
    TEST_ASSERT(idx1 == 1u); /* Start of 2-byte 'Ж' */
    TEST_ASSERT(idx2 == 3u); /* Start of 3-byte 'あ' */
    TEST_ASSERT(idx_end == 6u);

    rc = sol_text_cursor_rect(&f_bmp, mixed, (size_t)-1, &st, 0, SOL_WRAP_NONE, 3u);
    TEST_ASSERT(rc.x == 16 && rc.y == 0);
}

int main(void) {
    test_measure_wrap_and_ellipsis();
    test_gradient_styles_shadow_and_selection();
    test_utf8_hit_test_and_cursor_rect();

    TEST_REPORT("test_text");
    return 0;
}
