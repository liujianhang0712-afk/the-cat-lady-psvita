//=============================================================================
//
// Adventure Game Studio (AGS) - PlayStation Vita GPU Graphics Driver
//
// Hardware-accelerated GPUGraphicsDriver backed directly by SDL2's native
// "VITA gxm" renderer (PowerVR SGX543MP4+ via SceGxm).
//
//=============================================================================
#ifndef __AGS_EE_GFX__ALI3DVITAGXM_H
#define __AGS_EE_GFX__ALI3DVITAGXM_H

#include "platform/platform.h"

#if AGS_PLATFORM_OS_VITA

#include <memory>
#include <vector>
#include <SDL.h>

#include "gfx/bitmap.h"
#include "gfx/ddb.h"
#include "gfx/gfxdriverbase.h"
#include "gfx/gfxdriverfactorybase.h"
#include "gfx/gfxfilter_sdl_renderer.h"
#include "util/string.h"

namespace AGS
{
namespace Engine
{
namespace VITAGXM
{

using Common::Bitmap;
using Common::String;
using ALSW::SDLRendererGfxFilter;
typedef std::shared_ptr<SDLRendererGfxFilter> PSDLRenderFilter;

struct VitaGXMTextureTile : public TextureTile
{
    SDL_Texture *sdlTex = nullptr;
};

struct VitaGXMTexture : Texture
{
    std::shared_ptr<SDL_Renderer*> _rendererGuard;
    std::vector<VitaGXMTextureTile> _tiles;
    size_t _memSize = 0;

    VitaGXMTexture(const GraphicResolution &res, bool rt, std::shared_ptr<SDL_Renderer*> guard)
        : Texture(res, rt)
        , _rendererGuard(std::move(guard))
    {
    }

    ~VitaGXMTexture() override;
    size_t GetMemSize() const override { return _memSize; }
};

class VitaGXMBitmap final : public BaseDDB
{
public:
    uint32_t GetRefID() const override { return _data ? _data->ID : UINT32_MAX; }
    bool IsValid() const override { return _data != nullptr && !_data->_tiles.empty(); }

    void AttachData(std::shared_ptr<Texture> txdata, int txflags) override
    {
        assert(txdata);
        _data = std::static_pointer_cast<VitaGXMTexture>(txdata);
        _size = _data->Res;
        _scaledSize = _size;
        _colDepth = _data->Res.ColorDepth;
        _txFlags = txflags;
    }

    void DetachData() override
    {
        _data.reset();
    }

    bool GetUseResampler() const override { return _useResampler; }
    void SetStretch(int width, int height, bool useResampler) override
    {
        _scaledSize = Size(width, height);
        _useResampler = useResampler;
    }

    VitaGXMBitmap() = default;

    VitaGXMBitmap(int width, int height, int colDepth, int txflags)
    {
        _size = Size(width, height);
        _scaledSize = _size;
        _colDepth = colDepth;
        _txFlags = txflags;
    }

    ~VitaGXMBitmap() override = default;

    VitaGXMTexture *GetTexture() const { return _data.get(); }
    std::shared_ptr<VitaGXMTexture> GetSharedTexture() const { return _data; }

    void SetTexture(std::shared_ptr<VitaGXMTexture> data)
    {
        _data = std::move(data);
        if (_data)
        {
            _size = _data->Res;
            if (_scaledSize.IsNull())
                _scaledSize = _size;
            _colDepth = _data->Res.ColorDepth;
        }
    }

private:
    std::shared_ptr<VitaGXMTexture> _data;
    bool _useResampler = false;
};

// 2D axis-aligned affine transform for a sprite batch in top-down screen space:
//   screen_x = local_x * ScaleX + OffX
//   screen_y = local_y * ScaleY + OffY
// Negative ScaleX / ScaleY encode horizontal / vertical flips.
struct VitaGXMSpriteBatch
{
    uint32_t ID = 0u;
    VitaGXMBitmap *RenderTarget = nullptr;
    Rect Viewport;
    float OffX = 0.f;
    float OffY = 0.f;
    float ScaleX = 1.f;
    float ScaleY = 1.f;
    SpriteColorTransform Color;
    bool Skip = false;
};

struct VitaGXMDrawListEntry
{
    VitaGXMBitmap *ddb = nullptr;
    uint32_t node = 0;
    int x = 0;
    int y = 0;
    // Extra color payload used for DRAWENTRY_FADE / DRAWENTRY_TINT
    uint8_t r = 0, g = 0, b = 0, a = 0;
    bool skip = false;

