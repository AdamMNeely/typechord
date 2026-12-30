#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <iostream>

#include "audio.h"
#include "platform.h"

static volatile std::sig_atomic_t gQuit = 0;

bool outputIsTerminal() { return isatty(STDOUT_FILENO); }

int runTerminal(WordAccumulator& engine, Synth& synth, const WordLogger& log) {
    termios saved;
    if (tcgetattr(STDIN_FILENO, &saved) != 0) {
        std::cerr << "--tty needs a terminal\n";
        return 1;
    }
    if (const auto error = startAudio(synth); !error.empty()) {
        std::cerr << "audio: " << error << "\n";
        stopAudio();
        return 1;
    }
    struct sigaction action {};
    action.sa_handler = [](int) { gQuit = 1; };
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);

    termios raw = saved;
    raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    std::cout << "Type to play. Ctrl+C quits.\n" << std::flush;

    while (!gQuit) {
        char bytes[64];
        const ssize_t n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0)
            break;
        if (bytes[0] == 27) { // Esc, arrows and other escape sequences
            engine.reset();
            continue;
        }
        for (ssize_t i = 0; i < n; ++i) {
            const char c = bytes[i];
            std::vector<SoundEvent> events;
            if (c == 4) { // Ctrl+D
                gQuit = 1;
            } else if (c == 127) {
                if (!engine.buffer().empty() || !log)
                    std::cout << "\b \b";
                events = engine.backspace();
            } else if (c == '\n' || (c >= 32 && c < 127)) {
                std::cout << c;
                events = engine.type(c);
            } else if (c == 8 || c == 23 || c == '\t') { // Ctrl+Backspace, Ctrl+W, Tab
                engine.reset();
            }
            for (const auto& e : events) {
                synth.play(e);
                if (log && e.kind == SoundEvent::Chord) {
                    std::cout << (c == '\n' ? "  " : "\n  ");
                    log(engine.report());
                }
            }
        }
        std::cout << std::flush;
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    stopAudio();
    std::cout << "\n";
    return 0;
}
