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
#include "json.hpp"

using namespace dimmer;
using namespace nlohmann;

constexpr float DEFAULT_OPACITY = 0.3f;
constexpr int DEFAULT_TEMPERATURE = -1;
constexpr int DEFAULT_SHAPE = SHAPE_FULL;
/* sizes below are relative to half the screen height (1.0 = touches top/bottom edge) */
constexpr float DEFAULT_CLEAR_RADIUS = 0.5f;   /* size of the undimmed center */
constexpr float DEFAULT_GRADIENT_WIDTH = 1.0f; /* how far the fade stretches beyond the clear center */
constexpr float DEFAULT_FALLOFF = 1.0f;        /* curve exponent: <1 darkens fast, >1 darkens slowly */
constexpr float DEFAULT_ROUNDNESS = 1.0f;      /* 1 = circle/ellipse, 0 = square/rectangle */
constexpr float DEFAULT_STRETCH = 0.5f;        /* 0 = true circle, 1 = stretched to the screen's aspect ratio */

struct MonitorOptions {
    float opacity;
    int temperature;
    bool enabled;
    int shape;
    float clearRadius;
    float gradientWidth;
    float falloff;
    float roundness;
    float stretch;

    MonitorOptions() {
        this->opacity = DEFAULT_OPACITY;
        this->temperature = DEFAULT_TEMPERATURE;
        this->enabled = true;
        this->shape = DEFAULT_SHAPE;
        this->clearRadius = DEFAULT_CLEAR_RADIUS;
        this->gradientWidth = DEFAULT_GRADIENT_WIDTH;
        this->falloff = DEFAULT_FALLOFF;
        this->roundness = DEFAULT_ROUNDNESS;
        this->stretch = DEFAULT_STRETCH;
    }
};

static std::map<std::wstring, std::shared_ptr<MonitorOptions>> monitorOptions;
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

namespace dimmer {
    std::vector<Monitor> queryMonitors() {
        std::vector<Monitor> result;

        EnumDisplayMonitors(
            nullptr,
            nullptr,
            &MonitorEnumProc,
            reinterpret_cast<LPARAM>(&result));

        return result;
    }

    float getMonitorOpacity(Monitor& monitor) {
        return options(monitor).opacity;
    }

    void setMonitorOpacity(Monitor& monitor, float opacity) {
        options(monitor).opacity = opacity;
        saveConfig();
    }

    int getMonitorTemperature(Monitor& monitor) {
        return options(monitor).temperature;
    }

    void setMonitorTemperature(Monitor& monitor, int temperature) {
        options(monitor).temperature = temperature;
        saveConfig();
    }

    int getMonitorShape(Monitor& monitor) {
        return options(monitor).shape;
    }

    void setMonitorShape(Monitor& monitor, int shape) {
        options(monitor).shape = shape;
        saveConfig();
    }

    float getMonitorClearRadius(Monitor& monitor) {
        return options(monitor).clearRadius;
    }

    void setMonitorClearRadius(Monitor& monitor, float radius) {
        options(monitor).clearRadius = radius;
        saveConfig();
    }

    float getMonitorGradientWidth(Monitor& monitor) {
        return options(monitor).gradientWidth;
    }

    void setMonitorGradientWidth(Monitor& monitor, float width) {
        options(monitor).gradientWidth = width;
        saveConfig();
    }

    float getMonitorFalloff(Monitor& monitor) {
        return options(monitor).falloff;
    }

    void setMonitorFalloff(Monitor& monitor, float falloff) {
        options(monitor).falloff = falloff;
        saveConfig();
    }

    float getMonitorRoundness(Monitor& monitor) {
        return options(monitor).roundness;
    }

    void setMonitorRoundness(Monitor& monitor, float roundness) {
        options(monitor).roundness = roundness;
        saveConfig();
    }

    float getMonitorStretch(Monitor& monitor) {
        return options(monitor).stretch;
    }

    void setMonitorStretch(Monitor& monitor, float stretch) {
        options(monitor).stretch = stretch;
        saveConfig();
    }

    void resetMonitorShapeOptions(Monitor& monitor) {
        auto& o = options(monitor);
        o.clearRadius = DEFAULT_CLEAR_RADIUS;
        o.gradientWidth = DEFAULT_GRADIENT_WIDTH;
        o.falloff = DEFAULT_FALLOFF;
        o.roundness = DEFAULT_ROUNDNESS;
        o.stretch = DEFAULT_STRETCH;
        saveConfig();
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
                    auto key = u8to16(it.key());
                    auto value = it.value();
                    auto options = std::make_shared<MonitorOptions>();
                    options->opacity = value.value<float>("opacity", DEFAULT_OPACITY);
                    options->temperature = value.value<int>("temperature", DEFAULT_TEMPERATURE);
                    options->enabled = value.value<bool>("enabled", true);
                    options->shape = value.value<int>("shape", DEFAULT_SHAPE);
                    options->clearRadius = value.value<float>("clearRadius", DEFAULT_CLEAR_RADIUS);
                    options->gradientWidth = value.value<float>("gradientWidth", DEFAULT_GRADIENT_WIDTH);
                    options->falloff = value.value<float>("falloff", DEFAULT_FALLOFF);
                    options->roundness = value.value<float>("roundness", DEFAULT_ROUNDNESS);
                    options->stretch = value.value<float>("stretch", DEFAULT_STRETCH);
                    monitorOptions[key] = options;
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
        json j = { { "monitors", { } } };
        json& m = j["monitors"];

        auto monitors = queryMonitors();
        for (auto monitor : monitors) {
            m[u16to8(monitor.getId())] = {
                { "opacity", getMonitorOpacity(monitor) },
                { "temperature", getMonitorTemperature(monitor) },
                { "enabled", isMonitorEnabled(monitor) },
                { "shape", getMonitorShape(monitor) },
                { "clearRadius", getMonitorClearRadius(monitor) },
                { "gradientWidth", getMonitorGradientWidth(monitor) },
                { "falloff", getMonitorFalloff(monitor) },
                { "roundness", getMonitorRoundness(monitor) },
                { "stretch", getMonitorStretch(monitor) }
            };
        }

        j["general"] = {
            { "globalEnabled", globalEnabled },
            { "pollingEnabled", pollingEnabled }
        };

        stringToFile(getConfigFilename(), j.dump(2));
    }
}