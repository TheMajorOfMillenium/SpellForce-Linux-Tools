#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
binary="$script_dir/build/spellforce-mod-launcher-linux"
if [ ! -x "$binary" ]; then
    "$script_dir/build.sh"
fi
exec "$binary" "$@"
