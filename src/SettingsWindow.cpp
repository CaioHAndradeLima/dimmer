#include "SettingsWindow.h"
#include "resource.h"
#include <CommCtrl.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace dimmer;

constexpr wchar_t className[] = L"DimmerSettingsClass";

#define ID_PROFILE_COMBO 100
#define ID_PROFILE_LOAD 101
#define ID_PROFILE_SAVE 102
#define ID_PROFILE_DELETE 103
#define ID_TEMPERATURE_COMBO 104
#define ID_RESET_BUTTON 105
#define ID_CLOSE_BUTTON 106
#define ID_PROFILE_EXPORT 107
#define ID_PROFILE_IMPORT 108
#define ID_HIGHLIGHT_CHECK 109
#define ID_SLIDER_BASE 200

/* one row per slider: label + trackbar. slider positions are ints; get/set map
them to and from the layout's floats. */
struct SliderDef {
    const wchar_t* name;
    const wchar_t* hint;
    int min, max;
    int (*get)(const Layout&);
    void (*set)(Layout&, int);
    std::wstring (*format)(int);
};

static const int temperatures[] = { -1, 6000, 5500, 5000, 4500 };
static const wchar_t* temperatureNames[] = {
    L"default (no tint)", L"6000k (slightly warm)", L"5500k", L"5000k", L"4500k (warmest)"
};
constexpr int temperatureCount = sizeof(temperatures) / sizeof(temperatures[0]);

static HWND window = nullptr;
static HFONT font = nullptr;
static HFONT boldFont = nullptr;
static Monitor* current = nullptr;
static std::function<void()> changed;
static std::vector<HWND> sliderHwnds;
static std::vector<HWND> labelHwnds;
static HWND titleLabel = nullptr;
static HWND profileCombo = nullptr;
static HWND profileStatus = nullptr;
static HWND temperatureCombo = nullptr;
static HWND highlightCheck = nullptr;
static HWND lastFocus = nullptr; /* control to return to when the window is re-activated */

/* falloff exponent <-> slider: 100 = darkens very fast (0.25), 0 = very slow (4.0) */
static float sliderToFalloff(int pos) { return std::pow(2.0f, (50 - pos) / 25.0f); }
static int falloffToSlider(float f) { return (int) std::lround(50 - 25.0f * std::log2(std::max(0.01f, f))); }
static int pct(float f) { return (int) std::lround(f * 100.0f); }
static std::wstring percentText(int v) { return std::to_wstring(v) + L"%"; }

static int permille(float f) { return (int) std::lround(f * 1000.0f); }
static std::wstring permilleText(int v) {
    return std::to_wstring(v / 10) + L"." + std::to_wstring(v % 10) + L"%";
}

static const SliderDef sliders[] = {
    { L"Brightness (whole screen)", L"dims the entire screen evenly", 6, 100,
      [](const Layout& l) { return 100 - pct(l.dim); },
      [](Layout& l, int v) { l.dim = (100 - v) / 100.0f; },
      percentText },
    { L"Edge darkness (round gradient)", L"extra darkness toward the edges. 0% = gradient off", 0, 100,
      [](const Layout& l) { return pct(l.edgeDarkness); },
      [](Layout& l, int v) { l.edgeDarkness = v / 100.0f; },
      percentText },
    { L"Clear center size", L"100% = the clear area reaches the top/bottom edge", 0, 300,
      [](const Layout& l) { return pct(l.clearRadius); },
      [](Layout& l, int v) { l.clearRadius = v / 100.0f; },
      percentText },
    { L"Gradient width", L"how far the fade stretches (small = hard edge)", 1, 300,
      [](const Layout& l) { return pct(l.gradientWidth); },
      [](Layout& l, int v) { l.gradientWidth = v / 100.0f; },
      percentText },
    { L"How fast it gets dark", L"left = stays light longer, right = darkens quickly", 0, 100,
      [](const Layout& l) { return falloffToSlider(l.falloff); },
      [](Layout& l, int v) { l.falloff = sliderToFalloff(v); },
      [](int v) {
          wchar_t buf[64];
          swprintf(buf, 64, L"%d  (curve ^%.2f)", v, sliderToFalloff(v));
          return std::wstring(buf);
      } },
    { L"Roundness", L"0% = square / rectangle, 100% = circle / ellipse", 0, 100,
      [](const Layout& l) { return pct(l.roundness); },
      [](Layout& l, int v) { l.roundness = v / 100.0f; },
      percentText },
    { L"Stretch to screen", L"0% = true circle, 100% = stretched to the screen's width", 0, 100,
      [](const Layout& l) { return pct(l.stretch); },
      [](Layout& l, int v) { l.stretch = v / 100.0f; },
      percentText },

    /* second column: the highlight area */
    { L"Light in the area", L"100% = no dimming there, 0% = same as around it", 0, 100,
      [](const Layout& l) { return pct(l.hlLight); },
      [](Layout& l, int v) { l.hlLight = v / 100.0f; },
      percentText },
    { L"Distance from the left", L"arrow keys move it in small steps", 0, 1000,
      [](const Layout& l) { return permille(l.hlX); },
      [](Layout& l, int v) { l.hlX = v / 1000.0f; },
      permilleText },
    { L"Distance from the bottom", L"arrow keys move it in small steps", 0, 1000,
      [](const Layout& l) { return permille(l.hlY); },
      [](Layout& l, int v) { l.hlY = v / 1000.0f; },
      permilleText },
    { L"Width", L"part of the screen's width", 10, 1000,
      [](const Layout& l) { return permille(l.hlW); },
      [](Layout& l, int v) { l.hlW = v / 1000.0f; },
      permilleText },
    { L"Height", L"part of the screen's height", 10, 1000,
      [](const Layout& l) { return permille(l.hlH); },
      [](Layout& l, int v) { l.hlH = v / 1000.0f; },
      permilleText },
    { L"Soft edge", L"how gradually it blends into the dark part around it", 0, 30,
      [](const Layout& l) { return pct(l.hlSoft); },
      [](Layout& l, int v) { l.hlSoft = v / 100.0f; },
      percentText },
    { L"Corner roundness", L"0% = rectangle, 100% = circle (if width and height match)", 0, 100,
      [](const Layout& l) { return pct(l.hlRoundness); },
      [](Layout& l, int v) { l.hlRoundness = v / 100.0f; },
      percentText },
};
constexpr int rowsPerColumn = 7;
constexpr int sliderCount = sizeof(sliders) / sizeof(sliders[0]);

