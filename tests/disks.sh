#!/bin/sh
# SPDX-License-Identifier: 0BSD
# USB sticks that are only made up: one is opened when it's plugged in, and is
# ejected with its button. Pictures go to the folder that's the second word.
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

mkdir -p "$dir/home/.config/bryair-desktop" "$dir/stick/Holiday" \
    "$dir/disks"
echo "live=0" >"$dir/home/.config/bryair-desktop/settings"
echo "hello" >"$dir/stick/letter.txt"

# What root's program does on bryairBSD
cat >"$dir/disks/disks" <<END
echo "\$1 \$2" >>$dir/asked
case \$1 in
mount) where=$dir/stick ;;
eject) [ ! -e $dir/busy ] || { touch $dir/disks/list; exit; }
	: >$dir/disks/new
	mv $dir/disks/new $dir/disks/list
	exit ;;
esac
printf 'da0s1\tda0\tmsdosfs\t8000000000\tHOLIDAY\t%s\n' "\$where" >$dir/disks/new
printf 'da1\tda1\texfat\t64000000000\t\t!exfat\n' >>$dir/disks/new
mv $dir/disks/new $dir/disks/list
END
: >"$dir/disks/list"
printf 'da0s1\tda0\tmsdosfs\t8000000000\tHOLIDAY\t\n' >"$dir/first"

cat >"$dir/script" <<END
check on
wait 700
# This is what plugging it in comes to.
key super+t
wait 500
type touch $dir/busy; cp $dir/first $dir/disks/list; exit
key enter
wait 2200
$(shot opened)
# The window of Files that's there now is at the stick.
type letter
key enter
wait 400
$(shot letter)
key end
type more
key ctrl+s
key super+q
wait 200
$(shot back)
END
cat >>"$dir/script" <<'END'
click 459 417
wait 1300
END
cat >>"$dir/script" <<END
$(shot busy)
key super+t
wait 500
type rm $dir/busy; exit
key enter
wait 600
click 459 417
wait 1300
$(shot gone)
END
HOME="$dir/home" SHELL=/bin/sh BDE_DISKS="$dir/disks" "$prog" \
    -t "$dir/script" 2>"$dir/err"
check "it ends well" 0 $?
check "a stick is opened, and ejected when nothing uses it" \
    "mount da0s1, eject da0, eject da0" \
    "$(paste -s -d , "$dir/asked" | sed 's/,/, /g')"
check "its window comes up" "hellomore" "$(cat "$dir/stick/letter.txt")"
[ $bad = 0 ] || cat "$dir/err"
exit $bad
