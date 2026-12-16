/***********************************************************
 * AGSBlend                                                *
 *                                                         *
 * Author: Steven Poulton                                  *
 *                                                         *
 * Date: 09/01/2011                                        *
 *                                                         *
 * Description: An AGS Plugin to allow true Alpha Blending *
 *                                                         *
 ***********************************************************/

#pragma region Defines_and_Includes

#include "platform/platform.h"

#define MIN_EDITOR_VERSION 1
#define MIN_ENGINE_VERSION 3

#if (AGS_PLATFORM_OS_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <vector>

#if !defined(BUILTIN_PLUGINS)
#define THIS_IS_THE_PLUGIN
#endif

#include "plugin/agsplugin.h"

#if defined(BUILTIN_PLUGINS)
namespace agsblend {
#endif

typedef unsigned char uint8;

#define DEFAULT_RGB_R_SHIFT_32  16
#define DEFAULT_RGB_G_SHIFT_32  8
#define DEFAULT_RGB_B_SHIFT_32  0
#define DEFAULT_RGB_A_SHIFT_32  24

#define abs(a)						 ((a)<0 ? -(a) : (a))				 
#define ChannelBlend_Normal(B,L)     ((uint8)(B))
#define ChannelBlend_Lighten(B,L)    ((uint8)((L > B) ? L:B))
#define ChannelBlend_Darken(B,L)     ((uint8)((L > B) ? B:L))
#define ChannelBlend_Multiply(B,L)   ((uint8)((B * L) / 255))
#define ChannelBlend_Average(B,L)    ((uint8)((B + L) / 2))
#define ChannelBlend_Add(B,L)        ((uint8)(std::min(255, (B + L))))
#define ChannelBlend_Subtract(B,L)   ((uint8)((B + L < 255) ? 0:(B + L - 255)))
#define ChannelBlend_Difference(B,L) ((uint8)(abs(B - L)))
#define ChannelBlend_Negation(B,L)   ((uint8)(255 - abs(255 - B - L)))
#define ChannelBlend_Screen(B,L)     ((uint8)(255 - (((255 - B) * (255 - L)) >> 8)))
#define ChannelBlend_Exclusion(B,L)  ((uint8)(B + L - 2 * B * L / 255))
#define ChannelBlend_Overlay(B,L)    ((uint8)((L < 128) ? (2 * B * L / 255):(255 - 2 * (255 - B) * (255 - L) / 255)))
#define ChannelBlend_SoftLight(B,L)  ((uint8)((L < 128)?(2*((B>>1)+64))*((float)L/255):(255-(2*(255-((B>>1)+64))*(float)(255-L)/255))))
#define ChannelBlend_HardLight(B,L)  (ChannelBlend_Overlay(L,B))
#define ChannelBlend_ColorDodge(B,L) ((uint8)((L == 255) ? L:std::min(255, ((B << 8 ) / (255 - L)))))
#define ChannelBlend_ColorBurn(B,L)  ((uint8)((L == 0) ? L:std::max(0, (255 - ((255 - B) << 8 ) / L))))
#define ChannelBlend_LinearDodge(B,L)(ChannelBlend_Add(B,L))
#define ChannelBlend_LinearBurn(B,L) (ChannelBlend_Subtract(B,L))
#define ChannelBlend_LinearLight(B,L)((uint8)(L < 128)?ChannelBlend_LinearBurn(B,(2 * L)):ChannelBlend_LinearDodge(B,(2 * (L - 128))))
#define ChannelBlend_VividLight(B,L) ((uint8)(L < 128)?ChannelBlend_ColorBurn(B,(2 * L)):ChannelBlend_ColorDodge(B,(2 * (L - 128))))
#define ChannelBlend_PinLight(B,L)   ((uint8)(L < 128)?ChannelBlend_Darken(B,(2 * L)):ChannelBlend_Lighten(B,(2 * (L - 128))))
#define ChannelBlend_HardMix(B,L)    ((uint8)((ChannelBlend_VividLight(B,L) < 128) ? 0:255))
#define ChannelBlend_Reflect(B,L)    ((uint8)((L == 255) ? L:std::min(255, (B * B / (255 - L)))))
#define ChannelBlend_Glow(B,L)       (ChannelBlend_Reflect(L,B))
#define ChannelBlend_Phoenix(B,L)    ((uint8)(std::min(B,L) - std::max(B,L) + 255))
#define ChannelBlend_Alpha(B,L,O)    ((uint8)(O * B + (1 - O) * L))
#define ChannelBlend_AlphaF(B,L,F,O) (ChannelBlend_Alpha(F(B,L),B,O))


#pragma endregion

#if (AGS_PLATFORM_OS_WINDOWS) && !defined(BUILTIN_PLUGINS)

// The standard Windows DLL entry point

BOOL APIENTRY DllMain( HANDLE hModule, 
                       DWORD  ul_reason_for_call, 
                       LPVOID lpReserved) {

  switch (ul_reason_for_call)	{
		case DLL_PROCESS_ATTACH:
		case DLL_THREAD_ATTACH:
		case DLL_THREAD_DETACH:
		case DLL_PROCESS_DETACH:
			break;
  }
  return TRUE;
}
#endif

//define engine

IAGSEngine *engine;

                
#pragma region Color_Functions


