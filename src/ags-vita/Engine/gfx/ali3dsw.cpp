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
#include "gfx/ali3dsw.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stack>
#if AGS_PLATFORM_OS_VITA
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#endif
#include "ac/sys_events.h"
#include "gfx/ali3dexception.h"
#include "gfx/gfxfilter_sdl_renderer.h"
#include "gfx/gfxfilter_aa_sdl_renderer.h"
#include "gfx/gfx_util.h"
#include "platform/base/agsplatformdriver.h"
#include "platform/base/sys_main.h"
#include "util/string_compat.h"

#if AGS_PLATFORM_OS_VITA
// Sprite cache hit/miss counters live in Common/ac/spritecache.cpp and are read
// through this C-linkage accessor (see the note there).
extern "C" void vita_sprcache_stats(uint32_t *hits, uint32_t *misses, bool reset);
#endif


namespace AGS
{
namespace Engine
{
namespace ALSW
{

using namespace Common;

static uint32_t _trans_alpha_blender32(uint32_t x, uint32_t y, uint32_t n);


// ----------------------------------------------------------------------------
// SDLRendererGraphicsDriver
// ----------------------------------------------------------------------------

#if AGS_PLATFORM_OS_VITA
// Per-frame accumulators for the texture-upload share of Present().
// Defined at namespace scope because Present() records into them and Render()
// reports from them.
uint64_t g_vita_blit_ms = 0;
uint32_t g_vita_blit_calls = 0;
// Draw-load counters filled by RenderToBackBuffer(), reported by Render().
uint32_t g_vita_sprites_this_frame = 0;
uint32_t g_vita_batches_this_frame = 0;
// Per-stage frame timings, in MICROseconds.
//
// SDL_GetTicks() only has 1 ms resolution, which reported every sub-stage as 0
// while the frame total was 12 ms - the breakdown was useless. The process time
// counter is microsecond-resolution, so individual blits can be attributed.
uint64_t g_vita_clear_us = 0;
uint64_t g_vita_sprites_us = 0;
uint64_t g_vita_stretch_us = 0;
uint32_t g_vita_clear_calls = 0;
uint32_t g_vita_sprite_draw_calls = 0;
uint32_t g_vita_stretch_calls = 0;
// Per-operation blit accounting: microseconds, total pixels, call count.
// Distinguishes "one huge surface" from "many small sprites".
uint64_t g_vita_blit_opaque_us = 0;
uint64_t g_vita_blit_opaque_px = 0;
uint32_t g_vita_blit_opaque_n = 0;
uint64_t g_vita_blit_alpha_us = 0;
uint64_t g_vita_blit_alpha_px = 0;
uint32_t g_vita_blit_alpha_n = 0;
uint64_t g_vita_blit_trans_us = 0;
uint64_t g_vita_blit_trans_px = 0;
uint32_t g_vita_blit_trans_n = 0;
// Number of alpha blends covering >= 75% of the screen, per report window.
uint64_t g_vita_bigblits = 0;
// Alpha blits replaced by a plain copy because the source was fully opaque.
uint64_t g_vita_opaque_skips = 0;
// Alpha blits skipped entirely because the source was fully transparent.
uint64_t g_vita_trans_skips = 0;
// Sizes of the alpha-blended sprites seen this frame (diagnostic).
uint32_t g_vita_diag_w[8] = {0};
uint32_t g_vita_diag_h[8] = {0};
// Separate, unambiguous per-entry fields (the earlier packed encoding made the
// numbers unreadable and led to a wrong conclusion).
uint32_t g_vita_diag_op[8] = {0};   // percent of sampled pixels with alpha == 255
uint32_t g_vita_diag_zr[8] = {0};   // percent with alpha == 0
uint32_t g_vita_diag_ga[8] = {0};   // the DDB's global alpha
uint32_t g_vita_diag_skip[8] = {0}; // 1 if the opaque copy fast path applied
uint32_t g_vita_diag_n = 0;
#endif

#if SDL_VERSION_ATLEAST(2, 0, 5)
// used to add alpha back to rendered screen.
static auto fix_alpha_blender = SDL_ComposeCustomBlendMode(
    SDL_BLENDFACTOR_ZERO,
    SDL_BLENDFACTOR_ONE,
    SDL_BLENDOPERATION_ADD,
    SDL_BLENDFACTOR_ONE,
    SDL_BLENDFACTOR_ZERO,
    SDL_BLENDOPERATION_ADD
);
#endif // SDL_VERSION_ATLEAST(2, 0, 5)

SDLRendererGraphicsDriver::SDLRendererGraphicsDriver()
{
  _tint_red = 0;
  _tint_green = 0;
  _tint_blue = 0;
  _origVirtualScreen = nullptr;
  virtualScreen = nullptr;
  _stageVirtualScreen = nullptr;
}

bool SDLRendererGraphicsDriver::IsModeSupported(const DisplayMode &mode)
{
  if (mode.Width <= 0 || mode.Height <= 0)
  {
    SDL_SetError("Invalid resolution parameters: %d x %d", mode.Width, mode.Height);
    return false;
  }
  if (mode.ColorDepth != 32) {
    SDL_SetError("Display colour depth not supported: %d", mode.ColorDepth);
    return false;
  }
  return true;
}

int SDLRendererGraphicsDriver::GetDisplayDepthForNativeDepth(int /*native_color_depth*/) const
{
    return 32;
}

IGfxModeList *SDLRendererGraphicsDriver::GetSupportedModeList(int display_index, int color_depth)
{
    std::vector<DisplayMode> modes;
    sys_get_desktop_modes(display_index, modes, color_depth);
    if ((modes.size() == 0) && color_depth == 32)
    {
        // Pretend that 24-bit are 32-bit
        sys_get_desktop_modes(display_index, modes, 24);
        for (auto &m : modes) { m.ColorDepth = 32; }
    }
    return new SDLRendererGfxModeList(modes);
}

PGfxFilter SDLRendererGraphicsDriver::GetGraphicsFilter() const
{
    return _filter;
}

void SDLRendererGraphicsDriver::SetGraphicsFilter(PSDLRenderFilter filter)
{
    _filter = filter;
    _filter->InitSDLHint();
    if (_screenTex)
        SDL_SetTextureScaleMode(_screenTex, _filter->GetScaleMode());
    OnSetFilter();
}

bool SDLRendererGraphicsDriver::SetDisplayMode(const DisplayMode &mode)
{
  ReleaseDisplayMode();

  if (_initGfxCallback != nullptr)
    _initGfxCallback(nullptr);

  if (!IsModeSupported(mode))
    return false;

  _capsVsync = true; // reset vsync flag, allow to try setting again

  SDL_Window *window = sys_get_window();
  if (!window)
  {
    window = sys_window_create("", mode.DisplayIndex, mode.Width, mode.Height, mode.Mode);

    _hasGamma = SDL_GetWindowGammaRamp(window, _defaultGammaRed, _defaultGammaGreen, _defaultGammaBlue) == 0;

    Uint32 rendererFlags = SDL_RENDERER_ACCELERATED;
    if (mode.Vsync) {
        rendererFlags |= SDL_RENDERER_PRESENTVSYNC;
    }
    // Disable SDL_HINT_RENDER_BATCHING, causes issues with certain monitor setups
    // See SDL2 issue https://github.com/libsdl-org/SDL/issues/7838
    // (arguably we do not benefit from batching, because we only draw 1 final texture).
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "0");
    _renderer = SDL_CreateRenderer(window, -1, rendererFlags);

#if AGS_PLATFORM_OS_VITA
    // On Vita SDL_CreateRenderer drives the whole GXM setup (sceGxmInitialize,
    // context, render targets, shader patcher, ring buffers). If any of that
    // fails - most commonly because the PHYCONT/CDRAM allocations cannot be
    // satisfied - it returns NULL. The original code never checked, so the
    // very next SDL_GetRendererInfo(NULL, ...) / SDL_RenderSetLogicalSize(NULL,
    // ...) dereferenced a null pointer and the app died with C2-12828-1.
    // Vita3K's HLE makes those allocations always succeed, which is why the
    // emulator never reproduced it.
    if (_renderer == nullptr)
    {
        Debug::Printf(kDbgMsg_Error,
            "SDL_CreateRenderer failed on Vita: %s", SDL_GetError());
        platform->WriteStdOut("[boot] SDL_CreateRenderer FAILED: %s", SDL_GetError());
        if (window)
        {
            sys_window_destroy();
            window = nullptr;
        }
        return false;
    }
    platform->WriteStdOut("[boot] SDL_CreateRenderer OK");
#endif

    SDL_RendererInfo rinfo{};
    if (SDL_GetRendererInfo(_renderer, &rinfo) == 0) {
      Debug::Printf(kDbgMsg_Info, "Created SDL Renderer: %s", rinfo.name);
      Debug::Printf("Available texture formats:");
      for (Uint32 i = 0; i < rinfo.num_texture_formats; i++) {
        Debug::Printf("\t- %s", SDL_GetPixelFormatName(rinfo.texture_formats[i]));
      }
      // NOTE: SDL_RendererInfo::flags only contains VSYNC if it was requested
      if (rendererFlags & SDL_RENDERER_PRESENTVSYNC)
      {
        _capsVsync = (rinfo.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        if (!_capsVsync)
          Debug::Printf(kDbgMsg_Warn, "WARNING: Vertical sync is not supported. Setting will be kept at driver default.");
      }

      // Record if SDL have created a DirectX renderer - we use this info for some checks
      const std::array<const char *, 3> directx_renderers = { { "direct3d", "direct3d11", "direct3d12" } };
      for (const char *name : directx_renderers)
      {
        if (ags_stricmp(rinfo.name, name) == 0)
        {
          _isDirectX = true;
          break;
        }
      }
    } else {
      Debug::Printf("SDLRenderer: failed to query renderer info: %s", SDL_GetError());
    }
  }
  else
  {
#if (AGS_SUPPORT_MULTIDISPLAY)
    // This is a bit of a hack, but certain drivers do not support changing
    // display in exclusive fullscreen mode, and here we find out if it's the case.
    // NOTE: we may in theory support this, but we'd have to release and recreate
    // ALL the resources, including all textures currently in memory.
    if (_isDirectX && mode.IsRealFullscreen() &&
        (_fullscreenDisplay > 0) && (sys_get_window_display_index() != _fullscreenDisplay))
    {
      sys_window_fit_in_display(_fullscreenDisplay);
    }
#endif // AGS_SUPPORT_MULTIDISPLAY
    sys_window_set_style(mode.Mode, Size(mode.Width, mode.Height));
    sys_window_bring_to_front();
  }

#if AGS_PLATFORM_MOBILE
  if (_renderer != nullptr)
    SDL_RenderSetLogicalSize(_renderer, mode.Width, mode.Height);
#endif

  OnInit();
  DisplayMode set_mode = mode;
  set_mode.DisplayIndex = sys_get_window_display_index();
  if ((_fullscreenDisplay < 0) || set_mode.IsRealFullscreen())
    _fullscreenDisplay = set_mode.DisplayIndex;
  OnModeSet(set_mode);
  return true;
}

void SDLRendererGraphicsDriver::UpdateDeviceScreen(const Size &screen_sz)
{
  _mode.Width = screen_sz.Width;
  _mode.Height = screen_sz.Height;
#if AGS_PLATFORM_MOBILE
  if (_renderer != nullptr)
    SDL_RenderSetLogicalSize(_renderer, _mode.Width, _mode.Height);
#endif
}

void SDLRendererGraphicsDriver::CreateVirtualScreen()
{
  if (!IsNativeSizeValid())
    return;
  DestroyVirtualScreen();
  // Initialize virtual screen; size is equal to native resolution
  const int vscreen_w = _srcRect.GetWidth();
  const int vscreen_h = _srcRect.GetHeight();
  _origVirtualScreen.reset(new Bitmap(vscreen_w, vscreen_h, _srcColorDepth));
  virtualScreen = _origVirtualScreen.get();
  _stageVirtualScreen = virtualScreen;

  _screenTex = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, vscreen_w, vscreen_h);
#if AGS_PLATFORM_OS_VITA
  // Same class of problem as the renderer above: a failed texture allocation
  // would be dereferenced by the first SDL_LockTexture() call. Report it
  // instead of crashing.
  if (_screenTex == nullptr)
  {
    Debug::Printf(kDbgMsg_Error,
      "SDL_CreateTexture failed on Vita (%dx%d): %s", vscreen_w, vscreen_h, SDL_GetError());
    platform->WriteStdOut("[boot] SDL_CreateTexture FAILED (%dx%d): %s",
      vscreen_w, vscreen_h, SDL_GetError());
  }
  else
  {
    platform->WriteStdOut("[boot] SDL_CreateTexture OK (%dx%d)", vscreen_w, vscreen_h);
  }
#endif
  if (_filter)
    SDL_SetTextureScaleMode(_screenTex, _filter->GetScaleMode());

