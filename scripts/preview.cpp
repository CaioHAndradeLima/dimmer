// Renders the round-gradient overlay to a PGM image so you can preview
// settings without Windows. Uses the exact same code as the app.
//   c++ -std=c++17 -O2 -Isrc scripts/preview.cpp -o build/preview
//   build/preview out.pgm [width height edgeDarkness clear gradient falloff roundness stretch wholeScreenDim
//                  x y width height areaDim]   (area in pixels)
#include "VignetteMath.h"
#include <cstdio>
#include <cstdlib>
#include <chrono>

int main(int argc, char** argv) {
    const char* out = argc > 1 ? argv[1] : "preview.pgm";
    int w = argc > 2 ? atoi(argv[2]) : 3440;
    int h = argc > 3 ? atoi(argv[3]) : 1440;
    dimmer::VignetteParams v = {
        (uint8_t) (argc > 10 ? atof(argv[10]) * 255 : 0),
        (uint8_t) (argc > 4 ? atof(argv[4]) * 255 : 230),
        argc > 5 ? (float) atof(argv[5]) : 0.5f,
        argc > 6 ? (float) atof(argv[6]) : 1.0f,
        argc > 7 ? (float) atof(argv[7]) : 1.0f,
        argc > 8 ? (float) atof(argv[8]) : 1.0f,
        argc > 9 ? (float) atof(argv[9]) : 0.5f,
    };
    std::vector<dimmer::LayerParams> layers = { { v, true, 0, 0, 0, 0, 0.0f, 0.0f } };
    if (argc > 15) {
        dimmer::VignetteParams look = { (uint8_t) (atof(argv[15]) * 255), 0, 0.5f, 1.0f, 1.0f, 1.0f, 0.5f };
        layers.push_back({ look, false, atoi(argv[11]), atoi(argv[12]), atoi(argv[13]), atoi(argv[14]),
            0.2f, 0.02f * std::min(w, h) });
    }
    std::vector<uint32_t> px((size_t) w * h);
    auto t0 = std::chrono::steady_clock::now();
    dimmer::renderLayers(w, h, layers, px.data());
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    fprintf(stderr, "%dx%d rendered in %.1f ms\n", w, h, ms);
    FILE* f = fopen(out, "wb");
    fprintf(f, "P5\n%d %d\n255\n", w, h);
    for (uint32_t p : px) fputc(255 - (p >> 24), f); // overlay on a white screen
    fclose(f);
}
