/*
 * SolsticeSFG - UTF-8 & Bitmap/Console Font Parsers Fuzz Target
 * SPDX-License-Identifier: Zlib OR MIT
 */

#include <stddef.h>
#include <stdint.h>

#include "solsticesfg.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static uint8_t arena_buf[128u * 1024u];
    sol_arena_t arena;
    sol_font_t font;

    if (data == NULL || size == 0u) {
        return 0;
    }

    {
        const char *p = (const char *)data;
        const char *end = (const char *)(data + size);
        uint32_t cp = 0u;
        while (sol_utf8_next(&p, end, &cp)) {
        }
    }

    if (sol_arena_init(&arena, arena_buf, sizeof(arena_buf)) == SOL_OK) {
        sol_font_load_psf_mem(&font, data, size, &arena);
    }
    if (sol_arena_init(&arena, arena_buf, sizeof(arena_buf)) == SOL_OK) {
        sol_font_load_hex_mem(&font, data, size, &arena);
    }
    if (sol_arena_init(&arena, arena_buf, sizeof(arena_buf)) == SOL_OK) {
        sol_font_load_bdf_mem(&font, data, size, &arena);
    }
    return 0;
}

#ifdef SOL_FUZZ_STANDALONE
int main(void) {
    uint8_t buf[256];
    uint32_t state = 0xDEADBEEFu;
    size_t iter;
    size_t i;

    LLVMFuzzerTestOneInput(NULL, 0u);
    LLVMFuzzerTestOneInput(buf, 0u);

    for (iter = 0u; iter < 512u; ++iter) {
        size_t len = (iter % sizeof(buf)) + 1u;
        for (i = 0u; i < len; ++i) {
            state = state * 1664525u + 1013904223u;
            buf[i] = (uint8_t)(state >> 24);
        }
        LLVMFuzzerTestOneInput(buf, len);
    }
    return 0;
}
#endif
