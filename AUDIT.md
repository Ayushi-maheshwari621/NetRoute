# NetRoute verification checklist

Scope follows NetRoute_GPT_Prompt.md first and the ten-page NetRoute_Complete_Project_Guide.pdf second. Direct project edits supersede the chat batching instructions. The target is IPv4 TCP on Ubuntu. The original local checks used Darwin arm64 and Apple Clang 17. The Ubuntu rerun used the production nlohmann/json and GoogleTest paths. Benchmark figures compare native macOS with Ubuntu Docker.

| Requirement | Implementation and evidence | Result |
| --- | --- | --- |
| Move-only descriptors, close once, nonblocking I/O and deadline | socket.hpp, ownership and deadline in tests/unit.cpp. Full socketpair exercises the poll deadline. Failed localhost connect exercises SO_ERROR. | Passed on macOS and Ubuntu |
| Partial writes, bounded backpressure, idle expiry and FIN | Two 32 KiB buffers, MSG_NOSIGNAL, retry paths. tests/integration.py checks 4 MiB echo, delayed reader and backend, simultaneous 2 MiB each way, both half-close orders, reset, early EOF and idle expiry. | Passed on macOS and Ubuntu |
| Worker and queue bounds, reservation lifetime | Pool and Registry in control.hpp. shutdownPool, concurrentLeases, queue refusal with a held worker, 100 clients and peak 100 in concurrent integration phase. | Passed on macOS and Ubuntu |
| Signals and joins | Lock-free flag, monitor guard and joined workers. SIGINT and SIGTERM with one established relay and two queued clients, one overflow, final active zero and accepted equals completed plus rejected. | Passed on macOS and Ubuntu |
| RR, smooth weighted RR, least connections, IP hash | strategies checks 3:1 smooth order and multiple IP strings. Integration checks all four strategies, including 3:1 weighted routing and fair rotation after refused connections. Six default curl responses cycled through 8001–8003 twice. | Passed on macOS and Ubuntu |
| Health and failover | thresholds covers interrupted streaks and no eligible nodes for each strategy. Integration checks failed connect before data, unavailable with busy worker, continued probing, exclusion and reintegration. | Passed on macOS and Ubuntu |
| Token bucket | refill checks independent IPs, refill boundary, idle expiry and disabled mode. Integration checks a rate rejection. Benchmark rate is zero. | Passed on macOS and Ubuntu |
| Logging and metrics | src/main.cpp and final reports in build-*/check.log. Includes relay time, bytes, rejection causes, errors and health transitions. Reset test deliberately causes an error. | Passed on macOS and Ubuntu |
| JSON validation and CLI | tests/cli.py runs malformed inputs, invalid limits, unknown and duplicate fields, topology validation and command errors. | Passed with simdjson and nlohmann/json |
| Routing | graph.hpp, config/topology.json, paths, zeroCycle and CLI. A-C-B-D-E-F costs 13, removing B-D gives A-C-E-F at 13. Restore, disabled edits, zero cycles, disconnected nodes, unknown nodes, negative costs and BFS reachability covered. | Passed on macOS and Ubuntu |
| Benchmark and Python demo | benchmarks/release-macos.csv and benchmarks/release-ubuntu.csv. Six configurations × three runs × 10,000 requests, concurrency 100. Zero failed. CPU, peak RSS and relays cover each proxy process. Probe timing uses a separate restart experiment. | Passed on both platforms |
| C++20, warning flags, sanitizers | Normal, optimized, ASan+UBSan and separate TSan builds. Nine C++ cases, CLI checks and TCP suite passed in each. No compiler warnings or sanitizer diagnostics observed. | Passed locally and in Ubuntu (Release and both sanitizer configurations) |
| Ubuntu packages, CMake and CTest | CMakeLists.txt uses Threads, nlohmann_json, modern or legacy GoogleTest main target and three CTest entries. | Passed in Ubuntu 24.04 arm64 |
| Docker and Compose | Ubuntu stages, build-time CTest, non-root runtime, private backend DNS, readiness, loopback publication. Validated the rendered Compose config and exercised backend loss and recovery. | Smoke passed |

