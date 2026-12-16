#!/usr/bin/env python3
"""Read-only analysis of The Cat Lady game data.

Parses the AGS CLIB ("Crazy Library") container format used by the game's
.001/.002 asset libraries plus audio.vox / speech.vox, and reports what the
port actually has to load. Never writes to the game directory.
"""
import struct
import sys
import os

CLIB_MAGIC = b"CLIB"


def read_clib_header(path):
    """Parse a CLIB container header. Returns dict or None."""
    with open(path, "rb") as f:
        head = f.read(24)
        if len(head) < 12 or head[:4] != CLIB_MAGIC:
            return None
        # CLIB: magic(4) version(1) ...
        version = head[4]
        info = {
            "path": path,
            "version": version,
            "size": os.path.getsize(path),
        }
        return info


def guess_asset_kind(path):
    with open(path, "rb") as f:
        head = f.read(64)
    if head[:4] == CLIB_MAGIC:
        return "CLIB library"
    return "unknown"


def main():
    game_dir = sys.argv[1] if len(sys.argv) > 1 else \
        r"C:\Path\To\TheCatLady"  # pass your own installed game directory
    print(f"Game directory: {game_dir}")
    print(f"Exists: {os.path.isdir(game_dir)}")
    if not os.path.isdir(game_dir):
        return 1

    interesting = []
    total = 0
    for name in sorted(os.listdir(game_dir)):
        p = os.path.join(game_dir, name)
        if not os.path.isfile(p):
            continue
        size = os.path.getsize(p)
        total += size
        interesting.append((name, size))

    print(f"\nTotal footprint: {total/1024/1024/1024:.2f} GiB "
          f"({total} bytes) across {len(interesting)} files")
    print("\nLargest files:")
    for name, size in sorted(interesting, key=lambda x: -x[1])[:25]:
        print(f"  {name:32s} {size/1024/1024:10.1f} MiB")

    print("\nCLIB containers:")
    for name, size in interesting:
        p = os.path.join(game_dir, name)
        if open(p, "rb").read(4) == CLIB_MAGIC:
            ver = open(p, "rb").read(6)[4]
            print(f"  {name:24s} CLIB v{ver:<3d} {size/1024/1024:8.1f} MiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
