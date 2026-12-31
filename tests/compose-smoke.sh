#!/bin/sh
# Run from the project root with a local Docker engine and free port 8080.
set -eu
compose() {
    docker compose -p "netroute_check_$$" "$@"
}
wait_for() {
    for i in $(seq 1 30); do
        if compose logs proxy | grep -Fq "$1"; then return; fi
        sleep 1
    done
    compose logs
    exit 1
}
check_servers() {
    replies=$(
        for i in 1 2 3 4 5 6; do
            curl --noproxy '*' --max-time 4 -fsS http://127.0.0.1:8080/ || exit 1
        done
    )
    test "$(printf '%s\n' "$replies" | sort -u)" = "$1"
}
compose config -q
trap 'compose down' EXIT
compose up -d --build
wait_for 'listening '
test "$(compose port proxy 8080)" = 127.0.0.1:8080
all='backend-8001
backend-8002
backend-8003'
check_servers "$all"
compose stop two
wait_for 'backend=1 down'
check_servers 'backend-8001
backend-8003'
compose start two
wait_for 'backend=1 up'
check_servers "$all"
echo "Compose smoke passed"
