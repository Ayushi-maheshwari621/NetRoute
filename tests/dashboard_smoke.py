"""Smoke-test a running dashboard: python3 tests/dashboard_smoke.py URL."""
import json
import sys
from urllib.error import HTTPError
from urllib.request import urlopen

if not __debug__: raise RuntimeError("tests require Python assertions")
base = sys.argv[1].rstrip("/")
get = lambda path: urlopen(base + path, timeout=90 if path == "/" else 10).read()
load = lambda path: json.loads(get(path))

assert b"NetRoute" in get("/")
assert all(get(path) for path in ("/app.js", "/style.css", "/mark.svg"))
graph = load("/api/topology")
assert {"A", "F"} <= set(graph["nodes"])
seen = {load("/api/request")["backend"] for _ in range(6)}
assert seen == {"backend-8001", "backend-8002", "backend-8003"}, seen
route = load("/api/route?from=A&to=F")
assert route == {"cost": 13, "path": list("ACBDEF")}
assert load("/api/route?from=A&to=F&BD=off") == {"cost": 13, "path": list("ACEF")}
assert load("/api/route?from=A&to=F&BD=0") == {"cost": 8, "path": list("ACBDEF")}
for query in ("from=A&to=F&BD=-1", "from=Z&to=F"):
    try:
        get("/api/route?" + query)
    except HTTPError as error:
        assert error.code == 400, error
    else:
        raise AssertionError(query)
route = load("/api/route?from=A&to=F&BD=9")
assert route == {"path": ["A", "C", "E", "F"], "cost": 13}
route = load("/api/route?from=A&to=F&AB=off&AC=off")
assert route["path"] == [] and route["cost"] is None
print("Dashboard smoke test passed")