static void notifyChanged() {
    if (changed) changed();
}

static std::wstring getText(HWND hwnd) {
    int len = GetWindowTextLength(hwnd);
    std::wstring text(len + 1, L'\0');
    GetWindowText(hwnd, &text[0], len + 1);
    text.resize(len);
    /* trim */
    size_t a = text.find_first_not_of(L" \t");
    size_t b = text.find_last_not_of(L" \t");
    return (a == std::wstring::npos) ? L"" : text.substr(a, b - a + 1);
}

static void updateLabel(int i) {
    int pos = (int) SendMessage(sliderHwnds[i], TBM_GETPOS, 0, 0);
    std::wstring text = std::wstring(sliders[i].name) + L":  " + sliders[i].format(pos) +
        L"\n" + sliders[i].hint;
    SetWindowText(labelHwnds[i], text.c_str());
}

/* shows which saved profile (if any) the current layout matches */
static void updateProfileStatus() {
    if (!current) return;
    Layout layout = getMonitorLayout(*current);
    std::wstring match;
    for (auto& name : listProfiles()) {
        Layout p;
        if (getProfile(name, p) && p.approximately(layout)) {
            match = name;
            break;
        }
    }
    std::wstring text = match.empty()
        ? L"Current layout: unsaved changes"
        : L"Current layout matches profile \"" + match + L"\"";
    SetWindowText(profileStatus, text.c_str());
}

/* restore / export / delete only make sense for a profile that exists */
static void updateProfileButtons(const std::wstring& name) {
    Layout layout;
    const BOOL exists = getProfile(name, layout);
    for (int id : { ID_PROFILE_LOAD, ID_PROFILE_DELETE, ID_PROFILE_EXPORT }) {
        EnableWindow(GetDlgItem(window, id), exists);
    }
    EnableWindow(GetDlgItem(window, ID_PROFILE_SAVE), !name.empty());
}

static void fillProfileCombo(const std::wstring& select) {
    std::wstring typed = select.empty() ? getText(profileCombo) : select;
    SendMessage(profileCombo, CB_RESETCONTENT, 0, 0);
    for (auto& name : listProfiles()) {
        SendMessage(profileCombo, CB_ADDSTRING, 0, (LPARAM) name.c_str());
    }
    SetWindowText(profileCombo, typed.c_str());
    updateProfileButtons(typed);
}

