#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Has other programs open windows through the protocol, good ones and bad ones.
prog=${1:-./bryair-desktop}
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
[ -n "$KEEP" ] || trap 'rm -rf "${dir:?}"' EXIT
mkdir -p "$dir/home/.local/share/bde/apps" "$dir/home2"
cat >"$dir/home/.local/share/bde/apps/probe.app" <<END
name=Zebra
run=$dir/start
words=stripes
END
cat >"$dir/start" <<END
#!/bin/sh
exec $here/probe >$dir/log
END
for how in crash hang; do
	printf '#!/bin/sh\necho $$ >%s/%s.pid\nexec %s/probe %s\n' "$dir" \
	    $how "$here" $how >"$dir/$how"
done
chmod +x "$dir/start" "$dir/crash" "$dir/hang"

cat >"$dir/script" <<END
wait 100
# Found by one of its words, and started from the menu
key super
type stripes
key enter
wait 900
shot $dir/green
type c
wait 100
type v
wait 100
type l
wait 200
type v
wait 300
key shift+a
key up
type m
wait 200
key down
key down
key enter
wait 200
click 640 380
wheel 2
wait 100
# The size, and the focus
key super+up
wait 700
key super+t
wait 400
key super+q
wait 400
key super+q
wait 500
END
cat >"$dir/script2" <<END
wait 100
key super+t
wait 400
type $here/probe garbage 1 && $here/probe garbage 2 && echo fine >$dir/fine; $dir/crash; $dir/hang
key enter
wait 5000
shot $dir/hung
# It doesn't answer, so the desktop asks
key super+q
wait 4700
key enter
wait 600
type echo still here >$dir/here
key enter
wait 300
END
HOME=$dir/home XDG_CONFIG_HOME='' XDG_DATA_HOME='' XDG_RUNTIME_DIR="$dir" \
    SHELL=/bin/sh PS1='$ ' "$prog" -t "$dir/script" 2>"$dir/err1" &
first=$!
HOME=$dir/home2 XDG_CONFIG_HOME='' XDG_DATA_HOME='' XDG_RUNTIME_DIR="$dir" \
    SHELL=/bin/sh PS1='$ ' "$prog" -t "$dir/script2" 2>"$dir/err2" &
second=$!
wait $first
status1=$?
wait $second
status2=$?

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
# The color at a place in the window
color() { tail -c +$((17 + (300 * 1280 + 500) * 3)) "$1" | head -c 3 |
    od -An -tx1 | tr -d ' '; }
check "an app starts from the menu" 1 "$(has 'size 300x200')"
check "what it draws is on the screen" 00ff00 "$(color "$dir/green")"
check "it gets the focus" "focus 1" "$(grep focus "$dir/log" | head -1)"
check "it copies and pastes" 1 "$(has 'pasted from ü the app')"
check "a long text, too" 1 "$(has 'pasted 200000')"
check "keys go down" 1 "$(has 'key 41 61 1')"
check "and up" 1 "$(has 'up 41')"
check "special keys" 1 "$(has 'key 200001 200001 0')"
check "its menu" 1 "$(has 'chosen 22')"
check "the mouse" 1 "$(grep -c '^mouse .* 1$' "$dir/log")"
check "the wheel" 1 "$(has 'wheel 2')"
check "it gets another size" 2 "$(grep -c '^size' "$dir/log")"
check "it loses the focus" 1 "$(has 'focus 0')"
check "it's asked to close" "asked to close end" \
    "$(tail -2 "$dir/log" | xargs)"
check "the desktop ends cleanly" "0 0" "$status1 $status2"
check "nonsense doesn't disturb it" fine "$(cat "$dir/fine")"
check "nor an app that hangs or crashes" "still here" "$(cat "$dir/here")"
check "one that hangs is ended" "" "$(ps -p "$(cat "$dir/hang.pid")" -o pid= )"
check "no socket is left behind" "" "$(ls -d "$dir"/bde-* 2>/dev/null)"
if [ $bad = 1 ]; then
	kill "$(cat "$dir/hang.pid")" 2>/dev/null
	cat "$dir/log"
	sort "$dir/err1" "$dir/err2" | uniq -c | head -20
fi
exit $bad
