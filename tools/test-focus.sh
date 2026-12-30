#!/bin/bash
# Checks window tracking against real window managers on invisible screens. Run
# by test-distros.sh in a container. Usage: test-focus.sh path/to/typechord_linux_tests
set -u
tests=$1
export XDG_RUNTIME_DIR=$(mktemp -d)
unset WAYLAND_DISPLAY NIRI_SOCKET SWAYSOCK I3SOCK
failed=0

# Window One is open. Two opens and closes while we watch, then One closes.
watch() { # name, command that opens a window with the given app name
  local name=$1 open=$2
  $open One & local one=$!
  sleep 1.5
  "$tests" focus >"/tmp/focus-$name" 2>&1 & local watcher=$!
  sleep 0.5
  $open Two & local two=$!
  sleep 1
  kill $two; sleep 0.5; kill $one
  wait $watcher
  local seen; seen=$(tr '\n' ';' <"/tmp/focus-$name")
  seen=${seen#"$name: no window;"} # until the first answer arrives
  if [ "$seen" = "$name: One;$name: Two;$name: One;$name: no window;" ]; then
    echo "focus $name ok"
  else
    echo "focus $name WRONG: $seen"; failed=1
  fi
}

xterm_as() { exec xterm -class "$1" -e sleep 60; }
foot_as() { exec foot --app-id "$1" sleep 60; }

Xvfb :9 >/dev/null 2>&1 &
sleep 1
export DISPLAY=:9
i3 -c /dev/null >/dev/null 2>&1 &
sleep 1
watch X11 xterm_as
export I3SOCK=$(i3 --get-socketpath)
watch sway xterm_as # i3 speaks the same language as sway
unset I3SOCK DISPLAY

export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman LC_ALL=C.UTF-8
sway -c /dev/null >/tmp/sway.log 2>&1 &
sleep 2
export SWAYSOCK=$(ls "$XDG_RUNTIME_DIR"/sway-ipc.* | head -1)
export WAYLAND_DISPLAY=$(basename "$(ls "$XDG_RUNTIME_DIR"/wayland-? | head -1)")
watch sway foot_as
exit $failed
