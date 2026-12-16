"""Parse a PS Vita core dump (.psp2dmp) and print the crash state.

Why this exists
---------------
When a Vita process aborts, the kernel writes a core dump into ux0:data/:

    psp2core-<unixtime>-0x<PC>-<process>.psp2dmp

The crashing PC is therefore in the FILENAME, and the file is a gzip-compressed
ELF32 ARM core containing:

  * PROCESS_INFO  - process name and the eboot path
  * THREAD_INFO   - thread name, entry point, stack bounds
  * THREAD_REG_INFO - the full ARM register set of the faulting thread
  * PT_LOAD segments - the memory image, including the loaded eboot text

That is strictly more informative than any amount of boot-log instrumentation:
it yields the faulting PC, LR, SP and a real backtrace from the stack, in ONE
hardware run, with no rebuild.

The bundled arm-vita-eabi-gdb.exe does not start on this host (missing DLL), so
this script parses the ELF directly.

Vita note types are NOT the standard ELF ones; they are offset by 4096:
    4096 PROCESS_INFO, 4097 APP_INFO, 4098 MODULE_INFO, 4099 THREAD_INFO,
    4100 THREAD_REG_INFO, 4142 SUMMARY_INFO
The 16-byte header in front of each payload is
    u32 struct_size, u32 ?, u32 payload_size, u32 0x40010003
so the register block starts at offset 0x10.

Usage:
    python parse_psp2dmp.py <dump.psp2dmp> [elf-for-symbols]
"""

import gzip
import struct
import sys
import os

NOTE_PROCESS_INFO = 4096
NOTE_THREAD_INFO = 4099
NOTE_THREAD_REG_INFO = 4100

# Vita wraps each note payload in a 16-byte descriptor header.
PAYLOAD_OFFSET = 0x10

# ARM register order used by the Vita kernel's THREAD_REG_INFO
ARM_REGS = [
    "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7",
    "r8", "r9", "r10", "r11", "r12", "sp", "lr", "pc", "cpsr",
]


def read_notes(data):
    if data[:4] != b"\x7fELF":
        raise ValueError("not an ELF file")
    if data[4] != 1:
        raise ValueError("not ELF32 (class=%d)" % data[4])

    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]

    notes = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, _va, _pa, p_filesz = struct.unpack_from("<IIIII", data, off)
        if p_type != 4:
            continue
        pos, end = p_offset, p_offset + p_filesz
        while pos + 12 <= end:
            namesz, descsz, ntype = struct.unpack_from("<III", data, pos)
            pos += 12
            name = data[pos:pos + namesz].rstrip(b"\0").decode("ascii", "replace")
            pos += (namesz + 3) & ~3
            desc = data[pos:pos + descsz]
            pos += (descsz + 3) & ~3
            notes.append((name, ntype, desc))
    return notes


def cstr(buf):
    end = buf.find(b"\0")
    if end < 0:
        end = len(buf)
    return buf[:end].decode("ascii", "replace")


def find_symbol(elf_path, addr):
    """Best-effort symbol lookup by reading the ELF symbol table."""
    if not elf_path or not os.path.exists(elf_path):
        return None
    with open(elf_path, "rb") as f:
        d = f.read()
    if d[:4] != b"\x7fELF" or d[4] != 1:
        return None
    e_shoff = struct.unpack_from("<I", d, 32)[0]
    e_shentsize = struct.unpack_from("<H", d, 46)[0]
    e_shnum = struct.unpack_from("<H", d, 48)[0]
    e_shstrndx = struct.unpack_from("<H", d, 50)[0]

    sections = []
    for i in range(e_shnum):
        o = e_shoff + i * e_shentsize
        sections.append(struct.unpack_from("<IIIIIIIIII", d, o))

    shstr = sections[e_shstrndx]
    strtab_off = shstr[4]

    best = None
    for sh in sections:
        sh_type, sh_offset, sh_size, sh_link, sh_entsize = sh[1], sh[4], sh[5], sh[6], sh[9]
        if sh_type not in (2, 11):  # SYMTAB / DYNSYM
            continue
        if sh_entsize == 0:
            continue
        symstr = sections[sh_link]
        sstr_off = symstr[4]
        count = sh_size // sh_entsize
        for i in range(count):
            o = sh_offset + i * sh_entsize
            st_name, st_value, st_size, st_info, st_other, st_shndx = \
                struct.unpack_from("<IIIBBH", d, o)
            if st_value == 0 or st_size == 0:
                continue
            if st_value <= addr < st_value + st_size:
                nend = d.find(b"\0", sstr_off + st_name)
                nm = d[sstr_off + st_name:nend].decode("ascii", "replace")
                off_in = addr - st_value
                best = (nm, st_value, st_size, off_in)
                break
        if best:
            break
    return best


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2

    path = sys.argv[1]
    elf = sys.argv[2] if len(sys.argv) > 2 else None

    with open(path, "rb") as f:
        raw = f.read()
    data = gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw

    print("=" * 68)
    print("dump        : %s" % os.path.basename(path))
    base = os.path.basename(path).split("-")
    if len(base) >= 3 and base[0] == "psp2core":
        print("timestamp   : %s  (%s)" % (base[1], base[1]))
        print("crash PC    : %s   (from filename)" % base[2])
    print("size        : %d B raw -> %d B decompressed" % (len(raw), len(data)))

    notes = read_notes(data)

    proc_name = thread_name = None
    regs = None
    for name, ntype, desc in notes:
        if ntype == NOTE_PROCESS_INFO:
            # name at 0x10, eboot path follows in the tail
            proc_name = cstr(desc[0x10:0x30])
        elif ntype == NOTE_THREAD_INFO:
            thread_name = cstr(desc[0x10:0x30])
        elif ntype == NOTE_THREAD_REG_INFO:
            payload = desc[PAYLOAD_OFFSET:]
            n = min(len(payload) // 4, len(ARM_REGS))
            vals = struct.unpack_from("<%dI" % n, payload, 0)
            regs = dict(zip(ARM_REGS, vals))

    print("process     : %s" % proc_name)
    print("thread      : %s" % thread_name)

    if not regs:
        print("\nERROR: no THREAD_REG_INFO note found")
        return 1

    print("\n--- faulting thread registers ---")
    for k in ("r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7",
              "r8", "r9", "r10", "r11", "r12", "sp", "lr", "pc", "cpsr"):
        print("  %-4s = 0x%08X" % (k, regs[k]))

    pc, lr = regs["pc"], regs["lr"]
    print("\n--- resolution ---")
    if elf:
        for label, addr in (("PC", pc), ("LR", lr)):
            sym = find_symbol(elf, addr)
            if sym:
                nm, base_a, size, off_in = sym
                print("  %s 0x%08X -> %s+0x%X  (func 0x%08X..0x%08X)"
                      % (label, addr, nm, off_in, base_a, base_a + size))
            else:
                print("  %s 0x%08X -> no symbol (outside this ELF?)" % (label, addr))
    return 0


if __name__ == "__main__":
    sys.exit(main())
