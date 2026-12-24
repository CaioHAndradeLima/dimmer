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

#include <Windows.h>
#include <Commctrl.h>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <algorithm>
#include <cwchar>

#include "Diagnostics.h"
#include "Monitor.h"
#include "Overlay.h"
#include "SettingsWindow.h"
#include "TrayMenu.h"
#include "Util.h"

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using OverlayPtr = std::shared_ptr<dimmer::Overlay>;
using Overlays = std::map<std::wstring, OverlayPtr>;
static Overlays overlays;
static std::vector<dimmer::Monitor> monitors;

static void updateOverlays(HINSTANCE instance) {
    monitors = dimmer::queryMonitors();

    Overlays old;
    std::swap(overlays, old);

    if (dimmer::isDimmerEnabled()) {
        for (auto monitor : monitors) {
            auto id = monitor.getId();
            auto it = old.find(monitor.getId());

            OverlayPtr overlay;
            if (it != old.end()) {
                overlay = it->second;
                overlay->update(monitor);
            }
            else {
                overlay = std::make_shared<dimmer::Overlay>(instance, monitor);
            }

            overlays[id] = overlay;
        }
    }
}

/* every dimmer version, old ones included, has a hidden tray window of this class */
static const wchar_t trayClass[] = L"DimmerTrayMenuClass";

struct OtherCopy {
    DWORD pid;
    std::wstring path;
};

static std::vector<OtherCopy> findOtherCopies() {
    std::vector<OtherCopy> result;
    HWND hwnd = nullptr;
    while ((hwnd = FindWindowEx(nullptr, hwnd, trayClass, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0 || pid == GetCurrentProcessId()) {
            continue;
        }
        bool seen = false;
        for (auto& c : result) seen = seen || c.pid == pid;
        if (!seen) {
            result.push_back({ pid, L"" });
        }
    }
    for (auto& c : result) {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, c.pid);
        if (process) {
            wchar_t buffer[MAX_PATH * 2] = {};
            DWORD size = MAX_PATH * 2;
            if (QueryFullProcessImageName(process, 0, buffer, &size)) {
                c.path.assign(buffer, size);
            }
            CloseHandle(process);
        }
    }
    return result;
}

/* stops other copies without letting them save: an old version saving its
config on exit is exactly what erases profiles. we keep everything they could
have changed, because dimmer saves every change the moment it is made. returns
the copies that could not be stopped (for example ones run as administrator). */
static std::vector<OtherCopy> closeOtherCopies(std::vector<OtherCopy>& closed) {
    std::vector<OtherCopy> failed;
    for (auto& c : findOtherCopies()) {
        HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, c.pid);
        if (process && TerminateProcess(process, 0)) {
            WaitForSingleObject(process, 3000);
            closed.push_back(c);
        }
        else {
            failed.push_back(c);
        }
        if (process) {
            CloseHandle(process);
        }
    }
    return failed;
}

static dimmer::TrayMenu* tray = nullptr;
static HINSTANCE appInstance = nullptr;
static std::vector<std::wstring> reported;

static void reportOtherCopies(const std::vector<OtherCopy>& closed, const std::vector<OtherCopy>& failed) {
    std::wstring text;
    for (auto& c : closed) {
        if (std::find(reported.begin(), reported.end(), c.path) != reported.end()) continue;
        reported.push_back(c.path);
        text += L"Closed another copy of dimmer: " + (c.path.empty() ? L"(unknown folder)" : c.path) + L"\n";
    }
    for (auto& c : failed) {
        std::wstring key = L"failed:" + c.path;
        if (std::find(reported.begin(), reported.end(), key) != reported.end()) continue;
        reported.push_back(key);
        text += L"Could not close another copy of dimmer (close it from its tray icon): " +
            (c.path.empty() ? L"(unknown folder)" : c.path) + L"\n";
    }
    if (!text.empty() && tray) {
        text += L"If it starts again, delete that file or remove it from startup.";
        tray->showMessage(L"Two copies of dimmer were running", text);
    }
}

/* an old version (before v0.7) does not look for other copies, so one started
after us (from startup or another folder) would run next to us. check now and then. */
static void watchOtherCopies() {
    if (findOtherCopies().empty()) {
        return;
    }
    std::vector<OtherCopy> closed;
    auto failed = closeOtherCopies(closed);
    for (auto& c : closed) {
        dimmer::writeLog(L"closed another copy of dimmer that started later: " + c.path);
    }
    if (!closed.empty()) {
        /* it may have saved its own (older) format over ours. saving puts ours
        back, and keeps what it wrote in the backups folder. then redraw. */
        dimmer::saveConfig();
        updateOverlays(appInstance);
        dimmer::invalidateAllOverlays();
    }
    reportOtherCopies(closed, failed);
}

