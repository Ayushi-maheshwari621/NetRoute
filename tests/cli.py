"""Exercise real config files and both command-line programs."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__:
    raise RuntimeError("tests require Python assertions")
proxy, router = sys.argv[1:]
root = Path(__file__).resolve().parents[1]
topology = root / "config/topology.json"


def run(command, data=""):
    result = subprocess.run(command, input=data, text=True, capture_output=True, timeout=6)
    assert "runtime error:" not in result.stderr and "Sanitizer" not in result.stderr, result
    return result


def invalid(binary, config):
    with tempfile.NamedTemporaryFile("w") as f:
        f.write(config if isinstance(config, str) else json.dumps(config))
        f.flush()
        result = run([binary, f.name])
        assert result.returncode == 1 and result.stderr and "listening" not in result.stderr, result


server = dict(host="127.0.0.1", port=8001)
base = dict(backends=[server])
for key, value in [
    ("bind", ""), ("bind", "localhost\0bad"), ("workers", 0), ("workers", 4097),
    ("port", 65536), ("port", True), ("port", 3.5), ("queue", -1), ("idle_ms", 0),
    ("probe_ms", -2), ("connect_ms", 0), ("failures", 0), ("recoveries", 0),
    ("burst", 0), ("rate", -1), ("rate", 2**64-1), ("strategy", "unknown"),
    ("workres", 3), ("backends", []), ("backends", [server, server]),
    ("backends", [dict(server, port=8080)]), ("backends", {}),
]:
    invalid(proxy, dict(base, **{key: value}))
for bad in [dict(host="a"), dict(server, port=0), dict(server, weight=0),
            dict(server, host="bad host"), dict(server, weigth=5), dict(server, host=3)]:
    invalid(proxy, dict(backends=[bad]))
for text in ['{"rate":1,"rate":2,' + json.dumps(base)[1:], json.dumps(base)+"{}", "[]", "{"]:
    invalid(proxy, text)

edge = dict(a="a", b="b", weight=0)
for nodes, edges in [([], []), (["a","a"], []), (["bad name"], []), (["a"], [edge]),
                     (["a","b"], [dict(edge, weight=-1)]), (["a","b"], [dict(edge, weight=2**40)]),
                     (["a","b"], [edge, dict(edge, a="b", b="a")])]:
    invalid(router, dict(nodes=nodes, edges=edges))

result = run([router, str(topology)], """show A F
remove D B
weight B D 0
path A F
restore B D
path A F
weight B D -1
path A F
remove E F
remove D F
reachable A F
path F A
path A Z
remove A F
weight A B 1.5
quit junk
reachable A B
quit
""")
assert result.returncode == 0 and result.stdout.splitlines()[1:] == [
    "A-C-B-D-E-F cost 13", "ok", "ok", "A-C-E-F cost 13", "ok",
    "A-C-B-D-E-F cost 8", "invalid command or weight", "A-C-B-D-E-F cost 8",
    "ok", "ok", "unreachable", "unreachable", "unknown node Z", "unknown link",
    "invalid arguments", "invalid arguments", "reachable"], result
print("CLI and configuration passed")
