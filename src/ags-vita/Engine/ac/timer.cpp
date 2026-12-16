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
#include "ac/timer.h"
#include "platform/platform.h"
#include <thread>
#if AGS_PLATFORM_OS_VITA
#include <cstdio>
#include <cstring>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include "ac/draw.h"
#include "util/filestream.h"
extern volatile unsigned int g_vita_power_resume_flags;
extern volatile uint32_t g_vita_main_heartbeat;
extern const char *volatile g_vita_stage;
extern volatile uint32_t g_vita_audio_polls;
extern volatile bool g_vita_watch_armed;
extern void vita_reapply_clocks();
namespace AGS { namespace Engine { namespace VitaInput { void Reset(); } } }
#endif
#include "ac/sys_events.h"
#include "platform/base/agsplatformdriver.h"
#if defined(AGS_DISABLE_THREADS)
#include "media/audio/audio_core.h"
#endif
#if AGS_PLATFORM_OS_EMSCRIPTEN
#include "SDL.h"
#endif

using namespace AGS::Engine;

extern volatile bool game_update_suspend;
extern volatile bool want_exit, abort_engine;

namespace {

const auto MAXIMUM_FALL_BEHIND = 3; // number of full frames

auto tick_duration = std::chrono::microseconds(1000000LL/40);
auto framerate = 0;
auto framerate_maxed = false;

auto last_tick_time = Clock::now();
auto next_frame_timestamp = Clock::now();

}

std::chrono::microseconds GetFrameDuration()
{
    if (framerate_maxed) {
        return std::chrono::microseconds(0);
    }
    return tick_duration;
}

int setTimerFps(int new_fps, bool max_fps_mode)
{
    assert(new_fps >= 0);
    if (new_fps <= 0)
        return framerate;
    int old_fps = framerate;
    tick_duration = std::chrono::microseconds(1000000LL/new_fps);
    framerate = new_fps;
    framerate_maxed = max_fps_mode;
    // Update next frame time
    next_frame_timestamp = last_tick_time + tick_duration;
    return old_fps;
}

bool isTimerFpsMaxed()
{
    return framerate_maxed;
}

