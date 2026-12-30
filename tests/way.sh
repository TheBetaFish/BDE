#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Has Wayland programs open windows, good ones and bad ones.
prog=${1:-./bryair-desktop}
# With CARD=1, pictures come like from a graphics card. That needs Linux'
# /dev/udmabuf, a Vulkan driver that can use it, and debugfs.
MODE=good MORE=
if [ -n "$CARD" ]; then
	MODE=card
	MORE="card-none card-gap card-plane card-twice card-again card-kind \
	    card-size card-narrow card-big"
fi
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
[ -n "$KEEP" ] || trap 'rm -rf "${dir:?}"' EXIT
for n in 1 2 3; do
	mkdir -p "$dir/home$n/.local/share/bde/apps" \
	    "$dir/home$n/.config/bryair-desktop"
	echo live=0 >"$dir/home$n/.config/bryair-desktop/settings"
done
# One is found the way that other desktops do it.
mkdir -p "$dir/share/applications" "$dir/none"
cat >"$dir/share/applications/org.example.way.desktop" <<END
[Desktop Entry]
Type=Application
Name=Zebra
Name[de]=Wrong
Exec="$dir/start" $MODE %U
[Desktop Action more]
Exec=false
END
printf '[Desktop Entry]\nName=Zebra hidden\nExec=false\nNoDisplay=true\n' \
    >"$dir/share/applications/hidden.desktop"
printf '#!/bin/sh\necho "args $*" >>%s/log\nexec %s/way "$@" >>%s/log 2>&1\n' \
    "$dir" "$here" "$dir" >"$dir/start"
cat >"$dir/badly" <<END
#!/bin/sh
for how in object kind request number far-number short size string no-file \
    wide outside negative cut loop early two no-place $(echo $MORE); do
	$here/way bad \$how
done >$dir/bad 2>&1
$here/way deaf >>$dir/bad 2>&1
$here/way crash
$here/way hang
END
chmod +x "$dir/start" "$dir/badly"

# The window is 300x200, and in the middle of the screen's upper part.
cat >"$dir/script1" <<END
check on
wait 100
key super
type zebra
wait 100
key enter
wait 1100
shot $dir/green
move 600 400
wheel -1
click 600 400
key shift+a
type c
wait 300
type v
wait 400
type v
wait 400
type p
wait 300
shot $dir/part
type m
wait 500
shot $dir/menu
type a
key esc
click 30 30
wait 400
shot $dir/closed
click 600 400
type f
wait 600
shot $dir/full
type g
wait 600
key super+up
wait 700
key super+down
wait 700
key super+q
wait 500
END
# One that's shown before the card has finished it
[ -n "$CARD" ] && {
	grep -v -x -e "key super+q" "$dir/script1" | sed '$d'
	cat <<END
type u
wait 500
shot $dir/soon
type o
wait 500
shot $dir/then
key super+q
wait 500
END
} >"$dir/more" && mv "$dir/more" "$dir/script1"
cat >"$dir/script2" <<END
wait 100
key super+t
wait 400
type $dir/badly
key enter
wait 12000
key super+q
wait 4700
key enter
wait 600
type echo still here >$dir/here
key enter
wait 300
END
cat >"$dir/script3" <<END
wait 100
key super+t
wait 400
type $here/way nonsense ${SEED:-1} ${ROUNDS:-12} >$dir/nonsense 2>&1
key enter
type echo fine >$dir/fine
key enter
wait ${LONG:-9000}
key super+up
click 600 300
wait 300
END
for n in 1 2 3; do
	# SLOW=3 is for a computer that takes three times as long.
	awk -v slow="${SLOW:-1}" '$1 == "wait" { $2 *= slow } 1' \
	    "$dir/script$n" >"$dir/slow" && mv "$dir/slow" "$dir/script$n"
	data=$dir/none
	[ $n = 1 ] && data=$dir/share
	mkdir "$dir/run$n" && chmod 700 "$dir/run$n"
	(HOME=$dir/home$n XDG_CONFIG_HOME='' XDG_DATA_HOME='' \
	    XDG_DATA_DIRS="$data" XDG_RUNTIME_DIR="$dir/run$n" SHELL=/bin/sh \
	    PS1='$ ' "$prog" -t "$dir/script$n" 2>"$dir/err$n"
	echo $? >"$dir/status$n") &
done
wait

