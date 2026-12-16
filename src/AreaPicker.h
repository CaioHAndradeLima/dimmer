#pragma once

#include <Windows.h>
#include "Monitor.h"

namespace dimmer {
    /* lets the user draw an area on the monitor, like a screenshot selection: drag to
    draw, then drag the edges or the inside to adjust. blocks until enter/double-click
    (returns true, area stored in layer) or escape (returns false, layer untouched).
    with "adjust", it starts from the area the layer already has. */
    bool pickArea(HINSTANCE instance, const Monitor& monitor, Layer& layer, bool adjust);

    bool isPickingArea();
}
