//=============================================================================
//
// Adventure Game Studio (AGS) - PlayStation Vita GPU Graphics Driver
//
// Composites all AGS sprite batches directly on the PS Vita PowerVR SGX543MP4+
// GPU through SDL2's native "VITA gxm" renderer (SDL_Renderer + SDL_Texture),
// avoiding CPU-side software alpha blending completely.
//
//=============================================================================
#include "platform/platform.h"

#if AGS_PLATFORM_OS_VITA

#include "gfx/ali3dvitagxm.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stack>

#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include "debug/out.h"
#include "ac/draw.h"
#include "gfx/ali3dexception.h"
#include "gfx/gfxfilter_aa_sdl_renderer.h"
#include "gfx/gfxfilter_sdl_renderer.h"
#include "platform/base/agsplatformdriver.h"
#include "platform/base/sys_main.h"

extern RGB palette[256];
extern int displayed_room;
extern const char *volatile g_vita_stage;

namespace AGS
{
namespace Engine
{
namespace VITAGXM
{

using namespace Common;

namespace
{
// SceGxm supports linear textures up to 4096x4096; tiling at 2048 keeps
// individual CDRAM allocations compact and handles arbitrary room widths.
const int kMaxTileDim = 2048;

inline uint8_t clamp_u8(int v)
{
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

inline SDL_ScaleMode get_filter_scale_mode(const PSDLRenderFilter &filter, bool smooth)
{
    if (smooth)
        return SDL_ScaleModeLinear;
    if (filter)
        return filter->GetScaleMode();
    return SDL_ScaleModeNearest;
}

void vita_gxm_log(const char *line)
{
    SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
        SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd >= 0)
    {
        sceIoWrite(fd, line, static_cast<unsigned>(strlen(line)));
        sceIoWrite(fd, "\n", 1);
        sceIoClose(fd);
    }
}
} // namespace

// ----------------------------------------------------------------------------
// VitaGXMTexture
// ----------------------------------------------------------------------------

VitaGXMTexture::~VitaGXMTexture()
{
    const bool renderer_alive = (_rendererGuard && (*_rendererGuard != nullptr));
    if (renderer_alive)
    {
        const char *prev_stage = g_vita_stage;
        g_vita_stage = "rnd_destroy_tex";
        for (auto &t : _tiles)
        {
            if (t.sdlTex)
            {
                SDL_DestroyTexture(t.sdlTex);
                t.sdlTex = nullptr;
            }
        }
        g_vita_stage = prev_stage;
    }
    _tiles.clear();
}

// ----------------------------------------------------------------------------
// VitaGXMGraphicsDriver
// ----------------------------------------------------------------------------

VitaGXMGraphicsDriver::VitaGXMGraphicsDriver()
    : _rendererGuard(std::make_shared<SDL_Renderer*>(nullptr))
{
    // Match SDL_PIXELFORMAT_ARGB8888 (little-endian: 0xAARRGGBB)
    _vmem_a_shift_32 = 24;
    _vmem_r_shift_32 = 16;
    _vmem_g_shift_32 = 8;
    _vmem_b_shift_32 = 0;
}

VitaGXMGraphicsDriver::~VitaGXMGraphicsDriver()
{
    VitaGXMGraphicsDriver::UnInit();
}

bool VitaGXMGraphicsDriver::IsModeSupported(const DisplayMode &mode)
{
    if (mode.Width <= 0 || mode.Height <= 0)
    {
        SDL_SetError("Invalid resolution parameters: %d x %d", mode.Width, mode.Height);
        return false;
    }
    if (mode.ColorDepth != 32)
    {
        SDL_SetError("Display colour depth not supported: %d", mode.ColorDepth);
        return false;
    }
    return true;
}

int VitaGXMGraphicsDriver::GetDisplayDepthForNativeDepth(int /*native_color_depth*/) const
{
    return 32;
}

IGfxModeList *VitaGXMGraphicsDriver::GetSupportedModeList(int display_index, int color_depth)
{
    std::vector<DisplayMode> modes;
    sys_get_desktop_modes(display_index, modes, color_depth);
    if (modes.empty() && color_depth == 32)
    {
        sys_get_desktop_modes(display_index, modes, 24);
        for (auto &m : modes) { m.ColorDepth = 32; }
    }
    return new VitaGXMModeList(modes);
}

PGfxFilter VitaGXMGraphicsDriver::GetGraphicsFilter() const
{
    return _filter;
}

void VitaGXMGraphicsDriver::SetGraphicsFilter(PSDLRenderFilter filter)
{
    _filter = std::move(filter);
    if (_filter)
        _filter->InitSDLHint();
    OnSetFilter();
}

bool VitaGXMGraphicsDriver::SetDisplayMode(const DisplayMode &mode)
{
    ReleaseDisplayMode();

    if (_initGfxCallback != nullptr)
        _initGfxCallback(nullptr);

    if (!IsModeSupported(mode))
        return false;

    _capsVsync = true;

    SDL_Window *window = sys_get_window();
    if (!window)
    {
        window = sys_window_create("", mode.DisplayIndex, mode.Width, mode.Height, mode.Mode);

        Uint32 rendererFlags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE;
        if (mode.Vsync)
            rendererFlags |= SDL_RENDERER_PRESENTVSYNC;

        // CRITICAL: enable SDL2 render batching so all sprite quads in a frame
        // submit inside ONE SceGxm scene (sceGxmBeginScene..sceGxmEndScene).
        SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");
        _renderer = SDL_CreateRenderer(window, -1, rendererFlags);
        if (_renderer == nullptr)
        {
            Debug::Printf(kDbgMsg_Error,
                "VitaGXM: SDL_CreateRenderer failed: %s", SDL_GetError());
            platform->WriteStdOut("[gxm] SDL_CreateRenderer FAILED: %s", SDL_GetError());
            if (window)
            {
                sys_window_destroy();
                window = nullptr;
            }
            return false;
        }
        *_rendererGuard = _renderer;
        platform->WriteStdOut("[gxm] SDL_CreateRenderer OK (GPU batching enabled)");

        SDL_RendererInfo rinfo{};
        if (SDL_GetRendererInfo(_renderer, &rinfo) == 0)
        {
            Debug::Printf(kDbgMsg_Info, "Created SDL Renderer: %s (GPU mode)", rinfo.name);
            platform->WriteStdOut("[gxm] renderer: %s flags=0x%x max_tex=%dx%d",
                rinfo.name, (unsigned)rinfo.flags, rinfo.max_texture_width, rinfo.max_texture_height);
            if (rendererFlags & SDL_RENDERER_PRESENTVSYNC)
            {
                _capsVsync = (rinfo.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
            }
        }
    }
    else
    {
        sys_window_set_style(mode.Mode, Size(mode.Width, mode.Height));
        sys_window_bring_to_front();
    }

    if (_renderer != nullptr)
    {
        const int log_w = !_srcRect.IsEmpty() ? _srcRect.GetWidth() : mode.Width;
        const int log_h = !_srcRect.IsEmpty() ? _srcRect.GetHeight() : mode.Height;
        SDL_RenderSetLogicalSize(_renderer, log_w, log_h);
    }

    OnInit();
    DisplayMode set_mode = mode;
    set_mode.DisplayIndex = sys_get_window_display_index();
    if ((_fullscreenDisplay < 0) || set_mode.IsRealFullscreen())
        _fullscreenDisplay = set_mode.DisplayIndex;
    OnModeSet(set_mode);
    return true;
}

void VitaGXMGraphicsDriver::UpdateDeviceScreen(const Size &screen_sz)
{
    _mode.Width = screen_sz.Width;
    _mode.Height = screen_sz.Height;
    if (_renderer != nullptr)
    {
        const int log_w = !_srcRect.IsEmpty() ? _srcRect.GetWidth() : _mode.Width;
        const int log_h = !_srcRect.IsEmpty() ? _srcRect.GetHeight() : _mode.Height;
        SDL_RenderSetLogicalSize(_renderer, log_w, log_h);
    }
}

bool VitaGXMGraphicsDriver::SetNativeResolution(const GraphicResolution &native_res)
{
    OnSetNativeRes(native_res);
    if (_renderer != nullptr && !_srcRect.IsEmpty())
    {
        SDL_RenderSetLogicalSize(_renderer, _srcRect.GetWidth(), _srcRect.GetHeight());
    }
    return !_srcRect.IsEmpty();
}

bool VitaGXMGraphicsDriver::SetRenderFrame(const Rect &dst_rect)
{
    OnSetRenderFrame(dst_rect);
    return !_dstRect.IsEmpty();
}

void VitaGXMGraphicsDriver::ReleaseDisplayMode()
{
    OnModeReleased();
    ClearDrawLists();
    ClearDrawBackups();
    DestroyFxPool();
    DestroyAllStageScreens();
    sys_window_set_style(kWnd_Windowed);
}

void VitaGXMGraphicsDriver::UnInit()
{
    OnUnInit();
    ReleaseDisplayMode();

    if (_rendererGuard)
        *_rendererGuard = nullptr;

    if (_renderer)
    {
        SDL_DestroyRenderer(_renderer);
        _renderer = nullptr;
    }

    sys_window_destroy();
}

int VitaGXMGraphicsDriver::GetCompatibleBitmapFormat(int color_depth)
{
    if (color_depth == 8)
        return 8;
    if (color_depth > 8 && color_depth <= 16)
        return 16;
    return 32;
}

uint64_t VitaGXMGraphicsDriver::GetAvailableTextureMemory()
{
    SceKernelFreeMemorySizeInfo mi;
    memset(&mi, 0, sizeof(mi));
    mi.size = sizeof(mi);
    if (sceKernelGetFreeMemorySize(&mi) == 0 && mi.size_cdram > 0)
    {
        return static_cast<uint64_t>(mi.size_cdram);
    }
    return 64u * 1024u * 1024u;
}

IDriverDependantBitmap *VitaGXMGraphicsDriver::CreateDDB()
{
    return new VitaGXMBitmap();
}

IDriverDependantBitmap *VitaGXMGraphicsDriver::CreateDDB(int width, int height, int color_depth, int txflags)
{
    if (color_depth != GetCompatibleBitmapFormat(color_depth))
        throw Ali3DException("VitaGXM CreateDDB: bitmap colour depth not supported");
    auto *tx = static_cast<VitaGXMTexture*>(CreateTexture(width, height, color_depth, txflags));
    if (!tx)
        return nullptr;
    auto *ddb = new VitaGXMBitmap(width, height, color_depth, txflags);
    ddb->SetTexture(std::shared_ptr<VitaGXMTexture>(tx));
    return ddb;
}

IDriverDependantBitmap *VitaGXMGraphicsDriver::CreateDDB(std::shared_ptr<Texture> txdata, int txflags)
{
    auto *ddb = new VitaGXMBitmap();
    ddb->AttachData(std::move(txdata), txflags);
    return ddb;
}

IDriverDependantBitmap *VitaGXMGraphicsDriver::CreateRenderTargetDDB(int width, int height, int color_depth, int txflags)
{
    if (color_depth != GetCompatibleBitmapFormat(color_depth))
        throw Ali3DException("VitaGXM CreateRenderTargetDDB: colour depth not supported");
    txflags |= kTxFlags_RenderTarget;
    auto *tx = static_cast<VitaGXMTexture*>(CreateTexture(width, height, color_depth, txflags));
    if (!tx)
        return nullptr;
    auto *ddb = new VitaGXMBitmap(width, height, color_depth, txflags);
    ddb->SetTexture(std::shared_ptr<VitaGXMTexture>(tx));
    return ddb;
}

std::shared_ptr<Texture> VitaGXMGraphicsDriver::GetTexture(IDriverDependantBitmap *ddb)
{
    return std::static_pointer_cast<Texture>(static_cast<VitaGXMBitmap*>(ddb)->GetSharedTexture());
}

void VitaGXMGraphicsDriver::ApplyTextureScaleMode(SDL_Texture *tex, bool smooth) const
{
    if (!tex)
        return;
    SDL_SetTextureScaleMode(tex, get_filter_scale_mode(_filter, smooth));
}

Texture *VitaGXMGraphicsDriver::CreateTexture(int width, int height, int color_depth, int txflags)
{
    assert(width > 0 && height > 0);
    if (!_renderer)
        return nullptr;

    const bool as_rt = (txflags & kTxFlags_RenderTarget) != 0;
    const int access = as_rt ? SDL_TEXTUREACCESS_TARGET : SDL_TEXTUREACCESS_STREAMING;
    const bool smooth = _smoothScaling && ((txflags & kTxFlags_HasAlpha) != 0);

    int tiles_x = 1, tiles_y = 1;
    if (!as_rt)
    {
        tiles_x = std::max(1, (width + kMaxTileDim - 1) / kMaxTileDim);
        tiles_y = std::max(1, (height + kMaxTileDim - 1) / kMaxTileDim);
    }

    auto *txdata = new VitaGXMTexture(GraphicResolution(width, height, color_depth), as_rt, _rendererGuard);
    txdata->_tiles.reserve(static_cast<size_t>(tiles_x * tiles_y));

    const int base_w = width / tiles_x;
    const int rem_w  = width % tiles_x;
    const int base_h = height / tiles_y;
    const int rem_h  = height % tiles_y;

    size_t total_bytes = 0;
    for (int ty = 0; ty < tiles_y; ++ty)
    {
        const int th = base_h + (ty == tiles_y - 1 ? rem_h : 0);
        const int py = ty * base_h;
        for (int tx = 0; tx < tiles_x; ++tx)
        {
            const int tw = base_w + (tx == tiles_x - 1 ? rem_w : 0);
            const int px = tx * base_w;

            SDL_Texture *sdl_tex = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_ARGB8888, access, tw, th);
            if (!sdl_tex)
            {
                // CDRAM pool full or fragmented: evict cached GPU textures and retry once.
                texturecache_clear();
                sdl_tex = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_ARGB8888, access, tw, th);
            }
            if (!sdl_tex)
            {
                platform->WriteStdOut("[gxm] SDL_CreateTexture FAILED (%dx%d rt=%d): %s",
                    tw, th, as_rt ? 1 : 0, SDL_GetError());
                delete txdata;
                return nullptr;
            }
            ApplyTextureScaleMode(sdl_tex, smooth);
            SDL_SetTextureBlendMode(sdl_tex, SDL_BLENDMODE_BLEND);

            VitaGXMTextureTile tile;
            tile.x = px;
            tile.y = py;
            tile.width = tw;
            tile.height = th;
            tile.allocWidth = (tw + 7) & ~7;
            tile.allocHeight = th;
            tile.sdlTex = sdl_tex;
            txdata->_tiles.push_back(tile);
            total_bytes += static_cast<size_t>(tile.allocWidth) * static_cast<size_t>(tile.allocHeight) * 4u;
        }
    }

