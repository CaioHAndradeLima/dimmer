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
#include <vector>
#include <string>

namespace dimmer {
    struct Monitor {
        Monitor(HMONITOR handle, int index) {
            this->handle = handle;
            this->index = index;
            this->info = {};
            this->info.cbSize = sizeof(MONITORINFOEX);
            GetMonitorInfo(handle, &this->info);
        }

        std::wstring getId() const {
            return std::wstring(this->info.szDevice) + L"-" + std::to_wstring(index);
        }

        std::wstring getName() const {
            std::wstring name = this->info.szDevice;
            auto pos = name.find(L"\\\\.\\");
            if (pos == 0) {
                name = name.substr(4);
            }
            return name;
        }

        int index;
        HMONITOR handle;
        MONITORINFOEX info;
    };

    /* overlay shapes */
    constexpr int SHAPE_FULL = 0;     /* classic: uniform dim over the whole screen */
    constexpr int SHAPE_ROUND = 1;    /* gradient: clear center, darker toward the edges */

    extern std::vector<Monitor> queryMonitors();
    extern float getMonitorOpacity(Monitor& monitor);
    extern void setMonitorOpacity(Monitor& monitor, float opacity);
    extern int getMonitorTemperature(Monitor& monitor);
    extern void setMonitorTemperature(Monitor& monitor, int temperature);
    extern int getMonitorShape(Monitor& monitor);
    extern void setMonitorShape(Monitor& monitor, int shape);
    extern float getMonitorClearRadius(Monitor& monitor);
    extern void setMonitorClearRadius(Monitor& monitor, float radius);
    extern float getMonitorGradientWidth(Monitor& monitor);
    extern void setMonitorGradientWidth(Monitor& monitor, float width);
    extern float getMonitorFalloff(Monitor& monitor);
    extern void setMonitorFalloff(Monitor& monitor, float falloff);
    extern float getMonitorRoundness(Monitor& monitor);
    extern void setMonitorRoundness(Monitor& monitor, float roundness);
    extern float getMonitorStretch(Monitor& monitor);
    extern void setMonitorStretch(Monitor& monitor, float stretch);
    extern void resetMonitorShapeOptions(Monitor& monitor);
    extern bool isMonitorEnabled(Monitor& monitor);
    extern void setMonitorEnabled(Monitor& monitor, bool enabled);
    extern bool isPollingEnabled();
    extern void setPollingEnabled(bool enabled);
    extern bool isDimmerEnabled();
    extern void setDimmerEnabled(bool enabled);
    extern void loadConfig();
    extern void saveConfig();
}