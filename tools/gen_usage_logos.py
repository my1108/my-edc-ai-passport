#!/usr/bin/env python3
"""Generate 18x18 flash RGB565A8 LVGL logos for the AI Usage screen.

Synthesizes three original geometric provider marks using 16x16 analytical
supersampling (Python standard library only for C asset generation):
  - codex:       white 6-petal interlocking blossom around a hexagonal center
  - claude:      Claude orange (#D97757) organic 12-ray starburst
  - antigravity: Google 4-color gradient rounded "A" arch ribbon

Outputs:
  - main/usage_logos.h
  - main/usage_logos.c

Optional preview (requires Pillow, reads back the exact generated RGB565A8
bytes so the mockup reflects 5-6-5 color quantization and 8-bit alpha):
  python3 tools/gen_usage_logos.py --preview out.png [--zoom zoom.png]
"""

from __future__ import annotations

import argparse
import math
import os
import sys
from pathlib import Path

LOGO_W = 18
LOGO_H = 18
STRIDE = LOGO_W * 2
DATA_SIZE = STRIDE * LOGO_H + LOGO_W * LOGO_H
SUPERSAMPLE = 16


def clamp(v: float, lo: float, hi: float) -> float:
    return lo if v < lo else (hi if v > hi else v)


def smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def lerp_rgb(c0: tuple[float, float, float], c1: tuple[float, float, float],
             t: float) -> tuple[float, float, float]:
    t = clamp(t, 0.0, 1.0)
    return (lerp(c0[0], c1[0], t), lerp(c0[1], c1[1], t), lerp(c0[2], c1[2], t))


def dist_segment(px: float, py: float, ax: float, ay: float,
                 bx: float, by: float) -> float:
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    c2 = vx * vx + vy * vy
    if c2 <= 1e-12:
        return math.hypot(px - ax, py - ay)
    t = clamp((wx * vx + wy * vy) / c2, 0.0, 1.0)
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def dist_tapered_capsule(px: float, py: float, ax: float, ay: float,
                         bx: float, by: float, r0: float, r1: float) -> float:
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    c2 = vx * vx + vy * vy
    t = clamp((wx * vx + wy * vy) / c2, 0.0, 1.0) if c2 > 1e-12 else 0.0
    r = lerp(r0, r1, t)
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy)) - r


# ---------------------------------------------------------------------------
# 1. Codex: white 6-petal interlocking knot/blossom
# ---------------------------------------------------------------------------
def _build_codex_geometry():
    # Six interlocking rounded loops tangent to the six sides of a central
    # regular hexagon (apothem a). Each loop runs along hexagon edge k from
    # vertex V_k to tangent point P_k, then sweeps around circular arc (C_k, r_p)
    # until it meets the next petal's straight spoke cleanly with zero gap.
    a = 2.05
    r_p = 2.85
    half_side = a / math.sqrt(3.0)
    l_tan = half_side + 1.05
    base_rot = math.radians(30.0)

    raw = []
    for k in range(6):
        alpha = base_rot + math.radians(k * 60.0)
        nx, ny = math.cos(alpha), math.sin(alpha)
        tx, ty = -ny, nx
        vx = a * nx - half_side * tx
        vy = a * ny - half_side * ty
        px = a * nx + l_tan * tx
        py = a * ny + l_tan * ty
        cx = px + r_p * nx
        cy = py + r_p * ny
        arc_start = alpha + math.pi
        raw.append((cx, cy, r_p, vx, vy, px, py, arc_start))

    # Find exact sweep angle where petal k's outer arc meets petal (k+1)'s spoke.
    cx0, cy0, rp0, _, _, _, _, start0 = raw[0]
    _, _, _, vx1, vy1, px1, py1, _ = raw[1]
    best_rel = math.radians(240.0)
    best_dist = 1e9
    for step in range(1800, 3201):
        rel = math.radians(step * 0.1)
        ax = cx0 + rp0 * math.cos(start0 + rel)
        ay = cy0 + rp0 * math.sin(start0 + rel)
        d = dist_segment(ax, ay, vx1, vy1, px1, py1)
        if d < best_dist:
            best_dist = d
            best_rel = rel

    # Scale uniformly so outermost stroke edge sits at radius 8.2 px (crisp 18x18 fit).
    max_r = math.hypot(cx0, cy0) + rp0
    scale = 7.65 / max_r
    petals = []
    for cx, cy, rp, vx, vy, px, py, arc_start in raw:
        petals.append((
            cx * scale, cy * scale, rp * scale,
            vx * scale, vy * scale, px * scale, py * scale,
            arc_start, best_rel,
        ))
    return petals


