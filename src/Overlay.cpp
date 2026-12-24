//////////////////////////////////////////////////////////////////////////////
//
// Copyright (c) 2007-2017 Casey Langen
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//    * Redistributions of source code must retain the above copyright notice,
//      this list of conditions and the following disclaimer.
//
//    * Redistributions in binary form must reproduce the above copyright
//      notice, this list of conditions and the following disclaimer in the
//      documentation and/or other materials provided with the distribution.
//
//    * Neither the name of the author nor the names of other contributors may
//      be used to endorse or promote products derived from this software
//      without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
//////////////////////////////////////////////////////////////////////////////

#include "Overlay.h"
#include <cstring>
#include <cstdlib>
#include "Util.h"
#include "Monitor.h"
#include "VignetteMath.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

using namespace dimmer;

#define TIMER_ID 0xdeadbeef

constexpr int timerTickMs = 10;
constexpr wchar_t className[] = L"DimmerOverlayClass";
constexpr wchar_t windowTitle[] = L"DimmerOverlayWindow";

static ATOM overlayClass = 0;
static std::map<HWND, Overlay*> hwndToOverlay;
static bool dimmingPaused = false;
static WORD gammaRamp[3][256];

static void registerClass(HINSTANCE instance, WNDPROC wndProc) {
    if (!overlayClass) {
        WNDCLASS wc = {};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = instance;
        wc.lpszClassName = className;
        overlayClass = RegisterClass(&wc);
    }
}

static bool enabled(Monitor& monitor) {
    return isDimmerEnabled() && isMonitorEnabled(monitor);
}

void dimmer::setDimmingPaused(bool paused) {
    dimmingPaused = paused;
}

void dimmer::invalidateAllOverlays() {
    std::vector<Overlay*> all; /* update() can remove entries from the map */
    for (auto& it : hwndToOverlay) {
        all.push_back(it.second);
    }
    for (auto overlay : all) {
        Monitor monitor = overlay->monitor;
        overlay->update(monitor, true);
    }
}

static bool dimsAnything(const Layout& layout) {
    for (auto& l : layout.layers) {
        if (l.visible && (l.dim > 0.0f || l.edgeDarkness > 0.0f)) {
            return true;
        }
    }
    return false;
}

Overlay::Overlay(HINSTANCE instance, Monitor monitor)
: instance(instance)
, monitor(monitor)
, timerId(0)
, hwnd(nullptr)
, repairStreak(0)
, gammaStreak(0)
, raisedAbove(false)
, lastRender({}) {
    registerClass(instance, &Overlay::windowProc);
    this->update(monitor);
}

Overlay::~Overlay() {
    this->disableColorTemperature();
    this->disableBrigthnessOverlay();
}

static void colorTemperatureToRgb(int kelvin, float& red, float& green, float& blue) {
    kelvin /= 100;

    if (kelvin <= 66) {
        red = 255;
    }
    else {
        red = kelvin - 60.0f;
        red = (float)(329.698727446 * (pow(red, -0.1332047592)));
        red = std::max(0.0f, std::min(255.0f, red));
    }

    if (kelvin <= 66) {
        green = (float) kelvin;
        green = 99.4708025861f * log(green) - 161.1195681661f;
        green = std::max(0.0f, std::min(255.0f, green));
    }
    else {
        green = kelvin - 60.0f;
        green = (float)(288.1221695283 * (pow(green, -0.0755148492)));
        green = std::max(0.0f, std::min(255.0f, green));
    }

    if (kelvin >= 66) {
        blue = 255.0f;
    }
    else {
        blue = kelvin - 10.0f;
        blue = 138.5177312231f * log(blue) - 305.0447927307f;
        blue = std::max(0.0f, std::min(255.0f, blue));
    }

    red /= 255.0f;
    green /= 255.0f;
    blue /= 255.0f;
}

/* the ramp we want for this monitor: identity when no temperature is set */
static void wantedRamp(int temperature, WORD ramp[3][256]) {
    float red = 1.0f, green = 1.0f, blue = 1.0f;
    if (temperature != -1) {
        temperature = std::min(6000, std::max(4500, temperature));
        colorTemperatureToRgb(temperature, red, green, blue);
    }
    for (int i = 0; i < 256; i++) {
        float brightness = i * (256.0f);
        ramp[0][i] = (WORD) std::max(0.0f, std::min(65535.0f, brightness * red));
        ramp[1][i] = (WORD) std::max(0.0f, std::min(65535.0f, brightness * green));
        ramp[2][i] = (WORD) std::max(0.0f, std::min(65535.0f, brightness * blue));
    }
}

void Overlay::disableColorTemperature() {
    HDC dc = CreateDC(nullptr, monitor.info.szDevice, nullptr, nullptr);
    if (dc) {
        wantedRamp(-1, gammaRamp);
        SetDeviceGammaRamp(dc, gammaRamp);
        DeleteDC(dc);
    }
}

