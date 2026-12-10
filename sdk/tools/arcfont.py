#!/usr/bin/env python3
"""Arclet bitmap fonts: parse glyph art (engine/fonts/*.txt) or BDF, emit C for ArcFont.

Art format:
  font <name> <w> <h> [spacing=N] [line_gap=N] [proportional] [fold_case]
  glyph U+0041 A          followed by h rows of '#'/'.'
  glyph U+0410 А = U+0041 reuses another glyph's art
Proportional fonts take each glyph's advance from its art width.
"""
import re
import sys

FOLD = {**{chr(c): chr(c - 32) for c in range(ord('a'), ord('z') + 1)},
        **{chr(c): chr(c - 32) for c in range(0x430, 0x450)},
        'ё': 'Ё', 'є': 'Є', 'і': 'І', 'ї': 'Ї', 'ґ': 'Ґ'}


class Font:
    def __init__(self, name, w, h, spacing=1, line_gap=1, proportional=False):
        self.name, self.w, self.h = name, w, h
        self.spacing, self.line_gap, self.proportional = spacing, line_gap, proportional
        self.glyphs = {}  # codepoint -> list of row strings

    def advance(self, cp):
        return max(len(r) for r in self.glyphs[cp]) if self.proportional else self.w


def parse_art(path):
    font, cur, aliases, fold = None, None, [], False
    for line in open(path, encoding="utf-8"):
        line = line.rstrip("\n")
        if not line.strip() or line.startswith("#") and not set(line) <= set("#."):
            continue
        if line.startswith("font "):
            parts = line.split()
            opts = {k: int(v) for k, v in (p.split("=") for p in parts[4:] if "=" in p)}
            font = Font(parts[1], int(parts[2]), int(parts[3]), opts.get("spacing", 1),
                        opts.get("line_gap", 1), "proportional" in parts)
            fold = "fold_case" in parts
            continue
        m = re.match(r"glyph U\+([0-9A-Fa-f]+)\S*(?:\s+\S+)?(?:\s*=\s*U\+([0-9A-Fa-f]+))?\s*$", line)
        if m:
            cp = int(m.group(1), 16)
            if m.group(2):
                aliases.append((cp, int(m.group(2), 16)))
                cur = None
            else:
                cur = cp
                font.glyphs[cp] = []
            continue
        if cur is not None and set(line) <= set("#."):
            font.glyphs[cur].append(line)
    for cp, src in aliases:
        font.glyphs[cp] = font.glyphs[src]
    for cp, rows in font.glyphs.items():
        if len(rows) != font.h:
            sys.exit(f"{path}: U+{cp:04X} has {len(rows)} rows, expected {font.h}")
        if max(len(r) for r in rows) > font.w:
            sys.exit(f"{path}: U+{cp:04X} wider than {font.w}")
    if fold:
        for lo, up in FOLD.items():
            if ord(up) in font.glyphs and ord(lo) not in font.glyphs:
                font.glyphs[ord(lo)] = font.glyphs[ord(up)]
    return font


def parse_bdf(path, name):
    """Minimal BDF reader (fixed or proportional bitmap fonts)."""
    glyphs, adv, fw, fh, cur = {}, {}, 0, 0, None
    lines = iter(open(path, encoding="latin-1"))
    asc = 0
    for line in lines:
        k = line.split()
        if not k:
            continue
        if k[0] == "FONTBOUNDINGBOX":
            fw, fh = int(k[1]), int(k[2])
        elif k[0] == "FONT_ASCENT":
            asc = int(k[1])
        elif k[0] == "ENCODING":
            cur = int(k[1])
        elif k[0] == "DWIDTH":
            adv[cur] = int(k[1])
        elif k[0] == "BBX":
            bw, bh, bx, by = map(int, k[1:5])
        elif k[0] == "BITMAP" and cur is not None and 0 <= cur <= 0xFFFF:
            rows = [["."] * fw for _ in range(fh)]
            top = (asc or fh) - by - bh
            for r in range(bh):
                hexrow = next(lines).strip()
                bits, nbits = int(hexrow, 16), len(hexrow) * 4
                for x in range(bw):
                    if bits >> (nbits - 1 - x) & 1 and 0 <= top + r < fh and 0 <= bx + x < fw:
                        rows[top + r][bx + x] = "#"
            glyphs[cur] = ["".join(r) for r in rows]
    f = Font(name, fw, fh, 0, 1, proportional=len(set(adv.values())) > 1)
    for cp, rows in glyphs.items():
        f.glyphs[cp] = [r[:max(adv.get(cp, fw), 1)] for r in rows] if f.proportional else rows
    return f