    txdata->_memSize = total_bytes;
    return txdata;
}

void VitaGXMGraphicsDriver::UpdateTextureTile(VitaGXMTextureTile &tile, const Bitmap *bitmap, bool has_alpha, bool opaque)
{
    if (!tile.sdlTex)
        return;

    void *pixels = nullptr;
    int dst_pitch = 0;
    if (SDL_LockTexture(tile.sdlTex, nullptr, &pixels, &dst_pitch) != 0)
        return;

    const int tw = tile.width;
    const int th = tile.height;
    const int tx = tile.x;
    const int ty = tile.y;
    const int bpp = bitmap->GetColorDepth();
    const bool use_linear = _smoothScaling && has_alpha;

    if (bpp == 32 && !use_linear)
    {
        uint8_t *dst_row = static_cast<uint8_t*>(pixels);
        const int dst_stride = dst_pitch;
        const size_t row_bytes = static_cast<size_t>(tw) * 4u;
        if (opaque)
        {
            uint32_t row_buf[kMaxTileDim];
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t v_amask = vdupq_n_u32(0xFF000000u);
#endif
            for (int y = 0; y < th; ++y, dst_row += dst_stride)
            {
                const uint32_t *src = reinterpret_cast<const uint32_t*>(bitmap->GetScanLine(ty + y)) + tx;
                if (tw <= kMaxTileDim)
                {
                    int x = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
                    for (; x + 4 <= tw; x += 4)
                        vst1q_u32(row_buf + x, vorrq_u32(vld1q_u32(src + x), v_amask));
#endif
                    for (; x < tw; ++x)
                        row_buf[x] = src[x] | 0xFF000000u;
                    memcpy(dst_row, row_buf, row_bytes);
                }
                else
                {
                    uint32_t *dst = reinterpret_cast<uint32_t*>(dst_row);
                    for (int x = 0; x < tw; ++x)
                        dst[x] = src[x] | 0xFF000000u;
                }
            }
        }
        else if (has_alpha)
        {
            for (int y = 0; y < th; ++y, dst_row += dst_stride)
            {
                const uint32_t *src = reinterpret_cast<const uint32_t*>(bitmap->GetScanLine(ty + y)) + tx;
                memcpy(dst_row, src, row_bytes);
            }
        }
        else
        {
            uint32_t row_buf[kMaxTileDim];
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t v_amask = vdupq_n_u32(0xFF000000u);
            const uint32x4_t v_mcol  = vdupq_n_u32(MASK_COLOR_32);
#endif
            for (int y = 0; y < th; ++y, dst_row += dst_stride)
            {
                const uint32_t *src = reinterpret_cast<const uint32_t*>(bitmap->GetScanLine(ty + y)) + tx;
                if (tw <= kMaxTileDim)
                {
                    int x = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
                    for (; x + 4 <= tw; x += 4)
                    {
                        uint32x4_t c = vld1q_u32(src + x);
                        uint32x4_t is_mask = vceqq_u32(c, v_mcol);
                        uint32x4_t opaque_px = vorrq_u32(c, v_amask);
                        vst1q_u32(row_buf + x, vbicq_u32(opaque_px, is_mask));
                    }
#endif
                    for (; x < tw; ++x)
                    {
                        const uint32_t c = src[x];
                        row_buf[x] = (c == MASK_COLOR_32) ? 0u : (c | 0xFF000000u);
                    }
                    memcpy(dst_row, row_buf, row_bytes);
                }
                else
                {
                    uint32_t *dst = reinterpret_cast<uint32_t*>(dst_row);
                    for (int x = 0; x < tw; ++x)
                    {
                        const uint32_t c = src[x];
                        dst[x] = (c == MASK_COLOR_32) ? 0u : (c | 0xFF000000u);
                    }
                }
            }
        }
    }
    else
    {
        if (opaque)
            BitmapToVideoMemOpaque(bitmap, &tile, static_cast<uint8_t*>(pixels), dst_pitch);
        else
            BitmapToVideoMem(bitmap, &tile, static_cast<uint8_t*>(pixels), dst_pitch, has_alpha, use_linear);
    }

    SDL_UnlockTexture(tile.sdlTex);
}

void VitaGXMGraphicsDriver::UpdateDDBFromBitmap(IDriverDependantBitmap *ddb, const Bitmap *bitmap, bool has_alpha)
{
    auto *target = static_cast<VitaGXMBitmap*>(ddb);
    if (!target || !target->GetTexture())
        return;
    UpdateTexture(target->GetTexture(), bitmap, has_alpha, target->IsOpaque());
    target->SetHasAlpha(has_alpha);
}

void VitaGXMGraphicsDriver::UpdateTexture(Texture *txdata, const Bitmap *bitmap, bool has_alpha, bool opaque)
{
    if (!txdata || !bitmap)
        return;
    if (bitmap->GetColorDepth() != txdata->Res.ColorDepth)
        throw Ali3DException("VitaGXM UpdateTexture: mismatched colour depths");
    if (txdata->Res.Width != bitmap->GetWidth() || txdata->Res.Height != bitmap->GetHeight())
        throw Ali3DException("VitaGXM UpdateTexture: mismatched bitmap size");

    const uint64_t u0 = sceKernelGetProcessTimeWide();

    const int color_depth = bitmap->GetColorDepth();
    if (color_depth == 8)
        select_palette(palette);

    auto *vtx = static_cast<VitaGXMTexture*>(txdata);
    for (auto &tile : vtx->_tiles)
    {
        UpdateTextureTile(tile, bitmap, has_alpha, opaque);
    }

    if (color_depth == 8)
        unselect_palette();

    _perfUploadUs += sceKernelGetProcessTimeWide() - u0;
    _perfUploads++;
}

void VitaGXMGraphicsDriver::DestroyDDB(IDriverDependantBitmap *ddb)
{
    if (!ddb)
        return;
    auto *vddb = static_cast<VitaGXMBitmap*>(ddb);
    if (vddb->GetTexture() && vddb->GetTexture()->RenderTarget)
    {
        for (auto &backup_rt : _backupBatches)
        {
            if (backup_rt.RenderTarget == vddb)
            {
                backup_rt.RenderTarget = nullptr;
                backup_rt.Skip = true;
            }
        }
    }
    for (auto &backup_spr : _backupSpriteList)
    {
        if (backup_spr.ddb == vddb)
            backup_spr.skip = true;
    }
    delete vddb;
}

// ----------------------------------------------------------------------------
// Sprite Batch Management
// ----------------------------------------------------------------------------

void VitaGXMGraphicsDriver::InitSpriteBatch(size_t index, const SpriteBatchDesc &desc)
{
    const float ref_w = desc.RenderTarget ? static_cast<float>(desc.RenderTarget->GetWidth())
                                          : static_cast<float>(_srcRect.GetWidth());
    const float ref_h = desc.RenderTarget ? static_cast<float>(desc.RenderTarget->GetHeight())
                                          : static_cast<float>(_srcRect.GetHeight());

    float sx = desc.Transform.ScaleX;
    float sy = desc.Transform.ScaleY;
    float ox = static_cast<float>(desc.Transform.X);
    float oy = static_cast<float>(desc.Transform.Y);

    // Apply batch flip around the reference surface bounds
    if (desc.Flip & kFlip_Horizontal)
    {
        sx = -sx;
        ox = ref_w - ox;
    }
    if (desc.Flip & kFlip_Vertical)
    {
        sy = -sy;
        oy = ref_h - oy;
    }

    Rect viewport = desc.Viewport;
    SpriteColorTransform color = desc.Transform.Color;

    if ((desc.Parent != UINT32_MAX) && !desc.RenderTarget)
    {
        const auto &parent = _spriteBatches[desc.Parent];
        const float comb_ox = parent.OffX + parent.ScaleX * ox;
        const float comb_oy = parent.OffY + parent.ScaleY * oy;
        const float comb_sx = parent.ScaleX * sx;
        const float comb_sy = parent.ScaleY * sy;
        ox = comb_ox;
        oy = comb_oy;
        sx = comb_sx;
        sy = comb_sy;
        color.Alpha = (parent.Color.Alpha * color.Alpha) / 255;

        if (!viewport.IsEmpty())
        {
            const float x1 = parent.OffX + parent.ScaleX * static_cast<float>(viewport.Left);
            const float y1 = parent.OffY + parent.ScaleY * static_cast<float>(viewport.Top);
            const float x2 = parent.OffX + parent.ScaleX * static_cast<float>(viewport.Right + 1);
            const float y2 = parent.OffY + parent.ScaleY * static_cast<float>(viewport.Bottom + 1);
            Rect xform_vp(
                static_cast<int>(std::min(x1, x2)),
                static_cast<int>(std::min(y1, y2)),
                static_cast<int>(std::max(x1, x2)) - 1,
                static_cast<int>(std::max(y1, y2)) - 1);
            viewport = ClampToRect(parent.Viewport, xform_vp);
        }
        else
        {
            viewport = parent.Viewport;
        }
    }
    else if (viewport.IsEmpty())
    {
        viewport = desc.RenderTarget
            ? RectWH(0, 0, desc.RenderTarget->GetWidth(), desc.RenderTarget->GetHeight())
            : _srcRect;
    }

    if (_spriteBatches.size() <= index)
        _spriteBatches.resize(index + 1);

    auto &b = _spriteBatches[index];
    b.ID = static_cast<uint32_t>(index);
    b.RenderTarget = static_cast<VitaGXMBitmap*>(desc.RenderTarget);
    b.Viewport = viewport;
    b.OffX = ox;
    b.OffY = oy;
    b.ScaleX = sx;
    b.ScaleY = sy;
    b.Color = color;
    b.Skip = false;

    SetStageScreen(index, viewport.GetSize());
}

void VitaGXMGraphicsDriver::ResetAllBatches()
{
    _spriteBatches.clear();
    _spriteList.clear();
}

void VitaGXMGraphicsDriver::ClearDrawBackups()
{
    _backupBatchDescs.clear();
    _backupBatchRange.clear();
    _backupBatches.clear();
    _backupSpriteList.clear();
}

void VitaGXMGraphicsDriver::BackupDrawLists()
{
    _backupBatchDescs = _spriteBatchDesc;
    _backupBatchRange = _spriteBatchRange;
    _backupBatches = _spriteBatches;
    _backupSpriteList = _spriteList;
}

void VitaGXMGraphicsDriver::RestoreDrawLists()
{
    _spriteBatchDesc = _backupBatchDescs;
    _spriteBatchRange = _backupBatchRange;
    _spriteBatches = _backupBatches;
    _spriteList = _backupSpriteList;
    _actSpriteBatch = UINT32_MAX;
}

void VitaGXMGraphicsDriver::FilterSpriteBatches(uint32_t skip_filter)
{
    if (skip_filter == 0)
        return;
    for (size_t i = 0; i < _spriteBatchDesc.size(); ++i)
    {
        if (_spriteBatchDesc[i].FilterFlags & skip_filter)
        {
            const auto range = _spriteBatchRange[i];
            for (size_t spr = range.first; spr < range.second; ++spr)
                _spriteList[spr].skip = true;
        }
    }
}

void VitaGXMGraphicsDriver::RedrawLastFrame(uint32_t skip_filter)
{
    RestoreDrawLists();
    FilterSpriteBatches(skip_filter);
}

void VitaGXMGraphicsDriver::DrawSprite(int x, int y, IDriverDependantBitmap *ddb)
{
    assert(ddb && ddb->IsValid());
    assert(_actSpriteBatch != UINT32_MAX);
    if (ddb && ddb->IsValid())
        _spriteList.push_back(VitaGXMDrawListEntry(static_cast<VitaGXMBitmap*>(ddb), static_cast<uint32_t>(_actSpriteBatch), x, y));
}

void VitaGXMGraphicsDriver::AddRenderEvent(int evt, int param)
{
    assert(_actSpriteBatch != UINT32_MAX);
    _spriteList.push_back(VitaGXMDrawListEntry(nullptr, static_cast<uint32_t>(_actSpriteBatch), evt, param));
}

void VitaGXMGraphicsDriver::SetScreenFade(int red, int green, int blue)
{
    assert(_actSpriteBatch != UINT32_MAX);
    VitaGXMDrawListEntry e(reinterpret_cast<VitaGXMBitmap*>(DRAWENTRY_FADE), static_cast<uint32_t>(_actSpriteBatch), 0, 0);
    e.r = clamp_u8(red);
    e.g = clamp_u8(green);
    e.b = clamp_u8(blue);
    e.a = 255;
    _spriteList.push_back(e);
}

void VitaGXMGraphicsDriver::SetScreenTint(int red, int green, int blue)
{
    assert(_actSpriteBatch != UINT32_MAX);
    if (red == 0 && green == 0 && blue == 0)
        return;
    VitaGXMDrawListEntry e(reinterpret_cast<VitaGXMBitmap*>(DRAWENTRY_TINT), static_cast<uint32_t>(_actSpriteBatch), 0, 0);
    e.r = clamp_u8(red);
    e.g = clamp_u8(green);
    e.b = clamp_u8(blue);
    e.a = 128;
    _spriteList.push_back(e);
}

void VitaGXMGraphicsDriver::ClearRectangle(int /*x1*/, int /*y1*/, int /*x2*/, int /*y2*/, RGB * /*colorToUse*/)
{
}

// ----------------------------------------------------------------------------
// GPU Rendering
// ----------------------------------------------------------------------------

void VitaGXMGraphicsDriver::RenderSprite(const VitaGXMDrawListEntry &entry, const VitaGXMSpriteBatch &batch, const Size &surf_size)
{
    VitaGXMBitmap *ddb = entry.ddb;
    if (!ddb || !ddb->IsValid())
        return;

    const int alpha = (batch.Color.Alpha * ddb->GetAlpha()) / 255;
    if (alpha <= 0)
        return;

    const VitaGXMTexture *tx = ddb->GetTexture();
    const int src_w = ddb->GetWidth();
    const int src_h = ddb->GetHeight();
    if (src_w <= 0 || src_h <= 0)
        return;

    const Rect clip_rc = ClampToRect(batch.Viewport, RectWH(0, 0, surf_size.Width, surf_size.Height));
    if (clip_rc.IsEmpty())
        return;
    const float cx0 = static_cast<float>(clip_rc.Left);
    const float cy0 = static_cast<float>(clip_rc.Top);
    const float cx1 = static_cast<float>(clip_rc.Right + 1);
    const float cy1 = static_cast<float>(clip_rc.Bottom + 1);

    const float render_w = static_cast<float>(ddb->GetWidthToRender());
    const float render_h = static_cast<float>(ddb->GetHeightToRender());
    const float scale_x = render_w / static_cast<float>(src_w);
    const float scale_y = render_h / static_cast<float>(src_h);
    const GraphicFlip spr_flip = ddb->GetFlip();

    // Compute color modulation for light level / tint.
    // Match AGS ali3dogl.cpp:
    //   light_lev in 1..255: darken multiplier = ((light_lev * 192) / 256 + 64) / 255
    //   light_lev > 256:     brighten additive pass
    uint8_t mod_r = 255, mod_g = 255, mod_b = 255;
    uint8_t add_pass_alpha = 0;

    int tint_r = 0, tint_g = 0, tint_b = 0, tint_sat = 0;
    ddb->GetTint(tint_r, tint_g, tint_b, tint_sat);
    const int light_lev = ddb->GetLightLevel();

    if (tint_sat > 0)
    {
        const float sat = std::min(1.0f, tint_sat / 255.0f);
        const float lum = (light_lev > 0) ? std::min(1.0f, light_lev / 255.0f) : 1.0f;
        mod_r = clamp_u8(static_cast<int>(((1.0f - sat) * 255.0f + sat * tint_r) * lum));
        mod_g = clamp_u8(static_cast<int>(((1.0f - sat) * 255.0f + sat * tint_g) * lum));
        mod_b = clamp_u8(static_cast<int>(((1.0f - sat) * 255.0f + sat * tint_b) * lum));
    }
    else if (light_lev > 0 && light_lev < 256)
    {
        const int dark = (light_lev * 192) / 256 + 64;
        mod_r = mod_g = mod_b = clamp_u8(dark);
    }
    else if (light_lev > 256)
    {
        add_pass_alpha = clamp_u8(((light_lev - 256) / 2 * alpha) / 255);
    }

    const SDL_BlendMode base_blend = (ddb->IsOpaque() && alpha == 255) ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND;
    const bool use_smooth = _smoothScaling && ddb->GetUseResampler() && ddb->HasAlpha();

    for (const auto &tile : tx->_tiles)
    {
        if (!tile.sdlTex || tile.width <= 0 || tile.height <= 0)
            continue;

        const float tw = static_cast<float>(tile.width) * scale_x;
        const float th = static_cast<float>(tile.height) * scale_y;

        float xoffs = (spr_flip & kFlip_Horizontal)
            ? static_cast<float>(src_w - (tile.x + tile.width)) * scale_x
            : static_cast<float>(tile.x) * scale_x;
        float yoffs = (spr_flip & kFlip_Vertical)
            ? static_cast<float>(src_h - (tile.y + tile.height)) * scale_y
            : static_cast<float>(tile.y) * scale_y;

        const float local_x = static_cast<float>(entry.x) + xoffs;
        const float local_y = static_cast<float>(entry.y) + yoffs;

        float dx = batch.OffX + local_x * batch.ScaleX + static_cast<float>(_renderOffX);
        float dy = batch.OffY + local_y * batch.ScaleY + static_cast<float>(_renderOffY);
        float dw = tw * batch.ScaleX;
        float dh = th * batch.ScaleY;

        int sdl_flip = SDL_FLIP_NONE;
        if (spr_flip & kFlip_Horizontal) sdl_flip ^= SDL_FLIP_HORIZONTAL;
        if (spr_flip & kFlip_Vertical)   sdl_flip ^= SDL_FLIP_VERTICAL;
        if (dw < 0.f) { dx += dw; dw = -dw; sdl_flip ^= SDL_FLIP_HORIZONTAL; }
        if (dh < 0.f) { dy += dh; dh = -dh; sdl_flip ^= SDL_FLIP_VERTICAL; }
        if (dw <= 0.f || dh <= 0.f)
            continue;

        // Clip destination and source rects directly in software rather than
        // relying on SDL2 vitagxm's stencil clip (which does not clear left
        // pillarbox pixels and SceGxm does not scissor vertices to viewport).
        SDL_Rect src_rc;
        const SDL_Rect *src_ptr = nullptr;
        SDL_FRect dst{ dx, dy, dw, dh };

        if (dx < cx0 || dy < cy0 || (dx + dw) > cx1 || (dy + dh) > cy1)
        {
            const float nx0 = std::max(dx, cx0);
            const float ny0 = std::max(dy, cy0);
            const float nx1 = std::min(dx + dw, cx1);
            const float ny1 = std::min(dy + dh, cy1);
            if (nx0 >= nx1 || ny0 >= ny1)
                continue;

            float u0 = (nx0 - dx) / dw;
            float u1 = (nx1 - dx) / dw;
            float v0 = (ny0 - dy) / dh;
            float v1 = (ny1 - dy) / dh;
            if (sdl_flip & SDL_FLIP_HORIZONTAL)
            {
                const float nu0 = 1.0f - u1;
                const float nu1 = 1.0f - u0;
                u0 = nu0; u1 = nu1;
            }
            if (sdl_flip & SDL_FLIP_VERTICAL)
            {
                const float nv0 = 1.0f - v1;
                const float nv1 = 1.0f - v0;
                v0 = nv0; v1 = nv1;
            }

            int sx0 = static_cast<int>(u0 * static_cast<float>(tile.width));
            int sx1 = static_cast<int>(u1 * static_cast<float>(tile.width) + 0.999f);
            int sy0 = static_cast<int>(v0 * static_cast<float>(tile.height));
            int sy1 = static_cast<int>(v1 * static_cast<float>(tile.height) + 0.999f);
            if (sx0 < 0) sx0 = 0;
            if (sx0 >= tile.width) sx0 = tile.width - 1;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > tile.width) sx1 = tile.width;
            if (sy0 < 0) sy0 = 0;
            if (sy0 >= tile.height) sy0 = tile.height - 1;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            if (sy1 > tile.height) sy1 = tile.height;

            src_rc = SDL_Rect{ sx0, sy0, sx1 - sx0, sy1 - sy0 };
            src_ptr = &src_rc;
            dst = SDL_FRect{ nx0, ny0, nx1 - nx0, ny1 - ny0 };
        }

        ApplyTextureScaleMode(tile.sdlTex, use_smooth);
        SDL_SetTextureBlendMode(tile.sdlTex, base_blend);
        SDL_SetTextureColorMod(tile.sdlTex, mod_r, mod_g, mod_b);
        SDL_SetTextureAlphaMod(tile.sdlTex, static_cast<Uint8>(alpha));

        SDL_RenderCopyExF(_renderer, tile.sdlTex, src_ptr, &dst, 0.0, nullptr, static_cast<SDL_RendererFlip>(sdl_flip));

        if (add_pass_alpha > 0)
        {
            SDL_SetTextureBlendMode(tile.sdlTex, SDL_BLENDMODE_ADD);
            SDL_SetTextureColorMod(tile.sdlTex, 255, 255, 255);
            SDL_SetTextureAlphaMod(tile.sdlTex, add_pass_alpha);
            SDL_RenderCopyExF(_renderer, tile.sdlTex, src_ptr, &dst, 0.0, nullptr, static_cast<SDL_RendererFlip>(sdl_flip));
        }
    }
}

size_t VitaGXMGraphicsDriver::RenderSpriteBatch(const VitaGXMSpriteBatch &batch, size_t from, const Size &surf_size)
{
    if (batch.Skip)
    {
        for (; (from < _spriteList.size()) && (_spriteList[from].node == batch.ID); ++from) {}
        return from;
    }

    for (; (from < _spriteList.size()) && (_spriteList[from].node == batch.ID); ++from)
    {
        const auto &e = _spriteList[from];
        if (e.skip)
            continue;

        const uintptr_t tag = reinterpret_cast<uintptr_t>(e.ddb);
        if (tag == DRAWENTRY_STAGECALLBACK)
        {
            int sx = 0, sy = 0;
            if (auto *stage_ddb = DoSpriteEvtCallback(e.x, 0, sx, sy))
            {
                VitaGXMDrawListEntry se(static_cast<VitaGXMBitmap*>(stage_ddb), batch.ID, sx, sy);
                RenderSprite(se, batch, surf_size);
            }
        }
        else if (tag == DRAWENTRY_FADE || tag == DRAWENTRY_TINT)
        {
            const Rect clip_rc = ClampToRect(batch.Viewport, RectWH(0, 0, surf_size.Width, surf_size.Height));
            if (!clip_rc.IsEmpty())
            {
                SDL_SetRenderDrawBlendMode(_renderer, tag == DRAWENTRY_FADE ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(_renderer, e.r, e.g, e.b, e.a);
                SDL_FRect rc{
                    static_cast<float>(clip_rc.Left),
                    static_cast<float>(clip_rc.Top),
                    static_cast<float>(clip_rc.GetWidth()),
                    static_cast<float>(clip_rc.GetHeight())
                };
                SDL_RenderFillRectF(_renderer, &rc);
            }
        }
        else
        {
            RenderSprite(e, batch, surf_size);
        }
    }
    return from;
}

void VitaGXMGraphicsDriver::RenderSpriteBatches(SDL_Texture *base_target, const Size &base_size)
{
    assert(_actSpriteBatch == UINT32_MAX);
    while (_actSpriteBatch != UINT32_MAX)
        EndSpriteBatch();

    if (_spriteBatchDesc.empty())
        return;

    std::stack<size_t> rt_parents;
    SDL_Texture *cur_rt = base_target;
    Size cur_surf_sz = base_size;

    const size_t last_batch_to_rend = _spriteBatchDesc.size() - 1;
    for (size_t cur_bat = 0u, last_bat = 0u, cur_spr = 0u; last_bat <= last_batch_to_rend;)
    {
        const auto &batch = _spriteBatches[cur_bat];
        const bool new_batch = (cur_bat == last_bat);
        if (new_batch)
        {
            if (rt_parents.empty() || batch.RenderTarget)
                rt_parents.push(cur_bat);
            else
                rt_parents.push(rt_parents.top());
        }

        if (_spriteBatchRange[cur_bat].first < _spriteBatchRange[cur_bat].second)
        {
            const auto &rt_parent = _spriteBatches[rt_parents.top()];
            SDL_Texture *want_rt = base_target;
            Size want_sz = base_size;
            if (rt_parent.RenderTarget && rt_parent.RenderTarget->IsValid())
            {
                want_rt = rt_parent.RenderTarget->GetTexture()->_tiles[0].sdlTex;
                want_sz = rt_parent.RenderTarget->GetSize();
            }
            if (cur_rt != want_rt)
            {
                SDL_RenderSetClipRect(_renderer, nullptr);
                SDL_SetRenderTarget(_renderer, want_rt);
                cur_rt = want_rt;
                cur_surf_sz = want_sz;
                if (new_batch && want_rt != base_target)
                {
                    SDL_SetRenderDrawColor(_renderer, 0, 0, 0, 0);
                    SDL_RenderClear(_renderer);
                }
            }
        }

        if ((cur_spr < _spriteList.size()) && (cur_bat == _spriteList[cur_spr].node))
        {
            _rendSpriteBatch = batch.ID;
            cur_spr = RenderSpriteBatch(batch, cur_spr, cur_surf_sz);
        }

        const uint32_t was_bat = static_cast<uint32_t>(cur_bat);
        while ((cur_bat != UINT32_MAX) && (cur_spr >= _spriteBatchRange[cur_bat].second) &&
               ((last_bat == last_batch_to_rend) || (_spriteBatchDesc[last_bat + 1].Parent != cur_bat)))
        {
            rt_parents.pop();
            cur_bat = _spriteBatchDesc[cur_bat].Parent;
        }

        if ((was_bat == cur_bat) || (cur_bat == UINT32_MAX))
        {
            cur_bat = ++last_bat;
        }
    }

    SDL_RenderSetClipRect(_renderer, nullptr);
    if (cur_rt != base_target)
        SDL_SetRenderTarget(_renderer, base_target);
    _rendSpriteBatch = UINT32_MAX;
}

void VitaGXMGraphicsDriver::RenderToSurface(SDL_Texture *base_target, const Size &base_size, bool clear_lists)
{
    if (!_renderer)
        return;

    SDL_SetRenderTarget(_renderer, base_target);
    SDL_RenderSetClipRect(_renderer, nullptr);
    SDL_SetRenderDrawColor(_renderer, 0, 0, 0, base_target ? 0 : SDL_ALPHA_OPAQUE);
    SDL_RenderClear(_renderer);

    RenderSpriteBatches(base_target, base_size);

    if (clear_lists)
    {
        BackupDrawLists();
        ClearDrawLists();
    }
    ResetFxPool();
}

void VitaGXMGraphicsDriver::DumpFrameDiagnostics() const
{
    SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
        SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd < 0)
        return;

    char line[256];
    int n = snprintf(line, sizeof(line),
        "[gxm-dump] room=%d batches=%u sprites=%u\n",
        displayed_room, (unsigned)_backupBatches.size(), (unsigned)_backupSpriteList.size());
    if (n > 0) sceIoWrite(fd, line, (unsigned)n);

    const size_t limit = std::min<size_t>(_backupSpriteList.size(), 32u);
    for (size_t i = 0; i < limit; ++i)
    {
        const auto &e = _backupSpriteList[i];
        if (e.skip || e.node >= _backupBatches.size())
            continue;
        const auto &b = _backupBatches[e.node];
        const uintptr_t tag = reinterpret_cast<uintptr_t>(e.ddb);
        if (tag <= DRAWENTRY_TINT)
        {
            n = snprintf(line, sizeof(line),
                "  #%u b=%u SPECIAL=%u rgba=(%u,%u,%u,%u) vp=(%d,%d,%d,%d)\n",
                (unsigned)i, (unsigned)e.node, (unsigned)tag,
                e.r, e.g, e.b, e.a,
                b.Viewport.Left, b.Viewport.Top, b.Viewport.Right, b.Viewport.Bottom);
            if (n > 0) sceIoWrite(fd, line, (unsigned)n);
            continue;
        }
        VitaGXMBitmap *ddb = e.ddb;
        if (!ddb || !ddb->IsValid())
            continue;
        int tr = 0, tg = 0, tb = 0, ts = 0;
        ddb->GetTint(tr, tg, tb, ts);
        uint32_t sample_px = 0;
        const VitaGXMTexture *tx = ddb->GetTexture();
        if (tx && !tx->RenderTarget && !tx->_tiles.empty() && tx->_tiles[0].sdlTex)
        {
            void *px = nullptr;
            int pitch = 0;
            if (SDL_LockTexture(tx->_tiles[0].sdlTex, nullptr, &px, &pitch) == 0 && px)
            {
                const int cx = tx->_tiles[0].width / 2;
                const int cy = tx->_tiles[0].height / 2;
                const uint32_t *row = reinterpret_cast<const uint32_t*>(
                    static_cast<const uint8_t*>(px) + static_cast<size_t>(cy) * pitch);
                sample_px = row[cx];
                SDL_UnlockTexture(tx->_tiles[0].sdlTex);
            }
        }
        n = snprintf(line, sizeof(line),
            "  #%u b=%u vp=(%d,%d,%d,%d) off=(%.0f,%.0f) ref=%u xy=(%d,%d) sz=%dx%d->%dx%d a=%d opq=%d hasA=%d lt=%d tint=(%d,%d,%d,%d) mid=0x%08x\n",
            (unsigned)i, (unsigned)e.node,
            b.Viewport.Left, b.Viewport.Top, b.Viewport.Right, b.Viewport.Bottom,
            b.OffX, b.OffY,
            (unsigned)ddb->GetRefID(), e.x, e.y,
            ddb->GetWidth(), ddb->GetHeight(),
            ddb->GetWidthToRender(), ddb->GetHeightToRender(),
            ddb->GetAlpha(), ddb->IsOpaque() ? 1 : 0, ddb->HasAlpha() ? 1 : 0,
            ddb->GetLightLevel(), tr, tg, tb, ts, (unsigned)sample_px);
        if (n > 0) sceIoWrite(fd, line, (unsigned)n);
    }
    sceIoClose(fd);
}

void VitaGXMGraphicsDriver::Render()
{
    Render(0, 0, kFlip_None);
}

void VitaGXMGraphicsDriver::Render(int xoff, int yoff, GraphicFlip /*flip*/)
{
    if (!_renderer)
        return;

    const uint32_t n_spr = static_cast<uint32_t>(_spriteList.size());
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    g_vita_stage = "rnd_draw";
    _renderOffX = xoff;
    _renderOffY = yoff;
    RenderToSurface(nullptr, _srcRect.GetSize(), true);
    _renderOffX = 0;
    _renderOffY = 0;
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    g_vita_stage = "rnd_present";
    SDL_RenderPresent(_renderer);
    g_vita_stage = "rnd_done";
    const uint64_t t2 = sceKernelGetProcessTimeWide();

    static bool s_first_present_logged = false;
    if (!s_first_present_logged)
    {
        s_first_present_logged = true;
        vita_gxm_log("[gxm] first frame presented OK");
    }

    // Per-room DumpFrameDiagnostics() disabled in release builds: locking up to
    // 32 CDRAM textures + writing 32 lines to ux0:boot.log on frame 40 of every
    // room caused a visible stutter right as room camera pans started.

    _perfFrames++;
    _perfRenderUs += (t1 - t0);
    _perfPresentUs += (t2 - t1);
    _perfSpritesTotal += n_spr;

    const uint32_t now_ms = SDL_GetTicks();
    if (_perfLastReport == 0)
        _perfLastReport = now_ms;
    if (now_ms - _perfLastReport >= 5000u && _perfFrames > 0)
    {
        const double avg_draw = (double)_perfRenderUs / _perfFrames / 1000.0;
        const double avg_pres = (double)_perfPresentUs / _perfFrames / 1000.0;
        // Skip synchronous boot.log I/O during smooth gameplay; only emit if slow.
        if ((avg_draw + avg_pres) > 10.0 || _perfUploadUs > 250000ULL)
        {
            char buf[224];
            snprintf(buf, sizeof(buf),
                "[gxm] %u fr: draw=%.1fms pres=%.1fms spr=%u | uploads=%u (%.1fms)",
                (unsigned)_perfFrames,
                avg_draw, avg_pres,
                (unsigned)(_perfSpritesTotal / _perfFrames),
                (unsigned)_perfUploads,
                (double)_perfUploadUs / 1000.0);
            vita_gxm_log(buf);
        }

        _perfLastReport = now_ms;
        _perfFrames = 0;
        _perfRenderUs = 0;
        _perfPresentUs = 0;
        _perfUploadUs = 0;
        _perfUploads = 0;
        _perfSpritesTotal = 0;
    }
}

void VitaGXMGraphicsDriver::RenderToBackBuffer()
{
    RenderToSurface(nullptr, _srcRect.GetSize(), true);
}

void VitaGXMGraphicsDriver::Render(IDriverDependantBitmap *target)
{
    auto *vddb = static_cast<VitaGXMBitmap*>(target);
    if (!vddb || !vddb->IsValid())
        return;
    SDL_Texture *rt = vddb->GetTexture()->_tiles[0].sdlTex;
    RenderToSurface(rt, vddb->GetSize(), true);
    SDL_SetRenderTarget(_renderer, nullptr);
}

void VitaGXMGraphicsDriver::GetCopyOfScreenIntoDDB(IDriverDependantBitmap *target, uint32_t batch_skip_filter)
{
    auto *vddb = static_cast<VitaGXMBitmap*>(target);
    if (!vddb || !vddb->IsValid())
        return;
    RedrawLastFrame(batch_skip_filter);
    SDL_Texture *rt = vddb->GetTexture()->_tiles[0].sdlTex;
    RenderToSurface(rt, vddb->GetSize(), false);
    SDL_SetRenderTarget(_renderer, nullptr);
}

bool VitaGXMGraphicsDriver::GetCopyOfScreenIntoBitmap(Bitmap *destination, const Rect *src_rect,
    bool /*at_native_res*/, GraphicResolution *want_fmt, uint32_t batch_skip_filter)
{
    const Rect copy_from = src_rect ? *src_rect : _srcRect;
    if (destination->GetColorDepth() != 32 || destination->GetSize() != copy_from.GetSize())
    {
        if (want_fmt)
            *want_fmt = GraphicResolution(copy_from.GetWidth(), copy_from.GetHeight(), 32);
        return false;
    }

    if (!_renderer || _srcRect.IsEmpty())
        return false;

    // NOTE: Do NOT call SDL_RenderReadPixels() on PS Vita!
    // SDL2's VITA_GXM_RenderReadPixels() calls sceDisplayGetFrameBuf() without
    // checking pParam.base == NULL, which crashes on real hardware if invoked
    // before the first SDL_RenderPresent() (e.g. startup fade/transition), and
    // otherwise reads the stale front display buffer instead of the filtered
    // draw list. Composite the active sprite list directly from streaming
    // textures (zero-stall CDRAM pointers via SDL_LockTexture) at native res.
    RedrawLastFrame(batch_skip_filter);

    const int dst_w = copy_from.GetWidth();
    const int dst_h = copy_from.GetHeight();
    for (int y = 0; y < dst_h; ++y)
    {
        uint32_t *row = reinterpret_cast<uint32_t*>(destination->GetScanLineForWriting(y));
        for (int x = 0; x < dst_w; ++x)
            row[x] = 0xFF000000u;
    }

    for (const auto &entry : _spriteList)
    {
        if (entry.skip || entry.node >= _spriteBatches.size())
            continue;
        const auto &batch = _spriteBatches[entry.node];
        if (batch.Skip || batch.RenderTarget != nullptr)
            continue;

        const Rect clip = ClampToRect(copy_from, batch.Viewport);
        if (clip.IsEmpty())
            continue;

        const uintptr_t tag = reinterpret_cast<uintptr_t>(entry.ddb);
        if (tag == DRAWENTRY_STAGECALLBACK)
            continue;

        if (tag == DRAWENTRY_FADE)
        {
            const uint32_t col = 0xFF000000u |
                (static_cast<uint32_t>(entry.r) << 16) |
                (static_cast<uint32_t>(entry.g) << 8) |
                static_cast<uint32_t>(entry.b);
            for (int y = clip.Top; y <= clip.Bottom; ++y)
            {
                uint32_t *row = reinterpret_cast<uint32_t*>(destination->GetScanLineForWriting(y - copy_from.Top));
                for (int x = clip.Left; x <= clip.Right; ++x)
                    row[x - copy_from.Left] = col;
            }
            continue;
        }

        if (tag == DRAWENTRY_TINT)
        {
            const uint32_t ta = entry.a;
            const uint32_t inv_a = 255u - ta;
            for (int y = clip.Top; y <= clip.Bottom; ++y)
            {
                uint32_t *row = reinterpret_cast<uint32_t*>(destination->GetScanLineForWriting(y - copy_from.Top));
                for (int x = clip.Left; x <= clip.Right; ++x)
                {
                    const uint32_t d = row[x - copy_from.Left];
                    const uint32_t dr = (d >> 16) & 0xFFu;
                    const uint32_t dg = (d >> 8) & 0xFFu;
                    const uint32_t db = d & 0xFFu;
                    const uint32_t or_ = (entry.r * ta + dr * inv_a) / 255u;
                    const uint32_t og_ = (entry.g * ta + dg * inv_a) / 255u;
                    const uint32_t ob_ = (entry.b * ta + db * inv_a) / 255u;
                    row[x - copy_from.Left] = 0xFF000000u | (or_ << 16) | (og_ << 8) | ob_;
                }
            }
            continue;
        }

        VitaGXMBitmap *ddb = entry.ddb;
        if (!ddb || !ddb->IsValid())
            continue;
        const VitaGXMTexture *tx = ddb->GetTexture();
        if (!tx || tx->RenderTarget)
            continue;

        const int alpha = (batch.Color.Alpha * ddb->GetAlpha()) / 255;
        if (alpha <= 0)
            continue;

        const int src_w = ddb->GetWidth();
        const int src_h = ddb->GetHeight();
        if (src_w <= 0 || src_h <= 0)
            continue;

        const float scale_x = static_cast<float>(ddb->GetWidthToRender()) / static_cast<float>(src_w);
        const float scale_y = static_cast<float>(ddb->GetHeightToRender()) / static_cast<float>(src_h);
        const GraphicFlip spr_flip = ddb->GetFlip();
        const bool is_opaque = ddb->IsOpaque();

        for (const auto &tile : tx->_tiles)
        {
            if (!tile.sdlTex || tile.width <= 0 || tile.height <= 0)
                continue;

            const float tw = static_cast<float>(tile.width) * scale_x;
            const float th = static_cast<float>(tile.height) * scale_y;
            const float xoffs = (spr_flip & kFlip_Horizontal)
                ? static_cast<float>(src_w - (tile.x + tile.width)) * scale_x
                : static_cast<float>(tile.x) * scale_x;
            const float yoffs = (spr_flip & kFlip_Vertical)
                ? static_cast<float>(src_h - (tile.y + tile.height)) * scale_y
                : static_cast<float>(tile.y) * scale_y;

            float dx = batch.OffX + (static_cast<float>(entry.x) + xoffs) * batch.ScaleX;
            float dy = batch.OffY + (static_cast<float>(entry.y) + yoffs) * batch.ScaleY;
            float dw = tw * batch.ScaleX;
            float dh = th * batch.ScaleY;

            bool flip_h = (spr_flip & kFlip_Horizontal) != 0;
            bool flip_v = (spr_flip & kFlip_Vertical) != 0;
            if (dw < 0.f) { dx += dw; dw = -dw; flip_h = !flip_h; }
            if (dh < 0.f) { dy += dh; dh = -dh; flip_v = !flip_v; }
            if (dw < 1.f || dh < 1.f)
                continue;

            const int ix0 = std::max(clip.Left, static_cast<int>(dx));
            const int iy0 = std::max(clip.Top, static_cast<int>(dy));
            const int ix1 = std::min(clip.Right + 1, static_cast<int>(dx + dw));
            const int iy1 = std::min(clip.Bottom + 1, static_cast<int>(dy + dh));
            if (ix0 >= ix1 || iy0 >= iy1)
                continue;

            void *pixels = nullptr;
            int pitch = 0;
            if (SDL_LockTexture(tile.sdlTex, nullptr, &pixels, &pitch) != 0 || !pixels)
                continue;

            const float inv_dw = static_cast<float>(tile.width) / dw;
            const float inv_dh = static_cast<float>(tile.height) / dh;
            const uint8_t *src_bytes = static_cast<const uint8_t*>(pixels);

            for (int y = iy0; y < iy1; ++y)
            {
                int sy = static_cast<int>((static_cast<float>(y) - dy) * inv_dh);
                if (sy < 0) sy = 0;
                if (sy >= tile.height) sy = tile.height - 1;
                if (flip_v) sy = (tile.height - 1) - sy;

                const uint32_t *src_row = reinterpret_cast<const uint32_t*>(src_bytes + static_cast<size_t>(sy) * pitch);
                uint32_t *dst_row = reinterpret_cast<uint32_t*>(destination->GetScanLineForWriting(y - copy_from.Top));

                for (int x = ix0; x < ix1; ++x)
                {
                    int sx = static_cast<int>((static_cast<float>(x) - dx) * inv_dw);
                    if (sx < 0) sx = 0;
                    if (sx >= tile.width) sx = tile.width - 1;
                    if (flip_h) sx = (tile.width - 1) - sx;

                    const uint32_t sc = src_row[sx];
                    const uint32_t sa = is_opaque ? static_cast<uint32_t>(alpha)
                                                  : (((sc >> 24) & 0xFFu) * static_cast<uint32_t>(alpha)) / 255u;
                    if (sa == 0u)
                        continue;
                    if (sa >= 255u)
                    {
                        dst_row[x - copy_from.Left] = sc | 0xFF000000u;
                    }
                    else
                    {
                        const uint32_t inv_sa = 255u - sa;
                        const uint32_t dc = dst_row[x - copy_from.Left];
                        const uint32_t sr = (sc >> 16) & 0xFFu;
                        const uint32_t sg = (sc >> 8) & 0xFFu;
                        const uint32_t sb = sc & 0xFFu;
                        const uint32_t dr = (dc >> 16) & 0xFFu;
                        const uint32_t dg = (dc >> 8) & 0xFFu;
                        const uint32_t db = dc & 0xFFu;
                        const uint32_t or_ = (sr * sa + dr * inv_sa) / 255u;
                        const uint32_t og_ = (sg * sa + dg * inv_sa) / 255u;
                        const uint32_t ob_ = (sb * sa + db * inv_sa) / 255u;
                        dst_row[x - copy_from.Left] = 0xFF000000u | (or_ << 16) | (og_ << 8) | ob_;
                    }
                }
            }

            SDL_UnlockTexture(tile.sdlTex);
        }
    }

    return true;
}

bool VitaGXMGraphicsDriver::SampleTexturePixelAlpha(const Texture *txdata, int x, int y, uint8_t &out_alpha)
{
    if (!txdata || txdata->RenderTarget)
        return false;
    const auto *vtx = static_cast<const VitaGXMTexture*>(txdata);
    if (x < 0 || y < 0 || x >= vtx->Res.Width || y >= vtx->Res.Height)
    {
        out_alpha = 0;
        return true;
    }
    for (const auto &tile : vtx->_tiles)
    {
        if (x >= tile.x && x < tile.x + tile.width &&
            y >= tile.y && y < tile.y + tile.height)
        {
            if (!tile.sdlTex)
                return false;
            void *pixels = nullptr;
            int pitch = 0;
            if (SDL_LockTexture(tile.sdlTex, nullptr, &pixels, &pitch) != 0 || !pixels)
                return false;
            const int lx = x - tile.x;
            const int ly = y - tile.y;
            const uint32_t *row = reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(pixels) + static_cast<size_t>(ly) * static_cast<size_t>(pitch));
            out_alpha = static_cast<uint8_t>((row[lx] >> 24) & 0xFFu);
            SDL_UnlockTexture(tile.sdlTex);
            return true;
        }
    }
    out_alpha = 0;
    return true;
}

