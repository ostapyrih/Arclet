#!/usr/bin/env python3
"""Asset converter: games/<id>/assets.json -> one C header with every asset.

    arcasset.py games/<id> <out/assets.h>

assets.json is a list; each entry has a "type" and a "name" (the C identifier):

  {"type": "palette", "name": "pal", "file": "pal.png"}
        every distinct colour of the image in reading order -> const uint16_t pal[] (RGB565)
        and pal_count. Without a palette entry, sprites use the system default palette.
  {"type": "sprite", "name": "hero", "file": "hero.png", "frame": [16, 16], "bpp": 4}
        a sheet of frames (left to right, then down) -> const ArcSprite hero.
        Pixels with alpha < 128 become transparent (index "transparent", default 0).
        A colour that is not in the palette is a warning and goes to the nearest one.
  {"type": "tilemap", "name": "level1", "tiles": "tiles_sprite_name", "file": "level1.csv"}
        CSV of tile numbers (-1 = empty) -> const ArcTilemap level1
  {"type": "font", "name": "big", "file": "big.txt" | "big.bdf"}     -> const ArcFont big
        (text art format: see engine/fonts/main_5x7.txt; BDF from any pixel-font editor)
  {"type": "sample", "name": "boom", "file": "boom.wav", "loop": false}
        8/16-bit mono PCM WAV -> const ArcSample boom (int8)
  {"type": "song", "name": "theme", "file": "theme.song"}         -> const ArcSong theme
  {"type": "strings", "name": "text", "file": "strings.json"}
        {"en": {"start": "Start"}, "uk": {"start": "Почати"}} -> const ArcStrings text and
        enum TEXT_START...; a missing translation falls back to English (with a warning).

Song format (theme.song), one row per line, channels separated by '|':
    tempo 120          # ms per row
    channels 2
    loop 0             # loop row, omit = no loop
    sample 1 boom      # channel 1 may play sample asset "boom" (wave S)
    C-4 A Q | C-3 8 T  # note, volume 0-F, wave Q=square T=triangle N=noise S=sample
    ... | ...          # '...' keeps the note, '===' releases it
"""
import json
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import arcfont  # noqa: E402

WARNINGS = []


def warn(msg):
    WARNINGS.append(msg)
    print(f"arcasset: warning: {msg}", file=sys.stderr)


def die(msg):
    sys.exit(f"arcasset: error: {msg}")


