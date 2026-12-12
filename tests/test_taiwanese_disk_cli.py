"""Full-model bounded-memory CLI, SQLite recovery and persistent-RNG checks."""
import csv
import math
import pathlib
import re
import subprocess
import sys
import tempfile
import sqlite3
import struct

exe=sys.argv[1]
def run(*args,fail=False):
    r=subprocess.run([exe,*map(str,args)],text=True,capture_output=True,timeout=90)
    assert (r.returncode!=0)==fail,(args,r.stdout,r.stderr)
    return r.stdout

def field(output,name):
    return int(re.findall(r'\b'+name+r' (\d+)',output)[-1])

with tempfile.TemporaryDirectory() as directory:
    root=pathlib.Path(directory)
    a,b=root/'a.sqlite3',root/'b.sqlite3'
    initial = run('train',100,a,'--memory-mib',8,'--checkpoint-every',37)
    assert field(initial,'table_digest') == 982903420032958631, 'Batch 1 changed the released sampler trajectory'
    assert field(initial,'sampled_deals') == 200
    run('train',31,a,'--memory-mib',16,'--resume')
    run('train',131,b,'--memory-mib',8,'--checkpoint-every',19)
    va,vb=run('verify',a,'--memory-mib',8),run('verify',b,'--memory-mib',8)
    assert field(va,'iterations')==131 and field(va,'eligible_hands')==6009159
    assert field(va,'table_digest')==field(vb,'table_digest')
    assert field(va,'hand_updates')==262
    original=a.read_bytes()
    run('train',1,a,fail=True)
    assert a.read_bytes()==original
    for flags in [('--memory-mib',7),('--memory-mib',1025),('--seed',0),('--checkpoint-every',0),('--checkpoint-every',10001),('--batch-size',0),('--batch-size',257),('--seconds',0),('--seconds',86401)]:
        denied=root/'denied.sqlite3'
        run('train',1,denied,*flags,fail=True)
        assert not denied.exists()
    run('train',1,a,'--resume','--seed',42,fail=True)
    missing=root/'missing.sqlite3'
    run('train',1,missing,'--resume',fail=True)
    assert not missing.exists()
    hand='As Ah 2s 2h 3s 3h Kd'
    export=root/'sets.csv'
    run('query',a,hand,4,'--memory-mib',8,'--csv',export)
    with export.open(newline='') as file:
        rows=list(csv.DictReader(file))
    assert len(rows)==105 and {int(r['action']) for r in rows}==set(range(105))
    assert abs(sum(float(r['probability']) for r in rows)-1)<1e-10
    assert all(math.isfinite(float(r['ev'])) and math.isfinite(float(r['standard_error'])) for r in rows)
    run('query',a,hand,2,'--csv',a,fail=True)
    run('response',a,2,2,2,'--memory-mib',8)
    batch_a,batch_b=root/'batch-a.sqlite3',root/'batch-b.sqlite3'
    run('train',50,batch_a,'--memory-mib',8,'--batch-size',8)
    run('train',25,batch_a,'--memory-mib',16,'--resume')
    run('train',75,batch_b,'--memory-mib',8,'--batch-size',8,'--checkpoint-every',13)
    x,y=run('verify',batch_a,'--memory-mib',8),run('verify',batch_b,'--memory-mib',8)
    assert field(x,'table_digest')==field(y,'table_digest') and field(x,'conditional_batch_size')==8
    assert field(x,'sampled_deals')==1200 and field(x,'hand_updates')==150
    run('train',1,batch_a,'--memory-mib',8,'--resume','--batch-size',1)
    assert field(run('verify',batch_a,'--memory-mib',8),'sampled_deals')==1202
    observations=root/'response.csv'
    run('response',a,4,2,2,'--memory-mib',8,'--csv',observations)
    with observations.open(newline='') as file:
        obs=list(csv.DictReader(file))
    assert len(obs)==4 and all(math.isfinite(float(r['gain'])) for r in obs)
    variance=run('variance',a,hand,20,'--batch-size',4,'--memory-mib',8)
    assert field(variance,'samples')==80
    # Build an actual v1 metadata fixture: new readers must retain the old RNG and row state.
    connection=sqlite3.connect(a)
    blob=connection.execute('SELECT data FROM solver_state WHERE id=1').fetchone()[0]
    assert blob[:7]==b'TWSQL2\n'
    legacy=b'TWSQL1\n'+blob[7:79]+blob[91:-8]
    checksum=14695981039346656037
    for byte in legacy:checksum=((checksum ^ byte)*1099511628211)&((1<<64)-1)
    legacy+=struct.pack('=Q',checksum)
    connection.execute('UPDATE solver_state SET data=? WHERE id=1',(legacy,));connection.commit();connection.close()
    assert field(run('verify',a,'--memory-mib',8),'sampled_deals')==262
    run('train',1,a,'--memory-mib',8,'--resume')
    legacy_control=root/'legacy-control.sqlite3';run('train',132,legacy_control,'--memory-mib',8)
    assert field(run('verify',a,'--memory-mib',8),'table_digest')==field(run('verify',legacy_control,'--memory-mib',8),'table_digest')
    timed=root/'timed.sqlite3'
    run('train',1000000,timed,'--memory-mib',8,'--seconds',1)
    timed_report=run('verify',timed,'--memory-mib',8)
    assert field(timed_report,'iterations')<1000000
    assert field(timed_report,'hand_updates')==2*field(timed_report,'iterations')
    for policy in ['current','updated-average']:
        report=run('response',a,2,2,2,'--memory-mib',8,'--policy',policy,'--eval-seed',456)
        assert 'policy_view '+policy in report and field(report,'evaluation_seed')==456
        run('query',a,hand,2,'--memory-mib',8,'--policy',policy)
    run('query',a,hand,2,'--policy','unknown',fail=True)
    # Kill a real writer while its next transaction may have dirty/spilled pages. Only complete
    # checkpoints may survive; then resuming must reproduce an uninterrupted reference run.
    crashed=root/'crashed.sqlite3'
    child=subprocess.Popen([exe,'train','1000000',str(crashed),'--memory-mib','8','--checkpoint-every','200'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,bufsize=1)
    try:
        for line in child.stdout:
            if line.startswith('iterations 200 '):
                child.kill()
                break
        child.communicate(timeout=15)
    finally:
        if child.poll() is None:
            child.kill();child.wait()
    recovered=run('verify',crashed,'--memory-mib',8)
    committed=field(recovered,'iterations')
    assert committed>=200 and committed%200==0
    assert field(recovered,'hand_updates')==2*committed
    run('train',17,crashed,'--resume','--memory-mib',8)
    reference=root/'reference.sqlite3'
    run('train',committed+17,reference,'--memory-mib',8)
    x,y=run('verify',crashed,'--memory-mib',8),run('verify',reference,'--memory-mib',8)
    assert field(x,'table_digest')==field(y,'table_digest'),'Crash/resume changed the learning trajectory'
print('Disk CLI tests passed: full-hand model, RNG resume, exports, budget guards and killed-writer recovery.')
