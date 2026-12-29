#!/bin/bash
set -euo pipefail
tag=10.0.1-stable
commit=7d69bf214ce5f4bd2a75ce9047f606bdd536e679
dir="$(cd "$(dirname "$0")/.." && pwd)/third_party/godot-cpp"
[ -d "$dir" ] || git clone -q --depth 1 --branch "$tag" https://github.com/godotengine/godot-cpp.git "$dir"
actual=$(git -C "$dir" rev-parse HEAD)
if [ "$actual" != "$commit" ]; then
  echo "godot-cpp is at $actual, expected $commit" >&2
  exit 1
fi
echo "godot-cpp $tag ready"