  int getr32(int c)
{
   return ((c >> DEFAULT_RGB_R_SHIFT_32) & 0xFF);
}


int getg32 (int c)
{
   return ((c >> DEFAULT_RGB_G_SHIFT_32) & 0xFF);
}


int getb32 (int c)
{
   return ((c >> DEFAULT_RGB_B_SHIFT_32) & 0xFF);
}


int geta32 (int c)
{
   return ((c >> DEFAULT_RGB_A_SHIFT_32) & 0xFF);
}


int makeacol32 (int r, int g, int b, int a)
{
   return ((r << DEFAULT_RGB_R_SHIFT_32) |
           (g << DEFAULT_RGB_G_SHIFT_32) |
           (b << DEFAULT_RGB_B_SHIFT_32) |
           (a << DEFAULT_RGB_A_SHIFT_32));
}

#pragma endregion

#pragma region Pixel32_Definition

struct Pixel32{
      
      public:
             Pixel32();
             ~Pixel32() = default;
			 int GetColorAsInt();
             int Red;
             int Green;
             int Blue;
             int Alpha;
         
};

Pixel32::Pixel32() {
	Red = 0;
	Blue = 0;
	Green = 0;
	Alpha = 0;             
}

int Pixel32::GetColorAsInt() {

	return makeacol32(Red,Green,Blue,Alpha);

}

#pragma endregion

/// <summary>
/// Gets the alpha value at coords x,y
/// </summary>
int GetAlpha(int sprite, int x, int y){
    
	
    BITMAP *engineSprite = engine->GetSpriteGraphic(sprite);
    
    unsigned char **charbuffer = engine->GetRawBitmapSurface (engineSprite);
    unsigned int **longbuffer = (unsigned int**)charbuffer;

    int alpha = geta32(longbuffer[y][x]);

    engine->ReleaseBitmapSurface (engineSprite);   
    
    return alpha;

}

/// <summary>
/// Sets the alpha value at coords x,y
/// </summary>
int PutAlpha(int sprite, int x, int y, int alpha){
    
    BITMAP *engineSprite = engine->GetSpriteGraphic(sprite);
    
    unsigned char **charbuffer = engine->GetRawBitmapSurface (engineSprite);
    unsigned int **longbuffer = (unsigned int**)charbuffer;

    
    int r = getr32(longbuffer[y][x]);
    int g = getg32(longbuffer[y][x]);
    int b = getb32(longbuffer[y][x]);
    longbuffer[y][x] = makeacol32(r,g,b,alpha);

    engine->ReleaseBitmapSurface (engineSprite);   
    
    return alpha;
    
}


/// <summary>
///  Translates index from a 2D array to a 1D array
/// </summary>
int xytolocale(int x, int y, int width){
    
 return (y * width + x);   
    
    
}

int HighPass(int sprite, int threshold){
    
    BITMAP* src = engine->GetSpriteGraphic(sprite);
    int srcWidth, srcHeight;
    
	engine->GetBitmapDimensions(src, &srcWidth, &srcHeight, nullptr);

    unsigned char **srccharbuffer = engine->GetRawBitmapSurface (src);
    unsigned int **srclongbuffer = (unsigned int**)srccharbuffer;
    
        for (int y = 0; y<srcHeight; y++){ 
         
         for (int x = 0; x<srcWidth; x++){
             
            int srcr = getb32(srclongbuffer[y][x]); 
            int srcg = getg32(srclongbuffer[y][x]);
            int srcb = getr32(srclongbuffer[y][x]);
            int tempmaxim = std::max(srcr, srcg);
			int maxim = std::max(tempmaxim, srcb);
            int tempmin = std::min( srcr, srcg);
            int minim = std::min( srcb, tempmin);
            int light = (maxim + minim) /2 ;
            if (light < threshold) srclongbuffer[y][x] = makeacol32(0,0,0,0);
         
         }
         
     } 
    
    return 0;
    
}


#if defined(__vita__)
extern "C" int vita_is_fast_forwarding();
#endif

int Blur (int sprite, int radius) {
#if defined(__vita__)
    // Visual blur is never displayed while fast-forwarding a skipped cutscene.
    if (vita_is_fast_forwarding())
        return 0;
#endif
    if (radius <= 0)
        return 0;

    BITMAP* src = engine->GetSpriteGraphic(sprite);
    if (!src)
        return 0;

    int srcWidth = 0, srcHeight = 0;
    engine->GetBitmapDimensions(src, &srcWidth, &srcHeight, nullptr);
    if (srcWidth <= 0 || srcHeight <= 0)
        return 0;

    unsigned char **srccharbuffer = engine->GetRawBitmapSurface(src);
    unsigned int **srclongbuffer = (unsigned int**)srccharbuffer;

    const int numofpixels = radius * 2 + 1;
    // Fixed-point reciprocal for fast exact division by numofpixels without software idiv
    // (total <= 255 * numofpixels; using 20-bit shift handles radius up to 4095).
    const uint32_t inv_win = ((1u << 20) + static_cast<uint32_t>(numofpixels) - 1u) / static_cast<uint32_t>(numofpixels);

    // Compact packed ARGB intermediate buffer (~1.9 MB for 800x600 vs 24.4 MB previously).
    std::vector<uint32_t> temp(static_cast<size_t>(srcWidth) * static_cast<size_t>(srcHeight));

    // Exact /255 for 0..65025: ((v + 1 + (v >> 8)) >> 8) matches integer v / 255 for all products of 8-bit values.
    auto div255 = [](uint32_t v) -> uint32_t {
        return (v + 1u + (v >> 8)) >> 8;
    };

    // Pass 1: Horizontal sliding-window box blur (row-major, sequential L1 access).
    for (int y = 0; y < srcHeight; ++y)
    {
        const uint32_t *src_row = srclongbuffer[y];
        uint32_t *tmp_row = temp.data() + static_cast<size_t>(y) * static_cast<size_t>(srcWidth);

        uint32_t totalr = 0, totalg = 0, totalb = 0, totala = 0;
        const int init_end = std::min(radius, srcWidth - 1);
        for (int kx = 0; kx <= init_end; ++kx)
        {
            const uint32_t c = src_row[kx];
            const uint32_t a = (c >> 24) & 0xFFu;
            totala += a;
            if (a != 0u)
            {
                totalr += div255(((c >> 16) & 0xFFu) * a);
                totalg += div255(((c >> 8) & 0xFFu) * a);
                totalb += div255((c & 0xFFu) * a);
            }
        }
        tmp_row[0] = ((static_cast<uint32_t>((static_cast<uint64_t>(totala) * inv_win) >> 20) & 0xFFu) << 24) |
                     ((static_cast<uint32_t>((static_cast<uint64_t>(totalr) * inv_win) >> 20) & 0xFFu) << 16) |
                     ((static_cast<uint32_t>((static_cast<uint64_t>(totalg) * inv_win) >> 20) & 0xFFu) << 8)  |
                      (static_cast<uint32_t>((static_cast<uint64_t>(totalb) * inv_win) >> 20) & 0xFFu);

        for (int x = 1; x < srcWidth; ++x)
        {
            const int out_x = x - radius - 1;
            if (out_x >= 0)
            {
                const uint32_t c = src_row[out_x];
                const uint32_t a = (c >> 24) & 0xFFu;
                totala -= a;
                if (a != 0u)
                {
                    totalr -= div255(((c >> 16) & 0xFFu) * a);
                    totalg -= div255(((c >> 8) & 0xFFu) * a);
                    totalb -= div255((c & 0xFFu) * a);
                }
            }
            const int in_x = x + radius;
            if (in_x < srcWidth)
            {
                const uint32_t c = src_row[in_x];
                const uint32_t a = (c >> 24) & 0xFFu;
                totala += a;
                if (a != 0u)
                {
                    totalr += div255(((c >> 16) & 0xFFu) * a);
                    totalg += div255(((c >> 8) & 0xFFu) * a);
                    totalb += div255((c & 0xFFu) * a);
                }
            }
            tmp_row[x] = ((static_cast<uint32_t>((static_cast<uint64_t>(totala) * inv_win) >> 20) & 0xFFu) << 24) |
                         ((static_cast<uint32_t>((static_cast<uint64_t>(totalr) * inv_win) >> 20) & 0xFFu) << 16) |
                         ((static_cast<uint32_t>((static_cast<uint64_t>(totalg) * inv_win) >> 20) & 0xFFu) << 8)  |
                          (static_cast<uint32_t>((static_cast<uint64_t>(totalb) * inv_win) >> 20) & 0xFFu);
        }
    }

    // Pass 2: Vertical sliding-window box blur swept ROW-BY-ROW using 4 L1-resident
    // scanline accumulators (eliminates 100% of cache-thrashing column strides).
    std::vector<uint32_t> col_r(static_cast<size_t>(srcWidth), 0u);
    std::vector<uint32_t> col_g(static_cast<size_t>(srcWidth), 0u);
    std::vector<uint32_t> col_b(static_cast<size_t>(srcWidth), 0u);
    std::vector<uint32_t> col_a(static_cast<size_t>(srcWidth), 0u);

    const int init_y_end = std::min(radius, srcHeight - 1);
    for (int ky = 0; ky <= init_y_end; ++ky)
    {
        const uint32_t *trow = temp.data() + static_cast<size_t>(ky) * static_cast<size_t>(srcWidth);
        for (int x = 0; x < srcWidth; ++x)
        {
            const uint32_t c = trow[x];
            const uint32_t a = (c >> 24) & 0xFFu;
            col_a[x] += a;
            if (a != 0u)
            {
                col_r[x] += div255(((c >> 16) & 0xFFu) * a);
                col_g[x] += div255(((c >> 8) & 0xFFu) * a);
                col_b[x] += div255((c & 0xFFu) * a);
            }
        }
    }

    for (int y = 0; y < srcHeight; ++y)
    {
        if (y > 0)
        {
            const int out_y = y - radius - 1;
            if (out_y >= 0)
            {
                const uint32_t *orow = temp.data() + static_cast<size_t>(out_y) * static_cast<size_t>(srcWidth);
                for (int x = 0; x < srcWidth; ++x)
                {
                    const uint32_t c = orow[x];
                    const uint32_t a = (c >> 24) & 0xFFu;
                    col_a[x] -= a;
                    if (a != 0u)
                    {
                        col_r[x] -= div255(((c >> 16) & 0xFFu) * a);
                        col_g[x] -= div255(((c >> 8) & 0xFFu) * a);
                        col_b[x] -= div255((c & 0xFFu) * a);
                    }
                }
            }
            const int in_y = y + radius;
            if (in_y < srcHeight)
            {
                const uint32_t *irow = temp.data() + static_cast<size_t>(in_y) * static_cast<size_t>(srcWidth);
                for (int x = 0; x < srcWidth; ++x)
                {
                    const uint32_t c = irow[x];
                    const uint32_t a = (c >> 24) & 0xFFu;
                    col_a[x] += a;
                    if (a != 0u)
                    {
                        col_r[x] += div255(((c >> 16) & 0xFFu) * a);
                        col_g[x] += div255(((c >> 8) & 0xFFu) * a);
                        col_b[x] += div255((c & 0xFFu) * a);
                    }
                }
            }
        }

        uint32_t *dst_row = srclongbuffer[y];
        for (int x = 0; x < srcWidth; ++x)
        {
            dst_row[x] = ((static_cast<uint32_t>((static_cast<uint64_t>(col_a[x]) * inv_win) >> 20) & 0xFFu) << 24) |
                         ((static_cast<uint32_t>((static_cast<uint64_t>(col_r[x]) * inv_win) >> 20) & 0xFFu) << 16) |
                         ((static_cast<uint32_t>((static_cast<uint64_t>(col_g[x]) * inv_win) >> 20) & 0xFFu) << 8)  |
                          (static_cast<uint32_t>((static_cast<uint64_t>(col_b[x]) * inv_win) >> 20) & 0xFFu);
        }
    }

    engine->ReleaseBitmapSurface(src);
    return 0;
}

int Clamp(int val, int min, int max){
    
 if (val < min) return min;
 else if (val > max) return max;
 else return val;   
    
}

int DrawSprite(int destination, int sprite, int x, int y, int DrawMode, int trans){
    
    trans = 100 - trans;
    if (trans == 0)
        return 0;

    int srcWidth, srcHeight, destWidth, destHeight;
    
    BITMAP* src = engine->GetSpriteGraphic(sprite);
    BITMAP* dest = engine->GetSpriteGraphic(destination);
        
    engine->GetBitmapDimensions(src, &srcWidth, &srcHeight, nullptr);
    engine->GetBitmapDimensions(dest, &destWidth, &destHeight, nullptr);
    
    if (x > destWidth || y > destHeight || x + srcWidth < 0 || y + srcHeight < 0) return 1; // offscreen
    
    unsigned char **srccharbuffer = engine->GetRawBitmapSurface (src);
    unsigned int **srclongbuffer = (unsigned int**)srccharbuffer;
    
    unsigned char **destcharbuffer = engine->GetRawBitmapSurface (dest);
    unsigned int **destlongbuffer = (unsigned int**)destcharbuffer;
    
   
     
    if (srcWidth + x > destWidth) srcWidth = destWidth - x - 1;
    if (srcHeight + y > destHeight) srcHeight = destHeight - y - 1;

    int destx, desty; 
    int srcr, srcg, srcb, srca, destr, destg, destb, desta, finalr, finalg, finalb, finala;
    unsigned int col;
    int starty = 0;
    int startx = 0;

    if (x < 0) startx = -1 * x;
    if (y < 0) starty = -1 * y;

    int ycount = 0;
    int xcount = 0;
    for(ycount = starty; ycount<srcHeight; ycount ++){
            
        for(xcount = startx; xcount<srcWidth; xcount ++){
            
            destx = xcount + x;
            desty = ycount + y;
            
            srca =  (geta32(srclongbuffer[ycount][xcount]));
            
            if (srca != 0) {
                srca = srca * trans / 100;     
                srcr =  getr32(srclongbuffer[ycount][xcount]);  
                srcg =  getg32(srclongbuffer[ycount][xcount]);
                srcb =  getb32(srclongbuffer[ycount][xcount]);
    
                destr =  getr32(destlongbuffer[desty][destx]);
                destg =  getg32(destlongbuffer[desty][destx]);
                destb =  getb32(destlongbuffer[desty][destx]);
                desta =  geta32(destlongbuffer[desty][destx]);
                

     
                
                switch (DrawMode) {
                
                case 0:
                     
                     finalr = srcr;
                     finalg = srcg;
                     finalb = srcb;   
                     break;                                       
                
                case 1:
                     
                     finalr = ChannelBlend_Lighten(srcr,destr);                    
                     finalg = ChannelBlend_Lighten(srcg,destg);
                     finalb = ChannelBlend_Lighten(srcb,destb);                                          
                     break;
                
                case 2:
                     
                     
                     finalr = ChannelBlend_Darken(srcr,destr);                    
                     finalg = ChannelBlend_Darken(srcg,destg);
                     finalb = ChannelBlend_Darken(srcb,destb);    
                     break; 

                case 3:
                     
                     
                     finalr = ChannelBlend_Multiply(srcr,destr);                    
                     finalg = ChannelBlend_Multiply(srcg,destg);
                     finalb = ChannelBlend_Multiply(srcb,destb);    
                     break;                           
                       
                case 4:
                     
                     
                     finalr = ChannelBlend_Add(srcr,destr);                    
                     finalg = ChannelBlend_Add(srcg,destg);
                     finalb = ChannelBlend_Add(srcb,destb);    
                     break;        
                     
                case 5:
                     
                     
                     finalr = ChannelBlend_Subtract(srcr,destr);                    
                     finalg = ChannelBlend_Subtract(srcg,destg);
                     finalb = ChannelBlend_Subtract(srcb,destb);    
                     break;  
                     
                case 6:
                     
                     
                     finalr = ChannelBlend_Difference(srcr,destr);                    
                     finalg = ChannelBlend_Difference(srcg,destg);
                     finalb = ChannelBlend_Difference(srcb,destb);    
                     break;  
                     
                case 7:
                     
                     
                     finalr = ChannelBlend_Negation(srcr,destr);                    
                     finalg = ChannelBlend_Negation(srcg,destg);
                     finalb = ChannelBlend_Negation(srcb,destb);    
                     break;  
                     
                case 8:
                     
                     
                     finalr = ChannelBlend_Screen(srcr,destr);                    
                     finalg = ChannelBlend_Screen(srcg,destg);
                     finalb = ChannelBlend_Screen(srcb,destb);    
                     break;                                                                                                       
                       
                                
                case 9:
                     
                     
                     finalr = ChannelBlend_Exclusion(srcr,destr);                    
                     finalg = ChannelBlend_Exclusion(srcg,destg);
                     finalb = ChannelBlend_Exclusion(srcb,destb);    
                     break;                                                                                                       
                       
                
                case 10:
                     
                     
                     finalr = ChannelBlend_Overlay(srcr,destr);                    
                     finalg = ChannelBlend_Overlay(srcg,destg);
                     finalb = ChannelBlend_Overlay(srcb,destb);    
                     break;                                                                                                       
                       
                
                case 11:
                     
                     
                     finalr = ChannelBlend_SoftLight(srcr,destr);                    
                     finalg = ChannelBlend_SoftLight(srcg,destg);
                     finalb = ChannelBlend_SoftLight(srcb,destb);    
                     break; 
                     
                case 12:
                     
                     
                     finalr = ChannelBlend_HardLight(srcr,destr);                    
                     finalg = ChannelBlend_HardLight(srcg,destg);
                     finalb = ChannelBlend_HardLight(srcb,destb);    
                     break;   
                     
                case 13:
                     
                     
                     finalr = ChannelBlend_ColorDodge(srcr,destr);                    
                     finalg = ChannelBlend_ColorDodge(srcg,destg);
                     finalb = ChannelBlend_ColorDodge(srcb,destb);    
                     break;   
                     
                case 14:
                     
                     
                     finalr = ChannelBlend_ColorBurn(srcr,destr);                    
                     finalg = ChannelBlend_ColorBurn(srcg,destg);
                     finalb = ChannelBlend_ColorBurn(srcb,destb);    
                     break;   
                     
                case 15:
                     
                     
                     finalr = ChannelBlend_LinearDodge(srcr,destr);                    
                     finalg = ChannelBlend_LinearDodge(srcg,destg);
                     finalb = ChannelBlend_LinearDodge(srcb,destb);    
                     break;   
                     
                case 16:
                     
                     
                     finalr = ChannelBlend_LinearBurn(srcr,destr);                    
                     finalg = ChannelBlend_LinearBurn(srcg,destg);
                     finalb = ChannelBlend_LinearBurn(srcb,destb);    
                     break;                                                                                                                                                                                                                  
                       
                 
                
                case 17:
                     
                     
                     finalr = ChannelBlend_LinearLight(srcr,destr);                    
                     finalg = ChannelBlend_LinearLight(srcg,destg);
                     finalb = ChannelBlend_LinearLight(srcb,destb);    
                     break;                                                                                                                                                                                                                  
                       
                
                
                case 18:
                     
                     
                     finalr = ChannelBlend_VividLight(srcr,destr);                    
                     finalg = ChannelBlend_VividLight(srcg,destg);
                     finalb = ChannelBlend_VividLight(srcb,destb);    
                     break;   
                     
                case 19:
                     
                     
                     finalr = ChannelBlend_PinLight(srcr,destr);                    
                     finalg = ChannelBlend_PinLight(srcg,destg);
                     finalb = ChannelBlend_PinLight(srcb,destb);    
                     break; 

                case 20:
                     
                     
                     finalr = ChannelBlend_HardMix(srcr,destr);                    
                     finalg = ChannelBlend_HardMix(srcg,destg);
                     finalb = ChannelBlend_HardMix(srcb,destb);    
                     break;                                                                                                                                                                                                                                                          
                     
                case 21:
                     
                     
                     finalr = ChannelBlend_Reflect(srcr,destr);                    
                     finalg = ChannelBlend_Reflect(srcg,destg);
                     finalb = ChannelBlend_Reflect(srcb,destb);    
                     break;   
                     
                case 22:
                     
                     
                     finalr = ChannelBlend_Glow(srcr,destr);                    
                     finalg = ChannelBlend_Glow(srcg,destg);
                     finalb = ChannelBlend_Glow(srcb,destb);    
                     break; 
                     
                case 23:
                     
                     
                     finalr = ChannelBlend_Phoenix(srcr,destr);                    
                     finalg = ChannelBlend_Phoenix(srcg,destg);
                     finalb = ChannelBlend_Phoenix(srcb,destb);    
                     break;                                                              
                       
                } 
                                                               
                finala = 255-(255-srca)*(255-desta)/255;                                              
                finalr = srca*finalr/finala + desta*destr*(255-srca)/finala/255;
                finalg = srca*finalg/finala + desta*destg*(255-srca)/finala/255;
                finalb = srca*finalb/finala + desta*destb*(255-srca)/finala/255;
                col = makeacol32(finalr, finalg, finalb, finala);
                destlongbuffer[desty][destx] = col;
            
            }
            
            
          }    
               
    }      
    
    engine->ReleaseBitmapSurface(src);
    engine->ReleaseBitmapSurface(dest);
    engine->NotifySpriteUpdated(destination);
    return 0;
    
}


int DrawAdd(int destination, int sprite, int x, int y, float scale){
  
	    
    int srcWidth, srcHeight, destWidth, destHeight;
    
    BITMAP* src = engine->GetSpriteGraphic(sprite);
    BITMAP* dest = engine->GetSpriteGraphic(destination);
    
    engine->GetBitmapDimensions(src, &srcWidth, &srcHeight, nullptr);
    engine->GetBitmapDimensions(dest, &destWidth, &destHeight, nullptr);
    
    if (x > destWidth || y > destHeight) return 1; // offscreen

    unsigned char **srccharbuffer = engine->GetRawBitmapSurface (src);
    unsigned int **srclongbuffer = (unsigned int**)srccharbuffer;
    
    unsigned char **destcharbuffer = engine->GetRawBitmapSurface (dest);
    unsigned int **destlongbuffer = (unsigned int**)destcharbuffer;
    
    if (srcWidth + x > destWidth) srcWidth = destWidth - x - 1;
    if (srcHeight + y > destHeight) srcHeight = destHeight - y - 1;

    int destx, desty; 
    int srcr, srcg, srcb, srca, destr, destg, destb, desta, finalr, finalg, finalb, finala;
    unsigned int col;
    int ycount = 0;
    int xcount = 0;

    int starty = 0;
    int startx = 0;

    if (x < 0) startx = -1 * x;
    if (y < 0) starty = -1 * y;



    for(ycount = starty; ycount<srcHeight; ycount ++){
            
        for(xcount = startx; xcount<srcWidth; xcount ++){
            
            destx = xcount + x;
            desty = ycount + y;
                       
            srca =  (geta32(srclongbuffer[ycount][xcount]));
            
            if (srca != 0) {
                     
                     
                srcr =  getr32(srclongbuffer[ycount][xcount]) * srca / 255 * scale;  
                srcg =  getg32(srclongbuffer[ycount][xcount]) * srca / 255 * scale;
                srcb =  getb32(srclongbuffer[ycount][xcount]) * srca / 255 * scale;
                desta =  geta32(destlongbuffer[desty][destx]);
                
                if (desta == 0){
                   destr = 0;
                   destg = 0;
                   destb = 0;          
                          
                }
                else {                          
                destr =  getr32(destlongbuffer[desty][destx]);
                destg =  getg32(destlongbuffer[desty][destx]);
                destb =  getb32(destlongbuffer[desty][destx]);
                }
                
                finala = 255-(255-srca)*(255-desta)/255;
                finalr = Clamp(srcr + destr, 0, 255);
                finalg = Clamp(srcg + destg, 0, 255);
                finalb = Clamp(srcb + destb, 0, 255);
                col = makeacol32(finalr, finalg, finalb, finala);
                destlongbuffer[desty][destx] = col;
            
            }
            
          }    
               
    }      
    
    engine->ReleaseBitmapSurface(src);
    engine->ReleaseBitmapSurface(dest);
    engine->NotifySpriteUpdated(destination);
    return 0;
    
    
    
}



int DrawAlpha(int destination, int sprite, int x, int y, int trans)
{
    
    trans = 100 - trans;
    
    int srcWidth, srcHeight, destWidth, destHeight;
    
    BITMAP* src = engine->GetSpriteGraphic(sprite);
    BITMAP* dest = engine->GetSpriteGraphic(destination);
    
    engine->GetBitmapDimensions(src, &srcWidth, &srcHeight, nullptr);
    engine->GetBitmapDimensions(dest, &destWidth, &destHeight, nullptr);
    
    if (x > destWidth || y > destHeight) return 1; // offscreen

    unsigned char **srccharbuffer = engine->GetRawBitmapSurface (src);
    unsigned int **srclongbuffer = (unsigned int**)srccharbuffer;
    
    unsigned char **destcharbuffer = engine->GetRawBitmapSurface (dest);
    unsigned int **destlongbuffer = (unsigned int**)destcharbuffer;
    
    if (srcWidth + x > destWidth) srcWidth = destWidth - x - 1;
    if (srcHeight + y > destHeight) srcHeight = destHeight - y - 1;

    int destx, desty; 
    int srcr, srcg, srcb, srca, destr, destg, destb, desta, finalr, finalg, finalb, finala;
    
    int ycount = 0;
    int xcount = 0;

	int starty = 0;
    int startx = 0;

    if (x < 0) startx = -1 * x;
    if (y < 0) starty = -1 * y;


    for(ycount = starty; ycount<srcHeight; ycount ++){
            
        for(xcount = startx; xcount<srcWidth; xcount ++){
            
            destx = xcount + x;
            desty = ycount + y;
                       
            srca =  (geta32(srclongbuffer[ycount][xcount])) * trans / 100;
            
            if (srca != 0) {
                     
                srcr =  getr32(srclongbuffer[ycount][xcount]);  
                srcg =  getg32(srclongbuffer[ycount][xcount]);
                srcb =  getb32(srclongbuffer[ycount][xcount]);
    
                destr =  getr32(destlongbuffer[desty][destx]);
                destg =  getg32(destlongbuffer[desty][destx]);
                destb =  getb32(destlongbuffer[desty][destx]);
                desta =  geta32(destlongbuffer[desty][destx]);

                finala = 255-(255-srca)*(255-desta)/255;
                finalr = srca*srcr/finala + desta*destr*(255-srca)/finala/255;
                finalg = srca*srcg/finala + desta*destg*(255-srca)/finala/255;
                finalb = srca*srcb/finala + desta*destb*(255-srca)/finala/255;
                
                destlongbuffer[desty][destx] = makeacol32(finalr, finalg, finalb, finala);
            
            }
            
          }    
               
    }      
    
    engine->ReleaseBitmapSurface(src);
    engine->ReleaseBitmapSurface(dest);
    engine->NotifySpriteUpdated(destination);
    
    return 0;
}


#if (AGS_PLATFORM_OS_WINDOWS) && !defined(BUILTIN_PLUGINS)

//==============================================================================

// ***** Design time *****

IAGSEditor *editor; // Editor interface

const char *ourScriptHeader =
  "import int DrawAlpha(int destination, int sprite, int x, int y, int transparency);\r\n"
  "import int GetAlpha(int sprite, int x, int y);\r\n"
  "import int PutAlpha(int sprite, int x, int y, int alpha);\r\n"
  "import int Blur(int sprite, int radius);\r\n"
  "import int HighPass(int sprite, int threshold);\r\n"
  "import int DrawAdd(int destination, int sprite, int x, int y, float scale);\r\n"
  "import int DrawSprite(int destination, int sprite, int x, int y, int DrawMode, int trans);";




//------------------------------------------------------------------------------

LPCSTR AGS_GetPluginName()
{
	return ("AGSBlend");
}

//------------------------------------------------------------------------------

int AGS_EditorStartup(IAGSEditor *lpEditor)
{
	// User has checked the plugin to use it in their game
	
	// If it's an earlier version than what we need, abort.
	if (lpEditor->version < MIN_EDITOR_VERSION)
		return (-1);
	
	editor = lpEditor;
	editor->RegisterScriptHeader(ourScriptHeader);
	
	// Return 0 to indicate success
	return (0);
}

//------------------------------------------------------------------------------

void AGS_EditorShutdown()
{
	// User has un-checked the plugin from their game
	editor->UnregisterScriptHeader(ourScriptHeader);
}

//------------------------------------------------------------------------------

void AGS_EditorProperties(HWND parent)                        //*** optional ***
{
	// User has chosen to view the Properties of the plugin
	// We could load up an options dialog or something here instead
/*	MessageBox(parent,
	           L"AGSBlend v1.0 By Calin Leafshade",
	           L"About",
			   MB_OK | MB_ICONINFORMATION);
         */
}

//------------------------------------------------------------------------------

int AGS_EditorSaveGame(char *buffer, int bufsize)             //*** optional ***
{
	// Called by the editor when the current game is saved to disk.
	// Plugin configuration can be stored in [buffer] (max [bufsize] bytes)
	// Return the amount of bytes written in the buffer
	return (0);
}

//------------------------------------------------------------------------------

void AGS_EditorLoadGame(char *buffer, int bufsize)            //*** optional ***
{
	// Called by the editor when a game is loaded from disk
	// Previous written data can be read from [buffer] (size [bufsize]).
	// Make a copy of the data, the buffer is freed after this function call.
}

//==============================================================================

#endif

// ***** Run time *****

