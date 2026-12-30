#!/bin/sh
# SPDX-License-Identifier: 0BSD
# Makes src/shaders.h from the shaders here. Building BDE doesn't need this: only
# who changes them does. It takes glslangValidator and spirv-opt.
cd "$(dirname "$0")" || exit 1
tmp=$(mktemp) || exit 1
trap 'rm -f "$tmp"' EXIT
{
	echo "/* SPDX-License-Identifier: 0BSD */"
	echo "/* Written by src/shaders/make.sh from the files there. */"
	for f in *.vert *.frag; do
		glslangValidator -V --quiet -o "$tmp" "$f" >&2 &&
		    spirv-opt -O --strip-debug -o "$tmp" "$tmp" || exit 1
		echo
		echo "static const uint32_t ${f%.*}_${f##*.}[] = {"
		od -An -v -tx4 -w24 "$tmp" | sed 's/ \([0-9a-f]*\)/ 0x\1,/g
		    s/^ /	/'
		echo "};"
	done
} >../shaders.h.new && mv ../shaders.h.new ../shaders.h
