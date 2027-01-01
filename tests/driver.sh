#!/bin/sh
# SPDX-License-Identifier: 0BSD
# What the settings say about the graphics card's driver, and the button that gets
# it. The card is made up.
prog=${1:-./bryair-desktop}
dir=$(mktemp -d) || exit 1
[ -n "$KEEP" ] || trap 'rm -rf "${dir:?}"' EXIT
mkdir -p "$dir/home/.config/bryair-desktop"
echo live=0 >"$dir/home/.config/bryair-desktop/settings"
bad=0
check() {	# name, expected, got
	if [ "$2" = "$3" ]; then
		echo "ok   $1"
	else
		echo "FAIL $1: expected \"$2\", got \"$3\""
		bad=1
	fi
}
show() {	# state, more of the script
	printf 'name=AMD Radeon RX 580\nstate=%s\n' "$1" >"$dir/card"
	{
		echo wait 300
		echo key super+i
		echo wait 300
		echo key down
		echo move 1 1
		echo wait 300
		echo shot "$dir/$1"
		[ -z "$2" ] || echo "$2"
	} >"$dir/script"
	HOME=$dir/home XDG_CONFIG_HOME='' XDG_DATA_HOME='' \
	    BDE_DRIVER=$dir/card "$prog" -t "$dir/script"
	check "$1: ends cleanly" 0 $?
	# Without the clock
	head -c 2400000 "$dir/$1" >"$dir/$1.upper"
}
show none
for state in works restart failed; do
	show $state
	cmp -s "$dir/none.upper" "$dir/$state.upper"
	check "$state: the page says so" 1 $?
done
cmp -s "$dir/works.upper" "$dir/restart.upper"
check "they say different things" 1 $?
show missing "click 500 415
move 1 1
wait 300
shot $dir/getting"
check "the button asks for the driver" asked "$(sed -n 3p "$dir/card")"
head -c 2400000 "$dir/getting" >"$dir/getting.upper"
cmp -s "$dir/missing.upper" "$dir/getting.upper"
check "and the page says that it's on its way" 1 $?
exit $bad
