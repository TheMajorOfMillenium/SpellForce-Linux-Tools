#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir="$script_dir/build"
mkdir -p "$build_dir"
cd "$build_dir"
qmake6 "$script_dir/spellforce-mod-launcher.pro" -o Makefile
make -j2
