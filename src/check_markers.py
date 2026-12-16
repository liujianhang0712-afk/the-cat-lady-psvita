#!/usr/bin/env python3
"""Check whether specific strings made it into the AGS Vita build artifacts.

The Vita SELF (eboot.bin) is compressed/encrypted, so searching it for strings is
meaningless. The intermediate ELF (build/ags-vita/ags) and the VELF are what we
must inspect: if a marker string is absent there, the code that emits it was
either not compiled in or was optimised away.
"""
import os
import sys

MARKERS = [
    b"RAW: about to call engine_init_fonts",
    b"assetpaths: all libraries registered",
    b"init: engine_init_fonts",
    b"engine_init_backend: complete",
]

TARGETS = [
    r"P:\build\ags-vita\ags",
    r"P:\build\pkg\ags.velf",
    r"P:\build\pkg\eboot.bin",
]


def check(path):
    if not os.path.exists(path):
        print(f"{path}: MISSING")
        return
    data = open(path, "rb").read()
    print(f"{path}  ({len(data):,} bytes)")
    for m in MARKERS:
        found = m in data
        print(f"    {'FOUND  ' if found else 'missing'}  {m.decode(errors='replace')}")
    print()


def main():
    for t in TARGETS:
        check(t)
    print("NOTE: eboot.bin is a compressed+encrypted SELF, so 'missing' there")
    print("      is expected and not meaningful. Judge by the ELF/VELF only.")


if __name__ == "__main__":
    main()
