#!/usr/bin/env python3
"""mpcskin.py - hand-styled MPC skins on top of the Akai SDK's gen_ui.py.

The SDK generator gives us the hard parts for free (parameter handles, replacement strings, Q-Link rows, overlays with
their duplicate "version" keys). This script keeps all of that and swaps the look. Headings, brand and ornament are
drawn into the background pictures: the MPC did not show them as free text labels.

    python3 tools/mpcskin.py --sdk vendor/mpc-plugin-builder-sdk --params build/params.json \
        --ui ui.json --skin skin.json --out skins

Needs Pillow (draws the PNGs). The result (skins/) is committed, so the normal build does not need Pillow: the SDK
build copies a project's skins/ folder verbatim.

skin.json (all optional):
  pages      {"<page name>": [{"title": "Engine", "rows": [0], "cols": [0, 3], "style": "divider|black|outline|none"}]}
  positions  {"<page>": {"<param>": [x, y, width]}}  place a control freely instead of in its grid slot
  onlyWhen   {"<param>": {"param": "<choice param>", "from": 0, "to": 5}}  show only for that range of entries
  narrow     ["<param>"]  narrow value box for a choice
  captions   {"<param>": ["1", "2"]}  shorter switch captions
  colours, titleSize, brand, band, rails, screws, grunge, knobFilm, toggle  theme options
"""
import argparse
import json
import math
import os
import shutil
import sys
import tempfile

from PIL import Image, ImageDraw

COL = {
    "page": "ffd3d3d3", "panel_line": "ffa3a3a3",
    "title": "ffb0307f", "name": "ff1c1c1c", "small": "ff666666", "value": "ff4a4a4a",
    "seg_on": "ffb0307f", "seg_off": "ff858585", "seg_text": "ffffffff",
    "focus_bg": "26b0307f", "focus_line": "ffb0307f",
    "overlay": "ff1e1d1e",
    "seg_on_line": "ff781c54", "seg_off_line": "ff696969", "seg_on_text": "ffffffff", "seg_off_text": "ffffffff",
    "box_fill": "ffececec", "box_line": "ff8e8e8e", "box_arrow": "ff0b97a8", "fader_slot": "ff1a1a1a",
    "black_panel": "ff0d110f", "brand": "ff4d514b", "rail_top": "ffd0d2ce", "rail_bottom": "ff93968f",
}
CFG = {}   # the whole skin.json, for the theme options (knobFilm, toggle, grunge, rails, brand)
SS = 4  # supersampling for drawn images


def rgba(s):
    s = s.lstrip("#")
    if len(s) == 6:
        s = "ff" + s
    a, r, g, b = (int(s[i:i + 2], 16) for i in (0, 2, 4, 6))
    return (r, g, b, a)


# --------------------------------------------------------------------------------------------
# Images
# --------------------------------------------------------------------------------------------
KNOB = 64
KNOB_FRAMES = 100
KNOB_Y = 3


def knob_frame(t):
    n = KNOB * SS
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    c = n / 2

    def circ(r, fill, outline=None, w=0):
        d.ellipse([c - r * SS, c - r * SS, c + r * SS, c + r * SS], fill=fill, outline=outline, width=w * SS)

    circ(31.5, (14, 14, 14, 255))                    # skirt
    circ(29, (34, 34, 34, 255))                      # rim highlight
    circ(27.5, (14, 14, 14, 255))
    circ(23, (24, 24, 24, 255), (0, 0, 0, 255), 1)   # body
    ang = math.radians(-135 + 270 * t)
    x0, y0 = c + math.sin(ang) * 20 * SS, c - math.cos(ang) * 20 * SS
    x1, y1 = c + math.sin(ang) * 29.5 * SS, c - math.cos(ang) * 29.5 * SS
    d.line([x0, y0, x1, y1], fill=(255, 255, 255, 255), width=int(3 * SS))
    circ(15.5, (250, 250, 250, 255), (176, 176, 176, 255), 1)  # cap
    return im.resize((KNOB, KNOB), Image.LANCZOS)


