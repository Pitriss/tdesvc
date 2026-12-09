import os, pathlib, select, subprocess as sp, sys, tempfile, time
DAEMON, CLI, MOCK, XVFB = sys.argv[1:5]

def wait_for(fn, timeout=8):
    until=time.monotonic()+timeout
    while time.monotonic()<until:
        v=fn()
        if v: return v
        time.sleep(.05)
    raise AssertionError('condition timed out')

def gone(pid):
    try: os.kill(pid,0);return False
    except ProcessLookupError:return True

with tempfile.TemporaryDirectory(prefix='tds-xsmp-') as tmp:
    r=pathlib.Path(tmp)
    e=dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp+'/cfg', XDG_STATE_HOME=tmp+'/state', XDG_RUNTIME_DIR=tmp+'/run')
    for key in ('ICEAUTHORITY','XAUTHORITY','DISPLAY','SESSION_MANAGER'):
        e.pop(key,None)
    (r/'run').mkdir(mode=0o700)
    cfg=r/'cfg/tde-services/services';cfg.mkdir(parents=True,mode=0o700);cfg.parent.chmod(0o700)
    (cfg/'worker.service').write_text('[Service]\nExecStart=/bin/sleep 600\nRestart=always\nStopTimeout=1\n[Session]\nAutostart=true\n')
    (cfg/'extra.service').write_text('[Service]\nExecStart=/bin/sleep 600\n')
    def run(*a, fail=False):
        x=sp.run([CLI,*a],env=e,capture_output=True,text=True,timeout=5)
        assert (x.returncode!=0)==fail,(a,x.stdout,x.stderr)
        return x.stdout if not fail else x.stderr
    def status(name):return dict(x.split('=',1) for x in run('status',name).splitlines())
    def ready(daemon):
        assert daemon.poll() is None, (daemon.returncode,(r/'daemon.log').read_text())
        x=sp.run([CLI,'daemon-status'],env=e,capture_output=True,text=True,timeout=5)
        return x.returncode==0 and 'session=xsmp' in x.stdout
    def readline(proc,expected=None):
        until=time.monotonic()+8
        while time.monotonic()<until:
            if select.select([proc.stdout],[],[],.2)[0]:
                b=proc.stdout.readline().decode().strip()
                if expected is None or b==expected:return b
        raise AssertionError('no mock response '+str(expected))
    readfd,writefd=os.pipe()
    x=sp.Popen([XVFB,'-displayfd',str(writefd),'-screen','0','640x480x24','-nolisten','tcp'],pass_fds=(writefd,),stdout=sp.DEVNULL,stderr=sp.DEVNULL)
    os.close(writefd)
    sm=None;d=None
    try:
        assert select.select([readfd],[],[],5)[0]
        e['DISPLAY']=':'+os.read(readfd,32).decode().strip();os.close(readfd)
        with (r/'daemon.log').open('w+') as log:
            for mode in ('die','ice-loss','x-loss'):
                sm=sp.Popen([MOCK],env=e,stdin=sp.PIPE,stdout=sp.PIPE,stderr=log,bufsize=0)
                e['SESSION_MANAGER']=readline(sm)
                assert e['SESSION_MANAGER'].startswith(('local/','unix/'))
                d=sp.Popen([DAEMON],env=e,stdout=sp.DEVNULL,stderr=log)
                wait_for(lambda:ready(d));readline(sm,'RESTART_NEVER')
                pid=int(status('worker')['pid']);assert pid>0
                def send(s):sm.stdin.write((s+'\n').encode());sm.stdin.flush()
                if mode=='die':
                    send('save');readline(sm,'SAVED');assert 'saving' in run('daemon-status');assert int(status('worker')['pid'])==pid
                    assert 'saving' in run('start','extra',fail=True)
                    send('cancel');readline(sm,'CANCELLED');wait_for(lambda:'state=ready' in run('daemon-status'));assert int(status('worker')['pid'])==pid
                    run('start','extra');extra=int(status('extra')['pid']);assert extra>0
                    send('save');readline(sm,'SAVED');send('die');readline(sm,'DIE')
                    assert d.wait(timeout=8)==0;assert gone(pid) and gone(extra)
                elif mode=='ice-loss':
                    # Leave X running; only the session manager connection is lost.
                    sm.terminate();sm.wait(timeout=5)
                    assert d.wait(timeout=8)==0;assert gone(pid)
                else:
                    x.terminate();x.wait(timeout=5)
                    assert d.wait(timeout=8)==0;assert gone(pid)
                if sm.poll() is None:
                    sm.terminate();sm.wait(timeout=5)
                sm=None;d=None
            print('PASS: XSMP registration, RestartNever, logout save/cancel, confirmed Die, ICE loss and X11 loss')
    finally:
        for p in (d,sm,x):
            if p is not None and p.poll() is None:
                p.terminate()
                try:p.wait(timeout=35)
                except sp.TimeoutExpired:p.kill();p.wait()
