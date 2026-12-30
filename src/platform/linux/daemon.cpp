#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <iostream>

#include "audio.h"
#include "platform.h"
#include "platform/linux/focus.h"
#include "platform/linux/input.h"
#include "platform/linux/keys.h"
#include "platform/linux/lock.h"
#include "platform/linux/prompts.h"

// Each command has its own real-time signal, by its position in kCommands.
static int signalFor(int commandIndex) { return SIGRTMIN + 1 + commandIndex; }

static int openPidFile(int flags) {
    const char* dir = std::getenv("XDG_RUNTIME_DIR");
    if (!dir)
        return -1;
    return open((std::string(dir) + "/typechord.pid").c_str(), flags | O_CLOEXEC, 0600);
}

int sendCommand(int commandIndex) {
    const int fd = openPidFile(O_RDONLY);
    char text[32] = {};
    // The daemon holds a lock on the file, so a lock we can take means it is
    // not running and the number inside is stale.
    const bool running = fd >= 0 && flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK &&
                         read(fd, text, sizeof text - 1) > 0;
    if (fd >= 0)
        close(fd);
    const pid_t pid = running ? std::atoi(text) : 0;
    if (pid <= 1 || kill(pid, signalFor(commandIndex)) != 0) {
        std::cerr << "typechord is not running\n";
        return 1;
    }
    return 0;
}

// Stops the terminal from showing keys typed into it, in the middle of the log.
class HideTyping {
public:
    explicit HideTyping(bool wanted) : active_(wanted && tcgetattr(STDIN_FILENO, &saved_) == 0) {
        if (!active_)
            return;
        termios quiet = saved_;
        // Not ECHO alone: that is how password prompts look, and we would
        // silence ourselves.
        quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON);
        tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
    }
    ~HideTyping() {
        if (active_)
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_); // also drops what was typed meanwhile
    }
    HideTyping(const HideTyping&) = delete;
    HideTyping& operator=(const HideTyping&) = delete;

private:
    termios saved_{};
    bool active_;
};

static std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

int runDaemon(App& app, const Config& config) {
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

    std::string layout = config.layout;
    if (layout.empty() && !std::getenv("XKB_DEFAULT_LAYOUT"))
        layout = systemLayout();
    KeyDecoder decoder(layout);
    if (!decoder.ok()) {
        std::cerr << "unknown keyboard layout '" << layout << "'\n";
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
    const int commandCount = static_cast<int>(kCommands.size());
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    for (int i = 0; i < commandCount; ++i)
        sigaddset(&signals, signalFor(i));
    sigprocmask(SIG_BLOCK, &signals, nullptr);
    const int signalFd = signalfd(-1, &signals, SFD_CLOEXEC | SFD_NONBLOCK);

    const std::string pid = std::to_string(getpid()) + "\n";
    if (signalFd < 0 || ftruncate(pidFile, 0) != 0 ||
        write(pidFile, pid.data(), pid.size()) != static_cast<ssize_t>(pid.size())) {
        std::cerr << "could not set up signals or the pid file\n";
        return 1;
    }

    const auto focus = openFocusWatch();
    LockWatch lock;
    if (lock.fd() < 0) { // e.g. started too early at login; the service tries again
        std::cerr << "logind not reachable, so the lock screen could not mute: stopping\n";
        return 1;
    }

    if (const auto error = startAudio(app.synth()); !error.empty()) {
        std::cerr << "audio: " << error << "\n";
        stopAudio();
        return 1;
    }
    const HideTyping hideTyping(app.logging());
    std::cerr << "listening to " << keyboards.count() << " keyboard(s), layout "
              << (layout.empty() ? "default" : layout) << "\n";
    if (focus)
        std::cerr << "following the active window through " << focus->name() << "\n";
    else
        std::cerr << "warning: cannot see the active window on this desktop, so muted_apps will "
                     "not work\n";

    PromptWatch prompts;
    LockerWatch lockers;
    app.systemSilent = [&] {
        if (lock.locked() || lockers.active() || prompts.active())
            return true;
        if (!focus)
            return false;
        if (focus->window() < 0)
            return true; // launchers and password prompts drawn by the shell
        const std::string name = lower(focus->app());
        return std::any_of(config.mutedApps.begin(), config.mutedApps.end(), [&](const auto& m) {
            return name.find(m) != std::string::npos;
        });
    };
    const auto onKey = [&](int code, int value) { app.key(decoder.handle(code, value)); };

    int exitCode = 0;
    for (bool running = true; running;) {
        // Signals, focus and locking come before keys, so a key is never judged
        // by an out-of-date window or lock state that we already know about.
        std::vector<pollfd> polls{{signalFd, POLLIN, 0},
                                  {focus ? focus->fd() : -1, POLLIN, 0},
                                  {lock.fd(), POLLIN, 0}};
        for (const int fd : keyboards.fds())
            polls.push_back({fd, POLLIN, 0});
        if (poll(polls.data(), polls.size(), app.tick()) < 0) {
            if (errno == EINTR)
                continue;
            exitCode = 1;
            break;
        }
        if (polls[0].revents) {
            signalfd_siginfo info;
            while (read(signalFd, &info, sizeof info) == sizeof info) {
                const int index = static_cast<int>(info.ssi_signo) - signalFor(0);
                if (index >= 0 && index < commandCount)
                    app.command(index);
                else
                    running = false; // SIGINT or SIGTERM
            }
        }
        const long window = focus ? focus->window() : 0;
        const bool wasLocked = lock.locked();
        // If either connection drops, stop: carrying on could play a password.
        // The service restarts and reconnects.
        if ((polls[1].revents && !focus->read()) || (polls[2].revents && !lock.process())) {
            std::cerr << "lost connection to the desktop or logind\n";
            exitCode = 1;
            break;
        }
        if ((focus && focus->window() != window) || lock.locked() != wasLocked)
            app.forgetWord();
        for (size_t i = 3; i < polls.size() && running; ++i)
            if (polls[i].revents)
                keyboards.dispatch(polls[i].fd, onKey);
    }
    stopAudio();
    return exitCode;
}
