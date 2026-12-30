#pragma once
#include <filesystem>

// Folders for the settings file and for presets; they may not exist yet.
// Implemented once per operating system, in src/platform/.
std::filesystem::path configFolder();
std::filesystem::path stateFolder();
