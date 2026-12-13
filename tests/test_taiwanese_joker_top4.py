#!/usr/bin/env python3
"""Full synthetic compact export, response CLI, and corruption rejection (no training)."""
import json
import pathlib
import subprocess
import sys
import tempfile
import zlib

solver, fixture = map(pathlib.Path, sys.argv[1:])
def run(*args, ok=True):
    p = subprocess.run([str(a) for a in args], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if (p.returncode == 0) != ok:
        raise AssertionError(p.stdout)
    return p.stdout

with tempfile.TemporaryDirectory(prefix="joker-top4-") as tmp:
    root = pathlib.Path(tmp)
    folder = root / "export"
    run(fixture, "--export-fixture", folder)
    m = json.loads((folder / "manifest.json").read_text())
    path = folder / "strategy.bin"
    data = path.read_bytes()
    assert len(data) == 56852912 == m["payload"]["bytes"]
    assert f"{zlib.crc32(data[64:]):08x}" == m["payload"]["crc32"]
    assert m["format"] == "taiwanese-joker-top4-v1"
    assert m["rules"]["jokers"] and m["rules"]["boardsNaturalOnly"]
    assert m["diagnostics"]["unvisitedRows"] == 0
    csv = root / "response.csv"
    first = run(solver, "response-top4", path, 4, 8, 16, "--eval-seed", 456, "--csv", csv)
    second = run(solver, "response-top4", path, 4, 8, 16, "--eval-seed", 456)
    assert next(x for x in first.splitlines() if x.startswith("gain ")) == next(x for x in second.splitlines() if x.startswith("gain "))
    assert len(csv.read_text().splitlines()) == 5
    assert "source_iterations 16000000000" in first
    run(solver, "response-top4", path, 4, 8, 16, "--csv", csv, ok=False)
    run(solver, "response-top4", path, 1, 8, 16, ok=False)
    # Both payload corruption and unsupported (even CRC-repaired) rules must fail.
    bad = root / "bad.bin"
    damaged = bytearray(data)
    damaged[64] ^= 1
    bad.write_bytes(damaged)
    run(solver, "response-top4", bad, 4, 8, 16, ok=False)
    damaged = bytearray(data)
    damaged[55] = 0
    damaged[60:64] = zlib.crc32(damaged[:60]).to_bytes(4, "little")
    bad.write_bytes(damaged)
    run(solver, "response-top4", bad, 4, 8, 16, ok=False)
print("Full joker compact export and response CLI checks passed; no training performed.")
