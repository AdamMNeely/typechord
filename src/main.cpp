#include <poll.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "audio.h"
#include "config.h"
#include "daemon.h"

static const char* kUsage = R"(typechord - turns typing into music

  typechord                          play while you type in any window
  typechord mute | unmute | toggle   control the running typechord
  typechord instrument | effect | scale   switch to the next one
  typechord instrument-back | effect-back | scale-back   the previous one
  typechord save-1 | preset-1        save the current sound, or play it (1 to 3)
  typechord defaults                 back to the sound in the settings file
  typechord --tty                  play while you type in this terminal
  typechord --demo ["text"]          print the notes for sample sentences (no sound)
  typechord --render FILE.wav "text" write the music for some text to a WAV file

Options:
  --log                              print pieces and notes per word (terminal only)
  --set name=value                   override a setting, e.g. --set key=F#
Settings: key, scale, instrument, effect, bridge, tick, guess, melody_volume,
          chord_volume, layout, muted_apps
Settings file: ~/.config/typechord/config
)";

static std::string describe(const WordReport& r) {
    std::string s = r.word + " -> [";
    for (size_t i = 0; i < r.pieces.size(); ++i)
        s += (i ? ", " : "") + r.pieces[i];
    s += "]  melody";
    for (size_t i = 0; i < r.played.size(); ++i) {
        s += " " + noteName(r.played[i]) + "(" + std::to_string(r.played[i]) + ")";
        if (r.played[i] != r.solo[i]) // swapped to avoid repeating the last note
            s += "[not " + noteName(r.solo[i]) + "]";
    }
    s += "  chord";
    for (const int n : r.chord)
        s += " " + noteName(n) + "(" + std::to_string(n) + ")";
    if (r.cadence)
        s += "  cadence";
    if (!(r.nextKey == r.key))
        s += "  bridge " + r.key.name() + " => " + r.nextKey.name();
    return s;
}

static bool hasChord(const std::vector<SoundEvent>& events) {
    return std::any_of(events.begin(), events.end(),
                       [](const SoundEvent& e) { return e.kind == SoundEvent::Chord; });
}

static int demo(WordAccumulator& engine, const std::string& text) {
    const std::vector<std::string> samples = {
        "I attack attack, a x. ",
        "The internationalization of singing is interesting. Is it interesting? Yes! ",
        "return foo.bar(index) != nullptr;\n",
        "attack attack\n",
    };
    std::cout << "home: " << engine.key().name() << "\n";
    for (const auto& line : text.empty() ? samples : std::vector<std::string>{text + "\n"}) {
        std::cout << "\n" << line << (line.back() == '\n' ? "" : "\n");
        for (const char c : line)
            if (hasChord(engine.type(c)))
                std::cout << "  " << describe(engine.report()) << "\n";
    }
    return 0;
}

static int renderWav(WordAccumulator& engine, Synth& synth, const std::string& path,
                     const std::string& text) {
    constexpr int keyFrames = kSampleRate * 11 / 100; // 110 ms per key, about 110 wpm
    std::vector<float> audio;
    const auto advance = [&](int frames) {
        const size_t at = audio.size();
        audio.resize(at + 2 * static_cast<size_t>(frames));
        synth.render(audio.data() + at, frames);
    };
    for (const char c : text + "\n") {
        for (const auto& e : engine.type(c))
            synth.play(e);
        advance(keyFrames);
    }
    advance(2 * kSampleRate);

    float peak = 0;
    std::vector<int16_t> pcm;
    pcm.reserve(audio.size());
    for (const float s : audio) {
        peak = std::max(peak, std::abs(s));
        pcm.push_back(static_cast<int16_t>(std::lround(s * 32767)));
    }
    std::ofstream out(path, std::ios::binary);
    const auto u32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    const auto u16 = [&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
    const auto bytes = static_cast<uint32_t>(pcm.size() * 2);
    out << "RIFF";
    u32(36 + bytes);
    out << "WAVEfmt ";
    u32(16);
    u16(1);
    u16(2);
    u32(kSampleRate);
    u32(kSampleRate * 4);
    u16(4);
    u16(16);
    out << "data";
    u32(bytes);
    out.write(reinterpret_cast<const char*>(pcm.data()), bytes);
    out.close();
    if (!out) {
        std::cerr << "could not write " << path << "\n";
        return 1;
    }
    std::cout << path << ": " << audio.size() / 2 / static_cast<double>(kSampleRate)
              << " s, peak " << peak << "\n";
    return 0;
}

static volatile std::sig_atomic_t gQuit = 0;

static int tty(WordAccumulator& engine, Synth& synth, bool log) {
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
            for (const auto& e : events)
                synth.play(e);
            if (log && hasChord(events))
                std::cout << (c == '\n' ? "" : "\n") << "  " << describe(engine.report()) << "\n";
        }
        std::cout << std::flush;
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    stopAudio();
    std::cout << "\n";
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && isCommand(argv[1]))
        return sendCommand(argv[1]);

    Config config = loadConfig();
    std::string mode;
    std::vector<std::string> args;
    bool log = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--log") {
            log = true;
        } else if (a == "--set" && i + 1 < argc) {
            const std::string setting = argv[++i];
            const auto eq = setting.find('=');
            const std::string error =
                eq == std::string::npos
                    ? "--set needs name=value"
                    : applySetting(config, setting.substr(0, eq), setting.substr(eq + 1));
            if (!error.empty()) {
                std::cerr << error << "\n";
                return 2;
            }
        } else if (mode.empty() && (a == "--tty" || a == "--demo" || a == "--render")) {
            mode = a;
        } else if (!mode.empty() && !a.starts_with("--")) {
            args.push_back(a);
        } else {
            std::cerr << kUsage;
            return a == "--help" ? 0 : 2;
        }
    }

    const Tokenizer tokenizer;
    const Predictor predictor(tokenizer);
    WordAccumulator engine(tokenizer, predictor, config.engine);
    Synth synth(config.melodyVolume, config.chordVolume);
    synth.setInstrument(config.instrument);
    synth.setEffect(config.effect);

    if (mode == "--demo" && args.size() <= 1)
        return demo(engine, args.empty() ? "" : args[0]);
    if (mode == "--render" && args.size() == 2)
        return renderWav(engine, synth, args[0], args[1]);
    if (mode == "--tty" && args.empty())
        return tty(engine, synth, log);
    if (mode.empty()) {
        if (log && !isatty(STDOUT_FILENO)) {
            std::cerr << "--log only works in a terminal, so typed words never end up in a file "
                         "or the system journal\n";
            return 2;
        }
        WordLogger logger;
        if (log)
            logger = [](const WordReport& r) { std::cout << describe(r) << std::endl; };
        // Keys typed into this terminal would be echoed in the middle of the log.
        termios saved;
        const bool hideTyping = log && tcgetattr(STDIN_FILENO, &saved) == 0;
        if (hideTyping) {
            termios quiet = saved;
            // Not ECHO alone: that is how password prompts look, and we would
            // silence ourselves.
            quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON);
            tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
        }
        const int result = runDaemon(engine, synth, config, logger);
        if (hideTyping)
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved); // also drops what was typed meanwhile
        return result;
    }
    std::cerr << kUsage;
    return 2;
}
