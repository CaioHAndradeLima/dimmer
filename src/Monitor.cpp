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

#include "Monitor.h"
#include "Util.h"
#include <map>
#include <memory>
#include <cmath>
#include <algorithm>
#include "json.hpp"

using namespace dimmer;
using namespace nlohmann;

struct MonitorOptions {
    Layout layout;
    bool enabled = true;
};

static std::map<std::wstring, std::shared_ptr<MonitorOptions>> monitorOptions;
static std::map<std::wstring, Layout> profiles;
static bool pollingEnabled = false;
static bool globalEnabled = true;

static std::wstring getConfigFilename() {
    return getDataDirectory() + L"\\config.json";
}

static BOOL CALLBACK MonitorEnumProc(HMONITOR monitor, HDC hdc, LPRECT rect, LPARAM data) {
    auto monitors = reinterpret_cast<std::vector<Monitor>*>(data);
    int index = (int) monitors->size();
    monitors->push_back(Monitor(monitor, index));
    return TRUE;
}

static MonitorOptions& options(Monitor& monitor) {
    auto id = monitor.getId();
    if (monitorOptions.find(id) == monitorOptions.end()) {
        monitorOptions[id] = std::make_shared<MonitorOptions>();
    }
    return *monitorOptions[id];
}

static json layoutToJson(const Layout& l) {
    json j = {
        { "dim", l.dim },
        { "edgeDarkness", l.edgeDarkness },
        { "clearRadius", l.clearRadius },
        { "gradientWidth", l.gradientWidth },
        { "falloff", l.falloff },
        { "roundness", l.roundness },
        { "stretch", l.stretch },
        { "temperature", l.temperature },
    };
    j["highlight"] = {
        { "enabled", l.highlight },
        { "light", l.hlLight },
        { "x", l.hlX },
        { "y", l.hlY },
        { "width", l.hlW },
        { "height", l.hlH },
        { "softness", l.hlSoft },
        { "roundness", l.hlRoundness },
    };
    return j;
}

static Layout layoutFromJson(const json& j) {
    Layout d, l;

    if (j.find("dim") == j.end() && j.find("opacity") != j.end()) {
        /* config from an older version: "opacity" + "shape". shape 1 meant the
        opacity was the gradient's edge darkness, otherwise a whole-screen dim. */
        float opacity = j.value<float>("opacity", d.dim);
        if (j.value<int>("shape", 0) != 0) {
            l.dim = 0.0f;
            l.edgeDarkness = opacity;
        }
        else {
            l.dim = opacity;
            l.edgeDarkness = 0.0f;
        }
    }
    else {
        l.dim = j.value<float>("dim", d.dim);
        l.edgeDarkness = j.value<float>("edgeDarkness", d.edgeDarkness);
    }

    l.clearRadius = j.value<float>("clearRadius", d.clearRadius);
    l.gradientWidth = j.value<float>("gradientWidth", d.gradientWidth);
    l.falloff = j.value<float>("falloff", d.falloff);
    l.roundness = j.value<float>("roundness", d.roundness);
    l.stretch = j.value<float>("stretch", d.stretch);
    l.temperature = j.value<int>("temperature", d.temperature);

    auto h = j.find("highlight");
    if (h != j.end() && h->is_object()) {
        l.highlight = h->value<bool>("enabled", d.highlight);
        l.hlLight = h->value<float>("light", d.hlLight);
        l.hlX = h->value<float>("x", d.hlX);
        l.hlY = h->value<float>("y", d.hlY);
        l.hlW = h->value<float>("width", d.hlW);
        l.hlH = h->value<float>("height", d.hlH);
        l.hlSoft = h->value<float>("softness", d.hlSoft);
        l.hlRoundness = h->value<float>("roundness", d.hlRoundness);
    }
    return l;
}

/* files shared by other people can contain anything; keep values usable */
static Layout sanitize(Layout l) {
    auto limit = [](float& v, float lo, float hi) { v = std::min(hi, std::max(lo, v)); };
    limit(l.dim, 0.0f, 0.94f);
    limit(l.edgeDarkness, 0.0f, 1.0f);
    limit(l.clearRadius, 0.0f, 3.0f);
    limit(l.gradientWidth, 0.01f, 3.0f);
    limit(l.falloff, 0.25f, 4.0f);
    limit(l.roundness, 0.0f, 1.0f);
    limit(l.stretch, 0.0f, 1.0f);
    limit(l.hlLight, 0.0f, 1.0f);
    limit(l.hlX, 0.0f, 1.0f);
    limit(l.hlY, 0.0f, 1.0f);
    limit(l.hlW, 0.01f, 1.0f);
    limit(l.hlH, 0.01f, 1.0f);
    limit(l.hlSoft, 0.0f, 0.3f);
    limit(l.hlRoundness, 0.0f, 1.0f);
    if (l.temperature != -1) {
        l.temperature = std::min(6000, std::max(4500, l.temperature));
    }
    return l;
}

namespace dimmer {
    bool Layout::approximately(const Layout& o) const {
        auto similar = [](float a, float b) { return std::fabs(a - b) < 0.006f; };
        return similar(dim, o.dim) && similar(edgeDarkness, o.edgeDarkness) &&
            similar(clearRadius, o.clearRadius) && similar(gradientWidth, o.gradientWidth) &&
            std::fabs(falloff - o.falloff) < 0.03f && similar(roundness, o.roundness) &&
            similar(stretch, o.stretch) && temperature == o.temperature &&
            highlight == o.highlight && (!highlight || (
                similar(hlLight, o.hlLight) && similar(hlSoft, o.hlSoft) && similar(hlRoundness, o.hlRoundness) &&
                /* position sliders move in 0.1% steps */
                std::fabs(hlX - o.hlX) < 0.0006f && std::fabs(hlY - o.hlY) < 0.0006f &&
                std::fabs(hlW - o.hlW) < 0.0006f && std::fabs(hlH - o.hlH) < 0.0006f));
    }

