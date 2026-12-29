#!/bin/bash
# tools/check_core_is_engine_free.sh [folder]
# Fails when core/ names an engine or includes anything but its own files, the C++ standard library and the
# system headers listed below. Every run first proves on small samples that it still finds such cases.
set -u
cd "$(dirname "$0")/.." || exit 2

allowed=" algorithm any array atomic barrier bit bitset cassert cctype cerrno cfenv cfloat charconv chrono cinttypes
 climits clocale cmath compare complex concepts condition_variable coroutine csetjmp csignal cstdarg cstddef cstdint
 cstdio cstdlib cstring ctime cuchar cwchar cwctype deque exception execution filesystem format forward_list fstream
 functional future initializer_list iomanip ios iosfwd iostream istream iterator latch limits list locale map memory
 memory_resource mutex new numbers numeric optional ostream queue random ranges ratio regex scoped_allocator semaphore
 set shared_mutex source_location span sstream stack stdexcept stop_token streambuf string string_view syncstream
 system_error thread tuple type_traits typeindex typeinfo unordered_map unordered_set utility valarray variant vector
 version
 assert.h ctype.h errno.h fenv.h float.h inttypes.h limits.h locale.h math.h signal.h stdarg.h stddef.h stdint.h
 stdio.h stdlib.h string.h time.h wchar.h
 pthread/qos.h unistd.h xlocale.h "
allowed="${allowed//$'\n'/ }"

# Prints one line for every place in the folder that ties it to an engine.
scan() {
  local folder="$1" engine='godot|gdextension|unreal([^i]|$)'
  (cd "$folder" && find . -type l) | sed "s|^\./\(.*\)|$folder/\1: is a link out of sight of this check|"
  (cd "$folder" && find . | grep -iE "$engine") | sed "s|^\./\(.*\)|$folder/\1: names an engine|"
  grep -rInEi "$engine" "$folder" | sed 's|$|   <- names an engine|'

  local place name
  # A tab separates the place from what is included.
  grep -rInE '^[[:space:]]*#[[:space:]]*(include|import)' "$folder" |
    sed -E $'s/^([^:]*:[0-9]+):[[:space:]]*#[[:space:]]*[a-z_]*[[:space:]]*(<[^>]*>|"[^"]*"|[^[:space:]]*).*/\\1\t\\2/' |
    while IFS=$'\t' read -r place name; do
      case "$name" in
        *..*) ;;
        \<*\>)
          name="${name:1:${#name}-2}"
          [[ "$allowed" == *" $name "* ]] && continue ;;
        \"*\")
          name="${name:1:${#name}-2}"
          [ -f "$folder/include/$name" ] || [ -f "$folder/src/$name" ] || [ -f "$folder/tests/$name" ] ||
            [ -f "$(dirname "${place%:*}")/$name" ] && continue ;;
      esac
      echo "$place: includes $name"
    done
}

samples="$(mktemp -d)" || exit 2
trap 'rm -rf "$samples"' EXIT
wrong=0

# sample <reject|accept> <text of a source file> [file name]
sample() {
  local folder="$samples/core"
  rm -rf "$folder"
  mkdir -p "$folder/src/base" "$folder/include" "$folder/tests"
  touch "$folder/src/base/own.h" "$samples/outside.h"
  printf '%b\n' "$2" >"$folder/src/base/${3:-sample.cpp}"
  local found=accept
  [ -z "$(scan "$folder")" ] || found=reject
  [ $found = "$1" ] && return
  wrong=$((wrong + 1))
  echo "self-check: expected to $1: $2 ${3:-}"
}

sample accept '#include "base/own.h"\n#include <vector>\n  #  include <cmath>  // sums'
sample accept '// An unrealistic value, never realized.'
sample reject '#include <godot_cpp/classes/node.hpp>'
sample reject '#include "CoreMinimal.h"'
sample reject '#include "Engine/World.h"'
sample reject '#include <UnityEngine.h>'
sample reject '  #  include <Metal/Metal.hpp>'
sample reject '#import <Foundation/Foundation.h>'
sample reject '#include HOST_HEADER'
sample reject '#include "../../../outside.h"'
sample reject '// Godot wants this order.'
sample reject 'int unreal_units = 100;'
sample reject '// See UnrealEngine.'
sample reject 'int x;' 'GodotBridge.cpp'
if [ $wrong -ne 0 ]; then
  echo "$wrong self-checks failed"
  exit 1
fi

core="${1:-core}"
if [ ! -d "$core/src" ] || [ ! -d "$core/include" ]; then
  echo "$core has no src and include folders"
  exit 1
fi
findings="$(scan "$core")"
if [ -n "$findings" ]; then
  printf '%s\n' "$findings"
  echo "$core depends on an engine or an unknown header: $(printf '%s\n' "$findings" | wc -l | tr -d ' ') places"
  exit 1
fi
echo "$(find "$core" -type f | wc -l | tr -d ' ') files, no engine"
