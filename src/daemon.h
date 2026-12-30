#pragma once
#include <functional>
#include <string>

#include "audio.h"
#include "config.h"

using WordLogger = std::function<void(const WordReport&)>; // empty = no logging

// Runs until SIGINT or SIGTERM. Returns the exit code.
int runDaemon(WordAccumulator& engine, Synth& synth, const Config& config,
              const WordLogger& logger);

// Commands for the running daemon: mute, unmute, toggle, defaults, and
// instrument, effect or scale, each also with "-back"; preset-1..3, save-1..3.
bool isCommand(const std::string& name);
int sendCommand(const std::string& command);