    std::vector<Monitor> queryMonitors() {
        std::vector<Monitor> result;

        EnumDisplayMonitors(
            nullptr,
            nullptr,
            &MonitorEnumProc,
            reinterpret_cast<LPARAM>(&result));

        return result;
    }

    Layout getMonitorLayout(Monitor& monitor) {
        return options(monitor).layout;
    }

    void setMonitorLayout(Monitor& monitor, const Layout& layout) {
        options(monitor).layout = layout;
        saveConfig();
    }

    float getMonitorOpacity(Monitor& monitor) {
        return options(monitor).layout.dim;
    }

    void setMonitorOpacity(Monitor& monitor, float opacity) {
        options(monitor).layout.dim = opacity;
        saveConfig();
    }

    int getMonitorTemperature(Monitor& monitor) {
        return options(monitor).layout.temperature;
    }

    void setMonitorTemperature(Monitor& monitor, int temperature) {
        options(monitor).layout.temperature = temperature;
        saveConfig();
    }

    std::vector<std::wstring> listProfiles() {
        std::vector<std::wstring> names;
        for (auto& it : profiles) {
            names.push_back(it.first);
        }
        return names;
    }

    bool getProfile(const std::wstring& name, Layout& out) {
        auto it = profiles.find(name);
        if (it == profiles.end()) {
            return false;
        }
        out = it->second;
        return true;
    }

    void saveProfile(const std::wstring& name, const Layout& layout) {
        profiles[name] = layout;
        saveConfig();
    }

    void deleteProfile(const std::wstring& name) {
        profiles.erase(name);
        saveConfig();
    }

    bool exportProfile(const std::wstring& name, const std::wstring& filename) {
        Layout layout;
        if (!getProfile(name, layout)) {
            return false;
        }
        json j = { { "profiles", json::object() } };
        j["profiles"][u16to8(name)] = layoutToJson(layout);
        return stringToFile(filename, j.dump(2));
    }

    std::vector<std::wstring> importProfiles(const std::wstring& filename) {
        std::map<std::wstring, Layout> incoming;
        try {
            json j = json::parse(fileToString(filename));
            auto p = j.find("profiles");
            if (p == j.end() || !p->is_object()) {
                return {};
            }
            for (auto it = p->begin(); it != p->end(); ++it) {
                std::wstring name = u8to16(it.key()).substr(0, 100);
                if (!name.empty() && it.value().is_object()) {
                    incoming[name] = sanitize(layoutFromJson(it.value()));
                }
            }
        }
        catch (...) {
            return {}; /* all or nothing */
        }

        std::vector<std::wstring> added;
        for (auto& it : incoming) {
            std::wstring name = it.first;
            for (int i = 2; profiles.count(name) && !profiles[name].approximately(it.second); i++) {
                name = it.first + L" (" + std::to_wstring(i) + L")";
            }
            profiles[name] = it.second;
            added.push_back(name);
        }
        if (!added.empty()) {
            saveConfig();
        }
        return added;
    }

    bool isPollingEnabled() {
        return pollingEnabled;
    }

    void setPollingEnabled(bool enabled) {
        pollingEnabled = enabled;
        saveConfig();
    }

    extern bool isDimmerEnabled() {
        return globalEnabled;
    }

    extern void setDimmerEnabled(bool enabled) {
        if (globalEnabled != enabled) {
            globalEnabled = enabled;
            saveConfig();
        }
    }

    bool isMonitorEnabled(Monitor& monitor) {
        return options(monitor).enabled;
    }

    void setMonitorEnabled(Monitor& monitor, bool enabled) {
        options(monitor).enabled = enabled;
        saveConfig();
    }

    void loadConfig() {
        std::string config = fileToString(getConfigFilename());
        try {
            json j = json::parse(config);
            auto m = j.find("monitors");
            if (m != j.end()) {
                for (auto it = (*m).begin(); it != (*m).end(); ++it) {
                    auto options = std::make_shared<MonitorOptions>();
                    options->layout = layoutFromJson(it.value());
                    options->enabled = it.value().value<bool>("enabled", true);
                    monitorOptions[u8to16(it.key())] = options;
                }
            }

            auto p = j.find("profiles");
            if (p != j.end()) {
                for (auto it = (*p).begin(); it != (*p).end(); ++it) {
                    profiles[u8to16(it.key())] = layoutFromJson(it.value());
                }
            }

            auto g = j.find("general");
            if (g != j.end()) {
                pollingEnabled = (*g).value("pollingEnabled", false);
                globalEnabled = (*g).value("globalEnabled", true);
            }
        }
        catch (...) {
            /* move on... */
        }
    }

    void saveConfig() {
        json j = { { "monitors", json::object() }, { "profiles", json::object() } };
        json& m = j["monitors"];

        auto monitors = queryMonitors();
        for (auto monitor : monitors) {
            json entry = layoutToJson(getMonitorLayout(monitor));
            entry["enabled"] = isMonitorEnabled(monitor);
            m[u16to8(monitor.getId())] = entry;
        }

        json& p = j["profiles"];
        for (auto& it : profiles) {
            p[u16to8(it.first)] = layoutToJson(it.second);
        }

        j["general"] = {
            { "globalEnabled", globalEnabled },
            { "pollingEnabled", pollingEnabled }
        };

        stringToFile(getConfigFilename(), j.dump(2));
    }
}
