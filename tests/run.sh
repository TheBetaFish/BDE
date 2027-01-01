#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Uses the desktop without a screen, and checks what came of it.
prog=${1:-./bryair-desktop}
dir=$(mktemp -d) || exit 1
export XDG_DATA_DIRS="$dir/none"	# not the apps of this computer
trap 'rm -rf "${dir:?}"' EXIT
mkdir "$dir/home" "$dir/home/alpha" "$dir/home/beta"
echo "a note" >"$dir/home/note.txt"
echo "old" >"$dir/home/old.txt"

cat >"$dir/script" <<END
check on
wait 100
# Typing, with shift, and the size of the window
key super+t
wait 400
type echo 'Hello, World! {[<|>]}' >$dir/typed; stty size >$dir/size1
key enter
wait 300
key super+up
wait 300
type stty size >$dir/size2
key enter
# Copy a line by clicking it three times, and paste it
type clear; echo copy_this_word
key enter
wait 900
double 40 42
wait 200
key ctrl+shift+c
wait 200
type echo 
hold ctrl
hold shift
key v
let shift
let ctrl
type  >$dir/pasted
key enter
# Control characters, and what a terminal answers
type sleep 100
key enter
wait 200
key ctrl+c
type stty -icanon -echo min 3 time 5; printf '\\033[5;7H\\033[6n'; dd bs=6 count=1 2>/dev/null | od -An -c >$dir/where; stty sane
key enter
wait 1000
type exit
key enter
wait 200
# Files: open the text file, change it, save it, and close it
key super+e
wait 200
type n
key enter
wait 300
type changed
key enter
key ctrl+z
key ctrl+y
key ctrl+s
wait 100
key super+q
wait 200
# Copy it, rename the folder, and throw the old one away
type n
key ctrl+c
key ctrl+v
wait 600
type a
key f2
wait 100
type gamma
key enter
wait 200
type o
key delete
wait 200
key super+q
wait 100
# The calculator, and what it worked out on the clipboard, into a terminal
key super
type calc
key enter
wait 200
type 2+3*4^2/(1+3)-50%
key enter
key ctrl+c
key super+q
key super+t
wait 400
type echo 
key ctrl+shift+v
type  >$dir/sum
key enter
wait 200
key super+q
wait 200
# A right click has a menu of its own: the second one is the next background
click 900 300 3
wait 200
key down
key down
key enter
wait 100
# The fourth one is dark mode
click 900 300 3
wait 200
key down
key down
key down
key down
key enter
wait 600
# Quit from the menu
key super
type quit
key enter
wait 5000
type the desktop should have ended before this
shot $dir/late
END
HOME=$dir/home XDG_CONFIG_HOME='' XDG_DATA_HOME='' SHELL=/bin/sh PS1='$ ' \
    "$prog" -t "$dir/script"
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
get() { cat "$dir/$1" 2>/dev/null; }
check "ends cleanly" 0 $status
check "typing" "Hello, World! {[<|>]}" "$(get typed)"
check "size of a terminal" "25 80" "$(get size1)"
check "size when maximized" "37 139" "$(get size2)"
check "copy and paste" "copy_this_word" "$(get pasted)"
check "where the cursor is" '033 [ 5 ; 7 R' "$(get where | xargs)"
check "the editor saves" "changed a note" "$(get home/note.txt | xargs)"
check "copies a file" "changed a note" "$(get "home/note 2.txt" | xargs)"
check "renames a folder" "beta gamma" \
    "$(cd "$dir/home" && echo $(ls -d */ | tr -d /))"
check "moves to the trash" "old" "$(get home/.local/share/Trash/files/old.txt)"
check "the trash knows where from" "Path=$dir/home/old.txt" \
    "$(get home/.local/share/Trash/info/old.txt.trashinfo | grep Path)"
check "the calculator" "13.5" "$(get sum)"
check "another background is saved" "wallpaper=1" \
    "$(get home/.config/bryair-desktop/settings | grep wallpaper=)"
check "dark mode is saved" "dark=1" \
    "$(get home/.config/bryair-desktop/settings | grep dark=)"
check "quits from the menu" "" "$(ls "$dir/late" 2>/dev/null)"
# Windows that turn around on their way to the bar leave nothing behind
cat >"$dir/turn" <<END
check on
wait 500
key super+e
wait 500
key super+d
wait 60
key super+d
wait 60
key super+d
wait 400
key super+d
wait 400
END
mkdir -p "$dir/turned"
HOME="$dir/turned" XDG_CONFIG_HOME= XDG_DATA_HOME= "$prog" -t "$dir/turn" \
    2>/dev/null
check "windows turn around cleanly" 0 $?
# The background moves if it should, also behind a window, and stands still
# otherwise. Everything that changed is drawn again, or "check on" says so.
moves() {
	mkdir -p "$dir/live$1/.config/bryair-desktop"
	echo "live=$1" >"$dir/live$1/.config/bryair-desktop/settings"
	cat >"$dir/live$1.t" <<-END
	check on
	wait 1400
	move 700 250
	wait 100
	shot $dir/live$1.a
	key super+e
	wait 500
	drag 640 107 700 250
	wait 300
	key super+q
	wait 700
	shot $dir/live$1.b
	END
	HOME="$dir/live$1" XDG_CONFIG_HOME= XDG_DATA_HOME= "$prog" -t \
	    "$dir/live$1.t" 2>/dev/null || echo failed
	# Without the bar, because the clock may go on
	head -c 2800000 "$dir/live$1.a" >"$dir/live$1.c"
	head -c 2800000 "$dir/live$1.b" | cmp -s - "$dir/live$1.c" && echo same
}
check "the background moves" "" "$(moves 1)"
check "the background stands still" "same" "$(moves 0)"
# Many threads draw the same as one. The clock may move on between the two.
cat >"$dir/draw" <<END
check on
wait 900
key super+e
wait 400
key super+up
wait 400
key super+i
wait 500
shot PICTURE
END
draw() {
	mkdir -p "$dir/$1/.config/bryair-desktop"
	echo "live=0" >"$dir/$1/.config/bryair-desktop/settings"
	sed "s|PICTURE|$dir/$1.ppm|" "$dir/draw" >"$dir/$1.t"
	BDE_THREADS=$1 HOME="$dir/$1" XDG_CONFIG_HOME= XDG_DATA_HOME= \
	    "$prog" -s 1920x1080 -t "$dir/$1.t"
}
same=no
for try in 1 2; do
	draw 1 & draw 4 & wait
	cmp -s "$dir/1.ppm" "$dir/4.ppm" && same=yes && break
done
check "threads draw the same" yes $same
exit $bad
