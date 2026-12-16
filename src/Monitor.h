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

    /* everything that defines how one monitor looks. one layout combines the
    whole-screen brightness and the round gradient; it is also what a profile stores. */
    struct Layout {
        float dim = 0.3f;           /* whole-screen dim, 0 = full brightness */
        float edgeDarkness = 0.0f;  /* extra darkness at the edges from the gradient, 0 = off */
        /* gradient shape. sizes are relative to half the SHORT screen side (1.0 = touches top/bottom) */
        float clearRadius = 0.5f;   /* size of the clear center */
        float gradientWidth = 1.0f; /* how far the fade stretches */
        float falloff = 1.0f;       /* curve exponent: <1 darkens fast, >1 darkens slowly */
        float roundness = 1.0f;     /* 1 = circle/ellipse, 0 = square/rectangle */
        float stretch = 0.5f;       /* 0 = true circle, 1 = stretched to the screen's aspect ratio */
        int temperature = -1;       /* color temperature in kelvin, -1 = default */

        /* highlight: one area where the dimming is lifted, e.g. a game's minimap.
        position and size are fractions of the screen, measured from the bottom-left. */
        bool highlight = false;
        float hlLight = 1.0f;       /* 1 = no dimming inside, 0 = same as around it */
        float hlX = 0.01f, hlY = 0.02f, hlW = 0.16f, hlH = 0.22f;
        float hlSoft = 0.04f;       /* fade around it, fraction of the short screen side */
        float hlRoundness = 0.2f;   /* 0 = rectangle, 1 = circle/capsule */

        bool operator==(const Layout& o) const {
            return dim == o.dim && edgeDarkness == o.edgeDarkness && clearRadius == o.clearRadius &&
                gradientWidth == o.gradientWidth && falloff == o.falloff && roundness == o.roundness &&
                stretch == o.stretch && temperature == o.temperature && highlight == o.highlight &&
                hlLight == o.hlLight && hlX == o.hlX && hlY == o.hlY && hlW == o.hlW && hlH == o.hlH &&
                hlSoft == o.hlSoft && hlRoundness == o.hlRoundness;
        }

        /* "same" within slider precision, used to tick the active profile */
        bool approximately(const Layout& o) const;
    };

    extern std::vector<Monitor> queryMonitors();

    extern Layout getMonitorLayout(Monitor& monitor);
    extern void setMonitorLayout(Monitor& monitor, const Layout& layout);
    extern float getMonitorOpacity(Monitor& monitor); /* = layout.dim */
    extern void setMonitorOpacity(Monitor& monitor, float opacity);
    extern int getMonitorTemperature(Monitor& monitor);
    extern void setMonitorTemperature(Monitor& monitor, int temperature);

    /* named profiles: saved layouts that can be restored onto any monitor */
    extern std::vector<std::wstring> listProfiles(); /* sorted by name */
    extern bool getProfile(const std::wstring& name, Layout& out);
    extern void saveProfile(const std::wstring& name, const Layout& layout);
    extern void deleteProfile(const std::wstring& name);

    /* sharing: a small json file holding one or more profiles. importing never
    overwrites; a different profile with the same name is added as "name (2)".
    importProfiles returns the names it added (empty = not a valid file). */
    extern bool exportProfile(const std::wstring& name, const std::wstring& filename);
    extern std::vector<std::wstring> importProfiles(const std::wstring& filename);

    extern bool isMonitorEnabled(Monitor& monitor);
    extern void setMonitorEnabled(Monitor& monitor, bool enabled);
    extern bool isPollingEnabled();
    extern void setPollingEnabled(bool enabled);
    extern bool isDimmerEnabled();
    extern void setDimmerEnabled(bool enabled);
    extern void loadConfig();
    extern void saveConfig();
}