# typechord

**Your words have a sound.** typechord turns each word you type into a melody and a chord, in any window on Linux.

Pieces of a word (`at`, `ta`, `ck`) play melody notes as you type, and finishing the word plays a chord built from them. The same word keeps the same musical shape, and ending a sentence can move the music to a new key.

## Build and test
Linux only for now. Needs a C++20 compiler (GCC 13 or newer is tested) and CMake 3.25+.

| Distro | Packages |
|---|---|
| Arch | `gcc cmake make pkgconf sdl3 libevdev libxkbcommon systemd-libs json-c libx11` |
| Fedora | `gcc-c++ cmake make pkgconf SDL3-devel libevdev-devel libxkbcommon-devel systemd-devel json-c-devel libX11-devel` |
| openSUSE | the Fedora list, with `libudev-devel libjson-c-devel` instead of `json-c-devel` |
| Debian 13, Ubuntu 26.04 | `g++ cmake make pkg-config libsdl3-dev libevdev-dev libxkbcommon-dev libudev-dev libsystemd-dev libjson-c-dev libx11-dev` |
| Ubuntu 24.04 | the same without `libsdl3-dev`, plus `git libpipewire-0.3-dev libpulse-dev libasound2-dev`; SDL3 is downloaded and built for you |
| Alpine | `g++ cmake make pkgconf sdl3-dev libevdev-dev libxkbcommon-dev eudev-dev elogind-dev json-c-dev libx11-dev linux-headers` |

```
cmake -B build && cmake --build build -j
ctest --test-dir build -j10
tools/test-distros.sh        # optional: the same in containers of all these distros
```

## Try it without any permissions
```
build/typechord --tty --log                    # play inside this terminal
build/typechord --demo "attack attack"         # print the notes, no sound
build/typechord --render out.wav "some text"   # write a WAV file
```

## Run it system-wide
Reading keyboards needs the `input` group. This lets **every** program you run read your keyboard, not just this one.
```
sudo usermod -aG input $USER     # then reboot
build/typechord --log            # test in the foreground
```
Logging out is often not enough, because the systemd user manager can keep running with the old groups.

To start it with your desktop:
```
cmake --install build --prefix ~/.local
systemctl --user daemon-reload
systemctl --user enable --now typechord
```
To stop that: `systemctl --user disable --now typechord`

Without systemd, add `typechord` to your desktop's list of startup programs instead. It then isn't restarted if it stops, and doesn't get the service's extra protections (no network, no swap).

### Desktops
Typing makes music on any desktop, X11 or Wayland. Linux has no common way to ask which window is active, so muting by app depends on the desktop:

| Desktop | `muted_apps` and muting when no window has focus | Lock screen |
|---|---|---|
| niri | yes | yes |
| sway, i3 | yes | yes |
| Hyprland | yes, but not yet tried on a real one | yes |
| Any X11 desktop | yes | yes |
| GNOME, KDE and others on Wayland | **no**, mute by hand | yes |

Locking is noticed through logind, or by spotting swaylock, hyprlock, waylock, gtklock, i3lock, slock, xsecurelock or xlock. If the service can't see the active window on sway or Hyprland, the desktop has to share its variables with systemd first: `systemctl --user import-environment SWAYSOCK HYPRLAND_INSTANCE_SIGNATURE`.

## Changing the sound
| Hotkey | Command | Switches |
|---|---|---|
| Ctrl+Alt+Shift+S | `typechord instrument` | next instrument: pluck, bell, music-box, organ, flute, chip, marimba, kalimba, guitar, harpsichord, strings, choir, brass, glass |
| Ctrl+Alt+Shift+A | `typechord instrument-back` | previous instrument |
| Ctrl+Alt+Shift+E | `typechord effect` | next effect: none, echo, reverb, chorus, tremolo, cathedral, phaser, spin, underwater, lofi, fuzz |
| Ctrl+Alt+Shift+W | `typechord effect-back` | previous effect |
| Ctrl+Alt+Shift+K | `typechord scale` | next scale, bright to dark: major-pentatonic, major, lydian, mixolydian, egyptian, dorian, kumoi, minor-pentatonic, blues, minor, harmonic-minor, hirajoshi, insen, phrygian, spanish |
| Ctrl+Alt+Shift+J | `typechord scale-back` | previous scale |
| Ctrl+Alt+Shift+R | `typechord defaults` | back to the settings file |
| Ctrl+Alt+Shift+1, 2, 3 (tap) | `typechord preset-1` ... | plays a saved preset |
| Ctrl+Alt+Shift+1, 2, 3 (hold 1 second) | `typechord save-1` ... | saves the current instrument, effect and scale |

Each plays a short preview. Saving plays three quick rising notes; an empty preset just knocks twice. Presets are kept in `~/.local/state/typechord/presets`. Other hotkey choices last until typechord restarts; to start with one, put it in the settings file. Hotkeys also reach the window you are in, so avoid them where an app uses the same keys.

## Muting and privacy
The same word always makes similar sounds, so **someone listening could learn something about a password you type.**

- Mute with Ctrl+Alt+Shift+M, or `typechord mute | unmute | toggle`. Falling notes = muted, rising notes = on.
- It mutes itself when the screen is locked, when no window has focus, in apps listed in `muted_apps` (on the desktops listed above), and while any local terminal is asking for a password (`sudo`, `ssh`, `passwd` ...).
- It **cannot** detect password fields in web pages or ordinary apps, or a `sudo` prompt on another machine over ssh. Mute by hand for those.
- It only holds the word being typed. That is wiped when the word ends, or after 5 seconds without a key press.
- Typed text is never saved or sent anywhere. `--log` only works in a terminal, and the service cannot open network connections, write crash dumps or be swapped to disk.

## Settings: `~/.config/typechord/config`
```
key = C                      # C, F#, Bb ...
scale = major-pentatonic     # or any scale listed under "Changing the sound"
instrument = pluck           # or any instrument listed under "Changing the sound"
effect = none                # or any effect listed there
bridge = on                  # change key after . ! or Enter (never after ?)
tick = off                   # quiet knock on every key
guess = 0.6                  # how sure to be before playing a piece early; 2 = never guess
melody_volume = 1.0          # 0 to 2
chord_volume = 1.0
layout = us                  # keyboard layout; leave out for the system default
muted_apps = keepass, bitwarden, 1password, seahorse, pinentry, polkit
```
The notes after `#` above are only explanations. In the real file, comments must be on their own line. Setting `muted_apps` replaces the built-in list, which is the one shown. Restart typechord after changes.

## How it works
- `tokenizer`: splits words, longest known piece first (`data/vocab.txt`).
- `predictor`: decides whether `in` is finished or about to become `ing`, from fixed word counts. It never learns, so results stay repeatable.
- `theory`: scales, piece-to-note mapping, chords, key changes.
- `state`: the word being typed. Each word is worked out as if typed alone; a note that would repeat the previous one is swapped for its companion (usually the fifth).
- `synth`: instruments and effects. `audio`: hands them to SDL.
- `app`: what each key and command does, muting, presets.
- `platform/linux`: everything that only works on Linux: keyboards, layout, active window, lock screen, password prompts, main loop. Another system needs its own folder that implements `platform.h` and `paths.h`.

## License
MIT, see [LICENSE](LICENSE).

`data/words.txt` is the top 20,000 words of Peter Norvig's `count_1w.txt` (https://norvig.com/ngrams/), plus a few programming keywords.
