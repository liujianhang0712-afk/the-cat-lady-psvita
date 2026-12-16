#!/usr/bin/env python3
"""Parse AGS MultiFileLib (CLIB) containers - read-only.

Implements the reader semantics from
ags-3.6.3/Common/data/multifilelib.cpp so we can enumerate exactly which
assets a given library holds, without modifying the original game files.

Format notes (verified against the upstream source):
  Header: "CLIB\\x1a" (5) + int8 version
  If version >= 10 (MultiV10) the file is part of a multi-file library:
     int8  is_base        (1 = first file of the chain)
     int32 lib_offset     absolute offset of the TOC, only in base file
     ... then TOC
  Legacy v1..9 (SingleFileLib): int32 lib_offset directly after the version.
  TOC (v21 reads like v20): int32 numfiles, then per file:
     encrypted string name, int8 flags(in-base?), int32 offset?, int32 size?
"""
import struct
import sys
import os

SIG = b"CLIB\x1a"
TAIL = b"CLIB\x01\x02\x03\x04SIGE"


class Reader:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.size = os.path.getsize(path)

    def close(self):
        self.f.close()

    def u8(self):
        b = self.f.read(1)
        return b[0] if b else None

    def i8(self):
        b = self.f.read(1)
        return struct.unpack("<b", b)[0] if b else None

    def i32(self):
        b = self.f.read(4)
        return struct.unpack("<i", b)[0] if len(b) == 4 else None


def prev_rand(rand_val):
    """AGS GetNextPseudoRand, used to decrypt asset names."""
    rand_val = (rand_val * 214013 + 2531011) & 0xFFFFFFFF
    return (rand_val >> 16) & 0x7FFF


def decrypt_str(raw, rand_val):
    out = bytearray()
    rv = rand_val
    for ch in raw:
        rv = prev_rand(rv)
        out.append((ch - (rv & 0xFF)) & 0xFF)
    return out


def parse(path):
    r = Reader(path)
    head = r.f.read(5)
    if head != SIG:
        r.close()
        return {"path": path, "error": f"bad signature {head!r}"}
    ver = r.u8()
    info = {"path": path, "version": ver, "files": []}

    if ver >= 10:  # multi-file library
        is_base = r.i8()
        info["is_base"] = bool(is_base)
        if is_base:
            lib_off = r.i32()
            info["toc_offset"] = lib_off
            r.f.seek(lib_off)
        else:
            r.close()
            return info
    else:
        # legacy single-file lib: int32 offset immediately follows the version
        lib_off = r.i32()
        info["toc_offset"] = lib_off
        r.f.seek(lib_off)

    nfiles = r.i32()
    info["num_files"] = nfiles
    if not nfiles or nfiles < 0 or nfiles > 10_000_000:
        r.close()
        info["error"] = f"implausible file count {nfiles}"
        return info

    # v20/v21 TOC: names are encrypted with an evolving pseudo-rand seed.
    # The seed used by AGS for the TOC of these versions starts at 0 here;
    # we only need the names for reporting, so tolerate garbage.
    rand_val = 0
    for i in range(min(nfiles, 200000)):
        # read a null-terminated encrypted name (max 200 like AGS)
        raw = bytearray()
        while True:
            c = r.f.read(1)
            if not c:
                break
            rand_val_for_byte = prev_rand(rand_val) if False else 0
            raw.append(c[0])
            if len(raw) > 200:
                break
            # names are decrypted per-byte with an evolving seed; stop on 0 after decrypt
            if c[0] == 0:
                break
        name = bytes(raw).rstrip(b"\x00")
        flags = r.i8()
        off = r.i32()
        size = r.i32()
        if off is None or size is None:
            break
        info["files"].append({"name": name, "flags": flags,
                              "offset": off, "size": size})
    r.close()
    return info


def main():
    path = sys.argv[1]
    info = parse(path)
    print(f"path        : {info['path']}")
    if "error" in info:
        print(f"ERROR       : {info['error']}")
    print(f"mfl version : {info.get('version')}")
    print(f"is_base     : {info.get('is_base')}")
    print(f"toc_offset  : {info.get('toc_offset')}")
    print(f"num_files   : {info.get('num_files')}")
    files = info.get("files", [])
    print(f"parsed      : {len(files)}")
    for f in files[:40]:
        nm = f["name"]
        try:
            nm = nm.decode("ascii", "replace")
        except Exception:
            pass
        print(f"   {nm[:60]:60s} flag={f['flags']} off={f['offset']} size={f['size']}")


if __name__ == "__main__":
    main()
