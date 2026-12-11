// CPU decoders for BC1 (DXT1) and BC3 (DXT5) blocks. Apple GPUs have no S3TC
// support, so the OpenGL ES backend decodes the game's compressed textures to RGBA8.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cane::gfx
{
namespace detail
{
inline void DecodeColorBlock(const std::uint8_t* block, std::uint8_t out[16][4], bool allowAlpha)
{
    const std::uint16_t c0 = static_cast<std::uint16_t>(block[0] | (block[1] << 8));
    const std::uint16_t c1 = static_cast<std::uint16_t>(block[2] | (block[3] << 8));
    std::uint8_t palette[4][4];
    auto expand = [](std::uint16_t c, std::uint8_t* rgba)
    {
        const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        rgba[0] = static_cast<std::uint8_t>((r << 3) | (r >> 2));
        rgba[1] = static_cast<std::uint8_t>((g << 2) | (g >> 4));
        rgba[2] = static_cast<std::uint8_t>((b << 3) | (b >> 2));
        rgba[3] = 255;
    };
    expand(c0, palette[0]);
    expand(c1, palette[1]);
    if (c0 > c1 || !allowAlpha)
    {
        for (int i = 0; i < 3; ++i)
        {
            palette[2][i] = static_cast<std::uint8_t>((2 * palette[0][i] + palette[1][i]) / 3);
            palette[3][i] = static_cast<std::uint8_t>((palette[0][i] + 2 * palette[1][i]) / 3);
        }
        palette[2][3] = palette[3][3] = 255;
    }
    else
    {
        for (int i = 0; i < 3; ++i)
        {
            palette[2][i] = static_cast<std::uint8_t>((palette[0][i] + palette[1][i]) / 2);
            palette[3][i] = 0;
        }
        palette[2][3] = 255;
        palette[3][3] = 0; // transparent black
    }
    std::uint32_t bits = block[4] | (block[5] << 8) | (block[6] << 16) | (static_cast<std::uint32_t>(block[7]) << 24);
    for (int i = 0; i < 16; ++i, bits >>= 2)
        std::memcpy(out[i], palette[bits & 3], 4);
}

inline void DecodeAlphaBlock(const std::uint8_t* block, std::uint8_t out[16])
{
    const int a0 = block[0], a1 = block[1];
    int table[8] = { a0, a1, 0, 0, 0, 0, 0, 255 };
    if (a0 > a1)
        for (int i = 1; i <= 6; ++i) table[1 + i] = ((7 - i) * a0 + i * a1) / 7;
    else
    {
        for (int i = 1; i <= 4; ++i) table[1 + i] = ((5 - i) * a0 + i * a1) / 5;
        table[6] = 0;
        table[7] = 255;
    }
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; ++i)
        bits |= static_cast<std::uint64_t>(block[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i, bits >>= 3)
        out[i] = static_cast<std::uint8_t>(table[bits & 7]);
}
} // namespace detail

// Decodes one mip level. `blockBytes` is 8 for BC1, 16 for BC3. Output is
// width*height RGBA8 (tightly packed).
inline void DecodeBcLevel(const std::uint8_t* src, std::uint32_t width, std::uint32_t height,
    bool bc3, std::vector<std::uint8_t>& rgba)
{
    rgba.assign(static_cast<std::size_t>(width) * height * 4, 0);
    const std::uint32_t bw = (width + 3) / 4, bh = (height + 3) / 4;
    const std::size_t blockBytes = bc3 ? 16 : 8;
    for (std::uint32_t by = 0; by < bh; ++by)
    {
        for (std::uint32_t bx = 0; bx < bw; ++bx)
        {
            const std::uint8_t* block = src + (static_cast<std::size_t>(by) * bw + bx) * blockBytes;
            std::uint8_t color[16][4];
            std::uint8_t alpha[16];
            if (bc3)
            {
                detail::DecodeAlphaBlock(block, alpha);
                detail::DecodeColorBlock(block + 8, color, false);
            }
            else
                detail::DecodeColorBlock(block, color, true);
            for (int py = 0; py < 4; ++py)
            {
                const std::uint32_t y = by * 4 + py;
                if (y >= height) break;
                for (int px = 0; px < 4; ++px)
                {
                    const std::uint32_t x = bx * 4 + px;
                    if (x >= width) break;
                    std::uint8_t* dst = &rgba[(static_cast<std::size_t>(y) * width + x) * 4];
                    std::memcpy(dst, color[py * 4 + px], 4);
                    if (bc3)
                        dst[3] = alpha[py * 4 + px];
                }
            }
        }
    }
}
} // namespace cane::gfx
