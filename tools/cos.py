# The hidden test game's remote control. cos.py [-n NAME] start | "command; command; ..." | png RAW OUT
import sys,os,time,subprocess,struct
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUN=os.environ.get('COS_RUN',ROOT+r'\run'); NAME=os.environ.get('COS_NAME','a')
def start(env={}):
    import shutil
    old=os.environ.get('COS_BIN') # another build's ddraw.dll and cossrt.exe
    shutil.copy((old or ROOT+r'\build')+r'\ddraw.dll',RUN)
    for h in('cossrt.exe',):
        p=(old or ROOT+r'\helper\bin')+'\\'+h
        for k in range(25): # (the last run's may still be closing)
            try: shutil.copy(p,RUN); break
            except PermissionError:
                if k==24: raise
                time.sleep(.2)
    os.environ['__COMPAT_LAYER']='RunAsInvoker'
    e=dict(os.environ,COSHD_TEST=NAME,**env)
    si=subprocess.STARTUPINFO(); si.dwFlags=1; si.wShowWindow=0
    subprocess.Popen([RUN+r'\cosx.exe'],cwd=RUN,env=e,startupinfo=si,creationflags=0x8|0x200,stdin=-3,stdout=-3,stderr=-3)
class Pipe:
    def __init__(s,wait=30):
        t=time.time()
        while 1:
            try: s.f=open(r'\\.\pipe\coshd_'+NAME,'r+b',0); return
            except OSError:
                if time.time()-t>wait: raise SystemExit('no game: '+log()[-400:])
                time.sleep(.2)
    def __call__(s,c):
        s.f.write(c.encode()+b'\n'); r=b''
        while not r.endswith(b'\n'):
            x=s.f.read(1)
            if not x: return 'gone'
            r+=x
        return r.decode('latin1').strip()
def log(): return open(RUN+r'\cossacks-hd.log',errors='replace').read()
def raw2png(src,dst,crop=None,scale=1):
    from PIL import Image
    d=open(src,'rb').read(); w,h=struct.unpack('<2i',d[:8]); pal=[]
    for i in range(256): pal+=list(d[8+i*4:11+i*4])
    im=Image.frombytes('P',(w,h),d[8+1024:]); im.putpalette(pal); im=im.convert('RGB')
    if crop: im=im.crop(crop)
    if scale!=1: im=im.resize((int(im.width*scale),int(im.height*scale)))
    im.save(dst)
if __name__=='__main__':
    a=sys.argv[1:]
    if a[0]=='start': start(dict(x.split('=',1) for x in a[1:])); a=['flips']
    if a[0]=='png': raw2png(a[1],a[2],eval(a[3]) if len(a)>3 else None,float(a[4]) if len(a)>4 else 1); sys.exit()
    p=Pipe()
    for c in ' '.join(a).split(';'):
        c=c.strip()
        if not c: continue
        if c.startswith('sleep'): time.sleep(float(c.split()[1])); continue
        if c.startswith('shot'):
            n=c.split()[1]; r=p('shot '+RUN+r'\shot.raw')
            if r=='ok': raw2png(RUN+r'\shot.raw',ROOT+r'\work\%s.png'%n)
            print(c,r); continue
        r=p(c); print(c[:60],'->',r[:2000])
        if r=='gone': break
