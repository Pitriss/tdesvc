"""Exercise the installed-style session helper with real IPC and daemon locks.
Use standalone mode only for the test daemon, so Xvfb is not required.
XSMP integration is covered separately by session.py.
"""
import fcntl
import os
import pathlib
import shlex
import shutil
import subprocess as sp
import sys
import tempfile
import time

DAEMON, CLI, HELPER = map(os.path.abspath, sys.argv[1:4])
if os.getuid() == 0:
    print('SKIP: session helper deliberately refuses root; run as an unprivileged user')
    sys.exit(77)


def wait_for(fn, timeout=8):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        value = fn()
        if value:
            return value
        time.sleep(0.05)
    raise AssertionError('condition timed out')


def fields(output):
    return dict(line.split('=', 1) for line in output.splitlines() if '=' in line)


with tempfile.TemporaryDirectory(prefix='tds-helper-') as tmp:
    root = pathlib.Path(tmp)
    bindir = root / 'bin'
    bindir.mkdir()
    helper = bindir / 'tde-services-session'
    shutil.copy2(HELPER, helper)
    (bindir / 'tdesvc').symlink_to(CLI)
    wrapper = bindir / 'tde-servicesd'
    wrapper.write_text('#!/bin/sh\nexec ' + shlex.quote(DAEMON) + ' --standalone\n')
    wrapper.chmod(0o755)
    runtime = root / 'run'
    runtime.mkdir(mode=0o700)
    env = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp + '/cfg',
               XDG_STATE_HOME=tmp + '/state', XDG_RUNTIME_DIR=str(runtime),
               DISPLAY=':778', SESSION_MANAGER='test-only')

    def run(program, *args, check=True, timeout=50):
        result = sp.run([str(program), *args], env=env, text=True,
                        capture_output=True, timeout=timeout)
        if check:
            assert result.returncode == 0, (args, result.stdout, result.stderr)
        return result

    def cli(*args, check=True):
        return run(CLI, *args, check=check, timeout=8)

    def current():
        r = cli('daemon-status', check=False)
        return fields(r.stdout) if r.returncode == 0 else {}

    def service():
        r = cli('status', 'worker', check=False)
        return fields(r.stdout) if r.returncode == 0 else {}

    def no_lock():
        if not lock.exists():
            return True
        with lock.open('rb') as fd:
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                return True
            except BlockingIOError:
                return False

    paths = fields(cli('paths').stdout)
    lock = pathlib.Path(paths['socket']).parent / 'daemon.lock'
    cfg = pathlib.Path(paths['config']) / 'services'
    cfg.mkdir(parents=True, mode=0o700)
    cfg.parent.chmod(0o700)
    started = root / 'worker.pid'
    worker = root / 'worker.py'
    worker.write_text('import os, signal, time, pathlib\n'
                      'signal.signal(signal.SIGTERM, signal.SIG_IGN)\n'
                      'pathlib.Path(' + repr(str(started)) + ').write_text(str(os.getpid()))\n'
                      'while True: time.sleep(1)\n')
    (cfg / 'worker.service').write_text('[Service]\nExecStart=' + sys.executable + ' ' + str(worker) +
                                        '\nStopTimeout=2\n[Session]\nAutostart=true\n')
    (cfg / 'manual.service').write_text('[Service]\nExecStart=/bin/sleep 600\n')

    def worker_ready():
        info = service()
        if info.get('state') != 'running' or not started.exists():
            return False
        pid = started.read_text()
        return int(pid) if pid and info.get('pid') == pid else False

    def helper_ready(action):
        result = run(helper, action)
        info = fields(result.stdout)
        assert info.get('state') == 'ready', result.stdout
        assert current().get('pid') == info.get('pid'), (info, current())
        return int(info['pid'])

    def gone(pid):
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return True
        return False

    try:
        # Cold start and idempotent start must not replace the daemon.
        first = helper_ready('start')
        first_worker = wait_for(worker_ready)
        assert helper_ready('start') == first
        assert wait_for(worker_ready) == first_worker
        cli('start', 'manual')
        manual_pid = int(fields(cli('status', 'manual').stdout)['pid'])

        # Reproduce the reported race: shutdown responds before a worker
        # which ignores SIGTERM is killed and before the lock is released.
        cli('shutdown')
        assert current().get('state') == 'stopping'
        second = helper_ready('start')
        assert second != first and gone(first_worker) and gone(manual_pid)
        second_worker = wait_for(worker_ready)
        assert second_worker != first_worker
        assert fields(cli('status', 'manual').stdout)['state'] == 'stopped'

        # Explicit restart does the same coordination on its own.
        third = helper_ready('restart')
        assert third != second and gone(second_worker)
        third_worker = wait_for(worker_ready)
        assert third_worker != second_worker

        # Restart during a shutdown already in progress must also wait.
        cli('shutdown')
        assert current().get('state') == 'stopping'
        fourth = helper_ready('restart')
        assert fourth != third and gone(third_worker)
        fourth_worker = wait_for(worker_ready)

        # A stopped supervisor leaves an unlocked lock file. Restart starts it.
        cli('shutdown')
        wait_for(no_lock)
        assert gone(fourth_worker) and not current()
        fifth = helper_ready('restart')
        assert fifth != fourth
        wait_for(worker_ready)
        cli('shutdown')
        wait_for(no_lock)

        # Invalid config must not be reported as a successful start.
        (cfg / 'invalid.service').write_text('[Service]\nUnknownKey=yes\n')
        failure = run(helper, 'start', check=False)
        assert failure.returncode != 0 and 'state=ready' not in failure.stdout
        assert not current() and no_lock()
        print('PASS: start, idempotency, shutdown/start race, restart, autostart, startup failure')
    finally:
        if current():
            cli('shutdown', check=False)
        wait_for(no_lock, timeout=40)