def epx2(font, name):
    """Scale 2x with EPX smoothing: the large font is the main font, doubled."""
    out = Font(name, font.w * 2, font.h * 2, font.spacing * 2, font.line_gap * 2, font.proportional)
    for cp, rows in font.glyphs.items():
        w = max(len(r) for r in rows)
        px = lambda x, y: 0 <= y < len(rows) and 0 <= x < len(rows[y]) and rows[y][x] == "#"
        big = [["."] * (w * 2) for _ in range(font.h * 2)]
        for y in range(font.h):
            for x in range(w):
                p = px(x, y)
                a, b, c, d = px(x, y - 1), px(x + 1, y), px(x - 1, y), px(x, y + 1)
                e = [p] * 4
                if c and a and not d and not b: e[0] = True
                if a and b and not c and not d: e[1] = True
                if d and c and not a and not b: e[2] = True
                if b and d and not a and not c: e[3] = True
                for i, (dx, dy) in enumerate(((0, 0), (1, 0), (0, 1), (1, 1))):
                    big[y * 2 + dy][x * 2 + dx] = "#" if e[i] else "."
        out.glyphs[cp] = ["".join(r) for r in big]
    return out


def to_c(font, ident, static=False):
    cps = sorted(font.glyphs)
    rb = (font.w + 7) // 8
    st = "static " if static else ""
    out = [f"// {font.name}: {len(cps)} glyphs, cell {font.w}x{font.h}"]
    out.append(f"{st}const uint16_t {ident}_cp[] = {{" + ",".join(str(c) for c in cps) + "};")
    if font.proportional:
        out.append(f"{st}const uint8_t {ident}_adv[] = {{" + ",".join(str(font.advance(c)) for c in cps) + "};")
    data = []
    for cp in cps:
        for row in font.glyphs[cp]:
            v = 0
            for x, ch in enumerate(row.ljust(rb * 8, ".")[: rb * 8]):
                v = v << 1 | (ch == "#")
            data += [(v >> (8 * (rb - 1 - i))) & 0xFF for i in range(rb)]
    out.append(f"{st}const uint8_t {ident}_bits[] = {{" + ",".join(str(b) for b in data) + "};")
    adv = f"{ident}_adv" if font.proportional else "nullptr"
    out.append(f"{st}const ArcFont {ident} = {{{font.w}, {font.h}, {font.spacing}, {font.line_gap}, "
               f"{len(cps)}, {ident}_cp, {adv}, {ident}_bits}};")
    return "\n".join(out) + "\n"


def build_system_fonts(root, out_path):
    small = parse_art(f"{root}/engine/fonts/small_4x6.txt")
    main = parse_art(f"{root}/engine/fonts/main_5x7.txt")
    large = epx2(main, "large")
    src = ["// Generated by sdk/tools/arcfont.py from engine/fonts/*.txt. Do not edit.",
           '#include "engine/fonts.h"', "", "namespace arclet::engine {", ""]
    src += [to_c(small, "kFontSmall"), to_c(main, "kFontMain"), to_c(large, "kFontLarge")]
    src += ["}  // namespace arclet::engine", ""]
    new = "\n".join(src)
    try:
        if open(out_path).read() == new:
            return
    except FileNotFoundError:
        pass
    open(out_path, "w").write(new)


if __name__ == "__main__":
    import os
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    build_system_fonts(root, os.path.join(root, "engine", "font_data.cpp"))
    print("fonts ok")
