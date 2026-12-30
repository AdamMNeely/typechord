#include "desktop.h"

#include <json-c/json.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

static json_object* get(json_object* object, const char* name) {
    json_object* value = nullptr;
    json_object_object_get_ex(object, name, &value);
    return value;
}

static std::string text(json_object* value) {
    return value ? json_object_get_string(value) : "";
}

NiriFocus::NiriFocus() {
    const char* path = std::getenv("NIRI_SOCKET");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (!path || std::strlen(path) >= sizeof address.sun_path)
        return;
    std::strcpy(address.sun_path, path);
    fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    static const char request[] = "\"EventStream\"\n";
    if (fd_ >= 0 &&
        (connect(fd_, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0 ||
         send(fd_, request, sizeof request - 1, MSG_NOSIGNAL) != sizeof request - 1)) {
        close(fd_);
        fd_ = -1;
    }
}

NiriFocus::~NiriFocus() {
    if (fd_ >= 0)
        close(fd_);
}

bool NiriFocus::read() {
    char block[4096];
    const ssize_t n = recv(fd_, block, sizeof block, MSG_DONTWAIT);
    if (n < 0)
        return errno == EAGAIN || errno == EINTR;
    if (n == 0)
        return false;
    pending_.append(block, static_cast<size_t>(n));
    size_t start = 0;
    for (size_t end; (end = pending_.find('\n', start)) != std::string::npos; start = end + 1)
        handleLine(pending_.substr(start, end - start));
    pending_.erase(0, start);
    return true;
}

void NiriFocus::handleLine(const std::string& line) {
    json_object* root = json_tokener_parse(line.c_str());
    if (!root)
        return;
    const auto window = [this](json_object* w) {
        const long id = json_object_get_int64(get(w, "id"));
        apps_[id] = text(get(w, "app_id"));
        if (json_object_get_boolean(get(w, "is_focused")))
            focused_ = id;
        else if (focused_ == id)
            focused_ = -1;
    };
    if (json_object* e = get(root, "WindowsChanged")) {
        apps_.clear();
        focused_ = -1;
        json_object* list = get(e, "windows");
        for (size_t i = 0; list && i < json_object_array_length(list); ++i)
            window(json_object_array_get_idx(list, i));
    } else if (json_object* e = get(root, "WindowOpenedOrChanged")) {
        window(get(e, "window"));
    } else if (json_object* e = get(root, "WindowFocusChanged")) {
        json_object* id = get(e, "id"); // null when no window has focus
        focused_ = id ? json_object_get_int64(id) : -1;
    } else if (json_object* e = get(root, "WindowClosed")) {
        const long id = json_object_get_int64(get(e, "id"));
        apps_.erase(id);
        if (focused_ == id)
            focused_ = -1;
    }
    json_object_put(root);
}

std::string NiriFocus::app() const {
    const auto it = apps_.find(focused_);
    return it == apps_.end() ? "" : it->second;
}

LockWatch::LockWatch() {
    char *session = nullptr, *path = nullptr;
    // The user's graphical session, since a service has no session of its own.
    if (sd_uid_get_display(getuid(), &session) >= 0 && sd_bus_open_system(&bus_) >= 0 &&
        sd_bus_path_encode("/org/freedesktop/login1/session", session, &path) >= 0) {
        path_ = path;
        const auto changed = [](sd_bus_message*, void* self, sd_bus_error*) {
            static_cast<LockWatch*>(self)->refresh();
            return 0;
        };
        if (sd_bus_match_signal(bus_, nullptr, "org.freedesktop.login1", path,
                                "org.freedesktop.DBus.Properties", "PropertiesChanged", changed,
                                this) >= 0) {
            refresh();
            process(); // handle anything that arrived during the calls above
            std::free(session);
            std::free(path);
            return;
        }
    }
    std::free(session);
    std::free(path);
    bus_ = sd_bus_flush_close_unref(bus_);
}

LockWatch::~LockWatch() { sd_bus_flush_close_unref(bus_); }

int LockWatch::fd() const { return bus_ ? sd_bus_get_fd(bus_) : -1; }

void LockWatch::refresh() {
    int value = 0;
    if (sd_bus_get_property_trivial(bus_, "org.freedesktop.login1", path_.c_str(),
                                    "org.freedesktop.login1.Session", "LockedHint", nullptr, 'b',
                                    &value) >= 0)
        locked_ = value != 0;
}

bool LockWatch::process() {
    int result;
    while ((result = sd_bus_process(bus_, nullptr)) > 0) {
    }
    return result >= 0;
}
