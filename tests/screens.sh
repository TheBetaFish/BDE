#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Two screens that are only made up: windows, the bar and the pointer on them, and
# changing them in the settings. Pictures go to the folder that's the second word.
prog=${1:-./bryair-desktop}
pictures=$2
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

shot() {
	[ -z "$pictures" ] || echo "shot $pictures/$1.png"
}

kept() {
	grep '^screens=' "$1/.config/bryair-desktop/settings"
}

# use NAME SETTING: do what's on the input
use() {
	mkdir -p "$dir/$1/.config/bryair-desktop"
	printf 'live=0\n%s\n' "$2" >"$dir/$1/.config/bryair-desktop/settings"
	cat >"$dir/$1.t"
	HOME="$dir/$1" SHELL=/bin/sh BDE_MONITORS="1280x800/1024x768,800x600" \
	    "$prog" -t "$dir/$1.t" 2>"$dir/$1.err"
	echo $? >"$dir/$1.rc"
}

SMALLER='click 856 253
wait 400
key down
key enter'

# A window fills the screen that it's on. The size of the terminal says which.
use move "" <<END &
check on
wait 300
key super+t
wait 500
key super+up
wait 400
type stty size >$dir/one
key enter
wait 200
key super+down
move 1700 300
key super+t
wait 500
key super+up
wait 400
type stty size >$dir/two
key enter
wait 300
$(shot two-screens)
# There's nothing below the smaller one, so this is at its edge.
move 1700 790
click 1700 599
key super+right
wait 400
type stty size >$dir/three
key enter
wait 300
END

# In the settings: another size for the first, and keep it
use keep "" <<END &
check on
wait 300
key super+i
wait 300
key down
key down
key down
key down
key down
key down
key down
wait 400
$(shot settings-screens)
$SMALLER
wait 400
$(shot settings-try)
click 466 143
wait 300
END

# The same, but nobody says that it's good
use undone "" <<END &
check on
wait 300
key super+i
wait 300
key down
key down
key down
key down
key down
key down
key down
wait 400
$SMALLER
wait 16500
END
wait

use known "screens=HDMI 2, Test|1|800|600|60|1;HDMI 9, Gone|1|640|480|60|0;HDMI 1, Test|1|1024|768|60|0;" <<END
check on
wait 300
key super+t
wait 500
key super+up
wait 400
type stty size >$dir/size
key enter
wait 200
$(shot swapped)
END

check "nothing goes wrong" "0 0 0 0" "$(cat "$dir/move.rc" "$dir/keep.rc" \
    "$dir/known.rc" "$dir/undone.rc" | tr '\n' ' ' | sed 's/ $//')"
rows() { cut -d ' ' -f 1 "$1"; }
columns() { cut -d ' ' -f 2 "$1"; }
check "a big window is as big as its screen" yes \
    "$([ "$(columns "$dir/one")" -gt "$(columns "$dir/two")" ] &&
    [ "$(rows "$dir/one")" -gt "$(rows "$dir/two")" ] && echo yes)"
check "and half of one is half of that" yes \
    "$([ "$(columns "$dir/three")" -lt $(($(columns "$dir/two") * 6 / 10)) ] &&
    [ "$(rows "$dir/three")" = "$(rows "$dir/two")" ] && echo yes)"
check "what was set is used again, with the bar on the main one" yes \
    "$([ "$(rows "$dir/size")" -lt "$(rows "$dir/two")" ] && echo yes)"
check "another size that's kept" \
    "screens=HDMI 1, Test|1|1024|768|60|1;HDMI 2, Test|1|800|600|60|0;" \
    "$(kept "$dir/keep")"
check "and one that nobody keeps is undone" "screens=" "$(kept "$dir/undone")"
[ $bad = 0 ] || cat "$dir"/*.err
exit $bad
