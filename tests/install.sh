#!/bin/sh
# SPDX-License-Identifier: 0BSD
# The installer's screens, with a program that only says it installs something.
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

# use NAME: do what's on the input, with an installer that writes down what it was
# asked to do in NAME.did
use() {
	name=$1
	mkdir -p "$dir/$name/.config/bryair-desktop"
	echo "live=0" >"$dir/$name/.config/bryair-desktop/settings"
	cat >"$dir/$name.fake" <<-X
	#!/bin/sh
	echo "\$*" >>"$dir/$name.did"
	case \$* in
	list)
	    printf 'nda0\t1000204886016\t126000000000\tFast Disk\tWindows\n'
	    printf 'ada0\t500107862016\t0\tSlow Disk\t\n' ;;
	"ada0 whole")
	    echo "5 Dividing the disk"
	    echo "! It broke"
	    exit 1 ;;
	*)
	    echo "50 Copying the system"
	    sleep 1
	    echo "100 Done"
	    echo finished >>"$dir/$name.did" ;;
	esac
	X
	chmod +x "$dir/$name.fake"
	cat >"$dir/$name.t"
	HOME="$dir/$name" SHELL=/bin/sh BDE_INSTALL="$dir/$name.fake" "$prog" \
	    -l -t "$dir/$name.t" 2>"$dir/$name.err"
	echo $? >"$dir/$name.rc"
}

did() {
	cat "$dir/$1.did" 2>/dev/null | tr '\n' ';'
}

# Enter alone looks at the disks, and goes back at the question.
use enter <<'END' &
check on
wait 900
key enter
wait 500
key enter
wait 200
key enter
wait 500
END

use whole <<'END' &
check on
wait 900
key enter
wait 500
key enter
wait 200
key tab
key enter
wait 1900
END

use free <<'END' &
check on
wait 900
key enter
wait 500
key space
key enter
wait 200
key tab
key enter
wait 1900
END

# Choosing the other disk forgets that the first one's contents should stay. This
# one fails, and Back looks for the disks again.
use other <<'END' &
check on
wait 900
key enter
wait 500
key space
key down
key enter
wait 200
key right
key enter
wait 500
key enter
wait 500
END

# Nothing else gets a say while it works.
use calm <<'END' &
check on
wait 900
key enter
wait 500
key enter
wait 200
key tab
key enter
wait 300
key enter
key esc
key tab
key enter
wait 1500
END

use try <<END &
check on
wait 900
key tab
key enter
wait 600
key super+t
wait 600
type touch $dir/opened
key enter
wait 600
END

wait

for name in enter whole free other calm try; do
	check "$name ends well" 0 "$(cat "$dir/$name.rc")"
	check "$name is drawn right" "" "$(cat "$dir/$name.err")"
done
check "Enter alone erases nothing" "list;" "$(did enter)"
check "a whole disk" "list;nda0 whole;finished;" "$(did whole)"
check "the free part of one" "list;nda0 free;finished;" "$(did free)"
check "another disk, and one that fails" "list;ada0 whole;list;" "$(did other)"
check "nothing disturbs it" "list;nda0 whole;finished;" "$(did calm)"
check "trying it opens the desktop" yes "$([ -e "$dir/opened" ] && echo yes)"
check "trying it changes nothing" "" "$(did try)"

exit $bad
