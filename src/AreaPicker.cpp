#include "AreaPicker.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

using namespace dimmer;

constexpr wchar_t className[] = L"DimmerAreaPickerClass";
constexpr wchar_t hint[] =
    L"Drag to select an area.  Drag its edges or its inside to adjust (arrow keys: 1 pixel).\n"
    L"Enter or double-click = done      Esc = cancel";

constexpr uint32_t SHADE = 0x70000000;  /* premultiplied black */
constexpr uint32_t INSIDE = 0x01000000; /* looks clear, but alpha 0 would let clicks through */
constexpr uint32_t WHITE = 0xFFFFFFFF;
constexpr uint32_t BLUE = 0xFF2080F0;
constexpr int GRIP = 10;   /* how close to an edge counts as grabbing it */
constexpr int HANDLE_SIZE = 5;  /* half size of the drawn handles */
constexpr int MIN_SIZE = 8;

enum { LEFT = 1, RIGHT = 2, TOP = 4, BOTTOM = 8, MOVE = 16, DRAW = 32 };

struct Picker {
    HWND hwnd;
    HDC dc;
    uint32_t* pixels;
    int originX, originY, width, height;
    RECT sel;       /* current selection, empty = none */
    RECT before;    /* selection when the drag started */
    RECT drawn;     /* selection as last painted */
    RECT hintDrawn;
    POINT start;
    int drag;       /* what is being dragged, 0 = nothing */
    bool done, accepted;
};

static Picker* picker = nullptr;

static bool valid(const RECT& r) {
    return r.right - r.left >= MIN_SIZE && r.bottom - r.top >= MIN_SIZE;
}

static void fill(int l, int t, int r, int b, uint32_t color) {
    l = std::max(0, l); t = std::max(0, t);
    r = std::min(picker->width, r); b = std::min(picker->height, b);
    for (int y = t; y < b; y++) {
        uint32_t* row = picker->pixels + (size_t) y * picker->width;
        for (int x = l; x < r; x++) row[x] = color;
    }
}

static void fillAround(const RECT& r, int pad, uint32_t color) {
    fill(r.left - pad, r.top - pad, r.right + pad, r.bottom + pad, color);
}

static void paint() {
    GdiFlush();

    /* erase what was there, then draw the selection */
    fillAround(picker->hintDrawn, 0, SHADE);
    fillAround(picker->drawn, HANDLE_SIZE + 2, SHADE);

    const RECT& s = picker->sel;
    if (!IsRectEmpty(&s)) {
        fillAround(s, 2, BLUE);
        fillAround(s, 1, WHITE);
        fillAround(s, 0, INSIDE);
        const int xs[] = { (int) s.left, (int) (s.left + s.right) / 2, (int) s.right };
        const int ys[] = { (int) s.top, (int) (s.top + s.bottom) / 2, (int) s.bottom };
        for (int i = 0; i < 9; i++) {
            if (i == 4) continue;
            const RECT h = { xs[i % 3], ys[i / 3], xs[i % 3], ys[i / 3] };
            fillAround(h, HANDLE_SIZE, WHITE);
            fillAround(h, HANDLE_SIZE - 1, BLUE);
        }
    }
    picker->drawn = s;

    /* the hint sits at the top, or at the bottom when the selection is there */
    const int hw = std::min(620, picker->width), hh = 52;
    RECT box = { (picker->width - hw) / 2, 24, (picker->width + hw) / 2, 24 + hh }, overlap;
    if (IntersectRect(&overlap, &box, &s)) {
        OffsetRect(&box, 0, picker->height - hh - 48);
    }
    fillAround(box, 0, 0xFF202020);
    RECT text = box;
    text.top += 8;
    DrawText(picker->dc, hint, -1, &text, DT_CENTER | DT_NOPREFIX);
    GdiFlush();
    for (int y = std::max(0, (int) box.top); y < std::min(picker->height, (int) box.bottom); y++) {
        for (int x = box.left; x < box.right; x++) {
            picker->pixels[(size_t) y * picker->width + x] |= 0xFF000000; /* gdi clears alpha */
        }
    }
    picker->hintDrawn = box;

    POINT dst = { picker->originX, picker->originY }, src = {};
    SIZE size = { picker->width, picker->height };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(picker->hwnd, nullptr, &dst, &size, picker->dc, &src, 0, &blend, ULW_ALPHA);
}

