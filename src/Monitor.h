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
#include <map>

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

    /* one layer: a part of the screen and how it looks. inside its area a layer
    replaces what the layers below it do, so it can be lighter or darker. */
    struct Layer {
        std::wstring name;
        bool visible = true;

        /* area, as fractions of the screen from the top-left. ignored for the bottom
        layer, which always covers the whole screen. */
        float x = 0.0f, y = 0.0f, width = 1.0f, height = 1.0f;
        float corners = 0.2f;       /* 0 = square corners, 1 = circle/capsule */
        float softness = 0.02f;     /* fade around the area, fraction of the short screen side */

        float dim = 0.0f;           /* even dim, 0 = full brightness */
        float edgeDarkness = 0.0f;  /* extra darkness at the edges from the gradient, 0 = off */
        /* gradient shape. sizes are relative to half the SHORT side of the area (1.0 = touches it) */
        float clearRadius = 0.5f;   /* size of the clear center */
        float gradientWidth = 1.0f; /* how far the fade stretches */
        float falloff = 1.0f;       /* curve exponent: <1 darkens fast, >1 darkens slowly */
        float roundness = 1.0f;     /* 1 = circle/ellipse, 0 = square/rectangle */
        float stretch = 0.5f;       /* 0 = true circle, 1 = stretched to the area's aspect ratio */

        bool operator==(const Layer& o) const;
        bool approximately(const Layer& o) const;
    };

    constexpr size_t maxLayers = 32;

    /* everything that defines how one monitor looks; it is also what a profile stores.
    layers go from bottom to top and layers[0] (the whole screen) always exists. */
    struct Layout {
        std::vector<Layer> layers;
        int temperature = -1; /* color temperature in kelvin, -1 = default. whole monitor. */

        Layout();
        bool operator==(const Layout& o) const {
            return layers == o.layers && temperature == o.temperature;
        }

        /* "same" within slider precision, used to tick the active profile */
        bool approximately(const Layout& o) const;
    };

    extern std::vector<Monitor> queryMonitors();

    extern Layout getMonitorLayout(Monitor& monitor);
    extern void setMonitorLayout(Monitor& monitor, const Layout& layout);
    extern float getMonitorOpacity(Monitor& monitor); /* = dim of the whole-screen layer */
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
    extern bool exportProfiles(const std::vector<std::wstring>& names, const std::wstring& filename);
    extern std::vector<std::wstring> importProfiles(const std::wstring& filename);

    /* importing in two steps, so the caller can ask what to do about profiles
    that already exist with different settings. a backup of config.json works too. */
    extern bool readProfilesFile(const std::wstring& filename, std::map<std::wstring, Layout>& out);
    extern std::vector<std::wstring> conflictingProfiles(const std::map<std::wstring, Layout>& incoming);
    extern std::vector<std::wstring> addProfiles(const std::map<std::wstring, Layout>& incoming, bool replaceSameName);

    /* %APPDATA%\dimmer\backups: a daily copy of config.json, plus a copy whenever
    something other than this program changed it */
    extern std::wstring getBackupDirectory();
    /* non-empty once if config.json was damaged and a backup was loaded */
    extern std::wstring takeConfigRecoveryMessage();

    extern bool isMonitorEnabled(Monitor& monitor);
    extern void setMonitorEnabled(Monitor& monitor, bool enabled);
    extern bool isPollingEnabled();
    extern void setPollingEnabled(bool enabled);
    extern bool isDimmerEnabled();
    extern void setDimmerEnabled(bool enabled);
    extern void loadConfig();
    extern void saveConfig();
}