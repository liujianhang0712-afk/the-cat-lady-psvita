//=============================================================================
//
// Adventure Game Studio (AGS) - PlayStation Vita Asynchronous Sprite Prefetcher
//
//=============================================================================
#include "platform/vita/vita_sprite_prefetch.h"

#if AGS_PLATFORM_OS_VITA

#include <algorithm>
#include <deque>
#include <new>
#include <unordered_map>
#include <unordered_set>

#include <SDL_mutex.h>
#include <psp2/kernel/threadmgr.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include "ac/gamestructdefines.h"
#include "ac/spritecache.h"
#include "gfx/allegrobitmap.h"
#include "gfx/gfx_def.h"
#include "gfx/sprite_data_fmt.h"

namespace AGS
{
namespace Engine
{
namespace VitaSpritePrefetch
{

using namespace Common;

namespace
{
// Keep ready RAM footprint strictly bounded so prefetching never pressures Newlib heap.
const size_t kMaxReadyBytes = 10u * 1024u * 1024u;
const size_t kMaxReadyCount = 10u;
const size_t kMaxQueueLen   = 96u;

struct PrefetchEntry
{
    PreloadedSprite Data;
    size_t          Bytes = 0u;
};

struct State
{
    std::unique_ptr<Stream> StreamPtr;
    SpriteFileVersion       Version = kSprfVersion_Current;
    SpriteCompression       Compress = kSprCompress_None;
    std::vector<soff_t>     Offsets;
    std::vector<uint32_t>   SpriteFlags;
    int                     GameColorDepth = 32;
    bool                    AllowRelativeRes = false;

    SDL_mutex              *Mtx = nullptr;
    SceUID                  Sema = -1;
    SceUID                  ThreadId = -1;
    volatile bool           Running = false;
    volatile uint32_t       ReadyCountAtomic = 0u;

    std::deque<uint32_t>                      HighQueue;
    std::deque<uint32_t>                      LowQueue;
    std::unordered_set<uint32_t>              QueuedSet;
    uint32_t                                  InFlightId = UINT32_MAX;