 // Engine interface

//------------------------------------------------------------------------------

#define REGISTER(x) engine->RegisterScriptFunction(#x, (void *) (x));
#define STRINGIFY(s) STRINGIFY_X(s)
#define STRINGIFY_X(s) #s

void AGS_EngineStartup(IAGSEngine *lpEngine)
{
	engine = lpEngine;
	
	// Make sure it's got the version with the features we need
	if (engine->version < MIN_ENGINE_VERSION)
		engine->AbortGame("Plugin needs engine version " STRINGIFY(MIN_ENGINE_VERSION) " or newer.");
	
	//register functions

	REGISTER(GetAlpha)
	REGISTER(PutAlpha)
    REGISTER(DrawAlpha)
    REGISTER(Blur)
    REGISTER(HighPass)
    REGISTER(DrawAdd)
    REGISTER(DrawSprite)
	

}

//------------------------------------------------------------------------------

void AGS_EngineShutdown()
{
	// Called by the game engine just before it exits.
	// This gives you a chance to free any memory and do any cleanup
	// that you need to do before the engine shuts down.
}

//------------------------------------------------------------------------------

intptr_t AGS_EngineOnEvent(int event, intptr_t data)          //*** optional ***
{
	switch (event)
	{
/*
		case AGSE_KEYPRESS:
		case AGSE_MOUSECLICK:
		case AGSE_POSTSCREENDRAW:
		case AGSE_PRESCREENDRAW:
		case AGSE_SAVEGAME:
		case AGSE_RESTOREGAME:
		case AGSE_PREGUIDRAW:
		case AGSE_LEAVEROOM:
		case AGSE_ENTERROOM:
		case AGSE_TRANSITIONIN:
		case AGSE_TRANSITIONOUT:
		case AGSE_FINALSCREENDRAW:
		case AGSE_TRANSLATETEXT:
		case AGSE_SCRIPTDEBUG:
		case AGSE_SPRITELOAD:
		case AGSE_PRERENDER:
		case AGSE_PRESAVEGAME:
		case AGSE_POSTRESTOREGAME:
*/
		default:
			break;
	}
	
	// Return 1 to stop event from processing further (when needed)
	return (0);
}

//------------------------------------------------------------------------------

int AGS_EngineDebugHook(const char *scriptName,
                        int lineNum, int reserved)            //*** optional ***
{
	// Can be used to debug scripts, see documentation
	return 0;
}

//------------------------------------------------------------------------------

void AGS_EngineInitGfx(const char *driverID, void *data)      //*** optional ***
{
	// This allows you to make changes to how the graphics driver starts up.
	// See documentation
}

//------------------------------------------------------------------------------

int AGS_PluginV2()
{
    return 1;
}

//..............................................................................


#if defined(BUILTIN_PLUGINS)
}
#endif
