#!/bin/bash
# tools/play.sh [--size=1600x900] [--replay=<recording>] [--measure=<seconds> [--csv=<file>]] [--record=<file>]
#               [--upscale=off|mfx_temporal|mfx_spatial|fsr2] [--scale=<0.33..1>] [--aa=none|smaa] [--vsync=on|off]
#               [--data=<folder>] [--truck=model|standin|<folder>]
# Builds the game and starts it, in a window that fills the screen unless a size is given. BUILD_DIR selects another output folder.
set -euo pipefail
repository="$(cd "$(dirname "$0")/.." && pwd)"
window=(--maximized)
arguments=()
for argument in "$@"; do
  case "$argument" in
    --size=*) window=(--resolution "${argument#--size=}") ;;
    # Godot changes to the folder of the project, so relative paths would point there.
    --truck=model | --truck=standin) arguments+=("$argument") ;;
    --replay=/* | --data=/* | --csv=/* | --record=/* | --truck=/*) arguments+=("$argument") ;;
    --replay=* | --data=* | --csv=* | --record=* | --truck=*) arguments+=("${argument%%=*}=$PWD/${argument#*=}") ;;
    *) arguments+=("$argument") ;;
  esac
done
source "$repository/hosts/godot/prepare.sh"
exec godot --path "$project" "${window[@]}" -- ${arguments[@]+"${arguments[@]}"}
