#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
data_dir=${XDG_DATA_HOME:-"$HOME/.local/share"}
bin_dir=${XDG_BIN_HOME:-"$HOME/.local/bin"}
desktop_dir="$data_dir/applications"

"$script_dir/build.sh"
mkdir -p "$bin_dir" "$desktop_dir"
rm -f "$bin_dir/dragonunpacker-linux" \
    "$desktop_dir/dragonunpacker-linux.desktop" \
    "$data_dir/icons/hicolor/512x512/apps/dragonunpacker-linux.png"
install -Dm755 "$script_dir/build/spellforce-pak-tool" "$bin_dir/spellforce-pak-tool"
install -Dm644 "$script_dir/spellforce-pak-tool.desktop" "$desktop_dir/spellforce-pak-tool.desktop"
install -Dm644 "$script_dir/assets/spellforce-pak-tool.png" "$data_dir/icons/hicolor/512x512/apps/spellforce-pak-tool.png"

printf 'Installed SpellForce PAK Tool for the current user.\n'
printf 'If needed, add %s to PATH.\n' "$bin_dir"
