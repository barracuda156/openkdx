#!/bin/sh
# Run a PT_INTERP-patched (/tmp/l/ld.so) i386 KDX binary directly, so gdb sees it as the main program.
export LD_LIBRARY_PATH=/home/sgr/barracuda/kdx/sysroot/root/lib/i386-linux-gnu:/home/sgr/barracuda/kdx/sysroot/root/usr/lib/i386-linux-gnu:/home/sgr/barracuda/kdx/sysroot/root/usr/lib
exec "$@"
