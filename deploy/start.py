"""Run the HTTP demonstration in a single free web service."""
import json
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import time

stopping = False


def shutdown(*_):
    global stopping
    stopping = True


def main():
    signal.signal(signal.SIGTERM, shutdown)
    signal.signal(signal.SIGINT, shutdown)
    config = json.loads(Path("servers.json").read_text())
    config.update(bind="0.0.0.0", port=int(os.environ.get("PORT", "10000")),
                  workers=32, queue=64, idle_ms=15000)
    children = []
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "demo.json"
        path.write_text(json.dumps(config))
        try:
            for node in config["backends"]:
                port = node["port"]
                child = subprocess.Popen([sys.executable, "server.py", str(port),
                                          "--bind", "127.0.0.1"])
                children.append(child)
                deadline = time.monotonic() + 15
                while not stopping:
                    if child.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError(f"backend {port} failed to start")
                    try:
                        with socket.create_connection(("127.0.0.1", port), timeout=.5):
                            break
                    except OSError:
                        time.sleep(.1)
                if stopping:
                    return
            children.append(subprocess.Popen(["./netroute", str(path)]))
            while not stopping:
                for child in children:
                    if child.poll() is not None:
                        raise RuntimeError(f"demo process exited: {child.args[0]}")
                time.sleep(.25)
        finally:
            for child in reversed(children):
                if child.poll() is None:
                    child.terminate()
                    try:
                        child.wait(3)
                    except subprocess.TimeoutExpired:
                        child.kill()
                        child.wait()


if __name__ == "__main__":
    main()
