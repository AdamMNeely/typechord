#include "daemon.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <utility>

#include "desktop.h"
#include "input.h"
#include "keys.h"
#include "presets.h"
#include "privacy.h"

// An unfinished word is forgotten after this long without a key press.
constexpr auto kForgetAfter = std::chrono::seconds(5);
// Holding a preset key this long saves; letting go sooner loads.
constexpr auto kHoldToSave = std::chrono::milliseconds(800);

// Each command has its own real-time signal, SIGRTMIN + 1 + its position here.
static const struct {
    const char* name;
    KeyAction::Kind kind;
    int slot = 0;
} kCommands[] = {
    {"preset-1", KeyAction::LoadPreset, 1}, {"save-1", KeyAction::SavePreset, 1},
    {"preset-2", KeyAction::LoadPreset, 2}, {"save-2", KeyAction::SavePreset, 2},
    {"preset-3", KeyAction::LoadPreset, 3}, {"save-3", KeyAction::SavePreset, 3},
    {"mute", KeyAction::Mute},           {"unmute", KeyAction::Unmute},
    {"toggle", KeyAction::ToggleMute},   {"instrument", KeyAction::NextInstrument},
    {"effect", KeyAction::NextEffect},   {"scale", KeyAction::NextScale},
    {"scale-back", KeyAction::PreviousScale}, {"defaults", KeyAction::Defaults},
    {"instrument-back", KeyAction::PreviousInstrument},
    {"effect-back", KeyAction::PreviousEffect},
};
constexpr int kCommandCount = static_cast<int>(std::size(kCommands));

static int commandIndex(const std::string& name) {
    for (int i = 0; i < kCommandCount; ++i)
        if (name == kCommands[i].name)
            return i;
    return -1;
}

bool isCommand(const std::string& name) { return commandIndex(name) >= 0; }

static int openPidFile(int flags) {
    const char* dir = std::getenv("XDG_RUNTIME_DIR");
    if (!dir)
        return -1;
    return open((std::string(dir) + "/typechord.pid").c_str(), flags | O_CLOEXEC, 0600);
}

int sendCommand(const std::string& command) {
    const int fd = openPidFile(O_RDONLY);
    char text[32] = {};
    // The daemon holds a lock on the file, so a lock we can take means it is
    // not running and the number inside is stale.
    const bool running = fd >= 0 && flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK &&
                         read(fd, text, sizeof text - 1) > 0;
    if (fd >= 0)
        close(fd);
    const pid_t pid = running ? std::atoi(text) : 0;
    if (pid <= 1 || kill(pid, SIGRTMIN + 1 + commandIndex(command)) != 0) {
        std::cerr << "typechord is not running\n";
        return 1;
    }
    return 0;
}

static std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

