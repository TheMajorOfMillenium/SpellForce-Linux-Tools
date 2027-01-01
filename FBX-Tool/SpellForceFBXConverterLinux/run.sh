#!/usr/bin/env bash
set -euo pipefail

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
binary="$project_dir/build/spellforce-fbx-tool"
if [[ ! -x "$binary" ]]; then
  "$project_dir/build.sh"
fi
exec "$binary" "$@"
