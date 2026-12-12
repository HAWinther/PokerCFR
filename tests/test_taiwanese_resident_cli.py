"""Exercise the public resident CLI with explicitly restricted, small fixtures."""
import csv
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

solver, fixture_runner = sys.argv[1:]
env = dict(os.environ, POKERCFR_KEEP_TEST_FIXTURES="1")
created = subprocess.run([fixture_runner], env=env, text=True, capture_output=True, check=True)
root = Path(next(line.split(" ", 1)[1] for line in created.stdout.splitlines()
                 if line.startswith("fixture_directory ")))
flags = ["--rows", "4096", "--first-id", "2000000", "--memory-mib", "64"]

def run(*args, code=0):
    result = subprocess.run([solver, *map(str, args), *flags], text=True,
                            capture_output=True, timeout=30)
    assert result.returncode == code, (args, result.stdout, result.stderr)
    return result.stdout

try:
    fresh=root / "fresh-cli.twres"
    output=run("train-new",100,fresh,"--parallel","--threads",4,"--seed",77)
    assert "no checkpoint file will be read" in output and "loaded_iterations 0" in output
    assert "iterations 100" in output
    run("train-new",1,fresh,code=1)
    run("verify",fresh)
    assert "iterations 110" in run("train",10,fresh,"--parallel","--threads",2)
    source, native = root / "cards.sqlite3", root / "cli.twres"
    before = hashlib.sha256(source.read_bytes()).hexdigest()
    imported=run("import", source, native)
    assert "sqlite_snapshot_pages" in imported and "sqlite_validate_rows" in imported
    streamed=root / "cli-stream.twres"
    streamed_log=run("import",source,streamed,"--sqlite-stream")
    assert "sqlite_snapshot_pages" not in streamed_log and "sqlite_integrity" in streamed_log
    run("import", source, native, code=1)
    serial = run("train", 200, native, "--checkpoint-every", 100)
    assert "iterations 452" in serial and "iterations_per_second" in serial
    run("train", 200, native, "--threads", 4, code=1)
    parallel = run("train", 200, native, "--parallel", "--threads", 4)
    assert "iterations 652" in parallel and "experimental-parallel" in parallel
    run("train", 1, native, code=1)  # Must not silently switch back to serial MT.
    run("train", 1, native, "--parallel", "--threads", 129, code=1)
    verify_log=run("verify",native,"--load-threads",4)
    assert "verification passed" in verify_log and "native_read_bytes" in verify_log and "native_verify_rows" in verify_log
    run("verify",native,"--load-threads",129,code=1)
    output = root / "observations.csv"
    run("response", native, 4, 3, 4, "--csv", output)
    with output.open() as stream:
        observations = list(csv.DictReader(stream))
    assert len(observations) == 4
    assert all(row["iterations"] == "652" and row["policy_view"] == "average"
               for row in observations)
    run("response", native, 4, 3, 4, "--csv", output, code=1)
    run("response", native, 4, 3, 4, "--policy", "updated-average", code=1)
    timed = run("train", 100000000, native, "--parallel", "--threads", 4,
                "--seconds", 1, "--checkpoint-every", 100000000)
    assert "additional_iterations_completed" in timed
    run("verify", native)
    assert hashlib.sha256(source.read_bytes()).hexdigest() == before
    print("Resident CLI import/train/response/CSV/timed-stop/guard checks passed.")
finally:
    shutil.rmtree(root)
