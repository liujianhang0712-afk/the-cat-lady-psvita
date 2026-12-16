#!/usr/bin/env python3
"""Extract a .vpk into a Vita3K ux0/app/<TITLE_ID>/ install tree.

Vita3K's own VPK installer requires GUI interaction, so for automated
verification we reproduce what the installer does: unpack eboot.bin and the
sce_sys metadata into the application directory the emulator launches from.

Usage: python deploy_vpk.py <vpk> <title_id>
"""
import os
import sys
import zipfile


def main():
    vpk = sys.argv[1]
    title_id = sys.argv[2]

    appdata = os.environ.get("APPDATA")
    if not appdata:
        raise SystemExit("APPDATA not set")
    dst = os.path.join(appdata, "Vita3K", "Vita3K", "ux0", "app", title_id)
    os.makedirs(dst, exist_ok=True)

    wanted = ["eboot.bin", "sce_sys/param.sfo", "sce_sys/icon0.png",
              "sce_sys/pic0.png", "sce_sys/startup.png",
              "sce_sys/livearea/contents/template.xml"]

    with zipfile.ZipFile(vpk) as z:
        names = set(z.namelist())
        for name in wanted:
            if name not in names:
                print("  skip (absent):", name)
                continue
            data = z.read(name)
            out = os.path.join(dst, name.replace("/", os.sep))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(data)
            print("  %-46s %9d bytes" % (name, len(data)))

    print()
    print("deployed to:", dst)


if __name__ == "__main__":
    main()
