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

    /* fills width*height premultiplied BGRA pixels (black, alpha varies), top-down rows */
    inline void renderVignetteAlpha(int width, int height, const VignetteParams& v, uint32_t* pixels) {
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

        std::vector<float> quadrant((size_t) qw * qh);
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

        /* 4x4 ordered dither to hide 8-bit banding in the smooth gradient */
        static const float bayer[4][4] = {
            {  0,  8,  2, 10 },
            { 12,  4, 14,  6 },
            {  3, 11,  1,  9 },
            { 15,  7, 13,  5 },
        };

        for (int py = 0; py < height; py++) {
            const float* qrow = &quadrant[(size_t) std::min(py, height - 1 - py) * qw];
            uint32_t* row = pixels + (size_t) py * width;
            for (int px = 0; px < width; px++) {
                float a = qrow[std::min(px, width - 1 - px)];
                uint32_t alpha = 0;
                if (a > 0.0f) {
                    a += bayer[py & 3][px & 3] / 16.0f - 0.47f;
                    alpha = (uint32_t) clamp(std::round(a), 0.0f, 255.0f);
                }
                row[px] = alpha << 24; /* premultiplied black */
            }
        }
    }
}