## Final scope review

- **Deliverables.** The two C++20 executables, JSON examples, threaded Python servers with configurable delay, unit and integration suites, benchmark script, four result CSVs, Dockerfile, Compose demo, architecture diagram and run instructions are included. The proxy uses POSIX sockets and poll. The simulator uses BFS and heap-based Dijkstra over the eight specified undirected links.
- **Failover regression.** Before the fix, six sequential requests with the first backend refusing connections reached the two survivors in the order B, B, A, B, B, B. The cursor now records a registry position across retries. The regression requires A, B, A, B, A, B while the failed server remains eligible. Another check requires two complete 3:1 weighted cycles. The Debug measurements predate this change. Release measurements use the corrected registry.
- **Boundaries.** The prompt excludes the optional dashboard, epoll, TLS, databases, AI, cloud and Kubernetes. Observability uses counters and logs. The optional HTTP metrics endpoint is omitted. No external services or changes to the host routing table are needed.
- **Repository.** Build trees, local logs, Finder metadata, environment files and the older preliminary CSV are excluded from Git. The original specification documents are external references and are unnecessary for building or testing.

## Reproduce local checks

Run from the repository root with the existing Apple Silicon toolchain and simdjson. The normal and sanitizer commands in README run all nine C++ tests, CLI and integration. Expect both cost-13 routes, CLI and configuration passed, and Integration passed. The extra optimized check used these commands with assertions enabled.

```sh
set -e
mkdir -p build
for pair in 'src/main.cpp netroute' 'src/router.cpp router' 'tests/unit.cpp unit'; do
  clang++ -O2 -Werror -Wall -Wextra -Wpedantic -std=c++20 -Iinclude -DLOCAL_CHECK \
    -isystem /opt/homebrew/include "${pair% *}" -L/opt/homebrew/lib -lsimdjson -o "build/${pair#* }"
done
build/unit
python3 tests/cli.py build/netroute build/router
python3 tests/integration.py build/netroute
python3 benchmarks/run.py --binary build-local/netroute > build-local/final.csv
```

The unit executable exits silently on success. The current runner emits 18 benchmark rows plus a header. The older Debug CSVs contain 15 rows each. Values vary by machine and workload.

## Ubuntu and Docker results

After correcting round-robin retries, we reran `tests/ubuntu.sh` directly from the repository root against the local Docker Desktop 4.103.0 engine 29.10.2 with Compose 5.8.1. Ubuntu 24.04 arm64 used GCC 13.3.0, CMake 3.28.3, GoogleTest 1.14.0, nlohmann/json 3.11.3 and Python 3.12.3. The final runner exited 0. The three entries were cli, unit (nine GoogleTest cases) and integration. No compiler warnings or sanitizer failures appeared in the final build and test output.

| Direct workspace run | Outcome | CTest elapsed |
| --- | --- | --- |
| Release | 3/3 passed | 2.62 s |
| Debug with ASan and UBSan | 3/3 passed | 3.19 s |
| Debug with TSan | 3/3 passed | 3.25 s |
| Compose | Passed loopback publication, three backend identities, removal of backend two and its return | n/a |

The full runner used the original workspace with no staging copy or additional permissions. Docker Desktop access to the Desktop folder remained denied. The rendered configuration had four services and zero mounts. The images include the backend script and proxy configuration, resolving the original bind-mount failure.

The smoke test confirmed publication at `127.0.0.1:8080`, all three backend identities, exclusion of backend two after it stopped and its return after restart. Compose warned that its jobs extension was unavailable during teardown. NetRoute defines no jobs. Docker label queries confirmed zero remaining containers and networks for `netroute_check_81807`. The local log is `build-docker-setup/final-audit.log` (ignored by Git).

## Ubuntu Docker benchmark (Debug)

