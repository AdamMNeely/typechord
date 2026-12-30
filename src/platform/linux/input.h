#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

struct udev;
struct udev_monitor;

// Listens to every keyboard, including ones plugged in later. Only reads:
// devices are never grabbed, so typing works as normal.
class Keyboards {
public:
    using Handler = std::function<void(int code, int value)>;

    Keyboards();
    ~Keyboards();
    Keyboards(const Keyboards&) = delete;
    Keyboards& operator=(const Keyboards&) = delete;

    size_t count() const { return devices_.size(); }
    int denied() const { return denied_; } // devices we had no permission to open
    std::vector<int> fds() const;          // poll these for reading
    void dispatch(int fd, const Handler& handler);

    // Treats `fd` as a keyboard and takes ownership of it. For tests.
    void adopt(int fd) { devices_[fd] = {}; }

private:
    struct Device {
        std::string path;
        std::set<int> down;    // keys held now; let go if the device disappears
        bool catchingUp = false; // events were dropped, skip to the next report
    };
    void open(const std::string& path);
    void close(int fd, const Handler& handler);

    std::map<int, Device> devices_;
    udev* udev_ = nullptr;
    udev_monitor* monitor_ = nullptr;
    int denied_ = 0;
};
