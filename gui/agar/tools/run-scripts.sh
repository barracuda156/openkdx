#!/bin/sh
# Run the headless scripts against a fresh test server:
#   run-scripts.sh BUILD_DIR OUT_DIR [SCRIPT...]
# One line per script with its exit status; captures and logs in OUT_DIR/SCRIPT.
# The tracker script runs only if TRACKER=HOST:PORT names a tracker.
# The test server's files are kept in OUT_DIR/../srv between runs.
set -u
build=$1; out=$2; shift 2
only="$*"
cd "$(dirname "$0")/../../.." || exit 1
tools=gui/agar/tools
port=${PORT:-10777}; addr=127.0.0.1:$port; cli=$build/core/kdx-cli
mkdir -p "$out" || exit 1
out=$(cd "$out" && pwd)
srv=$(cd "$out/.." && pwd)/srv

server_pid() { ps ax | grep "[k]adexd --listen $addr" | awk '{print $1}'; }
old=$(server_pid)
[ -n "$old" ] && { echo "a server is already on $addr (pid $old)" >&2; exit 1; }
$tools/test-server.sh "$srv" $port > /dev/null || exit 1
sleep 1

run() {
	name=$1; shift
	d=$out/$name
	[ -d "$d" ] && chmod -R u+rwx "$d" && rm -rf "$d"
	mkdir -p "$d/home"
	HOME=$d/home $tools/run-headless.sh $build 1280x900 --script $name --shot-dir "$d" \
		--address-book "$d/book.txt" "$@" > "$d/out.log" 2>&1
	echo "$name exit $? captures $(ls "$d" | grep -c png)"
}
want() {
	[ -z "$only" ] && return 0
	case " $only " in *" $1 "*) return 0 ;; esac
	return 1
}

want windows && run windows
want clipboard && run clipboard
want input && run input
want quit && run quit
want shortcuts && run shortcuts
want connect && run connect --script-address $addr
want connect-fail && run connect-fail
want addressbook && run addressbook --script-address $addr
want menus && run menus --script-address $addr
# With TRACKER=HOST:PORT, a tracker to read; the original's has eight groups.
if [ -n "${TRACKER:-}" ] && want tracker; then
	KDX_SCRIPT_SERVER=$addr run tracker --script-address "$TRACKER"
fi
want browse && run browse --server $addr
want list && run list --server $addr --path "/downloads/big list"
want chat && run chat --server $addr
want real && run real --server $addr
want greeting && run greeting --server $addr
want transfers && run transfers --server $addr --login admin --password adminpw
want fileops && run fileops --server $addr --login admin --password adminpw
want news && run news --server $addr
if want users; then
	($cli --name "Second User" $addr listen 40 > "$out/second-user.log" 2>&1 &)
	sleep 2
	run users --server $addr
fi
if want messages; then
	(sleep 5
	 id=$($cli $addr users | awk '$2 == "kdx-agar" { print $1 }')
	 ($cli --name alice $addr sleep 1 -- pm $id "hello from alice" -- listen 22 > "$out/alice.log" 2>&1 &)
	 ($cli --name bob $addr sleep 8 -- pm $id "bob here, are you there?" -- listen 14 > "$out/bob.log" 2>&1 &)
	 ($cli --name carol $addr listen 24 > "$out/carol.log" 2>&1 &)) &
	run messages --server $addr --name kdx-agar
	sleep 3
fi
kill $(server_pid)