This historical run used the previous five-configuration harness. The dedicated benchmark stage uses Ubuntu 24.04 arm64, GCC 13.3.0, CMake Debug, Python 3.12.3 and apache2-utils 2.4.58-1ubuntu8.21. ApacheBench, the proxy and three backend processes shared container loopback. The container ran as UID 65534 with `--rm --network none`, no mounts, no published ports and no additional permissions.

The runner exited 0. Each [Ubuntu](benchmarks/audit-ubuntu.csv) and [macOS](benchmarks/audit-macos.csv) CSV has three rows per configuration, 10,000 requests per row at concurrency 100, after a separate 100-request warmup per configuration. All 15 rows on each platform reported zero failures. The Ubuntu proxy logged zero errors, rejections and remaining active relays for all four strategies. The local diagnostics are in `build-docker-setup/ubuntu-benchmark.log`.

Ubuntu median throughput was 11,708 requests/s for round robin and 11,617 for least connections, compared with 16,312 and 16,527 on macOS. The direct backend also differed (6,063 versus 11,291 requests/s). See README for the complete throughput and latency comparison.

Each cell lists **macOS / Ubuntu**. CPU seconds, peak RSS and peak relays cover the entire proxy workload per strategy, counted once. Detection and recovery each use one separate probe experiment per strategy.

| Strategy | CPU seconds | Peak RSS KiB | Peak relays | Down ms | Up ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| rr | 3.335 / 3.019 | 8144 / 13840 | 100 / 103 | 2002.9 / 1994.4 | 1861.4 / 1937.8 |
| weighted | 3.026 / 2.650 | 8176 / 13840 | 100 / 102 | 2000.9 / 1991.1 | 1946.3 / 1934.4 |
| least | 3.311 / 3.063 | 8144 / 13840 | 100 / 104 | 1918.9 / 1984.8 | 1859.2 / 1942.4 |
| ip_hash | 2.194 / 2.396 | 8128 / 13840 | 101 / 102 | 1987.4 / 1988.6 | 1939.1 / 1935.6 |

Peak relays can exceed client concurrency while earlier connections finish closing. RSS is the process high-water mark reported by each OS. Probe phase and 10 ms log polling affect detection and recovery timings.

## Release benchmark verification

