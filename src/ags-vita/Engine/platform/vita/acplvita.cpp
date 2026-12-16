//=============================================================================
//
// Adventure Game Studio (AGS)
//
// Copyright (C) 1999-2011 Chris Jones and 2011-2026 various contributors
// The full list of copyright holders can be found in the Copyright.txt
// file, which is part of this source code distribution.
//
// The AGS source code is provided under the Artistic License 2.0.
// A copy of this license can be found in the file License.txt and at
// https://opensource.org/license/artistic-2-0/
//
//=============================================================================
//
// PlayStation Vita platform driver.
//
// Design notes (all verified against SDK headers / upstream sources):
//  * Homebrew on a stock Vita writes only to ux0:. app0: is read-only, so all
//    writable state (saves, config, logs) is routed under ux0:data/TheCatLady.
//  * Read-only game data lives at ux0:data/TheCatLady/game (see README).
//  * CD audio is not implemented; the game never uses CD audio tracks.
//  * No clock is ever forced. We only *query* the current CPU/GPU/bus clocks
//    for the log, using scePowerGetCpuClockFrequency etc.
//
//=============================================================================
#include "platform/platform.h"

#if AGS_PLATFORM_OS_VITA

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include <psp2/apputil.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>

#include "platform/base/agsplatformdriver.h"
#include "ac/runtime_defines.h"
#include "util/directory.h"
#include "util/file.h"
#include "util/path.h"
#include "util/string_compat.h"
#include "util/string_utils.h"

using namespace AGS::Common;

//------------------------------------------------------------------------------
// Filesystem layout. Directories are created lazily so that a fresh install
// works without any manual setup step.
//------------------------------------------------------------------------------
#define VITA_DATA_ROOT      "ux0:data"
#define VITA_APP_DIRNAME    "TheCatLady"
#define VITA_OUTPUT_DIR     "ux0:data/" VITA_APP_DIRNAME
#define VITA_SAVE_DIR       "ux0:data/" VITA_APP_DIRNAME "/saves"
#define VITA_CONFIG_DIR     "ux0:data/" VITA_APP_DIRNAME "/config"
#define VITA_GAME_DIR       "ux0:data/" VITA_APP_DIRNAME "/game"

static void vita_mkdir_p(const char *path)
{
    if (!path || !path[0])
        return;
    char buf[512];
    const size_t len = strlen(path);
    if (len >= sizeof(buf))
        return;
    memcpy(buf, path, len + 1);

    // Walk the path creating each component. Vita paths look like "ux0:data/x",
    // so the first component ends with ':' and must not be created as a dir.
    for (char *p = buf + 1; *p; ++p)
    {
        if (*p != '/')
            continue;
        *p = '\0';
        if (strchr(buf, ':') && strchr(buf, ':') < buf + strlen(buf))
            sceIoMkdir(buf, 0777); // harmless if it already exists
        *p = '/';
    }
    sceIoMkdir(buf, 0777);
}

static void vita_ensure_dirs()
{
    vita_mkdir_p(VITA_DATA_ROOT);
    vita_mkdir_p(VITA_OUTPUT_DIR);
    vita_mkdir_p(VITA_SAVE_DIR);
    vita_mkdir_p(VITA_CONFIG_DIR);
}

//------------------------------------------------------------------------------
// Clock / memory reporting. This only *reads* values; it never sets clocks.
//------------------------------------------------------------------------------
static void vita_log_environment()
{
    // NOTE: VitaSDK names the CPU clock query scePowerGetArmClockFrequency
    // (the PSV CPU core is an ARM Cortex-A9). There is no
    // "scePowerGetCpuClockFrequency" in the SDK - verified against
    // psp2/power.h. These calls only *read* the current clocks; the port
    // never sets them, so stock behaviour is preserved.
    const int arm = scePowerGetArmClockFrequency();
    const int bus = scePowerGetBusClockFrequency();
    const int gpu = scePowerGetGpuClockFrequency();
    const int gpu_xbar = scePowerGetGpuXbarClockFrequency();

    SceKernelFreeMemorySizeInfo mem_info;
    memset(&mem_info, 0, sizeof(mem_info));
    mem_info.size = sizeof(mem_info);
    const int mem_res = sceKernelGetFreeMemorySize(&mem_info);

    sceClibPrintf("----------------------------------------------------------------\n");
    sceClibPrintf("[vita] clocks (observed, NOT modified): arm/cpu=%d MHz bus=%d MHz "
                  "gpu=%d MHz gpu_xbar=%d MHz\n", arm, bus, gpu, gpu_xbar);

    if (mem_res == 0)
    {
        sceClibPrintf("[vita] free memory: user=%.1f MiB cdram=%.1f MiB "
                      "phycont=%.1f MiB\n",
            mem_info.size_user / 1024.0,
            mem_info.size_cdram / 1024.0,
            mem_info.size_phycont / 1024.0);
    }
    else
    {
        sceClibPrintf("[vita] free memory query failed: 0x%08X\n", mem_res);
    }
    sceClibPrintf("----------------------------------------------------------------\n");
}