CODEX_PETALS = _build_codex_geometry()


def sample_codex(x: float, y: float) -> tuple[float, float, float, float]:
    # Stroke half-width tuned for crisp 18x18 legibility with open hex center.
    half_w = 0.68
    best = 1e9
    for cx, cy, r_p, vx, vy, px, py, arc_start, arc_sweep in CODEX_PETALS:
        d_seg = dist_segment(x, y, vx, vy, px, py)
        if d_seg < best:
            best = d_seg
        dx, dy = x - cx, y - cy
        ang = math.atan2(dy, dx)
        rel = (ang - arc_start) % (2.0 * math.pi)
        if rel <= arc_sweep:
            d_arc = abs(math.hypot(dx, dy) - r_p)
        else:
            ex = cx + r_p * math.cos(arc_start + arc_sweep)
            ey = cy + r_p * math.sin(arc_start + arc_sweep)
            d_arc = min(math.hypot(x - px, y - py), math.hypot(x - ex, y - ey))
        if d_arc < best:
            best = d_arc
    return (255.0, 255.0, 255.0, 1.0 if best <= half_w else 0.0)


# ---------------------------------------------------------------------------
# 2. Claude Code: Claude orange (#D97757) starburst / sparkle asterisk
# ---------------------------------------------------------------------------
# 11 organic rays (angles in degrees, tip radius, root width, tip width)
# styled after the Anthropic Claude starburst mark, tuned for 18x18 clarity.
CLAUDE_RAYS = [
    (-90.0, 8.2, 1.05, 0.56),
    (-56.0, 7.6, 1.00, 0.54),
    (-22.0, 8.2, 1.05, 0.56),
    (10.0,  7.1, 0.96, 0.52),
    (40.0,  8.1, 1.05, 0.56),
    (74.0,  7.4, 0.98, 0.54),
    (106.0, 8.1, 1.05, 0.56),
    (140.0, 7.2, 0.96, 0.52),
    (172.0, 8.2, 1.05, 0.56),
    (204.0, 7.5, 0.98, 0.54),
    (238.0, 7.9, 1.02, 0.55),
]


def sample_claude(x: float, y: float) -> tuple[float, float, float, float]:
    # Central hub plus tapered rounded rays.
    d = math.hypot(x, y) - 2.05
    for deg, length, r0, r1 in CLAUDE_RAYS:
        rad = math.radians(deg)
        bx = length * math.cos(rad)
        by = length * math.sin(rad)
        dr = dist_tapered_capsule(x, y, 0.0, 0.0, bx, by, r0, r1)
        if dr < d:
            d = dr
    return (217.0, 119.0, 87.0, 1.0 if d <= 0.0 else 0.0)


# ---------------------------------------------------------------------------
# 3. Antigravity: Google 4-color floating ribbon "A" arch
# ---------------------------------------------------------------------------
# Smooth inverted-U / stylized "A" ribbon sampled along a parametric arch with
# thicker sculpted feet and a crisp curved apex, shaded with Google's 4 colors:
#   bottom-left Yellow (#FBBC04) -> upper-left Red (#EA4335)
#   -> upper-right Blue (#4285F4) -> bottom-right Green (#34A853).
AGY_YELLOW = (251.0, 188.0, 4.0)
AGY_RED = (234.0, 67.0, 53.0)
AGY_BLUE = (66.0, 133.0, 244.0)
AGY_GREEN = (52.0, 168.0, 83.0)


