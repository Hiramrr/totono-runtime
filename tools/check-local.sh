#!/bin/sh
# Read-only checks against a user-supplied game directory. Reports may contain spoilers.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
game=${1:-$root}
mkdir -p "$root/.local"
swift test --package-path "$root"
"$root/tools/build-app.sh"
exe="$root/dist/YOU and ME and HER.app/Contents/MacOS/Totono"
"$exe" inspect "$game" --json > "$root/.local/native-inventory.json"
"$exe" scripts "$game" > "$root/.local/native-scripts.json"
"$exe" --probe-script "$game"
result=0
"$exe" verify "$game" > "$root/.local/verify-game.json" || result=1
"$exe" --boot "$game" > "$root/.local/native-boot.log" 2>&1 || result=1
exit "$result"
