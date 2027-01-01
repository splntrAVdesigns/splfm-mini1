#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 SPLNTR (splntrAVdesigns)
# Copyright (C) 2026 Charles Vestal (fm1-base's tools/gen_font.py, whose TTF rendering this follows)
"""SPLFM's fonts, crisper on the FM-1's 240 x 240 panel: fm1.toml gen = ["tools/gen_font_crisp.py {gen}"].

fm1-base's gen_font.py has already written {gen}/felucca_font.h (the Barlow set) when this runs; this writes it again
with the same faces, sizes, metrics and glyph ranges (every layout stays where it is), and two changes:

- each glyph's coverage is lifted by a gamma before it is cut to 16 steps (STEMS below). A 12 px face rendered plainly
  is mostly half-lit edge pixels (73 % of XS's lit pixels), which the panel shows as grey fuzz around thin strokes;
  lifted, the strokes read solid and the edges stay smooth.
- the space is a pixel wider in the small faces (SPACE below): at 2 px, "AMP ENVELOPE" read as one word.
- the two smallest faces (T, XS) are drawn from Barlow Bold instead of SemiBold (FACE below), with SemiBold's line
  metrics, so nothing moves: the advances are the same, and the stems go from about 1.4 px to 1.7 px wide, so fewer
  of them fall across two half-lit columns. The faintest edge pixels (under FLOOR) are dropped too: on the panel they
  read as a grey haze around each letter.

Everything else (the header's format, font_full / font_trim / font_pack) is gen_font.py's own: this loads it and calls
its main() with the rendering replaced. build.py hands those three settings to gen_font.py but not to an app's
generators, so this reads them from fm1.toml itself. X0X_FONTSET=terminus (or another set) still picks a set; only the Barlow faces are
lifted (a pixel font's pixels are all full already)."""
import importlib.util
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
GEN_FONT = HERE.parents[2] / "base" / "tools" / "gen_font.py"

# the gamma on each face's coverage (1: as rendered; lower: more of each edge pixel lit), by (file, px)
STEMS = {
    ("BarlowSemiCondensed-SemiBold.ttf", 10): 0.55,   # T: footers
    ("BarlowSemiCondensed-SemiBold.ttf", 12): 0.55,   # XS: labels, units, hints (most of the text on every page)
    ("BarlowSemiCondensed-Medium.ttf", 15): 0.60,     # S: body
    ("BarlowSemiCondensed-Bold.ttf", 15): 0.60,       # B: values, headers
    ("BarlowSemiCondensed-SemiBold.ttf", 23): 0.75,   # M
    ("BarlowSemiCondensed-Bold.ttf", 31): 0.75,       # L: the sound's name
}
# the face drawn in place of a role's own (its metrics are still the role's own), by (file, px)
FACE = {
    ("BarlowSemiCondensed-SemiBold.ttf", 10): "BarlowSemiCondensed-Bold.ttf",
    ("BarlowSemiCondensed-SemiBold.ttf", 12): "BarlowSemiCondensed-Bold.ttf",
}
# coverage under this (0..1) is dropped before the gamma, by (file, px)
FLOOR = {
    ("BarlowSemiCondensed-SemiBold.ttf", 10): 0.10,
    ("BarlowSemiCondensed-SemiBold.ttf", 12): 0.10,
    ("BarlowSemiCondensed-Medium.ttf", 15): 0.06,
    ("BarlowSemiCondensed-Bold.ttf", 15): 0.06,
}
# extra pixels on the space's advance, by (file, px)
SPACE = {
    ("BarlowSemiCondensed-SemiBold.ttf", 10): 1,
    ("BarlowSemiCondensed-SemiBold.ttf", 12): 1,
    ("BarlowSemiCondensed-Medium.ttf", 15): 1,
    ("BarlowSemiCondensed-Bold.ttf", 15): 1,
}


def load_gen_font():
    spec = importlib.util.spec_from_file_location("gen_font", GEN_FONT)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def crisp_render(gf):
    Image, ImageDraw, ImageFont, features = gf.Image, gf.ImageDraw, gf.ImageFont, gf.features
    base_render = gf.render

    def render(ttf, px, scale, pixel, first, last):
        key = (ttf.partition("@")[0], px)
        gamma, extra = STEMS.get(key), SPACE.get(key, 0)
        if ttf.endswith(".bdf") or pixel or gamma is None:
            return base_render(ttf, px, scale, pixel, first, last)
        # gen_font.py's TTF path (render), with the coverage lifted before it is cut to 0..15
        own = ImageFont.truetype(str(gf.font_path(ttf)), px)              # the role's face: its line metrics
        font = ImageFont.truetype(str(gf.font_path(FACE.get(key, ttf))), px) if key in FACE else own
        feats = ["tnum"]
        if not features.check("raqm"):
            raise SystemExit("gen_font_crisp: Pillow has no raqm for the tabular figures (see gen_font.py)")
        asc, desc = own.getmetrics()
        top = max(0, own.getbbox("A8|(", features=feats)[1] - 1)
        h = asc + desc - top
        lo = FLOOR.get(key, 0.0)
        lut = [min(15, int(round(15.0 * max(0.0, (v / 255.0 - lo) / (1.0 - lo)) ** gamma))) if v else 0
               for v in range(256)]
        glyphs = []
        for c in range(first, last + 1):
            ch = chr(c)
            adv = int(round(font.getlength(ch, features=feats))) + (extra if ch == " " else 0)
            bw = adv + 2 * gf.PAD
            img = Image.new("L", (bw, asc + desc), 0)
            ImageDraw.Draw(img).text((gf.PAD, 0), ch, font=font, fill=255, features=feats)
            img = img.crop((0, top, bw, top + h))
            glyphs.append((adv * scale, bw * scale, gf.upscale([lut[v] for v in img.tobytes()], bw, h, scale)))
        return h * scale, glyphs

    return render


def font_env():
    """fm1.toml's font settings, as build.py gives them to gen_font.py"""
    import tomllib
    conf = tomllib.loads((HERE.parents[1] / "fm1.toml").read_text())
    os.environ["FM1_FONT_FULL"] = " ".join(conf.get("font_full", []))
    os.environ["FM1_FONT_TRIM"] = "1" if conf.get("font_trim") else ""
    os.environ["FM1_FONT_PACK"] = "1" if conf.get("font_pack") else ""


def main(gen_dir):
    font_env()
    gf = load_gen_font()
    gf.render = crisp_render(gf)
    gf.FONTSET = gf.FONTSET + " (SPLFM crisp: tools/gen_font_crisp.py)"
    gf.main(str(Path(gen_dir) / "felucca_font.h"))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen_font_crisp.py GEN_DIR")
    main(sys.argv[1])