static bool sameMonitors(const std::vector<dimmer::Monitor>& a, const std::vector<dimmer::Monitor>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); i++) {
        const RECT& r1 = a[i].info.rcMonitor;
        const RECT& r2 = b[i].info.rcMonitor;
        if (a[i].getId() != b[i].getId() || r1.left != r2.left || r1.top != r2.top ||
            r1.right != r2.right || r1.bottom != r2.bottom) {
            return false;
        }
    }
    return true;
}

/* windows can quietly drop or hide the dimming: sleep, a screen turning off and
on, a game changing resolution, a graphics driver reset, explorer restarting.
dimmer used to notice only some of these, and the screen went back to normal
while it kept running. this check puts everything back within two seconds. */
static void checkHealth();

static void CALLBACK healthCheck(HWND, UINT, UINT_PTR, DWORD) {
    dimmer::heartbeat();
    dimmer::guarded(L"the 2-second check", checkHealth);
}

static void checkHealth() {
    static int ticks = 0;
    ticks++;

    watchOtherCopies();

    auto now = dimmer::queryMonitors();
    if (!sameMonitors(now, monitors)) {
        std::wstring text = L"screens changed:";
        for (auto& m : now) {
            const RECT& r = m.info.rcMonitor;
            text += L" " + m.getName() + L" " + std::to_wstring(r.right - r.left) + L"x" + std::to_wstring(r.bottom - r.top);
        }
        dimmer::writeLog(text);
        updateOverlays(appInstance);
    }

    /* a lost drawing can not be detected, so draw again once a minute anyway */
    if (ticks % 30 == 0) {
        dimmer::invalidateAllOverlays();
    }

    for (auto& it : overlays) {
        it.second->repair();
    }
}

int CALLBACK wWinMain(HINSTANCE instance, HINSTANCE prev, LPWSTR args, int showType) {
    appInstance = instance;
    dimmer::installCrashHandlers();

    /* the newest start wins: it closes every other copy, whatever its version or
    folder, so an update always takes over. the startup mutex makes two copies
    started at the same moment take turns instead of closing each other. */
    HANDLE startup = CreateMutex(nullptr, FALSE, L"dimmer-startup");
    if (startup) {
        WaitForSingleObject(startup, 10000);
    }

    std::vector<OtherCopy> closed;
    auto failed = closeOtherCopies(closed);

    {
        wchar_t path[MAX_PATH * 2] = {};
        GetModuleFileName(nullptr, path, MAX_PATH * 2);
        dimmer::writeLog(std::wstring(L"started dimmer ") + dimmer::getVersion() + L" from " + path);
        for (auto& c : closed) dimmer::writeLog(L"closed another copy of dimmer: " + c.path);
        for (auto& c : failed) dimmer::writeLog(L"could not close another copy of dimmer: " + c.path);
        std::vector<DWORD> closedIds;
        for (auto& c : closed) closedIds.push_back(c.pid);
        dimmer::beginRun(closedIds);
        std::wstring screens = L"screens:";
        for (auto& m : dimmer::queryMonitors()) {
            const RECT& r = m.info.rcMonitor;
            screens += L" " + m.getName() + L" " + std::to_wstring(r.right - r.left) + L"x" + std::to_wstring(r.bottom - r.top);
        }
        dimmer::writeLog(screens);
    }

    /* v0.7 copies quit when this one exists */
    CreateMutex(nullptr, FALSE, L"dimmer-single-instance");

    InitCommonControlsEx(nullptr);

    dimmer::loadConfig();

    dimmer::TrayMenu trayMenu(instance, [instance]() {
        dimmer::guarded(L"updating the dimming", [instance]() { updateOverlays(instance); });
    });
    tray = &trayMenu;

    if (startup) {
        ReleaseMutex(startup);
    }

    reportOtherCopies(closed, failed);
    std::wstring recovery = dimmer::takeConfigRecoveryMessage();
    if (!recovery.empty()) {
        dimmer::writeLog(recovery);
        trayMenu.showMessage(L"dimmer settings restored from a backup", recovery);
    }
    SetTimer(nullptr, 0, 2000, healthCheck);

    /* used by the automated tests, to check that crashes and hangs get reported */
    if (args && wcsstr(args, L"--test-crash")) {
        SetTimer(nullptr, 0, 3000, [](HWND, UINT, UINT_PTR, DWORD) {
            volatile int* nothing = nullptr;
            *nothing = 1;
        });
    }
    if (args && wcsstr(args, L"--test-hang")) {
        SetTimer(nullptr, 0, 3000, [](HWND, UINT, UINT_PTR id, DWORD) {
            KillTimer(nullptr, id);
            Sleep(45000);
        });
    }

    trayMenu.setPopupMenuChangedCallback([](bool visible) {
        for (auto overlay : overlays) {
            if (visible) {
                overlay.second->killTimer();
            }
            else {
                overlay.second->startTimer();
            }
        }
    });

    MSG msg = {};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        if (!dimmer::handleSettingsWindowMessage(&msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    dimmer::saveConfig();
    dimmer::endRun(L"exit chosen from the tray menu");

    monitors.clear();
    overlays.clear();

    return 0;
}

