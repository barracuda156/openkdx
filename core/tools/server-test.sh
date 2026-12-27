#!/bin/sh
# Runs kdx-cli against openkdxd started on this machine and compares every
# transferred file with the original.
#
#   server-test.sh KDX_CLI OPENKDXD WORKDIR [PORT]
#
# WORKDIR is created and may be deleted afterwards. The server listens on
# 127.0.0.1 only and is stopped at the end.

if [ $# -lt 3 ]; then
	echo "usage: $0 KDX_CLI OPENKDXD WORKDIR [PORT]" >&2
	exit 2
fi
cli=$1
server_bin=$2
work=$3
port=${4:-10781}
big=${KDX_BIG_MB:-20}

mkdir -p "$work/root/files/sub" "$work/root/Uploads [UL]" "$work/local" "$work/got" || exit 1
cd "$work" || exit 1

printf 'HELLO KDX DOWNLOAD TEST 1234567890ABCDEF' > root/hello.txt
: > root/files/zero.bin
dd if=/dev/urandom of=root/files/one.bin bs=1 count=1 2>/dev/null
dd if=/dev/urandom of=root/files/mid.bin bs=200003 count=1 2>/dev/null
dd if=/dev/urandom of=root/files/big.bin bs=1048576 count="$big" 2>/dev/null
dd if=/dev/urandom of=local/up-big.bin bs=1048576 count="$big" 2>/dev/null
dd if=/dev/urandom of=local/up-mid.bin bs=70001 count=1 2>/dev/null
dd if=/dev/urandom of=local/up-guest.bin bs=4097 count=1 2>/dev/null
: > local/up-zero.bin

printf 'adminpass\n' > password
"$server_bin" --data data account add admin --class Administrator --password-file password || exit 1
"$server_bin" --share root --data data --bind 127.0.0.1 --port "$port" --name "live test" \
	> server.log 2>&1 < /dev/null &
server=$!
trap 'kill $server 2>/dev/null' EXIT
sleep 2

failed=0
run() {
	if ! "$cli" --login admin --password adminpass --name tester "127.0.0.1:$port" "$@"; then
		echo "FAILED: $*"
		failed=1
	fi
}
guest() {
	"$cli" --name visitor "127.0.0.1:$port" "$@"
}
same() {
	if cmp -s "$1" "$2"; then
		echo "same: $2"
	else
		echo "DIFFERENT: $1 $2"
		failed=1
	fi
}

run info -- users -- ls / -- ls /files -- stat /hello.txt -- stat
run get /hello.txt got/hello.txt -- get /files/zero.bin got/zero.bin \
	-- get /files/one.bin got/one.bin -- get /files/mid.bin got/mid.bin
run get /files/big.bin got/big.bin
same root/hello.txt got/hello.txt
for f in zero.bin one.bin mid.bin big.bin; do
	same "root/files/$f" "got/$f"
done

run mkdir /files/new -- put local/up-zero.bin /files/new -- put local/up-mid.bin /files/new
run put local/up-big.bin /files/new
for f in up-zero.bin up-mid.bin up-big.bin; do
	same "local/$f" "root/files/new/$f"
done

run rename /files/new/up-mid.bin renamed.bin -- mv /files/new/renamed.bin /files/sub \
	-- rm /files/new/up-zero.bin -- ls /files/new -- ls /files/sub \
	-- ln /hello.txt /files/sub -- get /files/sub/hello.txt got/alias.txt
[ -f root/files/sub/renamed.bin ] || { echo "MISSING: renamed.bin after move"; failed=1; }
[ ! -e root/files/new/up-zero.bin ] || { echo "STILL THERE: up-zero.bin after delete"; failed=1; }
same root/hello.txt got/alias.txt

run chat "hello from the live test" -- groups -- post 1 "A title" "A body" -- news 1 -- read 1 2

# A guest reads everywhere and writes only where the folder says so.
guest ls / -- get /hello.txt got/guest.txt || { echo "FAILED: guest read"; failed=1; }
same root/hello.txt got/guest.txt
guest put local/up-guest.bin "/Uploads [UL]" || { echo "FAILED: guest upload"; failed=1; }
same local/up-guest.bin "root/Uploads [UL]/up-guest.bin"
if guest put local/up-guest.bin /files 2>/dev/null; then
	echo "ALLOWED: a guest upload outside the upload folder"
	failed=1
fi
if guest rm /hello.txt 2>/dev/null && [ ! -e root/hello.txt ]; then
	echo "ALLOWED: a guest deleting a file"
	failed=1
fi
if "$cli" --login admin --password wrong "127.0.0.1:$port" info 2>/dev/null; then
	echo "ALLOWED: a wrong password"
	failed=1
fi

if [ $failed -eq 0 ]; then
	echo "server test passed"
else
	echo "server test FAILED"
	tail -20 server.log
fi
exit $failed