def make_knob(path):
    film = CFG.get("knobFilm")
    if film:   # a ready-made film strip (frames stacked vertically), scaled to the slot's knob size
        src = Image.open(film["file"]).convert("RGBA")
        fs = film["frame"]
        total = src.size[1] // fs
        use = film.get("frames", total)
        strip = Image.new("RGBA", (KNOB, KNOB * use), (0, 0, 0, 0))
        for i in range(use):
            j = round(i * (total - 1) / (use - 1))
            strip.paste(src.crop((0, j * fs, fs, (j + 1) * fs)).resize((KNOB, KNOB), Image.LANCZOS), (0, i * KNOB))
        strip.save(path)
        return use
    strip = Image.new("RGBA", (KNOB, KNOB * KNOB_FRAMES), (0, 0, 0, 0))
    for i in range(KNOB_FRAMES):
        strip.paste(knob_frame(i / (KNOB_FRAMES - 1)), (0, i * KNOB))
    strip.save(path)
    return KNOB_FRAMES


FADER_W, FADER_H, FADER_FRAMES = 40, 103, 80


def fader_frame(t):
    w, h = FADER_W * SS, FADER_H * SS
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([w / 2 - 3 * SS, 6 * SS, w / 2 + 3 * SS, h - 6 * SS], radius=3 * SS, fill=rgba(COL["fader_slot"]))
    cy = (h - 14 * SS) - t * (h - 28 * SS)
    cw, ch = 17 * SS, 8 * SS
    d.rounded_rectangle([w / 2 - cw + 1, cy - ch + 2 * SS, w / 2 + cw + 1, cy + ch + 2 * SS], radius=2 * SS, fill=(0, 0, 0, 70))
    d.rounded_rectangle([w / 2 - cw, cy - ch, w / 2 + cw, cy + ch], radius=2 * SS, fill=(246, 246, 246, 255),
                        outline=(150, 150, 150, 255), width=SS)
    for dy in (-3, 3):
        d.line([w / 2 - cw + 3 * SS, cy + dy * SS, w / 2 + cw - 3 * SS, cy + dy * SS], fill=(190, 190, 190, 255), width=SS)
    d.line([w / 2 - cw + 3 * SS, cy, w / 2 + cw - 3 * SS, cy], fill=(130, 130, 130, 255), width=SS)
    return im.resize((FADER_W, FADER_H), Image.LANCZOS)


def make_fader(path):
    strip = Image.new("RGBA", (FADER_W, FADER_H * FADER_FRAMES), (0, 0, 0, 0))
    for i in range(FADER_FRAMES):
        strip.paste(fader_frame(i / (FADER_FRAMES - 1)), (0, i * FADER_H))
    strip.save(path)
    return FADER_FRAMES


SEG_H = 44
NARROW, NARROW_W = "radio9", 140
SEGMENTS = {2: (122, [15, 141]), 3: (80, [15, 99, 183]), 4: (58, [15, 77, 139, 201])}