static void syncFromConfig() {
    if (!current || !window) return;

    std::wstring title = L"Layout for " + current->getName();
    SetWindowText(titleLabel, title.c_str());

    Layout layout = getMonitorLayout(*current);
    for (int i = 0; i < sliderCount; i++) {
        SendMessage(sliderHwnds[i], TBM_SETPOS, TRUE, sliders[i].get(layout));
        updateLabel(i);
        if (i >= rowsPerColumn) {
            EnableWindow(sliderHwnds[i], layout.highlight);
            EnableWindow(labelHwnds[i], layout.highlight);
        }
    }
    SendMessage(highlightCheck, BM_SETCHECK, layout.highlight ? BST_CHECKED : BST_UNCHECKED, 0);

    int tempIndex = 0;
    for (int i = 0; i < temperatureCount; i++) {
        if (temperatures[i] == layout.temperature) tempIndex = i;
    }
    SendMessage(temperatureCombo, CB_SETCURSEL, tempIndex, 0);

    updateProfileStatus();
}

static void applyLayout(const Layout& layout) {
    setMonitorLayout(*current, layout);
    syncFromConfig();
    notifyChanged();
}

static void onSaveProfile() {
    std::wstring name = getText(profileCombo);
    if (name.empty()) {
        MessageBox(window, L"Type a name for the profile in the box first.", L"Save profile", MB_ICONINFORMATION);
        return;
    }
    Layout existing;
    if (getProfile(name, existing)) {
        std::wstring q = L"Overwrite the profile \"" + name + L"\" with the current layout?";
        if (MessageBox(window, q.c_str(), L"Save profile", MB_YESNO | MB_ICONQUESTION) != IDYES) {
            return;
        }
    }
    saveProfile(name, getMonitorLayout(*current));
    fillProfileCombo(name);
    updateProfileStatus();
}

static void onLoadProfile() {
    std::wstring name = getText(profileCombo);
    Layout layout;
    if (name.empty() || !getProfile(name, layout)) {
        MessageBox(window, L"Pick a saved profile from the list first.", L"Restore profile", MB_ICONINFORMATION);
        return;
    }
    applyLayout(layout);
}

static void onDeleteProfile() {
    std::wstring name = getText(profileCombo);
    Layout layout;
    if (name.empty() || !getProfile(name, layout)) {
        MessageBox(window, L"Pick a saved profile from the list first.", L"Delete profile", MB_ICONINFORMATION);
        return;
    }
    std::wstring q = L"Delete the profile \"" + name + L"\"?";
    if (MessageBox(window, q.c_str(), L"Delete profile", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        deleteProfile(name);
        SetWindowText(profileCombo, L"");
        fillProfileCombo(L"");
        updateProfileStatus();
    }
}

static bool chooseFile(bool save, std::wstring& filename) {
    wchar_t buffer[MAX_PATH * 4] = {};
    if (save) {
        std::wstring suggested = filename.substr(0, 100);
        for (auto& c : suggested) {
            if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) c = L'_';
        }
        std::copy(suggested.begin(), suggested.end(), buffer);
    }
    OPENFILENAME ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = window;
    ofn.lpstrFilter = L"dimmer profile (*.json)\0*.json\0all files\0*.*\0";
    ofn.lpstrFile = buffer;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST |
        (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileName(&ofn) : GetOpenFileName(&ofn))) {
        return false;
    }
    filename = buffer;
    return true;
}

static void onExportProfile() {
    const std::wstring name = getText(profileCombo);
    std::wstring filename = name;
    if (chooseFile(true, filename) && !exportProfile(name, filename)) {
        MessageBox(window, L"The file could not be written.", L"Export profile", MB_ICONERROR);
    }
}

static void onImportProfile() {
    std::wstring filename;
    if (!chooseFile(false, filename)) {
        return;
    }
    auto names = importProfiles(filename);
    if (names.empty()) {
        MessageBox(window, L"That file has no valid dimmer profiles in it.", L"Import profile", MB_ICONERROR);
        return;
    }
    fillProfileCombo(names[0]);
    updateProfileStatus();
    std::wstring text = L"Imported:";
    for (auto& name : names) {
        text += L"\n    " + name;
    }
    text += L"\n\nPress Restore to apply the selected one.";
    MessageBox(window, text.c_str(), L"Import profile", MB_ICONINFORMATION);
}