void Overlay::updateColorTemperature() {
    int temperature = getMonitorTemperature(monitor);

    if (!enabled(monitor) || temperature == -1) {
        disableColorTemperature();
    }
    else {
        HDC dc = CreateDC(nullptr, monitor.info.szDevice, nullptr, nullptr);
        if (dc) {
            wantedRamp(temperature, gammaRamp);
            SetDeviceGammaRamp(dc, gammaRamp);
            DeleteDC(dc);
        }
    }
}

void Overlay::disableBrigthnessOverlay() {
    this->killTimer();
    if (this->hwnd) {
        DestroyWindow(this->hwnd);
        hwndToOverlay.erase(hwndToOverlay.find(this->hwnd));
        this->hwnd = nullptr;
    }
}

void Overlay::updateBrightnessOverlay() {
    Layout layout = getMonitorLayout(this->monitor);

    if (!enabled(monitor) || dimmingPaused || !dimsAnything(layout)) {
        disableBrigthnessOverlay();
        return;
    }

    if (!this->hwnd) {
        this->hwnd =
            CreateWindowEx(
                WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                className,
                windowTitle,
                0,
                0, 0, 0, 0, /* dimens */
                nullptr,
                nullptr,
                instance,
                this);

        hwndToOverlay[this->hwnd] = this;
        this->lastRender = {};

        SetWindowLong(this->hwnd, GWL_STYLE, 0); /* removes title, borders. */
    }

    this->drawIfChanged(layout);

    SetWindowPos(this->hwnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);

    this->startTimer();
}

void Overlay::drawIfChanged(const Layout& layout) {
    int x = monitor.info.rcMonitor.left;
    int y = monitor.info.rcMonitor.top;
    int width = monitor.info.rcMonitor.right - x;
    int height = monitor.info.rcMonitor.bottom - y;
    this->render(x, y, width, height, layout);
}

void Overlay::render(int x, int y, int width, int height, const Layout& layout) {
    if (width <= 0 || height <= 0) {
        return;
    }

    RenderKey key = { x, y, width, height, layout };
    if (key == this->lastRender) {
        return; /* nothing changed, keep the current bitmap */
    }

    auto toAlpha = [](float v, float maxValue) {
        return (uint8_t) std::lround(std::min(maxValue, std::max(0.0f, v)) * 255.0f);
    };

    std::vector<LayerParams> params;
    for (size_t i = 0; i < layout.layers.size(); i++) {
        const Layer& l = layout.layers[i];
        if (!l.visible) {
            continue;
        }
        LayerParams p = {};
        /* the even dim is capped (as in the original app) so the screen never goes
        fully black; the gradient edges may, since the center stays visible. */
        p.look.baseAlpha = toAlpha(l.dim, 240.0f / 255.0f);
        p.look.maxAlpha = toAlpha(l.edgeDarkness, 1.0f);
        p.look.clear = l.clearRadius;
        p.look.gradient = l.gradientWidth;
        p.look.falloff = l.falloff;
        p.look.roundness = l.roundness;
        p.look.stretch = l.stretch;
        p.wholeScreen = (i == 0);
        p.x = (int) std::lround(l.x * width);
        p.y = (int) std::lround(l.y * height);
        p.width = std::max(1, (int) std::lround(l.width * width));
        p.height = std::max(1, (int) std::lround(l.height * height));
        p.corners = l.corners;
        p.fade = l.softness * std::min(width, height);
        params.push_back(p);
    }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);

    if (bitmap && bits) {
        HGDIOBJ oldBitmap = SelectObject(memDc, bitmap);

        renderLayers(width, height, params, static_cast<uint32_t*>(bits));

        POINT dst = { x, y };
        SIZE size = { width, height };
        POINT src = { 0, 0 };
        BLENDFUNCTION blend = {};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;

        if (UpdateLayeredWindow(this->hwnd, screenDc, &dst, &size, memDc, &src, 0, &blend, ULW_ALPHA)) {
            this->lastRender = key;
        }

        SelectObject(memDc, oldBitmap);
        DeleteObject(bitmap);
    }

    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void Overlay::update(Monitor& monitor, bool redraw) {
    this->monitor = monitor;
    if (redraw) {
        this->lastRender = {};
    }
    this->updateColorTemperature();
    this->updateBrightnessOverlay();
}

