# NetRoute

**[Live demo](https://netroute-lqct.onrender.com/)** · Use the dashboard to send requests and see which backend handled each request. The first request after an idle period may take about a minute while Render wakes the service.

NetRoute contains two independent C++20 programs. `netroute` balances real IPv4 TCP connections. `router` models an undirected graph in memory and never changes system routes.

| [Load balancer](https://netroute-lqct.onrender.com/#traffic) | [Routing simulator](https://netroute-lqct.onrender.com/#routing) |
| --- | --- |
| ![TCP proxy distributing 14 successful requests across three backends](docs/screenshots/load-balancer.jpg) | ![Dijkstra’s shortest path from A to F through C, B, D and E at cost 13](docs/screenshots/routing-simulator.jpg) |

Select **Run 10 requests** to see which backends reply and how long each request takes. In the simulator, select **Remove link** with B–D selected. Dijkstra finds a route with two fewer hops at the same cost. Edits affect only your simulation.

See [the verification checklist](AUDIT.md) for test evidence and platform limits.

## Run the dashboard locally

You need Git and Docker with Compose v2 and a running engine. After cloning, the dashboard runs independently of Render. No cloud account, API keys or host directory mounts are needed. The first build downloads public images and build dependencies.

```sh
git clone https://github.com/Ayushi-maheshwari621/NetRoute.git
cd NetRoute
docker compose -f compose.dashboard.yaml up -d --build --wait
```

Open [the dashboard](http://127.0.0.1:10000/) and try **Run 10 requests**. In [Routing simulator](http://127.0.0.1:10000/#routing), remove B–D. The route changes from A–C–B–D–E–F to A–C–E–F and still costs 13. For an optional check, run `python3 tests/dashboard_smoke.py http://127.0.0.1:10000`. Stop the dashboard with `docker compose -f compose.dashboard.yaml down`.

## Run the four-container CLI demo

The default Compose file exposes plain backend names on port 8080 for testing failover independently of the dashboard.

With Docker Compose and curl available, run these commands from the repository root. Leave port 8080 free.

```sh
docker compose up -d --build --wait
for i in 1 2 3; do curl --retry 5 --retry-connrefused -fsS http://127.0.0.1:8080/; done
printf 'path A F\nremove B D\npath A F\n' | docker compose exec -T proxy ./router
docker compose down
```

Expect three different backend names and two routes costing 13. The second route avoids B-D. The demo publishes only the proxy on host loopback and uses no host mounts. The graph simulator is independent of the proxy.

## Ubuntu verification with Docker

From the repository root, run `tests/ubuntu.sh` with a local Docker engine, Compose and curl. Leave port 8080 free. The runner builds an Ubuntu 24.04 test image, then uses three fresh containers with loopback networking only. Each runs CMake and CTest for Release, ASan plus UBSan, or TSan. It then runs the Compose smoke test. Expect three passing CTest entries per configuration and `Compose smoke passed`. It returns a failure status if any configuration fails. Docker can download official images and Ubuntu packages. Test containers are disposable and the local image cache remains.

**Verified directly from NETROUTE after the round-robin retry fix.** `tests/ubuntu.sh` exited 0 on Ubuntu 24.04 arm64 under Docker Desktop 4.103.0 with no additional permissions. All three CTest entries passed in each build with GCC 13.3.0, GoogleTest 1.14.0 and nlohmann/json 3.11.3. CTest took 2.62 s in Release, 3.19 s with ASan/UBSan and 3.25 s with TSan.

The mount-free Compose smoke test passed loopback publication, failover and recovery. Compose warned about its jobs extension during teardown. Docker confirmed no remaining test containers or networks. See [AUDIT.md](AUDIT.md) and the local log `build-docker-setup/final-audit.log`.

## Ubuntu / WSL2

Run commands from the project root. The target is Ubuntu 22.04 or newer with a C++20 compiler. Required packages are `build-essential cmake nlohmann-json3-dev libgtest-dev python3`. The demo uses curl and the benchmark uses ApacheBench from apache2-utils. CMake requires version 3.16 or later and does not download dependencies.

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j 2
(cd build-linux && ctest --output-on-failure)
```

Expect three passing CTest entries, cli, unit and integration. Integration starts temporary loopback services, so it requires permission to bind sockets and enough file descriptors for concurrent clients. To check for memory errors and races separately, run

```sh
for mode in ASAN TSAN; do
  cmake -S . -B build-$mode -DCMAKE_BUILD_TYPE=Debug -D$mode=ON &&
  cmake --build build-$mode -j 2 &&
  (cd build-$mode && ctest --output-on-failure) || exit 1
done
```

For an optional local check on Apple Silicon with Clang and simdjson already under /opt/homebrew, use the following commands. This path uses simdjson and assertions in place of the Ubuntu JSON reader and GoogleTest runner. Both paths share the same proxy, graph and unit test logic.

```sh
for mode in local asan tsan; do
  tests/local-build.sh "$mode" &&
  python3 tests/integration.py build-$mode/netroute || exit 1
done
```

A successful run prints both cost-13 paths, `CLI and configuration passed` and `Integration passed` for each mode. The unit runner exits silently on success. The integration test covers a 4 MiB binary round trip, a slow reader and backend, half-closes in both directions, premature EOF, reset, 100 connected clients, a full queue, rate rejection, idle timeout, connect retry, shutdown during relay and recovery from an empty healthy set.

## Try the proxy

Run each of these commands in its own terminal. Substitute `build-local` for `build-linux` when using the local check.

```sh
python3 backend_servers/server.py 8001
python3 backend_servers/server.py 8002 --delay 0.2
python3 backend_servers/server.py 8003
./build-linux/netroute config/servers.json
```

Run `curl -s http://127.0.0.1:8080/` repeatedly in another terminal. Expect backend-8001, backend-8002 and backend-8003 in rotation. Stop the second server, watch for `backend=1 down`, then restart it and look for `backend=1 up`. Indices are zero-based. Ctrl+C stops the proxy. Stop the Python processes separately.

For a container demo, `docker compose up --build` builds the Ubuntu image and starts three private backends. Only the proxy publishes a host port, 127.0.0.1:8080. Use `docker compose stop two` and `docker compose start two` to simulate failure and recovery. Use `docker compose down` to clean up. The Dockerfile installs packages only inside the image and runs all three CTest entries during the build. Compose waits for backend health checks. The images include the backend script and config/docker.json, so Docker needs no host directory mounts. Run `docker compose up --build` again after editing them. If you change its listen port, change the container side of the Compose port mapping too.

With Docker Compose v2 or later, a local engine and port 8080 free, `tests/compose-smoke.sh` builds the stack in a dedicated project, checks loopback publication, verifies all three identities, stops and restarts server two, and tears the stack down on exit. Expect `Compose smoke passed`. This command can fetch images and packages.

## How a connection moves

```text
client -> listener -> IP bucket -> bounded queue -> worker -> backend lease
                                                      |          ^
                                              poll / relay       |
                                                      |    health registry <- TCP probes
                                                      v
                                                backend socket
```

* `src/main.cpp` reads JSON at startup. The accept loop owns the per-IP buckets. Each connection costs one token. The monotonic refill rate defaults to 100 per second with a burst of 200. Set rate to 0 to disable. During admission and periodic reporting, cleanup expires idle buckets after at least 60 seconds and a full refill period.
* `include/netroute/control.hpp` provides Pool, Registry and Limiter. Each of 128 workers handles one connection. Up to 256 more wait. The listener closes overflow connections. Selection and reservation share a mutex. Destroying a lease releases the active count even when connect fails. No registry lock spans network I/O.
* `include/netroute/socket.hpp` owns descriptors and uses nonblocking poll. Each direction holds at most 32 KiB. A pending send pauses reads in that direction. EOF propagates a write shutdown after draining, while reverse traffic continues. The idle timer measures time without progress in either direction. SIGINT and SIGTERM set a lock-free flag. Poll loops check it at least every 100 ms during normal socket waits. Queued jobs abandon new work and threads join.
* Each backend starts eligible. The monitor probes sequentially and waits probe_ms between rounds. Consecutive failures and recoveries default to two each. Failed connects retry untried eligible servers before relay begins. No bytes are replayed after relay starts. When all servers are down the proxy closes clients and keeps probing.
* Every five seconds and at shutdown, stderr reports accepted, rejected, active and completed relays, errors, bytes in both directions and cumulative relay time in milliseconds. A failed attempt can count as an error even if a later backend succeeds. Active excludes queued and connecting clients. Peak simultaneous relays, full-queue, rate-limit and unavailable rejections, process CPU microseconds and maximum RSS in KiB are included. Probe transitions are logged separately. The final report follows all worker joins. Periodic snapshots read counters independently.

Edit config/servers.json and restart to change bind, port, workers, queue, connect_ms, idle_ms, probe_ms, failures, recoveries, rate, burst, strategy or backend host, port and positive integer weight.

The default JSON files show every setting. Only backends is required for the proxy. Use a nonempty list of distinct host and port pairs. Hosts and bind addresses accept IPv4 addresses or hostnames without whitespace. Avoid aliases of the listener. Obvious self-routes are rejected, but names are resolved at connection time. Ports range from 1 to 65535 and workers from 1 to 4096. Other numeric settings are positive signed 32-bit integers except rate, which also accepts zero. Unknown keys, duplicate keys, fractions and boolean numeric values fail at startup. Probe failures determine health independently of client connect retries.

| strategy | Selection |
| --- | --- |
| rr | Advance through registry order, skipping unavailable or already attempted servers |
| weighted | Add weights to credits, choose the largest credit and subtract the total from it |
| least | Choose the fewest reservations, breaking ties by configuration order |
| ip_hash | Hash the source IP modulo eligible count. Loopback clients share one destination |

All strategies scan the small registry to filter health and failed attempts. Hash affinity can change with membership or standard library implementation. TCP probes check connectivity only. The connect timeout starts after synchronous hostname lookup, so slow DNS can delay shutdown. Queue time is separate from relay idle time. Use trusted local clients for this demonstration.

## Routing simulator

```sh
./build-linux/router config/topology.json <<'END'
path A F
remove B D
path A F
restore B D
weight B D 0
path A F
quit
END
```

Expect A-C-B-D-E-F at cost 13, A-C-E-F at cost 13 and A-C-B-D-E-F at cost 8. Changes last for the running session. Changing a disabled link's weight leaves it disabled. Unknown nodes and links, negative weights and unreachable destinations produce messages.

Use `reachable A F` for an unweighted breadth-first search. Node names are unique, nonempty tokens. Each undirected pair appears once. Edge weights are integers from 0 through 2147483647 and path totals use 64 bits.

Graph in include/netroute/graph.hpp stores both directions of each link. Dijkstra's min-heap orders entries by cost then the full sequence of names. Settling each node once prevents zero-cost cycles. Nonnegative weights ensure that extending a path cannot reduce its cost. Keeping complete paths makes tie breaking explicit for this teaching example. With V nodes and E edges, up to O(E) heap entries can each store O(V) names, and heap comparisons can inspect O(V) names.

## Benchmark

[macOS Release CSV](benchmarks/release-macos.csv) · [Ubuntu Docker Release CSV](benchmarks/release-ubuntu.csv)

Both Release executables were rebuilt after the round-robin retry correction. Each platform completed 180,000 measured requests with **zero failed requests**. The tables show the median of three runs for each metric. Latencies are in milliseconds.

### One backend, matched workload

One threaded Python process on 127.0.0.1:8001 served both tests. ApacheBench connected directly first, then through NetRoute on port 8080 with only that backend configured. The change is 100 × (proxy throughput / direct throughput − 1), computed before rounding.

| Platform | Path | Requests/s | Change | P50 | P95 | P99 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| macOS | Direct | 11,032 | — | 9 | 9 | 16 |
| macOS | Proxy (rr) | 9,526 | -13.7% | 10 | 12 | 50 |
| Ubuntu | Direct | 5,865 | — | 17 | 18 | 19 |
| Ubuntu | Proxy (rr) | 5,572 | -5.0% | 18 | 20 | 28 |

Throughput fell 13.7% on macOS and 5.0% on Ubuntu Docker. Median P95 rose by 3 ms and 2 ms respectively. These are end-to-end differences under this load, including proxy health checks, TCP handling and process scheduling.

### Three configured backends

The runner then starts ports 8002 and 8003. The proxy uses all three configured endpoints, with weights 3, 2 and 1 for weighted round robin. IP hash sees one loopback source and sends its traffic to one backend. This experiment measures strategy behavior with a larger pool. It cannot isolate the cost of proxying.

| Platform | Strategy | Requests/s | P50 | P95 | P99 |
| --- | --- | ---: | ---: | ---: | ---: |
| macOS | rr | 16,051 | 6 | 7 | 12 |
| macOS | weighted | 11,035 | 6 | 18 | 19 |
| macOS | least | 16,207 | 6 | 7 | 10 |
| macOS | ip_hash | 10,116 | 9 | 10 | 61 |
| Ubuntu | rr | 11,480 | 9 | 13 | 15 |
| Ubuntu | weighted | 9,985 | 8 | 20 | 21 |
| Ubuntu | least | 11,404 | 9 | 10 | 11 |
| Ubuntu | ip_hash | 5,806 | 17 | 18 | 18 |

Round robin and least connections were within 1% of each other on both platforms. Individual macOS runs varied substantially. Round robin ranged from 8,158 to 16,268 requests/s and weighted round robin from 5,454 to 12,929. All trials are included.

### Workload

For each of the six configurations the script runs a 100-request warmup followed by three independent ApacheBench invocations with `ab -q -n 10000 -c 100 http://127.0.0.1:PORT/`. Every request opens a fresh connection, uses the same HTTP GET path and receives the same 13-byte response body. Python servers use zero configured delay. NetRoute uses [benchmark.json](config/benchmark.json) with rate limiting disabled, 128 workers and a 256-connection queue. The runner selects the strategy and takes the first one or all three backend entries. Runs are sequential in table order, macOS before Ubuntu. The fixed order and short sample limit conclusions about other workloads.

### Reproduce the Release runs

Run from the project root, one platform at a time. The macOS commands use Apple Silicon, Apple Clang, an existing Homebrew simdjson installation, Python 3 and ApacheBench. Leave loopback ports 8001–8003 and 8080 free.

```sh
mkdir -p build-release-audit
clang++ -std=c++20 -O3 -DNDEBUG -Wall -Wextra -Wpedantic -Iinclude -DLOCAL_CHECK \
  -isystem /opt/homebrew/include src/main.cpp -L/opt/homebrew/lib -lsimdjson \
  -o build-release-audit/netroute
python3 benchmarks/run.py --binary build-release-audit/netroute \
  > build-release-audit/macos.csv 2> build-release-audit/macos.log
```

The Ubuntu run requires a local Docker engine and the existing `netroute-benchmark:release` image with CMake, GCC, nlohmann/json, ApacheBench and Python. The image serves as a toolchain. Streaming the current source into a fresh directory and rebuilding prevents an old binary or script from being measured. No image pull, package installation, host mount or port publication is needed with that image present.

```sh
mkdir -p build-release-audit
COPYFILE_DISABLE=1 tar -cf - CMakeLists.txt src/*.cpp include/netroute/*.hpp \
  config/benchmark.json backend_servers/server.py benchmarks/run.py | \
docker run --pull=never --rm -i --network none netroute-benchmark:release sh -ec '
  cd "$(mktemp -d)"
  tar -xf -
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF >&2
  cmake --build build --target netroute --parallel 2 >&2
  grep CXX_FLAGS build/CMakeFiles/netroute.dir/flags.make >&2
  python3 --version >&2
  ab -V >&2
  python3 benchmarks/run.py
' > build-release-audit/ubuntu.csv 2> build-release-audit/ubuntu.log
```

For a native Ubuntu build with ApacheBench available, run `python3 benchmarks/run.py --binary build-linux/netroute`. Each invocation writes 18 measurements plus a header to stdout and proxy diagnostics to stderr. The CSV key is `(strategy, backends, run)`. See [AUDIT.md](AUDIT.md#release-benchmark-verification) for process metrics and health timings.

### Historical Debug results

[macOS Debug](benchmarks/audit-macos.csv) and [Ubuntu Docker Debug](benchmarks/audit-ubuntu.csv) predate the retry fix. They contain direct requests and four three-backend strategies. They have no one-backend proxy control. The [audit](AUDIT.md#ubuntu-docker-benchmark-debug) preserves their original measurements.
