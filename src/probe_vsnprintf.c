// Minimal reproduction for the crash in String::FormatV on PS Vita.
//
// The port dies inside String::FromFormat("Created script module (%zu) '%s'",
// size_t, const char*) on hardware but not in Vita3K. String::FormatV does:
//
//     size_t length = vsnprintf(nullptr, 0u, fcstr, argptr);   // size probe
//     ReserveAndShift(false, length);
//     vsnprintf(_cstr, length + 1, fcstr, argptr_cpy);          // bounded write
//
// The first call passes a NULL buffer with size 0. That is the standard way to
// ask for the required length, but it is not guaranteed to be safe on every
// libc: newlib's _svfprintf_r still dereferences the buffer pointer in some
// paths (and __ssp_bos(NULL) is evaluated if the fortified macro is active).
// This program isolates that call so the behaviour can be observed on the
// device itself, without the rest of the engine in the way.
//
// Build:  arm-vita-eabi-gcc -O2 -o probe.elf probe_vsnprintf.c
//         vita-elf-create probe.elf probe.velf
//         vita-make-fself -c probe.velf probe.eboot.bin
// Run:    copy as ux0:app/PROBE0001/eboot.bin with a matching param.sfo
//
// Result is written to ux0:data/probe_result.txt after every step, so a crash
// still leaves the last completed step on the memory card.

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>

static void out(const char *line)
{
    SceUID fd = sceIoOpen("ux0:data/probe_result.txt",
        SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd < 0)
        return;
    sceIoWrite(fd, line, (unsigned)strlen(line));
    sceIoWrite(fd, "\n", 1);
    sceIoClose(fd);
}

static void outf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    out(buf);
}

// The exact shape String::FormatV uses.
static void format_like_ags(const char *fcstr, ...)
{
    va_list ap;
    va_start(ap, fcstr);
    va_list ap2;
    va_copy(ap2, ap);

    out("  step 1: about to vsnprintf(NULL, 0, ...)");
    size_t length = vsnprintf(NULL, 0u, fcstr, ap);
    outf("  step 2: probe returned length=%u", (unsigned)length);

    char buf[512];
    out("  step 3: about to bounded vsnprintf");
    vsnprintf(buf, length + 1, fcstr, ap2);
    outf("  step 4: bounded write done, buf='%s'", buf);

    va_end(ap2);
    va_end(ap);
}

int main(void)
{
    sceIoRemove("ux0:data/probe_result.txt");
    out("=== vsnprintf probe on PS Vita ===");

    out("test A: simple string, no conversions");
    format_like_ags("hello");
    out("test A done");

    out("test B: %%zu with size_t");
    format_like_ags("num=%zu", (size_t)7);
    out("test B done");

    out("test C: %%zu and %%s, the exact crash format");
    format_like_ags("Created script module (%zu) '%s'", (size_t)1, "LipSynchPamela.asc");
    out("test C done");

    out("test D: long string to force a larger allocation");
    format_like_ags("%s", "0123456789012345678901234567890123456789012345678901234567890123456789");
    out("test D done");

    out("=== ALL TESTS PASSED ===");
    sceKernelExitProcess(0);
    return 0;
}
