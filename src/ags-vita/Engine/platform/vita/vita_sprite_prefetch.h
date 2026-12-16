//=============================================================================
//
// Adventure Game Studio (AGS) - PlayStation Vita Asynchronous Sprite Prefetcher
//
// Reads and RLE-decompresses upcoming animation / room sprites on a dedicated
// background Vita core using an independent read-only Stream so the main render
// thread avoids synchronous ux0: disk stalls and maintains smooth 40 FPS / AV sync.
//
//=============================================================================
#ifndef __AGS_EE_PLATFORM_VITA__SPRITE_PREFETCH_H
#define __AGS_EE_PLATFORM_VITA__SPRITE_PREFETCH_H

#include "platform/platform.h"

#if AGS_PLATFORM_OS_VITA

#include <cstdint>
#include <memory>
#include <vector>
#include "ac/spritefile.h"
#include "gfx/bitmapdata.h"
#include "util/stream.h"

namespace AGS
{
namespace Engine
{
namespace VitaSpritePrefetch
{

struct PreloadedSprite
{
    Common::PixelBuffer Pixels;
    bool Prepped = false;   // true if 32-bit PrepareSpriteForUse pixel fixup already ran
    bool HasAlpha = false;
};

// Starts the background worker with its own independent acsprset.spr Stream
// and immutable copies of the sprite offset and flag tables.
void Init(std::unique_ptr<Common::Stream> &&sprite_stream,
          Common::SpriteFileVersion version,
          Common::SpriteCompression compress,
          std::vector<soff_t> &&offsets,
          std::vector<uint32_t> &&sprite_flags,
          int game_color_depth,
          bool allow_relative_res);

// Stops the worker thread and releases all queued/ready buffers.
void Shutdown();

// Queues a sprite for background disk read + RLE decode + pixel prep.
// Safe to call frequently from the main thread (deduplicates automatically).
void Request(uint32_t sprite_id, bool high_priority);

// Cancels low-priority background room precache items (e.g. on room change)
// while keeping the worker alive.
void CancelLowPriority();

// Immediately releases all ready buffers and pending queue (e.g. on OOM recovery).
void ClearForOOM();

// Main-thread consumer for TextureCache::GetOrLoad():
// If sprite_id is already decoded (or finishes decoding shortly), moves it into
// out_sprite and returns true.
bool TakeReady(uint32_t sprite_id, PreloadedSprite &out_sprite);

// Main-thread non-blocking consumer for idle-time CDRAM upload inside WaitForNextFrame():
// Pops one ready sprite (if any) without blocking.
bool PopAnyReady(uint32_t &out_sprite_id, PreloadedSprite &out_sprite);

// Fast lock-free check whether any decoded sprite is waiting to be uploaded.
bool HasReady();

} // namespace VitaSpritePrefetch
} // namespace Engine
} // namespace AGS

#endif // AGS_PLATFORM_OS_VITA
#endif // __AGS_EE_PLATFORM_VITA__SPRITE_PREFETCH_H
