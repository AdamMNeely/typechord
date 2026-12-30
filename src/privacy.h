#pragma once
#include <chrono>
#include <set>
#include <string>

// Overwrites the whole string, including spare capacity, then empties it.
void wipe(std::string& text);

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
