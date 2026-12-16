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

static json layoutToJson(const Layout& layout) {
    json layers = json::array();
    for (auto& l : layout.layers) {
        layers.push_back({
            { "name", u16to8(l.name) },
            { "visible", l.visible },
            { "x", l.x },
            { "y", l.y },
            { "width", l.width },
            { "height", l.height },
            { "corners", l.corners },
            { "softness", l.softness },
            { "dim", l.dim },
            { "edgeDarkness", l.edgeDarkness },
            { "clearRadius", l.clearRadius },
            { "gradientWidth", l.gradientWidth },
            { "falloff", l.falloff },
            { "roundness", l.roundness },
            { "stretch", l.stretch },
        });
    }
    json j;
    j["temperature"] = layout.temperature;
    j["layers"] = layers;
    return j;
}

/* shared and hand-edited files can contain anything; keep values usable */
static void sanitize(Layer& l) {
    auto limit = [](float& v, float lo, float hi) { v = std::min(hi, std::max(lo, v)); };
    l.name = l.name.substr(0, 100);
    limit(l.x, 0.0f, 0.999f);
    limit(l.y, 0.0f, 0.999f);
    limit(l.width, 0.001f, 1.0f);
    limit(l.height, 0.001f, 1.0f);
    limit(l.corners, 0.0f, 1.0f);
    limit(l.softness, 0.0f, 0.3f);
    limit(l.dim, 0.0f, 0.94f);
    limit(l.edgeDarkness, 0.0f, 1.0f);
    limit(l.clearRadius, 0.0f, 3.0f);
    limit(l.gradientWidth, 0.01f, 3.0f);
    limit(l.falloff, 0.25f, 4.0f);
    limit(l.roundness, 0.0f, 1.0f);
    limit(l.stretch, 0.0f, 1.0f);
}

/* the look of a layer; missing values keep what the layer already has */
static void readLook(const json& j, Layer& l) {
    l.dim = j.value<float>("dim", l.dim);
    l.edgeDarkness = j.value<float>("edgeDarkness", l.edgeDarkness);
    l.clearRadius = j.value<float>("clearRadius", l.clearRadius);
    l.gradientWidth = j.value<float>("gradientWidth", l.gradientWidth);
    l.falloff = j.value<float>("falloff", l.falloff);
    l.roundness = j.value<float>("roundness", l.roundness);
    l.stretch = j.value<float>("stretch", l.stretch);
}

/* before layers (up to v0.6) a layout was one flat look, plus an optional highlight */
static void readOldLayout(const json& j, Layout& layout) {
    Layer& base = layout.layers[0];
    readLook(j, base);

    if (j.find("dim") == j.end() && j.find("opacity") != j.end()) {
        /* oldest format: "opacity" + "shape". shape 1 meant the opacity was the
        gradient's edge darkness, otherwise a whole-screen dim. */
        const float opacity = j.value<float>("opacity", base.dim);
        const bool gradient = j.value<int>("shape", 0) != 0;
        base.dim = gradient ? 0.0f : opacity;
        base.edgeDarkness = gradient ? opacity : 0.0f;
    }

    auto h = j.find("highlight");
    if (h != j.end() && h->is_object() && h->value<bool>("enabled", false)) {
        Layer l;
        l.name = L"Highlight";
        l.x = h->value<float>("x", 0.01f);
        l.width = h->value<float>("width", 0.16f);
        l.height = h->value<float>("height", 0.22f);
        l.y = 1.0f - h->value<float>("y", 0.02f) - l.height; /* was from the bottom */
        l.softness = h->value<float>("softness", 0.04f);
        l.corners = h->value<float>("roundness", 0.2f);
        l.dim = (1.0f - h->value<float>("light", 1.0f)) * std::max(base.dim, base.edgeDarkness);
        layout.layers.push_back(l);
    }
}

static Layout layoutFromJson(const json& j) {
    Layout layout;
    layout.temperature = j.value<int>("temperature", -1);
    if (layout.temperature != -1) {
        layout.temperature = std::min(6000, std::max(4500, layout.temperature));
    }

    auto layers = j.find("layers");
    if (layers != j.end() && layers->is_array()) {
        for (size_t i = 0; i < layers->size() && i < maxLayers; i++) {
            const json& e = (*layers)[i];
            Layer l;
            l.name = u8to16(e.value("name", std::string("Layer")));
            l.visible = e.value<bool>("visible", true);
            l.x = e.value<float>("x", l.x);
            l.y = e.value<float>("y", l.y);
            l.width = e.value<float>("width", l.width);
            l.height = e.value<float>("height", l.height);
            l.corners = e.value<float>("corners", l.corners);
            l.softness = e.value<float>("softness", l.softness);
            readLook(e, l);
            if (i == 0) {
                layout.layers[0] = l;
            }
            else {
                layout.layers.push_back(l);
            }
        }
    }
    else {
        readOldLayout(j, layout);
    }

    for (auto& l : layout.layers) {
        sanitize(l);
    }
    return layout;
}

namespace dimmer {
    Layout::Layout() {
        Layer base;
        base.name = L"Whole screen";
        base.dim = 0.3f;
        layers.push_back(base);
    }

    static bool sameLayer(const Layer& a, const Layer& b, float tolerance, float falloffTolerance) {
        auto same = [](float x, float y, float t) { return std::fabs(x - y) <= t; };
        const float areaTolerance = std::min(tolerance, 0.0001f); /* picked by the pixel */
        return a.name == b.name && a.visible == b.visible &&
            same(a.x, b.x, areaTolerance) && same(a.y, b.y, areaTolerance) &&
            same(a.width, b.width, areaTolerance) && same(a.height, b.height, areaTolerance) &&
            same(a.corners, b.corners, tolerance) && same(a.softness, b.softness, std::min(tolerance, 0.002f)) &&
            same(a.dim, b.dim, tolerance) && same(a.edgeDarkness, b.edgeDarkness, tolerance) &&
            same(a.clearRadius, b.clearRadius, tolerance) &&
            same(a.gradientWidth, b.gradientWidth, tolerance) &&
            same(a.falloff, b.falloff, falloffTolerance) &&
            same(a.roundness, b.roundness, tolerance) && same(a.stretch, b.stretch, tolerance);
    }

    bool Layer::operator==(const Layer& o) const {
        return sameLayer(*this, o, 0.0f, 0.0f);
    }

    bool Layer::approximately(const Layer& o) const {
        return sameLayer(*this, o, 0.006f, 0.03f);
    }

    bool Layout::approximately(const Layout& o) const {
        if (layers.size() != o.layers.size() || temperature != o.temperature) {
            return false;
        }
        for (size_t i = 0; i < layers.size(); i++) {
            if (!layers[i].approximately(o.layers[i])) {
                return false;
            }
        }
        return true;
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
        return options(monitor).layout.layers[0].dim;
    }

    void setMonitorOpacity(Monitor& monitor, float opacity) {
        options(monitor).layout.layers[0].dim = opacity;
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
                    incoming[name] = layoutFromJson(it.value());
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
