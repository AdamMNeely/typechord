#!/bin/bash
# Builds the Arch package in a clean container, installs it and tries it.
# Needs Docker. Usage: tools/test-package.sh folder-with-PKGBUILD
set -eu
folder=$(realpath "$1")
docker run --rm --init --cpus 8 -v "$folder:/pkg:ro" archlinux:latest bash -euc '
  pacman -Syu --noconfirm --needed base-devel namcap >/dev/null 2>&1
  useradd -m builder
  echo "builder ALL=(ALL) NOPASSWD: ALL" >/etc/sudoers.d/builder
  cp -r /pkg /home/builder/pkg && chown -R builder /home/builder/pkg
  cd /home/builder/pkg
  sudo -u builder makepkg -s --noconfirm >/tmp/log 2>&1 || { tail -40 /tmp/log; exit 1; }
  grep -E "tests passed|WARNING|warning:" /tmp/log || true
  echo "--- namcap"; namcap PKGBUILD ./*.pkg.tar.zst
  echo "--- install"; pacman -U --noconfirm ./*.pkg.tar.zst 2>&1 | grep -A12 "==>"
  pacman -Ql typechord | grep -v "/$"
  grep ExecStart /usr/share/systemd/user/typechord.service
  typechord --demo | md5sum
  typechord --render /tmp/a.wav "hello world"
  echo "--- .SRCINFO"; sudo -u builder makepkg --printsrcinfo'
