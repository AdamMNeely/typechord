#include <linux/input.h>
#include <poll.h>
#include <pty.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "platform/linux/focus.h"
#include "platform/linux/input.h"
#include "platform/linux/keys.h"
#include "platform/linux/prompts.h"

static int failures = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

static void testKeys() {
    KeyDecoder keys("us");
    check(keys.ok(), "us layout loads");
    const auto tap = [&](int code) {
        const KeyAction a = keys.handle(code, 1);
        check(keys.handle(code, 0).kind == KeyAction::None, "releasing a key does nothing");
        return a;
    };
    const auto types = [&](int code, char c) {
        const KeyAction a = tap(code);
        return a.kind == KeyAction::Type && a.c == c;
    };
    check(types(KEY_A, 'a'), "a");
    check(types(KEY_SPACE, ' '), "space");
    check(types(KEY_ENTER, '\n'), "enter");
    check(types(KEY_KPENTER, '\n'), "keypad enter");
    check(types(KEY_DOT, '.'), "dot");
    check(tap(KEY_BACKSPACE).kind == KeyAction::Backspace, "backspace");
    check(tap(KEY_LEFT).kind == KeyAction::Reset, "arrow");
    check(tap(KEY_TAB).kind == KeyAction::Reset, "tab");
    check(tap(KEY_F5).kind == KeyAction::None, "function key");

    keys.handle(KEY_A, 1);
    check(keys.handle(KEY_A, 2).kind == KeyAction::None, "held letter does not repeat");
    keys.handle(KEY_A, 0);
    keys.handle(KEY_BACKSPACE, 1);
    check(keys.handle(KEY_BACKSPACE, 2).kind == KeyAction::Backspace, "held backspace repeats");
    keys.handle(KEY_BACKSPACE, 0);

    keys.handle(KEY_LEFTSHIFT, 1);
    check(keys.handle(KEY_LEFTSHIFT, 2).kind == KeyAction::None, "shift alone");
    check(types(KEY_A, 'A'), "shift+a");
    check(types(KEY_SLASH, '?'), "question mark");
    check(types(KEY_1, '!'), "exclamation mark");
    keys.handle(KEY_LEFTSHIFT, 0);

    for (const int mod : {KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_LEFTMETA}) {
        keys.handle(mod, 1);
        check(tap(KEY_C).kind == KeyAction::None, "shortcut is ignored");
        keys.handle(mod, 0);
    }
    keys.handle(KEY_LEFTCTRL, 1);
    check(tap(KEY_BACKSPACE).kind == KeyAction::Reset, "ctrl+backspace");
    keys.handle(KEY_LEFTALT, 1);
    check(tap(KEY_M).kind == KeyAction::None, "ctrl+alt+m is not the mute key");
    keys.handle(KEY_LEFTSHIFT, 1);
    check(tap(KEY_M).kind == KeyAction::ToggleMute, "ctrl+alt+shift+m");
    check(tap(KEY_S).kind == KeyAction::NextInstrument, "ctrl+alt+shift+s");
    check(tap(KEY_E).kind == KeyAction::NextEffect, "ctrl+alt+shift+e");
    check(tap(KEY_K).kind == KeyAction::NextScale, "ctrl+alt+shift+k");
    check(tap(KEY_J).kind == KeyAction::PreviousScale, "ctrl+alt+shift+j");
    check(tap(KEY_R).kind == KeyAction::Defaults, "ctrl+alt+shift+r");
    check(tap(KEY_A).kind == KeyAction::PreviousInstrument, "ctrl+alt+shift+a");
    check(tap(KEY_W).kind == KeyAction::PreviousEffect, "ctrl+alt+shift+w");
    check(tap(KEY_Q).kind == KeyAction::None, "ctrl+alt+shift+q does nothing");
    KeyAction preset = keys.handle(KEY_2, 1);
    check(preset.kind == KeyAction::PresetDown && preset.slot == 2, "ctrl+alt+shift+2 down");
    check(keys.handle(KEY_2, 2).kind == KeyAction::None, "holding it does not repeat");
    for (const int mod : {KEY_LEFTCTRL, KEY_LEFTALT, KEY_LEFTSHIFT})
        keys.handle(mod, 0);
    preset = keys.handle(KEY_2, 0);
    check(preset.kind == KeyAction::PresetUp && preset.slot == 2, "2 up, after the modifiers");
    check(types(KEY_2, '2'), "2 is an ordinary key again");
    check(types(KEY_M, 'm'), "m after releasing modifiers");

    KeyDecoder german("de");
    const KeyAction z = german.handle(KEY_Y, 1);
    check(z.kind == KeyAction::Type && z.c == 'z', "layout is respected");
}

