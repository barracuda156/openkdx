# Running the original KDX binaries on a modern host

The original client/server are 32-bit i386 ELF binaries (GCC 3.x, libstdc++.so.5,
built for glibc 2.2). They run unmodified on a modern x86_64 Linux host with no
root, using an extracted i386 sysroot.

## Build the sysroot (no root needed)

Download these i386 `.deb` packages and extract them with `dpkg-deb -x <deb> sysroot/root`:

- glibc `libc6`, `libgcc-s1`, `libstdc++6` (Ubuntu i386)
- `libstdc++5` (Debian archive — the binaries need the GCC 3 C++ ABI)
- X11 client libs for the GUI client: `libx11-6`, `libxcb1`, `libxau6`,
  `libxdmcp6`, `libbsd0`, `libmd0`

Then the wrappers resolve against `sysroot/root`:

- `run32.sh  <binary> [args]` — run via the sysroot's `ld-linux.so.2`.
- `run32dbg.sh <binary>` — for binaries whose `PT_INTERP` was patched to a short
  path (`/tmp/l/ld.so`), so a debugger treats them as the main program.
- `gdb32.sh` — launch a user-extracted gdb (extract the `gdb` deb plus its
  `libbabeltrace1`, `libipt2`, `libsource-highlight4t64`, `libdebuginfod1t64`).

Edit the `R=` path at the top of each script to point at your `sysroot/root`.

## Keeping the server on 127.0.0.1

The server listens on every interface and has no setting for it. `bindlo.c` is
a preload library that redirects its `bind()` to the loopback address:

    gcc -m32 -shared -fPIC -nostdlib -O1 -o bindlo.so research/bindlo.c
    LD_PRELOAD=$PWD/bindlo.so research/run32.sh ./KDXServer.lexe

The server still prints the machine's addresses when it starts; `ss -ltn`
shows where it really listens. On its first run it asks on standard input for
an administrator login, a password (twice) and whether guests may connect.

## Headless GUI client

The client is an X11 app with a custom toolkit and **no window-manager
dependency**, but it needs an X server. Use Xvfb (extract the `xvfb` deb and its
deps; patch the compiled-in `xkbcomp` lookup dir to a writable path if needed):

    Xvfb :99 -screen 0 1280x900x24 -nolisten tcp &
    DISPLAY=:99 ./run32.sh ./KDXClient.lexe

Drive it with `tools/xctl.py` (python-xlib + Pillow): `shot`, `click X Y`,
`type TEXT`, `focus [title]`, `key NAME`. Because there is no window manager,
`xctl.py` sets X input focus explicitly before typing.