def make_seg(path, w, on):
    im = Image.new("RGBA", (w * SS, SEG_H * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    fill = rgba(COL["seg_on"] if on else COL["seg_off"])
    line = rgba(COL["seg_on_line"] if on else COL["seg_off_line"])
    d.rounded_rectangle([SS, SS, w * SS - SS, SEG_H * SS - SS], radius=5 * SS, fill=fill, outline=line, width=SS)
    im.resize((w, SEG_H), Image.LANCZOS).save(path)


def _font(px, bold=True):
    for f in ("/System/Library/Fonts/Supplemental/Arial Narrow Bold.ttf", "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
              "/System/Library/Fonts/Helvetica.ttc"):
        if os.path.exists(f):
            from PIL import ImageFont
            return ImageFont.truetype(f, int(px))
    from PIL import ImageFont
    return ImageFont.load_default()


def make_seg_caption(path, w, on, text, size):
    """A segment button with its caption baked in, so the selected option reads without any separate label."""
    make_seg(path, w, on)
    im = Image.open(path).convert("RGBA")
    big = im.resize((w * SS, SEG_H * SS), Image.LANCZOS)
    d = ImageDraw.Draw(big)
    f = _font(size * SS)
    tw = d.textlength(text, font=f)
    d.text(((w * SS - tw) / 2, (SEG_H * SS) / 2), text, font=f, fill=rgba(COL["seg_on_text" if on else "seg_off_text"]), anchor="lm")
    big.resize((w, SEG_H), Image.LANCZOS).save(path)


TOGGLE = (84, 44)


def make_toggle(path, on):
    w, h = TOGGLE
    im = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    fill = rgba(COL["seg_on"] if on else COL["seg_off"])
    d.rounded_rectangle([SS, SS, w * SS - SS, h * SS - SS], radius=h * SS // 2, fill=fill)
    r = (h / 2 - 6) * SS
    cx = (w - h / 2) * SS if on else (h / 2) * SS
    d.ellipse([cx - r, h * SS / 2 - r, cx + r, h * SS / 2 + r], fill=(250, 250, 250, 255))
    im.resize((w, h), Image.LANCZOS).save(path)


BOX = (248, 52)


def make_box(path):
    w, h = BOX
    im = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rectangle([SS, SS, w * SS - SS, h * SS - SS], fill=rgba(COL["box_fill"]), outline=rgba(COL["box_line"]), width=SS)
    cx, cy = (w - 24) * SS, h * SS / 2
    d.polygon([(cx - 9 * SS, cy - 5 * SS), (cx + 9 * SS, cy - 5 * SS), (cx, cy + 6 * SS)], fill=rgba(COL["box_arrow"]))
    im.resize((w, h), Image.LANCZOS).save(path)


SLOT_X = [23, 343, 663, 983]
SLOT_Y = [45, 196, 346, 497]
SLOT_W, SLOT_H = 278, 107


def panel_box(rows, cols=None):
    """x y w h of a panel: whole rows, or only the slot columns in `cols` ([first, last])."""
    x0, x1 = (10, 1270) if not cols else (SLOT_X[cols[0]] - 13, SLOT_X[cols[1]] + SLOT_W + 13)
    return x0, SLOT_Y[rows[0]] - 38, x1 - x0, SLOT_Y[rows[-1]] + SLOT_H + 1 - (SLOT_Y[rows[0]] - 38)


def _grunge(size, alpha):
    g = CFG.get("grunge")
    if not g:
        return None
    im = Image.open(g).convert("RGBA").resize(size, Image.LANCZOS)
    a_ch = im.split()[3].point(lambda v: int(v * alpha))
    im.putalpha(a_ch)
    return im


def make_background(path, panels):
    im = Image.new("RGBA", (1280, 628), rgba(COL["page"]))
    gr = _grunge((1280, 628), CFG.get("grungeAlpha", 0.10))
    if gr:
        im.alpha_composite(gr)
    d = ImageDraw.Draw(im)
    line = rgba(COL["panel_line"])
    for p in panels:
        x, y, w, h = panel_box(p["rows"], p.get("cols"))
        style = p.get("style", "outline")
        if style == "black":
            d.rounded_rectangle([x, y, x + w, y + h], radius=8, fill=rgba(COL["black_panel"]))
            pg = _grunge((w, h), 0.05)
            if pg:
                im.alpha_composite(pg, (x, y))
            d = ImageDraw.Draw(im)
        elif style == "divider":   # no frame, no title underline: one thin line above the panel (not above the first one)
            if y > 8:   # with `cols`, the line covers just those columns, so neighbouring panels get a small gap
                d.line([x + 4, y + 3, x + w - 4, y + 3], fill=line, width=2)
        elif style == "outline":
            d.rectangle([x, y, x + w, y + h], outline=line, width=2)
            d.line([x + 14, y + 33, x + w - 14, y + 33], fill=line, width=1)
    band = CFG.get("band")
    if band:   # a narrow herringbone strip along the bottom: chevrons running into small diamonds, drawn here
        K = 4
        H = int(band.get("height", 15))
        ink, paper = rgba(band.get("ink", "ff1c1c1c")), rgba(band.get("paper", "ffececec"))
        strip = Image.new("RGBA", (1280 * K, H * K), paper)
        sd = ImageDraw.Draw(strip)
        period, step, depth, mid = 156, 8, 6, H / 2
        top, bot = 2.5, H - 2.5

        def diamond(cx):
            r = mid - 2
            sd.polygon([((cx - r - 1) * K, mid * K), (cx * K, (mid - r) * K), ((cx + r + 1) * K, mid * K),
                        (cx * K, (mid + r) * K)], outline=ink, fill=paper, width=int(1.3 * K))

        # anchored on the middle of the screen, so the title plate sits between two diamonds
        for n in range(-5, 6):
            centre = 640 + n * period
            for side in (-1, 1):                      # chevrons on both sides point at the middle diamond
                for d in range(12, 61, step):
                    tip = centre + side * d
                    sd.line([((tip + side * depth) * K, top * K), (tip * K, mid * K), ((tip + side * depth) * K, bot * K)],
                            fill=ink, width=int(1.6 * K), joint="curve")
            diamond(centre)
            diamond(centre + period / 2)              # the same diamond where the chevrons part
        for y0 in (0, H - 1):                       # thin rules above and below
            sd.rectangle([0, y0 * K, 1280 * K, (y0 + 1) * K], fill=ink)
        gap = band.get("titleGap")
        if gap:                                       # blank plate for the title text
            sd.rectangle([gap[0] * K, 0, gap[1] * K, H * K], fill=paper, outline=ink, width=int(1 * K))
        brand = CFG.get("brand")
        if brand and gap:
            f = _font((H - 1) * K)
            sd.text(((gap[0] + gap[1]) / 2 * K, H / 2 * K), brand.upper(), font=f, fill=ink, anchor="mm")
        im.alpha_composite(strip.resize((1280, H), Image.LANCZOS), (0, 628 - H))
    if CFG.get("rails"):   # thin brushed-silver rails top and bottom
        for (y0, y1, top) in ((0, 6, True), (606, 628, False)):
            for yy in range(y0, y1):
                t = (yy - y0) / max(1, (y1 - y0 - 1))
                c0, c1 = rgba(COL["rail_top"]), rgba(COL["rail_bottom"])
                col = tuple(int(c0[i] + (c1[i] - c0[i]) * (t if not top else 1 - t)) for i in range(3)) + (255,)
                d.line([0, yy, 1280, yy], fill=col)
    d = ImageDraw.Draw(im)
    for p in panels:
        if p.get("title"):
            x, y, _w, _h = panel_box(p["rows"], p.get("cols"))
            d.text((x + 16, y + 19), p["title"].upper(), font=_font(CFG.get("titleSize", 24)), fill=rgba(COL["title"]), anchor="lm")
    if CFG.get("brand") and not CFG.get("band"):
        d.text((36, 618), CFG["brand"].upper(), font=_font(16), fill=rgba(COL["brand"]), anchor="lm")
    if CFG.get("screws"):   # four little slotted screws in the corners (faceplate detail)
        for k, (cx, cy) in enumerate(((13, 22), (1267, 22), (14, 617), (1266, 617))):
            SSc, r = 4, 6
            tile = Image.new("RGBA", (2 * r * SSc + 8, 2 * r * SSc + 8), (0, 0, 0, 0))
            td = ImageDraw.Draw(tile)
            c0 = r * SSc + 4
            td.ellipse([c0 - r * SSc, c0 - r * SSc, c0 + r * SSc, c0 + r * SSc], fill=(60, 64, 60, 255))
            td.ellipse([c0 - r * SSc + 4, c0 - r * SSc + 4, c0 + r * SSc - 4, c0 + r * SSc - 4], fill=(190, 193, 188, 255))
            td.ellipse([c0 - r * SSc + 8, c0 - r * SSc + 8, c0 + r * SSc - 12, c0 + r * SSc - 12], fill=(216, 218, 214, 255))
            a = math.radians(35 + 55 * k)   # each screw slot sits at its own angle, like real ones
            dx, dy = math.cos(a) * (r - 1.5) * SSc, math.sin(a) * (r - 1.5) * SSc
            td.line([c0 - dx, c0 - dy, c0 + dx, c0 + dy], fill=(70, 73, 70, 255), width=2 * SSc // 2 + 2)
            tile = tile.resize((tile.width // SSc, tile.height // SSc), Image.LANCZOS)
            im.alpha_composite(tile, (cx - tile.width // 2, cy - tile.height // 2))
    im.save(path)


# --------------------------------------------------------------------------------------------
# Patching gen_ui
# --------------------------------------------------------------------------------------------
def load_gen_ui(sdk):
    sys.path.insert(0, os.path.join(sdk, "tools"))
    import gen_ui
    return gen_ui


def install(G, skin_cfg, work):
    obj, Obj, entry = G.obj, G.Obj, G.entry

    def lbl(kind, colour, height, just="left", text=None, case="Original", style="Regular"):
        pairs = [("version", 1),
                 ("textStyle", obj(("version", 1),
                                   ("font", obj(("version", 1), ("name", "Titillium Web"), ("style", style), ("height", float(height)))),
                                   ("colour", colour), ("justification", just), ("case", case))),
                 ("type", kind), ("handleName", "Data")]
        if text is not None:
            pairs.append(("text", text))
        return Obj(pairs)

    def add(children, name, type_name, data, bounds, vis="Always"):
        children.append(entry(name, type_name, data, bounds, "No", "Show", vis))

    def focus():
        return entry("focus", "Focus",
                     obj(("version", 1), ("backgroundColour", COL["focus_bg"]), ("outlineColour", COL["focus_line"]),
                         ("backgroundInset", 4.0), ("outlineThickness", 1.5)),
                     "0 0 %d %d" % (SLOT_W, SLOT_H), "No", "Show", "WhenFocussed")

    G.QLINK_PAD = 4   # tight Q-Link rectangles, so they stay clear of the panel titles
    G.focus_data = lambda accent: obj(("version", 1), ("backgroundColour", COL["focus_bg"]),
                                      ("outlineColour", COL["focus_line"]), ("backgroundInset", 4.0), ("outlineThickness", 1.5))

    # Choice knobs (a list of values on a knob) become a framed value box; the overlay stays the knob overlay because
    # the menu overlay opens empty on MPC OS 3.10.1.12.
    orig_def = G.Control.definition.fget

    def definition(self):
        if self.param is not None and self.param.name in skin_cfg.get("narrow", []):
            return NARROW
        if self.widget == "knob" and self.param is not None and self.param.is_discrete:
            return "knobUniMenu"
        return orig_def(self)
    G.Control.definition = property(definition)

    def knob_component(style, overlay_name, knob_image, frames, bipolar=False):
        if overlay_name == "menu overlay":
            ch = [focus(),
                  entry("name", "Label", lbl("Name", COL["small"], 20, "left", case="Upper Case", style="SemiBold"),
                        "15 6 248 28", "No", "Show", "Always"),
                  entry("box", "Image", obj(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", "box.png")),
                        "15 40 %d %d" % BOX, "No", "Show", "Always"),
                  entry("value", "Label", lbl("Value", COL["name"], 24, "left verticallyCentred", style="SemiBold"),
                        "25 40 190 52", "No", "Show", "Always")]
            return G.component_definition(G.control_actions("knob overlay"), ch, "00000000")
        image, n, _ = knob_image
        ch = [focus(),
              entry("knob", "Knob", G.knob_filmstrip_data(image, n), "%d %d %d %d" % ((SLOT_W - KNOB) // 2, KNOB_Y, KNOB, KNOB), "No", "Show", "Always"),
              entry("name", "Label", lbl("Name", COL["name"], 23, "horizontallyCentred", case="Upper Case", style="SemiBold"),
                    "4 %d 270 24" % (KNOB + 2), "No", "Show", "Always"),
              entry("value", "Label", lbl("Value", COL["value"], 19, "horizontallyCentred"),
                    "4 %d 270 %d" % (KNOB + 23, SLOT_H - KNOB - 23), "No", "Show", "Always")]
        return G.component_definition(G.control_actions(overlay_name), ch, "00000000")
    G.knob_component = knob_component

    def fader_component(style, overlay_name, image, frames):
        # tall fader on the left, name and value to its right (uses the whole slot height)
        ch = [focus(),
              entry("fader", "Knob", G.knob_filmstrip_data(image, frames, "Vertical"),
                    "50 2 %d %d" % (FADER_W, FADER_H), "No", "Show", "Always"),
              entry("name", "Label", lbl("Name", COL["name"], 22, "left verticallyCentred", case="Upper Case", style="SemiBold"),
                    "104 26 170 28", "No", "Show", "Always"),
              entry("value", "Label", lbl("Value", COL["value"], 19, "left verticallyCentred"),
                    "104 56 170 24", "No", "Show", "Always")]
        return G.component_definition(G.control_actions(overlay_name), ch, "00000000")
    G.fader_component = fader_component

    def radio_component(style, overlay_name, n):
        if "radio%d" % n == NARROW:   # not a switch: the value box in a narrow version (the generator knows no such widget)
            ch = [focus(),
                  entry("name", "Label", lbl("Name", COL["small"], 20, "left", case="Upper Case", style="SemiBold"),
                        "15 6 150 28", "No", "Show", "Always"),
                  entry("box", "Image", obj(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", "box_narrow.png")),
                        "15 40 %d %d" % (NARROW_W, BOX[1]), "No", "Show", "Always"),
                  entry("value", "Label", lbl("Value", COL["name"], 24, "left verticallyCentred", style="SemiBold"),
                        "25 40 %d 52" % (NARROW_W - 50), "No", "Show", "Always")]
            return G.component_definition(G.control_actions("knob overlay"), ch, "00000000")
        ch = [focus(),
              entry("name", "Label", lbl("Name", COL["small"], 20, "left", case="Upper Case", style="SemiBold"),
                    "15 6 248 28", "No", "Show", "Always")]
        return G.component_definition(G.control_actions(overlay_name, double_click=False), ch, "00000000")
    G.radio_component = radio_component

    def toggle_component(style, overlay_name):
        tg = CFG.get("toggle")
        if tg:   # one button picture, the whole slot (no name/value text)
            w, h = tg["size"]
            ch = [focus(),
                  entry("toggle", "Button", G.button_data("toggle_on.png", "toggle_off.png", 1, 1),
                        "%d %d %d %d" % ((SLOT_W - w) // 2, (SLOT_H - h) // 2, w, h), "No", "Show", "Always")]
            return G.component_definition(G.control_actions(overlay_name, double_click=False), ch, "00000000")
        ch = [focus(),
              entry("name", "Label", lbl("Name", COL["small"], 20, "left", case="Upper Case", style="SemiBold"),
                    "15 6 248 28", "No", "Show", "Always"),
              entry("toggle", "Button", G.button_data("toggle_on.png", "toggle_off.png", 1, 1),
                    "15 40 %d %d" % TOGGLE, "No", "Show", "Always"),
              entry("value", "Label", lbl("Value", COL["name"], 22, "left verticallyCentred"),
                    "110 40 160 44", "No", "Show", "Always")]
        return G.component_definition(G.control_actions(overlay_name, double_click=False), ch, "00000000")
    G.toggle_component = toggle_component

    G.overlay_component = lambda type_name, data, bg: G.component_definition(
        [], [entry("overlay", type_name, data, "0 0 1280 800", "No", "Show", "Always")], COL["overlay"], ignore_mouse=True)

    def panels_for(page):
        cfg = skin_cfg.get("pages", {}).get(page.name)
        if cfg:
            return cfg
        rows = sorted({i // 4 for i, c in enumerate(page.controls) if c.widget != "empty"})
        return [{"title": "", "rows": [r]} for r in rows]

    bg_files = {}
    all_pages = []
    orig_build_tui = G.build_tui

    def build_tui(pages, *a, **kw):
        all_pages[:] = pages
        return orig_build_tui(pages, *a, **kw)
    G.build_tui = build_tui

    orig_rects = G.qlink_rects

    def qlink_rects(page, groups="columns"):
        pos = skin_cfg.get("positions", {}).get(page.name)
        if not pos:
            return orig_rects(page, groups)
        out = []   # one rectangle per group of four, the same gap around the controls' real bounds on every side
        pad = G.QLINK_PAD
        for g in range(0, len(page.controls), 4):
            pts = [pos.get(c.param.name, [SLOT_X[i % 4], SLOT_Y[i // 4], SLOT_W])
                   for i, c in enumerate(page.controls[g:g + 4], g) if c.param is not None]
            if pts:
                x0, x1 = min(p[0] for p in pts) - pad, max(p[0] + p[2] for p in pts) + pad
                y0, y1 = min(p[1] for p in pts) - pad, max(p[1] for p in pts) + SLOT_H + pad
                out.append("%d %d %d %d" % (x0, y0, x1 - x0, y1 - y0))
        return out
    G.qlink_rects = qlink_rects

    def tab_component(page, style):
        panels = panels_for(page)
        bg = "bg_%d.png" % len(bg_files)
        bg_files[page.name] = bg
        make_background(os.path.join(work, bg), panels)
        ch = []
        entry_bg = obj(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", bg))
        ch.append(entry("background", "Image", entry_bg, "0 0 1280 628", "No", "Show", "Always"))
        for i, ctl in enumerate(page.controls):
            row, col = divmod(i, 4)
            sx, sy, sw = SLOT_X[col], SLOT_Y[row], SLOT_W
            if ctl.param is not None:   # skin.json "positions": [x, y, width] instead of the grid slot
                sx, sy, sw = skin_cfg.get("positions", {}).get(page.name, {}).get(ctl.param.name, [sx, sy, sw])
            bounds = "%d %d %d %d" % (sx, sy, sw, SLOT_H)
            invalidating = None
            if ctl.visible:
                vp, idx = ctl.visible
                invalidating = ["IndexedEnabling/%d/%d/%s" % (idx, len(vp.choices), vp.handle)]
            if ctl.widget == "empty":
                continue
            rng = skin_cfg.get("onlyWhen", {}).get(ctl.param.name) if ctl.param is not None else None
            if rng:   # shown only while another choice parameter is inside a range of its entries
                other = next(c.param for pg in all_pages for c in pg.controls if c.param is not None and c.param.name == rng["param"])
                invalidating = ["RangedEnabling/%d/%d/%d/%s" % (rng["from"], rng["to"], len(other.choices), other.handle)]
            if ctl.widget == "text":
                ch.append(entry("text %d" % i, "Label", lbl("Text", COL["name"], 26, "left", ctl.text),
                                bounds, "No", "Show", "Always", invalidating=invalidating))
                continue
            ch.append(entry(ctl.param.name, ctl.definition, obj(("version", 1), ("handleName", "Data")), bounds,
                            "Yes", "Hide", "Always", remap=[("Data", ctl.param.handle)], invalidating=invalidating))
            if ctl.definition.startswith("radio") and ctl.definition != NARROW:
                n = len(ctl.param.choices)
                width, xs = SEGMENTS[n]
                size = {2: 22, 3: 20, 4: 17}[n]
                caps = skin_cfg.get("captions", {}).get(ctl.param.name)
                if caps:   # shorter captions from skin.json get a bigger font
                    size = {2: 26, 3: 26, 4: 28}[n]
                for ci, (choice, x) in enumerate(zip(caps or ctl.param.choices, xs)):
                    on_f, off_f = "sw%d_%d_on.png" % (ctl.param.index, ci), "sw%d_%d_off.png" % (ctl.param.index, ci)
                    make_seg_caption(os.path.join(work, on_f), width, True, choice, size)
                    make_seg_caption(os.path.join(work, off_f), width, False, choice, size)
                    ch.append(entry("%s seg %d" % (ctl.param.name, ci), "Button",
                                    G.button_data(on_f, off_f, ci, n),
                                    "%d %d %d %d" % (sx + x, sy + 40, width, SEG_H),
                                    "No", "Hide" if invalidating else "Show", "Always",
                                    remap=[("Data", ctl.param.handle)], invalidating=invalidating))
        return G.component_definition([], ch, COL["page"])
    G.tab_component = tab_component

    def kit_dir_for(kit, cache_dir, out_dir):
        n_knob = make_knob(os.path.join(work, "knob.png"))
        n_fader = make_fader(os.path.join(work, "fader.png"))
        global BOX
        make_box(os.path.join(work, "box.png"))
        full, BOX = BOX, (NARROW_W, BOX[1])
        make_box(os.path.join(work, "box_narrow.png"))
        BOX = full
        for n, (w, _xs) in SEGMENTS.items():
            make_seg(os.path.join(work, "seg%d_on.png" % n), w, True)
            make_seg(os.path.join(work, "seg%d_off.png" % n), w, False)
        tg = CFG.get("toggle")
        if tg:
            for state in ("on", "off"):
                Image.open(tg[state]).convert("RGBA").resize(tuple(tg["size"]), Image.LANCZOS).save(
                    os.path.join(work, "toggle_%s.png" % state))
        else:
            make_toggle(os.path.join(work, "toggle_on.png"), True)
            make_toggle(os.path.join(work, "toggle_off.png"), False)
        a = {"knob_uni": ("knob.png", n_knob, (KNOB, KNOB)), "knob_bi": ("knob.png", n_knob, (KNOB, KNOB)),
             "fader_h_uni": ("fader.png", n_fader, (FADER_W, FADER_H)), "fader_h_bi": ("fader.png", n_fader, (FADER_W, FADER_H)),
             "toggle_on": ("toggle_on.png", 1, TOGGLE), "toggle_off": ("toggle_off.png", 1, TOGGLE)}
        for n, (w, _xs) in SEGMENTS.items():
            a["seg%d_on" % n] = ("seg%d_on.png" % n, 1, (w, SEG_H))
            a["seg%d_off" % n] = ("seg%d_off.png" % n, 1, (w, SEG_H))
        a["seg9_on"] = a["seg9_off"] = ("box_narrow.png", 1, (NARROW_W, BOX[1]))
        return work, a
    G.kit_dir_for = kit_dir_for
    return bg_files


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdk", required=True)
    ap.add_argument("--params", required=True)
    ap.add_argument("--ui", required=True)
    ap.add_argument("--skin", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args(argv)
    with open(args.skin, encoding="utf-8") as f:
        cfg = json.load(f)
    COL.update(cfg.get("colours", {}))
    base = os.path.dirname(os.path.abspath(args.skin))
    CFG.update(cfg)
    for key in ("knobFilm", "toggle"):
        if key in CFG:
            CFG[key] = dict(CFG[key])
    if "knobFilm" in CFG:
        CFG["knobFilm"]["file"] = os.path.join(base, CFG["knobFilm"]["file"])
        global KNOB
        KNOB = CFG["knobFilm"]["size"]
    if "toggle" in CFG:
        for k in ("on", "off"):
            CFG["toggle"][k] = os.path.join(base, CFG["toggle"][k])
    if "grunge" in CFG:
        CFG["grunge"] = os.path.join(base, CFG["grunge"])
    G = load_gen_ui(args.sdk)
    work = tempfile.mkdtemp(prefix="mpcskin-")
    try:
        install(G, cfg, work)
        stage = tempfile.mkdtemp(prefix="mpcskin-out-")
        G.generate(args.params, args.ui, stage, quiet=True)
        # the generator copies only kit files it knows; our backgrounds live in `work`
        for name in os.listdir(work):
            if name.startswith("bg_"):
                shutil.copy2(os.path.join(work, name), os.path.join(stage, name))
        if os.path.isdir(args.out):
            shutil.rmtree(args.out)
        shutil.copytree(stage, args.out)
        shutil.rmtree(stage)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("mpcskin: wrote", args.out, sorted(os.listdir(args.out)))


if __name__ == "__main__":
    main()
