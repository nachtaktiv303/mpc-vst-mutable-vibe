#!/usr/bin/env python3
"""Rough offline preview of a Plugin Skins folder (layout/colours only; the MPC draws text with its own font)."""
import json, sys, os
from PIL import Image, ImageDraw, ImageFont

def font(h, bold=False):
    for p in ("/System/Library/Fonts/Supplemental/Arial Narrow Bold.ttf" if bold else "/System/Library/Fonts/Supplemental/Arial Narrow.ttf",
              "/System/Library/Fonts/Helvetica.ttc"):
        if os.path.exists(p):
            return ImageFont.truetype(p, int(h))
    return ImageFont.load_default()

def col(s):
    s = s.lstrip("#")
    if len(s) == 6: s = "ff" + s
    a = int(s[0:2], 16); return (int(s[2:4], 16), int(s[4:6], 16), int(s[6:8], 16), a)

def main(folder, outdir):
    t = json.load(open(os.path.join(folder, "TUI.json")))["pageData"]
    defs = {d["key"]: d["value"] for d in t["componentDefinitions"]["localComponentDefinitions"]}
    repl = {d["key"]: d["value"] for d in t["replacementStrings"]}
    os.makedirs(outdir, exist_ok=True)
    for ti, tab in enumerate(t["tabs"]):
        im = Image.new("RGBA", (1280, 628), col(tab["componentDefinition"]["backgroundData"]["unfocussed"]["colour"]))
        d = ImageDraw.Draw(im)
        def draw_children(children, ox, oy, param=None):
            for c in children:
                cd = c["componentData"]; typ = cd["type"]; data = cd["data"]
                x, y, w, h = [int(v) for v in c["bounds"]["bounds"].split()]
                x += ox; y += oy
                if c["bounds"]["whenVisible"] == "WhenFocussed": continue
                remap = {m["key"]: m["value"] for m in c["handle remapping"]["map"]}
                p = remap.get("Data", param)
                if typ in defs:
                    draw_children(defs[typ]["componentsData"], x, y, p); continue
                if typ == "Image":
                    img = Image.open(os.path.join(folder, data["image"])).convert("RGBA")
                    if img.size != (w, h): img = img.resize((w, h))
                    im.alpha_composite(img, (x, y))
                elif typ == "Knob" and data.get("knobType") == "FilmStrip":
                    s = Image.open(os.path.join(folder, data["filmStrip"])).convert("RGBA")
                    fw = s.size[0]; fh = s.size[1] // data["numFrames"]; f = data["numFrames"] // 2
                    im.alpha_composite(s.crop((0, f * fh, fw, (f + 1) * fh)), (x, y))
                elif typ == "Button":
                    s = Image.open(os.path.join(folder, data["onImage"] if data["buttonId"] == 0 else data["offImage"])).convert("RGBA")
                    im.alpha_composite(s, (x + (w - s.size[0]) // 2, y + (h - s.size[1]) // 2))
                elif typ == "Label":
                    ts = data["textStyle"]; ht = ts["font"]["height"]
                    if data["type"] == "Text": txt = data["text"]
                    elif data["type"] == "Name": txt = cname.get(p, p or "")
                    else:
                        ch = repl.get(p); txt = ch[0] if ch else "50%"
                    if ts["case"] == "Upper Case": txt = txt.upper()
                    f = font(ht * 0.92, ts["font"]["style"] != "Regular")
                    tw = d.textlength(txt, font=f)
                    j = ts["justification"]
                    tx = x + (w - tw) / 2 if "horizontallyCentred" in j else (x + w - tw if "right" in j else x)
                    ty = y + (h - ht) / 2 if "verticallyCentred" in j else y
                    d.text((tx, ty), txt, font=f, fill=col(ts["colour"]))
        # names from the tab entries
        cname = {}
        for c in tab["componentDefinition"]["componentsData"]:
            for m in c["handle remapping"]["map"]:
                cname[m["value"]] = c["componentData"]["name"]
        draw_children(tab["componentDefinition"]["componentsData"], 0, 0)
        im.convert("RGB").save(os.path.join(outdir, "tab%d_%s.png" % (ti, tab["tabName"].replace("/", "-").replace(" ", "_"))))
    print("preview in", outdir)
main(sys.argv[1], sys.argv[2])
