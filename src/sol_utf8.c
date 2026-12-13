#include "sol_internal.h"

bool sol_utf8_next(const char **cursor, const char *end, uint32_t *out_cp) {
    const uint8_t *p;
    uint8_t b0;

    if (cursor == NULL || *cursor == NULL || out_cp == NULL) {
        return false;
    }
    if (end != NULL && *cursor >= end) {
        *out_cp = 0u;
        return false;
    }

    p = (const uint8_t *)(*cursor);
    b0 = p[0];
    if (end == NULL && b0 == 0u) {
        *out_cp = 0u;
        return false;
    }

    /* 1-byte ASCII */
    if (b0 < 0x80u) {
        *cursor = (const char *)(p + 1);
        *out_cp = (uint32_t)b0;
        return true;
    }

    /* 2-byte sequence: C2..DF 80..BF */
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if ((end == NULL || p + 1 < (const uint8_t *)end) && (p[1] & 0xC0u) == 0x80u) {
            *out_cp = (((uint32_t)(b0 & 0x1Fu)) << 6) | (uint32_t)(p[1] & 0x3Fu);
            *cursor = (const char *)(p + 2);
            return true;
        }
        *cursor = (const char *)(p + 1);
        *out_cp = SOL_UNICODE_REPLACEMENT;
        return true;
    }

    /* 3-byte sequence: E0..EF (reject overlong and UTF-16 surrogates D800..DFFF) */
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if ((end == NULL ? (p[1] != 0u && p[2] != 0u) : (p + 2 < (const uint8_t *)end)) &&
            (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
            if ((b0 == 0xE0u && p[1] < 0xA0u) || (b0 == 0xEDu && p[1] >= 0xA0u)) {
                *cursor = (const char *)(p + 1);
                *out_cp = SOL_UNICODE_REPLACEMENT;
                return true;
            }
            *out_cp = (((uint32_t)(b0 & 0x0Fu)) << 12) | (((uint32_t)(p[1] & 0x3Fu)) << 6) |
                      (uint32_t)(p[2] & 0x3Fu);
            *cursor = (const char *)(p + 3);
            return true;
        }
        *cursor = (const char *)(p + 1);
        *out_cp = SOL_UNICODE_REPLACEMENT;
        return true;
    }

    /* 4-byte sequence: F0..F4 (reject overlong and > U+10FFFF) */
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if ((end == NULL ? (p[1] != 0u && p[2] != 0u && p[3] != 0u)
                         : (p + 3 < (const uint8_t *)end)) &&
            (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) {
            if ((b0 == 0xF0u && p[1] < 0x90u) || (b0 == 0xF4u && p[1] > 0x8Fu)) {
                *cursor = (const char *)(p + 1);
                *out_cp = SOL_UNICODE_REPLACEMENT;
                return true;
            }
            *out_cp = (((uint32_t)(b0 & 0x07u)) << 18) | (((uint32_t)(p[1] & 0x3Fu)) << 12) |
                      (((uint32_t)(p[2] & 0x3Fu)) << 6) | (uint32_t)(p[3] & 0x3Fu);
            *cursor = (const char *)(p + 4);
            return true;
        }
        *cursor = (const char *)(p + 1);
        *out_cp = SOL_UNICODE_REPLACEMENT;
        return true;
    }

    /* Invalid leading/continuation byte */
    *cursor = (const char *)(p + 1);
    *out_cp = SOL_UNICODE_REPLACEMENT;
    return true;
}

