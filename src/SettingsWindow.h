#pragma once

#include <Windows.h>
#include <functional>
#include "Monitor.h"

namespace dimmer {
    /* opens (or re-targets) the layout window for a monitor: brightness, round
    gradient, temperature and named profiles. onChange is called whenever a value
    changes, so overlays can redraw live. */
    void showSettingsWindow(HINSTANCE instance, Monitor monitor, std::function<void()> onChange);

    /* tab / enter / escape handling. returns true if the message was consumed */
    bool handleSettingsWindowMessage(MSG* msg);

    /* re-reads values into the window if it is open (e.g. after a tray menu change) */
    void refreshSettingsWindow();
}