bad=0
check() {	# name, expected, got
	if [ "$2" = "$3" ]; then
		echo "ok   $1"
	else
		echo "FAIL $1: expected \"$2\", got \"$3\""
		bad=1
	fi
}
has() { grep -c -x -e "$1" "$dir/log"; }
color() {	# picture, x, y
	tail -c +$((17 + ($3 * 1280 + $2) * 3)) "$1" | head -c 3 |
	    od -An -tx1 | tr -d ' '
}
check "an app from another desktop's list starts" "args $MODE" \
    "$(head -1 "$dir/log")"
check "what it draws is on the screen" 00ff00 "$(color "$dir/green" 600 330)"
check "it gets the keymap" 1 "$(has 'keymap xkb_keymap')"
check "and keys" 1 "$(has 'key 46')"
check "and those that are held" 1 "$(has 'held 1')"
check "the mouse" "2 2" "$(has 'button 110 1') $(has 'button 110 0')"
check "the wheel" 1 "$(has 'wheel 10')"
check "it copies, and pastes" 2 "$(has 'pasted from wayland')"
grep -h "^pointer\|^menu at" "$dir/log" | head -3 >"$dir/where"
X=$(($(sed -n 's/^pointer window \([0-9]*\) .*/\1/p' "$dir/where" | head -1)))
Y=$(($(sed -n 's/^pointer window [0-9]* \([0-9]*\)$/\1/p' "$dir/where" |
    head -1)))
X=$((600 - X)) Y=$((400 - Y))
check "a part of the window is over it" "0000ff 00ff00" "$(color "$dir/part" \
    $((X + 30)) $((Y + 30))) $(color "$dir/part" $((X + 80)) $((Y + 30)))"
check "a menu is outside of the window" ff0000 "$(color "$dir/menu" \
    $((X + 400)) $((Y + 260)))"
check "it has the keys while it's open" "enter window leave window enter menu" \
    "$(grep 'enter\|leave' "$dir/log" | head -3 | xargs)"
check "it's closed by a click elsewhere" 1 "$(has 'menu closed')"
check "and gone then" no "$([ "$(color "$dir/closed" $((X + 400)) \
    $((Y + 260)))" = ff0000 ] || echo no)"
check "the full screen is one" "00ff00 1" "$(color "$dir/full" 1279 799) $(has \
    'size 1280x800')"
check "it gets its size back" 2 "$(has 'size 300x200')"
check "and is made bigger" 1 "$(has 'size 12[0-9]*x7[0-9]*')"
check "it's asked to close" 1 "$(has 'asked to close')"
if [ -n "$CARD" ]; then
	check "an unfinished picture isn't shown" 00ff00 "$(color "$dir/soon" \
	    600 330)"
	check "but as soon as it's finished" ffff00 "$(color "$dir/then" \
	    600 330)"
	check "all pictures from the card are fine, and given back" "0 yes" \
	    "$(has 'card failed') $([ "$(has 'card released')" -ge 2 ] &&
	    echo yes)"
fi
# Each for its own reason
sed -n 's/^refused [0-9]*: //p; s/^\([a-z-]*\): refused$/\1/p' "$dir/bad" \
    >"$dir/reasons"
cat >"$dir/expected" <<END
there is no such object
object
a message isn't right
kind
this object can't do that
request
the number of a new object isn't free
number
the number of a new object isn't free
far-number
a message isn't right
short
a message has an impossible size
size
a message isn't right
string
a message isn't right
no-file
a buffer isn't inside of its pool
wide
a buffer isn't inside of its pool
outside
a buffer isn't inside of its pool
negative
its picture can't be read
cut
this surface can't be a part of another
loop
it has a picture before it knows its size
early
it's a window or a popup already
two
a popup has no size
no-place
END
[ -n "$CARD" ] && cat >>"$dir/expected" <<END
a picture on the graphics card isn't complete
card-none
a part of a picture is missing
card-gap
a part of a picture isn't right
card-plane
a part of a picture isn't right
card-twice
a picture on the graphics card isn't complete
card-again
a picture on the graphics card can't be used
card-kind
a picture has no size
card-size
a picture on the graphics card can't be used
card-narrow
a picture on the graphics card can't be used
card-big
END
echo deaf >>"$dir/expected"
check "all that break a rule are refused, and told why" "" \
    "$(diff "$dir/expected" "$dir/reasons")"
check "one that hangs is ended, and the desktop is fine" "still here" \
    "$(cat "$dir/here")"
check "nonsense doesn't disturb it" fine "$(cat "$dir/fine")"
check "the desktops end cleanly" "0 0 0" "$(cat "$dir"/status? | xargs)"
if [ $bad = 1 ]; then
	cat "$dir/log"
	grep -v ': refused$' "$dir/bad"
	sort "$dir"/err? | uniq -c | head -40
fi
exit $bad
