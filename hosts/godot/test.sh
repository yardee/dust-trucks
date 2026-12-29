#!/bin/bash
# hosts/godot/test.sh   Tests of the Godot shell. Draws without opening a window.
# WINDOWS=0 leaves out what needs the graphics card, FULL_SCREEN=1 adds a test that does open a window.
# FULL_SCREEN=1 also switches to the full screen and back, which takes the whole screen for two seconds.
set -uo pipefail
repository="$(cd "$(dirname "$0")/../.." && pwd)"
( set -e; source "$repository/hosts/godot/prepare.sh" ) || { echo "build failed"; exit 1; }
source "$repository/hosts/godot/prepare.sh"
data="$repository/data"
out="$build/shell-test"
mkdir -p "$out"
failed=0

# check <name> <command...>   passes when the command does and Godot reports no error and no leak
check() {
  local name="$1" log="$out/$1.log"
  shift
  "$@" >"$log" 2>&1
  local code=$?
  if [ $code -eq 0 ] && ! grep -qE '^(SCRIPT |SHADER |USER )?ERROR|leaked at exit' "$log"; then
    printf 'ok    %-14s %s\n' "$name" "$(grep -vE '^WARNING|^ +at: ' "$log" | tail -n 1)"
  else
    printf 'FAIL  %-14s exit %d\n' "$name" $code
    sed 's/^/      /' "$log" | head -n 40
    failed=1
  fi
}

# refuses <text> <command...>   passes when the command fails and says why
refuses() {
  local text="$1" said
  shift
  if said="$("$@" 2>&1)"; then echo "it did not fail: $said"; return 1; fi
  if grep -q 'leaked at exit' <<<"$said"; then echo "it leaks: $said"; return 1; fi
  grep -qF -- "$text" <<<"$said" && echo "refused with: $text" || { echo "expected \"$text\", got: $said"; return 1; }
}

same_hash() {  # <log of a Godot run> <hash without an engine>
  if grep -q "state hash $2 " "$1"; then echo "$2"; else echo "expected $2, got: $(grep 'state hash' "$1")"; false; fi
}

clang -std=c11 -Wall -Werror -O2 -arch arm64 -I"$repository/core/include" "$repository/hosts/godot/tests/drive.c" \
  "$build/libdt_core.a" -lc++ -o "$out/drive" || exit 1
times="$("$out/drive" record "$data" "$out/drive.rec")" || exit 1
read -r length back_at_start <<<"$times"
hash_5="$("$out/drive" hash "$data" "$out/drive.rec" 5)" || exit 1
hash_end="$("$out/drive" hash "$data" "$out/drive.rec" "$length")" || exit 1

check host godot --headless --path "$project" --quit-after 1000 --script res://tests/test_host.gd -- "$data" "$out/drive.rec"
rm -f "$out/tuning.json"
check main godot --headless --path "$project" --quit-after 100000 --script res://tests/test_main.gd -- "--settings=$out/tuning.json"
check tools godot --headless --path "$project" --quit-after 100000 --script res://tests/test_tools.gd -- "--settings=$out/tuning.json"
check loading godot --headless --path "$project" --quit-after 100000 --script res://tests/test_loading.gd -- "--settings=$out/tuning.json"
check quit godot --headless --path "$project" --quit-after 100000 --script res://tests/test_quit.gd -- "--settings=$out/tuning.json"
check close godot --headless --path "$project" --quit-after 100000 --script res://tests/test_quit.gd -- "--settings=$out/tuning.json" --close
check sound godot --headless --path "$project" --quit-after 100000 --script res://tests/test_sound.gd -- "$data" "$out/data-diesel"
check truck godot --headless --path "$project" --quit-after 100000 --script res://tests/test_truck.gd -- "$data"
rm -rf "$out/model" && mkdir -p "$out/model"
check model godot --headless --path "$project" --quit-after 100000 --script res://tests/test_model.gd -- "$data" "$out/model"
check dirt godot --headless --path "$project" --quit-after 100000 --script res://tests/test_dirt.gd -- "$data"
check flight godot --headless --path "$project" --quit-after 100000 --script res://tests/test_flight.gd -- "$data"
check motion godot --headless --path "$project" --quit-after 100000 --script res://tests/test_motion.gd -- "$data"
check picture_mode godot --headless --path "$project" --quit-after 100000 --script res://tests/test_picture.gd -- "--settings=$out/tuning.json" "--out=$out"
check roadside godot --headless --path "$project" --quit-after 100000 --script res://tests/test_roadside.gd -- "$data"
check host_hash same_hash "$out/host.log" "$hash_5"
headless=(godot --headless --path "$project" --quit-after 3000 -- "--replay=$out/drive.rec" --seconds=1 "--shot=$out/none.png")
check no_window refuses "no picture could be drawn" "${headless[@]}"
check no_such_view refuses "unknown view" "${headless[@]}" --view=nonsense
check no_upscaler refuses "unknown --upscale=dlss" "${headless[@]}" --upscale=dlss
check small_scale refuses "is not between 0.33 and 1" "${headless[@]}" --upscale=mfx_temporal --scale=0.2
check csv_alone refuses "--csv needs --measure" "${headless[@]}" "--csv=$out/none.csv"
mkdir -p "$out/idle"
printf '#!/bin/bash\n' >"$out/idle/godot"
chmod +x "$out/idle/godot"
echo old >"$out/none.png"
check no_picture refuses "no picture was made" env "PATH=$out/idle:$PATH" "$repository/tools/godot_shot.sh" "$out/drive.rec" 1 "$out/none.png"
if [ "${WINDOWS:-1}" != 0 ]; then
  window=("$repository/tools/godot_unseen" --path "$project" --resolution 960x540 --audio-driver Dummy)
  check first_picture "${window[@]}" --quit-after 3000 --script res://tests/test_loading.gd -- "--settings=$out/tuning.json"
  rm -f "$out/shot.png"
  check shot "$repository/tools/godot_shot.sh" "$out/drive.rec" "$length" "$out/shot.png"
  check shot_hash same_hash "$out/shot.log" "$hash_end"
  check picture test -s "$out/shot.png"
  check upscaler "$repository/tools/godot_shot.sh" "$out/drive.rec" "$length" "$out/upscaler.png" --upscale=mfx_temporal --scale=0.67
  check upscaler_hash same_hash "$out/upscaler.log" "$hash_end"
  # The engine warns about the first of these and is silent about the second.
  other=("${window[@]}" --quit-after 3000 -- "--replay=$out/drive.rec" --seconds=1 "--shot=$out/none.png")
  check no_temporal refuses "Falling back to FSR 2" "${other[@]}" --upscale=mfx_temporal --scale=0.33
  check no_spatial refuses "the engine draws with off" "${other[@]}" --upscale=mfx_spatial --scale=1
  check holes "${window[@]}" --quit-after 3000 -- \
    "--replay=$out/drive.rec" "--seconds=$length" --check=hole "--save=$out/holes.png"
  check old_ground "${window[@]}" --quit-after 20000 -- \
    "--replay=$out/drive.rec" "--seconds=$back_at_start" --check=old_ground "--save=$out/old_ground"
fi
if [ "${FULL_SCREEN:-0}" = 1 ]; then
  check full_screen godot --path "$project" --quit-after 3000 --resolution 960x540 --audio-driver Dummy \
    --script res://tests/test_full_screen.gd -- "--settings=$out/tuning.json"
else
  echo "skip  full_screen    needs FULL_SCREEN=1"
fi
[ $failed -eq 0 ] && echo "all shell tests passed"
exit $failed
