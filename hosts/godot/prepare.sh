# Sourced by the scripts that start Godot, with $repository set. Builds the extension and sets $project and $build.
project="$repository/hosts/godot/project"
build="${BUILD_DIR:-build/godot}"
scons -C "$repository/hosts/godot" -Q -s -j 6 "build_dir=$build"
case "$build" in /*) ;; *) build="$repository/$build" ;; esac
imported="$project/.godot/imported.stamp"
assets=(-name '*.png' -o -name '*.jpg' -o -name '*.webp' -o -name '*.exr' -o -name '*.hdr' -o -name '*.svg'
  -o -name '*.glb' -o -name '*.gltf' -o -name '*.wav' -o -name '*.ogg' -o -name '*.ttf')
if [ ! -f "$imported" ] || [ -n "$(find "$project" \( "${assets[@]}" \) -newer "$imported" | head -n 1)" ]; then
  mkdir -p "$project/.godot"
  # Godot 4.8 crashes at the end of an import during which it finds an extension for the first time.
  echo "res://dust_trucks.gdextension" >"$project/.godot/extension_list.cfg"
  godot --headless --path "$project" --import >"$build/import.log" 2>&1 || { cat "$build/import.log"; exit 1; }
  touch "$imported"
fi
