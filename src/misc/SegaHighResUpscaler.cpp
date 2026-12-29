/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only 3x HD upscaler for Sega Mega Drive sprites in Sega High Res
 *  mode (32 px/tile -> 96 px/tile = 6x Classic linear resolution).
 */

#include <misc/SegaHighResUpscaler.h>

#include <Colors.h>
#include <Definitions.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace SegaHighResUpscaler {
namespace {

struct RGBA {
    Uint8 r = 0;
    Uint8 g = 0;
    Uint8 b = 0;
    Uint8 a = 0;
};

inline float colorDist(const RGBA& c1, const RGBA& c2) noexcept {
    const bool t1 = (c1.a < 16);
    const bool t2 = (c2.a < 16);
    if(t1 && t2) return 0.0f;
    if(t1 != t2) return 400.0f;
    const float dr = static_cast<float>(c1.r) - static_cast<float>(c2.r);
    const float dg = static_cast<float>(c1.g) - static_cast<float>(c2.g);
    const float db = static_cast<float>(c1.b) - static_cast<float>(c2.b);
    const float y  =  0.2627f * dr + 0.6780f * dg + 0.0593f * db;
    const float cb = -0.1396f * dr - 0.3604f * dg + 0.5000f * db;
    const float cr =  0.5000f * dr - 0.4598f * dg - 0.0402f * db;
    return std::sqrt(y * y + 0.5f * cb * cb + 0.5f * cr * cr);
}

inline bool eqCol(const RGBA& c1, const RGBA& c2) noexcept {
    return colorDist(c1, c2) < 30.0f;
}

inline RGBA blendPremul(const RGBA& dst, const RGBA& src, float alpha) noexcept {
    const float a1 = static_cast<float>(dst.a) * (1.0f / 255.0f);
    const float a2 = static_cast<float>(src.a) * (1.0f / 255.0f);
    const float inv = 1.0f - alpha;
    const float w1 = inv * a1;
    const float w2 = alpha * a2;
    const float ao = w1 + w2;
    if(ao <= 1e-5f) {
        return RGBA{0, 0, 0, 0};
    }
    const float invAo = 1.0f / ao;
    const auto clamp8 = [](float v) -> Uint8 {
        return static_cast<Uint8>(std::clamp(std::lround(v), 0l, 255l));
    };
    return RGBA{
        clamp8((static_cast<float>(dst.r) * w1 + static_cast<float>(src.r) * w2) * invAo),
        clamp8((static_cast<float>(dst.g) * w1 + static_cast<float>(src.g) * w2) * invAo),
        clamp8((static_cast<float>(dst.b) * w1 + static_cast<float>(src.b) * w2) * invAo),
        clamp8(ao * 255.0f)
    };
}

inline void processCorner3x(RGBA (&block)[3][3],
                            const RGBA& B, const RGBA& C, const RGBA& D,
                            const RGBA& E, const RGBA& F, const RGBA& G,
                            const RGBA& H, const RGBA& I, const RGBA& I4,
                            const RGBA& I5,
                            const std::array<std::pair<int, int>, 6>& pts) noexcept {
    if(eqCol(E, F) || eqCol(E, H)) return;

    const float wE = colorDist(E, C) + colorDist(E, G)
                   + colorDist(I, H) + colorDist(I, F)
                   + 4.0f * colorDist(H, F);
    const float wF = colorDist(F, B) + colorDist(F, I5)
                   + colorDist(H, D) + colorDist(H, I4)
                   + 4.0f * colorDist(E, I);
    if(!(wE < wF)) return;

    const RGBA& blendPx = (colorDist(E, F) <= colorDist(E, H)) ? F : H;
    const float fg = colorDist(F, G);
    const float hc = colorDist(H, C);
    const bool haveShallow = (2.2f * fg <= hc) && !eqCol(E, G) && !eqCol(D, G);
    const bool haveSteep   = (2.2f * hc <= fg) && !eqCol(E, C) && !eqCol(B, C);

    auto apply = [&](std::size_t idx, float alpha) {
        const auto [ry, rx] = pts[idx];
        block[ry][rx] = blendPremul(block[ry][rx], blendPx, alpha);
    };

    if(haveShallow && haveSteep) {
        apply(0, 1.0f);
        apply(1, 0.875f);
        apply(2, 0.875f);
        apply(3, 0.25f);
        apply(4, 0.25f);
        apply(5, 0.25f);
    } else if(haveShallow) {
        apply(0, 1.0f);
        apply(2, 0.875f);
        apply(1, 0.25f);
        apply(4, 0.25f);
    } else if(haveSteep) {
        apply(0, 1.0f);
        apply(1, 0.875f);
        apply(2, 0.25f);
        apply(3, 0.25f);
    } else if(colorDist(F, H) < 30.0f) {
        apply(0, 0.875f);
        apply(1, 0.125f);
        apply(2, 0.125f);
    } else {
        apply(0, 0.5f);
    }
}

void enhanceCellMetallicHD(std::vector<RGBA>& cell, int w, int h, Uint32 seed) {
    if(w <= 0 || h <= 0) return;
    std::vector<float> lum(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0.0f);
    for(int y = 0; y < h; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        for(int x = 0; x < w; ++x) {
            const RGBA& c = cell[row + static_cast<std::size_t>(x)];
            lum[row + static_cast<std::size_t>(x)] =
                0.299f * static_cast<float>(c.r)
              + 0.587f * static_cast<float>(c.g)
              + 0.114f * static_cast<float>(c.b);
        }
    }

    auto sampleLum = [&](int x, int y, float fallback) -> float {
        const int cx = std::clamp(x, 0, w - 1);
        const int cy = std::clamp(y, 0, h - 1);
        const std::size_t idx = static_cast<std::size_t>(cy) * static_cast<std::size_t>(w)
                              + static_cast<std::size_t>(cx);
        return (cell[idx].a > 128) ? lum[idx] : fallback;
    };

    for(int y = 0; y < h; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        for(int x = 0; x < w; ++x) {
            RGBA& px = cell[row + static_cast<std::size_t>(x)];
            if(px.a <= 16) continue;

            const float cLum = lum[row + static_cast<std::size_t>(x)];
            const float lL = sampleLum(x - 1, y,     cLum);
            const float lR = sampleLum(x + 1, y,     cLum);
            const float lU = sampleLum(x,     y - 1, cLum);
            const float lD = sampleLum(x,     y + 1, cLum);
            const float lUL = sampleLum(x - 1, y - 1, cLum);
            const float lUR = sampleLum(x + 1, y - 1, cLum);
            const float lDL = sampleLum(x - 1, y + 1, cLum);
            const float lDR = sampleLum(x + 1, y + 1, cLum);

            // Subtle sunlit NW bevel matching High Res Arrakis lighting
            const float gx = lR - lL;
            const float gy = lD - lU;
            const float bevel = std::clamp((-gx - gy) * 0.08f, -14.0f, 14.0f);

            // Crisp metallic edge contrast (unsharp luminance detail)
            const float blur = (lUL + lU + lUR + lL + cLum + lR + lDL + lD + lDR) * (1.0f / 9.0f);
            const float detail = std::clamp((cLum - blur) * 0.30f, -18.0f, 18.0f);

            // Fine deterministic 1px metallic/stone micro-grain modulated on midtones
            Uint32 hsh = static_cast<Uint32>(x) * 374761393u
                       + static_cast<Uint32>(y) * 668265263u
                       + seed * 1442695041u;
            hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
            const float grain = (static_cast<float>((hsh >> 16) & 0xFFu) * (1.0f / 255.0f) - 0.5f) * 7.5f;
            const float midMask = std::clamp(1.0f - std::fabs(cLum - 128.0f) * (1.0f / 115.0f), 0.15f, 1.0f);

            const float delta = bevel + detail + grain * midMask;
            px.r = static_cast<Uint8>(std::clamp(std::lround(static_cast<float>(px.r) + delta), 0l, 255l));
            px.g = static_cast<Uint8>(std::clamp(std::lround(static_cast<float>(px.g) + delta), 0l, 255l));
            px.b = static_cast<Uint8>(std::clamp(std::lround(static_cast<float>(px.b) + delta), 0l, 255l));
        }
    }
}

} // namespace

