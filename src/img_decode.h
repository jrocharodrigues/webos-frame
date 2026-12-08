#pragma once
/* Portable PNG/JPEG/BMP/GIF decoder via stb_image -> 1920x1080 ARGB8888 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#include "stb_image.h"
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <vector>

struct DecodedImage {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> rgba;
};

static bool decode_image_mem(const uint8_t *data, size_t len, DecodedImage &out) {
    int w = 0, h = 0, ch = 0;
    uint8_t *px = stbi_load_from_memory(data, (int)len, &w, &h, &ch, 4);
    if (!px || w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        if (px) stbi_image_free(px);
        return false;
    }
    out.w = w;
    out.h = h;
    out.rgba.assign(px, px + (size_t)w * h * 4);
    stbi_image_free(px);
    return true;
}

static void render_to_argb8888(const DecodedImage &src, uint32_t *dst, int W, int H,
                               double dim, int shift_x, int shift_y) {
    uint32_t black = 0xFF000000u;
    for (int i = 0; i < W * H; i++) dst[i] = black;
    if (src.w <= 0 || src.h <= 0) return;

    double sx = (double)W / src.w;
    double sy = (double)H / src.h;
    double sc = std::min(sx, sy);
    int dw = std::max(1, (int)(src.w * sc + 0.5));
    int dh = std::max(1, (int)(src.h * sc + 0.5));
    int ox = (W - dw) / 2 + shift_x;
    int oy = (H - dh) / 2 + shift_y;

    uint32_t dim_fp = (dim >= 0.999) ? 256u : (uint32_t)(std::max(0.05, std::min(1.0, dim)) * 256.0);

    for (int y = 0; y < dh; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= H) continue;
        int src_y = std::min(src.h - 1, (int)((double)y * src.h / dh));
        const uint8_t *srow = src.rgba.data() + (size_t)src_y * src.w * 4;
        uint32_t *drow = dst + dy * W;
        for (int x = 0; x < dw; x++) {
            int dx = ox + x;
            if (dx < 0 || dx >= W) continue;
            int src_x = std::min(src.w - 1, (int)((double)x * src.w / dw));
            const uint8_t *p = srow + src_x * 4;
            uint32_t a = p[3];
            uint32_t r = (p[0] * a * dim_fp) >> 16;
            uint32_t g = (p[1] * a * dim_fp) >> 16;
            uint32_t b = (p[2] * a * dim_fp) >> 16;
            drow[dx] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}
