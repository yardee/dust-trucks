#!/bin/bash
# tools/compare_upscalers.sh <folder> [measure|sheets]
# Runs the same drives with every upscaler, one window after the other, and puts into the folder:
#   times.txt and <drive>-<mode>-<round>.csv    how long the pictures took, about 15 minutes
#   sheet-<place>.png                           the same place in all modes side by side, about 5 minutes
# Leave the machine alone meanwhile. ROUNDS=<n> repeats bogged less often than 3 times, LONGEST=<s> shortens every run.
set -euo pipefail
if [ $# -lt 1 ]; then
  sed -n 2,6p "$0"
  exit 2
fi
part="${2:-all}"
case "$part" in all | measure | sheets) ;; *) echo "unknown part: $part"; exit 2 ;; esac
repository="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$1"
out="$(cd "$1" && pwd)"
source "$repository/hosts/godot/prepare.sh"
scons -C "$repository" -Q -s -j 6 "build_dir=$build" "$build/bin/dt_run"

modes=(off mfx67 fsr67 mfx50 spatial77)
options_of() {
  case "$1" in
    off) echo --upscale=off ;;
    mfx67) echo --upscale=mfx_temporal --scale=0.67 ;;
    fsr67) echo --upscale=fsr2 --scale=0.67 ;;
    mfx50) echo --upscale=mfx_temporal --scale=0.5 ;;
    spatial77) echo --upscale=mfx_spatial --scale=0.77 --aa=smaa ;;
  esac
}

# Another game in a window would take a part of the GPU and cover this one.
wait_for_screen() {
  while ps -axo command | grep -iE '^[^ ]*godot( |$)' | grep -qv -- --headless; do sleep 5; done
}

for drive in bogged mud_fast; do
  "$build/bin/dt_run" "$drive" --data "$repository/data" --record "$out/$drive.rec" >"$out/$drive.txt"
done
# The last line of the table of dt_run starts with the time at which the drive ends.
length_of() { awk '$1 + 0 > 0 { last = $1 } END { print int(last) }' "$out/$1.txt"; }

measure() {  # <drive> <mode> <round>
  local name="$1-$2-$3" seconds
  # The first second is not measured, and a picture is still to come when the drive ends.
  seconds=$(($(length_of "$1") - 2))
  [ "$seconds" -le "${LONGEST:-$seconds}" ] || seconds="$LONGEST"
  wait_for_screen
  # shellcheck disable=SC2046
  if ! "$repository/tools/godot_unseen" --path "$project" --maximized --audio-driver Dummy -- "--replay=$out/$1.rec" \
    "--measure=$seconds" "--csv=$out/$name.csv" --vsync=off $(options_of "$2") >"$out/$name.log" 2>&1; then
    cat "$out/$name.log"
    exit 1
  fi
  printf '%-10s %-10s %d  ' "$1" "$2" "$3"
  for column in 4 3; do
    tail -n +2 "$out/$name.csv" | cut -d, -f$column | sort -n | awk '{ v[NR] = $1 } END {
      printf "%7.2f %7.2f  ", v[int(NR / 2) + 1], v[int(NR * 0.99) + 1] }'
  done
  sed -n 's/^drawn with //p' "$out/$name.log"
}

measure_all() {
  local round i order
  echo "drive      mode      run  GPU median and 99th percentile, CPU the same, in ms"
  for round in $(seq 1 "${ROUNDS:-3}"); do
    for i in "${!modes[@]}"; do
      # Every second round backwards, so that a machine that grows warm does not favour the first.
      order=$i
      [ $((round % 2)) -eq 1 ] || order=$((${#modes[@]} - 1 - i))
      measure bogged "${modes[$order]}" "$round"
    done
  done
  for i in "${!modes[@]}"; do measure mud_fast "${modes[$i]}" 1; done
}

make_sheets() {
  local mode name drive seconds view area pictures
  for mode in "${modes[@]}"; do
    while read -r name drive seconds view; do
      wait_for_screen
      # shellcheck disable=SC2046
      "$repository/tools/godot_shot.sh" "$out/$drive.rec" "$seconds" "$out/$name-$mode.png" --size=3024x1834 \
        "--view=$view" $(options_of "$mode") </dev/null >"$out/$name-$mode.log" 2>&1 || { cat "$out/$name-$mode.log"; exit 1; }
    done <<'END'
fast mud_fast 9.5 core
side mud_fast 9.5 side
back mud_fast 11.9 back
still bogged 16 core
END
  done
  while read -r place name area; do
    pictures=()
    for mode in "${modes[@]}"; do pictures+=("$mode=$out/$name-$mode.png"); done
    godot --headless --path "$project" --script res://scripts/sheet.gd -- "$out/sheet-$place.png" "$area" 2 \
      "${pictures[@]}" </dev/null >"$out/sheet.log" 2>&1 || { cat "$out/sheet.log"; exit 1; }
    echo "$out/sheet-$place.png"
  done <<'END'
lugs back 1400,950,400,320
flying_mud side 0,60,560,440
grass fast 300,750,500,200
truck_edge fast 1080,770,420,330
ruts back 1100,640,400,170
wet_mud still 1960,1110,500,440
END
}

[ "$part" = sheets ] || measure_all | tee "$out/times.txt"
[ "$part" = measure ] || make_sheets
