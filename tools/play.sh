#!/bin/bash
# tools/play.sh [--size=1600x900] [--replay=<recording>] [--measure=<seconds>] [--data=<folder>]
#               [--truck=model|standin|<folder>]
# Builds the game and starts it, in a window that fills the screen unless a size is given. BUILD_DIR selects another output folder.
set -euo pipefail
repository="$(cd "$(dirname "$0")/.." && pwd)"
window=(--maximized)
arguments=()
for argument in "$@"; do
  case "$argument" in
    --size=*) window=(--resolution "${argument#--size=}") ;;
    # Godot changes to the folder of the project, so relative paths would point there.
    --replay=/* | --data=/* | --truck=/* | --truck=model | --truck=standin) arguments+=("$argument") ;;
    --replay=* | --data=* | --truck=*) arguments+=("${argument%%=*}=$PWD/${argument#*=}") ;;
    *) arguments+=("$argument") ;;
  esac
done
source "$repository/hosts/godot/prepare.sh"
exec godot --path "$project" "${window[@]}" -- ${arguments[@]+"${arguments[@]}"}
