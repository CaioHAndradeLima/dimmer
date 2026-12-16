#pragma once

/* pure pixel math for the round gradient overlay -- no win32 here, so it can be
tested/previewed on any platform (see scripts/preview.cpp). */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace dimmer {
    struct VignetteParams {
        uint8_t baseAlpha; /* whole-screen dim, applied everywhere, 0..255 */
        uint8_t maxAlpha;  /* extra gradient darkness at the edges, 0..255 */
        float clear;       /* clear center size, 1.0 = reaches the short screen edge */
        float gradient;    /* width of the fade, same units */
        float falloff;     /* curve exponent: <1 darkens fast, >1 darkens slowly */
        float roundness;   /* 1 = circle/ellipse, 0 = square/rectangle */
        float stretch;     /* 0 = true circle, 1 = stretched to the screen aspect ratio */
    };

    /* one layer: a look, and the part of the screen (in pixels) it applies to */
    struct LayerParams {
        VignetteParams look;
        bool wholeScreen;
        int x, y, width, height;
        float corners; /* 0 = square corners, 1 = circle/capsule */
        float fade;    /* soft edge outside the area, in pixels */
    };

    /* darkness (0..255) of one width*height look. it is symmetric, so only the
    top-left quadrant is computed: (width + 1) / 2 by (height + 1) / 2 values. */
    inline void renderQuadrant(int width, int height, const VignetteParams& v, std::vector<float>& quadrant) {
        auto clamp = [](float x, float lo, float hi) { return std::min(hi, std::max(lo, x)); };

        const float maxAlpha = v.maxAlpha;
        const float baseAlpha = v.baseAlpha;

        /* stack the whole-screen dim and the gradient like two black layers:
        light left = (1 - base) * (1 - gradient) */
        auto combine = [baseAlpha](float g) {
            return 255.0f - (255.0f - baseAlpha) * (255.0f - g) / 255.0f;
        };
        const float clear = clamp(v.clear, 0.0f, 5.0f);
        const float gradient = clamp(v.gradient, 0.01f, 5.0f);
        const float falloff = clamp(v.falloff, 0.1f, 8.0f);
        const float roundness = clamp(v.roundness, 0.0f, 1.0f);
        const float stretch = clamp(v.stretch, 0.0f, 1.0f);

        /* the unit shape is measured against the SHORT side of the screen, so on an
        ultrawide a "100%" circle touches top and bottom. stretch widens it toward
        the screen's aspect ratio. always centered. */
        const float halfW = width / 2.0f;
        const float halfH = height / 2.0f;
        const float base = std::min(halfW, halfH);
        const float rx = base + (halfW - base) * stretch;
        const float ry = base + (halfH - base) * stretch;

        /* superellipse |x|^p + |y|^p = r^p. p = 2 is a circle/ellipse; as p grows
        the shape becomes a square/rectangle with slightly rounded corners. */
        const float p = 2.0f * std::pow(20.0f, 1.0f - roundness);
        const bool isCircle = (p <= 2.0001f);

        /* the image is symmetric, so compute one quadrant and mirror it */
        const int qw = (width + 1) / 2;
        const int qh = (height + 1) / 2;

        std::vector<float> colTerm(qw), rowTerm(qh);
        for (int i = 0; i < qw; i++) {
            float n = std::fabs((i + 0.5f) - halfW) / rx;
            colTerm[i] = isCircle ? n * n : std::pow(n, p);
        }
        for (int j = 0; j < qh; j++) {
            float n = std::fabs((j + 0.5f) - halfH) / ry;
            rowTerm[j] = isCircle ? n * n : std::pow(n, p);
        }

        /* darkness curve: t in [0, 1] across the gradient band -> alpha */
        constexpr int LUT_SIZE = 4096;
        std::vector<float> lut(LUT_SIZE);
        for (int i = 0; i < LUT_SIZE; i++) {
            float t = (float) i / (LUT_SIZE - 1);
            lut[i] = combine(maxAlpha * std::pow(t, falloff));
        }

        quadrant.resize((size_t) qw * qh);
        const float invGradient = 1.0f / gradient;
        const float invP = 1.0f / p;
        const float sClear = isCircle ? clear * clear : std::pow(clear, p);
        const float sFull = isCircle
            ? (clear + gradient) * (clear + gradient)
            : std::pow(clear + gradient, p);

        for (int j = 0; j < qh; j++) {
            float* out = &quadrant[(size_t) j * qw];
            for (int i = 0; i < qw; i++) {
                float sum = colTerm[i] + rowTerm[j];
                if (sum <= sClear) {
                    out[i] = baseAlpha;
                }
                else if (sum >= sFull) {
                    out[i] = combine(maxAlpha);
                }
                else {
                    float d = isCircle ? std::sqrt(sum) : std::pow(sum, invP);
                    float t = clamp((d - clear) * invGradient, 0.0f, 1.0f);
                    out[i] = lut[(int) (t * (LUT_SIZE - 1))];
                }
            }
        }
    }

    /* fills width*height premultiplied BGRA pixels (black, alpha varies), top-down rows.
    layers go from bottom to top. inside its area a layer replaces what is below it. */
    inline void renderLayers(int width, int height, const std::vector<LayerParams>& layers, uint32_t* pixels) {
        std::vector<float> dark((size_t) width * height, 0.0f);
        std::vector<float> quadrant;

        for (const LayerParams& l : layers) {
            const int lw = l.wholeScreen ? width : l.width;
            const int lh = l.wholeScreen ? height : l.height;
            if (lw <= 0 || lh <= 0) {
                continue;
            }

            renderQuadrant(lw, lh, l.look, quadrant);
            const int qw = (lw + 1) / 2;

            if (l.wholeScreen) {
                for (int y = 0; y < height; y++) {
                    const float* q = &quadrant[(size_t) std::min(y, lh - 1 - y) * qw];
                    float* row = &dark[(size_t) y * width];
                    for (int x = 0; x < width; x++) {
                        row[x] = q[std::min(x, lw - 1 - x)];
                    }
                }
                continue;
            }

            /* distance to a rounded box: <= 0 inside, then fades over l.fade pixels */
            const float halfW = lw / 2.0f, halfH = lh / 2.0f;
            const float cx = l.x + halfW, cy = l.y + halfH;
            const float corner = std::min(1.0f, std::max(0.0f, l.corners)) * std::min(halfW, halfH);
            const float fade = std::max(1.0f, l.fade);
            const int pad = (int) std::ceil(fade);
            const int x0 = std::max(0, l.x - pad), x1 = std::min(width, l.x + lw + pad);
            const int y0 = std::max(0, l.y - pad), y1 = std::min(height, l.y + lh + pad);

            for (int y = y0; y < y1; y++) {
                /* in the soft edge, continue the look of the nearest pixel of the area */
                const int ly = std::min(lh - 1, std::max(0, y - l.y));
                const float* q = &quadrant[(size_t) std::min(ly, lh - 1 - ly) * qw];
                float* row = &dark[(size_t) y * width];
                const float qy = std::fabs(y + 0.5f - cy) - halfH + corner;
                const float oy = std::max(qy, 0.0f);
                for (int x = x0; x < x1; x++) {
                    const float qx = std::fabs(x + 0.5f - cx) - halfW + corner;
                    const float ox = std::max(qx, 0.0f);
                    const float distance = std::sqrt(ox * ox + oy * oy) +
                        std::min(std::max(qx, qy), 0.0f) - corner;
                    const float t = std::min(1.0f, std::max(0.0f, 1.0f - distance / fade));
                    const float mix = t * t * (3.0f - 2.0f * t);
                    const int lx = std::min(lw - 1, std::max(0, x - l.x));
                    row[x] += (q[std::min(lx, lw - 1 - lx)] - row[x]) * mix;
                }
            }
        }

        /* 4x4 ordered dither to hide 8-bit banding in the smooth gradients */
        static const float bayer[4][4] = {
            {  0,  8,  2, 10 },
            { 12,  4, 14,  6 },
            {  3, 11,  1,  9 },
            { 15,  7, 13,  5 },
        };
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                const size_t i = (size_t) y * width + x;
                uint32_t alpha = 0;
                if (dark[i] > 0.0f) {
                    const float a = dark[i] + bayer[y & 3][x & 3] / 16.0f - 0.47f;
                    alpha = (uint32_t) std::min(255.0f, std::max(0.0f, std::round(a)));
                }
                pixels[i] = alpha << 24; /* premultiplied black */
            }
        }
    }
}