static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_HSCROLL: {
            HWND source = (HWND) lParam;
            for (int i = 0; i < sliderCount; i++) {
                if (sliderHwnds[i] == source && current) {
                    Layout layout = getMonitorLayout(*current);
                    sliders[i].set(layout, (int) SendMessage(source, TBM_GETPOS, 0, 0));
                    setMonitorLayout(*current, layout);
                    updateLabel(i);
                    updateProfileStatus();
                    notifyChanged();
                    break;
                }
            }
            return 0;
        }

        case WM_COMMAND: {
            if (!current) break;
            const int id = LOWORD(wParam);
            const int code = HIWORD(wParam);
            switch (id) {
                case ID_PROFILE_LOAD: onLoadProfile(); return 0;
                case ID_PROFILE_SAVE: onSaveProfile(); return 0;
                case ID_PROFILE_DELETE: onDeleteProfile(); return 0;
                case ID_PROFILE_EXPORT: onExportProfile(); return 0;
                case ID_PROFILE_IMPORT: onImportProfile(); return 0;
                case ID_PROFILE_COMBO:
                    if (code == CBN_EDITCHANGE) {
                        updateProfileButtons(getText(profileCombo));
                    }
                    else if (code == CBN_SELCHANGE) {
                        /* the edit box still has the old text at this point */
                        int sel = (int) SendMessage(profileCombo, CB_GETCURSEL, 0, 0);
                        if (sel >= 0) {
                            std::wstring name(SendMessage(profileCombo, CB_GETLBTEXTLEN, sel, 0) + 1, L'\0');
                            SendMessage(profileCombo, CB_GETLBTEXT, sel, (LPARAM) &name[0]);
                            name.pop_back();
                            updateProfileButtons(name);
                        }
                    }
                    return 0;
                case IDOK: /* enter: in the name box it saves, elsewhere it does nothing */
                    if (GetParent(GetFocus()) == profileCombo) onSaveProfile();
                    return 0;
                case IDCANCEL: /* escape */
                    DestroyWindow(hwnd);
                    return 0;
                case ID_TEMPERATURE_COMBO:
                    if (code == CBN_SELCHANGE) {
                        int sel = (int) SendMessage(temperatureCombo, CB_GETCURSEL, 0, 0);
                        if (sel >= 0 && sel < temperatureCount) {
                            Layout layout = getMonitorLayout(*current);
                            layout.temperature = temperatures[sel];
                            applyLayout(layout);
                        }
                    }
                    return 0;
                case ID_HIGHLIGHT_CHECK: {
                    Layout layout = getMonitorLayout(*current);
                    layout.highlight = SendMessage(highlightCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    applyLayout(layout);
                    return 0;
                }
                case ID_RESET_BUTTON: {
                    /* reset the gradient shape, keep everything else */
                    Layout layout = getMonitorLayout(*current);
                    const Layout d;
                    layout.clearRadius = d.clearRadius;
                    layout.gradientWidth = d.gradientWidth;
                    layout.falloff = d.falloff;
                    layout.roundness = d.roundness;
                    layout.stretch = d.stretch;
                    applyLayout(layout);
                    return 0;
                }
                case ID_CLOSE_BUTTON:
                    DestroyWindow(hwnd);
                    return 0;
            }
            break;
        }

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                HWND focus = GetFocus();
                if (focus && IsChild(hwnd, focus)) lastFocus = focus;
                return 0;
            }
            break;

        case WM_SETFOCUS:
            if (lastFocus && IsWindow(lastFocus)) SetFocus(lastFocus);
            else if (profileCombo) SetFocus(profileCombo);
            return 0;

        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC) wParam;
            SetBkMode(dc, TRANSPARENT);
            return (LRESULT) GetSysColorBrush(COLOR_WINDOW);
        }

        case WM_DESTROY: {
            window = nullptr;
            lastFocus = nullptr;
            profileCombo = nullptr;
            sliderHwnds.clear();
            labelHwnds.clear();
            delete current;
            current = nullptr;
            return 0;
        }
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

static HWND createChild(const wchar_t* cls, const wchar_t* text, DWORD style,
    int x, int y, int w, int h, int id, HFONT f = nullptr)
{
    HWND child = CreateWindowEx(0, cls, text, WS_CHILD | WS_VISIBLE | style,
        x, y, w, h, window, (HMENU) (INT_PTR) id, GetModuleHandle(nullptr), nullptr);
    SendMessage(child, WM_SETFONT, (WPARAM) (f ? f : font), TRUE);
    return child;
}

namespace dimmer {
    bool handleSettingsWindowMessage(MSG* msg) {
        return window && IsDialogMessage(window, msg);
    }

    void refreshSettingsWindow() {
        syncFromConfig();
    }

    void showSettingsWindow(HINSTANCE instance, Monitor monitor, std::function<void()> onChange) {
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
            ncm.lfMessageFont.lfWeight = FW_BOLD;
            boldFont = CreateFontIndirect(&ncm.lfMessageFont);
        }

        const int margin = 16;
        const int contentW = 460;
        const int rowH = 66;
        const int slidersTop = 150;
        const int tempTop = slidersTop + rowH * rowsPerColumn + 4;
        const int columnGap = 32;
        const int column2 = margin + contentW + columnGap;
        const int clientH = tempTop + 40 + 50;

