#!/bin/bash
# Builds and tests typechord in throwaway containers of several distros, all at
# once. Needs Docker. Usage: tools/test-distros.sh [name ...]
set -u
cd "$(dirname "$0")/.." || exit 1

debian="apt-get -qq update >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get -qq install -y \
  g++ cmake make pkg-config git ca-certificates libevdev-dev libxkbcommon-dev libudev-dev \
  libsystemd-dev libjson-c-dev libx11-dev xkb-data"
declare -A image=(
  [ubuntu24]=ubuntu:24.04 [ubuntu26]=ubuntu:26.04 [debian13]=debian:13 [fedora]=fedora:latest
  [arch]=archlinux:latest [opensuse]=opensuse/tumbleweed:latest [alpine]=alpine:latest)
declare -A setup=(
  [ubuntu24]="$debian libpipewire-0.3-dev libpulse-dev libasound2-dev" # SDL3 is built from source
  [ubuntu26]="$debian libsdl3-dev"
  # The extra programs are for tools/test-focus.sh.
  [debian13]="$debian libsdl3-dev xvfb i3-wm xterm sway foot"
  [fedora]="dnf -yq install gcc-c++ cmake make pkgconf SDL3-devel libevdev-devel \
    libxkbcommon-devel systemd-devel json-c-devel libX11-devel xkeyboard-config"
  [arch]="pacman -Syu --noconfirm --needed gcc cmake make pkgconf sdl3 libevdev libxkbcommon \
    systemd-libs json-c libx11 xkeyboard-config"
  [opensuse]="zypper -nq install gcc-c++ cmake make pkgconf SDL3-devel libevdev-devel \
    libxkbcommon-devel systemd-devel libudev-devel libjson-c-devel libX11-devel xkeyboard-config"
  [alpine]="apk add -q g++ cmake make pkgconf sdl3-dev libevdev-dev libxkbcommon-dev eudev-dev \
    elogind-dev json-c-dev libx11-dev linux-headers xkeyboard-config bash")

logs=$(mktemp -d)
names=("$@")
[ ${#names[@]} = 0 ] && names=("${!image[@]}")

run() {
  local name=$1 focus=true
  [ "$name" = debian13 ] && focus="bash /src/tools/test-focus.sh /tmp/b/typechord_linux_tests"
  docker run --rm --init --cpus 4 -v "$PWD:/src:ro" "${image[$name]}" sh -c "
    { ${setup[$name]}; } || { echo 'FAILED: packages'; exit 1; }
    c++ --version | head -1
    cmake -S /src -B /tmp/b || { echo 'FAILED: configure'; exit 1; }
    cmake --build /tmp/b -j4 || { echo 'FAILED: build'; exit 1; }
    DESTDIR=/tmp/i cmake --install /tmp/b --prefix /usr || { echo 'FAILED: install'; exit 1; }
    grep ExecStart /tmp/i/usr/share/systemd/user/typechord.service
    /tmp/i/usr/bin/typechord --demo > /tmp/demo && md5sum < /tmp/demo
    ctest --test-dir /tmp/b -j4 --output-on-failure || { echo 'FAILED: tests'; exit 1; }
    $focus || { echo 'FAILED: focus'; exit 1; }
    echo ALL OK" >"$logs/$name" 2>&1
  printf '%-10s %s\n' "$name" "$(tail -1 "$logs/$name")"
}

for name in "${names[@]}"; do run "$name" & done
wait
echo "logs: $logs"
