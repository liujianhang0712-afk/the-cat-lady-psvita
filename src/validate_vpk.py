#!/usr/bin/env python3
"""Validate a PS Vita .vpk the way the installer/系统 does, before shipping.

Checks performed:
  * ZIP container integrity.
  * Required members present (eboot.bin, sce_sys/param.sfo).
  * eboot.bin has the SELF magic "SCE\\0".
  * param.sfo is a real PSF (magic 0x46535000) and reports key fields.
  * Every PNG in sce_sys/ decodes with the PNG signature and uses an 8-bit
    palette (colour type 3), which is what the Vita requires for LiveArea art.
    A non-8-bit/非索引 PNG is exactly what produces install error 0x8010113D.
  * LiveArea image dimensions match the documented requirements.

Usage: python validate_vpk.py <path-to-vpk>
"""
import struct
import sys
import zipfile

REQUIRED = ["eboot.bin", "sce_sys/param.sfo"]

# Documented LiveArea geometry (Hammerill's livearea-specs).
PNG_SPECS = {
    "sce_sys/icon0.png": (128, 128),
    "sce_sys/pic0.png": (960, 544),
    "sce_sys/livearea/contents/bg0.png": (840, 500),
    "sce_sys/livearea/contents/startup.png": (280, 158),
}


def png_header(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    w = struct.unpack(">I", data[16:20])[0]
    h = struct.unpack(">I", data[20:24])[0]
    bit_depth = data[24]
    color_type = data[25]
    return w, h, bit_depth, color_type


def read_sfo_fields(data):
    magic, version, key_tbl, data_tbl, count = struct.unpack("<IIIII", data[:20])
    if magic != 0x46535000:
        raise ValueError("bad PSF magic %#x" % magic)
    out = {}
    for i in range(count):
        off = 20 + i * 16
        koff, fmt, length, max_len, doff = struct.unpack("<HHIII", data[off:off + 16])
        ks = key_tbl + koff
        ke = data.index(b"\x00", ks)
        key = data[ks:ke].decode("ascii", "replace")
        ds = data_tbl + doff
        raw = data[ds:ds + max_len]
        if fmt == 0x0404:
            out[key] = struct.unpack("<I", raw[:4])[0]
        else:
            out[key] = raw[:length].split(b"\x00")[0].decode("utf-8", "replace")
    return out


def main():
    path = sys.argv[1]
    problems = []
    print("VPK:", path)
    print()

    with zipfile.ZipFile(path) as z:
        bad = z.testzip()
        print("ZIP integrity      :", "OK" if bad is None else "CORRUPT at %s" % bad)
        if bad is not None:
            problems.append("corrupt zip member")

        names = set(z.namelist())
        print()
        print("Members:")
        for i in z.infolist():
            print("  %-46s %9d B" % (i.filename, i.file_size))

        missing = [r for r in REQUIRED if r not in names]
        if missing:
            problems.append("missing required members: %s" % missing)

        # ---- eboot ----
        if "eboot.bin" in names:
            e = z.read("eboot.bin")
            ok = e[:4] == b"SCE\x00"
            print()
            print("eboot.bin magic    :", e[:4], "OK" if ok else "!! expected SCE\\0")
            if not ok:
                problems.append("eboot.bin is not a SELF")

        # ---- param.sfo ----
        if "sce_sys/param.sfo" in names:
            try:
                f = read_sfo_fields(z.read("sce_sys/param.sfo"))
                print("param.sfo          : PSF OK")
                for k in ("TITLE", "TITLE_ID", "CATEGORY", "APP_VER",
                          "ATTRIBUTE2", "PARENTAL_LEVEL"):
                    if k in f:
                        print("   %-16s = %r" % (k, f[k]))
            except Exception as exc:
                problems.append("param.sfo unreadable: %s" % exc)

        # ---- LiveArea PNGs ----
        print()
        print("LiveArea images:")
        for name, (ew, eh) in PNG_SPECS.items():
            if name not in names:
                print("  %-42s MISSING" % name)
                problems.append("missing %s" % name)
                continue
            hdr = png_header(z.read(name))
            if hdr is None:
                print("  %-42s !! not a PNG" % name)
                problems.append("%s not a PNG" % name)
                continue
            w, h, bd, ct = hdr
            size_ok = (w, h) == (ew, eh)
            indexed = (ct == 3 and bd == 8)
            status = "OK" if (size_ok and indexed) else "FAIL"
            print("  %-42s %dx%d bit=%d type=%d  %s" % (name, w, h, bd, ct, status))
            if not size_ok:
                problems.append("%s is %dx%d, expected %dx%d" % (name, w, h, ew, eh))
            if not indexed:
                problems.append("%s is not 8-bit indexed (this causes 0x8010113D)" % name)

        # Any extra PNG not covered by the spec table
        for name in names:
            if name.endswith(".png") and name not in PNG_SPECS:
                hdr = png_header(z.read(name))
                if hdr and not (hdr[3] == 3 and hdr[2] == 8):
                    problems.append("%s (unlisted) is not 8-bit indexed" % name)

    print()
    if problems:
        print("RESULT: PROBLEMS FOUND (%d)" % len(problems))
        for p in problems:
            print("  -", p)
        return 1
    print("RESULT: ALL CHECKS PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
