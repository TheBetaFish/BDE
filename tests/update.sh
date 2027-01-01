#!/bin/sh
# SPDX-License-Identifier: 0BSD
# An update that's only made up: looking for it, getting it, and the sign in the
# bar. Pictures go to the folder that's the second word.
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

mkdir -p "$dir/home/.config/bryair-desktop" "$dir/u" "$dir/place/etc"
echo "live=0" >"$dir/home/.config/bryair-desktop/settings"
state() {
	printf 'state=%s\nwhy=\nsize=34000000\ndone=%s\nhere=1767225600\n' "$1" \
	    "$2"
	printf 'there=1769904000\nname=abc\nstep=good\nauto=%s\nbefore=yes\n' "$3"
}
state none 0 yes >"$dir/u/update"
state found 0 yes >"$dir/found"
state getting 21000000 yes >"$dir/getting"
state ready 34000000 yes >"$dir/ready"
# What root's program does on bryairBSD
cat >"$dir/u/do" <<END
echo "\$1" >>$dir/asked
case \$1 in
check) cp $dir/found $dir/u/new; mv $dir/u/new $dir/u/update ;;
get) cp $dir/getting $dir/u/new; mv $dir/u/new $dir/u/update
	sleep 1.6; cp $dir/ready $dir/u/new; mv $dir/u/new $dir/u/update ;;
esac
END
cat >"$dir/script" <<END
check on
wait 700
key super+i
wait 300
key down
key down
key down
key down
key down
key down
key down
key down
key down
key down
wait 700
$(shot update-none)
click ${X:-420} ${Y:-150}
wait 1200
$(shot update-found)
click ${X:-420} ${Y2:-166}
wait 900
$(shot update-getting)
wait 2000
$(shot update-ready)
END
HOME="$dir/home" SHELL=/bin/sh BDE_UPDATE="$dir/u" BDE_PLACE="$dir/place" \
    "$prog" -t "$dir/script" 2>"$dir/err"
check "nothing goes wrong" 0 $?
check "it looks first, and then gets it" "check get" "$(xargs <"$dir/asked")"
[ $bad = 0 ] || cat "$dir/err"
exit $bad