void WaitForNextFrame()
{
    // Do the last polls on this frame, if necessary
#if defined(AGS_DISABLE_THREADS)
    audio_core_entry_poll();
#endif

    const auto now = Clock::now();
    const auto frameDuration = GetFrameDuration();

    // early exit if we're trying to maximise framerate
    if (frameDuration <= std::chrono::milliseconds::zero()) {
        last_tick_time = next_frame_timestamp;
        next_frame_timestamp = now;

        // suspend while the game is being switched out
        while (game_update_suspend && (!want_exit) && (!abort_engine)) {
            sys_evt_process_pending();
            platform->YieldCPU();
        }
        return;
    }

    // jump ahead if we're lagging (or reset if clock jumped backward across suspend/resume)
    if (next_frame_timestamp < (now - MAXIMUM_FALL_BEHIND*frameDuration) ||
        next_frame_timestamp > (now + MAXIMUM_FALL_BEHIND*frameDuration)) {
        next_frame_timestamp = now;
    }

    auto frame_time_remaining = next_frame_timestamp - now;
#if AGS_PLATFORM_OS_VITA
    // Use idle frame slack (>= 10ms remaining) to upload one background-decoded
    // sprite into CDRAM texturecache with zero frame-time penalty.
    if (frame_time_remaining >= std::chrono::milliseconds(10))
    {
        vita_prefetch_drain_one_to_cdram();
        frame_time_remaining = next_frame_timestamp - Clock::now();
    }
    if (frame_time_remaining > std::chrono::microseconds(200)) {
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(
            frame_time_remaining).count();
        if (us > 100000)
            us = 100000;
        // Sleep exact microseconds (minus 200us scheduler wakeup margin) instead
        // of rounding up by +1..2ms, keeping 40 FPS camera pans silky smooth.
        if (us > 500)
            sceKernelDelayThreadCB(static_cast<SceUInt>(us - 200));
        else
            sceKernelDelayThreadCB(static_cast<SceUInt>(us));
    }
#elif AGS_PLATFORM_OS_EMSCRIPTEN
    if (frame_time_remaining > std::chrono::milliseconds::zero()) {
        // pass the time as negative in Emscripten Platform Driver
        platform->Delay(-ToMilliseconds(frame_time_remaining));
    }
#else
    if (frame_time_remaining > std::chrono::milliseconds::zero()) {
        std::this_thread::sleep_for(frame_time_remaining);
    }
#endif

    last_tick_time = next_frame_timestamp;
    next_frame_timestamp += frameDuration;

    // suspend while the game is being switched out
    while (game_update_suspend && (!want_exit) && (!abort_engine)) {
        sys_evt_process_pending();
        platform->YieldCPU();
    }

#if AGS_PLATFORM_OS_VITA
    // Report the true frame period.
    //
    // All earlier measurements were taken inside the renderer and said ~26 ms,
    // while the game visibly advanced about twice a second. The difference is
    // this function: the time spent pacing between frames. Logging the actual
    // period next to the requested one makes an over-sleeping timer obvious
    // instead of leaving it to be inferred from a frame count.
    {
        static auto s_last_period = Clock::now();
        static int64_t s_last_report_ms = 0;
        static uint32_t s_frames = 0;
        static int64_t s_period_sum_us = 0;

        const auto t_end = Clock::now();
        const int64_t period_us = std::chrono::duration_cast<std::chrono::microseconds>(
            t_end - s_last_period).count();
        s_last_period = t_end;
        const int64_t ms_now = std::chrono::duration_cast<std::chrono::milliseconds>(
            t_end.time_since_epoch()).count();

        static int s_post_resume_ticks_left = 0;
        static int s_post_resume_sec = 0;
        static int64_t s_post_resume_last_ms = 0;

        const unsigned int resume_cb = g_vita_power_resume_flags;
        if (resume_cb != 0)
        {
            g_vita_power_resume_flags = 0;
            g_vita_watch_armed = true;
            g_vita_stage = "resume_gxm_finish";
            const int gxm_rc = sceGxmDisplayQueueFinish();
            g_vita_stage = "resume_clocks";
            vita_reapply_clocks();
            AGS::Engine::VitaInput::Reset();
            ags_clear_input_state();
            last_tick_time = t_end;
            next_frame_timestamp = t_end + frameDuration;
            s_post_resume_ticks_left = 8;
            s_post_resume_sec = 0;
            s_post_resume_last_ms = ms_now;
            char rbuf[256];
            int rlen = snprintf(rbuf, sizeof(rbuf),
                "[vita] resume detected gap=%lldms cb=0x%08x gxm=0x%08x clocks=%d/%d/%dMHz reopen=%u\n",
                (long long)(period_us / 1000), resume_cb, (unsigned)gxm_rc,
                scePowerGetArmClockFrequency(),
                scePowerGetBusClockFrequency(),
                scePowerGetGpuClockFrequency(),
                (unsigned)AGS::Common::VitaGetFileReopenCount());
            SceUID rfd = sceIoOpen("ux0:data/TheCatLady/boot.log",
                SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
            if (rfd >= 0) {
                if (rlen > 0)
                    sceIoWrite(rfd, rbuf, (unsigned)(rlen < (int)sizeof(rbuf) ? rlen : (int)sizeof(rbuf) - 1));
                sceIoClose(rfd);
            }
        }
        else if (period_us > 1500000LL)
        {
            // Room load or cutscene fast-forward gap (not a LiveArea suspend):
            // reset pacing timestamps quietly without treating it as a resume.
            last_tick_time = t_end;
            next_frame_timestamp = t_end + frameDuration;
        }

        if (s_post_resume_ticks_left > 0 && (ms_now - s_post_resume_last_ms) >= 1000)
        {
            s_post_resume_ticks_left--;
            s_post_resume_sec++;
            s_post_resume_last_ms = ms_now;
            SceDisplayFrameBuf fb;
            memset(&fb, 0, sizeof(fb));
            fb.size = sizeof(fb);
            sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_IMMEDIATE);
            SceCtrlData pad;
            memset(&pad, 0, sizeof(pad));
            sceCtrlPeekBufferPositive(0, &pad, 1);
            char pbuf[256];
            int plen = snprintf(pbuf, sizeof(pbuf),
                "[vita-post] +%ds fr=%u aud=%u reopen=%u fb=0x%08x pad=0x%08x\n",
                s_post_resume_sec, (unsigned)g_vita_main_heartbeat,
                (unsigned)g_vita_audio_polls,
                (unsigned)AGS::Common::VitaGetFileReopenCount(),
                (unsigned)(uintptr_t)fb.base,
                (unsigned)pad.buttons);
            SceUID pfd = sceIoOpen("ux0:data/TheCatLady/boot.log",
                SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
            if (pfd >= 0) {
                if (plen > 0)
                    sceIoWrite(pfd, pbuf, (unsigned)(plen < (int)sizeof(pbuf) ? plen : (int)sizeof(pbuf) - 1));
                sceIoClose(pfd);
            }
        }

        if (period_us > 0 && period_us < 1500000LL)
        {
            s_period_sum_us += period_us;
            s_frames++;
        }

        if (s_last_report_ms == 0)
            s_last_report_ms = ms_now;
        if (ms_now - s_last_report_ms >= 5000 && s_frames > 0)
        {
            const int64_t avg_period_us = s_period_sum_us / s_frames;
            const int64_t target_us = std::chrono::duration_cast<std::chrono::microseconds>(
                frameDuration).count();
            // Avoid synchronous ux0: boot.log disk stalls during smooth gameplay;
            // only log if frame pacing actually fell behind target.
            if (avg_period_us > target_us + 8000LL)
            {
                char buf[224];
                snprintf(buf, sizeof(buf),
                    "[frame] %u fr avg=%lldms target=%lldms => %.1f fps",
                    (unsigned)s_frames,
                    (long long)(avg_period_us / 1000), (long long)(target_us / 1000),
                    avg_period_us > 0 ? 1000000.0 / (double)avg_period_us : 0.0);
                SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
                    SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
                if (fd >= 0) { sceIoWrite(fd, buf, (unsigned)strlen(buf));
                               sceIoWrite(fd, "\n", 1); sceIoClose(fd); }
            }
            s_frames = 0;
            s_period_sum_us = 0;
            s_last_report_ms = ms_now;
        }
    }
#endif
}

void skipMissedTicks()
{
    last_tick_time = Clock::now();
    next_frame_timestamp = Clock::now();
}