def _build_antigravity_curve():
    # Cubic Bezier arch from bottom-left foot to apex to bottom-right foot.
    # Coordinates in pixel space centered at (0, 0), y down.
    def eval_cubic(p0, p1, p2, p3, t):
        u = 1.0 - t
        x = u*u*u*p0[0] + 3*u*u*t*p1[0] + 3*u*t*t*p2[0] + t*t*t*p3[0]
        y = u*u*u*p0[1] + 3*u*u*t*p1[1] + 3*u*t*t*p2[1] + t*t*t*p3[1]
        return (x, y)

    # Left half: foot (-5.9, 5.7) curving cleanly up to rounded crown (0.0, -5.7)
    l0, l1, l2, l3 = (-5.9, 5.7), (-4.2, 0.2), (-2.5, -5.7), (0.0, -5.7)
    # Right half: mirror to foot (+5.9, 5.7)
    r0, r1, r2, r3 = (0.0, -5.7), (2.5, -5.7), (4.2, 0.2), (5.9, 5.7)

    pts = []
    n_half = 24
    for i in range(n_half):
        t = i / n_half
        p = eval_cubic(l0, l1, l2, l3, t)
        rad = lerp(2.15, 1.90, math.sin(t * math.pi * 0.5))
        pts.append((p[0], p[1], rad, t * 0.5))
    for i in range(n_half + 1):
        t = i / n_half
        p = eval_cubic(r0, r1, r2, r3, t)
        rad = lerp(1.90, 2.15, 1.0 - math.cos(t * math.pi * 0.5))
        pts.append((p[0], p[1], rad, 0.5 + t * 0.5))

    segs = []
    for i in range(len(pts) - 1):
        ax, ay, ra, ta = pts[i]
        bx, by, rb, tb = pts[i + 1]
        segs.append((ax, ay, bx, by, ra, rb, ta, tb))
    return segs


AGY_SEGS = _build_antigravity_curve()


def _agy_color(s: float) -> tuple[float, float, float]:
    # Smooth 4-stop Google gradient along the arch s in [0, 1].
    if s < 0.35:
        return lerp_rgb(AGY_YELLOW, AGY_RED, smoothstep(0.05, 0.35, s))
    if s < 0.65:
        return lerp_rgb(AGY_RED, AGY_BLUE, smoothstep(0.35, 0.65, s))
    return lerp_rgb(AGY_BLUE, AGY_GREEN, smoothstep(0.65, 0.95, s))


def sample_antigravity(x: float, y: float) -> tuple[float, float, float, float]:
    best_d = 1e9
    best_s = 0.5
    for ax, ay, bx, by, ra, rb, ta, tb in AGY_SEGS:
        vx, vy = bx - ax, by - ay
        wx, wy = x - ax, y - ay
        c2 = vx * vx + vy * vy
        t = clamp((wx * vx + wy * vy) / c2, 0.0, 1.0) if c2 > 1e-12 else 0.0
        r = lerp(ra, rb, t)
        d = math.hypot(x - (ax + t * vx), y - (ay + t * vy)) - r
        if d < best_d:
            best_d = d
            best_s = lerp(ta, tb, t)
    if best_d > 0.0:
        return (0.0, 0.0, 0.0, 0.0)
    col = _agy_color(best_s)
    return (col[0], col[1], col[2], 1.0)


# ---------------------------------------------------------------------------
# Rasterization to LV_COLOR_FORMAT_RGB565A8
# ---------------------------------------------------------------------------
def rgb888_to_rgb565_le(r: int, g: int, b: int) -> tuple[int, int]:
    val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return (val & 0xFF, (val >> 8) & 0xFF)


def rgb565_le_to_rgb888(lo: int, hi: int) -> tuple[int, int, int]:
    val = lo | (hi << 8)
    r5 = (val >> 11) & 0x1F
    g6 = (val >> 5) & 0x3F
    b5 = val & 0x1F
    r = (r5 << 3) | (r5 >> 2)
    g = (g6 << 2) | (g6 >> 4)
    b = (b5 << 3) | (b5 >> 2)
    return (r, g, b)


def rasterize_rgb565a8(sampler) -> bytes:
    rgb_plane = bytearray()
    alpha_plane = bytearray()
    half_w = LOGO_W / 2.0
    half_h = LOGO_H / 2.0
    n = SUPERSAMPLE
    inv_n = 1.0 / n
    total_samples = float(n * n)

    for py in range(LOGO_H):
        for px in range(LOGO_W):
            sr = sg = sb = sa = 0.0
            for sy in range(n):
                yy = py + (sy + 0.5) * inv_n - half_h
                for sx in range(n):
                    xx = px + (sx + 0.5) * inv_n - half_w
                    r, g, b, a = sampler(xx, yy)
                    if a > 0.0:
                        sr += r * a
                        sg += g * a
                        sb += b * a
                        sa += a
            alpha_f = sa / total_samples
            alpha_u8 = int(round(clamp(alpha_f, 0.0, 1.0) * 255.0))
            if sa > 0.0 and alpha_u8 > 0:
                # Un-premultiply so RGB565A8 blends cleanly with no dark edge halo.
                r8 = int(round(clamp(sr / sa, 0.0, 255.0)))
                g8 = int(round(clamp(sg / sa, 0.0, 255.0)))
                b8 = int(round(clamp(sb / sa, 0.0, 255.0)))
                lo, hi = rgb888_to_rgb565_le(r8, g8, b8)
            else:
                lo, hi = 0, 0
                alpha_u8 = 0
            rgb_plane.append(lo)
            rgb_plane.append(hi)
            alpha_plane.append(alpha_u8)

    data = bytes(rgb_plane) + bytes(alpha_plane)
    assert len(data) == DATA_SIZE
    return data


