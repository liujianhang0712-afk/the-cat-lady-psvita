"""Analyse a PS Vita core dump (.psp2dmp) with gdb.

Background
----------
When a Vita process aborts the kernel writes a core dump to ux0:data/:

    psp2core-<unixtime>-0x<PC>-<process>.psp2dmp

The file is a gzip-compressed ELF32 ARM core. It contains:
  * PROCESS_INFO / THREAD_INFO notes  - process name, eboot path, thread info
  * PT_LOAD segments                  - the *data* memory image, including the
                                        thread stack
It does NOT contain the program text (no .text segment) and, for this Vita
firmware, gdb reports "Couldn't find general-purpose registers in core file".
So the crash PC/LR cannot be read from the dump directly.

What still works
----------------
The stack IS present, so return addresses can be recovered by scanning the
stack segment for values that fall inside the ELF's .text range and resolving
them to symbols. That is what this script does, and it is enough to identify
the call chain that led to the abort.

Usage:
    python analyse_dump.py <dump.psp2dmp> [elf]

Requires arm-vita-eabi-gdb.exe to be runnable; see fix_gdb_dlls() for the DLL
problem and how it was solved.
"""

import gzip
import os
import re
import shutil
import struct
import subprocess
import sys

VITASDK_BIN = r"P:\tools\vitasdk\vitasdk\bin"
GDB = os.path.join(VITASDK_BIN, "arm-vita-eabi-gdb.exe")

# gdb.exe is built against MinGW and needs these two runtime DLLs. They are not
# shipped with VitaSDK. The copies bundled with FileZilla happen to match the
# GCC ABI gdb was built with (Git's ucrt64 copies load but fail with
# STATUS_ENTRYPOINT_NOT_FOUND, 0xC0000139, because they are a different major
# version). Verified working: GDB 15.2 starts and reads core files.
DLL_SOURCES = [
    r"C:\Program Files\FileZilla FTP Client\libgcc_s_seh-1.dll",
    r"C:\Program Files\FileZilla FTP Client\libstdc++-6.dll",
]


def fix_gdb_dlls():
    """Copy the runtime DLLs gdb needs next to it, if missing."""
    missing = []
    for src in DLL_SOURCES:
        dst = os.path.join(VITASDK_BIN, os.path.basename(src))
        if not os.path.exists(dst):
            if os.path.exists(src):
                shutil.copy2(src, dst)
            else:
                missing.append(src)
    return missing


def gdb_run(args, timeout=180):
    env = dict(os.environ)
    env["PATH"] = VITASDK_BIN + os.pathsep + env.get("PATH", "")
    try:
        p = subprocess.run([GDB, "-q", "-batch"] + args,
                           capture_output=True, text=True, timeout=timeout, env=env)
        return p.stdout + p.stderr
    except Exception as e:  # noqa: BLE001
        return "ERROR running gdb: %s" % e


def read_notes(data):
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]
    notes, loads = [], []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, p_vaddr, _pa, p_filesz = struct.unpack_from("<IIIII", data, off)
        if p_type == 4:
            pos, end = p_offset, p_offset + p_filesz
            while pos + 12 <= end:
                namesz, descsz, ntype = struct.unpack_from("<III", data, pos)
                pos += 12
                name = data[pos:pos + namesz].rstrip(b"\0").decode("ascii", "replace")
                pos += (namesz + 3) & ~3
                desc = data[pos:pos + descsz]
                pos += (descsz + 3) & ~3
                notes.append((name, ntype, desc))
        elif p_type == 1:
            loads.append((p_vaddr, p_offset, p_filesz))
    return notes, loads


def cstr(buf):
    end = buf.find(b"\0")
    if end < 0:
        end = len(buf)
    return buf[:end].decode("ascii", "replace")


def text_range(elf):
    """Return (lo, hi) of .text from readelf."""
    out = gdb_run(["-ex", "info files", elf], timeout=120)
    m = re.search(r"(0x[0-9a-f]+) - (0x[0-9a-f]+) is \.text", out)
    if not m:
        return None
    return int(m.group(1), 16), int(m.group(2), 16)


def resolve(elf, addrs):
    """Resolve a batch of addresses to symbol+offset using gdb.

    gdb emits the answer for each 'info symbol' as a single line, interleaved
    with warnings on stderr. Rather than trying to keep the two streams in
    step, run one address at a time and take the first line that looks like a
    real answer ("<symbol> + <n> in section .text" or "No symbol ...").
    """
    res = {}
    for a in addrs:
        # The ELF must be passed on the command line or gdb has no symbols to
        # look up - without it every answer is "No symbol matches".
        out = gdb_run(["-ex", "info symbol 0x%08X" % a, "-ex", "quit", elf], timeout=60)
        answer = None
        for line in out.splitlines():
            s = line.strip()
            if not s or s.startswith("warning:") or s.startswith("#0"):
                continue
            if s.startswith("This normally") or s.startswith("Register "):
                continue
            answer = s
            break
        res[a] = answer or "?"
    return res


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    elf = sys.argv[2] if len(sys.argv) > 2 else r"P:\build\ags-vita\ags"

    fix_gdb_dlls()

    with open(path, "rb") as f:
        raw = f.read()
    data = gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw

    notes, loads = read_notes(data)

    print("=" * 70)
    print("dump      : %s" % os.path.basename(path))
    print("elf       : %s" % elf)
    print("size      : %d B raw -> %d B decompressed" % (len(raw), len(data)))
    base = os.path.basename(path).split("-")
    if len(base) >= 3 and base[0] == "psp2core":
        print("filename PC: %s  (kernel-reported crash PC)" % base[2])

    # --- reliable metadata from the notes ---
    for name, ntype, desc in notes:
        if ntype in (4096, 4099):
            label = "process" if ntype == 4096 else "thread"
            print("%-10s: %s" % (label, cstr(desc[0x10:0x30])))

    # --- what the dump can and cannot give us ---
    tr = text_range(elf)
    print("\ntext range: %s" % ("0x%08X - 0x%08X" % tr if tr else "unknown"))
    text_present = tr and any(va <= tr[0] < va + fs for va, off, fs in loads)
    print("code in dump: %s" % ("YES" if text_present else
          "NO  -> registers cannot be recovered, use stack scanning"))

    if not tr:
        return 1

    # --- recover return addresses from the stack segments ---
    # Any 4-byte value inside .text is a plausible return address; the low bit
    # being set indicates ARM Thumb, which is what this build uses.
    hits = {}
    for va, off, fs in loads:
        for k in range(0, fs - 3, 4):
            v = struct.unpack_from("<I", data, off + k)[0]
            if tr[0] <= v < tr[1]:
                hits.setdefault(v, 0)
                hits[v] += 1

    print("\nstack-scan: %d distinct code addresses found" % len(hits))

    # Keep the most plausible: Thumb (odd) addresses that appear near the top of
    # a stack tend to be real return addresses.
    ordered = sorted(hits.items(), key=lambda kv: (-kv[1], kv[0]))[:40]
    addrs = [a for a, _ in ordered]
    syms = resolve(elf, addrs)

    print("\n--- candidates (address, occurrences, symbol) ---")
    for a, n in ordered:
        s = syms.get(a, "?")
        print("  0x%08X  x%-3d  %s" % (a, n, s))

    print("\nNOTE: without registers the exact faulting instruction is unknown;")
    print("      these are return addresses recovered from the stack image.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
