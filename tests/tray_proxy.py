import json, os, pathlib, signal, subprocess as sp, sys, tempfile, time
DAEMON, CLI, FIXTURE, XVFB = map(os.path.abspath, sys.argv[1:])

def wait(fn, timeout=12):
    until=time.monotonic()+timeout
    while time.monotonic()<until:
        v=fn()
        if v:return v
        time.sleep(.08)
    raise AssertionError('condition timed out')

def gone(pid):
    try:os.kill(pid,0);return False
    except ProcessLookupError:return True

with tempfile.TemporaryDirectory(prefix='tds-tray-') as tmp:
    root=pathlib.Path(tmp); (root/'run').mkdir(mode=0o700);(root/'bin').mkdir()
    argsfile=root/'args.json'
    helper=root/'bin/ksystraycmd'
    helper.write_text('''#!/usr/bin/python3
import ctypes as C,json,os,signal,sys,time
from pathlib import Path
lib=C.CDLL('libX11.so.6')
lib.XOpenDisplay.argtypes=[C.c_char_p];lib.XOpenDisplay.restype=C.c_void_p
for name in ('XMapWindow','XUnmapWindow'):
 f=getattr(lib,name);f.argtypes=[C.c_void_p,C.c_ulong];f.restype=C.c_int
lib.XSync.argtypes=[C.c_void_p,C.c_int];lib.XCloseDisplay.argtypes=[C.c_void_p]
wid=int(sys.argv[sys.argv.index('--wid')+1])
def set_visible(show):
 d=lib.XOpenDisplay(None)
 if not d:sys.exit(1)
 (lib.XMapWindow if show else lib.XUnmapWindow)(d,wid);lib.XSync(d,0);lib.XCloseDisplay(d)
def undock(*_):
 set_visible(True);sys.exit(0)
signal.signal(signal.SIGUSR1,undock)
if '--hidden' in sys.argv:set_visible(False)
p=Path(os.environ['TRAY_ARGS']);temp=p.with_suffix('.tmp');temp.write_text(json.dumps({"pid":os.getpid(),"args":sys.argv[1:]}));temp.replace(p)
while True:time.sleep(1)
''');helper.chmod(0o755)
    with (root/'xvfb.log').open('w+') as xlog, (root/'daemon.log').open('w+') as log:
        r,w=os.pipe();xvfb=sp.Popen([XVFB,'-displayfd',str(w),'-screen','0','800x600x24','-nolisten','tcp','-noreset'],pass_fds=(w,),stdout=xlog,stderr=xlog);os.close(w)
        daemon=unrelated=None
        try:
            display=':'+os.read(r,64).decode().strip();os.close(r)
            e=dict(os.environ,DISPLAY=display,HOME=tmp,XDG_CONFIG_HOME=tmp+'/cfg',XDG_STATE_HOME=tmp+'/state',XDG_RUNTIME_DIR=tmp+'/run',TRAY_ARGS=str(argsfile),PATH=str(root/'bin')+':'+os.environ.get('PATH',''))
            e.pop('XAUTHORITY',None);e.pop('SESSION_MANAGER',None)
            def call(*args, expected=0):
                p=sp.run([CLI,*args],env=e,text=True,capture_output=True,timeout=5);assert p.returncode==expected,(args,p.stdout,p.stderr);return p.stdout
            def status(name):return dict(x.split('=',1) for x in call('status',name).splitlines())
            call('new','target');cfg=root/'cfg/tde-services/services'
            def spec(name,cmd,filters):
                (cfg/(name+'.service')).write_text('[Service]\nType=desktop\nExecStart='+cmd+'\nRestart=no\n[Tray]\nMode=proxy\nIcon=/tmp/my tray.png\n'+filters+'\n')
            # Unrelated application with the same title/class/instance is already open.
            unrelated=sp.Popen([FIXTURE,'Settings','app','App'],env=e,stdout=sp.PIPE,text=True);other=int(unrelated.stdout.readline().strip());assert other
            spec('target',FIXTURE+' Settings app App Settings other Other','WindowMatch=^Settings$\nWindowClass=App\nWindowInstance=app')
            spec('ambiguous',FIXTURE+' Settings app App Settings app App','WindowMatch=^Settings$')
            spec('wrong',FIXTURE+' Settings app App','WindowClass=Wrong')
            daemon=sp.Popen([DAEMON,'--standalone'],env=e,stdout=sp.DEVNULL,stderr=log)
            wait(lambda:sp.run([CLI,'daemon-status'],env=e,capture_output=True).returncode==0)
            call('start','target');wait(lambda:argsfile.exists() and int(status('target')['tray_pid'])>0)
            first=status('target');pid=int(first['pid']);proxy=int(first['tray_pid']);wid=int(first['tray_window']);assert pid!=proxy and wid!=other
            assert os.getpgid(pid)==os.getpgid(proxy)==pid
            assert json.loads(argsfile.read_text())['args']==['--hidden','--wid',str(wid),'--icon','/tmp/my tray.png','--ownicon']
            os.kill(proxy,signal.SIGKILL);wait(lambda:int(status('target')['tray_pid']) not in (0,proxy));second=status('target');assert int(second['pid'])==pid and int(second['tray_window'])==wid
            proxy2=int(second['tray_pid']);wait(lambda:json.loads(argsfile.read_text())['pid']==proxy2);assert json.loads(argsfile.read_text())['args'][0]=='--hidden'
            # The mock really unmaps the target. A failed proxy must reattach
            # with --hidden, whereas a deliberate clean Undock stays visible.
            time.sleep(.2);os.kill(proxy2,signal.SIGUSR1);wait(lambda:status('target')['tray_state']=='undocked')
            time.sleep(.7);assert status('target')['tray_pid']=='0' and int(status('target')['pid'])==pid
            call('stop','target');wait(lambda:status('target')['state']=='stopped');assert gone(pid) and gone(proxy2)
            call('start','ambiguous');wait(lambda:'ambiguous' in status('ambiguous')['tray_state']);assert status('ambiguous')['tray_pid']=='0';call('stop','ambiguous');wait(lambda:status('ambiguous')['state']=='stopped')
            call('start','wrong');wait(lambda:'waiting for matching owned window'==status('wrong')['tray_state']);assert status('wrong')['tray_pid']=='0';call('stop','wrong');wait(lambda:status('wrong')['state']=='stopped')
            call('shutdown');assert daemon.wait(timeout=10)==0
            print('PASS: identical unrelated window rejected; class/instance/regex, exact XID, proxy crash recovery, ambiguity and stop cleanup')
        finally:
            if daemon and daemon.poll() is None:daemon.terminate();daemon.wait(timeout=35)
            if unrelated and unrelated.poll() is None:unrelated.terminate();unrelated.wait(timeout=5)
            xvfb.terminate();xvfb.wait(timeout=5)