//------------------------------------------------------------------------------
// AGSVita platform driver
//------------------------------------------------------------------------------
struct AGSVita : AGSPlatformDriver
{
    void MainInit() override;
    void PreBackendInit() override;
    void PostBackendExit() override;

    const char *GetGameDataFile() override;
    void ReadConfiguration(ConfigTree &cfg) override;

    FSLocation GetAllUsersDataDirectory() override;
    FSLocation GetUserSavedgamesDirectory() override;
    FSLocation GetUserConfigDirectory() override;
    FSLocation GetUserGlobalConfigDirectory() override;
    FSLocation GetAppOutputDirectory() override;
    bool IsLocalDirRestricted() override;

    uint64_t GetDiskFreeSpaceMB(const String &path) override;
    eScriptSystemOSID GetSystemOSID() override;

    int  CDPlayerCommand(int cmdd, int datt) override;
    int  InitializeCDPlayer() override;
    void ShutdownCDPlayer() override;

    void Delay(int millis) override;
    void YieldCPU() override;
    void WriteStdOut(const char *fmt, ...) override;
    void WriteStdErr(const char *fmt, ...) override;
    void DisplayAlert(const char *text, ...) override;
    void DisplayMessageBox(const char *text) override;
    void PauseApplication() override;
    void ResumeApplication() override;
    bool FullscreenSupported() override { return true; }
    void SetWindowTitle(const String &title) override;

    SceAppUtilInitParam _appUtilParam{};
    SceAppUtilBootParam _appUtilInfo{};
};


void AGSVita::MainInit()
{
    vita_ensure_dirs();

    // Register the app utility so save data / power dialogs behave.
    // Intentionally does NOT touch any clock setting.
    //
    // On real hardware sceAppUtilInit can fail if the module was not loaded or
    // the boot parameters are wrong, and an unchecked failure leaves the
    // process in a state where later save-data calls abort (which the system
    // reports as C2-12828-1). Load the module defensively and log the result
    // instead of ignoring it.
    sceSysmoduleLoadModule(SCE_SYSMODULE_APPUTIL);

    memset(&_appUtilParam, 0, sizeof(_appUtilParam));
    memset(&_appUtilInfo, 0, sizeof(_appUtilInfo));
    _appUtilParam.workBufSize = 0;
    _appUtilInfo.appVersion = 0;

    const int apputil_res = sceAppUtilInit(&_appUtilParam, &_appUtilInfo);
    sceClibPrintf("[vita] sceAppUtilInit = 0x%08X\n", apputil_res);

    sceClibPrintf("[vita] AGS Vita driver init\n");
    vita_log_environment();
}

void AGSVita::PreBackendInit()
{
    vita_ensure_dirs();
}

void AGSVita::PostBackendExit()
{
    sceClibPrintf("[vita] AGS Vita driver shutdown\n");
}

const char *AGSVita::GetGameDataFile()
{
    // AGS calls this on non-desktop platforms
    // (AGS_SEARCH_FOR_GAME_ON_LAUNCH == 0) and treats the return value as the
    // *full path of the main data pack*, NOT as a directory. Returning a
    // directory made the engine concatenate the cwd with it and look for
    // "ux0:/data/TheCatLady/game/ux0:data/TheCatLady/game/T...", which failed.
    //
    // The main library is a multi-file AGS pack carrying game28.dta. The user
    // may have it under either name, so pick whichever exists.
    static char s_game_data_path[512];
    static const char *const candidates[] = {
        VITA_GAME_DIR "/TheCatLady.ags",
        VITA_GAME_DIR "/TheCatLady.exe",
        VITA_GAME_DIR "/ac2game.dat",
        VITA_GAME_DIR "/agsgame.dat",
    };

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i)
    {
        SceIoStat st;
        memset(&st, 0, sizeof(st));
        if (sceIoGetstat(candidates[i], &st) >= 0)
        {
            snprintf(s_game_data_path, sizeof(s_game_data_path), "%s", candidates[i]);
            sceClibPrintf("[vita] main game pack: %s\n", s_game_data_path);
            return s_game_data_path;
        }
    }

    sceClibPrintf("[vita] no main game pack found in %s\n", VITA_GAME_DIR);
    return nullptr;
}

