"""Run against an already built proxy. All ports are local and ephemeral."""
import concurrent.futures
import contextlib
import json
import os
import re
import signal
import socket
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import time

if not __debug__:
    raise RuntimeError("tests require Python assertions")
HOST = "127.0.0.1"
binary = sys.argv[1]


def free_port():
    with socket.socket() as sock:
        sock.bind((HOST, 0))
        return sock.getsockname()[1]


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True
    request_queue_size = 256


class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        try:
            data = bytearray()
            while chunk := self.request.recv(16384):
                data.extend(chunk)
                if data == b"duplex":
                    self.request.sendall(b"ready")
                    self.request.sendall(b"y" * (2**21))
                    continue
                if data == b"hold":
                    self.request.sendall(b"!")
                if data == b"reset":
                    self.request.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER,
                                            struct.pack("ii", 1, 0))
                    self.request.close()
                    return
                if data == b"finish":
                    self.request.shutdown(socket.SHUT_WR)
                if data.startswith(b"drop"):
                    self.request.sendall(b"partial")
                    return
            if data.startswith(b"duplex"):
                if data == b"duplex" + b"x" * (2**21):
                    self.request.sendall(b"ok")
                return
            if data == b"finish-tail":
                self.server.received.set()
                return
            if data:
                time.sleep(self.server.delay)
                self.request.sendall(self.server.tag + data)
        except OSError:
            pass


@contextlib.contextmanager
def backend(port=0, delay=0, received=None, tag=b""):
    with Server((HOST, port), Handler) as server:
        server.tag = tag
        server.received = received
        server.delay = delay
        thread = threading.Thread(target=server.serve_forever, args=(0.02,))
        thread.start()
        try:
            yield server.server_address[1]
        finally:
            server.shutdown()
            thread.join()


@contextlib.contextmanager
def proxy(ports, expected=None, stop=signal.SIGINT, **options):
    port = free_port()
    while port in ports:
        port = free_port()
    config = dict(port=port, rate=0, probe_ms=80, failures=2, recoveries=2,
                  connect_ms=300, idle_ms=5000,
                  backends=[dict(host="localhost", port=p) for p in ports])
    config.update(options)
    with tempfile.NamedTemporaryFile("w") as f, tempfile.TemporaryFile() as logs:
        json.dump(config, f)
        f.flush()
        p = subprocess.Popen([binary, f.name], stderr=logs)

        def wait_for(fragment):
            deadline = time.monotonic() + 6
            while time.monotonic() < deadline:
                if fragment in os.pread(logs.fileno(), 100000, 0):
                    return
                if p.poll() is not None:
                    break
                time.sleep(.01)
            raise AssertionError(fragment)

        try:
            wait_for(b"listening")
            yield port, wait_for
        finally:
            running = p.poll() is None
            if running:
                p.send_signal(stop)
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
                raise
            logs.seek(0)
            report = logs.read().decode()
            print(report, end="")
            assert running and p.returncode == 0
            assert "runtime error:" not in report and "Sanitizer" not in report
            final = dict((key,int(value)) for key,value in re.findall(
                r"(\w+)=(\d+)", report.splitlines()[-1]))
            assert final["active"] == 0
            assert final["accepted"] == final["rejected"] + final["completed"]
            for key, value in (expected or {}).items():
                assert final[key] == value, final


def connect(port):
    return socket.create_connection((HOST, port), timeout=8)


def exchange(port, payload, barrier=None, slow=False):
    with connect(port) as s:
        if barrier:
            barrier.wait(10)
        s.sendall(payload)
        s.shutdown(socket.SHUT_WR)
        if slow:
            time.sleep(.15)
        result = bytearray()
        while chunk := s.recv(16384):
            result.extend(chunk)
        return result


def rejected(port):
    try:
        with connect(port) as s:
            s.settimeout(1)
            assert s.recv(1) == b""
    except ConnectionResetError:
        pass


