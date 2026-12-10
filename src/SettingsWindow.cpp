#include "SettingsWindow.h"
#include <CommCtrl.h>
#include "resource.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace dimmer;

constexpr wchar_t className[] = L"DimmerSettingsClass";

#define ID_MODE_CHECKBOX 100
#define ID_RESET_BUTTON 101
#define ID_CLOSE_BUTTON 102
#define ID_SLIDER_BASE 200

/* one row per slider: label + trackbar. slider positions are ints, the
"toValue"/"fromValue" pairs map them to the stored floats. */
struct SliderDef {
    const wchar_t* name;
    const wchar_t* hint;
    int min, max;
    std::function<int(Monitor&)> get;
    std::function<void(Monitor&, int)> set;
    std::function<std::wstring(int)> format;
};

static HWND window = nullptr;
static HFONT font = nullptr;
static Monitor* current = nullptr;
static std::function<void()> changed;
static std::vector<SliderDef> sliders;
static std::vector<HWND> sliderHwnds;
static std::vector<HWND> labelHwnds;
static HWND modeCheckbox = nullptr;
static HWND titleLabel = nullptr;

/* falloff exponent <-> slider: 100 = darkens very fast (0.25), 0 = very slow (4.0) */
static float sliderToFalloff(int pos) { return std::pow(2.0f, (50 - pos) / 25.0f); }
static int falloffToSlider(float f) { return (int) std::lround(50 - 25.0f * std::log2(std::max(0.01f, f))); }

static int pct(float f) { return (int) std::lround(f * 100.0f); }

static std::wstring percentText(int v) { return std::to_wstring(v) + L"%"; }

static void buildSliderDefs() {
    if (!sliders.empty()) return;

    sliders = {
        { L"Darkness at the edges", L"how dark the darkest part gets", 0, 100,
          [](Monitor& m) { return pct(getMonitorOpacity(m)); },
          [](Monitor& m, int v) { setMonitorOpacity(m, v / 100.0f); },
          percentText },
        { L"Clear center size", L"100% = the clear area reaches the top/bottom edge", 0, 300,
          [](Monitor& m) { return pct(getMonitorClearRadius(m)); },
          [](Monitor& m, int v) { setMonitorClearRadius(m, v / 100.0f); },
          percentText },
        { L"Gradient width", L"how far the fade stretches (small = hard edge)", 1, 300,
          [](Monitor& m) { return pct(getMonitorGradientWidth(m)); },
          [](Monitor& m, int v) { setMonitorGradientWidth(m, v / 100.0f); },
          percentText },
        { L"How fast it gets dark", L"left = stays light longer, right = darkens quickly", 0, 100,
          [](Monitor& m) { return falloffToSlider(getMonitorFalloff(m)); },
          [](Monitor& m, int v) { setMonitorFalloff(m, sliderToFalloff(v)); },
          [](int v) {
              wchar_t buf[64];
              swprintf(buf, 64, L"%d  (curve ^%.2f)", v, sliderToFalloff(v));
              return std::wstring(buf);
          } },
        { L"Roundness", L"0% = square / rectangle, 100% = circle / ellipse", 0, 100,
          [](Monitor& m) { return pct(getMonitorRoundness(m)); },
          [](Monitor& m, int v) { setMonitorRoundness(m, v / 100.0f); },
          percentText },
        { L"Stretch to screen", L"0% = true circle, 100% = stretched to the screen's width", 0, 100,
          [](Monitor& m) { return pct(getMonitorStretch(m)); },
          [](Monitor& m, int v) { setMonitorStretch(m, v / 100.0f); },
          percentText },
    };
}

static void updateLabel(size_t i) {
    int pos = (int) SendMessage(sliderHwnds[i], TBM_GETPOS, 0, 0);
    std::wstring text = std::wstring(sliders[i].name) + L":  " + sliders[i].format(pos) +
        L"\n" + sliders[i].hint;
    SetWindowText(labelHwnds[i], text.c_str());
}

static void syncFromConfig() {
    if (!current) return;

    std::wstring title = L"Gradient settings for " + current->getName();
    SetWindowText(titleLabel, title.c_str());

    const bool round = getMonitorShape(*current) == SHAPE_ROUND;
    SendMessage(modeCheckbox, BM_SETCHECK, round ? BST_CHECKED : BST_UNCHECKED, 0);

    for (size_t i = 0; i < sliders.size(); i++) {
        SendMessage(sliderHwnds[i], TBM_SETPOS, TRUE, sliders[i].get(*current));
        updateLabel(i);
        /* everything but "darkness" only matters in gradient mode */
        EnableWindow(sliderHwnds[i], (i == 0 || round) ? TRUE : FALSE);
    }
}

static void notifyChanged() {
    if (changed) changed();
}

