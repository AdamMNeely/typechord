#include "platform/linux/lock.h"

#ifdef TYPECHORD_ELOGIND // the same functions, for systems without systemd
#include <elogind/sd-bus.h>
#include <elogind/sd-login.h>
#else
#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>
#endif
#include <unistd.h>

#include <cstdlib>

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

std::string systemLayout() {
    sd_bus* bus = nullptr;
    if (sd_bus_open_system(&bus) < 0)
        return "";
    // Both can be lists ("us,de" and ",nodeadkeys"); the first one is in use.
    const auto first = [bus](const char* property) {
        char* text = nullptr;
        std::string value;
        if (sd_bus_get_property_string(bus, "org.freedesktop.locale1", "/org/freedesktop/locale1",
                                       "org.freedesktop.locale1", property, nullptr, &text) >= 0)
            value = text;
        std::free(text);
        return value.substr(0, value.find(','));
    };
    const std::string layout = first("X11Layout"), variant = first("X11Variant");
    sd_bus_flush_close_unref(bus);
    return layout.empty() || variant.empty() ? layout : layout + "(" + variant + ")";
}
