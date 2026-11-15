#!/bin/bash
# JIT work (notes/jit-thumb2-plan.md): UXP's SpiderMonkey as a Windows Phone 8.1 ARM shell WITH the
# ARM JIT backend (Baseline + Ion) and the jsapi-tests, in its own object folder so the
# interpreter-only build (configure-js.sh, C:\rfx\obj-js) stays as it is.
# Run inside MozillaBuild:  C:\mozilla-build\msys2\usr\bin\bash.exe -l /c/rfx/retrofox/scripts/configure-js-jit.sh
# Build:  OBJ=/c/rfx/obj-js-jit bash /c/rfx/retrofox/scripts/build-js.sh
set -e
source /c/rfx/retrofox/scripts/phone-env.sh
OBJ=/c/rfx/obj-js-jit
generate_configure "$SRC/js/src"

mkdir -p "$OBJ"
cd "$OBJ"
export OLD_CONFIGURE="$SRC/js/src/old-configure"
python3 "$SRC/configure.py" --enable-project=js \
  --host=x86_64-pc-mingw32 \
  --target=arm-pc-mingw32 \
  --enable-ion \
  --disable-ctypes \
  --enable-tests \
  --disable-jemalloc \
  --disable-shared-js \
  --enable-optimize \
  --disable-debug \
  "$@"