[Reproduction commands](README.md#reproduce-the-release-runs) · [macOS CSV](benchmarks/release-macos.csv) · [Ubuntu CSV](benchmarks/release-ubuntu.csv)

After the round-robin fix, both Release binaries were built from the same workspace source with `-O3 -DNDEBUG` and no sanitizers. The native ARM64 run used Apple Clang 17, simdjson, Python 3.14.4 and ApacheBench 2.3 revision 1913912. Ubuntu 24.04 ARM64 used GCC 13.3, nlohmann/json 3.11.3, Python 3.12.3 and ApacheBench 2.3 revision 1903618. The existing local `netroute-benchmark:release` image (ID prefix `b5d87ba71f23`) provided tools only. The container rebuilt the streamed sources in a fresh directory as UID 65534 with loopback only. No mounts, published ports, image pulls, installs or permission changes were required.

**Checks.** Both runners exited 0. Both CSVs contain 18 rows, with run IDs 1–3 for each strategy and backend count. Every measured row recorded 10,000 completed requests at concurrency 100 with zero failures. The harness checks for non-2xx responses, unexpected response lengths and incomplete runs. The 12 separate warmups are excluded from the 360,000 measured requests. All ten proxy workload processes reported zero errors, zero rejected connections and zero remaining active relays. Local stderr logs are in `build-release-audit/macos.log` and `build-release-audit/ubuntu.log`.

**Matched single server.** The first server stays alive between direct and proxied tests. Only the request destination changes from port 8001 to the round-robin listener at port 8080. Mac throughput changed from 11,032 to 9,526 requests/s (−13.7%) and Ubuntu from 5,865 to 5,572 (−5.0%). The [separate three-backend results](README.md#three-configured-backends) include all four strategies. No prior Debug row is used as a control.

**Process metrics.** Each proxy's CPU seconds, peak RSS and peak active relays span startup, warmup, three measured runs and shutdown. These values repeat in each group of three CSV rows and are counted once below. Direct access has no proxy counters. Only three-backend cases perform a separate restart experiment. Another proxy process observes the third server stopping and returning. Down timing starts after the server stops, up timing after replacement readiness. The script polls logs every 10 ms with two consecutive probes required at 1,000 ms intervals. Timings depend on probe phase. Dashes indicate no restart experiment.

| Platform | Backends | Strategy | CPU s | Peak RSS KiB | Peak relays | Down ms | Up ms |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| macOS | 1 | rr | 2.106 | 8112 | 100 | — | — |
| macOS | 3 | rr | 3.250 | 7968 | 100 | 1993.2 | 1961.5 |
| macOS | 3 | weighted | 3.109 | 8000 | 100 | 1989.3 | 1959.0 |
| macOS | 3 | least | 3.228 | 7968 | 100 | 2036.9 | 1920.0 |
| macOS | 3 | ip_hash | 2.100 | 7968 | 100 | 1930.6 | 1882.5 |
| Ubuntu | 1 | rr | 2.344 | 13968 | 102 | — | — |
| Ubuntu | 3 | rr | 2.904 | 13968 | 103 | 1977.4 | 1947.6 |
| Ubuntu | 3 | weighted | 2.561 | 13968 | 105 | 1993.5 | 1936.8 |
| Ubuntu | 3 | least | 2.958 | 13968 | 104 | 1982.8 | 1940.8 |
| Ubuntu | 3 | ip_hash | 2.310 | 13968 | 102 | 1975.4 | 1943.4 |

## Live deployment verification

Render reported a successful deployment of [`b6c8bc0`](https://github.com/Ayushi-maheshwari621/NetRoute/commit/b6c8bc0) on the existing Free service. The public HTML, JavaScript, CSS and SVG matched the committed files byte for byte.

| Check | Observed result |
| --- | --- |
| [Load balancer](docs/screenshots/load-balancer.jpg) | Three initial requests, a batch of ten and one single request all succeeded. Backends 8001, 8002 and 8003 returned 4, 6 and 4 responses respectively. The browser measured a 303 ms average round trip in this session. |
| [Routing simulator](docs/screenshots/routing-simulator.jpg) | Removing B–D changed A–C–B–D–E–F to A–C–E–F. Both cost 13. Restoring B–D and setting its weight to zero reduced the cost to 8. Reset restored cost 13. |
| Validation | A negative weight triggered an inline message. Correcting it cleared the error and recalculated the route. |
| Dashboard smoke test | Passed on Render and locally with mount-free dashboard Compose. Checks include all three backends, disconnected paths, negative weights and unknown nodes. |

Browser latency includes the network round trip and is separate from the local proxy benchmarks. Other visitors and health probes can affect the response order. To repeat the public smoke test, run `python3 tests/dashboard_smoke.py https://netroute-lqct.onrender.com/`. This Mac’s Python needed `SSL_CERT_FILE=/etc/ssl/cert.pem` for that command to verify HTTPS.

The earlier mount-free `tests/ubuntu.sh` run passed all three CTest entries in each of Release, ASan/UBSan and TSan, plus the four-service Compose smoke test. The frontend redesign left the C++ core unchanged.

## Remaining verification limits

- No outstanding requested Ubuntu or Compose test failures. Execution was on Linux arm64 inside Docker Desktop. Native x86-64 Ubuntu, WSL2 and the minimum supported CMake version were not exercised.
- Integration tests and benchmarks used local services. The public HTTPS check is recorded separately above. A real TCP blackhole and forced EINTR at every syscall were not tested. The connect timer covers socket attempts after synchronous getaddrinfo. Slow DNS can delay shutdown. Checks rule out obvious self-routes, not every DNS alias. CPU and RSS measurements cover the proxy process only.
