#include "sol_test.h"

static void test_simd_parity_all_widths(void) {
    uint32_t dst_sc[72];
    uint32_t dst_simd[72];
    uint32_t src[72];
    sol_surface_t s_sc;
    sol_surface_t s_simd;
    sol_surface_t s_src;
    size_t i;
    int32_t w;

    for (i = 0u; i < 72u; ++i) {
        uint8_t a = (i % 5u == 0u) ? 0u : ((i % 7u == 0u) ? 255u : (uint8_t)(40u + i * 3u));
        src[i] = SOL_ARGB(a, (uint8_t)(i * 17u), (uint8_t)(255u - i * 3u), (uint8_t)(i * 29u));
    }

    TEST_ASSERT(sol_surface_init(&s_sc, dst_sc, 72, 1, 72) == SOL_OK);
    TEST_ASSERT(sol_surface_init(&s_simd, dst_simd, 72, 1, 72) == SOL_OK);
    TEST_ASSERT(sol_surface_init(&s_src, src, 72, 1, 72) == SOL_OK);

    /* Test unaligned and aligned widths: 1..67 */
    for (w = 1; w <= 67; ++w) {
        sol_color_t fill_c = SOL_RGB((uint8_t)(w * 7), 120u, 220u);
        sol_color_t blend_c = SOL_ARGB((uint8_t)(30 + w * 2), 240u, 90u, 150u);

        /* 1. Solid span fill */
        sol_simd_set_enabled(false);
        sol_clear(&s_sc, SOL_COLOR_BLACK);
        sol_fill_rect(&s_sc, SOL_RECT(1, 0, w, 1), fill_c);

        sol_simd_set_enabled(true);
        sol_clear(&s_simd, SOL_COLOR_BLACK);
        sol_fill_rect(&s_simd, SOL_RECT(1, 0, w, 1), fill_c);
        TEST_ASSERT(sol__memcmp(dst_sc, dst_simd, sizeof(dst_sc)) == 0);

        /* 2. Constant alpha blend span */
        sol_simd_set_enabled(false);
        sol_fill_rect(&s_sc, SOL_RECT(2, 0, w, 1), blend_c);
        sol_simd_set_enabled(true);
        sol_fill_rect(&s_simd, SOL_RECT(2, 0, w, 1), blend_c);
        TEST_ASSERT(sol__memcmp(dst_sc, dst_simd, sizeof(dst_sc)) == 0);

        /* 3. Per-pixel SRC_OVER blit */
        sol_simd_set_enabled(false);
        sol_blit_rect(&s_sc, 0, 0, &s_src, SOL_RECT(0, 0, w, 1), SOL_BLEND_SRC_OVER);
        sol_simd_set_enabled(true);
        sol_blit_rect(&s_simd, 0, 0, &s_src, SOL_RECT(0, 0, w, 1), SOL_BLEND_SRC_OVER);
        TEST_ASSERT(sol__memcmp(dst_sc, dst_simd, sizeof(dst_sc)) == 0);
    }

    /* 4. 32-bit pixel format swizzles (XRGB, RGBA, BGRA) */
    {
        uint32_t fmt_sc[67];
        uint32_t fmt_simd[67];
        sol_pixel_format_t fmts[3] = {SOL_FMT_XRGB8888, SOL_FMT_RGBA8888, SOL_FMT_BGRA8888};
        size_t f;
        for (f = 0u; f < 3u; ++f) {
            sol_simd_set_enabled(false);
            TEST_ASSERT(sol_convert_row(fmt_sc, fmts[f], src, 67) == SOL_OK);
            sol_simd_set_enabled(true);
            TEST_ASSERT(sol_convert_row(fmt_simd, fmts[f], src, 67) == SOL_OK);
            TEST_ASSERT(sol__memcmp(fmt_sc, fmt_simd, sizeof(fmt_sc)) == 0);
        }
    }

    sol_simd_set_enabled(true);
    TEST_ASSERT(sol_simd_backend_name() != NULL);
}

int main(void) {
    test_simd_parity_all_widths();

    TEST_REPORT("test_simd");
    return 0;
}