def format_c_array(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in data[i:i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)


def build_header() -> str:
    return (
        "// main/usage_logos.h - 18x18 flash RGB565A8 provider logos for AI Usage.\n"
        "// Generated by tools/gen_usage_logos.py; do not edit by hand.\n"
        "#pragma once\n"
        "\n"
        "#include \"lvgl.h\"\n"
        "\n"
        f"#define USAGE_LOGO_W {LOGO_W}\n"
        f"#define USAGE_LOGO_H {LOGO_H}\n"
        "\n"
        "extern const lv_image_dsc_t usage_logo_codex;\n"
        "extern const lv_image_dsc_t usage_logo_claude;\n"
        "extern const lv_image_dsc_t usage_logo_antigravity;\n"
        "\n"
        "const lv_image_dsc_t *usage_logo_for_id(const char *id);\n"
    )


def build_source(assets: list[tuple[str, bytes]]) -> str:
    parts = [
        "// main/usage_logos.c - 18x18 flash RGB565A8 provider logos for AI Usage.",
        "// Generated by tools/gen_usage_logos.py; do not edit by hand.",
        "//",
        "// All pixel buffers and lv_image_dsc_t descriptors are const and live in",
        "// flash (.rodata). LVGL 9.5 decodes uncompressed const RGB565A8 directly",
        "// with zero LVGL pool allocation for pixel data.",
        "#include \"usage_logos.h\"",
        "",
        "#include <string.h>",
        "",
    ]
    for slug, data in assets:
        parts.append(format_c_array(f"s_logo_{slug}_map", data))
        parts.append("")
        parts.append(f"const lv_image_dsc_t usage_logo_{slug} = {{")
        parts.append("    .header = {")
        parts.append("        .magic = LV_IMAGE_HEADER_MAGIC,")
        parts.append("        .cf = LV_COLOR_FORMAT_RGB565A8,")
        parts.append("        .flags = 0,")
        parts.append(f"        .w = {LOGO_W},")
        parts.append(f"        .h = {LOGO_H},")
        parts.append(f"        .stride = {STRIDE},")
        parts.append("    },")
        parts.append(f"    .data_size = sizeof(s_logo_{slug}_map),")
        parts.append(f"    .data = s_logo_{slug}_map,")
        parts.append("};")
        parts.append("")

    parts.extend([
        "const lv_image_dsc_t *usage_logo_for_id(const char *id) {",
        "    if (!id || !id[0]) return NULL;",
        "    if (strcmp(id, \"codex\") == 0) return &usage_logo_codex;",
        "    if (strcmp(id, \"claude\") == 0) return &usage_logo_claude;",
        "    if (strcmp(id, \"antigravity\") == 0) return &usage_logo_antigravity;",
        "    return NULL;",
        "}",
        "",
    ])
    return "\n".join(parts)


# ---------------------------------------------------------------------------
# Optional preview renderer (decodes the exact generated RGB565A8 bytes)
# ---------------------------------------------------------------------------
def decode_rgb565a8_to_pil(data: bytes):
    from PIL import Image

    img = Image.new("RGBA", (LOGO_W, LOGO_H), (0, 0, 0, 0))
    px = img.load()
    alpha_off = STRIDE * LOGO_H
    for y in range(LOGO_H):
        for x in range(LOGO_W):
            idx = (y * LOGO_W + x) * 2
            r, g, b = rgb565_le_to_rgb888(data[idx], data[idx + 1])
            a = data[alpha_off + y * LOGO_W + x]
            px[x, y] = (r, g, b, a)
    return img


def render_preview(assets_by_id: dict[str, bytes], out_path: Path,
                   zoom_path: Path | None = None) -> None:
    from PIL import Image, ImageDraw, ImageFont

    def load_font(size: int, bold: bool = False):
        candidates = [
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold
            else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/mnt/c/Windows/Fonts/segoeuib.ttf" if bold
            else "/mnt/c/Windows/Fonts/segoeui.ttf",
            "C:/Windows/Fonts/segoeuib.ttf" if bold
            else "C:/Windows/Fonts/segoeui.ttf",
        ]
        for path in candidates:
            if os.path.isfile(path):
                return ImageFont.truetype(path, size)
        return ImageFont.load_default()

    w, h = 240, 320
    corner_r = 30
    gutter = 20
    status_h = 28
    status_text_y = 7
    hints_h = 44
    hints_y = h - hints_h
    hint_col_w = w // 3
    body_y = status_h + 2
    card_x, card_w, card_h, card_gap, card_y0 = 10, 220, 74, 6, 6
    card_pitch = card_h + card_gap

    c_bg = "#0E1116"
    c_text = "#E8ECF1"
    c_muted = "#9AA4B2"
    c_accent = "#4CC38A"
    c_warn = "#F0A04B"
    c_red = "#E05A5A"
    c_card = "#171C24"
    c_hint_bg = "#141921"
    c_divider = "#232A34"
    c_dim = "#4A5260"

    f13 = load_font(13)
    f13b = load_font(13, bold=True)

    def pct_color(rem: int) -> str:
        if rem > 50:
            return c_accent
        if rem >= 20:
            return c_warn
        return c_red

    img = Image.new("RGBA", (w, h), c_bg)
    draw = ImageDraw.Draw(img)

    # Status bar
    draw.text((gutter + 4, status_text_y), "AI USAGE", fill=c_accent, font=f13)
    bx, by = 216 - 18, status_text_y + 3
    draw.rounded_rectangle([bx, by, bx + 15, by + 10], radius=2, outline=c_text, width=1)
    draw.rectangle([bx + 15, by + 3, bx + 17, by + 7], fill=c_text)
    draw.rectangle([bx + 2, by + 2, bx + 2 + 9, by + 8], fill=c_text)
    tw = draw.textlength("86%", font=f13)
    draw.text((bx - tw - 6, status_text_y), "86%", fill=c_text, font=f13)
    draw.rectangle([gutter, status_h, w - gutter, status_h], fill=c_divider)

    # Hint bar
    draw.rectangle([0, hints_y, w, h], fill=c_hint_bg)
    draw.rectangle([0, hints_y, w, hints_y], fill=c_divider)
    keys = ["UP", "OK", "DOWN"]
    acts = ["-", "Refresh", "-"]
    for i in range(3):
        cx = i * hint_col_w + hint_col_w // 2
        kw = draw.textlength(keys[i], font=f13)
        aw = draw.textlength(acts[i], font=f13)
        draw.text((cx - kw / 2, hints_y + 5), keys[i], fill=c_accent, font=f13)
        draw.text((cx - aw / 2, hints_y + 22), acts[i], fill=c_text, font=f13)

    # Provider cards using exact decoded RGB565A8 pixels
    cards = [
        ("codex", "Codex", "2m ago", (84, "2h10"), (82, "3d 4h")),
        ("claude", "Claude Code", "1m ago", (42, "1h25"), (68, "4d 9h")),
        ("antigravity", "Antigravity", "5m ago", (15, "2h22"), None),
    ]
    for slot, (pid, name, age, w5, w7) in enumerate(cards):
        cx = card_x
        cy = body_y + card_y0 + slot * card_pitch
        draw.rounded_rectangle([cx, cy, cx + card_w, cy + card_h], radius=10, fill=c_card)

        logo_bytes = assets_by_id.get(pid)
        if logo_bytes is not None:
            logo_im = decode_rgb565a8_to_pil(logo_bytes)
            img.alpha_composite(logo_im, (cx + 10, cy + 6))
            name_x = cx + 32
        else:
            name_x = cx + 10

        draw.text((name_x, cy + 7), name, fill=c_text, font=f13b)
        aw = draw.textlength(age, font=f13)
        draw.text((cx + 210 - aw, cy + 7), age, fill=c_muted, font=f13)

        for r_idx, (lbl, win) in enumerate([("5h", w5), ("Wk", w7)]):
            ry = cy + 29 + r_idx * 21
            draw.text((cx + 10, ry), lbl, fill=c_muted, font=f13)
            bx0, by0, bw, bh = cx + 38, ry + 4, 76, 8
            draw.rounded_rectangle([bx0, by0, bx0 + bw, by0 + bh], radius=4, fill=c_divider)
            if win is not None:
                rem, rtxt = win
                fw = max(4 if rem > 0 else 0, int(round(bw * rem / 100.0)))
                if fw > 0:
                    draw.rounded_rectangle([bx0, by0, bx0 + fw, by0 + bh],
                                           radius=4, fill=pct_color(rem))
                ptxt, pcol = f"{rem}%", c_text
            else:
                ptxt, pcol, rtxt = "--", c_dim, ""
            pw = draw.textlength(ptxt, font=f13)
            draw.text((cx + 158 - pw, ry), ptxt, fill=pcol, font=f13)
            if rtxt:
                rw = draw.textlength(rtxt, font=f13)
                draw.text((cx + 210 - rw, ry), rtxt, fill=c_muted, font=f13)

    # Rounded bezel mask matching bsp_display_rounding.c
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, w - 1, h - 1], radius=corner_r, fill=255)
    out = Image.new("RGBA", (w, h), "#050709")
    out.paste(img, (0, 0), mask)
    ImageDraw.Draw(out).rounded_rectangle([0, 0, w - 1, h - 1], radius=corner_r,
                                          outline="#242C37", width=1)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out.convert("RGB").save(out_path)

    if zoom_path is not None:
        scale = 12
        pad = 20
        cell = LOGO_W * scale
        sheet_w = 3 * cell + 4 * pad
        sheet_h = cell + 2 * pad + 26
        sheet = Image.new("RGBA", (sheet_w, sheet_h), c_card)
        sdraw = ImageDraw.Draw(sheet)
        for idx, (pid, label) in enumerate([
            ("codex", "codex (18x18)"),
            ("claude", "claude (18x18)"),
            ("antigravity", "antigravity (18x18)"),
        ]):
            icon = decode_rgb565a8_to_pil(assets_by_id[pid])
            bg = Image.new("RGBA", (LOGO_W, LOGO_H), c_card)
            bg.alpha_composite(icon)
            px = bg.load()
            x0 = pad + idx * (cell + pad)
            for py_i in range(LOGO_H):
                for px_i in range(LOGO_W):
                    sdraw.rectangle(
                        [x0 + px_i * scale, pad + py_i * scale,
                         x0 + (px_i + 1) * scale - 1, pad + (py_i + 1) * scale - 1],
                        fill=px[px_i, py_i],
                    )
            lw = sdraw.textlength(label, font=f13)
            sdraw.text((x0 + (cell - lw) / 2, pad + cell + 6), label, fill=c_text, font=f13)
        zoom_path.parent.mkdir(parents=True, exist_ok=True)
        sheet.convert("RGB").save(zoom_path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="verify main/usage_logos.{h,c} match generator output")
    parser.add_argument("--preview", type=Path,
                        help="render a 240x320 card preview PNG from the generated bytes")
    parser.add_argument("--zoom", type=Path,
                        help="render a 12x zoomed inspection PNG of the 3 icons")
    args = parser.parse_args()

    assets = [
        ("codex", rasterize_rgb565a8(sample_codex)),
        ("claude", rasterize_rgb565a8(sample_claude)),
        ("antigravity", rasterize_rgb565a8(sample_antigravity)),
    ]
    header_txt = build_header()
    source_txt = build_source(assets)

    root = Path(__file__).resolve().parent.parent
    h_path = root / "main" / "usage_logos.h"
    c_path = root / "main" / "usage_logos.c"

    if args.check:
        ok = (
            h_path.is_file() and h_path.read_text(encoding="utf-8") == header_txt
            and c_path.is_file() and c_path.read_text(encoding="utf-8") == source_txt
        )
        if not ok:
            print("ERROR: main/usage_logos.{h,c} are out of date; run tools/gen_usage_logos.py",
                  file=sys.stderr)
            return 1
        print("usage_logos check: PASS")
    else:
        h_path.write_text(header_txt, encoding="utf-8", newline="\n")
        c_path.write_text(source_txt, encoding="utf-8", newline="\n")
        print(f"Wrote {h_path.relative_to(root)} and {c_path.relative_to(root)} "
              f"({len(assets)} x {DATA_SIZE} B = {len(assets) * DATA_SIZE} B flash)")

    if args.preview or args.zoom:
        assets_by_id = dict(assets)
        out = args.preview or Path("/tmp/usage-logos-preview.png")
        render_preview(assets_by_id, out, args.zoom)
        print(f"Rendered preview: {out}")
        if args.zoom:
            print(f"Rendered zoom: {args.zoom}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
