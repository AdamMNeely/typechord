#include "platform/linux/prompts.h"

#include <dirent.h>
#include <fcntl.h>
#include <malloc.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

void protectMemory() {
    prctl(PR_SET_DUMPABLE, 0);
    const rlimit none{0, 0};
    setrlimit(RLIMIT_CORE, &none);
#ifdef M_PERTURB // glibc only
    mallopt(M_PERTURB, 0xAA);
#endif
}

// Calls use(number) for every directory entry whose name is a number.
template <typename F> static void eachNumber(const char* directory, F use) {
    DIR* dir = opendir(directory);
    if (!dir)
        return;
    while (const dirent* entry = readdir(dir)) {
        char* end = nullptr;
        const long n = std::strtol(entry->d_name, &end, 10);
        if (end != entry->d_name && *end == 0)
            use(static_cast<int>(n));
    }
    closedir(dir);
}

bool isLocker(const char* processName) {
    // The kernel cuts process names off at 15 characters; all of these fit.
    static const char* const names[] = {"swaylock", "hyprlock",     "waylock",   "gtklock",
                                        "i3lock",   "i3lock-color", "slock",     "xsecurelock",
                                        "xlock",    "betterlockscree"};
    return std::any_of(std::begin(names), std::end(names),
                       [&](const char* n) { return std::strcmp(n, processName) == 0; });
}

bool LockerWatch::active() {
    const auto now = std::chrono::steady_clock::now();
    if (now - scanned_ < std::chrono::milliseconds(500))
        return running_;
    scanned_ = now;
    running_ = false;
    eachNumber("/proc", [this](int pid) {
        char path[32], name[32] = {};
        std::snprintf(path, sizeof path, "/proc/%d/comm", pid);
        const int fd = running_ ? -1 : open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            return;
        if (read(fd, name, sizeof name - 1) > 0) {
            name[std::strcspn(name, "\n")] = 0;
            running_ = isLocker(name);
        }
        close(fd);
    });
    return running_;
}

void PromptWatch::rescan() {
    inUse_.clear();
    eachNumber("/proc", [this](int pid) {
        std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
        std::string line;
        std::getline(in, line);
        // The program name is in brackets and may contain anything, so read
        // the fields after the last bracket: state ppid pgrp session tty.
        const auto bracket = line.rfind(')');
        int tty = 0;
        if (bracket == std::string::npos ||
            std::sscanf(line.c_str() + bracket + 1, " %*c %*d %*d %*d %d", &tty) != 1)
            return;
        const int major = tty >> 8 & 0xfff;
        const int minor = (tty & 0xff) | (tty >> 12 & 0xfff00);
        if (major == 136) // pseudo-terminals
            inUse_.insert(minor);
    });
    scanned_ = std::chrono::steady_clock::now();
}

bool PromptWatch::active() {
    std::set<int> listed;
    eachNumber("/dev/pts", [&](int n) { listed.insert(n); });
    // Only open terminals that a process is running in. Opening and closing an
    // unused one could make its owner think the session had ended.
    bool unknown = false;
    for (const int n : listed)
        unknown |= !inUse_.contains(n);
    const auto age = std::chrono::steady_clock::now() - scanned_;
    if (listed != listed_ || (unknown && age > std::chrono::seconds(1))) {
        rescan();
        listed_ = listed;
    }
    for (const int n : listed) {
        if (!inUse_.contains(n))
            continue;
        const int fd = open(("/dev/pts/" + std::to_string(n)).c_str(),
                            O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue; // another user's
        termios mode;
        const bool prompt = tcgetattr(fd, &mode) == 0 && !(mode.c_lflag & ECHO) &&
                            (mode.c_lflag & ICANON);
        close(fd);
        if (prompt)
            return true;
    }
    return false;
}
