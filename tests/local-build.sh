#!/bin/sh
# Optional macOS verification with an existing Homebrew simdjson.
set -eu
dir=build-${1:-local}
case ${1:-local} in
  local) flags='' ;;
  asan) flags='-fsanitize=address,undefined -fno-sanitize-recover=all' ;;
  tsan) flags='-fsanitize=thread' ;;
  *) exit 2 ;;
esac
mkdir -p "$dir"
compile() {
  clang++ -std=c++20 -Wall -Wextra -Wpedantic -g -fno-omit-frame-pointer $flags \
    -Iinclude -DLOCAL_CHECK -isystem /opt/homebrew/include "$1" \
    -L/opt/homebrew/lib -lsimdjson -o "$dir/$2"
}
compile tests/unit.cpp unit
compile src/router.cpp router
compile src/main.cpp netroute
"$dir/unit"
printf 'path A F\nremove B D\npath A F\n' | "$dir/router"
python3 tests/cli.py "$dir/netroute" "$dir/router"
