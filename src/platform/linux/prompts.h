#pragma once
#include <chrono>
#include <set>

// Keeps this process's memory off the disk and away from other programs: no
// core dumps, no debugger access, and freed memory is overwritten.
void protectMemory();

// Spots password prompts in terminals (sudo, ssh, passwd ...). Those switch
// echo off but leave line editing on; shells and editors switch both off.
// Cannot see prompts on the far side of an ssh connection, or in web pages.
class PromptWatch {
public:
    bool active(); // checks every terminal of this user; cheap enough per key

private:
    void rescan();

    std::set<int> listed_; // entries in /dev/pts
    std::set<int> inUse_;  // those that some process runs in
    std::chrono::steady_clock::time_point scanned_{};
};

// Spots lock screens that don't tell logind about locking, such as swaylock
// and i3lock, by looking for the program itself.
class LockerWatch {
public:
    bool active(); // looks at most twice a second

private:
    bool running_ = false;
    std::chrono::steady_clock::time_point scanned_{};
};
bool isLocker(const char* processName);
