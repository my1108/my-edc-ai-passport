// main/travel_text.c - see travel_text.h.
#include "travel_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// Decodes one UTF-8 sequence. Returns its length, or 0 when it is malformed.
static size_t utf8_decode(const unsigned char *p, uint32_t *cp) {
    if (p[0] < 0x80) {
        *cp = p[0];
        return 1;
    }
    size_t n;
    uint32_t v;
    if ((p[0] & 0xE0) == 0xC0) {
        n = 2;
        v = p[0] & 0x1F;
    } else if ((p[0] & 0xF0) == 0xE0) {
        n = 3;
        v = p[0] & 0x0F;
    } else if ((p[0] & 0xF8) == 0xF0) {
        n = 4;
        v = p[0] & 0x07;
    } else {
        return 0;
    }
    for (size_t i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) return 0;   // also stops at the terminator
        v = (v << 6) | (p[i] & 0x3F);
    }
    *cp = v;
    return n;
}

// ASCII stand-in for a character the font lacks, or NULL for "unknown".
static const char *ascii_for(uint32_t cp, char buf[2]) {
    // Base letters for U+00C0..U+00FF ('?' = no sensible single letter).
    static const char LATIN1[] = "AAAAAA?CEEEEIIIIDNOOOOO?OUUUUY?s"
                                 "aaaaaa?ceeeeiiiidnooooo?ouuuuy?y";
    if (cp >= 0xC0 && cp <= 0xFF && LATIN1[cp - 0xC0] != '?') {
        buf[0] = LATIN1[cp - 0xC0];
        buf[1] = '\0';
        return buf;
    }
    switch (cp) {
    case 0x00A0: case 0x3000: return " ";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212: return "-";
    case 0x2018: case 0x2019: return "'";
    case 0x201C: case 0x201D: return "\"";
    case 0x2026: return "...";
    case 0x00D7: return "x";
    default: return NULL;
    }
}

static bool is_arrow(uint32_t cp) {
    return cp == 0x2192 || cp == 0x21D2 || cp == 0x2794 || cp == 0x279C || cp == 0x27A1 || cp == 0xFFEB;
}

void travel_text_for_font(const char *in, char *out, size_t size, travel_has_glyph_t has, void *ctx) {
    if (!out || size == 0) return;
    size_t len = 0;
    bool last_unknown = false;
    const unsigned char *p = (const unsigned char *)(in ? in : "");
    while (*p) {
        uint32_t cp = 0;
        size_t n = utf8_decode(p, &cp);
        const char *piece = NULL;
        size_t piece_len = 0;
        char buf[2];
        bool unknown = false;
        if (n == 0) {
            n = 1;
            unknown = true;
        } else if (cp == '\n' || (cp >= 0x20 && cp < 0x7F)) {
            piece = (const char *)p;
            piece_len = 1;
        } else if (cp < 0x20 || cp == 0x7F) {
            piece = " ";
            piece_len = 1;
        } else if (is_arrow(cp)) {
            piece = has && has(TRAVEL_ARROW_CP, ctx) ? "\xEF\x81\x94" : "->";
            piece_len = strlen(piece);
        } else if (has && has(cp, ctx)) {
            piece = (const char *)p;
            piece_len = n;
        } else if ((piece = ascii_for(cp, buf)) != NULL) {
            piece_len = strlen(piece);
        } else {
            unknown = true;
        }
        if (unknown) {
            piece = "?";
            piece_len = last_unknown ? 0 : 1;   // "????" for a kanji name is just noise
        }
        last_unknown = unknown;
        if (len + piece_len >= size) break;
        memcpy(out + len, piece, piece_len);
        len += piece_len;
        p += n;
    }
    out[len] = '\0';
}

void travel_fmt(char *out, size_t size, const char *fmt, ...) {
    if (!out || size == 0) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(out, size, fmt, args);
    va_end(args);
    out[size - 1] = '\0';
}
