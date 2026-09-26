#!/usr/bin/env sh

RSX2D_ROOT=$(pwd)
if [ ! -f "$RSX2D_ROOT/env.sh" ]; then
  printf '%s\n' "env.sh must be sourced from the rsx2d repo root: . ./env.sh" >&2
  return 1 2>/dev/null || exit 1
fi

# Prefix resolution, in order of preference: whatever the caller already
# exported, the distro ps3toolchain package (/opt/ps3dev), then a ps3dev
# checkout sitting next to this repo.
if [ -z "$PS3DEV" ] || [ ! -x "$PS3DEV/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
  if [ -x "/opt/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
    PS3DEV="/opt/ps3dev"
  else
    PS3DEV="$RSX2D_ROOT/../ps3dev"
  fi
fi
export PS3DEV
export PSL1GHT="$PS3DEV"
export PATH="$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin"

printf '%s\n' "rsx2d: PS3DEV=$PS3DEV"
if [ ! -x "$PS3DEV/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
  printf '%s\n' "rsx2d: WARNING no powerpc64-ps3-elf-gcc under $PS3DEV" >&2
  printf '%s\n' "rsx2d: install it with: yay -S --needed ps3toolchain" >&2
fi