static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_HSCROLL: {
            HWND source = (HWND) lParam;
            for (size_t i = 0; i < sliderHwnds.size(); i++) {
                if (sliderHwnds[i] == source && current) {
                    int pos = (int) SendMessage(source, TBM_GETPOS, 0, 0);
                    sliders[i].set(*current, pos);
                    updateLabel(i);
                    notifyChanged();
                    break;
                }
            }
            return 0;
        }

        case WM_COMMAND: {
            if (!current) break;
            switch (LOWORD(wParam)) {
                case ID_MODE_CHECKBOX: {
                    bool round = SendMessage(modeCheckbox, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    setMonitorShape(*current, round ? SHAPE_ROUND : SHAPE_FULL);
                    syncFromConfig();
                    notifyChanged();
                    return 0;
                }
                case ID_RESET_BUTTON:
                    resetMonitorShapeOptions(*current);
                    syncFromConfig();
                    notifyChanged();
                    return 0;
                case ID_CLOSE_BUTTON:
                    DestroyWindow(hwnd);
                    return 0;
            }
            break;
        }

        case WM_CTLCOLORSTATIC: {
            /* keep label backgrounds consistent with the window */
            HDC dc = (HDC) wParam;
            SetBkMode(dc, TRANSPARENT);
            return (LRESULT) GetSysColorBrush(COLOR_WINDOW);
        }

        case WM_DESTROY: {
            window = nullptr;
            sliderHwnds.clear();
            labelHwnds.clear();
            delete current;
            current = nullptr;
            return 0;
        }
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

static HWND createChild(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND child = CreateWindowEx(0, cls, text, WS_CHILD | WS_VISIBLE | style,
        x, y, w, h, window, (HMENU) (INT_PTR) id, GetModuleHandle(nullptr), nullptr);
    SendMessage(child, WM_SETFONT, (WPARAM) font, TRUE);
    return child;
}

namespace dimmer {
    void showSettingsWindow(HINSTANCE instance, Monitor monitor, std::function<void()> onChange) {
        buildSliderDefs();
        changed = onChange;

        if (current) {
            *current = monitor;
        }
        else {
            current = new Monitor(monitor);
        }

        if (window) {
            syncFromConfig();
            ShowWindow(window, SW_SHOWNORMAL);
            SetForegroundWindow(window);
            return;
        }

        static bool registered = false;
        if (!registered) {
            INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
            InitCommonControlsEx(&icc);

            WNDCLASS wc = {};
            wc.lpfnWndProc = windowProc;
            wc.hInstance = instance;
            wc.lpszClassName = className;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
            wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(IDI_TRAY_ICON));
            RegisterClass(&wc);
            registered = true;
        }

        if (!font) {
            NONCLIENTMETRICS ncm = {};
            ncm.cbSize = sizeof(ncm);
            SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
            font = CreateFontIndirect(&ncm.lfMessageFont);
        }

        const int margin = 16;
        const int contentW = 440;
        const int rowH = 78;
        const int top = 70;
        const int clientH = top + rowH * (int) sliders.size() + 50;

        RECT rc = { 0, 0, contentW + margin * 2, clientH };
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_TOPMOST);

        /* open near the bottom-right of the primary work area (close to the tray) */
        RECT work = {};
        SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;

        window = CreateWindowEx(
            WS_EX_TOPMOST, className, L"dimmer - gradient settings", style,
            work.right - w - 24, std::max((int) work.top, (int) work.bottom - h - 24), w, h,
            nullptr, nullptr, instance, nullptr);

        titleLabel = createChild(L"STATIC", L"", 0, margin, 12, contentW, 20, 0);
        modeCheckbox = createChild(L"BUTTON", L"Round gradient (off = dim the whole screen evenly)",
            BS_AUTOCHECKBOX, margin, 36, contentW, 22, ID_MODE_CHECKBOX);

        for (size_t i = 0; i < sliders.size(); i++) {
            int y = top + (int) i * rowH;
            labelHwnds.push_back(createChild(L"STATIC", L"", 0, margin, y, contentW, 36, 0));
            HWND tb = createChild(TRACKBAR_CLASS, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
                margin - 4, y + 38, contentW + 8, 30, ID_SLIDER_BASE + (int) i);
            SendMessage(tb, TBM_SETRANGE, TRUE, MAKELPARAM(sliders[i].min, sliders[i].max));
            SendMessage(tb, TBM_SETPAGESIZE, 0, 10);
            sliderHwnds.push_back(tb);
        }

        int by = clientH - 40;
        createChild(L"BUTTON", L"Reset shape", BS_PUSHBUTTON | WS_TABSTOP, margin, by, 110, 28, ID_RESET_BUTTON);
        createChild(L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, margin + contentW - 90, by, 90, 28, ID_CLOSE_BUTTON);

        syncFromConfig();
        ShowWindow(window, SW_SHOWNORMAL);
        SetForegroundWindow(window);
    }
}
