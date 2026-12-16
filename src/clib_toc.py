#!/usr/bin/env python3
"""Enumerate the AGS MultiFileLib (CLIB) TOC - read-only.

Faithful re-implementation of the reader side of
deps/ags-3.6.3/Common/data/multifilelib.cpp:
  - MFLUtil::ReadSigsAndVersion  (head sig, or TailSig + abs offset for EXEs)
  - MFLUtil::ReadV21             (encrypted TOC, versions 11/15/20/21)
  - MFLUtil::ReadV30             (unencrypted TOC, version 30)
  - MFLUtil::GetNextPseudoRand / ReadEnc{Array,Int8,Int32,String}

Usage: python clib_toc.py <file> [--limit N] [--list-all]
"""
import struct
import sys
import os

HEAD_SIG = b"CLIB\x1a"
HEAD_SIG_MIN = b"CLIB"
TAIL_SIG = b"CLIB\x01\x02\x03\x04SIGE"
ENCRYPTION_RAND_SEED = 9338638
MAX_DATA_FILE_LEN = 40
MAX_ASSET_FILE_LEN = 40


class Stream:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.size = os.path.getsize(path)

    def close(self):
        self.f.close()

    def seek(self, off, whence=0):
        if whence == 0:
            self.f.seek(off)
        elif whence == 2:
            self.f.seek(self.size + off)
        return self.f.tell()

    def pos(self):
        return self.f.tell()

    def read(self, n):
        return self.f.read(n)

    def i8(self):
        b = self.f.read(1)
        return struct.unpack("<b", b)[0] if b else None

    def i32(self):
        b = self.f.read(4)
        return struct.unpack("<i", b)[0] if len(b) == 4 else None


def next_pseudo_rand(rv):
    """MFLUtil::GetNextPseudoRand -- int32 wraparound then >>16 & 0x7fff."""
    rv = (rv * 214013 + 2531011) & 0xFFFFFFFF
    if rv >= 0x80000000:
        rv -= 0x100000000
    return rv, ((rv >> 16) & 0x7FFF)


def read_enc_int32(s, rv):
    raw = s.read(4)
    out = bytearray()
    for b in raw:
        rv, r = next_pseudo_rand(rv)
        out.append((b - r) & 0xFF)
    val = struct.unpack("<i", bytes(out))[0]
    return val, rv


def read_enc_int8(s, rv):
    b = s.read(1)
    if not b:
        return None, rv
    rv, r = next_pseudo_rand(rv)
    return (b[0] - r) & 0xFF, rv


def read_enc_string(s, rv, max_len):
    out = bytearray()
    for _ in range(max_len):
        c = s.read(1)
        if not c:
            break
        rv, r = next_pseudo_rand(rv)
        ch = (c[0] - r) & 0xFF
        if ch == 0:
            return bytes(out), rv
        out.append(ch)
    return bytes(out), rv


def read_sigs_and_version(s):
    """Returns (version, abs_offset), stream positioned after head sig."""
    abs_offset = 0
    head = s.read(5)
    if not (head == HEAD_SIG or (len(head) >= 4 and head[:4] == HEAD_SIG_MIN)):
        s.seek(-len(TAIL_SIG), 2)
        tail_abs_offset = s.pos()
        if s.read(len(TAIL_SIG)) != TAIL_SIG:
            raise RuntimeError("no CLIB signature (head or tail)")
        s.seek(tail_abs_offset - 8)
        raw8 = s.read(8)
        off64 = struct.unpack("<q", raw8)[0]
        off32 = struct.unpack("<i", raw8[4:8])[0]
        got = None
        for cand in (off64, off32):
            if 0 < cand < tail_abs_offset - len(HEAD_SIG):
                s.seek(cand)
                if s.read(5) == HEAD_SIG:
                    got = cand
                    break
        if got is None:
            raise RuntimeError("no CLIB header at candidate offsets")
        abs_offset = got
        s.seek(abs_offset + len(HEAD_SIG))
    return s.i8(), abs_offset


