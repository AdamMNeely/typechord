#pragma once
#include <string>

struct sd_bus;

// Follows logind's "session is locked" hint. GNOME, KDE, Noctalia and others
// set it; see LockerWatch for lock screens that don't.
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

// The keyboard layout this computer is set up with, such as "de" or
// "us(intl)". Empty if unknown.
std::string systemLayout();
