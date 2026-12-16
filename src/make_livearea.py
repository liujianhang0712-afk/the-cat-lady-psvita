#!/usr/bin/env python3
"""Generate PS Vita LiveArea assets in the exact formats the system accepts.

WHY THIS EXISTS
---------------
Installing a VPK whose LiveArea images are the wrong PNG flavour fails at ~99%
with error 0x8010113D. That code means "LiveArea images were not prepared the
way the Vita requires" - see:
  https://gist.github.com/devnoname120/a565bea1b7f38393f220ec34f82ed6ba
  https://github.com/Hammerill/livearea-specs

The Vita does NOT accept generic 32-bit RGBA PNGs (what System.Drawing and most
image editors emit by default). Requirements per Hammerill's specs:

  icon0.png            128x128   no alpha channel, 8-bit
  pic0.png             960x544   STRICTLY 256-colour indexed palette
  bg0.png              840x500   indexed, few colours
  startup.png          280x158   indexed; only image allowed to have alpha

Design rule followed here: emit 8-bit *palette* (colour type 3) PNGs, keep
icon0 opaque, and allow transparency only in startup.png. pic0 gets an explicit
256-entry palette, which the specs say is required for that file specifically.
"""
import os
import sys

from PIL import Image

# The game's own palette mood: near-black backgrounds with warm off-white text.
BG = (14, 14, 18)
FG = (232, 226, 214)
ACCENT = (170, 40, 40)


def _load_font(size):
    """Get a usable TrueType font, falling back to Pillow's bitmap default."""
    from PIL import ImageFont
    candidates = [
        r"C:\Windows\Fonts\arialbd.ttf",
        r"C:\Windows\Fonts\arial.ttf",
        r"C:\Windows\Fonts\segoeuib.ttf",
        r"C:\Windows\Fonts\segoeui.ttf",
    ]
    for c in candidates:
        if os.path.exists(c):
            try:
                return ImageFont.truetype(c, size)
            except Exception:
                continue
    return ImageFont.load_default()


def _center_text(draw, box_w, box_h, text, font, fill):
    bbox = draw.textbbox((0, 0), text, font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    draw.text(((box_w - tw) / 2 - bbox[0], (box_h - th) / 2 - bbox[1]),
              text, font=font, fill=fill)


def to_indexed(img, colors, force_full_palette=False):
    """Convert to an 8-bit palette image the Vita accepts."""
    # Flatten onto an opaque background first so no stray alpha survives.
    if img.mode in ("RGBA", "LA", "P"):
        rgba = img.convert("RGBA")
        flat = Image.new("RGB", rgba.size, BG)
        flat.paste(rgba, mask=rgba.split()[-1])
        img = flat
    else:
        img = img.convert("RGB")

    q = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT,
                     dither=Image.Dither.NONE)
    q = q.convert("P")

    if force_full_palette:
        # pic0.png must advertise a full 256-entry palette.
        pal = q.getpalette() or []
        pal = (pal + [0, 0, 0] * 256)[:256 * 3]
        q.putpalette(pal)

    return q


def save_png(img, path):
    img.save(path, format="PNG", optimize=True)


def make_icon(path):
    """128x128, opaque, no alpha channel at all."""
    size = 128
    img = Image.new("RGB", (size, size), BG)
    from PIL import ImageDraw
    d = ImageDraw.Draw(img)
    # A thin accent frame, then the title over two lines.
    d.rectangle([2, 2, size - 3, size - 3], outline=ACCENT, width=2)
    f1 = _load_font(21)
    f2 = _load_font(21)
    _center_text(d, size, size - 26, "THE CAT", f1, FG)
    _center_text(d, size, size + 26, "LADY", f2, FG)
    out = to_indexed(img, 32)
    save_png(out, path)
    return out


def make_pic0(path):
    """960x544 loading picture; must be exactly 256-colour indexed."""
    w, h = 960, 544
    img = Image.new("RGB", (w, h), BG)
    from PIL import ImageDraw
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, w - 1, h - 1], outline=ACCENT, width=3)
    f_title = _load_font(64)
    f_sub = _load_font(22)
    _center_text(d, w, h - 40, "The Cat Lady", f_title, FG)
    _center_text(d, w, h + 70, "Adventure Game Studio 3.6.3", f_sub, (150, 150, 160))
    out = to_indexed(img, 256, force_full_palette=True)
    save_png(out, path)
    return out


def make_bg0(path):
    """840x500 LiveArea 'paper' background."""
    w, h = 840, 500
    img = Image.new("RGB", (w, h), BG)
    from PIL import ImageDraw
    d = ImageDraw.Draw(img)
    # Subtle vertical band so the paper is not a flat rectangle.
    for y in range(h):
        t = y / (h - 1)
        c = (int(BG[0] + (30 - BG[0]) * t),
             int(BG[1] + (28 - BG[1]) * t),
             int(BG[2] + (34 - BG[2]) * t))
        d.line([(0, y), (w, y)], fill=c)
    d.rectangle([0, 0, w - 1, h - 1], outline=ACCENT, width=2)
    out = to_indexed(img, 64)
    save_png(out, path)
    return out


def make_startup(path):
    """280x158 startup image; the ONLY asset allowed to carry alpha."""
    w, h = 280, 158
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))  # transparent
    from PIL import ImageDraw
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, w - 1, h - 1], outline=ACCENT + (255,), width=2)
    f = _load_font(30)
    _center_text(d, w, h, "The Cat Lady", f, FG + (255,))

    # Keep alpha: quantize with an alpha-aware path.
    q = img.convert("RGBA").quantize(colors=128, method=Image.Quantize.FASTOCTREE)
    save_png(q, path)
    return q


def describe(path):
    """Report the exact PNG header fields we care about."""
    import struct
    d = open(path, "rb").read(33)
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        return "not a PNG"
    w, h = struct.unpack(">I", d[16:20])[0], struct.unpack(">I", d[20:24])[0]
    bd, ct = d[24], d[25]
    ct_name = {0: "grayscale", 2: "RGB", 3: "indexed", 4: "gray+alpha",
               6: "RGBA"}.get(ct, str(ct))
    return f"{w}x{h} bit_depth={bd} color_type={ct_name}"


def main():
    sce = sys.argv[1] if len(sys.argv) > 1 else "sce_sys"
    contents = os.path.join(sce, "livearea", "contents")
    os.makedirs(contents, exist_ok=True)

    targets = [
        (os.path.join(sce, "icon0.png"), make_icon),
        (os.path.join(sce, "pic0.png"), make_pic0),
        (os.path.join(contents, "bg0.png"), make_bg0),
        (os.path.join(contents, "startup.png"), make_startup),
    ]

    print(f"Writing LiveArea assets under: {os.path.abspath(sce)}\n")
    for path, fn in targets:
        fn(path)
        print(f"  {os.path.relpath(path, sce):32s} {describe(path)}")

    # template.xml must reference bg0.png (the paper background), not pic0.png.
    tpl = os.path.join(contents, "template.xml")
    with open(tpl, "w", encoding="utf-8", newline="\n") as f:
        f.write(
            '<?xml version="1.0" encoding="utf-8"?>\n'
            '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
            '    <livearea-background>\n'
            '        <image>bg0.png</image>\n'
            '    </livearea-background>\n'
            '    <gate>\n'
            '        <startup-image>startup.png</startup-image>\n'
            '    </gate>\n'
            '</livearea>\n'
        )
    print(f"  {os.path.relpath(tpl, sce):32s} written")


if __name__ == "__main__":
    main()
