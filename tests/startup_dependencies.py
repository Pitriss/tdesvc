"""Exercise dependency scheduling, oneshot completion, delays and atomic reload."""
import os
import pathlib
import shlex
import subprocess as sp
import sys
import tempfile
import time

DAEMON, CLI = map(os.path.abspath, sys.argv[1:3])


def wait_for(fn, timeout=12):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        value = fn()
        if value:
            return value
        time.sleep(0.04)
    raise AssertionError('timeout waiting for condition')


with tempfile.TemporaryDirectory(prefix='tds-deps-') as tmp:
    root = pathlib.Path(tmp)
    env = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp+'/cfg',
               XDG_STATE_HOME=tmp+'/state', XDG_RUNTIME_DIR=tmp+'/run')
    for key in ('DISPLAY', 'SESSION_MANAGER'):
        env.pop(key, None)
    (root/'run').mkdir(mode=0o700)
    config = root/'cfg/tde-services/services'
    config.mkdir(parents=True, mode=0o700)
    config.parent.chmod(0o700)
    events = root/'events'

    def spec(name, command='/bin/true', *, kind='oneshot', required='', after='',
             enabled=False, delay=0, restart='no', extra=''):
        body = (f'[Service]\nType={kind}\nExecStart={command}\n'
                f'Requires={required}\nAfter={after}\nRestart={restart}\n'
                f'StopTimeout=1\n{extra}\n[Session]\n'
                f'Autostart={str(enabled).lower()}\nAutostartDelay={delay}\n')
        (config/(name+'.service')).write_text(body)

    def event(name, before=''):
        return '/bin/sh -c '+shlex.quote(before+f'printf "{name}\\n" >> "$HOME/events"')

    def recorded():
        return events.read_text().splitlines() if events.exists() else []

    def call(*args, ok=True):
        r = sp.run([CLI, *args], env=env, capture_output=True, text=True, timeout=8)
        assert (r.returncode == 0) == ok, (args, r.stdout, r.stderr)
        return r.stdout if ok else r.stderr

    def status(name):
        return dict(line.split('=', 1) for line in call('status', name).splitlines())

    def state(name, expected):
        return wait_for(lambda: status(name)['state'] == expected)

    # Reverse lexical order, shared disabled prerequisite, transitive requires,
    # and a pure After edge. The prerequisite is requested only once.
    spec('a-dependent', event('dependent'), required='m-middle z-base', enabled=True)
    spec('b-after', event('after'), after='a-dependent', enabled=True)
    spec('m-middle', event('middle'), required='z-base')
    spec('z-base', event('base', 'sleep 0.35; '))
    spec('delayed', event('delayed'), enabled=True, delay=2)
    spec('cancelled', event('cancelled'), enabled=True, delay=3600)
    spec('manual-delay', event('manual-delay'), enabled=True, delay=3600)
    spec('ignored-after', event('ignored-after'), after='not-requested')
    spec('not-requested', event('not-requested'))
    spec('fail', '/bin/false')
    spec('blocked', event('blocked'), required='fail')
    spec('only-after-fail', event('after-fail'), after='fail', required='slow')
    spec('slow', event('slow', 'sleep 0.3; '))
    spec('exec-fail', '/not/a/real/program', kind='simple')
    spec('exec-blocked', event('exec-blocked'), required='exec-fail')
    spec('foreground', '/bin/sleep 600', kind='simple')
    spec('foreground-dependent', event('foreground-dependent'), required='foreground')
    spec('retry', '/bin/sh -c '+shlex.quote('if [ ! -e "$HOME/retried" ]; then touch "$HOME/retried"; exit 1; fi; printf "retry\\n" >> "$HOME/events"'),
         restart='on-failure', extra='RestartDelay=1\nRestartLimit=2')
    spec('retry-dependent', event('retry-dependent'), required='retry')
    spec('long-oneshot', '/bin/sleep 600')
    spec('cancel-dependent', event('cancel-dependent'), required='long-oneshot')
    spec('rate-limited', '/bin/false', restart='on-failure', extra='RestartDelay=1\nRestartLimit=1')
    spec('rate-blocked', event('rate-blocked'), required='rate-limited')

    # Cold-start invalid graphs are rejected before any autostart runs.
    spec('cycle-a', after='cycle-b')
    spec('cycle-b', required='cycle-a')
    bad = sp.run([DAEMON, '--standalone'], env=env, capture_output=True, text=True, timeout=5)
    assert bad.returncode != 0 and 'dependency cycle' in bad.stderr and not recorded(), bad.stderr
    (config/'cycle-a.service').unlink(); (config/'cycle-b.service').unlink()

    with (root/'daemon.log').open('w+') as log:
        started = time.monotonic()
        daemon = sp.Popen([DAEMON, '--standalone'], env=env, stdout=sp.DEVNULL, stderr=log)
        try:
            def ready():
                assert daemon.poll() is None, (root/'daemon.log').read_text()
                r = sp.run([CLI, 'daemon-status'], env=env, capture_output=True, text=True, timeout=3)
                return r.returncode == 0 and 'state=ready' in r.stdout
            wait_for(ready)
            assert status('cancelled')['state']=='waiting'
            assert status('cancelled')['wait_reason']=='autostart delay'
            assert 'stop service' in call('remove', 'cancelled', ok=False)
            assert (config/'cancelled.service').exists()
            call('stop', 'cancelled'); state('cancelled', 'stopped')
            call('start', 'manual-delay'); state('manual-delay', 'completed')
            state('b-after', 'completed')
            items = recorded()
            assert items.index('base') < items.index('middle') < items.index('dependent') < items.index('after'), items
            assert items.count('base') == 1 and status('z-base')['autostart']=='disabled'
            assert status('z-base')['state']=='completed' and status('z-base')['pid']=='0' and status('z-base')['last']=='exit=0'
            state('delayed', 'completed')
            assert time.monotonic()-started >= 1.9 and 'cancelled' not in recorded()
            # Completed prerequisite is reused on explicit dependent start.
            call('start', 'a-dependent'); state('a-dependent', 'completed')
            assert recorded().count('base')==1 and recorded().count('dependent')==2
            call('stop', 'z-base'); state('z-base','stopped')
            # Stop clears the marker, allowing a new required start.
            call('start', 'a-dependent'); state('a-dependent','completed')
            assert recorded().count('base')==2
            call('restart','z-base'); state('z-base','completed'); assert recorded().count('base')==3
            # After does not pull in an unrequested service.
            call('start','ignored-after'); state('ignored-after','completed')
            assert status('not-requested')['state']=='stopped'
            call('start','blocked'); state('blocked','failed')
            assert 'required service fail is failed' in status('blocked')['last']
            assert 'blocked' not in recorded()
            # After alone does not require successful exit.
            call('start','only-after-fail'); state('only-after-fail','completed')
            assert 'after-fail' in recorded()
            call('start','exec-blocked'); state('exec-blocked','failed')
            assert status('exec-fail')['last']=='exit=127' and 'exec-blocked' not in recorded()
            call('start','foreground-dependent'); state('foreground-dependent','completed')
            assert status('foreground')['state']=='running'
            call('stop','foreground'); state('foreground','stopped')
            # Dependencies govern startup, not lifetime/cascade stop.
            assert status('foreground-dependent')['state']=='completed'
            call('start','retry-dependent'); state('retry','backoff')
            assert status('retry-dependent')['state']=='waiting'
            state('retry-dependent','completed')
            assert status('retry')['state']=='completed' and recorded().count('retry')==1
            call('start','rate-blocked'); state('rate-blocked','failed')
            assert 'rate limit' in status('rate-limited')['last'] and 'rate-blocked' not in recorded()
            call('start','cancel-dependent'); state('long-oneshot','running')
            assert status('cancel-dependent')['state']=='waiting'
            old = (config/'cancel-dependent.service').read_text()
            spec('cancel-dependent',event('cancel-dependent'),required='not-requested')
            assert 'stop pending service' in call('reload',ok=False)
            assert status('cancel-dependent')['requires']=='long-oneshot'
            (config/'cancel-dependent.service').write_text(old)
            call('stop','long-oneshot'); state('cancel-dependent','failed')
            assert status('long-oneshot')['state']=='stopped' and 'cancel-dependent' not in recorded()
            # Atomic reload rejects missing IDs and combined ordering cycles.
            spec('bad-reference', required='missing')
            assert 'unknown service' in call('reload',ok=False)
            assert 'bad-reference' not in call('list')
            (config/'bad-reference.service').unlink()
            spec('cycle-a', required='cycle-b');spec('cycle-b',after='cycle-a')
            assert 'dependency cycle' in call('reload',ok=False)
            (config/'cycle-a.service').unlink(); (config/'cycle-b.service').unlink()
            assert 'unknown service' in call('remove','z-base',ok=False)
            assert (config/'z-base.service').exists()
            # Autostart added via reload does not start in this session.
            spec('new-auto',event('new-auto'),enabled=True,delay=0)
            call('reload');assert status('new-auto')['state']=='stopped'
            call('shutdown'); assert daemon.wait(timeout=10)==0
            assert 'cancelled' not in recorded() and 'new-auto' not in recorded()
            print('PASS: oneshot, shared prerequisites, ordering, delays, cancellation, failure, retries, exec confirmation, reload validation')
        finally:
            if daemon.poll() is None:
                daemon.terminate()
                try: daemon.wait(timeout=35)
                except sp.TimeoutExpired: daemon.kill(); daemon.wait()
