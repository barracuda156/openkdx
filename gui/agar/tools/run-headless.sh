#!/bin/sh
# Run kdx-agar without a window server: run-headless.sh BUILD_DIR [WxH] [options...]
set -e
build=$1; shift
size=1280x900
case ${1-} in [0-9]*x[0-9]*) size=$1; shift ;; esac
SDL_VIDEODRIVER=dummy DYLD_INSERT_LIBRARIES="$build/gui/agar/cursorshim.dylib" \
	exec "$build/gui/agar/kdx-agar" \
	--driver "sdl2fb(width=${size%x*}:height=${size#*x})" "$@"
