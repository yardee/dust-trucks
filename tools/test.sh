#!/bin/bash
# tools/test.sh [areas...]   e.g. tools/test.sh base soil
# MODE=debug|asan selects the build mode, BUILD_DIR another output folder.
set -u
cd "$(dirname "$0")/.." || exit 2

mode="${MODE:-release}"
name="$(IFS=-; echo "$*")"
name="${name//,/-}"
name="${name:-all}"
[ "$mode" = release ] || name="$name-$mode"
build="${BUILD_DIR:-build/$name}"
areas="$(IFS=,; echo "$*")"

if ! scons -Q -s -j 6 "build_dir=$build" "areas=$areas" "mode=$mode"; then
  echo "build failed"
  exit 1
fi

checks="$(sed "s|^|$build/tests/|" "$build/tests.txt")"
if [ $# -eq 0 ]; then
  for script in tools/check_*.sh; do
    [ -f "$script" ] && checks="$checks"$'\n'"$script"
  done
fi
if [ -z "$checks" ]; then
  echo "no tests found"
  exit 1
fi

logs="$build/logs"
rm -rf "$logs"
mkdir -p "$logs"
export logs
printf '%s\n' "$checks" | xargs -P 6 -I{} /bin/bash -c '
  exec 2>/dev/null
  name="$(basename "$1")"
  "$1" >"$logs/$name.log" 2>&1
  code=$?
  last="$(tail -n 1 "$logs/$name.log")"
  if [ $code -eq 0 ]; then
    printf "ok    %-24s %s\n" "$name" "$last"
  else
    touch "$logs/$name.failed"
    printf "FAIL  %-24s exit %d: %s\n" "$name" "$code" "$last"
  fi
' _ {}

failed=0
for marker in "$logs"/*.failed; do
  [ -f "$marker" ] || continue
  failed=$((failed + 1))
  echo
  echo "--- $(basename "$marker" .failed)"
  awk '/^run /{held=$0; next} /^ok /{held=""; next} {if (held) print held; held=""; print} END{if (held) print held}' \
    "${marker%.failed}.log"
done
if [ $failed -ne 0 ]; then
  echo
  echo "$failed failed"
  exit 1
fi
echo "all tests passed"
