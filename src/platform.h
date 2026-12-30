#pragma once
#include "app.h"

// What each operating system implements in its own folder under src/platform/,
// together with paths.h. Everything outside those folders is portable.

// Listens to all typing until told to stop. Returns the exit code.
int runDaemon(App& app, const Config& config);

// Passes a command, by its position in kCommands, to the running daemon.
int sendCommand(int commandIndex);

// Plays while typing in this terminal only.
int runTerminal(WordAccumulator& engine, Synth& synth, const WordLogger& log);

bool outputIsTerminal();
