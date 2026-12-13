import json
import math
import pathlib
import subprocess
import sys
import tempfile

exe = sys.argv[1]

def run(*args, ok=True):
    result = subprocess.run([exe, *args], capture_output=True, text=True, timeout=30)
    assert (result.returncode == 0) == ok, (args, result.stdout, result.stderr)
    return result.stdout

assert 'private_deck 54 boards_natural_only 1' in run('info')
assert 'No command trains unless explicitly requested.' in run('help')
checksums = []
for threads in ('1', '2'):
    data = json.loads(run('benchmark', '--samples', '20', '--threads', threads))
    assert data['table_bytes'] == 2342600
    assert len(data['cases']) == 4
    for case in data['cases']:
        for key in ('parts_per_second', 'full_deals_per_second', 'full_slowdown_vs_native'):
            assert math.isfinite(case[key]) and case[key] > 0
    checksums.append(data['checksum'])
assert checksums[0] == checksums[1], 'Thread count changed evaluation checksum'
run('benchmark', '--samples', '0', ok=False)
run('benchmark', '--threads', '129', ok=False)
run('benchmark', '--unknown', '1', ok=False)
with tempfile.TemporaryDirectory(prefix='joker-cli-') as folder:
    checkpoint = pathlib.Path(folder) / 'must-not-exist.twres'
    run('train-new', '0', str(checkpoint), ok=False)
    run('train-new', '1', str(checkpoint), '--threads', '2', ok=False)
    assert not checkpoint.exists()
    assert list(pathlib.Path(folder).iterdir()) == [], 'Invalid commands wrote files'
    text = run('train-new', '8', str(checkpoint), '--rows', '8', '--progress-every', '2', '--checkpoint-every', '3')
    assert 'additional_iterations_completed 8' in text
    assert text.count('Checkpoint saved;') == 3
    run('verify', str(checkpoint), '--rows', '8')
    text = run('train', '5', str(checkpoint), '--rows', '8', '--progress-every', '2')
    assert 'loaded_iterations 8' in text and 'iterations 13 ' in text
    run('train-new', '1', str(checkpoint), '--rows', '8', ok=False)
print('Joker CLI checks passed; tiny validation windows only.')
