#include "paths.h"

#include <cstdlib>

static std::filesystem::path folder(const char* variable, const char* fallback) {
    if (const char* value = std::getenv(variable); value && *value)
        return std::filesystem::path(value) / "typechord";
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home ? home : "") / fallback / "typechord";
}

std::filesystem::path configFolder() { return folder("XDG_CONFIG_HOME", ".config"); }
std::filesystem::path stateFolder() { return folder("XDG_STATE_HOME", ".local/state"); }
