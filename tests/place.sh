#!/bin/sh
# SPDX-License-Identifier: 0BSD
# The first start asks for the keyboard and the place, and the settings change
# them, in a folder that only looks like a system. With a folder's name as the
# second word, pictures of it are put there.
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

system=$dir/system
zones=$system/usr/share/zoneinfo
mkdir -p "$zones/Europe" "$zones/America/Argentina" "$system/etc/rc.conf.d" \
    "$system/var/db" "$dir/home/.config/bryair-desktop"
t='	'
cat >"$zones/zone.tab" <<END
# A few of them
AR${t}-3436-05827${t}America/Argentina/Buenos_Aires${t}Buenos Aires (BA, CF)
DE${t}+5230+01322${t}Europe/Berlin${t}most of Germany
GB${t}+513030-0000731${t}Europe/London
US${t}+404251-0740023${t}America/New_York${t}Eastern (most areas)
END
cat >"$zones/iso3166.tab" <<END
# Countries
AR${t}Argentina
DE${t}Germany
GB${t}Britain (UK)
US${t}United States
END
for z in Europe/Berlin Europe/London America/New_York \
    America/Argentina/Buenos_Aires; do
	if [ -f "/usr/share/zoneinfo/$z" ]; then
		cat "/usr/share/zoneinfo/$z" >"$zones/$z"
	else
		printf 'TZif2%060d' 0 >"$zones/$z"
	fi
done
echo "live=0" >"$dir/home/.config/bryair-desktop/settings"

cat >"$dir/script" <<END
check on
wait 300
$(shot keyboard)
type german
key enter
wait 200
$(shot zone)
type unit state
wait 200
$(shot zone-found)
key enter
wait 200
# These are where Z and Y are on a keyboard from the US, and AltGr+Q.
press 44
press 21
key tab
key tab
type sesame
key tab
type sesame
key enter
wait 600
key super+t
wait 600
press 21
press 44
hold altgr
press 16
let altgr
key backspace
key backspace
key backspace
type printf '%s' 'zäß€@|\\' >$dir/typed
key enter
# An accent, and then the letter
type printf '%s' '
press 13
press 18
press 41
press 30
type ' >$dir/accents
key enter
type date +%Z >$dir/clock; exit
key enter
wait 300
# Settings, Mouse and Keys: another keyboard
key super+i
wait 300
key end
key up
key up
wait 300
$(shot settings-keys)
END
cat >>"$dir/script" <<END
$(cat "$dir/more" 2>/dev/null)
wait 300
END
HOME="$dir/home" SHELL=/bin/sh BDE_PLACE="$system" "$prog" -l \
    -t "$dir/script" 2>"$dir/err"
check "it ends well" 0 $?
check "the keyboard is kept for the next start" \
    'bryair_keyboard="de" keymap="de.kbd"' \
    "$(sed 1d "$system/etc/rc.conf.d/syscons" | tr '\n' ' ' | sed 's/ $//')"
check "and so is the place" America/New_York "$(cat "$system/var/db/zoneinfo")"
check "with its rules" yes \
    "$(cmp -s "$zones/America/New_York" "$system/etc/localtime" && echo yes)"
check "keys type what's on them" 'zäß€@|\' "$(cat "$dir/typed")"
check "accents go on letters" 'éâ' "$(cat "$dir/accents")"
[ $bad = 0 ] || cat "$dir/err"
exit $bad
