import json
import os
import pathlib
import subprocess
import sys
import tempfile

scripts = pathlib.Path(sys.argv[1])
with tempfile.TemporaryDirectory(prefix='joker scripts ') as folder:
    root = pathlib.Path(folder)
    solver = root / 'fake solver.py'
    record = root / 'arguments.jsonl'
    solver.write_text('''#!/usr/bin/env python3
import json,os,pathlib,sys
a=sys.argv[1:]
with open(os.environ['ARGUMENT_RECORD'],'a') as f:f.write(json.dumps(a)+'\\n')
if a[0]=='info': print('joker_hands 7106606 table_bytes 6140107584 actions 105 private_deck 54 boards_natural_only 1')
elif a[0]=='benchmark':print('{"benchmark":"fixture-only"}')
elif a[0]=='train-new':pathlib.Path(a[2]).write_text('script fixture, not a strategy')
elif a[0]=='train':print('fixture resumed')
elif a[0] in ('response','response-top4'):pathlib.Path(a[a.index('--csv')+1]).write_text('fixture CSV\\n');print('gain 0 SE 0')
elif a[0]=='help':print('export-top4 response-top4')
elif a[0]=='export-top4':pathlib.Path(a[2]).mkdir();(pathlib.Path(a[2])/'strategy.bin').write_text('fixture only')
else:raise SystemExit(1)
''')
    solver.chmod(0o755)
    env = {**os.environ, 'SOLVER': str(solver), 'ARGUMENT_RECORD': str(record),
           'THREADS': '2', 'THREAD_COUNTS': '1 2', 'BENCH_SAMPLES': '20',
           'MEMORY_MIB': '8192', 'CHECKPOINT_EVERY': '10', 'PROGRESS_EVERY': '3',
           'TRAIN_SECONDS': '14', 'RESPONSE_HANDS': '500',
           'SELECTION_DEALS': '1000', 'HOLDOUT_DEALS': '2000'}
    def run(script, *args, ok=True):
        result = subprocess.run(['bash', str(scripts / script), *map(str,args)],
                                env=env, capture_output=True, text=True, timeout=30)
        assert (result.returncode == 0) == ok, (script,result.stdout,result.stderr)
    checkpoint = root / 'run folder' / 'joker.twres'
    run('train.sh', 'new', checkpoint, '100')
    calls = [json.loads(line) for line in record.read_text().splitlines()]
    train = calls[-1]
    assert train[:3] == ['train-new','100',str(checkpoint)]
    assert '--rows' not in train and '--first-id' not in train
    for flag, value in [('--threads','2'),('--checkpoint-every','10'),('--progress-every','3'),('--seconds','14')]:
        assert train[train.index(flag)+1] == value
    before = checkpoint.read_bytes()
    run('train.sh', 'new', checkpoint, '100', ok=False)
    assert checkpoint.read_bytes() == before
    run('train.sh', 'resume', root/'missing.twres', '100', ok=False)
    run('train.sh', 'resume', checkpoint, '200')
    calls = [json.loads(line) for line in record.read_text().splitlines()]
    assert calls[-1][:3] == ['train','200',str(checkpoint)]
    run('benchmark.sh', root/'benchmark folder')
    assert (root/'benchmark folder'/'threads-1.json').exists()
    assert (root/'benchmark folder'/'threads-2.json').exists()
    run('evaluate.sh', checkpoint, root/'evaluation folder', '456')
    assert (root/'evaluation folder'/'response.csv').exists()
    calls = [json.loads(line) for line in record.read_text().splitlines()]
    assert calls[-1][:5] == ['response',str(checkpoint),'500','1000','2000']
    assert calls[-1][calls[-1].index('--eval-seed')+1] == '456'
    run('evaluate.sh', checkpoint, root/'evaluation folder', '456', ok=False)
    # Exercise the build/export wrapper with fake tools; real compilation and binary
    # export are independently checked by the top-four C++/CLI integration tests.
    build = root / 'export build'
    build.mkdir()
    (build / 'cfr_taiwanese_joker').symlink_to(solver)
    fakebin = root / 'fake bin'
    fakebin.mkdir()
    cmake = fakebin / 'cmake'
    cmake.write_text('#!/usr/bin/env bash\nexit 0\n')
    cmake.chmod(0o755)
    env['PATH'] = str(fakebin) + os.pathsep + env['PATH']
    env['BUILD_DIR'] = str(build)
    export = root / 'export folder'
    run('export-evaluate.sh', checkpoint, export)
    assert checkpoint.read_bytes() == before
    assert (export / 'response-456.csv').exists() and (export / 'response-123.csv').exists()
    calls = [json.loads(line) for line in record.read_text().splitlines()]
    assert calls[-3][:3] == ['export-top4',str(checkpoint),str(export)]
    for call, seed in zip(calls[-2:], ['456','123']):
        assert call[:5] == ['response-top4',str(export/'strategy.bin'),'500','1000','2000']
        assert call[call.index('--eval-seed')+1] == seed
    run('export-evaluate.sh', checkpoint, export, ok=False)
print('Cluster script paths, full-model flags, resume guards and small-report evaluation checks passed.')
