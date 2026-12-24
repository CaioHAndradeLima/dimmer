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

#pragma once

#include <Windows.h>
#include "Monitor.h"

namespace dimmer {
    /* while paused nothing is dimmed (used while picking an area, so dark parts of
    the screen can be seen). takes effect on the next update(). not saved. */
    void setDimmingPaused(bool paused);

    /* forget what every overlay last drew, so the next update draws it again.
    used after sleep, display and driver changes, when windows can drop it. */
    void invalidateAllOverlays();

    class Overlay {
        public:
            Overlay(HINSTANCE instance, Monitor monitor);
            ~Overlay();

            void update(Monitor& monitor, bool redraw = false);
            /* called every few seconds: puts back the dimming if windows hid,
            moved or dropped it, or reset the color temperature */
            void repair();
            void startTimer();
            void killTimer();

        private:
            friend void invalidateAllOverlays();
            static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

            void disableColorTemperature();
            void updateColorTemperature();
            void disableBrigthnessOverlay();
            void updateBrightnessOverlay();
            void render(int x, int y, int width, int height, const Layout& layout);
            void raiseAboveBigWindows();
            void drawIfChanged(const Layout& layout);

            Monitor monitor;
            HINSTANCE instance;
            UINT_PTR timerId;
            HWND hwnd;
            int repairStreak;
            int gammaStreak;
            bool raisedAbove; /* only log the first time in a row */

            /* what was last drawn, so we only redraw when something changed */
            struct RenderKey {
                int x, y, width, height;
                Layout layout;
                bool operator==(const RenderKey& o) const {
                    return x == o.x && y == o.y && width == o.width && height == o.height &&
                        layout == o.layout;
                }
            } lastRender;
    };
}