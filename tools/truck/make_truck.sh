#!/bin/bash
# tools/truck/make_truck.sh <archive> [output folder]
# Builds truck.glb and rig.json from the archive named in assets/vehicles/race_truck/source.json, checks them and only
# then puts them into the asset folder. The archive is data from a stranger: it is unpacked into a folder of its own.
set -euo pipefail
if [ $# -lt 1 ]; then
  sed -n 2,4p "$0"
  exit 2
fi
repository="$(cd "$(dirname "$0")/../.." && pwd)"
tools="$repository/tools/truck"
assets="$repository/assets/vehicles/race_truck"
vehicle="$repository/data/vehicles/race_truck.json"
out="${2:-$assets}"
expected="$(sed -n 's/.*"sha256": "\([0-9a-f]*\)".*/\1/p' "$assets/source.json")"
found="$(shasum -a 256 "$1" | cut -d ' ' -f 1)"
if [ "$found" != "$expected" ]; then
  echo "this is not the archive the truck is made of: $found instead of $expected" >&2
  exit 1
fi
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
unzip -q "$1" scene.gltf scene.bin -d "$work/source"
blender=(blender --background --factory-startup --python-exit-code 1 --python)
run() {
  if ! "${blender[@]}" "$@" >"$work/log" 2>&1; then
    grep -E "^FAIL|^failed|Error|assigned|no part" "$work/log" >&2 || tail -20 "$work/log" >&2
    exit 1
  fi
}
run "$tools/build.py" -- "$work/source" "$vehicle" "$work/truck"
run "$tools/check.py" -- "$work/truck" "$vehicle"
grep -E "^ok|^note|^all" "$work/log"
mkdir -p "$out"
cp "$work/truck/truck.glb" "$work/truck/rig.json" "$out/"
echo "the truck is in $out"
