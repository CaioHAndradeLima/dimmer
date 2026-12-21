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
#include <ShlObj.h>
#include <cwchar>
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

/* what config.json held when we last read or wrote it. if the file holds
something else when we save, another program (an old dimmer copy) wrote it. */
static std::string lastConfigOnDisk;
static std::wstring recoveryMessage;
static std::string lastSavedProfiles;
constexpr size_t maxBackups = 40;

static std::wstring timestamp(bool withTime) {
    SYSTEMTIME t = {};
    GetLocalTime(&t);
    wchar_t buffer[64] = {};
    if (withTime) {
        swprintf(buffer, 64, L"%04d-%02d-%02d_%02d-%02d-%02d",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    }
    else {
        swprintf(buffer, 64, L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
    }
    return buffer;
}

/* backup files, newest first (their names start with the date) */
static std::vector<std::wstring> listBackups() {
    std::vector<std::wstring> names;
    WIN32_FIND_DATA fd = {};
    HANDLE find = FindFirstFile((dimmer::getBackupDirectory() + L"\\config-*.json").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                names.push_back(fd.cFileName);
            }
        } while (FindNextFile(find, &fd));
        FindClose(find);
    }
    std::sort(names.rbegin(), names.rend());
    return names;
}

static void pruneBackups() {
    auto names = listBackups();
    for (size_t i = maxBackups; i < names.size(); i++) {
        DeleteFile((dimmer::getBackupDirectory() + L"\\" + names[i]).c_str());
    }
}

