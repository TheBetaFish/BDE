#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Joins networks and changes the sound, both made up. What the desktop would ask
# of the system is in files.
prog=${1:-./bryair-desktop}
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
[ -n "$KEEP" ] || trap 'rm -rf "${dir:?}"' EXIT
mkdir -p "$dir/home/.config/bryair-desktop" "$dir/net"
echo live=0 >"$dir/home/.config/bryair-desktop/settings"

cat >"$dir/net/state" <<END
wifi Harbor 7 192.168.1.23
wire ue0 0
spot Harbor 4 locked known
spot Garden_House 3 locked
spot Cafe 3
spot Office-5G 2 locked strange
END

# The bar is at the bottom of 1280x800, with the network and the speaker left of the
# clock. In the network's menu, the arrow keys go through what can be chosen.
{
	echo wait 300
	# The one with a password: too short, then a good one
	echo click 1080 785
	echo wait 300
	echo shot "$dir/menu"
	echo click 1140 630
	echo wait 300
	echo type short
	echo key enter
	echo wait 200
	echo type erlongpass
	echo key enter
	echo wait 300
	# The one without: right away
	echo click 1080 785
	echo wait 300
	echo click 1140 655
	echo wait 300
	echo key esc
	# Louder twice and quieter once, mute and back
	echo key louder
	echo key louder
	echo key quieter
	echo wait 100
	echo key mute
	echo wait 100
	echo shot "$dir/mute"
	# The wheel over the speaker
	echo move 1110 785
	echo wheel 1
	echo wait 1700
	echo shot "$dir/bar"
	# The speaker's panel closes with Escape and leaves the volume alone
	echo click 1110 785
	echo wait 300
	echo shot "$dir/panel"
	echo key esc
	echo wait 300
	# The settings follow the keys, once the display is gone
	echo key super+i
	echo wait 300
	echo key down
	echo key down
	echo key down
	echo key down
	echo wait 300
	echo shot "$dir/settings1"
	echo key quieter
	echo wait 1700
	echo shot "$dir/settings2"
	echo key louder
	echo wait 1700
	echo shot "$dir/settings3"
} >"$dir/script"
echo "50 0 60 0" >"$dir/sound"
HOME=$dir/home XDG_CONFIG_HOME='' XDG_DATA_HOME='' BDE_NET=$dir/net \
    BDE_SOUND=$dir/sound "$prog" -t "$dir/script"
status=$?

bad=0
check() {	# name, expected, got
	if [ "$2" = "$3" ]; then
		echo "ok   $1"
	else
		echo "FAIL $1: expected \"$2\", got \"$3\""
		bad=1
	fi
}
asked() { sed -n "$1p" "$dir/net/asked" 2>/dev/null; }
check "ends cleanly" 0 $status
check "a network with a password" "join [Garden_House] [erlongpass]" \
    "$(asked 1)"
check "a network without one" "join [Cafe] []" "$(asked 2)"
check "nothing else is asked for" "" "$(asked 3)"
# Making it louder also ends being mute.
check "the volume" "60 0 60 0" "$(cat "$dir/sound")"
[ ! -s "$dir/menu" ] || cmp -s "$dir/menu" "$dir/bar"
check "the menu shows" 1 $?
cmp -s "$dir/mute" "$dir/bar"
check "mute shows" 1 $?
cmp -s "$dir/panel" "$dir/bar"
check "the panel shows" 1 $?

# Only the upper part, without the clock and the display of how loud it is
for n in 1 2 3; do
	head -c 1920000 "$dir/settings$n" >"$dir/upper$n"
done
cmp -s "$dir/upper1" "$dir/upper2"
check "the settings follow the keys" 1 $?
cmp -s "$dir/upper1" "$dir/upper3"
check "and back" 0 $?

# A password becomes the key that others get from it, too: this one is from the
# standard, IEEE 802.11, annex J.
if [ -x "$here/key" ]; then
	check "from a password to a key" \
	    f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e \
	    "$("$here/key" password IEEE)"
	# This one was worked out with Python's hashlib.
	check "the longest" \
	    ecee0de0bb8bc0c76c6e592f76674d1b542d93bdb4808477b5bea9a579f74505 \
	    "$("$here/key" "$(printf %063d 0)" "$(printf %032d 1)")"
fi
exit $bad
