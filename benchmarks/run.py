"""Run local HTTP measurements. CSV goes to stdout and diagnostics to stderr."""
import argparse
import contextlib
import csv
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time


def stop(process):
    process.terminate()
    try:
        process.wait(10)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise


@contextlib.contextmanager
def service(command, port, logs=None):
    process = subprocess.Popen(command, stderr=logs)
    try:
        for _ in range(150):
            time.sleep(.03)
            if process.poll() is not None:
                raise RuntimeError(f"service failed on port {port}")
            try:
                with socket.create_connection(("127.0.0.1", port), timeout=.2):
                    break
            except OSError:
                continue
        else:
            raise TimeoutError(port)
        yield process
        if process.poll() is not None:
            raise RuntimeError(f"service exited early on port {port}")
    finally:
        if process.poll() is None:
            stop(process)
        if logs is not None and process.returncode != 0:
            logs.seek(0)
            raise RuntimeError(logs.read().decode())


def measure(port):
    url = f"http://127.0.0.1:{port}/"
    rows = []
    for run in range(args.runs + 1):
        count = args.requests if run else args.clients
        report = subprocess.check_output(
            ["ab", "-q", "-n", str(count), "-c", str(args.clients), url],
            text=True, env=dict(os.environ, LC_ALL="C"))

        def value(pattern):
            match = re.search(pattern, report, re.MULTILINE)
            if not match:
                raise ValueError(report)
            return match.group(1)

        failed = int(value(r"Failed requests:\s+(\d+)"))
        if int(value(r"Complete requests:\s+(\d+)")) != count or "Non-2xx responses:" in report:
            raise RuntimeError(report)
        if not run and failed:
            raise RuntimeError("warmup failures: " + report)
        if int(value(r"Document Length:\s+(\d+)")) != len(b"backend-test\n"):
            raise RuntimeError("unexpected response length: " + report)
        if run:
            rows.append([run, value(r"Requests per second:\s+([\d.]+)"),
                         *(value(r"^\s*" + str(p) + r"%\s+(\d+)") for p in (50,95,99)),
                         failed, failed/count])
    return rows


def start_backend(port):
    return service([sys.executable, "backend_servers/server.py", str(port), "--uniform"], port)


def transition(log, marker):
    start = time.monotonic()
    while time.monotonic()-start < 15:
        if marker in os.pread(log.fileno(), 1000000, 0):
            return round((time.monotonic()-start)*1000, 1)
        time.sleep(.01)
    raise TimeoutError(marker)


parser = argparse.ArgumentParser()
parser.add_argument("--binary", default="build/netroute")
parser.add_argument("--requests", type=int, default=10000)
parser.add_argument("--clients", type=int, default=100)
parser.add_argument("--runs", type=int, default=3)
args = parser.parse_args()
if not (args.requests >= args.clients > 0 and args.runs > 0):
    parser.error("require requests >= clients > 0 and runs > 0")
config = json.loads(Path("config/benchmark.json").read_text())
ports = [b["port"] for b in config["backends"]]
if (config["rate"] or config["bind"] != "127.0.0.1" or len(ports) != 3 or
        any(b["host"] != "127.0.0.1" for b in config["backends"])):
    parser.error("benchmark requires three loopback backends and rate 0")

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(["strategy","backends","requests","concurrency","run","requests_per_second",
                 "p50_ms","p95_ms","p99_ms","failed","error_fraction","proxy_cpu_us",
                 "proxy_peak_rss_kib","peak_relays","down_ms","up_ms"])


def record(strategy, count, rows, metrics):
    for row in rows:
        writer.writerow([strategy, count, args.requests, args.clients, *row, *metrics])
    sys.stdout.flush()


def benchmark_proxy(strategy, count, last=None):
    settings = dict(config, strategy=strategy, backends=config["backends"][:count])
    print(f"{strategy} backends={count}", file=sys.stderr)
    with tempfile.NamedTemporaryFile("w") as f, tempfile.TemporaryFile() as logs:
        json.dump(settings, f)
        f.flush()
        with service([args.binary, f.name], settings["port"], logs):
            rows = measure(settings["port"])
        logs.seek(0)
        report = logs.read().decode()
        print(report, end="", file=sys.stderr)
        stats = dict(re.findall(r"(\w+)=(\d+)", report.splitlines()[-1]))
        if int(stats["active"]) or int(stats["rejected"]) or " down" in report:
            raise RuntimeError("proxy overloaded or backend unavailable")
        down = up = ""
        if last is not None:
            # Restart only the third server, outside the measured proxy process.
            with tempfile.TemporaryFile() as probes:
                with service([args.binary, f.name], settings["port"], probes):
                    last.close()
                    down = transition(probes, b"backend=2 down")
                    last.enter_context(start_backend(ports[2]))
                    up = transition(probes, b"backend=2 up")
        record(strategy, count, rows, [stats["cpu_us"], stats["rss_kib"],
                                       stats["peak"], down, up])


# Keep the same single Python process for the direct and proxied paths.
with start_backend(ports[0]):
    record("direct", 1, measure(ports[0]), [""] * 5)
    benchmark_proxy("rr", 1)
    with start_backend(ports[1]), contextlib.ExitStack() as last:
        last.enter_context(start_backend(ports[2]))
        for strategy in ("rr", "weighted", "least", "ip_hash"):
            benchmark_proxy(strategy, 3, last)