    VitaGXMDrawListEntry() = default;
    VitaGXMDrawListEntry(VitaGXMBitmap *ddb_, uint32_t node_, int x_, int y_)
        : ddb(ddb_), node(node_), x(x_), y(y_) {}
};

class VitaGXMModeList : public IGfxModeList
{
public:
    explicit VitaGXMModeList(const std::vector<DisplayMode> &modes)
        : _modes(modes) {}

    int GetModeCount() const override { return static_cast<int>(_modes.size()); }

    bool GetMode(int index, DisplayMode &mode) const override
    {
        if (index >= 0 && static_cast<size_t>(index) < _modes.size())
        {
            mode = _modes[index];
            return true;
        }
        return false;
    }

private:
    std::vector<DisplayMode> _modes;
};

class VitaGXMGraphicsDriver : public GPUGraphicsDriver
{
public:
    VitaGXMGraphicsDriver();
    ~VitaGXMGraphicsDriver() override;

    // Identification
    const char *GetDriverID() override { return "VitaGXM"; }
    const char *GetDriverName() override { return "SDL2 VITA GXM (GPU)"; }

    // Attributes
    bool ShouldReleaseRenderTargets() override { return false; }

    // Mode initialization
    bool SetDisplayMode(const DisplayMode &mode) override;
    void UpdateDeviceScreen(const Size &screen_size) override;
    bool SetNativeResolution(const GraphicResolution &native_res) override;
    bool SetRenderFrame(const Rect &dst_rect) override;
    int  GetDisplayDepthForNativeDepth(int native_color_depth) const override;
    IGfxModeList *GetSupportedModeList(int display_index, int color_depth) override;
    bool IsModeSupported(const DisplayMode &mode) override;
    PGfxFilter GetGraphicsFilter() const override;

    void SetGraphicsFilter(PSDLRenderFilter filter);
    void UnInit();

    // Miscellaneous setup
    bool DoesSupportVsyncToggle() override { return _capsVsync; }
    void RenderSpritesAtScreenResolution(bool /*enabled*/) override {}
    void UseSmoothScaling(bool enabled) override { _smoothScaling = enabled; }
    bool SupportsGammaControl() override { return false; }
    void SetGamma(int /*newGamma*/) override {}

    // Texture management
    int  GetCompatibleBitmapFormat(int color_depth) override;
    uint64_t GetAvailableTextureMemory() override;
    IDriverDependantBitmap *CreateDDB() override;
    IDriverDependantBitmap *CreateDDB(int width, int height, int color_depth, int txflags) override;
    IDriverDependantBitmap *CreateRenderTargetDDB(int width, int height, int color_depth, int txflags) override;
    void UpdateDDBFromBitmap(IDriverDependantBitmap *ddb, const Bitmap *bitmap, bool has_alpha) override;
    void DestroyDDB(IDriverDependantBitmap *ddb) override;

    Texture *CreateTexture(int width, int height, int color_depth, int txflags) override;
    void UpdateTexture(Texture *txdata, const Bitmap *bitmap, bool has_alpha, bool opaque) override;
    std::shared_ptr<Texture> GetTexture(IDriverDependantBitmap *ddb) override;

    // Preparing a scene
    void DrawSprite(int x, int y, IDriverDependantBitmap *ddb) override;
    void AddRenderEvent(int evt, int param) override;
    void SetScreenFade(int red, int green, int blue) override;
    void SetScreenTint(int red, int green, int blue) override;
    void RedrawLastFrame(uint32_t batch_skip_filter) override;

    // Rendering and presenting
    void ClearRectangle(int x1, int y1, int x2, int y2, RGB *colorToUse) override;
    void Render() override;
    void Render(int xoff, int yoff, Common::GraphicFlip flip) override;
    void Render(IDriverDependantBitmap *target) override;
    void RenderToBackBuffer() override;

