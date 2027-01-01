#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
"$script_dir/build.sh"
install -Dm755 "$script_dir/build/spellforce-mod-launcher-linux" "$HOME/.local/bin/spellforce-mod-launcher-linux"
install -Dm644 "$script_dir/spellforce-mod-launcher.desktop" "$HOME/.local/share/applications/spellforce-mod-launcher.desktop"
rm -f "$HOME/.local/share/icons/hicolor/scalable/apps/spellforce-mod-launcher.svg"
install -Dm644 "$script_dir/assets/spellforce-mod-launcher.png" "$HOME/.local/share/icons/hicolor/512x512/apps/spellforce-mod-launcher.png"
echo "Installed SpellForce Mod Launcher Linux. Ensure ~/.local/bin is on PATH."
