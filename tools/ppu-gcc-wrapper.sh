#!/bin/sh
# PSL1GHT's powerpc64-ps3-elf-gcc specs call `%:getenv(PSL1GHT /ppu/lib)`
# when linking. Pin it here so both CMake compile and link rules work even
# if the caller forgot to source env.sh.
RSX2D_BIN_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RSX2D_ROOT=$(dirname -- "$RSX2D_BIN_DIR")
if [ -z "$PSL1GHT" ] || [ ! -x "$PSL1GHT/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
  if [ -n "$PS3DEV" ] && [ -x "$PS3DEV/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
    PSL1GHT="$PS3DEV"
  elif [ -x "/opt/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc" ]; then
    PSL1GHT="/opt/ps3dev"
  else
    PSL1GHT="$RSX2D_ROOT/../ps3dev"
  fi
fi
export PSL1GHT
# PS3DK's current GCC specs resolve SDK archives through PS3DK while legacy
# PSL1GHT specs use PSL1GHT. Export both so the same wrapper supports either
# install layout.
if [ -z "$PS3DK" ] || [ ! -d "$PS3DK/ppu" ]; then
  if [ -d "$PSL1GHT/ps3dk/ppu" ]; then
    PS3DK="$PSL1GHT/ps3dk"
  else
    PS3DK="$PSL1GHT"
  fi
fi
export PS3DK
exec "${PSL1GHT}/ppu/bin/powerpc64-ps3-elf-gcc" "$@"
