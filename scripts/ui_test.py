"""End-to-end test of the layout & profiles window. Windows only: drives a real
dimmer.exe with real mouse and keyboard input. Used by CI.

    pip install pillow
    python scripts/ui_test.py path\\to\\dimmer.exe [screenshot dir]

Uses a temporary APPDATA, so your own config is not touched.
"""
import ctypes as C
import json
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes as W

u = C.WinDLL("user32", use_last_error=True)
LRESULT = C.c_ssize_t
u.FindWindowW.restype = W.HWND
u.FindWindowExW.restype = W.HWND
u.FindWindowExW.argtypes = [W.HWND, W.HWND, W.LPCWSTR, W.LPCWSTR]
u.GetForegroundWindow.restype = W.HWND
u.SendMessageW.restype = LRESULT
u.SendMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, C.c_void_p]
u.PostMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
u.GetWindowRect.argtypes = [W.HWND, C.POINTER(W.RECT)]
u.IsWindowEnabled.argtypes = [W.HWND]

EXE = os.path.abspath(sys.argv[1])
SHOTS = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else None
WM_TRAYICON = 0x400 + 2000
failures = []


class KEYBDINPUT(C.Structure):
    _fields_ = [("vk", W.WORD), ("scan", W.WORD), ("flags", W.DWORD), ("time", W.DWORD), ("extra", C.c_size_t)]


class MOUSEINPUT(C.Structure):
    _fields_ = [("dx", W.LONG), ("dy", W.LONG), ("data", W.DWORD), ("flags", W.DWORD), ("time", W.DWORD), ("extra", C.c_size_t)]


class INPUTUNION(C.Union):
    _fields_ = [("ki", KEYBDINPUT), ("mi", MOUSEINPUT)]


class INPUT(C.Structure):
    _fields_ = [("type", W.DWORD), ("u", INPUTUNION)]


def send(i):
    u.SendInput(1, C.byref(i), C.sizeof(i))


def key(vk=0, scan=0, flags=0):
    for up in (0, 2):
        send(INPUT(1, INPUTUNION(ki=KEYBDINPUT(vk, scan, flags | up, 0, 0))))
        time.sleep(0.015)


def type_text(text):
    for ch in text:
        key(scan=ord(ch), flags=4)
    time.sleep(0.2)


def click(x, y):
    u.SetCursorPos(x, y)
    time.sleep(0.1)
    for flag in (2, 4):
        send(INPUT(0, INPUTUNION(mi=MOUSEINPUT(0, 0, 0, flag, 0, 0))))
        time.sleep(0.05)
    time.sleep(0.4)


