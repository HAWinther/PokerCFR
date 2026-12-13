import pathlib
import subprocess
import sys
import tempfile
fixture_runner, node, core, browser_test, worker = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="taiwanese-browser-") as directory:
    fixture = pathlib.Path(directory) / "fixtures.json"
    subprocess.run([fixture_runner, str(fixture)], check=True)
    subprocess.run([node, browser_test, core, str(fixture), worker], check=True)
