#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Accounts, logging in and the locked screen, with accounts that are only made up.
prog=${1:-./bryair-desktop}
dir=$(mktemp -d) || exit 1
export XDG_DATA_DIRS="$dir/none" XDG_CONFIG_HOME= XDG_DATA_HOME=
trap 'rm -rf "${dir:?}"' EXIT
bad=0

check() {
	if [ "$2" = "$3" ]; then
		echo "ok    $1"
	else
		echo "WRONG $1: \"$3\", not \"$2\""
		bad=1
	fi
}

# use NAME [OPTION]...: do what's on the input, with a home of its own
use() {
	name=$1
	shift
	mkdir -p "$dir/$name/.config/bryair-desktop"
	echo "live=0" >"$dir/$name/.config/bryair-desktop/settings"
	cat >"$dir/$name.t"
	HOME="$dir/$name" SHELL=/bin/sh "$prog" "$@" -t "$dir/$name.t" \
	    2>"$dir/$name.err"
	echo $? >"$dir/$name.rc"
}

# The first account: what's wrong with it is said, and nothing opens until it's
# right. The user name comes from the name.
# The keyboard is asked for first.
FIRST='check on
wait 100
key enter
wait 100
type Robin Reed
key enter
key enter
type sesame
key enter
type sesame
key enter
wait 500'

use gate -l <<END &
check on
wait 900
# None of these may do anything in front of the gate.
key super+t
key super+r
key alt+f2
key ctrl+alt+t
key ctrl+esc
key super
key print
type touch $dir/opened
key enter
wait 600
click 20 780
wait 300
shot $dir/gate.a
click 640 780 3
key super+e
key alt+tab
key alt+f4
wait 300
shot $dir/gate.b
END

use wrong -l <<END &
check on
wait 100
key enter
wait 100
type Robin Reed
key tab
key tab
type sesame
key tab
type other
key enter
wait 100
key super+t
wait 500
type touch $dir/wrong1
key enter
wait 300
# It asks for that one again, and what's typed replaces it.
type sesame
key enter
wait 500
key super+t
wait 500
type touch $dir/right1; exit
key enter
wait 500
END

use lock -l <<END &
$FIRST
key super+t
wait 500
type echo before >$dir/lock1
key super+l
wait 300
# The other window doesn't get this.
type nonsense
key enter
key super+t
type sesam
key enter
wait 200
key ctrl+alt+t
wait 300
type sesame
key enter
wait 400
key enter
wait 200
type exit
key enter
wait 300
END

# A new password, and the old one doesn't open it any more
use change -l <<END &
$FIRST
key super+i
wait 300
key up
key down
key down
key down
key down
key down
key down
wait 300
click 660 218
wait 300
type wrong
key enter
type mellon
key enter
type mellon
key enter
wait 200
type sesame
key enter
key enter
key enter
wait 400
key super+l
wait 200
type sesame
key enter
key super+t
wait 1700
type mellon
key enter
wait 300
key super+t
wait 500
type touch $dir/change1; exit
key enter
wait 500
END
wait

check "the login screen comes up" 0 "$(cat "$dir/gate.rc")"
check "no shortcut opens anything there" no \
    "$([ -e "$dir/opened" ] && echo yes || echo no)"
pictures=$(find "$dir/gate" -name '*.png' | wc -l)
check "nor takes a picture" 0 $((pictures))
check "two passwords that differ" "0 no yes" "$(cat "$dir/wrong.rc") $(
    [ -e "$dir/wrong1" ] && echo yes || echo no) $(
    [ -e "$dir/right1" ] && echo yes || echo no)"
check "the locked screen opens again" 0 "$(cat "$dir/lock.rc")"
check "and a window hears nothing in between" before \
    "$(cat "$dir/lock1" 2>/dev/null)"
check "a new password" "0 yes" "$(cat "$dir/change.rc") $(
    [ -e "$dir/change1" ] && echo yes || echo no)"
[ $bad = 0 ] || cat "$dir"/*.err
exit $bad
