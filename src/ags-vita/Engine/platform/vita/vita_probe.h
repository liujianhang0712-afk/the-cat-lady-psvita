//=============================================================================
//
// Adventure Game Studio (AGS) - PlayStation Vita port
//
// Crash-probe helper.
//
// The port dies on real hardware with C2-12828-1 partway through engine
// initialization, while Vita3K sails straight through. Vita3K cannot reproduce
// it, so the only way to localise the fault is to record the last reached point
// on the device itself.
//
// platform->WriteStdOut() is not suitable for this: it formats through
// vsnprintf into a 1 KB buffer and goes through the AGS String layer, so if the
// fault is in any of that machinery the marker never lands and the log stops one
// line early - which is exactly the ambiguity being investigated. vita_probe()
// therefore writes with raw sceIo calls and a plain snprintf, and additionally
// records the main thread's remaining stack so stack exhaustion can be
// confirmed or ruled out from data rather than assumption.
//
// The file is opened in append mode and closed on every call so the last marker
// before a crash is guaranteed to be on the memory card.
//
//=============================================================================
#ifndef AGS_PLATFORM_VITA_VITA_PROBE_H
#define AGS_PLATFORM_VITA_VITA_PROBE_H

#include "platform/platform.h"

#if AGS_PLATFORM_OS_VITA

#include <cstdio>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr/thread.h>

// Append "[probe] <tag> stack_free=<bytes>" to the on-device boot log.
// Deliberately cannot fail loudly: a probe must never become the crash.
static inline void vita_probe(const char *tag)
{
    char buf[160];
    const int free_stack = sceKernelGetThreadStackFreeSize(sceKernelGetThreadId());
    const int n = snprintf(buf, sizeof(buf), "[probe] %s stack_free=%d\n", tag, free_stack);
    if (n <= 0)
        return;
    const SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
        SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd < 0)
        return;
    sceIoWrite(fd, buf, (unsigned)n);
    sceIoClose(fd);
}

// Same, but records the loop iteration and a label, so a crash inside a loop
// over N items names the exact item instead of just "the loop".
static inline void vita_probe_indexed(const char *tag, unsigned index, const char *label)
{
    char buf[224];
    const int free_stack = sceKernelGetThreadStackFreeSize(sceKernelGetThreadId());
    const int n = snprintf(buf, sizeof(buf), "[probe] %s [%u] '%s' stack_free=%d\n",
        tag, index, label ? label : "", free_stack);
    if (n <= 0)
        return;
    const SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
        SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd < 0)
        return;
    sceIoWrite(fd, buf, (unsigned)n);
    sceIoClose(fd);
}

#endif // AGS_PLATFORM_OS_VITA

#endif // AGS_PLATFORM_VITA_VITA_PROBE_H
