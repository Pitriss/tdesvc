import ctypes as C, os, subprocess as sp, sys, tempfile, time
FIXTURE, XVFB = map(os.path.abspath, sys.argv[1:])
try:
    xlib=C.CDLL('libX11.so.6');xtst=C.CDLL('libXtst.so.6')
except OSError:
    print('SKIP: X11/XTest runtime libraries not available');sys.exit(77)

def setup(name,args,result,lib=xlib):
    f=getattr(lib,name);f.argtypes=args;f.restype=result;return f
P=C.c_void_p;I=C.c_int;U=C.c_uint;L=C.c_ulong
open_display=setup('XOpenDisplay',[C.c_char_p],P)
close_display=setup('XCloseDisplay',[P],I)
sync=setup('XSync',[P,I],I)
keycode=setup('XKeysymToKeycode',[P,L],C.c_ubyte)
move=setup('XTestFakeMotionEvent',[P,I,I,I,L],I,xtst)
button=setup('XTestFakeButtonEvent',[P,U,I,L],I,xtst)
key=setup('XTestFakeKeyEvent',[P,U,I,L],I,xtst)
with tempfile.TemporaryDirectory(prefix='tds-pick-') as tmp:
    r,w=os.pipe();xvfb=sp.Popen([XVFB,'-displayfd',str(w),'-screen','0','800x600x24','-nolisten','tcp','-noreset'],pass_fds=(w,),stdout=sp.DEVNULL,stderr=sp.DEVNULL);os.close(w)
    fixture=picker=None;d=None
    try:
        display=':'+os.read(r,64).decode().strip();os.close(r)
        env=dict(os.environ,DISPLAY=display,HOME=tmp);env.pop('XAUTHORITY',None)
        os.environ.pop('XAUTHORITY',None)
        until=time.monotonic()+5
        while not d and time.monotonic()<until:
            d=open_display(display.encode())
            if not d:time.sleep(.05)
        assert d,'could not connect to isolated Xvfb'
        fixture=sp.Popen([FIXTURE,'Settings [v1.2] (50%h)+','my-app','MyApp'],env=env,stdout=sp.PIPE,text=True)
        wid=int(fixture.stdout.readline().strip());assert wid
        def start_picker():
            global picker
            picker=sp.Popen([FIXTURE,'--pick'],env=env,stdout=sp.PIPE,stderr=sp.PIPE,text=True)
            assert picker.stdout.readline().strip()=='ready'
        start_picker();move(d,0,60,60,0);button(d,1,1,0);button(d,1,0,0);sync(d,0)
        out,err=picker.communicate(timeout=5);assert picker.returncode==0,err
        lines=out.splitlines();assert lines[:5]==[str(wid),str(fixture.pid),'my-app','MyApp','Settings [v1.2] (50%h)+'],lines
        assert lines[5]==r'^Settings \[v1\.2\] \(50%%h\)\+$',lines
        start_picker();esc=keycode(d,0xff1b);assert esc;key(d,esc,1,0);key(d,esc,0,0);sync(d,0)
        out,err=picker.communicate(timeout=5);assert picker.returncode==0 and out.strip()=='cancelled',(out,err)
        print('PASS: real X11 pointer grab, click, identity/escaped regex, Escape cancellation')
    finally:
        if d:close_display(d)
        for p in (picker,fixture,xvfb):
            if p and p.poll() is None:p.terminate();p.wait(timeout=5)
