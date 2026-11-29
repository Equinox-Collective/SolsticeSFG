#include "sol_test.h"

static void test_utf8_and_utf16(void) {
    /* "A" + Cyrillic "Я" (U+042F) + Japanese "あ" (U+3042) + Emoji "😀" (U+1F600) */
    const char *text = "A\xD0\xAF\xE3\x81\x82\xF0\x9F\x98\x80";
    const char *p = text;
    uint32_t cp = 0u;
    uint16_t utf16[16];
    char back[32];
    size_t u16_len;
    size_t u8_len;

    TEST_ASSERT(sol_utf8_strlen(text, (size_t)-1) == 4u);
    TEST_ASSERT(sol_utf8_next(&p, NULL, &cp) && cp == 'A');
    TEST_ASSERT(sol_utf8_next(&p, NULL, &cp) && cp == 0x042Fu);
    TEST_ASSERT(sol_utf8_next(&p, NULL, &cp) && cp == 0x3042u && sol_cp_is_wide(cp));
    TEST_ASSERT(sol_utf8_next(&p, NULL, &cp) && cp == 0x1F600u && sol_cp_is_wide(cp));
    TEST_ASSERT(!sol_utf8_next(&p, NULL, &cp));

    /* UTF-8 -> UTF-16 -> UTF-8 surrogate pair roundtrip */
    u16_len = sol_utf8_to_utf16(text, (size_t)-1, utf16, 16u);
    TEST_ASSERT(u16_len == 5u); /* 'A' + 0x042F + 0x3042 + 2 surrogate units */
    u8_len = sol_utf16_to_utf8(utf16, u16_len, back, sizeof(back));
    TEST_ASSERT(u8_len == 10u);
    TEST_ASSERT(sol__memcmp(back, text, 10u) == 0);

    /* Reject overlong & UTF-16 surrogates safely with U+FFFD */
    {
        const char bad[] = {'\xC0', '\xAF', '\xED', '\xA0', '\x80', '\xFF', '\0'};
        const char *bp = bad;
        TEST_ASSERT(sol_utf8_next(&bp, bad + 6, &cp) && cp == SOL_UNICODE_REPLACEMENT);
        TEST_ASSERT(sol_utf8_next(&bp, bad + 6, &cp) && cp == SOL_UNICODE_REPLACEMENT);
    }
}

static void test_bitmap_psf_hex_bdf_and_fallback(void) {
    /* Sample 2-glyph 8x8 LSB-first bitmap font ('A', 'B') */
    static const uint8_t k_bmp8x8[16] = {
        0x18u, 0x24u, 0x42u, 0x7Eu, 0x42u, 0x42u, 0x42u, 0x00u, /* 'A' */
        0x3Eu, 0x42u, 0x42u, 0x3Eu, 0x42u, 0x42u, 0x3Eu, 0x00u  /* 'B' */
    };
    /* Minimal PSF2 font: 1 glyph (8x4) mapped to Cyrillic U+0416 ('Ж') */
    static const uint8_t k_psf2[] = {
        0x72, 0xB5, 0x4A, 0x86, /* magic */
        0x00, 0x00, 0x00, 0x00, /* version 0 */
        0x20, 0x00, 0x00, 0x00, /* headersize = 32 */
        0x01, 0x00, 0x00, 0x00, /* flags = HAS_UNICODE_TAB */
        0x01, 0x00, 0x00, 0x00, /* length = 1 glyph */
        0x04, 0x00, 0x00, 0x00, /* charsize = 4 */
        0x04, 0x00, 0x00, 0x00, /* height = 4 */
        0x08, 0x00, 0x00, 0x00, /* width = 8 */
        0xFF, 0x81, 0x81, 0xFF, /* glyph 0 bitmap */
        0xD0, 0x96, 0xFF        /* UTF-8 U+0416 + 0xFF terminator */
    };
    /* Minimal Unifont .hex line for Japanese U+3042 ('あ') 16x16 (64 hex chars) */
    static const uint8_t k_hex[] =
        "3042:010001007FFE0100020007E00A1012082208220822101C200000000000000000\n";
    /* Minimal BDF font with 1 glyph ('!') */
    static const uint8_t k_bdf[] =
        "STARTFONT 2.1\nFONTBOUNDINGBOX 8 8 0 0\nSTARTCHAR bang\n"
        "ENCODING 33\nDWIDTH 6 0\nBBX 2 5 1 1\nBITMAP\nC0\nC0\nC0\n00\nC0\nENDCHAR\nENDFONT\n";

    uint8_t arena_mem[8192];
    sol_arena_t arena;
    sol_font_t f_bmp;
    sol_font_t f_psf;
    sol_font_t f_hex;
    sol_font_t f_bdf;
    sol_glyph_bitmap_t g;
    const sol_font_t *owner = NULL;
    uint32_t buf[32 * 32];
    sol_surface_t surf;

    TEST_ASSERT(sol_arena_init(&arena, arena_mem, sizeof(arena_mem)) == SOL_OK);
    TEST_ASSERT(sol_font_init_bitmap(&f_bmp, k_bmp8x8, 8, 8, 'A', 2u, true) == SOL_OK);
    TEST_ASSERT(sol_font_load_psf_mem(&f_psf, k_psf2, sizeof(k_psf2), &arena) == SOL_OK);
    TEST_ASSERT(sol_font_load_hex_mem(&f_hex, k_hex, sizeof(k_hex) - 1u, &arena) == SOL_OK);
    TEST_ASSERT(sol_font_load_bdf_mem(&f_bdf, k_bdf, sizeof(k_bdf) - 1u, &arena) == SOL_OK);

    /* Chain fallback: BMP -> PSF2 -> HEX -> BDF */
    sol_font_set_fallback(&f_bmp, &f_psf);
    sol_font_set_fallback(&f_psf, &f_hex);
    sol_font_set_fallback(&f_hex, &f_bdf);

    TEST_ASSERT(sol_font_lookup_glyph(&f_bmp, 'A', &g, &owner) && owner == &f_bmp);
    TEST_ASSERT(sol_font_lookup_glyph(&f_bmp, 0x0416u, &g, &owner) && owner == &f_psf);
    TEST_ASSERT(sol_font_lookup_glyph(&f_bmp, 0x3042u, &g, &owner) && owner == &f_hex &&
                g.width == 16);
    TEST_ASSERT(sol_font_lookup_glyph(&f_bmp, '!', &g, &owner) && owner == &f_bdf &&
                g.advance == 6);

    TEST_ASSERT(sol_surface_init(&surf, buf, 32, 32, 32) == SOL_OK);
    sol_clear(&surf, SOL_COLOR_BLACK);
    TEST_ASSERT(sol_font_lookup_glyph(&f_bmp, 'A', &g, NULL));
    sol_draw_glyph_bitmap(&surf, 2, 2, &g, 2, SOL_COLOR_GREEN);
    /* Row 0 of 'A' (0x18 = bits 3,4) scaled 2x -> pixel (2 + 3*2, 2) = (8, 2) is GREEN */
    TEST_ASSERT(sol_get_pixel(&surf, 8, 2) == SOL_COLOR_GREEN);
}

int main(void) {
    test_utf8_and_utf16();
    test_bitmap_psf_hex_bdf_and_fallback();

    TEST_REPORT("test_utf8_font");
    return 0;
}
