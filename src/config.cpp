#include "config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

static std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

static bool parseNumber(const std::string& s, double low, double high, double& out) {
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || *end || !(v >= low && v <= high))
        return false;
    out = v;
    return true;
}

std::string applySetting(Config& config, const std::string& name, const std::string& value) {
    double number = 0;
    if (name == "key") {
        const int tonic = parseTonic(value);
        if (tonic < 0)
            return "key must be a note such as C, F# or Bb";
        config.engine.home.tonic = tonic;
    } else if (name == "scale") {
        const Scale* scale = findScale(value);
        if (!scale) {
            std::string error = "scale must be one of:";
            for (const auto& s : allScales())
                error += " " + s.name;
            return error;
        }
        config.engine.home.scale = scale;
    } else if (name == "bridge" || name == "tick") {
        if (value != "on" && value != "off")
            return name + " must be on or off";
        (name == "bridge" ? config.engine.bridge : config.engine.keyTick) = value == "on";
    } else if (name == "guess") {
        // Above 1 turns early guesses off.
        if (!parseNumber(value, 0, 2, number))
            return "guess must be a number from 0 to 2";
        config.engine.guessThreshold = number;
    } else if (name == "melody_volume" || name == "chord_volume") {
        if (!parseNumber(value, 0, 2, number))
            return name + " must be a number from 0 to 2";
        (name == "melody_volume" ? config.melodyVolume : config.chordVolume) =
            static_cast<float>(number);
    } else if (name == "instrument" || name == "effect") {
        const auto find = [&](const auto& names, auto& setting) -> std::string {
            const auto it = std::find(names.begin(), names.end(), value);
            if (it != names.end()) {
                setting = static_cast<std::decay_t<decltype(setting)>>(it - names.begin());
                return "";
            }
            std::string error = name + " must be one of:";
            for (const char* n : names)
                error += std::string(" ") + n;
            return error;
        };
        return name == "effect" ? find(kEffectNames, config.effect)
                                : find(kInstrumentNames, config.instrument);
    } else if (name == "layout") {
        config.layout = value;
    } else if (name == "muted_apps") {
        config.mutedApps.clear();
        std::istringstream list(value);
        for (std::string app; std::getline(list, app, ',');) {
            app = trim(app);
            for (char& c : app)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!app.empty()) // an empty entry would match every window
                config.mutedApps.push_back(app);
        }
    } else {
        return "unknown setting '" + name + "'";
    }
    return "";
}

Config loadConfig() {
    Config config;
    config.engine.home = {0, findScale("major-pentatonic")};

    std::string path;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        path = xdg;
    else if (const char* home = std::getenv("HOME"))
        path = std::string(home) + "/.config";
    path += "/typechord/config";

    std::ifstream in(path);
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        line = trim(line);
        if (line.empty() || line[0] == '#') // only whole-line comments, so "key = F#" works
            continue;
        const auto eq = line.find('=');
        const std::string error =
            eq == std::string::npos
                ? "expected name = value"
                : applySetting(config, trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
        if (!error.empty())
            std::cerr << path << ":" << n << ": " << error << "\n";
    }
    return config;
}
