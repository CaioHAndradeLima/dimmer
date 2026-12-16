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

        /* highlight: an area (e.g. a game's minimap) where the dimming is lifted.
        x/y/w/h are fractions of the screen; x is from the left, y from the BOTTOM. */
        float hlLight = 0.0f;     /* 0 = off, 1 = no dimming at all inside the area */
        float hlX = 0.0f, hlY = 0.0f, hlW = 0.0f, hlH = 0.0f;
        float hlSoft = 0.0f;      /* fade outside the area, fraction of the short screen side */
        float hlRoundness = 0.0f; /* 0 = square corners, 1 = circle/capsule */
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

        /* highlight area: rounded box, fully lit inside, smooth fade outside */
        const float hlLight = clamp(v.hlLight, 0.0f, 1.0f);
        const float hlHalfW = clamp(v.hlW, 0.0f, 1.0f) * width / 2.0f;
        const float hlHalfH = clamp(v.hlH, 0.0f, 1.0f) * height / 2.0f;
        const float hlCx = v.hlX * width + hlHalfW;
        const float hlCy = height - v.hlY * height - hlHalfH;
        const float hlCorner = clamp(v.hlRoundness, 0.0f, 1.0f) * std::min(hlHalfW, hlHalfH);
        const float hlFade = std::max(1.0f, clamp(v.hlSoft, 0.0f, 1.0f) * std::min(width, height));
        const bool hlOn = hlLight > 0.0f && hlHalfW > 0.0f && hlHalfH > 0.0f;

        /* how much of the dimming to keep at this pixel, 1 = all of it */
        auto keep = [&](int px, int py) {
            const float qx = std::fabs(px + 0.5f - hlCx) - hlHalfW + hlCorner;
            const float qy = std::fabs(py + 0.5f - hlCy) - hlHalfH + hlCorner;
            const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
            const float distance = std::sqrt(ox * ox + oy * oy) +
                std::min(std::max(qx, qy), 0.0f) - hlCorner;
            const float t = clamp(1.0f - distance / hlFade, 0.0f, 1.0f);
            return 1.0f - hlLight * t * t * (3.0f - 2.0f * t);
        };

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
            const bool hlRow = hlOn && std::fabs(py + 0.5f - hlCy) < hlHalfH + hlFade;
            for (int px = 0; px < width; px++) {
                float a = qrow[std::min(px, width - 1 - px)];
                if (hlRow && std::fabs(px + 0.5f - hlCx) < hlHalfW + hlFade) {
                    a *= keep(px, py);
                }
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
