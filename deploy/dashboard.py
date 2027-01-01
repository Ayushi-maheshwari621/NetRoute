"""Demo-only HTTP handler. Each backend handles its own dashboard requests."""
import json
from pathlib import Path
import subprocess
import threading
from urllib.parse import urlsplit, parse_qs

from server import Handler

ROOT = Path(__file__).resolve().parent
GRAPH = json.loads((ROOT / "topology.json").read_text())
LINKS = [edge["a"] + edge["b"] for edge in GRAPH["edges"]]
ASSETS = {"/": ("index.html", "text/html"), "/app.js": ("app.js", "text/javascript"),
          "/style.css": ("style.css", "text/css"), "/mark.svg": ("mark.svg", "image/svg+xml")}
SLOTS = threading.BoundedSemaphore(2)


def shortest(query):
    """Accept only known nodes, edge IDs and integer costs. Never forward raw commands."""
    args = parse_qs(query, strict_parsing=True, keep_blank_values=True, max_num_fields=10)
    if set(args) - {"from", "to", *LINKS} or any(len(v) != 1 for v in args.values()):
        raise ValueError
    start, end = args["from"][0], args["to"][0]
    if start not in GRAPH["nodes"] or end not in GRAPH["nodes"]:
        raise ValueError
    commands = []
    for link in LINKS:
        if link not in args:
            continue
        value = args[link][0]
        a, b = link
        if value == "off":
            commands.append(f"remove {a} {b}")
        elif value.isascii() and value.isdecimal() and len(value) <= 4:
            commands.append(f"weight {a} {b} {int(value)}")
        else:
            raise ValueError
    commands.append(f"path {start} {end}")
    result = subprocess.run([str(ROOT / "router"), str(ROOT / "topology.json")],
                            input="\n".join(commands)+"\n", text=True, capture_output=True,
                            timeout=3, check=True)
    lines = result.stdout.splitlines()[1:]
    if lines[:-1] != ["ok"] * (len(commands)-1):
        raise RuntimeError
    if lines[-1] == "unreachable":
        return {"path": [], "cost": None}
    path, cost = lines[-1].split(" cost ")
    return {"path": path.split("-"), "cost": int(cost)}


class Dashboard(Handler):
    def reply(self, body, mime="application/json", status=200):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", mime+"; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy",
                         "default-src 'self'; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        url = urlsplit(self.path)
        if url.path in ASSETS:
            name, mime = ASSETS[url.path]
            self.reply((ROOT / "web" / name).read_bytes(), mime)
        elif url.path == "/api/request":
            self.reply({"backend": self.server.name, "port": self.server.server_port})
        elif url.path == "/api/topology":
            self.reply(GRAPH)
        elif url.path == "/api/route":
            if not SLOTS.acquire(blocking=False):
                return self.reply({"error": "Busy"}, status=503)
            try:
                self.reply(shortest(url.query))
            except (KeyError, ValueError):
                self.reply({"error": "Invalid route parameters"}, status=400)
            except (OSError, subprocess.SubprocessError, RuntimeError):
                self.reply({"error": "Router unavailable"}, status=503)
            finally:
                SLOTS.release()
        else:
            self.reply({"error": "Not found"}, status=404)


if __name__ == "__main__":
    import sys
    from server import Server
    port = int(sys.argv[1])
    with Server(("127.0.0.1", port), Dashboard) as server:
        server.name = f"backend-{port}"
        server.serve_forever()