static int hitTest(POINT p) {
    const RECT& s = picker->sel;
    if (!valid(s)) return DRAW;

    RECT outer = s;
    InflateRect(&outer, GRIP, GRIP);
    if (!PtInRect(&outer, p)) return DRAW;

    /* on small areas leave at least the middle half for moving */
    const int gx = std::min(GRIP, (int) (s.right - s.left) / 4);
    const int gy = std::min(GRIP, (int) (s.bottom - s.top) / 4);
    int hit = 0;
    if (p.x < s.left + gx) hit |= LEFT;
    else if (p.x >= s.right - gx) hit |= RIGHT;
    if (p.y < s.top + gy) hit |= TOP;
    else if (p.y >= s.bottom - gy) hit |= BOTTOM;
    return hit ? hit : MOVE;
}

static LPCWSTR cursorFor(int hit) {
    switch (hit) {
        case MOVE: return IDC_SIZEALL;
        case LEFT: case RIGHT: return IDC_SIZEWE;
        case TOP: case BOTTOM: return IDC_SIZENS;
        case LEFT | TOP: case RIGHT | BOTTOM: return IDC_SIZENWSE;
        case RIGHT | TOP: case LEFT | BOTTOM: return IDC_SIZENESW;
    }
    return IDC_CROSS;
}

/* applies a drag of (dx, dy) pixels to the selection "from" */
static RECT dragged(const RECT& from, int drag, int dx, int dy) {
    RECT r = from;
    if (drag == MOVE) {
        dx = std::min(picker->width - (int) r.right, std::max(-(int) r.left, dx));
        dy = std::min(picker->height - (int) r.bottom, std::max(-(int) r.top, dy));
        OffsetRect(&r, dx, dy);
        return r;
    }
    if (drag & LEFT) r.left = std::min(r.right - MIN_SIZE, r.left + dx);
    if (drag & RIGHT) r.right = std::max(r.left + MIN_SIZE, r.right + dx);
    if (drag & TOP) r.top = std::min(r.bottom - MIN_SIZE, r.top + dy);
    if (drag & BOTTOM) r.bottom = std::max(r.top + MIN_SIZE, r.bottom + dy);
    r.left = std::max(0L, r.left);
    r.top = std::max(0L, r.top);
    r.right = std::min((LONG) picker->width, r.right);
    r.bottom = std::min((LONG) picker->height, r.bottom);
    return r;
}

static void dragTo(POINT p) {
    if (picker->drag == DRAW) {
        const LONG x = std::min((LONG) picker->width, std::max(0L, p.x));
        const LONG y = std::min((LONG) picker->height, std::max(0L, p.y));
        picker->sel = {
            std::min(x, picker->start.x), std::min(y, picker->start.y),
            std::max(x, picker->start.x), std::max(y, picker->start.y)
        };
    }
    else if (picker->drag) {
        picker->sel = dragged(picker->before, picker->drag,
            p.x - picker->start.x, p.y - picker->start.y);
    }
    else {
        return;
    }
    paint();
}

static void finish(bool accepted) {
    if (accepted && !valid(picker->sel)) return; /* nothing selected yet */
    picker->accepted = accepted;
    picker->done = true;
}

