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
	    printf 'ada0\t500107862016\t0\tSlow Disk\t\n'
	    printf 'ada1\t120034123776\t0\tOld Disk\tWindows\n' ;;
	"parts nda0")
	    printf 'disk\tgpt\tuefi\t4294967296\n'
	    printf 'part\t1\t1048576\t209715200\tefi\tEFI\t\n'
	    printf 'part\t2\t210763776\t500000882688\twindows\tWindows\tC\n'
	    printf 'free\t0\t500211646464\t107374182400\n'
	    printf 'part\t4\t607585828864\t214748364800\tufs\tFiles\thome\n'
	    printf 'free\t0\t822334193664\t177870692352\n' ;;
	"parts ada0")
	    printf 'disk\tnone\tuefi\t4294967296\n' ;;
	"parts ada1")
	    printf 'disk\told\tbios\t4294967296\n'
	    printf 'part\t1\t1048576\t100000595968\twindows\tWindows\t\n' ;;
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
settle
wait 200
key enter
settle
wait 200
key enter
wait 200
key enter
settle
wait 200
END

use whole <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key enter
key up
key enter
wait 200
key tab
key enter
settle
wait 100
END

use free <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key enter
key enter
wait 200
key tab
key enter
settle
wait 100
END

# A disk without free space only offers to use all of it. This one fails, and Back
# looks for the disks again.
use other <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key down
key enter
key enter
wait 200
key right
key enter
settle
wait 200
key enter
settle
wait 200
END

# The system at the end of the disk, swap of 4 GB before it, and the files that are
# there stay in use.
use parts <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key enter
key down
key enter
settle
wait 200
key enter
wait 100
key enter
wait 100
key up
key up
key insert
wait 100
key down
key enter
wait 100
key down
key down
key tab
key tab
key enter
wait 100
key enter
wait 100
key tab
key enter
settle
wait 100
END

# Delete Windows, undo that, delete it again, and use a part of what's then free.
use delete <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key enter
key down
key enter
settle
wait 200
key up
key up
key up
key delete
wait 100
key tab
key tab
key enter
wait 100
key down
key delete
wait 100
key enter
wait 100
key backspace
type 50
key enter
wait 100
key enter
wait 100
key tab
key enter
settle
wait 100
END

# An empty disk gets what's needed to start, and removing the system removes that.
use empty <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key down
key enter
key down
key enter
settle
wait 200
key enter
wait 100
key enter
wait 100
key delete
wait 100
key enter
wait 100
key backspace
type 30
key enter
wait 100
key down
key insert
wait 100
key enter
wait 100
key enter
wait 100
key tab
key enter
settle
wait 100
END

# A table that can't be changed has to be deleted. Too small isn't taken.
use old <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key down
key down
key enter
key down
key enter
settle
wait 200
key delete
key insert
wait 100
key tab
key enter
wait 100
key enter
wait 100
key backspace
type 5
key enter
wait 100
key backspace
type 20
key enter
wait 100
key enter
wait 100
key tab
key enter
settle
wait 100
END

# Whatever was planned, Back and Escape change nothing.
use back <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key enter
key down
key enter
settle
wait 200
key up
key delete
wait 100
key enter
wait 100
key enter
wait 100
key enter
wait 100
key enter
key esc
key esc
key esc
key esc
wait 300
END

# Nothing else gets a say while it works.
use calm <<'END' &
check on
settle
wait 200
key enter
settle
wait 200
key enter
key up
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

for name in enter whole free other parts delete empty old back calm try; do
	check "$name ends well" 0 "$(cat "$dir/$name.rc")"
	check "$name is drawn right" "" "$(cat "$dir/$name.err")"
done
check "Enter alone erases nothing" "list;" "$(did enter)"
check "a whole disk" "list;nda0 whole;finished;" "$(did whole)"
check "the free part of one" "list;nda0 free;finished;" "$(did free)"
check "another disk, and one that fails" "list;ada0 whole;list;" "$(did other)"
check "new partitions beside others" "list;parts nda0;nda0 plan new:swap:500211646464:4199546880 use:home:4 new:root:822334193664:177869946880;finished;" "$(did parts)"
check "deleting one" "list;parts nda0;nda0 plan del:2 new:root:210763776:50000297984;finished;" "$(did delete)"
check "an empty disk" "list;parts ada0;ada0 plan clear new:boot:1048576:1048576 new:efi:2097152:272629760 new:root:274726912:29999759360 new:home:30274486272:469832302592;finished;" "$(did empty)"
check "an old table" "list;parts ada1;ada1 plan clear new:boot:1048576:1048576 new:efi:2097152:272629760 new:root:274726912:19999490048;finished;" "$(did old)"
check "going back changes nothing" "list;parts nda0;" "$(did back)"
check "nothing disturbs it" "list;nda0 whole;finished;" "$(did calm)"
check "trying it opens the desktop" yes "$([ -e "$dir/opened" ] && echo yes)"
check "trying it changes nothing" "" "$(did try)"

exit $bad
