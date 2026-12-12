import csv
from pathlib import Path
import subprocess
import sys
import tempfile

solver = sys.argv[1]
with tempfile.TemporaryDirectory(prefix="native-cli-") as directory:
    checkpoint = Path(directory) / "native.twres"
    flags = ["--rows", "4096", "--memory-mib", "64"]
    def run(*args, code=0):
        result = subprocess.run([solver, *map(str, args), *flags], text=True,
                                capture_output=True, timeout=30)
        assert result.returncode == code, (args, result.stdout, result.stderr)
        return result.stdout
    output = run("train-new", 1000, checkpoint, "--parallel", "--threads", 4)
    assert "no checkpoint file will be read" in output and "iterations 1000" in output
    output = run("train", 20, checkpoint, "--parallel", "--threads", 4, "--load-threads", 4)
    assert "native_read_bytes" in output and "native_verify_rows" in output and "iterations 1020" in output
    run("verify", checkpoint)
    run("train-new", 1, checkpoint, code=1)
    output_csv = Path(directory) / "response.csv"
    run("response", checkpoint, 4, 3, 4, "--csv", output_csv)
    with output_csv.open() as stream:
        assert len(list(csv.DictReader(stream))) == 4
    print("Native CLI fresh/train/load/verify/response checks passed.")
