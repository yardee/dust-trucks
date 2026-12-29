#!/bin/bash
# tools/godot_shot.sh <recording> <seconds> <png> [--view=core|side|wheel|front_wheel|rear|front|top|back] [--size=1600x900]
#                    [--truck=model|standin|<folder>]
# Replays a recording up to a moment in a window that closes by itself, saves the picture and prints the state hash.
set -euo pipefail
if [ $# -lt 3 ]; then
  sed -n 2,4p "$0"
  exit 2
fi
absolute() { case "$1" in /*) echo "$1" ;; *) echo "$PWD/$1" ;; esac; }
recording="$(absolute "$1")" seconds="$2" picture="$(absolute "$3")"
shift 3
size=1600x900
arguments=()
for argument in "$@"; do
  case "$argument" in
    --size=*) size="${argument#--size=}" ;;
    --truck=model | --truck=standin) arguments+=("$argument") ;;
    --truck=*) arguments+=("--truck=$(absolute "${argument#--truck=}")") ;;
    *) arguments+=("$argument") ;;
  esac
done
repository="$(cd "$(dirname "$0")/.." && pwd)"
source "$repository/hosts/godot/prepare.sh"
mkdir -p "$(dirname "$picture")"
rm -f "$picture"
# The limit on pictures closes the window when a script does not even load. Behind another window it is never drawn.
godot --path "$project" --always-on-top --quit-after 3000 --resolution "$size" --audio-driver Dummy -- \
  "--replay=$recording" "--seconds=$seconds" "--shot=$picture" ${arguments[@]+"${arguments[@]}"}
if [ ! -s "$picture" ]; then
  echo "no picture was made: $picture" >&2
  exit 1
fi
