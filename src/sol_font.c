#if !defined(SOL_FREESTANDING) && !defined(SOL_NO_STDIO)
    #if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
        #define _CRT_SECURE_NO_WARNINGS
    #endif
    #include <stdio.h>
#endif

#ifdef _WIN32
    #include <wchar.h>
#endif

#include "sol_internal.h"

SOL_PRIVATE uint16_t sol__font_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

SOL_PRIVATE uint32_t sol__font_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

SOL_PRIVATE int sol__font_hex_val(uint8_t c) {
    if (c >= '0' && c <= '9') {
        return (int)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (int)(c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (int)(c - 'A');
    }
    return -1;
}

SOL_PRIVATE void sol__sort_unicode_map(sol_font_map_entry_t *map, size_t count) {
    size_t gap;
    if (count < 2u) {
        return;
    }
    for (gap = count / 2u; gap > 0u; gap /= 2u) {
        size_t i;
        for (i = gap; i < count; ++i) {
            sol_font_map_entry_t tmp = map[i];
            size_t j = i;
            while (j >= gap && map[j - gap].codepoint > tmp.codepoint) {
                map[j] = map[j - gap];
                j -= gap;
            }
            map[j] = tmp;
        }
    }
}

SOL_PRIVATE bool sol__bsearch_unicode_map(const sol_font_map_entry_t *map, size_t count,
                                          uint32_t cp, uint32_t *out_idx) {
    size_t lo = 0u;
    size_t hi = count;

    if (map == NULL || count == 0u) {
        return false;
    }
    while (lo < hi) {
        size_t mid = lo + ((hi - lo) >> 1);
        uint32_t mid_cp = map[mid].codepoint;
        if (mid_cp == cp) {
            *out_idx = map[mid].glyph_index;
            return true;
        }
        if (mid_cp < cp) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return false;
}

void sol_font_destroy(sol_font_t *font) {
    if (font == NULL) {
        return;
    }
    if (font->kind == SOL_FONT_TTF && font->ttf_state != NULL) {
        sol__ttf_destroy(font);
    }
    if (font->owns_memory) {
        if (font->owned_glyph_data != NULL) {
            SOL_FREE(font->owned_glyph_data);
        }
        if (font->unicode_map != NULL) {
            SOL_FREE(font->unicode_map);
        }
        if (font->glyph_advances != NULL) {
            SOL_FREE(font->glyph_advances);
        }
        if (font->glyph_widths != NULL) {
            SOL_FREE(font->glyph_widths);
        }
        if (font->glyph_heights != NULL) {
            SOL_FREE(font->glyph_heights);
        }
        if (font->glyph_xoff != NULL) {
            SOL_FREE(font->glyph_xoff);
        }
        if (font->glyph_yoff != NULL) {
            SOL_FREE(font->glyph_yoff);
        }
        if (font->glyph_offsets != NULL) {
            SOL_FREE(font->glyph_offsets);
        }
    }
    SOL_MEMSET(font, 0, sizeof(*font));
}

void sol_font_set_fallback(sol_font_t *font, sol_font_t *fallback) {
    if (font == NULL || font == fallback) {
        return;
    }
    font->fallback = fallback;
}

sol_status_t sol_font_init_bitmap(sol_font_t *font, const uint8_t *glyph_table, int32_t width,
                                  int32_t height, uint32_t first_cp, uint32_t glyph_count,
                                  bool lsb_first) {
    int32_t bpr;

    if (font == NULL || glyph_table == NULL || width <= 0 || height <= 0 || width > 128 ||
        height > 128 || glyph_count == 0u) {
        return SOL_ERR_INVALID_ARG;
    }

    SOL_MEMSET(font, 0, sizeof(*font));
    bpr = (width + 7) / 8;

    font->kind = SOL_FONT_BITMAP;
    font->cell_w = width;
    font->cell_h = height;
    font->pixel_height = height;
    font->ascent = height;
    font->descent = 0;
    font->line_gap = 2;
    font->bytes_per_row = bpr;
    font->glyph_bytes = bpr * height;
    font->first_cp = first_cp;
    font->glyph_count = glyph_count;
    font->lsb_first = lsb_first;
    font->glyph_data = glyph_table;
    font->owns_memory = false;
    return SOL_OK;
}

/* ============================================================================
 * PC Screen Font (.psf1 & .psf2) Parser with Full Unicode Tables
 * ============================================================================ */

sol_status_t sol_font_load_psf_mem(sol_font_t *font, const uint8_t *data, size_t size,
                                   sol_arena_t *arena) {
    size_t entry_mark;
    bool is_psf2 = false;
    int32_t w = 8;
    int32_t h = 0;
    int32_t bpr = 1;
    uint32_t glyph_count = 0u;
    uint32_t charsize = 0u;
    size_t bmp_offset = 0u;
    size_t bmp_bytes = 0u;
    bool has_unicode = false;
    size_t uni_offset = 0u;

    if (font == NULL || data == NULL || size < 4u) {
        return SOL_ERR_INVALID_ARG;
    }
    SOL_MEMSET(font, 0, sizeof(*font));
    entry_mark = (arena != NULL) ? sol_arena_mark(arena) : 0u;

    if (data[0] == 0x36u && data[1] == 0x04u) {
        uint8_t mode = data[2];
        charsize = (uint32_t)data[3];
        if (charsize == 0u || charsize > 256u) {
            return SOL_ERR_INVALID_ARG;
        }
        h = (int32_t)charsize;
        glyph_count = ((mode & 0x01u) != 0u) ? 512u : 256u;
        has_unicode = ((mode & 0x06u) != 0u);
        bmp_offset = 4u;
    } else if (size >= 32u && data[0] == 0x72u && data[1] == 0xB5u && data[2] == 0x4Au &&
               data[3] == 0x86u) {
        uint32_t version = sol__font_le32(data + 4);
        uint32_t hdr_size = sol__font_le32(data + 8);
        uint32_t flags = sol__font_le32(data + 12);
        glyph_count = sol__font_le32(data + 16);
        charsize = sol__font_le32(data + 20);
        h = (int32_t)sol__font_le32(data + 24);
        w = (int32_t)sol__font_le32(data + 28);

        if (version != 0u || hdr_size < 32u || hdr_size > size || glyph_count == 0u ||
            glyph_count > 65536u || w <= 0 || h <= 0 || w > 128 || h > 128) {
            return SOL_ERR_INVALID_ARG;
        }
        bpr = (w + 7) / 8;
        if (charsize < (uint32_t)(bpr * h) || charsize > 4096u) {
            return SOL_ERR_INVALID_ARG;
        }
        has_unicode = ((flags & 1u) != 0u);
        bmp_offset = (size_t)hdr_size;
        is_psf2 = true;
    } else {
        return SOL_ERR_INVALID_ARG;
    }

    if (sol__mul_overflow_sz((size_t)glyph_count, (size_t)charsize, &bmp_bytes) ||
        bmp_bytes > size - bmp_offset) {
        return SOL_ERR_INVALID_ARG;
    }
    uni_offset = bmp_offset + bmp_bytes;

    font->owned_glyph_data = (uint8_t *)sol__tmp_alloc(bmp_bytes, arena);
    if (font->owned_glyph_data == NULL) {
        return SOL_ERR_OUT_OF_BOUNDS;
    }
    SOL_MEMCPY(font->owned_glyph_data, data + bmp_offset, bmp_bytes);
    font->glyph_data = font->owned_glyph_data;
    font->owns_memory = (arena == NULL);

    if (has_unicode && uni_offset < size) {
        size_t map_count = 0u;
        size_t pass;

        for (pass = 0u; pass < 2u; ++pass) {
            size_t p = uni_offset;
            uint32_t g = 0u;
            size_t idx = 0u;

            if (pass == 1u && map_count > 0u) {
                size_t bytes = map_count * sizeof(sol_font_map_entry_t);
                font->unicode_map = (sol_font_map_entry_t *)sol__tmp_alloc(bytes, arena);
                if (font->unicode_map == NULL) {
                    goto fail;
                }
                font->unicode_map_count = map_count;
            }

            if (!is_psf2) {
                bool in_seq = false;
                while (p + 2u <= size && g < glyph_count) {
                    uint16_t u = sol__font_le16(data + p);
                    p += 2u;
                    if (u == 0xFFFFu) {
                        g++;
                        in_seq = false;
                    } else if (u == 0xFFFEu) {
                        in_seq = true;
                    } else if (!in_seq) {
                        if (pass == 0u) {
                            map_count++;
                        } else if (idx < map_count) {
                            font->unicode_map[idx].codepoint = (uint32_t)u;
                            font->unicode_map[idx].glyph_index = g;
                            idx++;
                        }
                    }
                }
            } else {
                bool in_seq = false;
                while (p < size && g < glyph_count) {
                    uint8_t b = data[p];
                    if (b == 0xFFu) {
                        p++;
                        g++;
                        in_seq = false;
                    } else if (b == 0xFEu) {
                        p++;
                        in_seq = true;
                    } else {
                        const char *cur = (const char *)(data + p);
                        const char *end = (const char *)(data + size);
                        uint32_t cp = 0u;
                        sol_utf8_next(&cur, end, &cp);
                        p = (size_t)((const uint8_t *)cur - data);
                        if (!in_seq && cp != SOL_UNICODE_REPLACEMENT) {
                            if (pass == 0u) {
                                map_count++;
                            } else if (idx < map_count) {
                                font->unicode_map[idx].codepoint = cp;
                                font->unicode_map[idx].glyph_index = g;
                                idx++;
                            }
                        }
                    }
                }
            }
        }

        sol__sort_unicode_map(font->unicode_map, font->unicode_map_count);
    }

    font->kind = SOL_FONT_PSF;
    font->cell_w = w;
    font->cell_h = h;
    font->pixel_height = h;
    font->ascent = h;
    font->descent = 0;
    font->line_gap = 2;
    font->bytes_per_row = bpr;
    font->glyph_bytes = (int32_t)charsize;
    font->first_cp = 0u;
    font->glyph_count = glyph_count;
    font->lsb_first = false;
    return SOL_OK;

fail:
    if (arena != NULL) {
        sol_arena_rewind(arena, entry_mark);
        SOL_MEMSET(font, 0, sizeof(*font));
    } else {
        sol_font_destroy(font);
    }
    return SOL_ERR_OUT_OF_BOUNDS;
}

/* ============================================================================
 * GNU Unifont .hex Parser (8x16 & 16x16 full Unicode bitmap lines)
 * ============================================================================ */

sol_status_t sol_font_load_hex_mem(sol_font_t *font, const uint8_t *data, size_t size,
                                   sol_arena_t *arena) {
    size_t entry_mark;
    size_t count = 0u;
    size_t total_data_bytes = 0u;
    size_t pass;

    if (font == NULL || data == NULL || size == 0u) {
        return SOL_ERR_INVALID_ARG;
    }
    SOL_MEMSET(font, 0, sizeof(*font));
    entry_mark = (arena != NULL) ? sol_arena_mark(arena) : 0u;

    for (pass = 0u; pass < 2u; ++pass) {
        size_t pos = 0u;
        size_t g_idx = 0u;
        size_t data_pos = 0u;

        if (pass == 1u) {
            if (count == 0u || total_data_bytes == 0u) {
                return SOL_ERR_INVALID_ARG;
            }
            font->owned_glyph_data = (uint8_t *)sol__tmp_alloc(total_data_bytes, arena);
            font->unicode_map =
                (sol_font_map_entry_t *)sol__tmp_alloc(count * sizeof(sol_font_map_entry_t), arena);
            font->glyph_widths = (int16_t *)sol__tmp_alloc(count * sizeof(int16_t), arena);
            font->glyph_offsets = (uint32_t *)sol__tmp_alloc(count * sizeof(uint32_t), arena);
            if (font->owned_glyph_data == NULL || font->unicode_map == NULL ||
                font->glyph_widths == NULL || font->glyph_offsets == NULL) {
                goto fail;
            }
            font->glyph_data = font->owned_glyph_data;
            font->unicode_map_count = count;
            font->glyph_count = (uint32_t)count;
            font->owns_memory = (arena == NULL);
        }

        while (pos < size) {
            uint32_t cp = 0u;
            int cp_digits = 0;
            size_t hex_start;
            size_t hex_len = 0u;

            while (pos < size && (data[pos] == '\r' || data[pos] == '\n' || data[pos] == ' ')) {
                pos++;
            }
            if (pos >= size) {
                break;
            }
            if (data[pos] == '#') {
                while (pos < size && data[pos] != '\n') {
                    pos++;
                }
                continue;
            }

            while (pos < size && data[pos] != ':' && data[pos] != '\n' && data[pos] != '\r') {
                int hv = sol__font_hex_val(data[pos]);
                if (hv < 0 || cp_digits >= 6) {
                    cp_digits = -1;
                    break;
                }
                cp = (cp << 4) | (uint32_t)hv;
                cp_digits++;
                pos++;
            }
            if (cp_digits <= 0 || pos >= size || data[pos] != ':') {
                while (pos < size && data[pos] != '\n') {
                    pos++;
                }
                continue;
            }
            pos++; /* Skip ':' */
            hex_start = pos;
            while (pos < size && sol__font_hex_val(data[pos]) >= 0) {
                pos++;
                hex_len++;
            }
            while (pos < size && data[pos] != '\n') {
                pos++;
            }

            if (hex_len != 32u && hex_len != 64u) {
                continue;
            }

            if (pass == 0u) {
                count++;
                total_data_bytes += hex_len / 2u;
            } else if (g_idx < count) {
                size_t byte_len = hex_len / 2u;
                size_t k;
                font->unicode_map[g_idx].codepoint = cp;
                font->unicode_map[g_idx].glyph_index = (uint32_t)g_idx;
                font->glyph_widths[g_idx] = (hex_len == 64u) ? 16 : 8;
                font->glyph_offsets[g_idx] = (uint32_t)data_pos;
                for (k = 0u; k < byte_len; ++k) {
                    int hi = sol__font_hex_val(data[hex_start + k * 2u]);
                    int lo = sol__font_hex_val(data[hex_start + k * 2u + 1u]);
                    font->owned_glyph_data[data_pos++] = (uint8_t)((hi << 4) | lo);
                }
                g_idx++;
            }
        }
    }

    sol__sort_unicode_map(font->unicode_map, font->unicode_map_count);
    font->kind = SOL_FONT_HEX;
    font->cell_w = 8;
    font->cell_h = 16;
    font->pixel_height = 16;
    font->ascent = 14;
    font->descent = 2;
    font->line_gap = 2;
    font->lsb_first = false;
    return SOL_OK;

fail:
    if (arena != NULL) {
        sol_arena_rewind(arena, entry_mark);
        SOL_MEMSET(font, 0, sizeof(*font));
    } else {
        sol_font_destroy(font);
    }
    return SOL_ERR_OUT_OF_BOUNDS;
}

/* ============================================================================
 * BDF Bitmap Font Parser
 * ============================================================================ */

SOL_PRIVATE bool sol__bdf_next_line(const uint8_t *data, size_t size, size_t *pos,
                                    const char **out_line, size_t *out_len) {
    size_t start;
    if (*pos >= size) {
        return false;
    }
    start = *pos;
    while (*pos < size && data[*pos] != '\n') {
        (*pos)++;
    }
    *out_line = (const char *)(data + start);
    *out_len = *pos - start;
    if (*out_len > 0u && (*out_line)[*out_len - 1u] == '\r') {
        (*out_len)--;
    }
    if (*pos < size && data[*pos] == '\n') {
        (*pos)++;
    }
    return true;
}

SOL_PRIVATE bool sol__bdf_starts_with(const char *line, size_t len, const char *kw) {
    size_t klen = 0u;
    while (kw[klen] != '\0') {
        klen++;
    }
    if (len < klen) {
        return false;
    }
    return SOL_MEMCMP(line, kw, klen) == 0 &&
           (len == klen || line[klen] == ' ' || line[klen] == '\t');
}

SOL_PRIVATE bool sol__bdf_parse_int(const char *s, size_t len, size_t *pos, int32_t *out) {
    int64_t val = 0;
    int32_t sign = 1;
    bool any = false;

    while (*pos < len && (s[*pos] == ' ' || s[*pos] == '\t')) {
        (*pos)++;
    }
    if (*pos < len && s[*pos] == '-') {
        sign = -1;
        (*pos)++;
    } else if (*pos < len && s[*pos] == '+') {
        (*pos)++;
    }
    while (*pos < len && s[*pos] >= '0' && s[*pos] <= '9') {
        val = val * 10 + (int64_t)(s[*pos] - '0');
        if (val > 1000000) {
            return false;
        }
        (*pos)++;
        any = true;
    }
    if (!any) {
        return false;
    }
    *out = (int32_t)(val * sign);
    return true;
}

sol_status_t sol_font_load_bdf_mem(sol_font_t *font, const uint8_t *data, size_t size,
                                   sol_arena_t *arena) {
    size_t entry_mark;
    size_t glyph_count = 0u;
    size_t data_bytes = 0u;
    int32_t fbb_w = 8;
    int32_t fbb_h = 16;
    int32_t fbb_xoff = 0;
    int32_t fbb_yoff = 0;
    int32_t ascent = 14;
    int32_t descent = 2;
    size_t pass;

    if (font == NULL || data == NULL || size < 10u) {
        return SOL_ERR_INVALID_ARG;
    }
    SOL_MEMSET(font, 0, sizeof(*font));
    entry_mark = (arena != NULL) ? sol_arena_mark(arena) : 0u;

    for (pass = 0u; pass < 2u; ++pass) {
        size_t pos = 0u;
        const char *line = NULL;
        size_t len = 0u;
        bool has_startfont = false;
        bool in_char = false;
        bool in_bitmap = false;
        int32_t cur_cp = -1;
        int32_t cur_adv = fbb_w;
        int32_t cur_w = fbb_w;
        int32_t cur_h = fbb_h;
        int32_t cur_xoff = fbb_xoff;
        int32_t cur_yoff = fbb_yoff;
        int32_t bmp_row = 0;
        size_t g_idx = 0u;
        size_t d_pos = 0u;

        if (pass == 1u) {
            if (glyph_count == 0u || data_bytes == 0u) {
                return SOL_ERR_INVALID_ARG;
            }
            font->owned_glyph_data = (uint8_t *)sol__tmp_alloc(data_bytes, arena);
            font->unicode_map = (sol_font_map_entry_t *)sol__tmp_alloc(
                glyph_count * sizeof(sol_font_map_entry_t), arena);
            font->glyph_advances = (int16_t *)sol__tmp_alloc(glyph_count * sizeof(int16_t), arena);
            font->glyph_widths = (int16_t *)sol__tmp_alloc(glyph_count * sizeof(int16_t), arena);
            font->glyph_heights = (int16_t *)sol__tmp_alloc(glyph_count * sizeof(int16_t), arena);
            font->glyph_xoff = (int16_t *)sol__tmp_alloc(glyph_count * sizeof(int16_t), arena);
            font->glyph_yoff = (int16_t *)sol__tmp_alloc(glyph_count * sizeof(int16_t), arena);
            font->glyph_offsets = (uint32_t *)sol__tmp_alloc(glyph_count * sizeof(uint32_t), arena);
            if (font->owned_glyph_data == NULL || font->unicode_map == NULL ||
                font->glyph_advances == NULL || font->glyph_widths == NULL ||
                font->glyph_heights == NULL || font->glyph_xoff == NULL ||
                font->glyph_yoff == NULL || font->glyph_offsets == NULL) {
                goto fail;
            }
            font->glyph_data = font->owned_glyph_data;
            font->unicode_map_count = glyph_count;
            font->glyph_count = (uint32_t)glyph_count;
            font->owns_memory = (arena == NULL);
        }

        while (sol__bdf_next_line(data, size, &pos, &line, &len)) {
            if (!has_startfont) {
                if (sol__bdf_starts_with(line, len, "STARTFONT")) {
                    has_startfont = true;
                } else {
                    continue;
                }
            }

            if (!in_char) {
                if (sol__bdf_starts_with(line, len, "FONTBOUNDINGBOX")) {
                    size_t p = 15u;
                    sol__bdf_parse_int(line, len, &p, &fbb_w);
                    sol__bdf_parse_int(line, len, &p, &fbb_h);
                    sol__bdf_parse_int(line, len, &p, &fbb_xoff);
                    sol__bdf_parse_int(line, len, &p, &fbb_yoff);
                } else if (sol__bdf_starts_with(line, len, "FONT_ASCENT")) {
                    size_t p = 11u;
                    sol__bdf_parse_int(line, len, &p, &ascent);
                } else if (sol__bdf_starts_with(line, len, "FONT_DESCENT")) {
                    size_t p = 12u;
                    sol__bdf_parse_int(line, len, &p, &descent);
                } else if (sol__bdf_starts_with(line, len, "STARTCHAR")) {
                    in_char = true;
                    in_bitmap = false;
                    cur_cp = -1;
                    cur_adv = fbb_w;
                    cur_w = fbb_w;
                    cur_h = fbb_h;
                    cur_xoff = fbb_xoff;
                    cur_yoff = fbb_yoff;
                    bmp_row = 0;
                }
            } else if (!in_bitmap) {
                if (sol__bdf_starts_with(line, len, "ENCODING")) {
                    size_t p = 8u;
                    sol__bdf_parse_int(line, len, &p, &cur_cp);
                } else if (sol__bdf_starts_with(line, len, "DWIDTH")) {
                    size_t p = 6u;
                    sol__bdf_parse_int(line, len, &p, &cur_adv);
                } else if (sol__bdf_starts_with(line, len, "BBX")) {
                    size_t p = 3u;
                    sol__bdf_parse_int(line, len, &p, &cur_w);
                    sol__bdf_parse_int(line, len, &p, &cur_h);
                    sol__bdf_parse_int(line, len, &p, &cur_xoff);
                    sol__bdf_parse_int(line, len, &p, &cur_yoff);
                } else if (sol__bdf_starts_with(line, len, "BITMAP")) {
                    in_bitmap = true;
                    bmp_row = 0;
                    if (pass == 1u && cur_cp >= 0 && cur_w > 0 && cur_h > 0 && cur_w <= 128 &&
                        cur_h <= 128 && g_idx < glyph_count) {
                        font->unicode_map[g_idx].codepoint = (uint32_t)cur_cp;
                        font->unicode_map[g_idx].glyph_index = (uint32_t)g_idx;
                        font->glyph_advances[g_idx] = (int16_t)cur_adv;
                        font->glyph_widths[g_idx] = (int16_t)cur_w;
                        font->glyph_heights[g_idx] = (int16_t)cur_h;
                        font->glyph_xoff[g_idx] = (int16_t)cur_xoff;
                        font->glyph_yoff[g_idx] = (int16_t)cur_yoff;
                        font->glyph_offsets[g_idx] = (uint32_t)d_pos;
                    }
                } else if (sol__bdf_starts_with(line, len, "ENDCHAR")) {
                    in_char = false;
                }
            } else {
                if (sol__bdf_starts_with(line, len, "ENDCHAR")) {
                    if (cur_cp >= 0 && cur_w > 0 && cur_h > 0 && cur_w <= 128 && cur_h <= 128) {
                        size_t bpr = (size_t)((cur_w + 7) / 8);
                        if (pass == 0u) {
                            glyph_count++;
                            data_bytes += bpr * (size_t)cur_h;
                        } else if (g_idx < glyph_count) {
                            while (bmp_row < cur_h) {
                                size_t k;
                                for (k = 0u; k < bpr; ++k) {
                                    font->owned_glyph_data[d_pos++] = 0u;
                                }
                                bmp_row++;
                            }
                            g_idx++;
                        }
                    }
                    in_char = false;
                    in_bitmap = false;
                } else if (pass == 1u && cur_cp >= 0 && cur_w > 0 && cur_h > 0 && cur_w <= 128 &&
                           cur_h <= 128 && bmp_row < cur_h && g_idx < glyph_count) {
                    size_t bpr = (size_t)((cur_w + 7) / 8);
                    size_t k;
                    for (k = 0u; k < bpr; ++k) {
                        uint8_t byte_val = 0u;
                        if (k * 2u + 1u < len) {
                            int hi = sol__font_hex_val((uint8_t)line[k * 2u]);
                            int lo = sol__font_hex_val((uint8_t)line[k * 2u + 1u]);
                            if (hi >= 0 && lo >= 0) {
                                byte_val = (uint8_t)((hi << 4) | lo);
                            }
                        }
                        font->owned_glyph_data[d_pos++] = byte_val;
                    }
                    bmp_row++;
                }
            }
        }
    }

    sol__sort_unicode_map(font->unicode_map, font->unicode_map_count);
    font->kind = SOL_FONT_BDF;
    font->cell_w = (fbb_w > 0) ? fbb_w : 8;
    font->cell_h = (fbb_h > 0) ? fbb_h : 16;
    font->pixel_height = font->cell_h;
    font->ascent = ascent;
    font->descent = descent;
    font->line_gap = 2;
    font->lsb_first = false;
    return SOL_OK;

fail:
    if (arena != NULL) {
        sol_arena_rewind(arena, entry_mark);
        SOL_MEMSET(font, 0, sizeof(*font));
    } else {
        sol_font_destroy(font);
    }
    return SOL_ERR_OUT_OF_BOUNDS;
}

/* ============================================================================
 * Glyph Lookup & Scaled 1bpp / 8-bit Bitmap Drawing
 * ============================================================================ */

SOL_PRIVATE bool sol__lookup_in_single(const sol_font_t *font, uint32_t cp,
                                       sol_glyph_bitmap_t *out) {
    uint32_t g_idx = 0u;

    if (font == NULL || font->kind == SOL_FONT_NONE) {
        return false;
    }

    if (font->kind == SOL_FONT_BITMAP) {
        if (cp < font->first_cp || cp - font->first_cp >= font->glyph_count) {
            return false;
        }
        g_idx = cp - font->first_cp;
        out->width = font->cell_w;
        out->height = font->cell_h;
        out->bearing_x = 0;
        out->bearing_y = font->ascent;
        out->advance = font->cell_w;
        out->pitch = font->bytes_per_row;
        out->pixels = font->glyph_data + (size_t)g_idx * (size_t)font->glyph_bytes;
        out->is_1bpp = true;
        out->lsb_first = font->lsb_first;
        return true;
    }

    if (font->kind == SOL_FONT_PSF) {
        if (font->unicode_map != NULL && font->unicode_map_count > 0u) {
            if (!sol__bsearch_unicode_map(font->unicode_map, font->unicode_map_count, cp, &g_idx)) {
                return false;
            }
        } else if (cp < font->glyph_count) {
            g_idx = cp;
        } else {
            return false;
        }
        if (g_idx >= font->glyph_count) {
            return false;
        }
        out->width = font->cell_w;
        out->height = font->cell_h;
        out->bearing_x = 0;
        out->bearing_y = font->ascent;
        out->advance = font->cell_w;
        out->pitch = font->bytes_per_row;
        out->pixels = font->glyph_data + (size_t)g_idx * (size_t)font->glyph_bytes;
        out->is_1bpp = true;
        out->lsb_first = false;
        return true;
    }

    if (font->kind == SOL_FONT_HEX) {
        if (!sol__bsearch_unicode_map(font->unicode_map, font->unicode_map_count, cp, &g_idx) ||
            g_idx >= font->glyph_count) {
            return false;
        }
        out->width = font->glyph_widths[g_idx];
        out->height = 16;
        out->bearing_x = 0;
        out->bearing_y = font->ascent;
        out->advance = out->width;
        out->pitch = (out->width + 7) / 8;
        out->pixels = font->glyph_data + font->glyph_offsets[g_idx];
        out->is_1bpp = true;
        out->lsb_first = false;
        return true;
    }

    if (font->kind == SOL_FONT_BDF) {
        if (!sol__bsearch_unicode_map(font->unicode_map, font->unicode_map_count, cp, &g_idx) ||
            g_idx >= font->glyph_count) {
            return false;
        }
        out->width = font->glyph_widths[g_idx];
        out->height = font->glyph_heights[g_idx];
        out->bearing_x = font->glyph_xoff[g_idx];
        out->bearing_y = out->height + font->glyph_yoff[g_idx];
        out->advance = font->glyph_advances[g_idx];
        out->pitch = (out->width + 7) / 8;
        out->pixels = font->glyph_data + font->glyph_offsets[g_idx];
        out->is_1bpp = true;
        out->lsb_first = false;
        return true;
    }

    if (font->kind == SOL_FONT_TTF && font->ttf_state != NULL) {
        return sol__ttf_lookup_glyph(font->ttf_state, cp, font->pixel_height, out);
    }

    return false;
}

bool sol_font_lookup_glyph(const sol_font_t *font, uint32_t codepoint,
                           sol_glyph_bitmap_t *out_glyph, const sol_font_t **out_font) {
    const sol_font_t *cur = font;
    int depth = 0;

    if (font == NULL || out_glyph == NULL) {
        return false;
    }

    while (cur != NULL && depth < 8) {
        if (sol__lookup_in_single(cur, codepoint, out_glyph)) {
            if (out_font != NULL) {
                *out_font = cur;
            }
            return true;
        }
        cur = cur->fallback;
        depth++;
    }
    return false;
}

bool sol_font_lookup_glyph_sized(sol_font_t *font, uint32_t codepoint, int32_t px_height,
                                 sol_glyph_bitmap_t *out_glyph, const sol_font_t **out_font) {
    sol_font_t *cur = font;
    int depth = 0;

    if (font == NULL || out_glyph == NULL) {
        return false;
    }

    while (cur != NULL && depth < 8) {
        if (cur->kind == SOL_FONT_TTF && cur->ttf_state != NULL) {
            if (sol__ttf_lookup_glyph(cur->ttf_state, codepoint, px_height, out_glyph)) {
                if (out_font != NULL) {
                    *out_font = cur;
                }
                return true;
            }
        } else if (sol__lookup_in_single(cur, codepoint, out_glyph)) {
            if (out_font != NULL) {
                *out_font = cur;
            }
            return true;
        }
        cur = cur->fallback;
        depth++;
    }
    return false;
}

void sol_draw_glyph_bitmap(sol_surface_t *surf, int32_t x, int32_t y,
                           const sol_glyph_bitmap_t *glyph, int32_t scale, sol_color_t color) {
    int32_t s = (scale < 1) ? 1 : scale;
    int32_t row;

    if (surf == NULL || surf->pixels == NULL || glyph == NULL || glyph->pixels == NULL ||
        SOL_COLOR_A(color) == 0u) {
        return;
    }

    if (!glyph->is_1bpp) {
        if (s == 1) {
            sol_blit_alpha_mask(surf, x, y, glyph->pixels, glyph->width, glyph->height,
                                glyph->pitch, SOL_RECT(0, 0, glyph->width, glyph->height), color);
        } else {
            for (row = 0; row < glyph->height; ++row) {
                const uint8_t *m_row = glyph->pixels + (size_t)row * (size_t)glyph->pitch;
                int32_t col;
                for (col = 0; col < glyph->width; ++col) {
                    uint8_t cov = m_row[col];
                    if (cov > 0u) {
                        uint32_t a = sol__div255((uint32_t)SOL_COLOR_A(color) * (uint32_t)cov);
                        sol_fill_rect(surf, SOL_RECT(x + col * s, y + row * s, s, s),
                                      (color & 0x00FFFFFFu) | (a << 24));
                    }
                }
            }
        }
        return;
    }

    for (row = 0; row < glyph->height; ++row) {
        const uint8_t *src_row = glyph->pixels + (size_t)row * (size_t)glyph->pitch;
        int32_t col;

        for (col = 0; col < glyph->width; ++col) {
            uint8_t byte_val = src_row[col >> 3];
            uint8_t bit = glyph->lsb_first ? ((byte_val >> (col & 7)) & 1u)
                                           : ((byte_val >> (7 - (col & 7))) & 1u);
            if (bit != 0u) {
                if (s == 1) {
                    sol_blend_pixel(surf, x + col, y + row, color);
                } else {
                    sol_fill_rect(surf, SOL_RECT(x + col * s, y + row * s, s, s), color);
                }
            }
        }
    }
}

#if !defined(SOL_FREESTANDING) && !defined(SOL_NO_STDIO)
    #if defined(_MSC_VER) && !defined(__clang__)
        #pragma warning(push)
        #pragma warning(disable : 4996)
    #endif

SOL_PRIVATE FILE *sol__font_fopen(const char *path, const char *mode) {
    #ifdef _WIN32
    uint16_t u16[1024];
    wchar_t wpath[1024];
    wchar_t wmode[16];
    size_t plen = sol_utf8_to_utf16(path, (size_t)-1, u16, 1024u);
    size_t i;
    if (plen >= 1024u) {
        return NULL;
    }
    for (i = 0u; i <= plen; ++i) {
        wpath[i] = (wchar_t)u16[i];
    }
    for (i = 0u; i < 15u && mode[i] != '\0'; ++i) {
        wmode[i] = (wchar_t)(unsigned char)mode[i];
    }
    wmode[i] = L'\0';
    return _wfopen(wpath, wmode);
    #else
    return fopen(path, mode);
    #endif
}

SOL_PRIVATE sol_status_t sol__read_entire_file(const char *path, uint8_t **out_buf,
                                               size_t *out_size) {
    FILE *fp;
    long fsize;
    uint8_t *buf;

    if (path == NULL) {
        return SOL_ERR_INVALID_ARG;
    }
    fp = sol__font_fopen(path, "rb");
    if (fp == NULL) {
        return SOL_ERR_INVALID_ARG;
    }
    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        return SOL_ERR_INVALID_ARG;
    }
    fsize = ftell(fp);
    if (fsize <= 0 || fseek(fp, 0L, SEEK_SET) != 0) {
        fclose(fp);
        return SOL_ERR_INVALID_ARG;
    }
    buf = (uint8_t *)SOL_MALLOC((size_t)fsize);
    if (buf == NULL) {
        fclose(fp);
        return SOL_ERR_OUT_OF_BOUNDS;
    }
    if (fread(buf, 1u, (size_t)fsize, fp) != (size_t)fsize) {
        SOL_FREE(buf);
        fclose(fp);
        return SOL_ERR_INVALID_ARG;
    }
    fclose(fp);
    *out_buf = buf;
    *out_size = (size_t)fsize;
    return SOL_OK;
}

sol_status_t sol_font_load_psf_file(sol_font_t *font, const char *path, sol_arena_t *arena) {
    uint8_t *buf = NULL;
    size_t sz = 0u;
    sol_status_t st = sol__read_entire_file(path, &buf, &sz);
    if (st != SOL_OK) {
        return st;
    }
    st = sol_font_load_psf_mem(font, buf, sz, arena);
    SOL_FREE(buf);
    return st;
}

sol_status_t sol_font_load_hex_file(sol_font_t *font, const char *path, sol_arena_t *arena) {
    uint8_t *buf = NULL;
    size_t sz = 0u;
    sol_status_t st = sol__read_entire_file(path, &buf, &sz);
    if (st != SOL_OK) {
        return st;
    }
    st = sol_font_load_hex_mem(font, buf, sz, arena);
    SOL_FREE(buf);
    return st;
}

sol_status_t sol_font_load_bdf_file(sol_font_t *font, const char *path, sol_arena_t *arena) {
    uint8_t *buf = NULL;
    size_t sz = 0u;
    sol_status_t st = sol__read_entire_file(path, &buf, &sz);
    if (st != SOL_OK) {
        return st;
    }
    st = sol_font_load_bdf_mem(font, buf, sz, arena);
    SOL_FREE(buf);
    return st;
}

sol_status_t sol_font_load_ttf_file(sol_font_t *font, const char *path, int32_t default_px_height,
                                    sol_arena_t *arena) {
    uint8_t *buf = NULL;
    size_t sz = 0u;
    sol_status_t st = sol__read_entire_file(path, &buf, &sz);
    if (st != SOL_OK) {
        return st;
    }
    st = sol_font_load_ttf_mem(font, buf, sz, default_px_height, arena);
    SOL_FREE(buf);
    return st;
}

    #if defined(_MSC_VER) && !defined(__clang__)
        #pragma warning(pop)
    #endif
#endif