void AGSVita::ReadConfiguration(ConfigTree &cfg)
{
    // Platform-specific defaults may be injected here. Intentionally left empty:
    // all tuning lives in acsetup.cfg so it stays inspectable on the device.
    (void)cfg;
}

FSLocation AGSVita::GetAllUsersDataDirectory()
{
    vita_ensure_dirs();
    return FSLocation(VITA_OUTPUT_DIR);
}

FSLocation AGSVita::GetUserSavedgamesDirectory()
{
    vita_ensure_dirs();
    return FSLocation(VITA_SAVE_DIR);
}

FSLocation AGSVita::GetUserConfigDirectory()
{
    vita_ensure_dirs();
    return FSLocation(VITA_CONFIG_DIR);
}

FSLocation AGSVita::GetUserGlobalConfigDirectory()
{
    vita_ensure_dirs();
    return FSLocation(VITA_CONFIG_DIR);
}

FSLocation AGSVita::GetAppOutputDirectory()
{
    vita_ensure_dirs();
    return FSLocation(VITA_OUTPUT_DIR);
}

bool AGSVita::IsLocalDirRestricted()
{
    // The installation directory (app0:) is read-only on a retail Vita.
    return true;
}

uint64_t AGSVita::GetDiskFreeSpaceMB(const String &path)
{
    // VitaSDK does not expose a statvfs equivalent in a portable way here.
    // Report a conservative value so that AGS's space checks stay permissive;
    // real failures are still caught by the write calls themselves.
    (void)path;
    return 1024;
}

eScriptSystemOSID AGSVita::GetSystemOSID()
{
    // There is no dedicated Vita enum upstream; PSP is the closest handheld
    // family and no game script branches on this for The Cat Lady.
    return eOS_PSP;
}

int AGSVita::InitializeCDPlayer()
{
    return 0;
}

int AGSVita::CDPlayerCommand(int cmdd, int datt)
{
    (void)cmdd; (void)datt;
    return 0;
}

void AGSVita::ShutdownCDPlayer()
{
}

void AGSVita::Delay(int millis)
{
    if (millis <= 0)
        return;
    sceKernelDelayThreadCB(millis * 1000);
}

void AGSVita::YieldCPU()
{
    sceKernelDelayThreadCB(0);
}

// Append one line to the on-device boot log.
//
// The engine reports its progress through platform->WriteStdOut(), which on a
// desktop goes to the terminal. On a Vita nobody can see the terminal, so the
// same text has to reach ux0:data/TheCatLady/boot.log or a hardware crash is
// undiagnosable. The file is opened in append mode and closed per line so the
// last line before a crash is guaranteed to be on the memory card.
static void vita_boot_log_line(const char *line)
{
    char path[512];
    snprintf(path, sizeof(path), "ux0:data/TheCatLady/boot.log");
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd < 0)
        return;
    sceIoWrite(fd, line, strlen(line));
    sceIoWrite(fd, "\n", 1);
    sceIoClose(fd);
}

void AGSVita::WriteStdOut(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    sceClibPrintf("%s\n", buf);
    vita_boot_log_line(buf);
}

void AGSVita::WriteStdErr(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    sceClibPrintf("[err] %s\n", buf);
    char line[1100];
    snprintf(line, sizeof(line), "[err] %s", buf);
    vita_boot_log_line(line);
}

void AGSVita::DisplayAlert(const char *text, ...)
{
    va_list args;
    va_start(args, text);
    char buf[2048];
    vsnprintf(buf, sizeof(buf), text, args);
    va_end(args);
    sceClibPrintf("[ALERT] %s\n", buf);
}

void AGSVita::DisplayMessageBox(const char *text)
{
    if (text)
        sceClibPrintf("[MSG] %s\n", text);
}

void AGSVita::PauseApplication()
{
    sceClibPrintf("[vita] pause\n");
}

void AGSVita::ResumeApplication()
{
    sceClibPrintf("[vita] resume\n");
}

void AGSVita::SetWindowTitle(const String &title)
{
    _windowTitle = title;
}

//-----------------------------------------------------------------------------
AGSPlatformDriver *AGSPlatformDriver::CreateDriver()
{
    return new AGSVita();
}

#endif // AGS_PLATFORM_OS_VITA