static bool writeBackup(const std::string& contents, const std::wstring& name, bool overwrite) {
    if (contents.empty()) {
        return false;
    }
    std::wstring filename = dimmer::getBackupDirectory() + L"\\config-" + name + L".json";
    if (!overwrite && GetFileAttributes(filename.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return true;
    }
    bool ok = dimmer::stringToFile(filename, contents);
    pruneBackups();
    return ok;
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

    bool exportProfiles(const std::vector<std::wstring>& names, const std::wstring& filename) {
        json j = { { "profiles", json::object() } };
        for (auto& name : names) {
            Layout layout;
            if (!getProfile(name, layout)) {
                return false;
            }
            j["profiles"][u16to8(name)] = layoutToJson(layout);
        }
        if (j["profiles"].empty()) {
            return false;
        }
        return stringToFile(filename, j.dump(2));
    }

    bool exportProfile(const std::wstring& name, const std::wstring& filename) {
        return exportProfiles({ name }, filename);
    }

    bool readProfilesFile(const std::wstring& filename, std::map<std::wstring, Layout>& out) {
        out.clear();
        try {
            json j = json::parse(fileToString(filename));
            auto p = j.find("profiles");
            if (p == j.end() || !p->is_object()) {
                return false;
            }
            for (auto it = p->begin(); it != p->end(); ++it) {
                std::wstring name = u8to16(it.key()).substr(0, 100);
                if (!name.empty() && it.value().is_object()) {
                    out[name] = layoutFromJson(it.value());
                }
            }
        }
        catch (...) {
            out.clear(); /* all or nothing */
        }
        return !out.empty();
    }

    std::vector<std::wstring> conflictingProfiles(const std::map<std::wstring, Layout>& incoming) {
        std::vector<std::wstring> result;
        for (auto& it : incoming) {
            auto existing = profiles.find(it.first);
            if (existing != profiles.end() && !existing->second.approximately(it.second)) {
                result.push_back(it.first);
            }
        }
        return result;
    }

    std::vector<std::wstring> addProfiles(const std::map<std::wstring, Layout>& incoming, bool replaceSameName) {
        std::vector<std::wstring> added;
        for (auto& it : incoming) {
            std::wstring name = it.first;
            if (!replaceSameName) {
                for (int i = 2; profiles.count(name) && !profiles[name].approximately(it.second); i++) {
                    name = it.first + L" (" + std::to_wstring(i) + L")";
                }
            }
            profiles[name] = it.second;
            added.push_back(name);
        }
        if (!added.empty()) {
            saveConfig();
        }
        return added;
    }

    std::vector<std::wstring> importProfiles(const std::wstring& filename) {
        std::map<std::wstring, Layout> incoming;
        if (!readProfilesFile(filename, incoming)) {
            return {};
        }
        return addProfiles(incoming, false);
    }

    std::wstring getBackupDirectory() {
        std::wstring directory = getDataDirectory() + L"\\backups";
        SHCreateDirectoryEx(nullptr, directory.c_str(), nullptr);
        return directory;
    }

    std::wstring takeConfigRecoveryMessage() {
        std::wstring message = recoveryMessage;
        recoveryMessage.clear();
        return message;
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
            writeLog(enabled ? L"dimming turned on" : L"dimming turned OFF");
            globalEnabled = enabled;
            saveConfig();
        }
    }

    bool isMonitorEnabled(Monitor& monitor) {
        return options(monitor).enabled;
    }

    void setMonitorEnabled(Monitor& monitor, bool enabled) {
        writeLog(L"dimming turned " + std::wstring(enabled ? L"on" : L"OFF") + L" for screen " + monitor.getName());
        options(monitor).enabled = enabled;
        saveConfig();
    }

    static bool applyConfig(const std::string& config) {
        json j;
        try {
            j = json::parse(config);
            if (!j.is_object()) {
                return false;
            }
        }
        catch (...) {
            return false;
        }

        try {
            monitorOptions.clear();
            profiles.clear();

            auto m = j.find("monitors");
            if (m != j.end() && m->is_object()) {
                for (auto it = (*m).begin(); it != (*m).end(); ++it) {
                    try {
                        auto options = std::make_shared<MonitorOptions>();
                        options->layout = layoutFromJson(it.value());
                        options->enabled = it.value().value<bool>("enabled", true);
                        monitorOptions[u8to16(it.key())] = options;
                    }
                    catch (...) {
                        /* skip just this monitor */
                    }
                }
            }

            auto p = j.find("profiles");
            if (p != j.end() && p->is_object()) {
                for (auto it = (*p).begin(); it != (*p).end(); ++it) {
                    try {
                        profiles[u8to16(it.key())] = layoutFromJson(it.value());
                    }
                    catch (...) {
                        /* skip just this profile */
                    }
                }
            }

            auto g = j.find("general");
            if (g != j.end() && g->is_object()) {
                pollingEnabled = (*g).value("pollingEnabled", false);
                globalEnabled = (*g).value("globalEnabled", true);
            }
        }
        catch (...) {
            /* keep what was read */
        }
        return true;
    }

    void loadConfig() {
        const std::wstring filename = getConfigFilename();
        std::string config = fileToString(filename);
        lastConfigOnDisk = config;

        if (config.empty() || applyConfig(config)) {
            /* one backup per day: a way back if something goes wrong later */
            writeBackup(config, timestamp(false) + L"-daily", false);
            return;
        }

        /* the file is damaged. keep it, then fall back to the newest good backup
        instead of starting empty (the next save would erase every profile).
        our own copies first; ones another program wrote are the last resort. */
        writeBackup(config, timestamp(true) + L"-damaged", false);
        std::vector<std::wstring> candidates = { L"last-saved.json" }, worse;
        for (auto& name : listBackups()) {
            bool foreign = name.find(L"another-program") != std::wstring::npos ||
                name.find(L"damaged") != std::wstring::npos;
            (foreign ? worse : candidates).push_back(name);
        }
        candidates.insert(candidates.end(), worse.begin(), worse.end());
        for (auto& name : candidates) {
            std::string backup = fileToString(getBackupDirectory() + L"\\" + name);
            if (!backup.empty() && backup != config && applyConfig(backup)) {
                recoveryMessage = L"The settings file was damaged, so dimmer loaded the backup " + name +
                    L". The damaged file was kept in the backups folder.";
                saveConfig();
                return;
            }
        }
        recoveryMessage = L"The settings file was damaged and no good backup was found. "
            L"It was kept in the backups folder; dimmer started with default settings.";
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

        /* keep monitors that are not connected right now (a tv, a laptop screen) */
        for (auto& it : monitorOptions) {
            std::string id = u16to8(it.first);
            if (m.find(id) == m.end()) {
                json entry = layoutToJson(it.second->layout);
                entry["enabled"] = it.second->enabled;
                m[id] = entry;
            }
        }

        json& p = j["profiles"];
        for (auto& it : profiles) {
            p[u16to8(it.first)] = layoutToJson(it.second);
        }

        j["general"] = {
            { "globalEnabled", globalEnabled },
            { "pollingEnabled", pollingEnabled }
        };

        const std::wstring filename = getConfigFilename();
        const std::string contents = j.dump(2);
        const std::string onDisk = fileToString(filename);

        if (onDisk == contents) {
            lastConfigOnDisk = contents;
        }
        else {
            if (!onDisk.empty() && onDisk != lastConfigOnDisk) {
                /* someone else changed the file since we read it: keep their version */
                writeBackup(onDisk, timestamp(true) + L"-changed-by-another-program", false);
            }
            if (stringToFile(filename, contents)) {
                lastConfigOnDisk = contents;
            }
        }

        /* a second copy, kept whenever the profiles change */
        std::string profilesNow = p.dump();
        if (profilesNow != lastSavedProfiles && stringToFile(getBackupDirectory() + L"\\last-saved.json", contents)) {
            lastSavedProfiles = profilesNow;
        }
    }
}
