#include "platform/linux/focus.h"

#include <json-c/json.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#ifdef TYPECHORD_X11
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

static json_object* get(json_object* object, const char* name) {
    json_object* value = nullptr;
    json_object_object_get_ex(object, name, &value);
    return value;
}

static std::string text(json_object* value) {
    const char* s = value ? json_object_get_string(value) : nullptr;
    return s ? s : "";
}

static std::string environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

static int connectTo(const std::string& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof address.sun_path)
        return -1;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool sendAll(int fd, const std::string& data) {
    return send(fd, data.data(), data.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(data.size());
}

// Calls use(line) for every complete line and removes it from `pending`.
template <typename F> static void eachLine(std::string& pending, F use) {
    size_t start = 0;
    for (size_t end; (end = pending.find('\n', start)) != std::string::npos; start = end + 1)
        use(pending.substr(start, end - start));
    pending.erase(0, start);
}

FocusWatch::~FocusWatch() {
    if (fd_ >= 0)
        close(fd_);
}

bool FocusWatch::receive(std::string& into) {
    char block[4096];
    const ssize_t n = recv(fd_, block, sizeof block, MSG_DONTWAIT);
    if (n < 0)
        return errno == EAGAIN || errno == EINTR;
    into.append(block, static_cast<size_t>(n));
    return n > 0;
}

std::unique_ptr<FocusWatch> openFocusWatch() {
    std::unique_ptr<FocusWatch> watch;
    const auto attempt = [&](auto candidate) {
        if (!watch && candidate->fd() >= 0)
            watch = std::move(candidate);
    };
    attempt(std::make_unique<NiriFocus>());
    attempt(std::make_unique<SwayFocus>());
    attempt(std::make_unique<HyprlandFocus>());
#ifdef TYPECHORD_X11
    // Under Wayland, X11 only knows about the few windows that still use it.
    if (environment("WAYLAND_DISPLAY").empty() && environment("XDG_SESSION_TYPE") != "wayland")
        attempt(std::make_unique<X11Focus>());
#endif
    return watch;
}

// --- niri: a stream of JSON lines ---

NiriFocus::NiriFocus() {
    fd_ = connectTo(environment("NIRI_SOCKET"));
    if (fd_ >= 0 && !sendAll(fd_, "\"EventStream\"\n")) {
        close(fd_);
        fd_ = -1;
    }
}

bool NiriFocus::read() {
    const bool open = receive(pending_);
    eachLine(pending_, [this](const std::string& line) { handleLine(line); });
    return open;
}

void NiriFocus::update(long focused) {
    const auto it = apps_.find(focused);
    setFocus(focused, it == apps_.end() ? "" : it->second);
}

void NiriFocus::handleLine(const std::string& line) {
    json_object* root = json_tokener_parse(line.c_str());
    if (!root)
        return;
    const auto window = [this](json_object* w) {
        const long id = json_object_get_int64(get(w, "id"));
        apps_[id] = text(get(w, "app_id"));
        if (json_object_get_boolean(get(w, "is_focused")))
            update(id);
        else if (this->window() == id)
            update(-1);
    };
    if (json_object* e = get(root, "WindowsChanged")) {
        apps_.clear();
        update(-1);
        json_object* list = get(e, "windows");
        for (size_t i = 0; list && i < json_object_array_length(list); ++i)
            window(json_object_array_get_idx(list, i));
    } else if (json_object* e = get(root, "WindowOpenedOrChanged")) {
        window(get(e, "window"));
    } else if (json_object* e = get(root, "WindowFocusChanged")) {
        json_object* id = get(e, "id"); // null when no window has focus
        update(id ? json_object_get_int64(id) : -1);
    } else if (json_object* e = get(root, "WindowClosed")) {
        const long id = json_object_get_int64(get(e, "id"));
        apps_.erase(id);
        if (this->window() == id)
            update(-1);
    }
    json_object_put(root);
}

// --- sway and i3: "i3-ipc", length, type, then JSON ---

constexpr uint32_t kSubscribe = 2, kGetTree = 4;
constexpr uint32_t kWorkspaceEvent = 0x80000000u, kWindowEvent = 0x80000003u;
constexpr size_t kSwayHeader = 14;

SwayFocus::SwayFocus() {
    fd_ = connectTo(environment("SWAYSOCK"));
    if (fd_ < 0)
        fd_ = connectTo(environment("I3SOCK"));
    if (fd_ >= 0 &&
        !(request(kSubscribe, R"(["window","workspace"])") && request(kGetTree, ""))) {
        close(fd_);
        fd_ = -1;
    }
}

bool SwayFocus::request(uint32_t type, const std::string& payload) {
    const auto size = static_cast<uint32_t>(payload.size());
    std::string message = "i3-ipc";
    message.append(reinterpret_cast<const char*>(&size), 4);
    message.append(reinterpret_cast<const char*>(&type), 4);
    return sendAll(fd_, message + payload);
}

bool SwayFocus::read() {
    const bool open = receive(pending_);
    while (pending_.size() >= kSwayHeader) {
        uint32_t size, type;
        std::memcpy(&size, pending_.data() + 6, 4);
        std::memcpy(&type, pending_.data() + 10, 4);
        if (pending_.size() - kSwayHeader < size)
            break;
        const std::string payload = pending_.substr(kSwayHeader, size);
        pending_.erase(0, kSwayHeader + size);
        handleMessage(type, payload);
    }
    return open;
}

void SwayFocus::handleMessage(uint32_t type, const std::string& payload) {
    json_object* root = json_tokener_parse(payload.c_str());
    if (!root)
        return;
    if (type == kGetTree) {
        if (!findFocused(root))
            setFocus(-1, "");
    } else if (type == kWindowEvent || type == kWorkspaceEvent) {
        // Events don't say what has focus afterwards, so ask. Titles change
        // all the time and never matter.
        if (text(get(root, "change")) != "title" && fd_ >= 0)
            request(kGetTree, "");
    }
    json_object_put(root);
}

bool SwayFocus::findFocused(json_object* node) {
    const std::string type = text(get(node, "type"));
    if (json_object_get_boolean(get(node, "focused")) &&
        (type == "con" || type == "floating_con")) {
        std::string app = text(get(node, "app_id"));
        if (app.empty()) // X11 windows
            app = text(get(get(node, "window_properties"), "class"));
        setFocus(json_object_get_int64(get(node, "id")), app);
        return true;
    }
    for (const char* list : {"nodes", "floating_nodes"}) {
        json_object* children = get(node, list);
        for (size_t i = 0; children && i < json_object_array_length(children); ++i)
            if (findFocused(json_object_array_get_idx(children, i)))
                return true;
    }
    return false;
}

// --- Hyprland: lines of "event>>data" ---

HyprlandFocus::HyprlandFocus() {
    const std::string instance = environment("HYPRLAND_INSTANCE_SIGNATURE");
    if (instance.empty())
        return;
    const std::string folder = environment("XDG_RUNTIME_DIR") + "/hypr/" + instance;
    fd_ = connectTo(folder + "/.socket2.sock");
    // Events only report changes, so ask once for the window focused now.
    const int once = fd_ < 0 ? -1 : connectTo(folder + "/.socket.sock");
    if (once < 0)
        return;
    std::string reply;
    if (sendAll(once, "j/activewindow")) {
        const timeval limit{1, 0};
        setsockopt(once, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        char block[1024];
        for (ssize_t n; (n = recv(once, block, sizeof block, 0)) > 0;)
            reply.append(block, static_cast<size_t>(n));
    }
    close(once);
    json_object* root = json_tokener_parse(reply.c_str());
    if (get(root, "class"))
        setFocus(++count_, text(get(root, "class")));
    json_object_put(root);
}

bool HyprlandFocus::read() {
    const bool open = receive(pending_);
    eachLine(pending_, [this](const std::string& line) { handleLine(line); });
    return open;
}

void HyprlandFocus::handleLine(const std::string& line) {
    static const std::string event = "activewindow>>"; // then "class,title"
    if (line.compare(0, event.size(), event) != 0)
        return;
    const std::string rest = line.substr(event.size());
    if (rest.empty() || rest == ",")
        setFocus(-1, "");
    else
        setFocus(++count_, rest.substr(0, rest.find(',')));
}

// --- X11: a property on the root window, set by every modern window manager ---

#ifdef TYPECHORD_X11
X11Focus::X11Focus() {
    Display* display = XOpenDisplay(nullptr);
    if (!display)
        return;
    // Windows can vanish while we ask about them. By default that error would
    // end the program.
    XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
    display_ = display;
    property_ = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
    XSelectInput(display, DefaultRootWindow(display), PropertyChangeMask);
    // Without this property the window manager never says what has focus, and
    // we would stay silent forever.
    int count = 0;
    Atom* properties = XListProperties(display, DefaultRootWindow(display), &count);
    const bool supported = std::find(properties, properties + count, property_) != properties + count;
    if (properties)
        XFree(properties);
    if (!supported)
        return;
    refresh();
    fd_ = ConnectionNumber(display);
}

X11Focus::~X11Focus() {
    if (display_)
        XCloseDisplay(static_cast<Display*>(display_));
    fd_ = -1; // closed along with the display
}

bool X11Focus::read() {
    auto* display = static_cast<Display*>(display_);
    bool changed = false;
    while (XPending(display) > 0) {
        XEvent event;
        XNextEvent(display, &event);
        changed |= event.type == PropertyNotify && event.xproperty.atom == property_;
    }
    if (changed)
        refresh();
    return true; // if the display goes away, Xlib ends the program itself
}

void X11Focus::refresh() {
    auto* display = static_cast<Display*>(display_);
    Atom type;
    int format;
    unsigned long count = 0, left;
    unsigned char* data = nullptr;
    Window window = None;
    if (XGetWindowProperty(display, DefaultRootWindow(display), property_, 0, 1, False, XA_WINDOW,
                           &type, &format, &count, &left, &data) == Success &&
        data && count == 1)
        window = *reinterpret_cast<Window*>(data);
    if (data)
        XFree(data);
    std::string app;
    XClassHint hint{};
    if (window != None && XGetClassHint(display, window, &hint)) {
        app = hint.res_class ? hint.res_class : "";
        XFree(hint.res_name);
        XFree(hint.res_class);
    }
    setFocus(window == None ? -1 : static_cast<long>(window), app);
}
#endif