    std::unordered_map<uint32_t, PrefetchEntry> ReadyMap;
    std::deque<uint32_t>                        ReadyOrder;
    size_t                                      ReadyBytes = 0u;
};

State g_st;

// Fast NEON pixel prep matching PrepareSpriteForUseImpl() for 32-bit sprites.
void prep_32bit_pixels(PixelBuffer &pxbuf, bool has_alpha)
{
    const int w = pxbuf.GetWidth();
    const int h = pxbuf.GetHeight();
    const int stride = pxbuf.GetStride();
    uint8_t *base = pxbuf.GetData();
    const uint32_t mask_col = MASK_COLOR_32;

    if (has_alpha)
    {
        // ReplaceZeroAlphaWithRGBMask: if ((px & 0xFF000000u) == 0u) px = MASK_COLOR_32;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t v_amask = vdupq_n_u32(0xFF000000u);
        const uint32x4_t v_zero  = vdupq_n_u32(0u);
        const uint32x4_t v_mcol  = vdupq_n_u32(mask_col);
#endif
        for (int y = 0; y < h; ++y)
        {
            uint32_t *row = reinterpret_cast<uint32_t*>(base + static_cast<size_t>(y) * static_cast<size_t>(stride));
            int x = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            for (; x + 4 <= w; x += 4)
            {
                uint32x4_t px = vld1q_u32(row + x);
                uint32x4_t is_zero = vceqq_u32(vandq_u32(px, v_amask), v_zero);
                vst1q_u32(row + x, vbslq_u32(is_zero, v_mcol, px));
            }
#endif
            for (; x < w; ++x)
            {
                if ((row[x] & 0xFF000000u) == 0u)
                    row[x] = mask_col;
            }
        }
    }
    else
    {
        // MakeOpaqueSkipMask: if (px != MASK_COLOR_32) px |= 0xFF000000u;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t v_amask = vdupq_n_u32(0xFF000000u);
        const uint32x4_t v_mcol  = vdupq_n_u32(mask_col);
#endif
        for (int y = 0; y < h; ++y)
        {
            uint32_t *row = reinterpret_cast<uint32_t*>(base + static_cast<size_t>(y) * static_cast<size_t>(stride));
            int x = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            for (; x + 4 <= w; x += 4)
            {
                uint32x4_t px = vld1q_u32(row + x);
                uint32x4_t is_mask = vceqq_u32(px, v_mcol);
                uint32x4_t opaque = vorrq_u32(px, v_amask);
                vst1q_u32(row + x, vbslq_u32(is_mask, px, opaque));
            }
#endif
            for (; x < w; ++x)
            {
                if (row[x] != mask_col)
                    row[x] |= 0xFF000000u;
            }
        }
    }
}

void evict_oldest_locked()
{
    while (!g_st.ReadyOrder.empty())
    {
        const uint32_t old_id = g_st.ReadyOrder.front();
        g_st.ReadyOrder.pop_front();
        auto it = g_st.ReadyMap.find(old_id);
        if (it != g_st.ReadyMap.end())
        {
            g_st.ReadyBytes -= it->second.Bytes;
            g_st.ReadyMap.erase(it);
            __atomic_store_n(&g_st.ReadyCountAtomic, static_cast<uint32_t>(g_st.ReadyMap.size()), __ATOMIC_RELEASE);
            return;
        }
    }
}

int worker_entry(SceSize /*args*/, void * /*argp*/)
{
    while (g_st.Running)
    {
        uint32_t next_id = UINT32_MAX;
        bool is_high = false;

        SDL_LockMutex(g_st.Mtx);
        if (!g_st.HighQueue.empty())
        {
            // High-priority animation lookahead always runs immediately;
            // if ready cache is full, evict oldest entry to make room.
            while (g_st.ReadyBytes >= kMaxReadyBytes || g_st.ReadyMap.size() >= kMaxReadyCount)
                evict_oldest_locked();
            next_id = g_st.HighQueue.front();
            g_st.HighQueue.pop_front();
            g_st.QueuedSet.erase(next_id);
            g_st.InFlightId = next_id;
            is_high = true;
        }
        else if (!g_st.LowQueue.empty())
        {
            // Low-priority background room precache pauses when ready cache is full
            // until WaitForNextFrame() drains entries into CDRAM.
            if (g_st.ReadyBytes < kMaxReadyBytes && g_st.ReadyMap.size() < kMaxReadyCount)
            {
                next_id = g_st.LowQueue.front();
                g_st.LowQueue.pop_front();
                g_st.QueuedSet.erase(next_id);
                g_st.InFlightId = next_id;
            }
        }
        SDL_UnlockMutex(g_st.Mtx);

        if (next_id == UINT32_MAX)
        {
            SceUInt timeout = 30000u; // 30ms wakeup so low-priority resumes once drained
            sceKernelWaitSemaCB(g_st.Sema, 1, &timeout);
            continue;
        }

        // Perform disk I/O, RLE decompression, and pixel prep completely lock-free.
        PreloadedSprite loaded;
        bool ok = false;
        try
        {
            const soff_t off = g_st.Offsets[next_id];
            if (off != 0 && g_st.StreamPtr)
            {
                g_st.StreamPtr->Seek(off, kSeekBegin);
                HError err;
                PixelBuffer px = (g_st.Version >= kSprfVersion_StorageFormats)
                    ? SpriteDataUtils::ReadSprite_360(g_st.StreamPtr.get(), err)
                    : SpriteDataUtils::ReadSprite_321(g_st.StreamPtr.get(), g_st.Compress, err);
                if (err && px && px.GetWidth() > 0 && px.GetHeight() > 0)
                {
                    const uint32_t flags = (next_id < g_st.SpriteFlags.size()) ? g_st.SpriteFlags[next_id] : 0u;
                    const bool want_alpha = (flags & (SPF_ALPHACHANNEL | SPF_HADALPHACHANNEL)) != 0u;
                    const bool var_res = g_st.AllowRelativeRes && ((flags & SPF_VAR_RESOLUTION) != 0u);
                    if (!var_res && g_st.GameColorDepth == 32 && px.GetColorDepth() == 32)
                    {
                        prep_32bit_pixels(px, want_alpha);
                        loaded.Prepped = true;
                        loaded.HasAlpha = want_alpha;
                    }
                    else
                    {
                        loaded.Prepped = false;
                        loaded.HasAlpha = want_alpha && (px.GetColorDepth() == 32);
                    }
                    loaded.Pixels = std::move(px);
                    ok = true;
                }
            }
        }
        catch (const std::bad_alloc &)
        {
            ok = false;
        }
        catch (...)
        {
            ok = false;
        }

        SDL_LockMutex(g_st.Mtx);
        g_st.InFlightId = UINT32_MAX;
        if (ok && g_st.Running && g_st.ReadyMap.find(next_id) == g_st.ReadyMap.end())
        {
            const size_t bytes = loaded.Pixels.GetDataSize();
            while ((g_st.ReadyBytes + bytes > kMaxReadyBytes || g_st.ReadyMap.size() >= kMaxReadyCount) &&
                   !g_st.ReadyOrder.empty())
            {
                evict_oldest_locked();
            }
            if (bytes <= kMaxReadyBytes)
            {
                PrefetchEntry e;
                e.Data = std::move(loaded);
                e.Bytes = bytes;
                g_st.ReadyBytes += bytes;
                g_st.ReadyMap.emplace(next_id, std::move(e));
                g_st.ReadyOrder.push_back(next_id);
                __atomic_store_n(&g_st.ReadyCountAtomic, static_cast<uint32_t>(g_st.ReadyMap.size()), __ATOMIC_RELEASE);
            }
        }
        SDL_UnlockMutex(g_st.Mtx);

        // Brief yield after low-priority sprite so audio/main thread stay completely uncontended.
        if (!is_high)
            sceKernelDelayThreadCB(500);
    }
    return 0;
}

} // namespace

void Init(std::unique_ptr<Stream> &&sprite_stream,
          SpriteFileVersion version,
          SpriteCompression compress,
          std::vector<soff_t> &&offsets,
          std::vector<uint32_t> &&sprite_flags,
          int game_color_depth,
          bool allow_relative_res)
{
    Shutdown();
    if (!sprite_stream || offsets.empty())
        return;

    g_st.StreamPtr = std::move(sprite_stream);
    g_st.Version = version;
    g_st.Compress = compress;
    g_st.Offsets = std::move(offsets);
    g_st.SpriteFlags = std::move(sprite_flags);
    g_st.GameColorDepth = game_color_depth;
    g_st.AllowRelativeRes = allow_relative_res;
    g_st.ReadyBytes = 0u;
    g_st.InFlightId = UINT32_MAX;
    __atomic_store_n(&g_st.ReadyCountAtomic, 0u, __ATOMIC_RELEASE);

    g_st.Mtx = SDL_CreateMutex();
    g_st.Sema = sceKernelCreateSema("VitaSprPrefetchSema", 0, 0, 1, nullptr);
    if (!g_st.Mtx || g_st.Sema < 0)
    {
        Shutdown();
        return;
    }

    g_st.Running = true;
    // Priority 0x10000108: slightly lower than default main/audio (0x10000100) so audio
    // and main render thread always preempt background decoding.
    g_st.ThreadId = sceKernelCreateThread(
        "VitaSprPrefetch", worker_entry, 0x10000108, 0x10000, 0, 0, nullptr);
    if (g_st.ThreadId < 0)
    {
        Shutdown();
        return;
    }
    sceKernelStartThread(g_st.ThreadId, 0, nullptr);
}

void Shutdown()
{
    g_st.Running = false;
    if (g_st.Sema >= 0)
        sceKernelSignalSema(g_st.Sema, 1);
    if (g_st.ThreadId >= 0)
    {
        SceUInt timeout = 2000000u;
        sceKernelWaitThreadEnd(g_st.ThreadId, nullptr, &timeout);
        sceKernelDeleteThread(g_st.ThreadId);
        g_st.ThreadId = -1;
    }
    if (g_st.Sema >= 0)
    {
        sceKernelDeleteSema(g_st.Sema);
        g_st.Sema = -1;
    }
    if (g_st.Mtx)
    {
        SDL_DestroyMutex(g_st.Mtx);
        g_st.Mtx = nullptr;
    }
    g_st.HighQueue.clear();
    g_st.LowQueue.clear();
    g_st.QueuedSet.clear();
    g_st.ReadyMap.clear();
    g_st.ReadyOrder.clear();
    g_st.ReadyBytes = 0u;
    g_st.InFlightId = UINT32_MAX;
    g_st.StreamPtr.reset();
    g_st.Offsets.clear();
    g_st.SpriteFlags.clear();
    __atomic_store_n(&g_st.ReadyCountAtomic, 0u, __ATOMIC_RELEASE);
}

void Request(uint32_t sprite_id, bool high_priority)
{
    if (!g_st.Running || !g_st.Mtx)
        return;
    if (sprite_id == 0u || sprite_id >= g_st.Offsets.size() || g_st.Offsets[sprite_id] == 0)
        return;

    bool signal = false;
    SDL_LockMutex(g_st.Mtx);
    if (g_st.ReadyMap.find(sprite_id) == g_st.ReadyMap.end() &&
        g_st.InFlightId != sprite_id &&
        g_st.QueuedSet.find(sprite_id) == g_st.QueuedSet.end())
    {
        if (high_priority)
        {
            if (g_st.HighQueue.size() < kMaxQueueLen)
            {
                g_st.HighQueue.push_back(sprite_id);
                g_st.QueuedSet.insert(sprite_id);
                signal = true;
            }
        }
        else
        {
            if (g_st.LowQueue.size() < kMaxQueueLen)
            {
                g_st.LowQueue.push_back(sprite_id);
                g_st.QueuedSet.insert(sprite_id);
                signal = true;
            }
        }
    }
    SDL_UnlockMutex(g_st.Mtx);

    if (signal && g_st.Sema >= 0)
        sceKernelSignalSema(g_st.Sema, 1);
}

void CancelLowPriority()
{
    if (!g_st.Running || !g_st.Mtx)
        return;
    SDL_LockMutex(g_st.Mtx);
    for (uint32_t id : g_st.LowQueue)
        g_st.QueuedSet.erase(id);
    g_st.LowQueue.clear();
    SDL_UnlockMutex(g_st.Mtx);
}

void ClearForOOM()
{
    if (!g_st.Mtx)
        return;
    SDL_LockMutex(g_st.Mtx);
    g_st.HighQueue.clear();
    g_st.LowQueue.clear();
    g_st.QueuedSet.clear();
    g_st.ReadyMap.clear();
    g_st.ReadyOrder.clear();
    g_st.ReadyBytes = 0u;
    __atomic_store_n(&g_st.ReadyCountAtomic, 0u, __ATOMIC_RELEASE);
    SDL_UnlockMutex(g_st.Mtx);
}

bool TakeReady(uint32_t sprite_id, PreloadedSprite &out_sprite)
{
    if (!g_st.Running || !g_st.Mtx)
        return false;

    for (int wait_iter = 0; wait_iter < 60; ++wait_iter)
    {
        bool wait_in_flight = false;
        SDL_LockMutex(g_st.Mtx);
        auto it = g_st.ReadyMap.find(sprite_id);
        if (it != g_st.ReadyMap.end())
        {
            out_sprite = std::move(it->second.Data);
            g_st.ReadyBytes -= it->second.Bytes;
            g_st.ReadyMap.erase(it);
            __atomic_store_n(&g_st.ReadyCountAtomic, static_cast<uint32_t>(g_st.ReadyMap.size()), __ATOMIC_RELEASE);
            SDL_UnlockMutex(g_st.Mtx);
            if (g_st.Sema >= 0)
                sceKernelSignalSema(g_st.Sema, 1);
            return true;
        }
        wait_in_flight = (g_st.InFlightId == sprite_id);
        SDL_UnlockMutex(g_st.Mtx);

        if (!wait_in_flight)
            return false;
        // Worker is currently decoding this exact sprite; wait briefly instead of
        // issuing a duplicate disk read on the main thread.
        sceKernelDelayThreadCB(1000);
    }
    return false;
}

bool PopAnyReady(uint32_t &out_sprite_id, PreloadedSprite &out_sprite)
{
    if (!g_st.Running || !g_st.Mtx)
        return false;
    if (__atomic_load_n(&g_st.ReadyCountAtomic, __ATOMIC_ACQUIRE) == 0u)
        return false;

    SDL_LockMutex(g_st.Mtx);
    while (!g_st.ReadyOrder.empty())
    {
        const uint32_t id = g_st.ReadyOrder.front();
        g_st.ReadyOrder.pop_front();
        auto it = g_st.ReadyMap.find(id);
        if (it != g_st.ReadyMap.end())
        {
            out_sprite_id = id;
            out_sprite = std::move(it->second.Data);
            g_st.ReadyBytes -= it->second.Bytes;
            g_st.ReadyMap.erase(it);
            __atomic_store_n(&g_st.ReadyCountAtomic, static_cast<uint32_t>(g_st.ReadyMap.size()), __ATOMIC_RELEASE);
            SDL_UnlockMutex(g_st.Mtx);
            if (g_st.Sema >= 0)
                sceKernelSignalSema(g_st.Sema, 1);
            return true;
        }
    }
    __atomic_store_n(&g_st.ReadyCountAtomic, 0u, __ATOMIC_RELEASE);
    SDL_UnlockMutex(g_st.Mtx);
    return false;
}

bool HasReady()
{
    return g_st.Running && (__atomic_load_n(&g_st.ReadyCountAtomic, __ATOMIC_ACQUIRE) > 0u);
}

} // namespace VitaSpritePrefetch
} // namespace Engine
} // namespace AGS

#endif // AGS_PLATFORM_OS_VITA
