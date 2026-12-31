#!/bin/sh
# Use the same source snapshot and Ubuntu packages for all three builds.
set -eu
cd "$(dirname "$0")/.."
docker build --target testbase -t netroute-testbase:local .
result=0
for mode in Release ASAN TSAN; do
    echo "=== Ubuntu $mode ==="
    docker run --rm --network none netroute-testbase:local sh -ec '
        mode=$1
        if [ "$mode" = Release ]; then
            set -- -DCMAKE_BUILD_TYPE=Release
        else
            set -- -DCMAKE_BUILD_TYPE=Debug "-D$mode=ON"
        fi
        cmake -S . -B build "$@"
        cmake --build build --parallel 2
        ctest --test-dir build --output-on-failure
    ' sh "$mode" || result=1
done
tests/compose-smoke.sh || result=1
exit "$result"