int runDaemon(WordAccumulator& engine, Synth& synth, const Config& config,
              const WordLogger& logger) {
    protectMemory();
    const int pidFile = openPidFile(O_RDWR | O_CREAT);
    if (pidFile < 0) {
        std::cerr << "cannot create typechord.pid in XDG_RUNTIME_DIR\n";
        return 1;
    }
    if (flock(pidFile, LOCK_EX | LOCK_NB) != 0) {
        std::cerr << "typechord is already running\n";
        return 1;
    }

    KeyDecoder decoder(config.layout);
    if (!decoder.ok()) {
        std::cerr << "unknown keyboard layout '" << config.layout << "'\n";
        return 1;
    }
    Keyboards keyboards;
    if (keyboards.count() == 0) {
        std::cerr << (keyboards.denied()
                          ? "No permission to read keyboards. Add yourself to the 'input' group:\n"
                            "  sudo usermod -aG input $USER\nthen reboot.\n"
                          : "No keyboards found.\n");
        return 1;
    }

    // Block signals before audio starts its threads, so only signalfd sees them.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    for (int i = 0; i < kCommandCount; ++i)
        sigaddset(&signals, SIGRTMIN + 1 + i);
    sigprocmask(SIG_BLOCK, &signals, nullptr);
    const int signalFd = signalfd(-1, &signals, SFD_CLOEXEC | SFD_NONBLOCK);

    const std::string pid = std::to_string(getpid()) + "\n";
    if (signalFd < 0 || ftruncate(pidFile, 0) != 0 ||
        write(pidFile, pid.data(), pid.size()) != static_cast<ssize_t>(pid.size())) {
        std::cerr << "could not set up signals or the pid file\n";
        return 1;
    }

    NiriFocus niri;
    LockWatch lock;
    if (niri.fd() < 0)
        std::cerr << "warning: niri not reachable, so muted_apps will not work\n";
    if (lock.fd() < 0) { // e.g. started too early at login; the service tries again
        std::cerr << "logind not reachable, so the lock screen could not mute: stopping\n";
        return 1;
    }

    if (const auto error = startAudio(synth); !error.empty()) {
        std::cerr << "audio: " << error << "\n";
        stopAudio();
        return 1;
    }
    std::cerr << "listening to " << keyboards.count()
              << " keyboard(s), mute with Ctrl+Alt+Shift+M\n";

    PromptWatch prompts;
    auto lastKey = std::chrono::steady_clock::now();
    bool muted = false; // by the user; the automatic reasons are separate
    const auto silenced = [&] {
        if (muted || lock.locked() || prompts.active())
            return true;
        if (niri.fd() < 0)
            return false;
        if (niri.window() < 0)
            return true; // launchers and password prompts drawn by the shell
        const std::string app = lower(niri.app());
        return std::any_of(config.mutedApps.begin(), config.mutedApps.end(),
                           [&](const std::string& m) { return app.find(m) != std::string::npos; });
    };
    const auto setMuted = [&](bool value) {
        if (value == muted)
            return;
        muted = value;
        engine.reset();
        const int first = value ? 67 : 60, second = value ? 60 : 67; // falls = off, rises = on
        synth.play({SoundEvent::Melody, {first}, 0.5f, 0});
        synth.play({SoundEvent::Melody, {second}, 0.5f, 110});
        std::cerr << (value ? "muted\n" : "unmuted\n");
    };
    // Plays the scale upwards, then its home chord, to show what changed.
    const auto preview = [&] {
        if (silenced())
            return;
        const Key key = engine.key();
        const int home = 60 + key.tonic % 12 - (key.tonic >= 7 ? 12 : 0);
        std::vector<int> chord;
        int delay = 0;
        for (int d = 0; d <= key.size(); ++d) {
            const int step = d < key.size() ? key.scale->steps[d] : 12;
            synth.play({SoundEvent::Melody, {home + 12 + step}, 0.7f, delay});
            if (d < key.size() && key.roleOf(key.pitchClass(d)) != Role::Ext)
                chord.push_back(home - 12 + step);
            delay += 90;
        }
        synth.play({SoundEvent::Chord, chord, 0.7f, delay});
    };
    int heldPreset = 0; // slot whose key is being held, until it saves
    std::chrono::steady_clock::time_point saveAt;
    // Handles the hotkeys and the command line. False if it is not a command.
    const auto command = [&](KeyAction::Kind kind, int slot) {
        switch (kind) {
        case KeyAction::PresetDown:
            heldPreset = slot;
            saveAt = std::chrono::steady_clock::now() + kHoldToSave;
            return true;
        case KeyAction::PresetUp: // still set means it was let go before saving
            if (std::exchange(heldPreset, 0) != slot)
                return true;
            [[fallthrough]];
        case KeyAction::LoadPreset: {
            const auto preset = loadPreset(slot);
            if (!preset) {
                std::cerr << "preset " << slot << " is empty\n";
                if (!silenced())
                    for (const int delay : {0, 120}) // knock-knock: nothing there
                        synth.play({SoundEvent::Tick, {}, 0.6f, delay});
                return true;
            }
            synth.setInstrument(preset->instrument);
            synth.setEffect(preset->effect);
            engine.setScale(preset->scale);
            break;
        }
        case KeyAction::SavePreset: {
            const bool saved =
                savePreset(slot, {synth.instrument(), synth.effect(), engine.key().scale});
            std::cerr << (saved ? "saved preset " : "could not save preset ") << slot << "\n";
            if (!silenced()) {
                engine.reset();
                if (saved)
                    for (int i = 0; i < 3; ++i) // three quick rising octaves: saved
                        synth.play({SoundEvent::Melody, {60 + 12 * i}, 0.7f, i * 70});
                else
                    synth.play({SoundEvent::Tick, {}, 0.8f, 0});
            }
            return true;
        }
        case KeyAction::Mute: setMuted(true); return true;
        case KeyAction::Unmute: setMuted(false); return true;
        case KeyAction::ToggleMute: setMuted(!muted); return true;
        case KeyAction::NextInstrument:
        case KeyAction::PreviousInstrument: {
            const int step = kind == KeyAction::NextInstrument ? 1 : kInstruments - 1;
            synth.setInstrument(static_cast<Instrument>(
                (static_cast<int>(synth.instrument()) + step) % kInstruments));
            break;
        }
        case KeyAction::NextEffect:
        case KeyAction::PreviousEffect: {
            const int step = kind == KeyAction::NextEffect ? 1 : kEffects - 1;
            synth.setEffect(
                static_cast<Effect>((static_cast<int>(synth.effect()) + step) % kEffects));
            break;
        }
        case KeyAction::NextScale:
        case KeyAction::PreviousScale: {
            const auto& scales = allScales();
            const size_t now = static_cast<size_t>(engine.key().scale - scales.data());
            const size_t step = kind == KeyAction::NextScale ? 1 : scales.size() - 1;
            engine.setScale(&scales[(now + step) % scales.size()]);
            break;
        }
        case KeyAction::Defaults:
            synth.setInstrument(config.instrument);
            synth.setEffect(config.effect);
            engine.setScale(config.engine.home.scale);
            break;
        default: return false;
        }
        std::cerr << "instrument " << kInstrumentNames[static_cast<size_t>(synth.instrument())]
                  << ", effect " << kEffectNames[static_cast<size_t>(synth.effect())] << ", scale "
                  << engine.key().scale->name << "\n";
        engine.reset();
        preview();
        return true;
    };
    const auto onKey = [&](int code, int value) {
        const KeyAction action = decoder.handle(code, value);
        if (action.kind == KeyAction::None || command(action.kind, action.slot))
            return;
        if (silenced()) {
            engine.reset();
            return;
        }
        lastKey = std::chrono::steady_clock::now();
        std::vector<SoundEvent> events;
        if (action.kind == KeyAction::Type)
            events = engine.type(action.c);
        else if (action.kind == KeyAction::Backspace)
            events = engine.backspace();
        else
            engine.reset();
        for (const auto& e : events) {
            synth.play(e);
            if (logger && e.kind == SoundEvent::Chord)
                logger(engine.report());
        }
        engine.forgetReport();
    };

    int exitCode = 0;
    for (bool running = true; running;) {
        // Signals, focus and locking come before keys, so a key is never judged
        // by an out-of-date window or lock state that we already know about.
        std::vector<pollfd> polls{{signalFd, POLLIN, 0}, {niri.fd(), POLLIN, 0},
                                  {lock.fd(), POLLIN, 0}};
        for (const int fd : keyboards.fds())
            polls.push_back({fd, POLLIN, 0});
        int timeout = -1;
        // Milliseconds until `when`; also makes sure poll wakes up for it.
        const auto due = [&](std::chrono::steady_clock::time_point when) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                when - std::chrono::steady_clock::now());
            if (left.count() <= 0)
                return true;
            const int ms = static_cast<int>(left.count()) + 1;
            timeout = timeout < 0 ? ms : std::min(timeout, ms);
            return false;
        };
        if (!engine.buffer().empty() && due(lastKey + kForgetAfter))
            engine.reset();
        if (heldPreset && due(saveAt))
            command(KeyAction::SavePreset, std::exchange(heldPreset, 0));
        if (poll(polls.data(), polls.size(), timeout) < 0) {
            if (errno == EINTR)
                continue;
            exitCode = 1;
            break;
        }
        if (polls[0].revents) {
            signalfd_siginfo info;
            while (read(signalFd, &info, sizeof info) == sizeof info) {
                const int index = static_cast<int>(info.ssi_signo) - SIGRTMIN - 1;
                if (index >= 0 && index < kCommandCount)
                    command(kCommands[index].kind, kCommands[index].slot);
                else
                    running = false; // SIGINT or SIGTERM
            }
        }
        const long window = niri.window();
        const bool wasLocked = lock.locked();
        // If either connection drops, stop: carrying on could play a password.
        // The service restarts and reconnects.
        if ((polls[1].revents && !niri.read()) || (polls[2].revents && !lock.process())) {
            std::cerr << "lost connection to niri or logind\n";
            exitCode = 1;
            break;
        }
        if (niri.window() != window || lock.locked() != wasLocked)
            engine.reset();
        for (size_t i = 3; i < polls.size() && running; ++i)
            if (polls[i].revents)
                keyboards.dispatch(polls[i].fd, onKey);
    }
    stopAudio();
    return exitCode;
}