def drag(x0, y0, x1, y1):
    u.SetCursorPos(x0, y0)
    time.sleep(0.1)
    send(INPUT(0, INPUTUNION(mi=MOUSEINPUT(0, 0, 0, 2, 0, 0))))
    for i in range(1, 11):
        u.SetCursorPos(x0 + (x1 - x0) * i // 10, y0 + (y1 - y0) * i // 10)
        time.sleep(0.03)
    send(INPUT(0, INPUTUNION(mi=MOUSEINPUT(0, 0, 0, 4, 0, 0))))
    time.sleep(0.3)


def rect(h):
    r = W.RECT()
    u.GetWindowRect(h, C.byref(r))
    return r


def click_window(h):
    r = rect(h)
    click((r.left + r.right) // 2, (r.top + r.bottom) // 2)


def text_of(h):
    buf = C.create_unicode_buffer(512)
    u.SendMessageW(h, 0x000D, 512, buf)
    return buf.value


def wait(fn, seconds=5):
    end = time.time() + seconds
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.1)
    return None


def check(ok, what):
    print(("PASS  " if ok else "FAIL  ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def shot(name):
    if SHOTS:
        from PIL import ImageGrab
        os.makedirs(SHOTS, exist_ok=True)
        ImageGrab.grab(include_layered_windows=True).save(os.path.join(SHOTS, name + ".png"))


def run(poll):
    tag = "dim popups ON" if poll else "dim popups OFF"
    print("--- " + tag, flush=True)
    appdata = tempfile.mkdtemp()
    cfg = os.path.join(appdata, "dimmer", "config.json")
    os.makedirs(os.path.dirname(cfg))
    with open(cfg, "w") as f:
        # "Old" is a profile in the format from before layers
        json.dump({
            "general": {"pollingEnabled": poll, "globalEnabled": True},
            "profiles": {"Old": {"dim": 0.4, "edgeDarkness": 0.8, "highlight": {
                "enabled": True, "light": 1.0, "x": 0.1, "y": 0.2, "width": 0.3, "height": 0.4}}},
        }, f)

    def config():
        with open(cfg, encoding="utf-8") as f:
            return json.load(f)

    def profiles():
        return config().get("profiles", {})

    proc = subprocess.Popen([EXE], env=dict(os.environ, APPDATA=appdata))
    try:
        tray = wait(lambda: u.FindWindowW("DimmerTrayMenuClass", None))
        time.sleep(1)
        # tray click, then: first monitor > "layout & profiles..."
        u.PostMessageW(tray, WM_TRAYICON, 0, 0x0202)
        time.sleep(1)
        for vk in (0x28, 0x27, 0x0D):
            u.PostMessageW(tray, 0x100, vk, 0)
            time.sleep(0.4)
        win = wait(lambda: u.FindWindowW("DimmerSettingsClass", None))
        if not check(bool(win), tag + ": layout window opens"):
            shot("no-window-%d" % poll)
            return
        time.sleep(1)
        check(u.FindWindowW("DimmerSettingsClass", None) == win, tag + ": layout window stays open")

        combo = u.FindWindowExW(win, None, "ComboBox", None)
        edit = u.FindWindowExW(combo, None, "Edit", None)

        def button(name):
            return u.FindWindowExW(win, None, "Button", name)

        click_window(edit)
        check(u.GetForegroundWindow() == win, tag + ": window keeps the keyboard focus")
        type_text("GTA VI")
        shot("typed-%d" % poll)
        check(text_of(edit) == "GTA VI", tag + ": can type a profile name (got %r)" % text_of(edit))
        click_window(button("Save"))
        check("GTA VI" in profiles(), tag + ": Save stores the profile")

        r = rect(combo)
        click(r.right - 8, (r.top + r.bottom) // 2)
        time.sleep(0.5)
        check(u.SendMessageW(combo, 0x0157, 0, None) == 1, tag + ": profile list stays open")
        shot("dropdown-%d" % poll)
        key(0x1B)
        if not button("Export..."):
            check(False, tag + ": has Export/Import buttons")
            return

        def find_dialog():
            """dimmer's own visible dialog; other processes have hidden ones"""
            h = None
            while True:
                h = u.FindWindowExW(None, h, "#32770", None)
                if not h:
                    return None
                pid = W.DWORD()
                u.GetWindowThreadProcessId(W.HWND(h), C.byref(pid))
                if pid.value == proc.pid and u.IsWindowVisible(W.HWND(h)):
                    return h

        def dialog():
            return wait(find_dialog)

        def no_dialog():
            return wait(lambda: not find_dialog())

        def file_dialog(path):
            check(bool(dialog()), tag + ": file dialog opens")
            time.sleep(1.5)
            type_text(path)
            key(0x0D)
            time.sleep(1.5)

        def settled():
            time.sleep(0.5)
            if find_dialog():
                key(0x0D)
            check(bool(no_dialog()), tag + ": dialogs closed")

        saved = profiles()["GTA VI"]
        out = os.path.join(appdata, "shared.json")
        click_window(button("Export..."))
        file_dialog(out)
        settled()
        check(os.path.exists(out), tag + ": Export writes a file")

        click_window(button("Delete"))
        dialog()
        time.sleep(0.5)
        key(ord("Y"))
        time.sleep(0.5)
        check("GTA VI" not in profiles(), tag + ": Delete removes the profile")
        check(not u.IsWindowEnabled(button("Restore")), tag + ": Restore is disabled with nothing picked")

        click_window(button("Import..."))
        file_dialog(out)
        settled()
        check(profiles().get("GTA VI") == saved, tag + ": Import brings the same profile back")

        # change something (brightness slider), then restore
        slider = u.FindWindowExW(win, None, "msctls_trackbar32", None)
        r = rect(slider)
        click(r.left + 30, (r.top + r.bottom) // 2)
        monitor = next(iter(config()["monitors"].values()))
        check(abs(monitor["layers"][0]["dim"] - saved["layers"][0]["dim"]) > 0.01, tag + ": slider changes the layout")
        click_window(button("Restore"))
        monitor = next(iter(config()["monitors"].values()))
        check(abs(monitor["layers"][0]["dim"] - saved["layers"][0]["dim"]) < 0.001, tag + ": Restore applies the profile")

        # an old profile was converted to layers
        old = profiles()["Old"].get("layers", [])
        check(len(old) == 2 and abs(old[0]["dim"] - 0.4) < 0.001 and abs(old[0]["edgeDarkness"] - 0.8) < 0.001
              and old[1]["dim"] == 0 and abs(old[1]["y"] - 0.4) < 0.001,
              tag + ": profile from an older version is converted")

        # layers
        from PIL import ImageGrab
        sw, sh = u.GetSystemMetrics(0), u.GetSystemMetrics(1)

        def light(x, y):
            time.sleep(0.4)
            return sum(ImageGrab.grab(include_layered_windows=True).getpixel((x, y))[:3])

        def layers():
            return next(iter(config()["monitors"].values()))["layers"]

        def picker():
            return u.FindWindowW("DimmerAreaPickerClass", None)

        def area_is(layer, l, t, r, b):
            got = [layer["x"] * sw, layer["y"] * sh, (layer["x"] + layer["width"]) * sw, (layer["y"] + layer["height"]) * sh]
            ok = all(abs(a - b) <= 1.5 for a, b in zip(got, (l, t, r, b)))
            if not ok:
                print("      area is", got, "expected", (l, t, r, b))
            return ok

        inside, outside = (60, sh - 12), (int(sw * 0.3), sh - 12)  # both on the taskbar
        before = light(*inside), light(*outside)

        click_window(button("Add area..."))
        check(bool(wait(picker)), tag + ": Add area opens the picker")
        time.sleep(0.5)
        key(0x1B)
        time.sleep(0.5)
        check(not picker() and len(layers()) == 1, tag + ": Esc cancels the picker")

        click_window(button("Add area..."))
        wait(picker)
        time.sleep(0.5)
        drag(100, sh - 200, 220, sh - 60)
        shot("picker-%d" % poll)
        drag(160, sh - 130, 80, sh - 90)           # move by (-80, +40)
        drag(140 - 1, sh - 90, 200 - 1, sh - 90)   # right edge: +60
        key(0x0D)
        time.sleep(0.7)
        check(not picker() and bool(u.IsWindowVisible(W.HWND(win))), tag + ": Enter accepts and returns to the window")
        ok = len(layers()) == 2
        check(ok and area_is(layers()[1], 20, sh - 160, 200, sh - 20), tag + ": area was drawn, moved and resized")

        # adjust it again: bottom edge down to the end of the screen
        click_window(button("Change area..."))
        wait(picker)
        time.sleep(0.5)
        drag(110, sh - 20 - 1, 110, sh - 1)
        key(0x0D)
        time.sleep(0.7)
        check(area_is(layers()[1], 20, sh - 160, 200, sh), tag + ": Change area adjusts the same layer")

        after = light(*inside), light(*outside)
        print("      light inside/outside: before %s, after %s" % (before, after))
        check(after[0] > before[0] * 1.2, tag + ": the layer is bright inside its area")
        check(abs(after[1] - before[1]) <= 12, tag + ": the rest did not change")

        name = u.FindWindowExW(win, None, "Edit", None)
        click_window(name)
        key(0x23)
        for _ in range(20):
            key(0x08)
        type_text("Mini map")
        check(layers()[1]["name"] == "Mini map", tag + ": layer can be renamed (got %r)" % layers()[1]["name"])

        # a second layer on top, darker, with the same area
        click_window(button("Duplicate"))
        r = rect(slider)
        click(r.left + 30, (r.top + r.bottom) // 2)
        click(r.left + 30, (r.top + r.bottom) // 2)
        check(len(layers()) == 3 and layers()[2]["dim"] > 0 and layers()[1]["dim"] == 0,
              tag + ": sliders only change the selected layer")
        dark = light(*inside)
        check(dark < after[0] * 0.95, tag + ": the top layer wins")
        click_window(button("Move down"))
        check(layers()[2]["name"] == "Mini map" and light(*inside) > dark, tag + ": Move down changes the order")
        click_window(button("Move up"))
        click_window(button("Visible"))
        check(layers()[2]["visible"] is False and light(*inside) > dark, tag + ": a hidden layer has no effect")
        shot("layers-%d" % poll)

        # the profile stores the whole set of layers
        click_window(edit)
        key(0x23)
        type_text(" map")
        key(0x0D)
        full = layers()
        check(profiles().get("GTA VI map", {}).get("layers") == full and len(profiles()["GTA VI"]["layers"]) == 1,
              tag + ": profile saves all the layers")

        def tray_profile(index):
            u.PostMessageW(tray, WM_TRAYICON, 0, 0x0202)
            time.sleep(1)
            for vk in [0x28, 0x27, 0x28, 0x27] + [0x28] * index + [0x0D]:
                u.PostMessageW(tray, 0x100, vk, 0)
                time.sleep(0.3)
            time.sleep(0.7)

        tray_profile(0)
        check(layers() == profiles()["GTA VI"]["layers"], tag + ": tray switch to the other profile removes the layers")
        tray_profile(1)
        check(layers() == full, tag + ": tray switch back brings all the layers back")

        click_window(edit)
        click_window(button("Restore"))
        lb = u.FindWindowExW(win, None, "ListBox", None)
        r = rect(lb)
        click(r.left + 40, r.top + 8)
        click_window(button("Delete layer"))
        dialog()
        time.sleep(0.5)
        key(ord("Y"))
        time.sleep(0.5)
        check(len(layers()) == 2, tag + ": Delete layer removes it")

        # a broken file must be refused, not crash
        bad = os.path.join(appdata, "bad.json")
        with open(bad, "w") as f:
            f.write('{"profiles": {"x": {"dim": "oops"}}}')
        click_window(button("Import..."))
        file_dialog(bad)
        settled()
        check(proc.poll() is None and "x" not in profiles(), tag + ": a broken file is refused")
        shot("final-%d" % poll)
    finally:
        proc.kill()
        proc.wait()


for mode in (False, True):
    run(mode)
print("\n%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
