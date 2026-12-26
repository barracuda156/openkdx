#!/bin/sh
# Start kadexd on 127.0.0.1 for the headless scripts: test-server.sh DIR [PORT]
# Shares DIR/root, which is filled with a small tree the first time. Accounts:
# guest with no password, and admin with the password in $ADMIN_PASSWORD
# (default adminpw). The server is $KADEXD, default ~/kadextest/out/kadexd.
# Its greeting has ASCII art, a line wider than 64 columns and characters
# beyond ASCII.
set -e
dir=${1:?usage: test-server.sh DIR [PORT]}
port=${2:-10777}
kadexd=${KADEXD:-$HOME/kadextest/out/kadexd}
password=${ADMIN_PASSWORD:-adminpw}

# A sparse file of $2 kilobytes.
sized() {
	dd if=/dev/zero of="$1" bs=1024 count=0 seek="$2" 2>/dev/null
}

mkdir -p "$dir"
dir=$(cd "$dir" && pwd)
if [ ! -d "$dir/root" ]; then
	tree=$dir/root.new
	rm -rf "$tree"
	mkdir -p "$tree/audio zone/live sets" "$tree/downloads/big list" "$tree/downloads/mac" \
		"$tree/downloads/windows" "$tree/hotline and kdx archive" "$tree/server info"
	echo "Files for the kdx-agar scripts." > "$tree/readme.txt"
	sized "$tree/KDXClient.sit" 2150
	sized "$tree/footage.mov" 262144
	sized "$tree/audio zone/theme.mp3" 4301
	sized "$tree/audio zone/live sets/2002-11-08 warehouse.mp3" 57344
	sized "$tree/downloads/index.html" 18
	sized "$tree/downloads/mac/StuffIt Expander.sit" 3174
	sized "$tree/downloads/windows/setup.exe" 891
	sized "$tree/hotline and kdx archive/KDXServer.zip" 1434
	echo "привет" > "$tree/hotline and kdx archive/привет.txt"
	echo "Be nice." > "$tree/server info/rules.txt"
	# 5000 entries, numbered so that the order shows in the list.
	i=1
	while [ $i -le 5000 ]; do
		case $i in
		?) n=000$i ;;
		??) n=00$i ;;
		???) n=0$i ;;
		*) n=$i ;;
		esac
		echo "item $n" > "$tree/downloads/big list/item $n.dat"
		i=$((i + 1))
	done
	mv "$tree" "$dir/root"
fi

greeting=$(cat <<'END'
  #   #  ####   #   #       ###    ####   ###   ####
  #  #   #   #   # #       #   #  #      #   #  #   #
  ###    #   #    #        #####  #  ##  #####  ####
  #  #   #   #   # #       #   #  #   #  #   #  #  #
  #   #  ####   #   #      #   #   ###   #   #  #   #

                                   ... a test server
===[ read me ]==================================================
This line is wider than sixty-four columns on purpose, so that the window has to wrap it.
Beyond ASCII: café, Ærø, привет, ┌─┐ ░▒▓
================================================================
END
)

"$kadexd" --listen "127.0.0.1:$port" --root "$dir/root" --name "kdx-agar test" \
	--greeting "$greeting" --account guest::guest --admin admin --admin-password "$password" \
	< /dev/null > "$dir/kadexd.log" 2>&1 &
echo $! > "$dir/kadexd.pid"
sleep 1
if ! kill -0 "$(cat "$dir/kadexd.pid")" 2>/dev/null; then
	cat "$dir/kadexd.log" >&2
	exit 1
fi
echo "kadexd on 127.0.0.1:$port, log in $dir/kadexd.log"
echo "stop it with: kill $(cat "$dir/kadexd.pid")"
