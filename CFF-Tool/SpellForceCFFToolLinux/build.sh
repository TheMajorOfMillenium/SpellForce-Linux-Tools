#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$project_dir/build"
cd "$project_dir/build"
qmake6 "$project_dir/SpellForceCFFToolLinux.pro"
make -j"$(nproc)"
printf 'Built %s\n' "$project_dir/build/spellforce-cff-tool"