received = threading.Event()
with backend(delay=.05, received=received) as live:
    with proxy([live]) as (port, _):
        data = b"binary" + os.urandom(4 * 1024 * 1024 - 6)
        assert exchange(port, data, slow=True) == data
        with connect(port) as client, concurrent.futures.ThreadPoolExecutor(1) as pool:
            client.sendall(b"duplex")
            stream = client.makefile("rb")
            assert stream.read(5) == b"ready"

            def upload():
                client.sendall(b"x" * (2**21))
                client.shutdown(socket.SHUT_WR)

            task = pool.submit(upload)
            assert stream.read() == b"y" * (2**21) + b"ok"
            task.result()
            stream.close()
        assert exchange(port, b"drop") == b"partial"
        with connect(port) as client:
            client.sendall(b"finish")
            assert client.recv(1) == b""
            client.sendall(b"-tail")
            client.shutdown(socket.SHUT_WR)
            assert received.wait(2)
        with connect(port) as client:
            client.sendall(b"reset")
            client.settimeout(2)
            try:
                assert client.recv(1) == b""
            except ConnectionResetError:
                pass
        assert exchange(port, b"after") == b"after"
        barrier = threading.Barrier(100)
        with concurrent.futures.ThreadPoolExecutor(100) as pool:
            results = list(pool.map(lambda i: exchange(port, bytes([i]), barrier), range(100)))
            assert results == [bytes([i]) for i in range(100)]
    with proxy([free_port(), live], failures=100) as (port, wait):
        assert exchange(port, b"retry") == b"retry"
        wait(b"connect failed backend=0")
    with proxy([live], workers=1, queue=1, expected={"full":1}) as (port, _):
        with connect(port) as first:
            first.sendall(b"hold")
            assert first.recv(1) == b"!"
            with connect(port) as second:
                second.sendall(b"queued")
                rejected(port)
    with proxy([live], idle_ms=150, expected={"errors":1,"completed":1}) as (port, _):
        start = time.monotonic()
        rejected(port)
        assert time.monotonic()-start >= .12
    with proxy([live], rate=1, burst=1, expected={"limited":1}) as (port, _):
        assert exchange(port, b"allowed") == b"allowed"
        rejected(port)
    for sig in [signal.SIGINT, signal.SIGTERM]:
        with contextlib.ExitStack() as stack:
            with proxy([live], workers=1, queue=2, stop=sig, probe_ms=60000,
                       expected={"peak":1,"completed":1,"rejected":3,"full":1}) as (port, _):
                held = stack.enter_context(connect(port))
                held.sendall(b"hold")
                assert held.recv(1) == b"!"
                for _ in range(2):
                    stack.enter_context(connect(port))
                rejected(port)
            assert held.recv(1) == b""

# Observe actual backend identity through the proxy, including health transitions.
with backend(tag=b"A") as a, backend(tag=b"B") as b:
    # A refused first choice must not starve either surviving backend while
    # the health monitor is still counting consecutive failures.
    with proxy([free_port(),a,b], failures=100, probe_ms=60000) as (port, wait):
        replies = [exchange(port,b"x") for _ in range(6)]
        wait(b"connect failed backend=0")
        assert replies == [b"Ax",b"Bx"]*3, replies
    weighted = [dict(host=HOST,port=a,weight=3),dict(host=HOST,port=b,weight=1)]
    with proxy([a,b],strategy="weighted",backends=weighted) as (port, _):
        replies = [exchange(port,b"x") for _ in range(8)]
        assert replies == [b"Ax",b"Ax",b"Bx",b"Ax"]*2, replies
    for mode in ("rr", "weighted", "least", "ip_hash"):
        with proxy([a,b], strategy=mode) as (port, _):
            replies = [exchange(port,b"x") for _ in range(4)]
            if mode in ("rr","weighted"):
                assert replies == [b"Ax",b"Bx"]*2, replies
            if mode == "ip_hash":
                assert all(r == replies[0] for r in replies)
            if mode == "least":
                with connect(port) as held:
                    held.sendall(b"hold")
                    assert held.recv(1) == b"!"
                    assert exchange(port,b"x") == b"Bx"

with backend(tag=b"B") as b:
    a = free_port()
    with proxy([a,b]) as (port, wait):
        wait(b"backend=0 down")
        assert exchange(port,b"x") == b"Bx"
        with backend(a,tag=b"A"):
            wait(b"backend=0 up")
            assert sorted(exchange(port,b"x") for _ in range(2)) == [b"Ax",b"Bx"]

# A down backend must reject immediately even with the sole worker occupied.
with contextlib.ExitStack() as stack:
    with backend() as live:
        port, wait = stack.enter_context(proxy([live],workers=1,expected={"unavailable":1}))
        held = connect(port)
        held.sendall(b"hold")
        assert held.recv(1) == b"!"
    with held:
        wait(b"backend=0 down")
        rejected(port)

dead = free_port()
with proxy([dead]) as (port, wait):
    wait(b"backend=0 down")
    rejected(port)
    with backend(dead):
        wait(b"backend=0 up")
        assert exchange(port, b"recovered") == b"recovered"
print("Integration passed")