    // Screen capture / transitions
    void GetCopyOfScreenIntoDDB(IDriverDependantBitmap *target, uint32_t batch_skip_filter = 0u) override;
    bool GetCopyOfScreenIntoBitmap(Bitmap *destination, const Rect *src_rect, bool at_native_res,
        GraphicResolution *want_fmt, uint32_t batch_skip_filter = 0u) override;

    // Zero-stall single-pixel alpha sample from a linear CDRAM streaming texture.
    // Used by hit-testing on Vita to avoid re-reading RLE sprites from ux0:.
    static bool SampleTexturePixelAlpha(const Texture *txdata, int x, int y, uint8_t &out_alpha);

protected:
    bool SetVsyncImpl(bool vsync, bool &vsync_res) override;
    IDriverDependantBitmap *CreateDDB(std::shared_ptr<Texture> txdata, int txflags) override;
    size_t GetLastDrawEntryIndex() override { return _spriteList.size(); }

    void InitSpriteBatch(size_t index, const SpriteBatchDesc &desc) override;
    void ResetAllBatches() override;

private:
    void ReleaseDisplayMode();

    void ClearDrawBackups();
    void BackupDrawLists();
    void RestoreDrawLists();
    void FilterSpriteBatches(uint32_t skip_filter);

    void UpdateTextureTile(VitaGXMTextureTile &tile, const Bitmap *bitmap, bool has_alpha, bool opaque);
    void ApplyTextureScaleMode(SDL_Texture *tex, bool smooth) const;

    void RenderToSurface(SDL_Texture *base_target, const Size &base_size, bool clear_lists);
    void RenderSpriteBatches(SDL_Texture *base_target, const Size &base_size);
    size_t RenderSpriteBatch(const VitaGXMSpriteBatch &batch, size_t from, const Size &surf_size);
    void RenderSprite(const VitaGXMDrawListEntry &entry, const VitaGXMSpriteBatch &batch, const Size &surf_size);
    void DumpFrameDiagnostics() const;

    PSDLRenderFilter _filter;
    SDL_Renderer *_renderer = nullptr;
    std::shared_ptr<SDL_Renderer*> _rendererGuard;
    int _renderOffX = 0;
    int _renderOffY = 0;

    bool _smoothScaling = false;
    int _fullscreenDisplay = -1;

    std::vector<VitaGXMSpriteBatch> _spriteBatches;
    std::vector<VitaGXMDrawListEntry> _spriteList;

    // Draw list backups for RedrawLastFrame / GetCopyOfScreenInto*
    SpriteBatchDescs _backupBatchDescs;
    std::vector<std::pair<size_t, size_t>> _backupBatchRange;
    std::vector<VitaGXMSpriteBatch> _backupBatches;
    std::vector<VitaGXMDrawListEntry> _backupSpriteList;

    // Periodic GPU performance stats (logged every 5s to boot.log)
    uint32_t _perfLastReport = 0;
    uint32_t _perfFrames = 0;
    uint64_t _perfRenderUs = 0;
    uint64_t _perfPresentUs = 0;
    uint64_t _perfUploadUs = 0;
    uint32_t _perfUploads = 0;
    uint32_t _perfSpritesTotal = 0;
};

class VitaGXMGraphicsFactory : public GfxDriverFactoryBase<VitaGXMGraphicsDriver, SDLRendererGfxFilter>
{
public:
    ~VitaGXMGraphicsFactory() override;

    size_t               GetFilterCount() const override;
    const GfxFilterInfo *GetFilterInfo(size_t index) const override;
    String               GetDefaultFilterID() const override;

    static VitaGXMGraphicsFactory *GetFactory();

private:
    VitaGXMGraphicsDriver *EnsureDriverCreated() override;
    SDLRendererGfxFilter  *CreateFilter(const String &id) override;

    static VitaGXMGraphicsFactory *_factory;
};

} // namespace VITAGXM
} // namespace Engine
} // namespace AGS

#endif // AGS_PLATFORM_OS_VITA
#endif // __AGS_EE_GFX__ALI3DVITAGXM_H