def read_multi_file_lib(s, lib_version):
    """MFLUtil::ReadMultiFileLib: consume the is_base byte, dispatch by version.

    Upstream returns kMFLErrNoLibBase when this byte is not 0, i.e. the file is
    part of a chain but is not the first part.
    """
    is_base = s.i8()
    if is_base != 0:
        raise RuntimeError(
            f"not the base/head data file of the chain (is_base={is_base})")
    if lib_version >= 30:
        return read_v30(s)
    if lib_version >= 21:
        return read_v21(s)
    raise RuntimeError(f"no reader for MFL version {lib_version}")


def read_v21(s):
    """MFLUtil::ReadV21 -- returns (lib_file_names, asset_infos).

    Caller must already have consumed the version byte and the is_base byte
    (see read_multi_file_lib).
    """
    raw = s.read(4)
    rv = struct.unpack("<i", raw)[0] + ENCRYPTION_RAND_SEED
    rv &= 0xFFFFFFFF
    if rv >= 0x80000000:
        rv -= 0x100000000

    mf_count, rv = read_enc_int32(s, rv)
    lib_names = []
    for _ in range(max(mf_count, 0)):
        nm, rv = read_enc_string(s, rv, MAX_DATA_FILE_LEN)
        lib_names.append(nm)

    asset_count, rv = read_enc_int32(s, rv)
    assets = []
    for _ in range(max(asset_count, 0)):
        nm, rv = read_enc_string(s, rv, MAX_ASSET_FILE_LEN)
        assets.append({"name": nm, "offset": 0, "size": 0, "lib_uid": 0})
    for a in assets:
        a["offset"], rv = read_enc_int32(s, rv)
    for a in assets:
        a["size"], rv = read_enc_int32(s, rv)
    for a in assets:
        a["lib_uid"], rv = read_enc_int8(s, rv)
    return lib_names, assets


def read_v30(s):
    """MFLUtil::ReadV30 -- unencrypted TOC."""
    s.i32()  # reserved options
    mf_count = s.i32()
    lib_names = []
    for _ in range(max(mf_count or 0, 0)):
        raw = bytearray()
        for _ in range(MAX_DATA_FILE_LEN):
            c = s.read(1)
            if not c or c[0] == 0:
                break
            raw.append(c[0])
        lib_names.append(bytes(raw))
    asset_count = s.i32()
    assets = [{"name": b"", "offset": 0, "size": 0, "lib_uid": 0}
              for _ in range(max(asset_count or 0, 0))]
    for a in assets:
        raw = bytearray()
        for _ in range(MAX_ASSET_FILE_LEN):
            c = s.read(1)
            if not c or c[0] == 0:
                break
            raw.append(c[0])
        a["name"] = bytes(raw)
    for a in assets:
        a["offset"] = s.i32()
    for a in assets:
        a["size"] = s.i32()
    for a in assets:
        a["lib_uid"] = s.i32()
    return lib_names, assets


def main():
    path = sys.argv[1]
    limit = 60
    if "--limit" in sys.argv:
        limit = int(sys.argv[sys.argv.index("--limit") + 1])

    s = Stream(path)
    ver, abs_off = read_sigs_and_version(s)
    print(f"file         : {path}")
    print(f"size         : {s.size:,} bytes")
    print(f"mfl version  : {ver}")
    print(f"lib offset   : {abs_off:,}")

    if ver in (11, 15, 20, 21) or ver >= 30:
        lib_names, assets = read_multi_file_lib(s, ver)
    else:
        print(f"(no TOC reader implemented for version {ver})")
        return

    print(f"library parts: {len(lib_names)}")
    for n in lib_names:
        print(f"   part: {n!r}")
    print(f"assets       : {len(assets)}")
    total = 0
    for a in assets[:limit]:
        total += a["size"] or 0
        nm = a["name"]
        try:
            disp = nm.decode("ascii")
        except Exception:
            disp = nm.hex()
        print(f"   {disp:36s} size={a['size']:>14,}  off={a['offset']:,}  lib={a['lib_uid']}")
    if len(assets) > limit:
        print(f"   ... {len(assets)-limit} more")
    s.close()


if __name__ == "__main__":
    main()
