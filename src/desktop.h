#pragma once
#include <map>
#include <string>

struct sd_bus;

// Follows which window has focus, from niri's event stream.
class NiriFocus {
public:
    NiriFocus();
    ~NiriFocus();
    NiriFocus(const NiriFocus&) = delete;
    NiriFocus& operator=(const NiriFocus&) = delete;

    int fd() const { return fd_; } // -1 if niri is not reachable
    bool read();                   // false once the connection is lost

    // Handles one line of niri's JSON. Public so tests can use it.
    void handleLine(const std::string& line);

    long window() const { return focused_; } // -1 if no window has focus
    std::string app() const;                 // app ID of the focused window

private:
    int fd_ = -1;
    std::string pending_;
    std::map<long, std::string> apps_;
    long focused_ = -1;
};

// Follows logind's "session is locked" hint.
class LockWatch {
public:
    LockWatch();
    ~LockWatch();
    LockWatch(const LockWatch&) = delete;
    LockWatch& operator=(const LockWatch&) = delete;

    int fd() const; // -1 if logind is not reachable
    bool process(); // false once the connection is lost
    bool locked() const { return locked_; }

private:
    void refresh();

    sd_bus* bus_ = nullptr;
    std::string path_;
    bool locked_ = false;
};
