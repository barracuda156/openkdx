#!/bin/sh
# gdb (user-extracted) wrapper; keeps any LD_LIBRARY_PATH set by the caller (for the inferior).
export LD_LIBRARY_PATH=/home/sgr/barracuda/kdx/sysroot/gdbroot/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export PYTHONPATH=/home/sgr/barracuda/kdx/sysroot/gdbroot/usr/share/gdb/python
exec /home/sgr/barracuda/kdx/sysroot/gdbroot/usr/bin/gdb -data-directory /home/sgr/barracuda/kdx/sysroot/gdbroot/usr/share/gdb "$@"