static void testSway() {
    constexpr uint32_t tree = 4;
    SwayFocus sway;
    check(sway.fd() == -1 && sway.window() == -1, "no sway");
    sway.handleMessage(tree, R"({"id":1,"type":"root","focused":false,"nodes":[
        {"id":2,"type":"workspace","focused":false,"nodes":[
            {"id":5,"type":"con","focused":false,"app_id":"foot","nodes":[]}],
         "floating_nodes":[
            {"id":6,"type":"floating_con","focused":true,"app_id":null,
             "window_properties":{"class":"KeePassXC"}}]}]})");
    check(sway.window() == 6 && sway.app() == "KeePassXC", "floating X11 window has focus");
    sway.handleMessage(tree, R"({"id":1,"type":"root","nodes":[
        {"id":5,"type":"con","focused":true,"app_id":"foot"}]})");
    check(sway.window() == 5 && sway.app() == "foot", "Wayland window has focus");
    sway.handleMessage(tree, R"({"id":1,"type":"root","nodes":[
        {"id":2,"type":"workspace","focused":true,"nodes":[]}]})");
    check(sway.window() == -1 && sway.app().empty(), "an empty workspace is not a window");
    sway.handleMessage(tree, "not json");
}

static void testHyprland() {
    HyprlandFocus hyprland;
    check(hyprland.fd() == -1 && hyprland.window() == -1, "no Hyprland");
    hyprland.handleLine("activewindow>>kitty,notes, and more");
    const long first = hyprland.window();
    check(first >= 0 && hyprland.app() == "kitty", "window has focus");
    hyprland.handleLine("activewindowv2>>55d0c0a0");
    hyprland.handleLine("workspace>>2");
    check(hyprland.window() == first, "other events change nothing");
    hyprland.handleLine("activewindow>>org.keepassxc.KeePassXC,x");
    check(hyprland.window() != first && hyprland.app() == "org.keepassxc.KeePassXC", "it moves");
    hyprland.handleLine("activewindow>>,");
    check(hyprland.window() == -1, "no window has focus");
}

static void testNiri() {
    NiriFocus niri;
    check(niri.fd() == -1 && niri.window() == -1, "no niri");
    niri.handleLine(R"({"WindowsChanged":{"windows":[
        {"id":3,"title":"\"is_focused\":true","app_id":"Alacritty","is_focused":true},
        {"id":4,"title":"x","app_id":"org.keepassxc.KeePassXC","is_focused":false}]}})");
    check(niri.window() == 3 && niri.app() == "Alacritty", "initial focus");
    niri.handleLine(R"({"WindowFocusChanged":{"id":4}})");
    check(niri.app() == "org.keepassxc.KeePassXC", "focus moves");
    niri.handleLine(R"({"WindowFocusChanged":{"id":null}})");
    check(niri.window() == -1, "focus lost");
    niri.handleLine(
        R"({"WindowOpenedOrChanged":{"window":{"id":9,"title":"n","app_id":null,"is_focused":true}}})");
    check(niri.window() == 9 && niri.app().empty(), "new window without an app ID");
    niri.handleLine(R"({"WindowClosed":{"id":9}})");
    check(niri.window() == -1, "focused window closed");
    niri.handleLine("not json");
    niri.handleLine(R"({"SomethingNew":{"id":1}})");
    check(niri.window() == -1, "unknown events ignored");
}

