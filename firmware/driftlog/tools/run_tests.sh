#!/bin/sh
# Compiles and runs every test_*.cpp on the PC (g++ needed), four at a time. GitHub does this at every push.
#   sh tools/run_tests.sh
cd "$(dirname "$0")/.." || exit 1
out=$(mktemp -d)
export out
ls tools/test_*.cpp | xargs -P 4 -I{} sh -c '
  name=$(basename {} .cpp)
  if g++ -std=c++17 -O2 -Wall -Iinclude -I../synthpatch/lib/engine {} -o "$out/$name" && "$out/$name" > "$out/$name.log" 2>&1
  then echo "ok      $name"
  else echo "FAILED  $name"; tail -20 "$out/$name.log" 2>/dev/null; exit 1
  fi'
result=$?
rm -rf "$out"
exit $result
