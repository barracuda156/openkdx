#!/bin/sh
# Run an i386 KDX binary using the extracted sysroot (no root needed).
R=/home/sgr/barracuda/kdx/sysroot/root
exec $R/usr/lib/ld-linux.so.2 --library-path $R/lib/i386-linux-gnu:$R/usr/lib/i386-linux-gnu:$R/usr/lib "$@"