size_t sol_utf8_encode(uint32_t cp, char out_buf[4]) {
    if (out_buf == NULL) {
        return 0u;
    }
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        cp = SOL_UNICODE_REPLACEMENT;
    }

    if (cp < 0x80u) {
        out_buf[0] = (char)cp;
        return 1u;
    }
    if (cp < 0x800u) {
        out_buf[0] = (char)(0xC0u | (cp >> 6));
        out_buf[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2u;
    }
    if (cp < 0x10000u) {
        out_buf[0] = (char)(0xE0u | (cp >> 12));
        out_buf[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out_buf[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3u;
    }

    out_buf[0] = (char)(0xF0u | (cp >> 18));
    out_buf[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out_buf[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out_buf[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4u;
}

size_t sol_utf8_strlen(const char *str, size_t byte_len) {
    const char *p = str;
    const char *end = (byte_len == (size_t)-1) ? NULL : (str + byte_len);
    uint32_t cp = 0u;
    size_t count = 0u;

    if (str == NULL) {
        return 0u;
    }
    while (sol_utf8_next(&p, end, &cp)) {
        count++;
    }
    return count;
}

size_t sol_utf16_to_utf8(const uint16_t *src, size_t src_len, char *dst, size_t dst_cap) {
    size_t i = 0u;
    size_t total_bytes = 0u;

    if (src == NULL) {
        return 0u;
    }

    while (i < src_len) {
        uint32_t w1 = src[i++];
        uint32_t cp;
        char tmp[4];
        size_t n;

        if (w1 == 0u && src_len == (size_t)-1) {
            break;
        }
        if (w1 >= 0xD800u && w1 <= 0xDBFFu) {
            if (i < src_len && src[i] >= 0xDC00u && src[i] <= 0xDFFFu) {
                uint32_t w2 = src[i++];
                cp = 0x10000u + (((w1 - 0xD800u) << 10) | (w2 - 0xDC00u));
            } else {
                cp = SOL_UNICODE_REPLACEMENT;
            }
        } else if (w1 >= 0xDC00u && w1 <= 0xDFFFu) {
            cp = SOL_UNICODE_REPLACEMENT;
        } else {
            cp = w1;
        }

        n = sol_utf8_encode(cp, tmp);
        if (dst != NULL && total_bytes + n < dst_cap) {
            SOL_MEMCPY(dst + total_bytes, tmp, n);
        }
        total_bytes += n;
    }

    if (dst != NULL && dst_cap > 0u) {
        size_t term = (total_bytes < dst_cap) ? total_bytes : (dst_cap - 1u);
        dst[term] = '\0';
    }
    return total_bytes;
}

size_t sol_utf8_to_utf16(const char *src, size_t src_bytes, uint16_t *dst, size_t dst_cap) {
    const char *p = src;
    const char *end = (src_bytes == (size_t)-1) ? NULL : (src + src_bytes);
    uint32_t cp = 0u;
    size_t total_units = 0u;

    if (src == NULL) {
        return 0u;
    }

    while (sol_utf8_next(&p, end, &cp)) {
        if (cp <= 0xFFFFu) {
            if (dst != NULL && total_units + 1u < dst_cap) {
                dst[total_units] = (uint16_t)cp;
            }
            total_units += 1u;
        } else {
            uint32_t adj = cp - 0x10000u;
            uint16_t hi = (uint16_t)(0xD800u + (adj >> 10));
            uint16_t lo = (uint16_t)(0xDC00u + (adj & 0x3FFu));
            if (dst != NULL && total_units + 2u < dst_cap) {
                dst[total_units] = hi;
                dst[total_units + 1u] = lo;
            }
            total_units += 2u;
        }
    }

    if (dst != NULL && dst_cap > 0u) {
        size_t term = (total_units < dst_cap) ? total_units : (dst_cap - 1u);
        dst[term] = 0u;
    }
    return total_units;
}

bool sol_cp_is_ascii(uint32_t cp) {
    return cp < 0x80u;
}

bool sol_cp_is_space(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\v' || cp == '\f' ||
           cp == 0x00A0u || cp == 0x2002u || cp == 0x2003u || cp == 0x2009u || cp == 0x3000u;
}

bool sol_cp_is_breakable(uint32_t cp) {
    if (sol_cp_is_space(cp) || cp == '-' || cp == '/') {
        return true;
    }
    return sol_cp_is_wide(cp);
}

bool sol_cp_is_zero_width(uint32_t cp) {
    return cp == 0x200Bu || cp == 0x200Cu || cp == 0x200Du || cp == 0xFEFFu ||
           (cp >= 0x0300u && cp <= 0x036Fu);
}

bool sol_cp_is_wide(uint32_t cp) {
    if (cp >= 0x1100u &&
        (cp <= 0x115Fu || cp == 0x2329u || cp == 0x232Au || (cp >= 0x2E80u && cp <= 0x303Eu) ||
         (cp >= 0x3040u && cp <= 0xA4CFu) || (cp >= 0xAC00u && cp <= 0xD7A3u) ||
         (cp >= 0xF900u && cp <= 0xFAFFu) || (cp >= 0xFE10u && cp <= 0xFE19u) ||
         (cp >= 0xFE30u && cp <= 0xFE6Fu) || (cp >= 0xFF00u && cp <= 0xFF60u) ||
         (cp >= 0xFFE0u && cp <= 0xFFE6u) || (cp >= 0x1F300u && cp <= 0x1FAFFu) ||
         (cp >= 0x20000u && cp <= 0x3FFFDu))) {
        return true;
    }
    return false;
}