void Overlay::repair() {
    /* the color temperature: windows resets it after sleep, display changes,
    night light, hdr... compare before setting, some drivers flicker on set. */
    int temperature = getMonitorTemperature(monitor);
    if (enabled(monitor) && temperature != -1) {
        HDC dc = CreateDC(nullptr, monitor.info.szDevice, nullptr, nullptr);
        if (dc) {
            static WORD now[3][256], want[3][256];
            wantedRamp(temperature, want);
            /* drivers round the ramp a little, so only a real difference counts */
            bool differs = false;
            if (GetDeviceGammaRamp(dc, now)) {
                for (int c = 0; c < 3 && !differs; c++) {
                    for (int i = 0; i < 256 && !differs; i++) {
                        differs = std::abs((int) now[c][i] - (int) want[c][i]) > 1024;
                    }
                }
            }
            if (!differs) {
                this->gammaStreak = 0;
            }
            else if (++this->gammaStreak <= 3 || this->gammaStreak % 150 == 0) {
                /* if windows keeps undoing it (hdr, night light), try only every 5 minutes */
                writeLog(L"color temperature was reset by windows on " + monitor.getName() + L", set it again" +
                    (this->gammaStreak > 3 ? L" (it keeps happening)" : L""));
                SetDeviceGammaRamp(dc, want);
            }
            DeleteDC(dc);
        }
    }

    Layout layout = getMonitorLayout(this->monitor);
    if (!enabled(monitor) || dimmingPaused || !dimsAnything(layout)) {
        return; /* nothing should be dimmed */
    }

    std::wstring why;
    if (!this->hwnd) {
        why = L"the dimming window was missing";
    }
    else if (!IsWindow(this->hwnd)) {
        auto it = hwndToOverlay.find(this->hwnd);
        if (it != hwndToOverlay.end()) hwndToOverlay.erase(it);
        this->hwnd = nullptr;
        this->timerId = 0;
        why = L"the dimming window was destroyed";
    }
    else {
        LONG ex = GetWindowLong(this->hwnd, GWL_EXSTYLE);
        RECT r = {};
        GetWindowRect(this->hwnd, &r);
        const RECT& m = monitor.info.rcMonitor;
        if (!IsWindowVisible(this->hwnd)) {
            why = L"the dimming window was hidden";
        }
        else if (!(ex & WS_EX_TOPMOST)) {
            why = L"the dimming window was no longer on top";
        }
        else if (!(ex & WS_EX_LAYERED) || !(ex & WS_EX_TRANSPARENT)) {
            why = L"the dimming window lost its style";
            SetWindowLong(this->hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE);
        }
        else if (r.left != m.left || r.top != m.top || r.right != m.right || r.bottom != m.bottom) {
            why = L"the dimming window had the wrong size or position";
        }
    }

    if (why.empty()) {
        this->repairStreak = 0;
        /* redraws if the last draw failed (lastRender is only set on success).
        no reordering here: with "dim popups" off, popups stay above the dimming. */
        this->drawIfChanged(layout);
        this->raiseAboveBigWindows();
        return;
    }

    /* if something keeps undoing it, do not redraw every two seconds forever */
    this->repairStreak++;
    if (this->repairStreak > 3 && this->repairStreak % 30 != 0) {
        return;
    }
    writeLog(why + L" on " + monitor.getName() + L", put it back" +
        (this->repairStreak > 3 ? L" (it keeps happening)" : L""));
    this->lastRender = {};
    this->updateBrightnessOverlay();
}

/* a game in borderless fullscreen can put its own window above ours (it is
"always on top" too), which looks exactly like dimming turning itself off.
popup menus and small windows may stay above unless "dim popups" is on; only
windows covering most of the screen are moved under the dimming. */
void Overlay::raiseAboveBigWindows() {
    if (!this->hwnd || isPollingEnabled()) {
        return; /* "dim popups" already keeps it on top of everything */
    }
    const RECT& m = monitor.info.rcMonitor;
    const long long screenArea = (long long) (m.right - m.left) * (m.bottom - m.top);
    for (HWND above = GetWindow(this->hwnd, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(above, &pid);
        if (pid == GetCurrentProcessId() || !IsWindowVisible(above) || IsIconic(above)) {
            continue;
        }
        RECT r = {}, overlap = {};
        GetWindowRect(above, &r);
        if (!IntersectRect(&overlap, &r, &m)) {
            continue;
        }
        long long area = (long long) (overlap.right - overlap.left) * (overlap.bottom - overlap.top);
        if (area * 10 >= screenArea * 7) {
            wchar_t title[128] = {};
            GetWindowText(above, title, 128);
            if (!this->raisedAbove) {
                writeLog(L"a full-screen window was above the dimming on " + monitor.getName() +
                    L" (\"" + title + L"\"), moved the dimming back on top");
            }
            this->raisedAbove = true;
            SetWindowPos(this->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return;
        }
    }
    this->raisedAbove = false;
}

void Overlay::startTimer() {
    this->killTimer();

    if (isPollingEnabled()) {
        this->timerId = SetTimer(this->hwnd, TIMER_ID, timerTickMs, nullptr);
    }
}

void Overlay::killTimer() {
    KillTimer(this->hwnd, this->timerId);
    this->timerId = 0;
}

LRESULT CALLBACK Overlay::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto overlay = hwndToOverlay.find(hwnd);

    if (overlay != hwndToOverlay.end()) {
        switch (msg) {
            case WM_TIMER: {
                if (wParam == overlay->second->timerId) {
                    /* not BringWindowToTop: that also activates the overlay, which
                    steals keyboard focus from every other window on each tick. */
                    SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    return 0;
                }
            }
        }
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}