#include "platform/linux/input.h"

#include <fcntl.h>
#include <libevdev/libevdev.h>
#include <libudev.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>

Keyboards::Keyboards() {
    // Start watching before scanning, so nothing plugged in between is missed.
    udev_ = udev_new();
    if (udev_)
        monitor_ = udev_monitor_new_from_netlink(udev_, "udev");
    if (monitor_) {
        udev_monitor_filter_add_match_subsystem_devtype(monitor_, "input", nullptr);
        udev_monitor_enable_receiving(monitor_);
    }
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/dev/input", error))
        if (entry.path().filename().string().starts_with("event"))
            open(entry.path());
}

Keyboards::~Keyboards() {
    for (auto& [fd, device] : devices_)
        ::close(fd);
    if (monitor_)
        udev_monitor_unref(monitor_);
    if (udev_)
        udev_unref(udev_);
}

void Keyboards::open(const std::string& path) {
    if (std::any_of(devices_.begin(), devices_.end(),
                    [&](const auto& d) { return d.second.path == path; }))
        return;
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        denied_ += errno == EACCES;
        return;
    }
    libevdev* dev = nullptr;
    if (libevdev_new_from_fd(fd, &dev) < 0) {
        ::close(fd);
        return;
    }
    // Anything that can type: skips mice, power buttons and media-key devices.
    const bool keyboard = libevdev_has_event_code(dev, EV_KEY, KEY_A) &&
                          libevdev_has_event_code(dev, EV_KEY, KEY_SPACE);
    // Only used to identify the device: for reading, libevdev would keep a
    // queue of past key presses that we could not wipe.
    libevdev_free(dev);
    if (keyboard)
        devices_[fd] = {path, {}, false};
    else
        ::close(fd);
}

void Keyboards::close(int fd, const Handler& handler) {
    const auto it = devices_.find(fd);
    if (it == devices_.end())
        return;
    for (const int code : it->second.down)
        handler(code, 0); // otherwise a held Ctrl would stay held forever
    ::close(fd);
    devices_.erase(it);
}

std::vector<int> Keyboards::fds() const {
    std::vector<int> all;
    if (monitor_)
        all.push_back(udev_monitor_get_fd(monitor_));
    for (const auto& [fd, device] : devices_)
        all.push_back(fd);
    return all;
}

void Keyboards::dispatch(int fd, const Handler& handler) {
    if (monitor_ && fd == udev_monitor_get_fd(monitor_)) {
        if (udev_device* d = udev_monitor_receive_device(monitor_)) {
            const char* action = udev_device_get_action(d);
            const char* node = udev_device_get_devnode(d);
            if (action && node && std::strcmp(action, "add") == 0 &&
                std::string(node).starts_with("/dev/input/event"))
                open(node);
            udev_device_unref(d);
        }
        return;
    }
    const auto it = devices_.find(fd);
    if (it == devices_.end())
        return;
    Device& device = it->second;
    input_event events[32];
    const ssize_t bytes = ::read(fd, events, sizeof events);
    if (bytes < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (bytes <= 0) {
        close(fd, handler); // unplugged
        return;
    }
    for (size_t i = 0; i < static_cast<size_t>(bytes) / sizeof(input_event); ++i) {
        const input_event& event = events[i];
        if (event.type == EV_SYN && event.code == SYN_DROPPED) {
            // The kernel lost some events, maybe key releases. Let go of
            // everything rather than leave a key stuck.
            for (const int code : device.down)
                handler(code, 0);
            device.down.clear();
            device.catchingUp = true;
        } else if (event.type == EV_SYN && event.code == SYN_REPORT) {
            device.catchingUp = false;
        } else if (event.type == EV_KEY && !device.catchingUp) {
            if (event.value == 0)
                device.down.erase(event.code);
            else
                device.down.insert(event.code);
            handler(event.code, event.value);
        }
    }
    explicit_bzero(events, sizeof events);
}