# ---------------------------------------------------------------- PNG reader
def read_png(path):
    """Returns (w, h, rows of (r, g, b, a)). 8-bit and paletted (1/2/4/8-bit) PNGs."""
    b = open(path, "rb").read()
    if b[:8] != b"\x89PNG\r\n\x1a\n":
        die(f"{path}: not a PNG")
    i, idat, plte, trns = 8, b"", None, None
    while i < len(b):
        n, = struct.unpack(">I", b[i:i + 4])
        t, d = b[i + 4:i + 8], b[i + 8:i + 8 + n]
        if t == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", d)
        elif t == b"PLTE":
            plte = [tuple(d[j:j + 3]) for j in range(0, len(d), 3)]
        elif t == b"tRNS":
            trns = d
        elif t == b"IDAT":
            idat += d
        i += 12 + n
    if interlace:
        die(f"{path}: interlaced PNGs are not supported (save without interlacing)")
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    if ctype != 3 and depth != 8:
        die(f"{path}: only 8-bit colour or paletted PNGs are supported")
    bpp_bits = chans * depth
    stride = (w * bpp_bits + 7) // 8
    raw = zlib.decompress(idat)
    step = max(1, bpp_bits // 8)
    prev = bytearray(stride)
    rows = []
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - step] if x >= step else 0
            up = prev[x]
            c = prev[x - step] if x >= step else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + up) & 255
            elif f == 3:
                line[x] = (line[x] + (a + up) // 2) & 255
            elif f == 4:
                p = a + up - c
                pa, pb, pc = abs(p - a), abs(p - up), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else up if pb <= pc else c)) & 255
        prev = line
        px = []
        for x in range(w):
            if ctype == 3:
                bit = x * depth
                idx = (line[bit // 8] >> (8 - depth - bit % 8)) & ((1 << depth) - 1)
                r, g, bl = plte[idx]
                al = trns[idx] if trns and idx < len(trns) else 255
                px.append((r, g, bl, al))
            else:
                v = line[x * chans:(x + 1) * chans]
                if ctype == 0:
                    px.append((v[0], v[0], v[0], 255))
                elif ctype == 4:
                    px.append((v[0], v[0], v[0], v[1]))
                elif ctype == 2:
                    px.append((v[0], v[1], v[2], 255))
                else:
                    px.append(tuple(v))
        rows.append(px)
    return w, h, rows


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def default_palette():
    base = [(0, 0, 0), (29, 43, 83), (126, 37, 83), (0, 135, 81), (171, 82, 54), (95, 87, 79),
            (194, 195, 199), (255, 241, 232), (255, 0, 77), (255, 163, 0), (255, 236, 39), (0, 228, 54),
            (41, 173, 255), (131, 118, 156), (255, 119, 168), (255, 204, 170)]
    pal = list(base)
    for n in range(216):
        pal.append((n // 36 * 51, n // 6 % 6 * 51, n % 6 * 51))
    for i in range(24):
        v = i * 255 // 23
        pal.append((v, v, v))
    return pal


# ---------------------------------------------------------------- converters
class Ctx:
    def __init__(self, game_dir):
        self.dir = game_dir
        self.palette = default_palette()
        self.custom_palette = False
        self.out = []
        self.sprites = {}

    def path(self, f):
        return os.path.join(self.dir, f)


def c_bytes(data):
    return ",".join(str(b) for b in data)


def conv_palette(ctx, a):
    w, h, rows = read_png(ctx.path(a["file"]))
    cols = []
    for row in rows:
        for r, g, b, al in row:
            if al >= 128 and (r, g, b) not in cols:
                cols.append((r, g, b))
    if len(cols) > 256:
        die(f"{a['file']}: {len(cols)} colours, a palette holds at most 256")
    ctx.palette, ctx.custom_palette = cols, True
    n = a["name"]
    ctx.out.append(f"static const uint16_t {n}[] = {{{','.join(hex(rgb565(*c)) for c in cols)}}};")
    ctx.out.append(f"static const uint32_t {n}_count = {len(cols)};  // sys->gfx_palette(0, {n}_count, {n})")


def nearest(pal, c, limit):
    best, bi = None, 0
    for i, p in enumerate(pal[:limit]):
        d = (p[0] - c[0]) ** 2 * 3 + (p[1] - c[1]) ** 2 * 4 + (p[2] - c[2]) ** 2 * 2
        if best is None or d < best:
            best, bi = d, i
    return bi, best


def conv_sprite(ctx, a):
    w, h, rows = read_png(ctx.path(a["file"]))
    fw, fh = a.get("frame", [w, h])
    bpp = a.get("bpp", 4)
    if bpp not in (4, 8):
        die(f"{a['name']}: bpp must be 4 or 8")
    limit = 16 if bpp == 4 else 256
    transparent = a.get("transparent", 0)
    if w % fw or h % fh:
        die(f"{a['file']}: {w}x{h} is not a whole number of {fw}x{fh} frames")
    cache, misses = {}, set()
    data = bytearray()
    frames = 0
    for fy in range(0, h, fh):
        for fx in range(0, w, fw):
            frames += 1
            for y in range(fy, fy + fh):
                idx = []
                for x in range(fx, fx + fw):
                    r, g, b, al = rows[y][x]
                    if al < 128:
                        idx.append(transparent)
                        continue
                    if (r, g, b) not in cache:
                        i, d = nearest(ctx.palette, (r, g, b), limit)
                        if d:
                            misses.add((r, g, b))
                        if i == transparent:
                            warn(f"{a['file']}: colour #{r:02x}{g:02x}{b:02x} maps to the transparent index {transparent}")
                        cache[(r, g, b)] = i
                    idx.append(cache[(r, g, b)])
                if bpp == 8:
                    data += bytes(idx)
                else:
                    idx += [0] * (len(idx) & 1)
                    data += bytes((idx[i] << 4) | idx[i + 1] for i in range(0, len(idx), 2))
    if misses:
        shown = ", ".join(f"#{r:02x}{g:02x}{b:02x}" for r, g, b in sorted(misses)[:6])
        warn(f"{a['file']}: {len(misses)} colour(s) not in the {'first 16 entries of the ' if bpp == 4 else ''}"
             f"palette, nearest used: {shown}")
    n = a["name"]
    ctx.sprites[n] = (fw, fh, frames)
    ctx.out.append(f"static const uint8_t {n}_data[] = {{{c_bytes(data)}}};")
    ctx.out.append(f"static const ArcSprite {n} = {{{fw}, {fh}, {bpp}, {transparent}, {frames}, {n}_data}};")


def conv_tilemap(ctx, a):
    tiles = a["tiles"]
    if tiles not in ctx.sprites:
        die(f"tilemap {a['name']}: sprite {tiles!r} must come earlier in assets.json")
    rows = [[int(v) for v in line.replace(";", ",").split(",") if v.strip()]
            for line in open(ctx.path(a["file"])) if line.strip() and not line.startswith("#")]
    cols = max(len(r) for r in rows)
    cells = []
    for r in rows:
        r = r + [-1] * (cols - len(r))
        for v in r:
            if v >= ctx.sprites[tiles][2]:
                warn(f"{a['file']}: tile {v} does not exist ({ctx.sprites[tiles][2]} tiles)")
            cells.append(255 if v < 0 else v)
    n = a["name"]
    ctx.out.append(f"static const uint8_t {n}_map[] = {{{c_bytes(cells)}}};")
    ctx.out.append(f"static const ArcTilemap {n} = {{&{tiles}, {cols}, {len(rows)}, {n}_map}};")


def conv_font(ctx, a):
    p = ctx.path(a["file"])
    font = arcfont.parse_bdf(p, a["name"]) if p.endswith(".bdf") else arcfont.parse_art(p)
    ctx.out.append(arcfont.to_c(font, a["name"], static=True).rstrip())


def conv_sample(ctx, a):
    b = open(ctx.path(a["file"]), "rb").read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        die(f"{a['file']}: not a WAV file")
    i, fmt, pcm = 12, None, None
    while i < len(b):
        cid, n = b[i:i + 4], struct.unpack("<I", b[i + 4:i + 8])[0]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", b[i + 8:i + 24])
        elif cid == b"data":
            pcm = b[i + 8:i + 8 + n]
        i += 8 + n + (n & 1)
    tag, ch, rate, _, _, bits = fmt
    if tag != 1 or bits not in (8, 16):
        die(f"{a['file']}: needs 8- or 16-bit PCM")
    if bits == 8:
        vals = [v - 128 for v in pcm]
    else:
        vals = [v >> 8 for v in struct.unpack(f"<{len(pcm) // 2}h", pcm)]
    vals = vals[::ch]  # first channel
    max_rate = a.get("max_rate", 11025)
    if rate > max_rate:  # keep samples short: drop to max_rate by picking samples
        k = rate / max_rate
        vals = [vals[int(j * k)] for j in range(int(len(vals) / k))]
        rate = max_rate
    n = a["name"]
    ctx.out.append(f"static const int8_t {n}_pcm[] = {{{','.join(str(max(-128, min(127, v))) for v in vals)}}};")
    ctx.out.append(f"static const ArcSample {n} = {{{n}_pcm, {len(vals)}, {rate}, {1 if a.get('loop') else 0}, 0}};")


NOTE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
WAVES = {"Q": 0, "T": 1, "N": 2, "S": 3}


def parse_note(tok):
    if tok in ("...", ""):
        return 0
    if tok == "===":
        return 1
    semis = NOTE[tok[0].upper()] + (1 if tok[1] == "#" else -1 if tok[1] == "b" else 0)
    octave = int(tok[2:])
    midi = 12 * (octave + 1) + semis
    if not 12 <= midi <= 127:
        die(f"note {tok} out of range")
    return midi


def conv_song(ctx, a):
    tempo, channels, loop_row, samples, rows = 125, 1, None, {}, []
    for ln, line in enumerate(open(ctx.path(a["file"]), encoding="utf-8"), 1):
        line = line.split("#")[0].strip()
        if not line:
            continue
        w = line.split()
        if w[0] == "tempo":
            tempo = int(w[1])
        elif w[0] == "channels":
            channels = int(w[1])
        elif w[0] == "loop":
            loop_row = int(w[1])
        elif w[0] == "sample":
            samples[int(w[1])] = w[2]
        else:
            cells = [c.split() for c in line.split("|")]
            if len(cells) != channels:
                die(f"{a['file']}:{ln}: {len(cells)} channels, expected {channels}")
            row = []
            for c in cells:
                note = parse_note(c[0] if c else "...")
                vol = int(c[1], 16) if len(c) > 1 else 0
                wave = WAVES[c[2].upper()] if len(c) > 2 else 0
                row += [note, (vol << 4) | wave]
            rows.append(row)
    n = a["name"]
    ctx.out.append(f"static const uint8_t {n}_cells[] = {{{c_bytes(b for r in rows for b in r)}}};")
    smp = "nullptr"
    if samples:
        lst = ", ".join(f"&{samples[c]}" if c in samples else "nullptr" for c in range(channels))
        ctx.out.append(f"static const ArcSample *const {n}_samples[] = {{{lst}}};")
        smp = f"{n}_samples"
    ctx.out.append(f"static const ArcSong {n} = {{{channels}, {0 if loop_row is None else 1}, {tempo}, "
                   f"{len(rows)}, {loop_row or 0}, {n}_cells, {smp}}};")


def conv_strings(ctx, a):
    tables = json.load(open(ctx.path(a["file"]), encoding="utf-8"))
    if "en" not in tables:
        die(f"{a['file']}: English ('en') strings are required (they are the fallback)")
    ids = list(tables["en"])
    langs = ["en", "uk"]  # order of ARC_LANG_*
    vals = []
    for lang in langs:
        t = tables.get(lang, {})
        for k in ids:
            if k not in t:
                warn(f"{a['file']}: no '{lang}' text for '{k}', English is used")
            vals.append(t.get(k, tables["en"][k]))
        for k in t:
            if k not in tables["en"]:
                warn(f"{a['file']}: '{lang}' has '{k}', which English does not")
    n = a["name"]
    enum = ", ".join(f"{n.upper()}_{k.upper()} = {i}" for i, k in enumerate(ids))
    ctx.out.append(f"enum {{ {enum} }};")
    body = ",\n  ".join(json.dumps(v, ensure_ascii=False) for v in vals)
    ctx.out.append(f"static const char *const {n}_text[] = {{\n  {body}}};")
    ctx.out.append(f"static const ArcStrings {n} = {{{len(ids)}, {n}_text}};")


CONVERTERS = {"palette": conv_palette, "sprite": conv_sprite, "tilemap": conv_tilemap, "font": conv_font,
              "sample": conv_sample, "song": conv_song, "strings": conv_strings}


def build(game_dir, out_path):
    manifest = os.path.join(game_dir, "assets.json")
    ctx = Ctx(game_dir)
    entries = json.load(open(manifest, encoding="utf-8"))
    # palettes first: sprites are matched against them
    for a in sorted(entries, key=lambda e: e["type"] != "palette"):
        if a["type"] not in CONVERTERS:
            die(f"unknown asset type {a['type']!r}")
        ctx.out.append(f"\n// {a['type']} {a['name']}" + (f" <- {a['file']}" if "file" in a else ""))
        CONVERTERS[a["type"]](ctx, a)
    text = ("// Generated by sdk/tools/arcasset.py from assets.json. Do not edit.\n#pragma once\n"
            "#include <arclet/system_api.h>\n" + "\n".join(ctx.out) + "\n")
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    if not os.path.exists(out_path) or open(out_path, encoding="utf-8").read() != text:
        open(out_path, "w", encoding="utf-8").write(text)
    print(f"arcasset: {out_path}: {len(entries)} assets, {len(WARNINGS)} warning(s)")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    build(sys.argv[1], sys.argv[2])