bool VitaGXMGraphicsDriver::SetVsyncImpl(bool enabled, bool &vsync_res)
{
#if SDL_VERSION_ATLEAST(2, 0, 18)
    if (_mode.Vsync == enabled)
    {
        vsync_res = enabled;
        return true;
    }
    if (SDL_RenderSetVSync(_renderer, enabled) == 0)
    {
        SDL_RendererInfo info{};
        SDL_GetRendererInfo(_renderer, &info);
        vsync_res = (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        return true;
    }
#endif
    return false;
}

// ----------------------------------------------------------------------------
// VitaGXMGraphicsFactory
// ----------------------------------------------------------------------------

VitaGXMGraphicsFactory *VitaGXMGraphicsFactory::_factory = nullptr;

VitaGXMGraphicsFactory::~VitaGXMGraphicsFactory()
{
    _factory = nullptr;
}

size_t VitaGXMGraphicsFactory::GetFilterCount() const
{
    return 2;
}

const GfxFilterInfo *VitaGXMGraphicsFactory::GetFilterInfo(size_t index) const
{
    switch (index)
    {
    case 0: return &ALSW::SDLRendererGfxFilter::FilterInfo;
    case 1: return &ALSW::SDLRendererAAGfxFilter::FilterInfo;
    default: return nullptr;
    }
}

String VitaGXMGraphicsFactory::GetDefaultFilterID() const
{
    return ALSW::SDLRendererGfxFilter::FilterInfo.Id;
}

/* static */ VitaGXMGraphicsFactory *VitaGXMGraphicsFactory::GetFactory()
{
    if (!_factory)
        _factory = new VitaGXMGraphicsFactory();
    return _factory;
}

VitaGXMGraphicsDriver *VitaGXMGraphicsFactory::EnsureDriverCreated()
{
    if (!_driver)
        _driver = new VitaGXMGraphicsDriver();
    return _driver;
}

SDLRendererGfxFilter *VitaGXMGraphicsFactory::CreateFilter(const String &id)
{
    if (ALSW::SDLRendererGfxFilter::FilterInfo.Id.CompareNoCase(id) == 0)
        return new ALSW::SDLRendererGfxFilter();
    if (ALSW::SDLRendererAAGfxFilter::FilterInfo.Id.CompareNoCase(id) == 0)
        return new ALSW::SDLRendererAAGfxFilter();
    return nullptr;
}

} // namespace VITAGXM
} // namespace Engine
} // namespace AGS

#endif // AGS_PLATFORM_OS_VITA
