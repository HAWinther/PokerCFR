"""End-to-end checkpoint/export/argument checks; standard library only."""
import csv
import math
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

exe = sys.argv[1]
def run(*args, fail=False):
    result = subprocess.run([exe, *map(str, args)], capture_output=True, text=True, timeout=60)
    assert (result.returncode != 0) == fail, (args, result.stdout, result.stderr)
    return result.stdout

with tempfile.TemporaryDirectory() as directory:
    root = pathlib.Path(directory)
    sampled, dense = root/'sampled.mccfr', root/'dense.mccfr'
    run('train', 100, sampled, 8)
    run('train', 100, dense, 8, '--dense')
    assert sampled.read_bytes() == dense.read_bytes(), 'Scoring mode changed training trajectory'
    mixture, mixture_dense = root/'mixture.mccfr', root/'mixture-dense.mccfr'
    assert 'update full-mixture ' in run('train', 100, mixture, 8, '--full-mixture')
    run('train', 100, mixture_dense, 8, '--dense', '--full-mixture')
    assert mixture.read_bytes() == mixture_dense.read_bytes(), 'Scoring changed full-mixture updates'
    assert 'iterations 105 ' in run('train', 5, mixture, 8, '--full-mixture', '--resume')
    run('query', mixture, 'As Ah 2s 2h 3s 3h Kd', 2, 8)
    run('response', mixture, 2, 2, 2, 8)
    # Both update estimators use the same game identity, regrets and averaging weights.
    assert 'iterations 106 ' in run('train', 1, mixture, 8, '--resume')
    seeded = root/'seeded.mccfr'
    run('train', 100, seeded, 8, '--full-mixture', '--seed', 43)
    assert seeded.read_bytes() != mixture_dense.read_bytes(), 'Seed did not change training'
    run('train', 1, root/'bad-seed.mccfr', 8, '--seed', fail=True)
    run('train', 1, root/'zero-seed.mccfr', 8, '--seed', 0, fail=True)
    original = sampled.read_bytes()
    run('train', 1, sampled, 8, fail=True)
    assert sampled.read_bytes() == original, 'Refused overwrite changed the checkpoint'
    assert 'iterations 105 ' in run('train', 5, sampled, 8, '--resume')
    assert not list(root.glob('*.tmp.*')), 'Temporary checkpoint left behind'
    hand = 'As Ah 2s 2h 3s 3h Kd'
    export = root/'sets.csv'
    run('query', sampled, hand, 20, 8, export)
    with export.open(newline='') as file:
        rows = list(csv.DictReader(file))
    assert len(rows) == 105 and {int(r['action']) for r in rows} == set(range(105))
    assert abs(sum(float(r['probability']) for r in rows)-1) < 1e-10
    for row in rows:
        assert abs(float(row['ev'])) <= 20 and math.isfinite(float(row['ev']))
        assert math.isfinite(float(row['standard_error'])) and float(row['standard_error']) >= 0
        assert int(row['iterations']) == 105 and int(row['buckets']) == 8 and int(row['samples']) == 20
    run('query', sampled, hand, 20, 16, fail=True)
    run('response', sampled, -1, 20, 20, 8, fail=True)
    run('baseline', hand, -1, fail=True)
    run('stress', 1, '--threads', 0, fail=True)
    run('check', '1junk', fail=True)
    run('train', 1, root/'too-big.mccfr', 65537, fail=True)
    assert 'chosen_pair_oracle 1000 ' in run('stress', 1000, '--threads', 2)
with tempfile.TemporaryDirectory() as directory:
    root = pathlib.Path(directory)
    shared = root/'shared.mccfr'
    output = run('train-shared', 100, shared, '--rows', 512, '--threads', 2)
    assert 'strategy_table_bytes 430080 ' in output and 'iterations 100 ' in output
    original = shared.read_bytes()
    hsize, = struct.unpack_from('=Q', original)
    assert original[8:8+hsize].startswith(b'PokerLibrary MCCFR v2\nTaiwanese shared-exact ')
    # Independent checksum implementation over the native binary envelope.
    checksum = 14695981039346656037
    for byte in original[:-8]:
        checksum = ((checksum ^ byte)*1099511628211) & ((1 << 64)-1)
    assert checksum == struct.unpack_from('=Q', original, len(original)-8)[0]
    run('train-shared', 1, shared, '--rows', 512, fail=True)
    assert shared.read_bytes() == original
    assert 'iterations 105 ' in run('train-shared', 5, shared, '--rows', 512, '--resume')
    export = root/'shared.csv'
    hand = 'As Ah 2s 2h 3s 3h Kd'
    report = run('query-shared', shared, hand, 4, '--rows', 512, '--csv', export)
    canonical_id = int(re.search(r'canonical_id (\d+)', report)[1])
    with export.open(newline='') as file:
        rows = list(csv.DictReader(file))
    assert len(rows) == 105 and abs(sum(float(row['probability']) for row in rows)-1) < 1e-10
    for row in rows:
        assert math.isfinite(float(row['ev'])) and math.isfinite(float(row['standard_error']))
        assert int(row['iterations']) == 105 and int(row['rows']) == 512
        assert float(row['averaging_hand_updates']) >= 0
        assert row['policy_source'] in {'uniform-outside-window', 'uniform-unvisited', 'learned-average'}
    window = root/'one-hand.mccfr'
    run('train-shared', 10, window, '--rows', 1, '--first-id', canonical_id)
    assert 'tracked 1' in run('query-shared', window, hand, 2, '--rows', 1, '--first-id', canonical_id)
    run('query-shared', window, hand, 2, '--rows', 1, '--first-id', canonical_id+1, fail=True)
    run('response-shared', shared, 2, 2, 2, '--rows', 512)
    run('query', shared, hand, 2, 256, fail=True)
    run('query-shared', shared, hand, 2, '--rows', 256, fail=True)
    for flags in [('--rows', 6009159), ('--rows', 2, '--first-id', 6009158),
                  ('--rows', 65536, '--memory-mib', 1), ('--memory-mib', 0),
                  ('--threads', 0), ('--rows', 6009160), ('--seed', 0), ('--first-id', -1)]:
        denied = root/'denied.mccfr'
        run('train-shared', 1, denied, *flags, fail=True)
        assert not denied.exists(), 'Refused work created a checkpoint'
    broken = root/'broken.mccfr'
    corrupt = bytearray(shared.read_bytes());corrupt[-9] ^= 1;broken.write_bytes(corrupt)
    run('query-shared', broken, hand, 2, '--rows', 512, fail=True)
    assert not list(root.glob('*.tmp.*')), 'Temporary checkpoint left behind'
print('Taiwanese CLI checks passed: legacy and shared training, checked streaming checkpoints, exact windows, memory guards and exports.')
