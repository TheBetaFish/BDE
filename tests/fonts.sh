#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Checks the font files that other programs use.
dir=$(mktemp -d) || exit 1
trap 'rm -rf "${dir:?}"' EXIT
failed=0

check()
{
	if [ "$2" = "$3" ]; then
		echo "ok   $1"
	else
		echo "FAIL $1: \"$2\" instead of \"$3\""
		failed=1
	fi
}

number()	# file, where, bytes
{
	od -An -v -tu1 -j "$2" -N "$3" "$1" | awk '{
		for (i = 1; i <= NF; i++) n = n * 256 + $i } END { print n }'
}

for font in Sans-Regular Sans-Bold Mono-Regular Mono-Bold; do
	file=fonts/Bryair$font.ttf
	case $font in Sans*) shape=sans ;; *) shape=mono ;; esac
	case $font in *Bold) weight=bold ;; *) weight=plain ;; esac
	check "$font is a TrueType file" "$(number "$file" 0 4)" 65536
	# All of it, as 32-bit numbers, has to add up to this.
	check "and its sum is right" "$(od -An -v -tu1 "$file" | awk '{
		for (i = 1; i <= NF; i++) { w = w * 256 + $i
		if (++k == 4) { n = (n + w) % 4294967296; k = w = 0 } } }
		END { printf "%.0f", n }')" 2981146554
	fonts/mkfont $shape $weight "$dir/again.ttf"
	check "and it's the same every time" "$(cmp "$file" "$dir/again.ttf" 2>&1)" ""
	command -v fc-query >/dev/null || continue
	fc-query -f '%{family}|%{style}|%{spacing}|%{lang}\n' "$file" >"$dir/what"
	case $shape in sans) want="Bryair Sans|" ;; *) want="Bryair Mono|" ;; esac
	case $weight in bold) want=${want}Bold ;; *) want=${want}Regular ;; esac
	case $shape in sans) want="$want|" ;; *) want="$want|100" ;; esac
	check "programs see its name and kind" "$(cut -d'|' -f1-3 "$dir/what")" \
	    "$want"
	n=0
	for lang in en de fr es pl cs tr el ru uk; do
		cut -d'|' -f4- "$dir/what" | tr '|' '\n' | grep -qx $lang &&
		    n=$((n + 1))
	done
	check "and the languages it's good for" $n 10
done
fonts/mkfont sans plain "$dir/no/such.ttf" 2>/dev/null
check "a file that can't be written is an error" $? 1
exit $failed