static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!picker || hwnd != picker->hwnd) {
        return DefWindowProc(hwnd, msg, wParam, lParam);
    }

    const POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };

    switch (msg) {
        case WM_SETCURSOR: {
            POINT c;
            GetCursorPos(&c);
            ScreenToClient(hwnd, &c);
            SetCursor(LoadCursor(nullptr, cursorFor(picker->drag ? picker->drag : hitTest(c))));
            return TRUE;
        }

        case WM_LBUTTONDOWN:
            picker->drag = hitTest(p);
            picker->start = p;
            picker->before = picker->sel;
            SetCapture(hwnd);
            return 0;

        case WM_MOUSEMOVE:
            dragTo(p);
            return 0;

        case WM_LBUTTONUP:
            if (picker->drag) {
                dragTo(p); /* windows may skip the last mouse move before the release */
                if (!valid(picker->sel)) {
                    picker->sel = picker->before; /* just a click, keep the old one */
                    paint();
                }
                picker->drag = 0;
                ReleaseCapture();
            }
            return 0;

        case WM_CAPTURECHANGED:
            picker->drag = 0;
            return 0;

        case WM_LBUTTONDBLCLK:
            if (hitTest(p) != DRAW) finish(true);
            return 0;

        case WM_KEYDOWN: {
            int dx = 0, dy = 0;
            switch (wParam) {
                case VK_RETURN: finish(true); return 0;
                case VK_ESCAPE: finish(false); return 0;
                case VK_LEFT: dx = -1; break;
                case VK_RIGHT: dx = 1; break;
                case VK_UP: dy = -1; break;
                case VK_DOWN: dy = 1; break;
                default: return 0;
            }
            if (!picker->drag && valid(picker->sel)) {
                /* arrows move, shift + arrows resize */
                const bool resize = GetKeyState(VK_SHIFT) < 0;
                picker->sel = dragged(picker->sel, resize ? (RIGHT | BOTTOM) : MOVE, dx, dy);
                paint();
            }
            return 0;
        }

        case WM_CLOSE:
            finish(false);
            return 0;
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

namespace dimmer {
    bool isPickingArea() {
        return picker != nullptr;
    }

    bool pickArea(HINSTANCE instance, const Monitor& monitor, Layer& layer, bool adjust) {
        if (picker) return false;

        static bool registered = false;
        if (!registered) {
            WNDCLASS wc = {};
            wc.style = CS_DBLCLKS;
            wc.lpfnWndProc = windowProc;
            wc.hInstance = instance;
            wc.lpszClassName = className;
            RegisterClass(&wc);
            registered = true;
        }

        Picker p = {};
        const RECT& m = monitor.info.rcMonitor;
        p.originX = m.left;
        p.originY = m.top;
        p.width = m.right - m.left;
        p.height = m.bottom - m.top;
        if (p.width <= 0 || p.height <= 0) return false;

        if (adjust) {
            p.sel.left = std::lround(layer.x * p.width);
            p.sel.top = std::lround(layer.y * p.height);
            p.sel.right = std::min((LONG) p.width, (LONG) (p.sel.left + std::lround(layer.width * p.width)));
            p.sel.bottom = std::min((LONG) p.height, (LONG) (p.sel.top + std::lround(layer.height * p.height)));
        }

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = p.width;
        bmi.bmiHeader.biHeight = -p.height; /* top-down */
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        p.dc = CreateCompatibleDC(nullptr);
        HBITMAP bitmap = CreateDIBSection(p.dc, &bmi, DIB_RGB_COLORS, (void**) &p.pixels, nullptr, 0);
        if (!bitmap) {
            DeleteDC(p.dc);
            return false;
        }
        HGDIOBJ oldBitmap = SelectObject(p.dc, bitmap);
        HGDIOBJ oldFont = SelectObject(p.dc, GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(p.dc, TRANSPARENT);
        SetTextColor(p.dc, RGB(255, 255, 255));

        p.hwnd = CreateWindowEx(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, className,
            L"dimmer - select an area", WS_POPUP, p.originX, p.originY, p.width, p.height,
            nullptr, nullptr, instance, nullptr);

        if (p.hwnd) {
            picker = &p;
            fill(0, 0, p.width, p.height, SHADE);
            paint();
            ShowWindow(p.hwnd, SW_SHOW);
            SetForegroundWindow(p.hwnd);
            SetFocus(p.hwnd);

            MSG msg = {};
            while (!p.done) {
                if (GetMessage(&msg, nullptr, 0, 0) <= 0) {
                    PostQuitMessage((int) msg.wParam); /* app is exiting: let the main loop see it */
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }

            picker = nullptr;
            DestroyWindow(p.hwnd);
        }

        SelectObject(p.dc, oldFont);
        SelectObject(p.dc, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(p.dc);

        if (p.accepted) {
            layer.x = (float) p.sel.left / p.width;
            layer.y = (float) p.sel.top / p.height;
            layer.width = (float) (p.sel.right - p.sel.left) / p.width;
            layer.height = (float) (p.sel.bottom - p.sel.top) / p.height;
        }
        return p.accepted;
    }
}
