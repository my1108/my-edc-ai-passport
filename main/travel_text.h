// main/travel_text.h - makes itinerary text drawable with the screen fonts.
//
// Trip text is free UTF-8 from a phone, but the built-in fonts only hold
// ASCII, a few symbols, and a CJK subset. Missing glyphs would show as boxes,
// so every string is passed through here first. Pure C; the UI supplies the
// "does this font have the glyph" callback (host tests pass NULL = ASCII only).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef bool (*travel_has_glyph_t)(uint32_t codepoint, void *ctx);

// LVGL's LV_SYMBOL_RIGHT (U+F054), used for "->" in routes such as
// "Toya -> Hakodate" when the font has it.
#define TRAVEL_ARROW_CP 0xF054u

// Copies `in` to `out`:
//   - printable ASCII and '\n' are kept, other control characters become ' ';
//   - arrows (U+2192 and friends) become the arrow symbol, or "->" without it;
//   - any other character the font has is kept;
//   - dashes, curly quotes, the ellipsis, and accented Latin letters fall back
//     to plain ASCII ("Zürich" -> "Zurich");
//   - everything else becomes '?', one per run.
// `out` is always NUL-terminated and never cut inside a UTF-8 sequence.
void travel_text_for_font(const char *in, char *out, size_t size, travel_has_glyph_t has, void *ctx);

// snprintf for text that may be cut: `out` gets as much as fits and is always
// NUL-terminated. Trip strings can be longer than a line on screen, and being
// cut there is intended, so this is used instead of snprintf wherever trip
// text is formatted (the compiler otherwise reports each one as a possible
// truncation).
void travel_fmt(char *out, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