static void testReading() {
    int pair[2];
    check(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) == 0, "socketpair");
    Keyboards keyboards;
    keyboards.adopt(pair[0]);
    std::string log;
    const auto send = [&](std::vector<std::array<int, 3>> list) {
        for (const auto& [type, code, value] : list) {
            input_event e{};
            e.type = static_cast<unsigned short>(type);
            e.code = static_cast<unsigned short>(code);
            e.value = value;
            check(write(pair[1], &e, sizeof e) == sizeof e, "write event");
        }
        log.clear();
        keyboards.dispatch(pair[0], [&](int code, int value) {
            log += std::to_string(code) + (value ? "+" : "-");
        });
    };
    send({{EV_KEY, 30, 1}, {EV_SYN, SYN_REPORT, 0}, {EV_KEY, 30, 0}, {EV_SYN, SYN_REPORT, 0}});
    check(log == "30+30-", "press and release");
    send({{EV_KEY, 29, 1}, {EV_SYN, SYN_DROPPED, 0}, {EV_KEY, 31, 1}, {EV_SYN, SYN_REPORT, 0},
          {EV_KEY, 32, 1}, {EV_SYN, SYN_REPORT, 0}});
    check(log == "29+29-32+", "dropped events let go of held keys");
    const size_t before = keyboards.count();
    close(pair[1]);
    send({});
    check(log == "32-" && keyboards.count() == before - 1, "unplugging lets go of held keys");
}

// Runs a child in its own terminal with the given modes and asks PromptWatch.
static bool promptSeen(bool echo, bool lines) {
    int master;
    const pid_t child = forkpty(&master, nullptr, nullptr, nullptr);
    if (child == 0) {
        termios t;
        tcgetattr(0, &t);
        t.c_lflag = (t.c_lflag & ~static_cast<tcflag_t>(ECHO | ICANON)) | (echo ? ECHO : 0) |
                    (lines ? ICANON : 0);
        tcsetattr(0, TCSANOW, &t);
        check(write(1, "x", 1) == 1, "child ready");
        pause();
        _exit(0);
    }
    char c;
    check(child > 0 && read(master, &c, 1) == 1, "child terminal");
    PromptWatch watch;
    const bool seen = watch.active() && watch.active();
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    close(master);
    return seen;
}

static void testPrompts() {
    if (PromptWatch().active()) {
        std::printf("a real password prompt is open, skipping the prompt test\n");
        return;
    }
    check(promptSeen(false, true), "password prompt is seen");
    check(!promptSeen(true, true), "ordinary program is not a prompt");
    check(!promptSeen(false, false), "shell or editor is not a prompt");
    check(!PromptWatch().active(), "nothing left once the prompt has gone");
}

static void testLockers() {
    check(isLocker("swaylock") && isLocker("i3lock"), "lock screens are known");
    check(!isLocker("swaylock-helper") && !isLocker("bash") && !isLocker(""), "others are not");
    if (LockerWatch().active()) {
        std::printf("the screen is really locked, skipping the lock screen test\n");
        return;
    }
    const pid_t child = fork();
    if (child == 0) {
        prctl(PR_SET_NAME, "swaylock");
        pause();
        _exit(0);
    }
    usleep(100'000);
    LockerWatch watch;
    check(watch.active(), "a running lock screen is seen");
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    check(!LockerWatch().active(), "and gone again");
}

// `test_linux focus` prints what has focus on the real desktop for a few
// seconds, to try out a window manager by hand or from tools/.
static int showFocus() {
    const auto focus = openFocusWatch();
    if (!focus) {
        std::printf("not supported\n");
        return 1;
    }
    std::string last;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (std::chrono::steady_clock::now() < end) {
        const std::string now = std::string(focus->name()) + ": " +
                                (focus->window() < 0 ? "no window" : focus->app());
        if (now != last)
            std::printf("%s\n", now.c_str());
        std::fflush(stdout);
        last = now;
        pollfd p{focus->fd(), POLLIN, 0};
        if (poll(&p, 1, 100) > 0 && !focus->read())
            return 1;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "focus")
        return showFocus();
    for (const char* name : {"NIRI_SOCKET", "SWAYSOCK", "I3SOCK", "HYPRLAND_INSTANCE_SIGNATURE"})
        unsetenv(name); // these tests must not talk to the real desktop
    testKeys();
    testNiri();
    testSway();
    testHyprland();
    testReading();
    testPrompts();
    testLockers();
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
