#!/usr/bin/env python3
"""Standalone param.sfo reader for PS Vita, following the PSF container spec.

PSF layout (all little-endian):
  header : magic "\\0PSF" (u32), version (u32), key_table_off (u32),
           data_table_off (u32), entry_count (u32)
  index  : entry_count x 16 bytes
             u16 key_offset   -- RELATIVE to key_table_off
             u16 fmt          -- 0x0204 = UTF-8, 0x0404 = uint32
             u32 len          -- actual data length
             u32 max_len      -- field capacity
             u32 data_offset  -- RELATIVE to data_table_off

Earlier ad-hoc parsers of this project got the offsets wrong; this one is the
reference implementation used for verification.
"""
import struct
import sys

FMT_UTF8 = 0x0204
FMT_INT32 = 0x0404


def read_sfo(path):
    data = open(path, "rb").read()
    magic, version, key_tbl, data_tbl, count = struct.unpack("<IIIII", data[:20])
    if magic != 0x46535000:
        raise ValueError("not a PSF file (bad magic %#x)" % magic)

    out = {}
    for i in range(count):
        off = 20 + i * 16
        koff, fmt, length, max_len, doff = struct.unpack("<HHIII", data[off:off + 16])
        ks = key_tbl + koff
        ke = data.index(b"\x00", ks)
        key = data[ks:ke].decode("ascii", "replace")
        ds = data_tbl + doff
        raw = data[ds:ds + max_len]
        if fmt == FMT_INT32:
            val = struct.unpack("<I", raw[:4])[0]
        elif fmt == FMT_UTF8:
            val = raw[:length].split(b"\x00")[0].decode("utf-8", "replace")
        else:
            val = raw[:length]
        out[key] = (fmt, val)
    return out


def main():
    path = sys.argv[1]
    fields = read_sfo(path)
    print("param.sfo:", path)
    print("entries  :", len(fields))
    print()
    expected = [
        "TITLE", "TITLE_ID", "STITLE", "CATEGORY", "APP_VER", "VERSION",
        "ATTRIBUTE", "ATTRIBUTE2", "ATTRIBUTE_MINOR", "BOOT_FILE",
        "EBOOT_APP_MEMSIZE", "EBOOT_PHY_MEMSIZE",
        "PSP2_SYSTEM_VER", "PSP2_DISP_VER", "PARENTAL_LEVEL", "LAREA_TYPE",
    ]
    for key in expected:
        if key in fields:
            fmt, val = fields[key]
            kind = "INT32" if fmt == FMT_INT32 else "UTF8"
            print("  %-20s %-6s = %r" % (key, kind, val))
        else:
            print("  %-20s (absent)" % key)

    print()
    for key in sorted(fields):
        if key not in expected:
            fmt, val = fields[key]
            print("  %-20s = %r" % (key, val))


if __name__ == "__main__":
    main()
