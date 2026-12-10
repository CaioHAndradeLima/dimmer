#pragma once

#include <Windows.h>
#include <functional>
#include "Monitor.h"

namespace dimmer {
    /* opens (or re-targets) the gradient settings window for a monitor.
    onChange is called whenever a value changes, so overlays can redraw live. */
    void showSettingsWindow(HINSTANCE instance, Monitor monitor, std::function<void()> onChange);
}
