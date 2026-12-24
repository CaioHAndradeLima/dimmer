#include "SettingsWindow.h"
#include "TrayMenu.h"
#include "Diagnostics.h"
#include "AreaPicker.h"
#include "Overlay.h"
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
#define ID_LAYER_LIST 110
#define ID_LAYER_ADD 111
#define ID_LAYER_DUPLICATE 112
#define ID_LAYER_DELETE 113
#define ID_LAYER_UP 114
#define ID_LAYER_DOWN 115
#define ID_LAYER_NAME 116
#define ID_LAYER_VISIBLE 117
#define ID_LAYER_AREA 118
#define ID_SLIDER_BASE 200

/* one row per slider: label + trackbar. slider positions are ints; get/set map
them to and from the layer's floats. */
struct SliderDef {
    const wchar_t* name;
    const wchar_t* hint;
    int min, max;
    int (*get)(const Layer&);
    void (*set)(Layer&, int);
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
static HWND layerList = nullptr;
static HWND layerTitle = nullptr;
static HWND layerName = nullptr;
static size_t selected = 0;   /* index into layout.layers, 0 = whole screen */
static bool syncing = false;  /* true while we fill controls, so they don't write back */
static HWND lastFocus = nullptr; /* control to return to when the window is re-activated */

/* falloff exponent <-> slider: 100 = darkens very fast (0.25), 0 = very slow (4.0) */
static float sliderToFalloff(int pos) { return std::pow(2.0f, (50 - pos) / 25.0f); }
static int falloffToSlider(float f) { return (int) std::lround(50 - 25.0f * std::log2(std::max(0.01f, f))); }
static int pct(float f) { return (int) std::lround(f * 100.0f); }
static std::wstring percentText(int v) { return std::to_wstring(v) + L"%"; }

static const SliderDef sliders[] = {
    { L"Brightness", L"dims the whole layer evenly", 6, 100,
      [](const Layer& l) { return 100 - pct(l.dim); },
      [](Layer& l, int v) { l.dim = (100 - v) / 100.0f; },
      percentText },
    { L"Edge darkness (gradient)", L"extra darkness toward the layer's edges. 0% = gradient off", 0, 100,
      [](const Layer& l) { return pct(l.edgeDarkness); },
      [](Layer& l, int v) { l.edgeDarkness = v / 100.0f; },
      percentText },
    { L"Clear center size", L"100% = reaches the closest edges of the layer", 0, 300,
      [](const Layer& l) { return pct(l.clearRadius); },
      [](Layer& l, int v) { l.clearRadius = v / 100.0f; },
      percentText },
    { L"Gradient width", L"how far the fade stretches (small = hard edge)", 1, 300,
      [](const Layer& l) { return pct(l.gradientWidth); },
      [](Layer& l, int v) { l.gradientWidth = v / 100.0f; },
      percentText },
    { L"How fast it gets dark", L"left = stays light longer, right = darkens quickly", 0, 100,
      [](const Layer& l) { return falloffToSlider(l.falloff); },
      [](Layer& l, int v) { l.falloff = sliderToFalloff(v); },
      [](int v) {
          wchar_t buf[64];
          swprintf(buf, 64, L"%d  (curve ^%.2f)", v, sliderToFalloff(v));
          return std::wstring(buf);
      } },
    { L"Gradient roundness", L"0% = square / rectangle, 100% = circle / ellipse", 0, 100,
      [](const Layer& l) { return pct(l.roundness); },
      [](Layer& l, int v) { l.roundness = v / 100.0f; },
      percentText },
    { L"Gradient stretch", L"0% = true circle, 100% = stretched to the layer's shape", 0, 100,
      [](const Layer& l) { return pct(l.stretch); },
      [](Layer& l, int v) { l.stretch = v / 100.0f; },
      percentText },

    /* only for layers with an area, i.e. not the whole-screen one */
    { L"Area corners", L"0% = square corners, 100% = circle (if width and height match)", 0, 100,
      [](const Layer& l) { return pct(l.corners); },
      [](Layer& l, int v) { l.corners = v / 100.0f; },
      percentText },
    { L"Area soft edge", L"how gradually the area blends into what is around it", 0, 60,
      [](const Layer& l) { return (int) std::lround(l.softness * 200.0f); },
      [](Layer& l, int v) { l.softness = v / 200.0f; },
      [](int v) { return std::to_wstring(v / 2) + (v % 2 ? L".5%" : L"%"); } },
};
constexpr int areaSlidersFrom = 7;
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

static void fillLayerList(const Layout& layout) {
    SendMessage(layerList, WM_SETREDRAW, FALSE, 0);
    SendMessage(layerList, LB_RESETCONTENT, 0, 0);
    /* top layer first, the whole screen last */
    for (size_t i = layout.layers.size(); i-- > 0;) {
        std::wstring text = layout.layers[i].name;
        if (text.empty()) text = L"(no name)";
        if (!layout.layers[i].visible) text += L"  (hidden)";
        SendMessage(layerList, LB_ADDSTRING, 0, (LPARAM) text.c_str());
    }
    SendMessage(layerList, LB_SETCURSEL, layout.layers.size() - 1 - selected, 0);
    SendMessage(layerList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(layerList, nullptr, TRUE);
}

static void syncFromConfig() {
    if (!current || !window) return;
    syncing = true;

    std::wstring title = L"Layout for " + current->getName();
    SetWindowText(titleLabel, title.c_str());

    Layout layout = getMonitorLayout(*current);
    if (selected >= layout.layers.size()) selected = 0;
    const Layer& layer = layout.layers[selected];
    const bool hasArea = selected > 0;

    fillLayerList(layout);
    SetWindowText(layerTitle, (L"Settings for layer: " + layer.name).c_str());
    if (getText(layerName) != layer.name) { /* keeps the caret while typing */
        SetWindowText(layerName, layer.name.c_str());
    }
    SendMessage(GetDlgItem(window, ID_LAYER_VISIBLE), BM_SETCHECK, layer.visible ? BST_CHECKED : BST_UNCHECKED, 0);

    auto enable = [](int id, bool on) { EnableWindow(GetDlgItem(window, id), on); };
    enable(ID_LAYER_AREA, hasArea);
    enable(ID_LAYER_DELETE, hasArea);
    enable(ID_LAYER_UP, hasArea && selected + 1 < layout.layers.size());
    enable(ID_LAYER_DOWN, selected > 1);
    enable(ID_LAYER_DUPLICATE, hasArea && layout.layers.size() < maxLayers);
    enable(ID_LAYER_ADD, layout.layers.size() < maxLayers);

    for (int i = 0; i < sliderCount; i++) {
        SendMessage(sliderHwnds[i], TBM_SETPOS, TRUE, sliders[i].get(layer));
        updateLabel(i);
        EnableWindow(sliderHwnds[i], i < areaSlidersFrom || hasArea);
        EnableWindow(labelHwnds[i], i < areaSlidersFrom || hasArea);
    }

    int tempIndex = 0;
    for (int i = 0; i < temperatureCount; i++) {
        if (temperatures[i] == layout.temperature) tempIndex = i;
    }
    SendMessage(temperatureCombo, CB_SETCURSEL, tempIndex, 0);

    updateProfileStatus();
    syncing = false;
}

static void applyLayout(const Layout& layout) {
    setMonitorLayout(*current, layout);
    syncFromConfig();
    notifyChanged();
}

/* shows the area picker with the dimming off and this window out of the way */
static bool runPicker(Layer& layer, bool adjust) {
    const Monitor monitor = *current;
    ShowWindow(window, SW_HIDE);
    setDimmingPaused(true);
    notifyChanged();
    const bool picked = pickArea(GetModuleHandle(nullptr), monitor, layer, adjust);
    setDimmingPaused(false);
    notifyChanged();
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    return picked;
}

static void onAddLayer() {
    Layer layer;
    if (!runPicker(layer, false)) return;
    Layout layout = getMonitorLayout(*current);
    if (layout.layers.size() >= maxLayers) return;

    /* first free "Area n" */
    for (int n = 1; layer.name.empty(); n++) {
        std::wstring name = L"Area " + std::to_wstring(n);
        if (std::none_of(layout.layers.begin(), layout.layers.end(),
            [&](const Layer& l) { return l.name == name; })) layer.name = name;
    }
    layout.layers.push_back(layer);
    selected = layout.layers.size() - 1;
    applyLayout(layout);
}

static void onChangeArea() {
    if (selected == 0) return;
    Layer picked = getMonitorLayout(*current).layers[selected];
    if (!runPicker(picked, true)) return;
    /* read again: a profile may have been restored from the tray meanwhile */
    Layout layout = getMonitorLayout(*current);
    if (selected == 0 || selected >= layout.layers.size()) return;
    Layer& layer = layout.layers[selected];
    layer.x = picked.x;
    layer.y = picked.y;
    layer.width = picked.width;
    layer.height = picked.height;
    applyLayout(layout);
}

static void onDuplicateLayer() {
    Layout layout = getMonitorLayout(*current);
    if (selected == 0 || layout.layers.size() >= maxLayers) return;
    Layer copy = layout.layers[selected];
    copy.name = copy.name.substr(0, 90) + L" copy";
    layout.layers.insert(layout.layers.begin() + selected + 1, copy);
    selected++;
    applyLayout(layout);
}

static void onDeleteLayer() {
    Layout layout = getMonitorLayout(*current);
    if (selected == 0) return;
    std::wstring q = L"Delete the layer \"" + layout.layers[selected].name + L"\"?";
    if (MessageBox(window, q.c_str(), L"Delete layer", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    layout = getMonitorLayout(*current);
    if (selected == 0 || selected >= layout.layers.size()) return;
    layout.layers.erase(layout.layers.begin() + selected);
    selected--;
    applyLayout(layout);
}

static void onMoveLayer(int direction) {
    Layout layout = getMonitorLayout(*current);
    const size_t other = selected + direction;
    if (selected == 0 || other == 0 || other >= layout.layers.size()) return;
    std::swap(layout.layers[selected], layout.layers[other]);
    selected = other;
    applyLayout(layout);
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

static bool chooseFile(bool save, std::wstring& filename, const std::wstring& folder = L"") {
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
    ofn.lpstrFilter = L"dimmer profiles (*.json)\0*.json\0all files\0*.*\0";
    ofn.lpstrFile = buffer;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrDefExt = L"json";
    ofn.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
    ofn.Flags = OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST |
        (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileName(&ofn) : GetOpenFileName(&ofn))) {
        return false;
    }
    filename = buffer;
    return true;
}

#define MENU_EXPORT_ONE 1
#define MENU_EXPORT_ALL 2
#define MENU_IMPORT_BACKUP 3
#define MENU_OPEN_BACKUPS 4

static void exportTo(const std::vector<std::wstring>& names, std::wstring suggested) {
    std::wstring filename = suggested;
    if (!chooseFile(true, filename)) {
        return;
    }
    if (!exportProfiles(names, filename)) {
        MessageBox(window, L"The file could not be written.", L"Export profiles", MB_ICONERROR);
        return;
    }
    std::wstring text = L"Saved " + std::to_wstring(names.size()) +
        (names.size() == 1 ? L" profile to:\n" : L" profiles to:\n") + filename +
        L"\n\nUse Import... to load it again, on this PC or another one.";
    MessageBox(window, text.c_str(), L"Export profiles", MB_ICONINFORMATION);
}

static void importFrom(const std::wstring& filename) {
    std::map<std::wstring, Layout> incoming;
    if (!readProfilesFile(filename, incoming)) {
        MessageBox(window, L"That file has no valid dimmer profiles in it.", L"Import profiles", MB_ICONERROR);
        return;
    }

    bool replace = false;
    auto conflicts = conflictingProfiles(incoming);
    if (!conflicts.empty()) {
        std::wstring q = L"These profiles already exist with different settings:\n";
        for (auto& name : conflicts) {
            q += L"    " + name + L"\n";
        }
        q += L"\nYes = replace them with the ones from the file\n"
             L"No = keep both (the imported ones get a number, like \"" + conflicts[0] + L" (2)\")";
        int answer = MessageBox(window, q.c_str(), L"Import profiles", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDCANCEL) {
            return;
        }
        replace = (answer == IDYES);
    }

    auto names = addProfiles(incoming, replace);
    fillProfileCombo(names[0]);
    updateProfileStatus();
    std::wstring text = L"Imported:";
    for (auto& name : names) {
        text += L"\n    " + name;
    }
    text += L"\n\nPick one in the list and press Restore to apply it.";
    MessageBox(window, text.c_str(), L"Import profiles", MB_ICONINFORMATION);
}

/* the Export... button opens a small menu: this profile, all profiles, backups */
static void onExportProfile() {
    const std::wstring name = getText(profileCombo);
    Layout layout;
    const bool haveOne = !name.empty() && getProfile(name, layout);
    const auto all = listProfiles();

    HMENU menu = CreatePopupMenu();
    std::wstring one = haveOne ? L"Export \"" + name + L"\"..." : L"Export this profile... (pick a saved profile first)";
    AppendMenu(menu, haveOne ? 0 : MF_GRAYED, MENU_EXPORT_ONE, one.c_str());
    std::wstring every = L"Export all profiles (" + std::to_wstring(all.size()) + L")...";
    AppendMenu(menu, all.empty() ? MF_GRAYED : 0, MENU_EXPORT_ALL, every.c_str());
    AppendMenu(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenu(menu, 0, MENU_IMPORT_BACKUP, L"Get profiles back from an automatic backup...");
    AppendMenu(menu, 0, MENU_OPEN_BACKUPS, L"Open the backups folder");

    RECT rc = {};
    GetWindowRect(GetDlgItem(window, ID_PROFILE_EXPORT), &rc);
    int id = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN, rc.right, rc.bottom, window, nullptr);
    DestroyMenu(menu);

    if (id == MENU_EXPORT_ONE) {
        exportTo({ name }, name);
    }
    else if (id == MENU_EXPORT_ALL) {
        exportTo(all, L"dimmer profiles");
    }
    else if (id == MENU_IMPORT_BACKUP) {
        std::wstring filename;
        if (chooseFile(false, filename, getBackupDirectory())) {
            importFrom(filename);
        }
    }
    else if (id == MENU_OPEN_BACKUPS) {
        ShellExecute(window, L"open", getBackupDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

static void onImportProfile() {
    std::wstring filename;
    if (chooseFile(false, filename)) {
        importFrom(filename);
    }
}

static LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    LRESULT result = 0;
    bool handled = false;
    guarded(L"the layout & profiles window", [&]() {
        result = handleMessage(hwnd, msg, wParam, lParam);
        handled = true;
    });
    return handled ? result : DefWindowProc(hwnd, msg, wParam, lParam);
}

static LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_HSCROLL: {
            HWND source = (HWND) lParam;
            for (int i = 0; i < sliderCount; i++) {
                if (sliderHwnds[i] == source && current) {
                    Layout layout = getMonitorLayout(*current);
                    if (selected >= layout.layers.size()) return 0;
                    sliders[i].set(layout.layers[selected], (int) SendMessage(source, TBM_GETPOS, 0, 0));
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
                case ID_LAYER_LIST:
                    if (code == LBN_SELCHANGE) {
                        const int row = (int) SendMessage(layerList, LB_GETCURSEL, 0, 0);
                        const int count = (int) SendMessage(layerList, LB_GETCOUNT, 0, 0);
                        if (row >= 0) {
                            selected = count - 1 - row;
                            syncFromConfig();
                        }
                    }
                    else if (code == LBN_DBLCLK) {
                        onChangeArea();
                    }
                    return 0;
                case ID_LAYER_ADD: onAddLayer(); return 0;
                case ID_LAYER_AREA: onChangeArea(); return 0;
                case ID_LAYER_DUPLICATE: onDuplicateLayer(); return 0;
                case ID_LAYER_DELETE: onDeleteLayer(); return 0;
                case ID_LAYER_UP: onMoveLayer(1); return 0;
                case ID_LAYER_DOWN: onMoveLayer(-1); return 0;
                case ID_LAYER_NAME:
                case ID_LAYER_VISIBLE: {
                    if (syncing || (id == ID_LAYER_NAME && code != EN_CHANGE)) return 0;
                    Layout layout = getMonitorLayout(*current);
                    if (selected >= layout.layers.size()) return 0;
                    Layer& layer = layout.layers[selected];
                    if (id == ID_LAYER_NAME) {
                        layer.name = getText(layerName);
                    }
                    else {
                        layer.visible = SendMessage((HWND) lParam, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    }
                    applyLayout(layout);
                    return 0;
                }
                case ID_RESET_BUTTON: {
                    /* reset the selected layer's gradient shape, keep everything else */
                    Layout layout = getMonitorLayout(*current);
                    if (selected >= layout.layers.size()) return 0;
                    Layer& layer = layout.layers[selected];
                    const Layer d;
                    layer.clearRadius = d.clearRadius;
                    layer.gradientWidth = d.gradientWidth;
                    layer.falloff = d.falloff;
                    layer.roundness = d.roundness;
                    layer.stretch = d.stretch;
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
            selected = 0;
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
        if (isPickingArea()) return; /* busy: the window comes back when the picker closes */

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
        const int rowH = 62;
        const int slidersTop = 108;
        const int columnGap = 32;
        const int column2 = margin + contentW + columnGap;
        const int clientH = slidersTop + rowH * sliderCount + 12;

        RECT rc = { 0, 0, column2 + contentW + margin, clientH };
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_TOPMOST);

        /* open near the bottom-right of the primary work area (close to the tray) */
        RECT work = {};
        SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;

        window = CreateWindowEx(
            WS_EX_TOPMOST, className, (std::wstring(L"dimmer ") + getVersion() + L" - layout & profiles").c_str(), style,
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

        /* layers */
        createChild(L"STATIC", L"Layers (the top one wins where they overlap)", 0, margin, 146, contentW, 20, 0, boldFont);
        layerList = createChild(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_BORDER | WS_VSCROLL | WS_TABSTOP,
            margin, 170, 330, 220, ID_LAYER_LIST);
        const struct { const wchar_t* text; int id; } layerButtons[] = {
            { L"Add area...", ID_LAYER_ADD },
            { L"Duplicate", ID_LAYER_DUPLICATE },
            { L"Delete layer", ID_LAYER_DELETE },
            { L"Move up", ID_LAYER_UP },
            { L"Move down", ID_LAYER_DOWN },
        };
        int buttonY = 170;
        for (auto& b : layerButtons) {
            createChild(L"BUTTON", b.text, BS_PUSHBUTTON | WS_TABSTOP, margin + 340, buttonY, 120, 28, b.id);
            buttonY += 34;
        }
        createChild(L"STATIC",
            L"Add area lets you draw a part of the screen, like a screenshot. Inside it, the "
            L"layer's own settings replace the ones below. Profiles save all the layers.",
            0, margin, 400, contentW, 52, 0);
        createChild(L"STATIC", L"", SS_ETCHEDHORZ, margin, 462, contentW, 2, 0);

        /* temperature: a monitor-wide setting, windows can't apply it to a part of it */
        createChild(L"STATIC", L"Color temperature:", 0, margin, 480, 130, 20, 0);
        temperatureCombo = createChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
            margin + 140, 476, 220, 300, ID_TEMPERATURE_COMBO);
        for (int i = 0; i < temperatureCount; i++) {
            SendMessage(temperatureCombo, CB_ADDSTRING, 0, (LPARAM) temperatureNames[i]);
        }
        createChild(L"STATIC", L"(applies to the whole monitor, not to one layer)", 0, margin + 140, 506, 320, 20, 0);

        /* selected layer (second column) */
        layerTitle = createChild(L"STATIC", L"", SS_ENDELLIPSIS | SS_NOPREFIX, column2, 12, contentW, 20, 0, boldFont);
        createChild(L"STATIC", L"Name:", 0, column2, 44, 50, 20, 0);
        syncing = true; /* creating the edit box already sends change messages */
        layerName = createChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, column2 + 52, 41, 200, 24, ID_LAYER_NAME);
        SendMessage(layerName, EM_LIMITTEXT, 100, 0);
        createChild(L"BUTTON", L"Visible", BS_AUTOCHECKBOX | WS_TABSTOP, column2 + 266, 42, 70, 22, ID_LAYER_VISIBLE);
        createChild(L"BUTTON", L"Change area...", BS_PUSHBUTTON | WS_TABSTOP, column2 + 340, 40, 120, 26, ID_LAYER_AREA);
        createChild(L"STATIC", L"", SS_ETCHEDHORZ, column2, 92, contentW, 2, 0);

        /* sliders */
        for (int i = 0; i < sliderCount; i++) {
            int y = slidersTop + i * rowH;
            labelHwnds.push_back(createChild(L"STATIC", L"", 0, column2, y, contentW, 34, 0));
            HWND tb = createChild(TRACKBAR_CLASS, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
                column2 - 4, y + 32, contentW + 8, 26, ID_SLIDER_BASE + i);
            SendMessage(tb, TBM_SETRANGE, TRUE, MAKELPARAM(sliders[i].min, sliders[i].max));
            SendMessage(tb, TBM_SETPAGESIZE, 0, std::max(1, (sliders[i].max - sliders[i].min) / 20));
            sliderHwnds.push_back(tb);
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
