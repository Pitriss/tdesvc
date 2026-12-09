import os
import pathlib
import shutil
import signal
import subprocess as sp
import sys
import tempfile
import time

DAEMON, CLI = map(os.path.abspath, sys.argv[1:3])

def wait_for(fn, timeout=9):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        value = fn()
        if value:
            return value
        time.sleep(0.06)
    raise AssertionError('timeout waiting for condition')

def gone(pid):
    try:
        os.kill(pid, 0)
        return False
    except ProcessLookupError:
        return True

with tempfile.TemporaryDirectory(prefix='tds-') as tmp:
    root = pathlib.Path(tmp)
    mock_bin = root/'bin'
    mock_bin.mkdir()
    mock_args = root/'tray-args.json'
    mock_helper = mock_bin/'ksystraycmd'
    mock_helper.write_text('''#!/usr/bin/python3\nimport json, os, sys\nargs=sys.argv[1:]\nwith open(os.environ["TDESVC_MOCK_TRAY_ARGS"], "w") as f: json.dump(args, f)\ni=0\nwhile i < len(args):\n    if args[i] in ("--hidden", "--ownicon", "--ontop"): i += 1\n    elif args[i] in ("--window", "--icon"): i += 2\n    else: break\nif i >= len(args): sys.exit(2)\nos.execvp(args[i], args[i:])\n''')
    mock_helper.chmod(0o755)
    e = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp+'/cfg', XDG_STATE_HOME=tmp+'/state', XDG_RUNTIME_DIR=tmp+'/run', TDESVC_TEST_ENV='inherited sentinel', TDESVC_MOCK_TRAY_ARGS=str(mock_args))
    e['PATH'] = str(mock_bin) + ':' + e.get('PATH', '')
    for key in ('DISPLAY', 'SESSION_MANAGER'):
        e.pop(key, None)
    (root/'run').mkdir(mode=0o700)
    cfg = root/'cfg/tde-services/services'
    # new works on a completely fresh config tree, without a daemon.
    def create(*args, environ=e):
        return sp.run([CLI, 'new', *args], env=environ, capture_output=True,
                      text=True, timeout=5)
    generated = cfg/'skeleton.service'
    result = create('skeleton')
    assert result.returncode == 0, result.stderr
    assert result.stdout == str(generated)+'\n'
    original = generated.read_bytes()
    assert generated.stat().st_mode & 0o777 == 0o600
    assert b'Name=skeleton\n' in original
    assert b'ExecStart=/bin/true\n' in original
    assert b'Autostart=false\n' in original and b'Restart=no\n' in original
    assert not (root/'state').exists()
    assert not (root/'run/tde-services').exists()
    for args in [(), ('two', 'names'), ('../outside',), ('bad/name',),
                 ('.hidden',), ('a'*81,), ('skeleton',)]:
        result = create(*args)
        assert result.returncode != 0, args
    assert generated.read_bytes() == original
    # An existing symlink must not be followed or replaced.
    link = cfg/'symlink.service'
    link.symlink_to(generated)
    assert create('symlink').returncode != 0 and link.is_symlink()
    assert generated.read_bytes() == original
    link.unlink()
    # Concurrent requests for the same name must have exactly one winner.
    contenders = [sp.Popen([CLI, 'new', 'race'], env=e, stdout=sp.PIPE,
                            stderr=sp.PIPE) for _ in range(8)]
    for proc in contenders:
        proc.communicate(timeout=5)
    assert sum(proc.returncode == 0 for proc in contenders) == 1
    assert not list(cfg.glob('.new-*'))
    assert (cfg/'race.service').is_file()
    # The default config location is independent of XDG_CONFIG_HOME.
    fallback = dict(e, HOME=str(root/'fallback'))
    fallback.pop('XDG_CONFIG_HOME')
    (root/'fallback').mkdir()
    assert create('default-path', environ=fallback).returncode == 0
    assert (root/'fallback/.config/tde-services/services/default-path.service').is_file()
    def spec(name, body, session='false', logging=''):
        (cfg/(name+'.service')).write_text('[Service]\n'+body+'\n[Session]\nAutostart='+session+'\n'+logging)
    spec('probe', "ExecStart=/bin/sh -c 'printf \"%s|%s|%s\\n\" \"$TDESVC_TEST_ENV\" \"$CUSTOM\" \"$PWD\"; exec sleep 600'\nEnvironment=CUSTOM=service local\nWorkingDirectory=%h\nRestart=always\nStopTimeout=1", 'true')
    spec('crash', 'ExecStart=/bin/false\nRestart=on-failure\nRestartDelay=1\nRestartLimit=2\nRestartInterval=60')
    spec('rotate', "ExecStart=/usr/bin/python3 -c 'print(\"A\"*7500)'", logging='[Logging]\nMaxSize=1K\nKeepFiles=2\n')
    childfile = root/'child.pid'
    script = root/'child.py'
    script.write_text('import os, signal, time, pathlib\nchild=os.fork()\nif child==0:\n signal.signal(signal.SIGTERM,signal.SIG_IGN)\n pathlib.Path('+repr(str(childfile))+').write_text(str(os.getpid()))\n while True: time.sleep(1)\nwhile True: time.sleep(1)\n')
    spec('group', 'ExecStart=/usr/bin/python3 '+str(script)+'\nStopTimeout=1')
    spec('invalid-exec', 'ExecStart=/no/such/executable')
    tray_icon = str(root/'custom tray icon.png')
    spec('tray-proxy', 'Type=desktop\nExecStart=/bin/sleep 600\n[Tray]\nMode=proxy\nIcon='+tray_icon+'\nWindowMatch=^Proxy App$\nStartHidden=true\nOnTop=true')
    spec('oneshot', 'ExecStart=/bin/true')
    def call(*args, expected=0, environ=None):
        result=sp.run([CLI,*args],env=e if environ is None else environ,text=True,capture_output=True,timeout=8)
        assert (result.returncode==0)==(expected==0), (args,result.returncode,result.stdout,result.stderr)
        return result.stdout if expected==0 else result.stderr
    def status(s):
        return dict(x.split('=',1) for x in call('status',s).splitlines())
    def state(s, v):
        return wait_for(lambda: status(s)['state']==v)
    def start_daemon():
        global daemon
        daemon=sp.Popen([DAEMON,'--standalone'],env=e,stdout=sp.DEVNULL,stderr=log)
        def ready():
            assert daemon.poll() is None, (daemon.returncode, (root/'daemon.log').read_text())
            r=sp.run([CLI,'daemon-status'],env=e,capture_output=True,text=True,timeout=3)
            return r.returncode==0 and 'session=standalone' in r.stdout
        wait_for(ready)
    # Normal mode must never silently become a detached user daemon.
    no_session=sp.run([DAEMON],env=e,capture_output=True,text=True,timeout=5)
    assert no_session.returncode!=0 and 'SESSION_MANAGER' in no_session.stderr
    with (root/'daemon.log').open('w+') as log:
        daemon=None
        try:
            start_daemon()
            assert status('probe')['state']=='running'
            assert status('probe')['type']=='simple' and status('probe')['tray']=='none'
            assert status('skeleton')['state']=='stopped' and status('skeleton')['autostart']=='disabled'
            call('start','skeleton');state('skeleton','exited')
            call('new','while-running');call('status','while-running',expected=1)
            call('reload');assert status('while-running')['state']=='stopped'
            call('enable','while-running')
            assert (cfg.parent/'overrides/while-running').is_file()
            call('remove','while-running');call('status','while-running',expected=1)
            assert not (cfg/'while-running.service').exists()
            assert not (cfg.parent/'overrides/while-running').exists()
            assert not list(cfg.glob('.remove-*'))
            # Active services are not removed, and invalid names cannot escape the directory.
            probe_definition=(cfg/'probe.service').read_bytes()
            call('remove','probe',expected=1)
            assert (cfg/'probe.service').read_bytes()==probe_definition
            assert status('probe')['state']=='running'
            call('remove','../outside',expected=1)
            assert not list(cfg.glob('.remove-*'))
            # Unrelated malformed config must roll back a staged removal.
            (cfg/'broken.service').write_text('[Service]\nBogus=yes\n')
            call('remove','skeleton',expected=1)
            assert (cfg/'skeleton.service').read_bytes()==original
            (cfg/'broken.service').unlink()
            logs=root/'state/tde-services/standalone'
            wait_for(lambda: (logs/'probe.log').exists() and 'inherited sentinel|service local|'+tmp in (logs/'probe.log').read_text())
            duplicate=sp.run([DAEMON,'--standalone'],env=e,capture_output=True,text=True,timeout=4)
            assert duplicate.returncode and 'already running' in duplicate.stderr
            assert 'probe' in call('list')
            assert 'TDESVC_TEST_ENV=\'inherited sentinel\'' in call('environment')
            call('import-environment','TDESVC_TEST_ENV',environ=dict(e,TDESVC_TEST_ENV='updated sentinel'))
            old=int(status('probe')['pid']);call('restart','probe')
            wait_for(lambda: int(status('probe')['pid']) not in (0,old))
            wait_for(lambda: 'updated sentinel|service local|' in (logs/'probe.log').read_text())
            assert gone(old)
            call('stop','probe');state('probe','stopped');time.sleep(2.2);assert status('probe')['state']=='stopped'
            call('disable','probe');assert status('probe')['autostart']=='disabled'
            call('start','crash');state('crash','failed');assert 'rate limit' in status('crash')['last']
            assert (logs/'crash.log').read_text().count('started PID')==3
            call('start','rotate');state('rotate','exited');assert (logs/'rotate.log.2').is_file()
            assert len(list(logs.glob('rotate.log*')))==3
            assert all(p.stat().st_size<=1024 for p in logs.glob('rotate.log*'))
            call('start','invalid-exec');state('invalid-exec','failed');assert status('invalid-exec')['last']=='exit=127'
            call('start','tray-proxy');state('tray-proxy','running');wait_for(mock_args.exists)
            import json
            tray_argv=json.loads(mock_args.read_text())
            assert tray_argv == ['--hidden','--window','^Proxy App$','--icon',tray_icon,'--ownicon','--ontop','/bin/sleep','600'], tray_argv
            tray_status=status('tray-proxy')
            assert tray_status['type']=='desktop' and tray_status['tray']=='proxy'
            assert 'tray-proxy\trunning\tdisabled\t' in call('list')
            tray_pid=int(tray_status['pid']);call('stop','tray-proxy');state('tray-proxy','stopped');assert gone(tray_pid)
            call('start','oneshot');state('oneshot','exited')
            call('start','group');wait_for(childfile.exists);child=int(childfile.read_text());leader=int(status('group')['pid']);call('stop','group');state('group','stopped');assert gone(child) and gone(leader)
            assert 'sent SIGKILL' in call('logs','group')
            # Bad configuration must not replace the live configuration.
            (cfg/'broken.service').write_text('[Service]\nBogus=yes\n')
            call('reload',expected=1);assert 'probe' in call('list');(cfg/'broken.service').unlink()
            spec('new','ExecStart=/bin/sleep 600');call('reload');assert status('new')['state']=='stopped'
            call('start','new');wait_for(lambda: int(status('new')['pid'])>0);newpid=int(status('new')['pid'])
            (cfg/'new.service').unlink();call('reload',expected=1);assert status('new')['state']=='running'
            call('stop','new');state('new','stopped');call('reload');call('status','new',expected=1);assert gone(newpid)
            call('start','group');wait_for(lambda: childfile.exists() and childfile.read_text()!=str(child));child=int(childfile.read_text());leader=int(status('group')['pid'])
            call('shutdown');assert daemon.wait(timeout=10)==0;assert gone(child) and gone(leader)
            start_daemon();assert status('probe')['state']=='stopped' and status('probe')['autostart']=='disabled';call('enable','probe');assert status('probe')['state']=='stopped';call('shutdown');assert daemon.wait(timeout=8)==0
            start_daemon();assert status('probe')['state']=='running';pid=int(status('probe')['pid']);daemon.terminate();assert daemon.wait(timeout=8)==0;assert gone(pid)
            print('PASS: startup, environment, restart/stop, rate limit, rotation, process groups, tray proxy argv/icon, reload, overrides, shutdown, signals')
        finally:
            if daemon is not None and daemon.poll() is None:
                daemon.terminate()
                try: daemon.wait(timeout=35)
                except sp.TimeoutExpired: daemon.kill();daemon.wait()