        RECT rc = { 0, 0, column2 + contentW + margin, clientH };
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_TOPMOST);

        /* open near the bottom-right of the primary work area (close to the tray) */
        RECT work = {};
        SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;

        window = CreateWindowEx(
            WS_EX_TOPMOST, className, L"dimmer - layout & profiles", style,
            std::max((int) work.left, (int) work.right - w - 24), std::max((int) work.top, (int) work.bottom - h - 24), w, h,
            nullptr, nullptr, instance, nullptr);

        titleLabel = createChild(L"STATIC", L"", 0, margin, 12, contentW, 20, 0, boldFont);

        /* profiles */
        createChild(L"STATIC", L"Profile (pick one, or type a new name):", 0, margin, 44, contentW, 20, 0);
        profileCombo = createChild(L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | CBS_SORT | WS_VSCROLL | WS_TABSTOP,
            margin, 66, 220, 300, ID_PROFILE_COMBO);
        createChild(L"BUTTON", L"Restore", BS_PUSHBUTTON | WS_TABSTOP, margin + 230, 65, 74, 26, ID_PROFILE_LOAD);
        createChild(L"BUTTON", L"Save", BS_PUSHBUTTON | WS_TABSTOP, margin + 310, 65, 70, 26, ID_PROFILE_SAVE);
        createChild(L"BUTTON", L"Delete", BS_PUSHBUTTON | WS_TABSTOP, margin + 386, 65, 74, 26, ID_PROFILE_DELETE);
        profileStatus = createChild(L"STATIC", L"", SS_ENDELLIPSIS, margin, 101, 300, 20, 0);
        createChild(L"BUTTON", L"Export...", BS_PUSHBUTTON | WS_TABSTOP, margin + 310, 96, 70, 26, ID_PROFILE_EXPORT);
        createChild(L"BUTTON", L"Import...", BS_PUSHBUTTON | WS_TABSTOP, margin + 386, 96, 74, 26, ID_PROFILE_IMPORT);
        createChild(L"STATIC", L"", SS_ETCHEDHORZ, margin, 132, contentW, 2, 0);

        /* highlight area (second column) */
        createChild(L"STATIC", L"Highlight area", 0, column2, 12, contentW, 20, 0, boldFont);
        createChild(L"STATIC",
            L"Keeps one part of the screen bright while the rest stays dimmed, for example "
            L"a game's minimap. It is saved in the profile with everything else.",
            0, column2, 44, contentW, 36, 0);
        highlightCheck = createChild(L"BUTTON", L"Highlight an area of the screen", BS_AUTOCHECKBOX | WS_TABSTOP,
            column2, 98, contentW, 22, ID_HIGHLIGHT_CHECK);
        createChild(L"STATIC", L"", SS_ETCHEDHORZ, column2, 132, contentW, 2, 0);

        /* sliders */
        for (int i = 0; i < sliderCount; i++) {
            int x = (i < rowsPerColumn) ? margin : column2;
            int y = slidersTop + (i % rowsPerColumn) * rowH;
            labelHwnds.push_back(createChild(L"STATIC", L"", 0, x, y, contentW, 34, 0));
            HWND tb = createChild(TRACKBAR_CLASS, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
                x - 4, y + 34, contentW + 8, 28, ID_SLIDER_BASE + i);
            SendMessage(tb, TBM_SETRANGE, TRUE, MAKELPARAM(sliders[i].min, sliders[i].max));
            SendMessage(tb, TBM_SETPAGESIZE, 0, std::max(1, (sliders[i].max - sliders[i].min) / 20));
            sliderHwnds.push_back(tb);
        }

        /* temperature */
        createChild(L"STATIC", L"Color temperature:", 0, margin, tempTop + 4, 130, 20, 0);
        temperatureCombo = createChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
            margin + 140, tempTop, 220, 300, ID_TEMPERATURE_COMBO);
        for (int i = 0; i < temperatureCount; i++) {
            SendMessage(temperatureCombo, CB_ADDSTRING, 0, (LPARAM) temperatureNames[i]);
        }

        int by = clientH - 42;
        createChild(L"BUTTON", L"Reset gradient shape", BS_PUSHBUTTON | WS_TABSTOP, margin, by, 150, 28, ID_RESET_BUTTON);
        createChild(L"BUTTON", L"Close", BS_PUSHBUTTON | WS_TABSTOP, margin + contentW - 90, by, 90, 28, ID_CLOSE_BUTTON);

        fillProfileCombo(L"");
        syncFromConfig();
        ShowWindow(window, SW_SHOWNORMAL);
        SetForegroundWindow(window);
    }
}