  // Fake bitmap that will wrap over texture pixels for simplier conversion
  _fakeTexBitmap = create_bitmap_placeholder(32, vscreen_w, vscreen_h, nullptr);

  _lastTexPixels = nullptr;
  _lastTexPitch = -1;
}

void SDLRendererGraphicsDriver::DestroyVirtualScreen()
{
  destroy_bitmap(_fakeTexBitmap);
  _fakeTexBitmap = nullptr;
  if(_screenTex != nullptr) {
      SDL_DestroyTexture(_screenTex);
  }
  _screenTex = nullptr;

  _origVirtualScreen.reset();
  virtualScreen = nullptr;
  _stageVirtualScreen = nullptr;
}

void SDLRendererGraphicsDriver::ReleaseDisplayMode()
{
  OnModeReleased();
  ClearDrawLists();

  sys_window_set_style(kWnd_Windowed);
}

bool SDLRendererGraphicsDriver::SetNativeResolution(const GraphicResolution &native_res)
{
  OnSetNativeRes(native_res);
  CreateVirtualScreen();
  return !_srcRect.IsEmpty();
}

bool SDLRendererGraphicsDriver::SetRenderFrame(const Rect &dst_rect)
{
  OnSetRenderFrame(dst_rect);
  return !_dstRect.IsEmpty();
}

void SDLRendererGraphicsDriver::ClearRectangle(int /*x1*/, int /*y1*/, int /*x2*/, int /*y2*/, RGB* /*colorToUse*/)
{
  // TODO: but maybe is not necessary, as we use SDL_Renderer with accelerated gfx here?
  // See SDL_RenderDrawRect
}

SDLRendererGraphicsDriver::~SDLRendererGraphicsDriver()
{
  SDLRendererGraphicsDriver::UnInit();
}

void SDLRendererGraphicsDriver::UnInit()
{
  OnUnInit();
  ReleaseDisplayMode();
  DestroyVirtualScreen();

  if (_renderer)
  {
      SDL_DestroyRenderer(_renderer);
      _renderer = nullptr;
  }

  sys_window_destroy();
}

bool SDLRendererGraphicsDriver::SupportsGammaControl() 
{
  return _hasGamma;
}

void SDLRendererGraphicsDriver::SetGamma(int newGamma)
{
  if (!_hasGamma) { return; }

  Uint16 gamma_red[256];
  Uint16 gamma_green[256];
  Uint16 gamma_blue[256];

  for (int i = 0; i < 256; i++) {
    gamma_red[i] = std::min(((int)_defaultGammaRed[i] * newGamma) / 100, 0xffff);
    gamma_green[i] = std::min(((int)_defaultGammaGreen[i] * newGamma) / 100, 0xffff);
    gamma_blue[i] = std::min(((int)_defaultGammaBlue[i] * newGamma) / 100, 0xffff);
  }

  _gamma = newGamma;

  SDL_SetWindowGammaRamp(sys_get_window(), gamma_red, gamma_green, gamma_blue);
}

int SDLRendererGraphicsDriver::GetCompatibleBitmapFormat(int color_depth)
{
  return color_depth;
}

IDriverDependantBitmap *SDLRendererGraphicsDriver::CreateDDB()
{
    return new ALSoftwareBitmap();
}

IDriverDependantBitmap* SDLRendererGraphicsDriver::CreateDDB(int width, int height, int color_depth, int txflags)
{
  return new ALSoftwareBitmap(width, height, color_depth, txflags);
}

IDriverDependantBitmap* SDLRendererGraphicsDriver::CreateDDBFromBitmap(const Bitmap *bitmap, int txflags)
{
  // FIXME: find a way to avoid const_cast here;
  // note we cannot have const Bitmap in ALSoftwareBitmap, because it may be used as a render target...
  return new ALSoftwareBitmap(const_cast<Bitmap*>(bitmap), txflags);
}

IDriverDependantBitmap* SDLRendererGraphicsDriver::CreateRenderTargetDDB(int width, int height, int color_depth, int txflags)
{
    // For software renderer there's no difference between "texture" types.
    return new ALSoftwareBitmap(width, height, color_depth, txflags);
}

void SDLRendererGraphicsDriver::UpdateDDBFromBitmap(IDriverDependantBitmap *ddb, const Bitmap *bitmap, bool has_alpha)
{
    ALSoftwareBitmap *alSwBmp = (ALSoftwareBitmap*)ddb;
    alSwBmp->SetBitmap(const_cast<Bitmap *>(bitmap), has_alpha);
}

void SDLRendererGraphicsDriver::DestroyDDB(IDriverDependantBitmap* bitmap)
{
    delete (ALSoftwareBitmap*)bitmap;
}

void SDLRendererGraphicsDriver::InitSpriteBatch(size_t index, const SpriteBatchDesc &desc)
{
    if (_spriteBatches.size() <= index)
        _spriteBatches.resize(index + 1);
    ALSpriteBatch &batch = _spriteBatches[index];
    batch.ID = index;

    // Apply parent batch's settings, if preset;
    Rect viewport = desc.Viewport;
    SpriteTransform transform = desc.Transform;
    Bitmap *parent_surf = virtualScreen;
    if (desc.Parent != UINT32_MAX)
    {
        const auto &parent = _spriteBatches[desc.Parent];
        if (parent.Surface)
            parent_surf = parent.Surface.get();
        // NOTE: we prioritize parent's surface size as a dest viewport,
        // because parent may have a scheduled scaled blit.
        if (viewport.IsEmpty())
            viewport = parent_surf ? RectWH(parent_surf->GetSize()) : RectWH(parent.Viewport.GetSize());
    }
    else if (viewport.IsEmpty())
    {
        viewport = _srcRect;
    }

    // Calculate expected source surf size, based on dest viewport and scaling
    const int src_w = viewport.GetWidth() / transform.ScaleX;
    const int src_h = viewport.GetHeight() / transform.ScaleY;

    // Initialize batch surface, depending on the batch description.
    // Surface was prepared externally (common for room cameras)
    if (desc.Surface)
    {
        batch.Surface = desc.Surface;
        batch.Opaque = true;
        batch.IsParentRegion = false;
    }
    // In case something was not initialized
    else if (desc.Viewport.IsEmpty() || !virtualScreen)
    {
        batch.Surface.reset();
        batch.Opaque = false;
        batch.IsParentRegion = false;
    }
    // Drawing directly on a viewport without transformation (other than offset):
    // then make a subbitmap of the parent surface (virtualScreen or else).
    // Subbitmaps are clamped to the parent's bounds, so this is only valid if the
    // viewport is fully inside; otherwise the batch's surface would be smaller than
    // expected, and nested batches would get squeezed into it.
    else if (transform.ScaleX == 1.f && transform.ScaleY == 1.f && transform.Rotate == 0.f &&
             IsRectInsideRect(RectWH(parent_surf->GetSize()), viewport))
    {
        // We need this subbitmap for plugins, which use _stageVirtualScreen and are unaware of possible multiple viewports;
        // TODO: there could be ways to optimize this further, but best is to update plugin rendering hooks (and upgrade plugins)
        if (!batch.Surface || !batch.IsParentRegion ||
            (!batch.Surface->IsSameBitmap(parent_surf)) ||
            (batch.Surface->GetSize() != Size(src_w, src_h)) ||
            (batch.Surface->GetSubOffset() != viewport.GetLT()))
        {
            batch.Surface.reset(BitmapHelper::CreateSubBitmap(parent_surf, viewport));
        }
        batch.Opaque = true;
        batch.IsParentRegion = true;
        // Because we sub-bitmap to viewport, render offsets should account for that
        transform.X -= viewport.Left;
        transform.Y -= viewport.Top;
    }
    // No surface prepared and has transformation other than offset:
    // then create exclusive intermediate bitmap.
    else
    {
        if (!batch.Surface || batch.IsParentRegion || (batch.Surface->GetSize() != Size(src_w, src_h)))
        {
            batch.Surface.reset(new Bitmap(src_w, src_h, _srcColorDepth));
        }
        batch.Opaque = false;
        batch.IsParentRegion = false;
    }

    batch.Viewport = viewport;
    batch.Transform = transform;
}

void SDLRendererGraphicsDriver::ResetAllBatches()
{
    // NOTE: we don't release batches themselves here, only sprite lists.
    // This is because we cache batch surfaces, for performance reasons.
    _spriteList.clear();
}

void SDLRendererGraphicsDriver::DrawSprite(int x, int y, IDriverDependantBitmap* ddb)
{
    assert(ddb && ddb->IsValid());
    assert(_actSpriteBatch != UINT32_MAX);
    if (ddb && ddb->IsValid())
        _spriteList.push_back(ALDrawListEntry((ALSoftwareBitmap*)ddb, _actSpriteBatch, x, y));
}

void SDLRendererGraphicsDriver::AddRenderEvent(int evt, int param)
{
    assert(_actSpriteBatch != UINT32_MAX);
    _spriteList.push_back(ALDrawListEntry(nullptr, _actSpriteBatch, evt, param));
}

void SDLRendererGraphicsDriver::SetScreenFade(int /*red*/, int /*green*/, int /*blue*/)
{
    // TODO: was not necessary atm
    // TODO: checkme later
}

void SDLRendererGraphicsDriver::SetScreenTint(int red, int green, int blue)
{
    assert(_actSpriteBatch != UINT32_MAX);
    _tint_red = red; _tint_green = green; _tint_blue = blue;
    if (((_tint_red > 0) || (_tint_green > 0) || (_tint_blue > 0)) && (_srcColorDepth > 8))
    {
      _spriteList.push_back(
          ALDrawListEntry(reinterpret_cast<ALSoftwareBitmap*>(DRAWENTRY_TINT), _actSpriteBatch, 0, 0));
    }
}

void SDLRendererGraphicsDriver::SetStageScreen(const Size & /*sz*/, int /*x*/, int /*y*/)
{
    // unsupported, as using _stageVirtualScreen instead
}

void SDLRendererGraphicsDriver::RenderToBackBuffer()
{
    // Close unended batches, and issue a warning
    assert(_actSpriteBatch == UINT32_MAX);
    while (_actSpriteBatch != UINT32_MAX)
        EndSpriteBatch();

    if (_spriteBatchDesc.size() == 0)
    {
        ClearDrawLists();
        return; // no batches - no render
    }

    // Render all the sprite batches with necessary transformations
    //
    // NOTE: that's not immediately clear whether it would be faster to first draw upon a camera-sized
    // surface then stretch final result to the viewport on screen, or stretch-blit each individual
    // sprite right onto screen bitmap. We'd need to do proper profiling to know that.
    // An important thing is that Allegro does not provide stretching functions for drawing sprites
    // with blending and translucency; it seems you'd have to first stretch the original sprite onto a
    // temp buffer and then TransBlendBlt / LitBlendBlt it to the final destination. Of course, doing
    // that here would slow things down significantly, so if we ever go that way sprite caching will
    // be required (similarily to how AGS caches flipped/scaled object sprites now for).
    //

    const size_t last_batch_to_rend = _spriteBatchDesc.size() - 1;
    for (size_t cur_bat = 0u, last_bat = 0u, cur_spr = 0u; last_bat <= last_batch_to_rend;)
    {
        // Test if we are entering this batch (and not continuing after coming back from nested)
        if (cur_spr <= _spriteBatchRange[cur_bat].first)
        {
            const auto &batch = _spriteBatches[cur_bat];
            // Prepare the transparent surface
            if (batch.Surface && !batch.Opaque)
            {
#if AGS_PLATFORM_OS_VITA
                // ClearTransparent is a full-surface fill. On hardware the frame
                // time was seen to reach 150 ms with a single batch, so the
                // per-stage split matters: this fill is a prime suspect because
                // it is proportional to surface area, not to sprite count.
                extern uint64_t g_vita_clear_us;
                extern uint32_t g_vita_clear_calls;
                const uint64_t c0 = sceKernelGetProcessTimeWide();
                batch.Surface->ClearTransparent();
                g_vita_clear_us += sceKernelGetProcessTimeWide() - c0;
                g_vita_clear_calls++;
#else
                batch.Surface->ClearTransparent();
#endif
            }
        }

        // Render immediate batch sprites, if any, update cur_spr iterator
        if ((cur_spr < _spriteList.size()) && (cur_bat == _spriteList[cur_spr].node))
        {
            const auto &batch = _spriteBatches[cur_bat];
            const auto &batch_desc = _spriteBatchDesc[cur_bat];
            Bitmap *surface = batch.Surface.get();
            Bitmap *parent_surf = ((batch_desc.Parent != UINT32_MAX) && _spriteBatches[batch_desc.Parent].Surface) ?
                _spriteBatches[batch_desc.Parent].Surface.get() : virtualScreen;
            const Rect &viewport = batch.Viewport;
            const SpriteTransform &transform = batch.Transform;

            _rendSpriteBatch = batch.ID;
            parent_surf->SetClip(viewport); // CHECKME: this is not exactly correct?
#if AGS_PLATFORM_OS_VITA
            extern uint64_t g_vita_sprites_us;
            const uint64_t r0 = sceKernelGetProcessTimeWide();
#endif
            if (surface && !batch.IsParentRegion)
            {
                _stageVirtualScreen = surface;
                cur_spr = RenderSpriteBatch(batch, cur_spr, surface, transform.X, transform.Y);
            }
            else
            {
                _stageVirtualScreen = surface ? surface : parent_surf;
                cur_spr = RenderSpriteBatch(batch, cur_spr, _stageVirtualScreen, transform.X, transform.Y);
            }
#if AGS_PLATFORM_OS_VITA
            g_vita_sprites_us += sceKernelGetProcessTimeWide() - r0;
#endif
        }

        // Test if we're exiting current batch (and not going into nested ones):
        // if there's no sprites belonging to this batch (direct, or nested),
        // and if there's no nested batches (even if empty ones)
        const uint32_t was_bat = cur_bat;
        while ((cur_bat != UINT32_MAX) && (cur_spr >= _spriteBatchRange[cur_bat].second) &&
                ((last_bat == last_batch_to_rend) || (_spriteBatchDesc[last_bat + 1].Parent != cur_bat)))
        {
            const auto &batch = _spriteBatches[cur_bat];
            const auto &batch_desc = _spriteBatchDesc[cur_bat];
            Bitmap *surface = batch.Surface.get();
            Bitmap *parent_surf = ((batch_desc.Parent != UINT32_MAX) && _spriteBatches[batch_desc.Parent].Surface) ?
                _spriteBatches[batch_desc.Parent].Surface.get() : virtualScreen;
            const Rect &viewport = batch.Viewport;

            // If we're not drawing directly to the subregion of a parent surface,
            // then blit our own surface to the parent's
            if (surface && !batch.IsParentRegion)
            {
#if AGS_PLATFORM_OS_VITA
                extern uint64_t g_vita_stretch_us;
                extern uint32_t g_vita_stretch_calls;
                const uint64_t s0 = sceKernelGetProcessTimeWide();
#endif
#if AGS_PLATFORM_OS_VITA
                // Use a straight copy when no scaling is actually needed.
                //
                // StretchBlt runs the generic scaling blitter even for a 1:1
                // copy, walking every pixel through coordinate mapping. AGS
                // normally renders at native size, so the common case here is
                // an exact-size copy - and on a 333 MHz CPU an 800x600
                // per-pixel stretch that produces an identical image is pure
                // waste, measurable in the frame-time breakdown.
                if (batch.Opaque &&
                    (viewport.GetWidth() == surface->GetWidth()) &&
                    (viewport.GetHeight() == surface->GetHeight()))
                {
                    parent_surf->Blit(surface, 0, 0, viewport.Left, viewport.Top,
                        surface->GetWidth(), surface->GetHeight());
                }
                else
#endif
                {
                    parent_surf->StretchBlt(surface, viewport, batch.Opaque ? kBitmap_Copy : kBitmap_Transparency);
                }
#if AGS_PLATFORM_OS_VITA
                g_vita_stretch_us += sceKernelGetProcessTimeWide() - s0;
                g_vita_stretch_calls++;
#endif
            }

            // Back to the parent batch
            cur_bat = batch_desc.Parent;
        }

        // If we stayed at the same batch, this means that there are still nested batches;
        // if there's no batches in the stack left, this means we got to move forward anyway.
        if ((was_bat == cur_bat) || (cur_bat == UINT32_MAX))
        {
            cur_bat = ++last_bat;
        }
    }

    _stageVirtualScreen = virtualScreen;
    _rendSpriteBatch = UINT32_MAX;
#if AGS_PLATFORM_OS_VITA
    // Record how much drawing this frame actually did. Frame time alone says
    // "slow"; the sprite and batch counts say *why*, and distinguish "many
    // small sprites" (per-call overhead) from "one huge full-screen blend"
    // (raw pixel throughput), which need completely different optimisations.
    //
    // NOTE: the per-frame size list is NOT reset here. It is reset only after a
    // report is emitted. Resetting it at frame start meant the reporter always
    // saw an empty list, because the reset for the next frame ran before the
    // 5-second report.
    {
        extern uint32_t g_vita_sprites_this_frame;
        extern uint32_t g_vita_batches_this_frame;
        g_vita_sprites_this_frame = (uint32_t)_spriteList.size();
        g_vita_batches_this_frame = (uint32_t)_spriteBatchDesc.size();
    }
#endif
    ClearDrawLists();
}

size_t SDLRendererGraphicsDriver::RenderSpriteBatch(const ALSpriteBatch &batch, size_t from, Bitmap *surface, int surf_offx, int surf_offy)
{
  for (; (from < _spriteList.size()) && (_spriteList[from].node == batch.ID); ++from)
  {
    const auto &sprite = _spriteList[from];
    if (sprite.ddb == nullptr)
    {
      if (_spriteEvtCallback)
        _spriteEvtCallback(sprite.x, sprite.y);
      else
        throw Ali3DException("Unhandled attempt to draw null sprite");
      // Stage surface could have been replaced by plugin
      surface = _stageVirtualScreen;
      continue;
    }
    else if (sprite.ddb == reinterpret_cast<ALSoftwareBitmap*>(DRAWENTRY_TINT))
    {
      // draw screen tint fx
      set_trans_blender(_tint_red, _tint_green, _tint_blue, 0);
      surface->LitBlendBlt(surface, 0, 0, 128);
      continue;
    }

    ALSoftwareBitmap* bitmap = sprite.ddb;
    int drawAtX = sprite.x + surf_offx;
    int drawAtY = sprite.y + surf_offy;
    const int alpha = bitmap->GetAlpha();
    const bool has_alpha = bitmap->HasAlpha();
    const bool is_opaque = bitmap->IsOpaque();
    const Bitmap *native_bmp = bitmap->GetBitmap();

    if (alpha == 0) {} // fully transparent, do nothing
    else if (is_opaque && (native_bmp == surface) && (alpha == 255)) {}
    else if (is_opaque)
    {
#if AGS_PLATFORM_OS_VITA
        // Per-blit accounting.
        //
        // Frame time scales far worse than the sprite count (3 sprites = 17 ms,
        // 7 sprites = 151 ms), which cannot be explained by "N full-screen
        // blends". Recording the pixel area of every blit, split by operation,
        // shows whether a few large surfaces or many small ones dominate - and
        // the two need different fixes.
        {
            extern uint64_t g_vita_blit_opaque_us;
            extern uint64_t g_vita_blit_opaque_px;
            extern uint32_t g_vita_blit_opaque_n;
            const uint64_t b0 = sceKernelGetProcessTimeWide();
            surface->Blit(native_bmp, 0, 0, drawAtX, drawAtY, native_bmp->GetWidth(), native_bmp->GetHeight());
            g_vita_blit_opaque_us += sceKernelGetProcessTimeWide() - b0;
            g_vita_blit_opaque_px += (uint64_t)native_bmp->GetWidth() * native_bmp->GetHeight();
            g_vita_blit_opaque_n++;
        }
#else
        surface->Blit(native_bmp, 0, 0, drawAtX, drawAtY, native_bmp->GetWidth(), native_bmp->GetHeight());
#endif
        // TODO: we need to also support non-masked translucent blend, but...
        // Allegro 4 **does not have such function ready** :( (only masked blends, where it skips magenta pixels);
        // I am leaving this problem for the future, as coincidentally software mode does not need this atm.
    }
    else if (has_alpha)
    {
      if (alpha == 255) // no global alpha, simple alpha blend
        set_alpha_blender();
      else
        set_blender_mode(nullptr, nullptr, _trans_alpha_blender32, 0, 0, 0, alpha);

#if AGS_PLATFORM_OS_VITA
        {
            extern uint64_t g_vita_blit_alpha_us;
            extern uint64_t g_vita_blit_alpha_px;
            extern uint32_t g_vita_blit_alpha_n;
            extern uint64_t g_vita_bigblits;
            extern uint64_t g_vita_opaque_skips;
            extern uint64_t g_vita_trans_skips;
            extern uint32_t g_vita_diag_w[8];
            extern uint32_t g_vita_diag_h[8];
            extern uint32_t g_vita_diag_op[8];   // percent of pixels with alpha==255
            extern uint32_t g_vita_diag_zr[8];   // percent of pixels with alpha==0
            extern uint32_t g_vita_diag_ga[8];   // the DDB's global alpha
            extern uint32_t g_vita_diag_skip[8]; // 1 if the copy fast path was used
            extern uint32_t g_vita_diag_n;

            // Skip the per-pixel blend when the source is fully opaque or fully
            // transparent.
            //
            // For a source pixel with alpha 255 the blend is an identity
            // (_blender_alpha32 gives dst + (src-dst)*256/256 == src), so a copy
            // is bit-identical. For alpha 0 it is also an identity in the other
            // direction (dst + (src-dst)*0/256 == dst), so the pixel can simply
            // be skipped.
            //
            // Both cases are common here and both are pure waste of a
            // full-screen pass. The device trace showed, on one menu frame:
            //   573x644  81% opaque, 17% fully transparent  -> 2% needs blending
            //   696x313  82% opaque
            //   711x594  77% opaque, 15% fully transparent
            //   800x600   0% opaque, 100% fully transparent -> blend changes nothing
            // That last one alone is 480,000 blended pixels per frame that cannot
            // alter a single pixel.
            const int src_state = (alpha == 255) ? bitmap->SourceOpacityClass() : 0;
            const bool all_opaque = (src_state == 2);
            const bool all_transparent = (src_state == 3);

            int tot = 0, op = 0, zr = 0, ot = 0;
            const bool sampled = bitmap->ProbeAlphaStats(tot, op, zr, ot);

            if (g_vita_diag_n < 8)
            {
                g_vita_diag_w[g_vita_diag_n] = (uint32_t)native_bmp->GetWidth();
                g_vita_diag_h[g_vita_diag_n] = (uint32_t)native_bmp->GetHeight();
                g_vita_diag_op[g_vita_diag_n] = sampled ? (uint32_t)(op * 100 / (tot ? tot : 1)) : 0;
                g_vita_diag_zr[g_vita_diag_n] = sampled ? (uint32_t)(zr * 100 / (tot ? tot : 1)) : 0;
                g_vita_diag_ga[g_vita_diag_n] = (uint32_t)alpha;
                g_vita_diag_skip[g_vita_diag_n] = all_opaque ? 1u : 0u;
                g_vita_diag_n++;
            }

            const uint64_t b0 = sceKernelGetProcessTimeWide();
            if (all_opaque)
            {
                surface->Blit(native_bmp, 0, 0, drawAtX, drawAtY,
                    native_bmp->GetWidth(), native_bmp->GetHeight());
                g_vita_opaque_skips++;
            }
            else if (all_transparent)
            {
                // Nothing to do: every source pixel contributes nothing.
                g_vita_trans_skips++;
            }
            else
            {
                surface->TransBlendBlt(native_bmp, drawAtX, drawAtY);
            }
            g_vita_blit_alpha_us += sceKernelGetProcessTimeWide() - b0;
            g_vita_blit_alpha_px += (uint64_t)native_bmp->GetWidth() * native_bmp->GetHeight();
            g_vita_blit_alpha_n++;
            if (native_bmp->GetWidth() * native_bmp->GetHeight() >= (800 * 600 * 3 / 4))
                g_vita_bigblits++;
        }
#else
      surface->TransBlendBlt(native_bmp, drawAtX, drawAtY);
#endif
    }
    else
    {
#if AGS_PLATFORM_OS_VITA
        {
            extern uint64_t g_vita_blit_trans_us;
            extern uint64_t g_vita_blit_trans_px;
            extern uint32_t g_vita_blit_trans_n;
            const uint64_t b0 = sceKernelGetProcessTimeWide();
            GfxUtil::DrawSpriteWithTransparency(surface, native_bmp, drawAtX, drawAtY, alpha);
            g_vita_blit_trans_us += sceKernelGetProcessTimeWide() - b0;
            g_vita_blit_trans_px += (uint64_t)native_bmp->GetWidth() * native_bmp->GetHeight();
            g_vita_blit_trans_n++;
        }
#else
      // here _transparency is used as alpha (between 1 and 254), but 0 means opaque!
      GfxUtil::DrawSpriteWithTransparency(surface, native_bmp, drawAtX, drawAtY,
          alpha);
#endif
    }
  }
  return from;
}

void SDLRendererGraphicsDriver::BlitToTexture()
{
    // Guard against a failed SDL_CreateTexture(): without this the first
    // SDL_LockTexture(NULL, ...) aborts the process.
    if (_screenTex == nullptr || virtualScreen == nullptr || _fakeTexBitmap == nullptr)
        return;

    void *pixels = nullptr;
    int pitch = 0;
    auto res = SDL_LockTexture(_screenTex, NULL, &pixels, &pitch);
    if (res != 0) { return; }

    const int vwidth = virtualScreen->GetWidth();
    const int vheight = virtualScreen->GetHeight();

#if AGS_PLATFORM_OS_VITA
    // Fast path: straight copy when the formats already match.
    //
    // The generic path below hands the job to Allegro's blit(), which walks
    // every pixel through the blitter machinery to convert colour depths. The
    // Cat Lady runs at 800x600x32 and the texture is ARGB8888, so there is
    // nothing to convert - the conversion is pure overhead, 480,000 pixels of
    // it, every single frame, on a 333 MHz CPU. That is the main reason the
    // port rendered as a slideshow.
    //
    // Both sides are 32bpp and in the same byte order here, so the whole frame
    // is a row-wise memcpy. The row loop (rather than one big copy) is required
    // because the texture pitch may exceed the bitmap's own line length.
    if (virtualScreen->GetColorDepth() == 32)
    {
        const size_t src_pitch = static_cast<size_t>(virtualScreen->GetPitch());
        const unsigned char *src = virtualScreen->GetData();
        unsigned char *dst = static_cast<unsigned char *>(pixels);
        const size_t row_bytes = static_cast<size_t>(vwidth) * 4u;
        if (src && (row_bytes <= src_pitch) &&
            (row_bytes <= static_cast<size_t>(pitch)))
        {
            for (int y = 0; y < vheight; ++y)
                memcpy(dst + static_cast<size_t>(y) * pitch,
                       src + static_cast<size_t>(y) * src_pitch, row_bytes);
            SDL_UnlockTexture(_screenTex);
            return;
        }
    }
#endif

    // Because the virtual screen may be of any color depth,
    // we wrap texture pixels in a fake bitmap here and call
    // standard blit operation, for simplicity sake.
    if ((_lastTexPixels != pixels) || (_lastTexPitch != pitch)) {
        attach_bitmap_data(_fakeTexBitmap, pixels, pitch * vheight, pitch, nullptr);
        _lastTexPixels = (unsigned char *)pixels;
        _lastTexPitch = pitch;
    }

    blit(virtualScreen->GetAllegroBitmap(), _fakeTexBitmap, 0, 0, 0, 0, vwidth, vheight);

    SDL_UnlockTexture(_screenTex);
}

void SDLRendererGraphicsDriver::Present(int xoff, int yoff, GraphicFlip flip)
{
    if (!_renderer) { return; }

    SDL_RendererFlip sdl_flip;
    switch (flip)
    {
    case kFlip_Horizontal: sdl_flip = SDL_FLIP_HORIZONTAL; break;
    case kFlip_Vertical: sdl_flip = SDL_FLIP_VERTICAL; break;
    case kFlip_Both: sdl_flip = (SDL_RendererFlip)(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL); break;
    default: sdl_flip = SDL_FLIP_NONE; break;
    }

    const uint32_t tb0 = SDL_GetTicks();
    BlitToTexture();
    const uint32_t tb1 = SDL_GetTicks();

    SDL_SetRenderDrawColor(_renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(_renderer);

    int xoff_final = _scaling.X.ScalePt(xoff);
    int yoff_final = _scaling.Y.ScalePt(yoff);

    SDL_Rect dst;
    dst.x = xoff_final;
    dst.y = yoff_final;
    dst.w = _dstRect.GetWidth();
    dst.h = _dstRect.GetHeight();
    SDL_RenderCopyEx(_renderer, _screenTex, nullptr, &dst, 0.0, nullptr, sdl_flip);

#if AGS_PLATFORM_OS_VITA
    {
        // Accumulate the texture-upload share of the present cost.
        extern uint64_t g_vita_blit_ms;
        extern uint32_t g_vita_blit_calls;
        g_vita_blit_ms += (tb1 - tb0);
        g_vita_blit_calls++;
    }
#endif
    SDL_RenderPresent(_renderer);
}

void SDLRendererGraphicsDriver::Render(int xoff, int yoff, GraphicFlip flip)
{
#if AGS_PLATFORM_OS_VITA
    // Frame-time breakdown.
    //
    // "It runs at 3 fps" is not a diagnosis: three very different things can
    // dominate a frame - the sprite blitting in RenderToBackBuffer(), the
    // pixel copy into the texture, or the GPU present - and they need opposite
    // fixes. Log the split periodically so the next step is chosen from
    // measurements instead of guesses.
    //
    // NOTE: the per-stage accumulators are NOT reset here. They are reset only
    // after a report is emitted, because they accumulate over the whole report
    // window (many frames). Resetting them per frame made every stage read 0
    // while the frame total was 12 ms, which is the bug this comment exists to
    // prevent from coming back.
    static uint32_t s_last_report = 0;
    static uint32_t s_frames = 0;
    static uint64_t s_t_backbuffer = 0, s_t_present = 0;
    static uint32_t s_worst_backbuffer = 0, s_worst_present = 0;

    const uint32_t t0 = SDL_GetTicks();
    RenderToBackBuffer();
    const uint32_t t1 = SDL_GetTicks();
    Present(xoff, yoff, flip);
    const uint32_t t2 = SDL_GetTicks();

    const uint32_t d_backbuffer = t1 - t0;
    const uint32_t d_present = t2 - t1;
    s_frames++;
    s_t_backbuffer += d_backbuffer;
    s_t_present += d_present;
    if (d_backbuffer > s_worst_backbuffer) s_worst_backbuffer = d_backbuffer;
    if (d_present > s_worst_present) s_worst_present = d_present;

    if (t2 - s_last_report >= 5000u)
    {
        if (s_frames > 0)
        {
            char buf[320];
            snprintf(buf, sizeof(buf),
                "[perf] %u fr: bb=%u spr=%u | alpha %ux(%u big)/%upx/%ums opaque %ux/%upx trans %ux",
                (unsigned)s_frames,
                (unsigned)(s_t_backbuffer / s_frames),
                (unsigned)(g_vita_sprites_us / s_frames / 1000u),
                (unsigned)(g_vita_blit_alpha_n / s_frames),
                (unsigned)(g_vita_bigblits / s_frames),
                (unsigned)(g_vita_blit_alpha_px / s_frames / 1000u),
                (unsigned)(g_vita_blit_alpha_us / s_frames / 1000u),
                (unsigned)(g_vita_blit_opaque_n / s_frames),
                (unsigned)(g_vita_blit_opaque_px / s_frames / 1000u),
                (unsigned)(g_vita_blit_trans_n / s_frames));
            SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
                SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
            if (fd >= 0) { sceIoWrite(fd, buf, (unsigned)strlen(buf));
                           sceIoWrite(fd, "\n", 1); sceIoClose(fd); }
            // Second line: the sizes of this frame's alpha-blended sprites.
            {
                char szbuf[256];
                int n = snprintf(szbuf, sizeof(szbuf), "[blits]");
                for (uint32_t k = 0; k < g_vita_diag_n && n < (int)sizeof(szbuf) - 28; ++k)
                    n += snprintf(szbuf + n, sizeof(szbuf) - n, " %ux%u[op%u%%/z%u%%/ga%u%s]",
                        (unsigned)g_vita_diag_w[k], (unsigned)g_vita_diag_h[k],
                        (unsigned)g_vita_diag_op[k], (unsigned)g_vita_diag_zr[k],
                        (unsigned)g_vita_diag_ga[k],
                        g_vita_diag_skip[k] ? "/COPY" : "/BLEND");
                SceUID f2 = sceIoOpen("ux0:data/TheCatLady/boot.log",
                    SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
                if (f2 >= 0) { sceIoWrite(f2, szbuf, (unsigned)strlen(szbuf));
                               sceIoWrite(f2, "\n", 1); sceIoClose(f2); }
            }
        }
        s_last_report = t2;
        s_frames = 0; s_t_backbuffer = 0; s_t_present = 0;
        s_worst_backbuffer = 0; s_worst_present = 0;
        g_vita_blit_ms = 0;
        g_vita_blit_calls = 0;
        g_vita_clear_us = 0;
        g_vita_sprites_us = 0;
        g_vita_stretch_us = 0;
        g_vita_clear_calls = 0;
        g_vita_stretch_calls = 0;
        g_vita_blit_opaque_us = 0;
        g_vita_blit_opaque_px = 0;
        g_vita_blit_opaque_n = 0;
        g_vita_blit_alpha_us = 0;
        g_vita_blit_alpha_px = 0;
        g_vita_blit_alpha_n = 0;
        g_vita_blit_trans_us = 0;
        g_vita_blit_trans_px = 0;
        g_vita_blit_trans_n = 0;
        g_vita_bigblits = 0;
        g_vita_diag_n = 0;
        for (int k = 0; k < 8; ++k)
        {
            g_vita_diag_w[k] = 0; g_vita_diag_h[k] = 0;
            g_vita_diag_op[k] = 0; g_vita_diag_zr[k] = 0;
            g_vita_diag_ga[k] = 0; g_vita_diag_skip[k] = 0;
        }
        g_vita_opaque_skips = 0;
        g_vita_trans_skips = 0;

    }
#else
    RenderToBackBuffer();
    Present(xoff, yoff, flip);
#endif
}

void SDLRendererGraphicsDriver::Render()
{
    Render(0, 0, kFlip_None);
}

void SDLRendererGraphicsDriver::Render(IDriverDependantBitmap *target)
{
    SetMemoryBackBuffer(((ALSoftwareBitmap*)target)->GetBitmap());
    RenderToBackBuffer();
    SetMemoryBackBuffer(nullptr);
}

Bitmap *SDLRendererGraphicsDriver::GetMemoryBackBuffer()
{
    return virtualScreen;
}

void SDLRendererGraphicsDriver::SetMemoryBackBuffer(Bitmap *backBuffer)
{
    // We need to also test internal AL BITMAP pointer, because we may receive it raw from plugin,
    // in which case the Bitmap object may be a different wrapper over our own virtual screen.
    if (backBuffer && (backBuffer->GetAllegroBitmap() != _origVirtualScreen->GetAllegroBitmap()))
    {
        virtualScreen = backBuffer;
    }
    else
    {
        virtualScreen = _origVirtualScreen.get();
    }
    _stageVirtualScreen = virtualScreen;

    // Reset old virtual screen's subbitmaps;
    // NOTE: this MUST NOT be called in the midst of the RenderSpriteBatches!
    assert(_rendSpriteBatch == UINT32_MAX);
    if (_rendSpriteBatch != UINT32_MAX)
        return;
    for (auto &batch : _spriteBatches)
    {
        if (batch.IsParentRegion)
            batch.Surface.reset();
    }
}

Bitmap *SDLRendererGraphicsDriver::GetStageBackBuffer(bool /*mark_dirty*/)
{
    return _stageVirtualScreen;
}

void SDLRendererGraphicsDriver::SetStageBackBuffer(Bitmap *backBuffer)
{
    Bitmap *cur_stage = (_rendSpriteBatch == UINT32_MAX) ?
        virtualScreen :
        _spriteBatches[_rendSpriteBatch].Surface.get();
    // We need to also test internal AL BITMAP pointer, because we may receive it raw from plugin,
    // in which case the Bitmap object may be a different wrapper over our own virtual screen.
    if (backBuffer && (backBuffer->GetAllegroBitmap() != cur_stage->GetAllegroBitmap()))
        _stageVirtualScreen = backBuffer;
    else
        _stageVirtualScreen = cur_stage;
}

void SDLRendererGraphicsDriver::GetCopyOfScreenIntoDDB(IDriverDependantBitmap *target, uint32_t /*batch_skip_filter*/)
{
    Bitmap *dst_bmp = ((ALSoftwareBitmap*)target)->GetBitmap();
    dst_bmp->Blit(virtualScreen);
}

bool SDLRendererGraphicsDriver::GetCopyOfScreenIntoBitmap(Bitmap *destination, const Rect *src_rect,
    bool at_native_res, GraphicResolution *want_fmt, uint32_t /*batch_skip_filter*/)
{
  (void)at_native_res; // software driver always renders at native resolution at the moment
  // software filter is taught to copy to any size, so only check color depth
  if (destination->GetColorDepth() != _srcColorDepth)
  {
    if (want_fmt)
        *want_fmt = GraphicResolution(destination->GetWidth(), destination->GetHeight(), _srcColorDepth);
    return false;
  }

  Rect copy_from = src_rect ? *src_rect : _srcRect;
  if (destination->GetSize() == copy_from.GetSize())
  {
    destination->Blit(virtualScreen, copy_from.Left, copy_from.Top, 0, 0, copy_from.GetWidth(), copy_from.GetHeight());
  }
  else
  {
    destination->StretchBlt(virtualScreen, copy_from, RectWH(destination->GetSize()));
  }
  return true;
}

// add the alpha values together, used for compositing alpha images
// TODO: why is this here, move to gfx/blender? check if there's already similar function there
static uint32_t _trans_alpha_blender32(uint32_t x, uint32_t y, uint32_t n)
{
   uint32_t res, g;

   n = (n * geta32(x)) / 256;

   if (n)
      n++;

   res = ((x & 0xFF00FF) - (y & 0xFF00FF)) * n / 256 + y;
   y &= 0xFF00;
   x &= 0xFF00;
   g = (x - y) * n / 256 + y;

   res &= 0xFF00FF;
   g &= 0xFF00;

   return res | g;
}

bool SDLRendererGraphicsDriver::SetVsyncImpl(bool enabled, bool &vsync_res)
{
#if SDL_VERSION_ATLEAST(2, 0, 18)
#if AGS_PLATFORM_OS_VITA
    // Skip the whole call when the value is already what was asked for.
    //
    // ac/draw.cpp calls SetVsync() once per frame. On this platform it asks for
    // "off" every time (vsync is forced off for the reasons documented there),
    // so without this early-out every single frame re-entered SDL_RenderSetVSync
    // and then re-ran SetGamma(), which rebuilds three 256-entry ramps and calls
    // SDL_SetWindowGammaRamp - all to reach the state the driver is already in.
    // Cheap individually, but it is per-frame work that produces nothing.
    if (_mode.Vsync == enabled)
    {
        vsync_res = enabled;
        return true;
    }
#endif
    if (SDL_RenderSetVSync(_renderer, enabled) == 0) // 0 on success
    {
        // gamma might be lost after changing vsync mode at fullscreen
        SetGamma(_gamma);
        SDL_RendererInfo info;
        SDL_GetRendererInfo(_renderer, &info);
        vsync_res = (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        return true;
    }
    Debug::Printf(kDbgMsg_Warn, "SDLRenderer: SetVsync (%d) failed: %s", enabled, SDL_GetError());
#endif // SDL_VERSION_ATLEAST(2, 0, 18)
    return false;
}

SDLRendererGraphicsFactory *SDLRendererGraphicsFactory::_factory = nullptr;

SDLRendererGraphicsFactory::~SDLRendererGraphicsFactory()
{
    _factory = nullptr;
}

size_t SDLRendererGraphicsFactory::GetFilterCount() const
{
    return 2;
}

const GfxFilterInfo *SDLRendererGraphicsFactory::GetFilterInfo(size_t index) const
{
    switch (index)
    {
    case 0:
        return &SDLRendererGfxFilter::FilterInfo;
    case 1:
        return &SDLRendererAAGfxFilter::FilterInfo;
    default:
        return nullptr;
    }
}

String SDLRendererGraphicsFactory::GetDefaultFilterID() const
{
    return SDLRendererGfxFilter::FilterInfo.Id;
}

/* static */ SDLRendererGraphicsFactory *SDLRendererGraphicsFactory::GetFactory()
{
    if (!_factory)
        _factory = new SDLRendererGraphicsFactory();
    return _factory;
}

SDLRendererGraphicsDriver *SDLRendererGraphicsFactory::EnsureDriverCreated()
{
    if (!_driver)
        _driver = new SDLRendererGraphicsDriver();
    return _driver;
}

SDLRendererGfxFilter *SDLRendererGraphicsFactory::CreateFilter(const String &id)
{
    if (SDLRendererGfxFilter::FilterInfo.Id.CompareNoCase(id) == 0)
        return new SDLRendererGfxFilter();
    if (SDLRendererAAGfxFilter::FilterInfo.Id.CompareNoCase(id) == 0)
        return new SDLRendererAAGfxFilter();
    return nullptr;
}

} // namespace ALSW
} // namespace Engine
} // namespace AGS