sdl2::surface_ptr upscaleSheet3x(SDL_Surface* srcRGBA,
                                 int cols,
                                 int rows,
                                 bool applySurfaceDetail,
                                 Uint32 grainSeed) {
    if(!srcRGBA || srcRGBA->w <= 0 || srcRGBA->h <= 0 || srcRGBA->format->BytesPerPixel != 4) {
        return nullptr;
    }

    cols = std::max(1, cols);
    rows = std::max(1, rows);
    if((srcRGBA->w % cols) != 0 || (srcRGBA->h % rows) != 0) {
        cols = 1;
        rows = 1;
    }

    const int srcCellW = srcRGBA->w / cols;
    const int srcCellH = srcRGBA->h / rows;
    const int dstCellW = srcCellW * kScaleFactor;
    const int dstCellH = srcCellH * kScaleFactor;
    const int dstW = srcRGBA->w * kScaleFactor;
    const int dstH = srcRGBA->h * kScaleFactor;

    sdl2::surface_ptr dst{
        SDL_CreateRGBSurface(0, dstW, dstH, SCREEN_BPP, RMASK, GMASK, BMASK, AMASK)
    };
    if(!dst) return nullptr;
    SDL_SetSurfaceBlendMode(dst.get(), SDL_BLENDMODE_BLEND);

    sdl2::surface_lock srcLock{ srcRGBA };
    sdl2::surface_lock dstLock{ dst.get() };

    const SDL_PixelFormat* sfmt = srcRGBA->format;
    const SDL_PixelFormat* dfmt = dst->format;
    const Uint8 sRs = sfmt->Rshift, sGs = sfmt->Gshift, sBs = sfmt->Bshift, sAs = sfmt->Ashift;
    const Uint8 dRs = dfmt->Rshift, dGs = dfmt->Gshift, dBs = dfmt->Bshift, dAs = dfmt->Ashift;

    std::vector<RGBA> srcCell(static_cast<std::size_t>(srcCellW) * static_cast<std::size_t>(srcCellH));
    std::vector<RGBA> dstCell(static_cast<std::size_t>(dstCellW) * static_cast<std::size_t>(dstCellH));

    // Corner target coordinate tables inside the 3x3 output block (row, col):
    // [corner, right, down, far-right, far-down, center]
    static constexpr std::array<std::pair<int, int>, 6> kPtsBR{{{2,2}, {2,1}, {1,2}, {2,0}, {0,2}, {1,1}}};
    static constexpr std::array<std::pair<int, int>, 6> kPtsBL{{{2,0}, {1,0}, {2,1}, {0,0}, {2,2}, {1,1}}};
    static constexpr std::array<std::pair<int, int>, 6> kPtsTL{{{0,0}, {0,1}, {1,0}, {0,2}, {2,0}, {1,1}}};
    static constexpr std::array<std::pair<int, int>, 6> kPtsTR{{{0,2}, {1,2}, {0,1}, {2,2}, {0,0}, {1,1}}};

    for(int cr = 0; cr < rows; ++cr) {
        const int syOff = cr * srcCellH;
        const int dyOff = cr * dstCellH;
        for(int cc = 0; cc < cols; ++cc) {
            const int sxOff = cc * srcCellW;
            const int dxOff = cc * dstCellW;

            for(int y = 0; y < srcCellH; ++y) {
                const Uint32* sRow = reinterpret_cast<const Uint32*>(
                    static_cast<const Uint8*>(srcRGBA->pixels) + (syOff + y) * srcRGBA->pitch);
                const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(srcCellW);
                for(int x = 0; x < srcCellW; ++x) {
                    const Uint32 p = sRow[sxOff + x];
                    srcCell[row + static_cast<std::size_t>(x)] = RGBA{
                        static_cast<Uint8>((p >> sRs) & 0xFFu),
                        static_cast<Uint8>((p >> sGs) & 0xFFu),
                        static_cast<Uint8>((p >> sBs) & 0xFFu),
                        static_cast<Uint8>((p >> sAs) & 0xFFu)
                    };
                }
            }

            auto px = [&](int x, int y) -> const RGBA& {
                const int cx = std::clamp(x, 0, srcCellW - 1);
                const int cy = std::clamp(y, 0, srcCellH - 1);
                return srcCell[static_cast<std::size_t>(cy) * static_cast<std::size_t>(srcCellW)
                             + static_cast<std::size_t>(cx)];
            };

            for(int y = 0; y < srcCellH; ++y) {
                for(int x = 0; x < srcCellW; ++x) {
                    const RGBA& e  = px(x,     y    );
                    const RGBA& a  = px(x - 1, y - 1);
                    const RGBA& b  = px(x,     y - 1);
                    const RGBA& c  = px(x + 1, y - 1);
                    const RGBA& d  = px(x - 1, y    );
                    const RGBA& f  = px(x + 1, y    );
                    const RGBA& g  = px(x - 1, y + 1);
                    const RGBA& h  = px(x,     y + 1);
                    const RGBA& i  = px(x + 1, y + 1);
                    const RGBA& a0 = px(x - 2, y - 1);
                    const RGBA& g0 = px(x - 2, y + 1);
                    const RGBA& a1 = px(x - 1, y - 2);
                    const RGBA& c1 = px(x + 1, y - 2);
                    const RGBA& c4 = px(x + 2, y - 1);
                    const RGBA& i4 = px(x + 2, y + 1);
                    const RGBA& g5 = px(x - 1, y + 2);
                    const RGBA& i5 = px(x + 1, y + 2);

                    RGBA block[3][3] = {
                        {e, e, e},
                        {e, e, e},
                        {e, e, e}
                    };

                    processCorner3x(block, b, c, d, e, f, g, h, i, i4, i5, kPtsBR);
                    processCorner3x(block, f, i, b, e, h, c, d, g, g5, g0, kPtsBL);
                    processCorner3x(block, h, g, f, e, d, i, b, a, a0, a1, kPtsTL);
                    processCorner3x(block, d, a, h, e, b, g, f, c, c1, c4, kPtsTR);

                    for(int by = 0; by < 3; ++by) {
                        const std::size_t outRow = static_cast<std::size_t>(y * 3 + by)
                                                 * static_cast<std::size_t>(dstCellW);
                        for(int bx = 0; bx < 3; ++bx) {
                            dstCell[outRow + static_cast<std::size_t>(x * 3 + bx)] = block[by][bx];
                        }
                    }
                }
            }

            if(applySurfaceDetail) {
                enhanceCellMetallicHD(dstCell, dstCellW, dstCellH,
                                      grainSeed + static_cast<Uint32>(cr * 31 + cc * 7));
            }

            for(int y = 0; y < dstCellH; ++y) {
                Uint32* dRow = reinterpret_cast<Uint32*>(
                    static_cast<Uint8*>(dst->pixels) + (dyOff + y) * dst->pitch);
                const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(dstCellW);
                for(int x = 0; x < dstCellW; ++x) {
                    const RGBA& c = dstCell[row + static_cast<std::size_t>(x)];
                    dRow[dxOff + x] = (static_cast<Uint32>(c.r) << dRs)
                                    | (static_cast<Uint32>(c.g) << dGs)
                                    | (static_cast<Uint32>(c.b) << dBs)
                                    | (static_cast<Uint32>(c.a) << dAs);
                }
            }
        }
    }

    return dst;
}

} // namespace SegaHighResUpscaler
