#pragma once
#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include "action.h"
#include "config.h"
#include "state.h"
#include "synth.h"

using WordLogger = std::function<void(const WordReport&)>; // empty = no logging

// Commands that can be sent to a running typechord, by name. The position in
// this list is what is sent, so all systems share one numbering.
struct NamedCommand {
    const char* name;
    KeyAction::Kind kind;
    int slot = 0;
};
extern const std::vector<NamedCommand> kCommands;
int commandIndex(const std::string& name); // -1 if there is no such command

// What typechord does with key presses and commands. Knows nothing about the
// operating system: that side feeds it actions and calls tick() when asked.
class App {
public:
    App(WordAccumulator& engine, Synth& synth, const Config& config, WordLogger logger);

    // The system's own reasons to stay silent: lock screen, muted app, password
    // prompt. Asked again for every key press.
    std::function<bool()> systemSilent = [] { return false; };

    void key(const KeyAction& action);
    void command(int index); // an entry of kCommands
    void forgetWord() { engine_.reset(); } // focus moved, screen locked ...

    // Does whatever is due by now. Returns the milliseconds until it needs
    // calling again, or -1 if nothing is pending.
    int tick();

    bool logging() const { return static_cast<bool>(logger_); }
    Synth& synth() { return synth_; }

private:
    using Clock = std::chrono::steady_clock;
    bool silent() { return muted_ || systemSilent(); }
    bool run(KeyAction::Kind kind, int slot); // false if it is not a command
    void setMuted(bool value);
    void save(int slot);
    void preview();

    WordAccumulator& engine_;
    Synth& synth_;
    const Config& config_;
    WordLogger logger_;
    bool muted_ = false; // by the user
    Clock::time_point lastKey_{};
    int heldPreset_ = 0; // slot whose key is being held, until it saves
    Clock::time_point saveAt_{};
};
