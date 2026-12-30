#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>

struct json_object;

// Follows which window has focus. Linux has no common way to do this, so each
// kind of desktop gets its own version.
class FocusWatch {
public:
    FocusWatch() = default;
    virtual ~FocusWatch();
    FocusWatch(const FocusWatch&) = delete;
    FocusWatch& operator=(const FocusWatch&) = delete;

    virtual const char* name() const = 0;
    virtual bool read() = 0; // call when fd() is readable; false = connection lost
    int fd() const { return fd_; } // -1 if this desktop is not running

    long window() const { return window_; } // changes with focus; -1 = no window
    const std::string& app() const { return app_; } // app ID or window class

protected:
    void setFocus(long window, const std::string& app) {
        window_ = window;
        app_ = window < 0 ? "" : app;
    }
    bool receive(std::string& into); // reads what is waiting; false = closed

    int fd_ = -1;

private:
    long window_ = -1;
    std::string app_;
};

// The one for the running desktop, or null if it is not supported (GNOME, and
// KDE on Wayland, have no way for ordinary programs to ask).
std::unique_ptr<FocusWatch> openFocusWatch();

// The handle... functions take one message; they are public for the tests.

class NiriFocus : public FocusWatch {
public:
    NiriFocus();
    const char* name() const override { return "niri"; }
    bool read() override;
    void handleLine(const std::string& line);

private:
    void update(long focused);
    std::string pending_;
    std::map<long, std::string> apps_;
};

class SwayFocus : public FocusWatch { // also i3
public:
    SwayFocus();
    const char* name() const override { return "sway"; }
    bool read() override;
    void handleMessage(uint32_t type, const std::string& payload);

private:
    bool request(uint32_t type, const std::string& payload);
    bool findFocused(json_object* node);
    std::string pending_;
};

class HyprlandFocus : public FocusWatch {
public:
    HyprlandFocus();
    const char* name() const override { return "Hyprland"; }
    bool read() override;
    void handleLine(const std::string& line);

private:
    long count_ = 0;
    std::string pending_;
};

#ifdef TYPECHORD_X11
class X11Focus : public FocusWatch { // any desktop, but only on X11
public:
    X11Focus();
    ~X11Focus() override;
    const char* name() const override { return "X11"; }
    bool read() override;

private:
    void refresh();
    void* display_ = nullptr;
    unsigned long property_ = 0;
};
#endif
