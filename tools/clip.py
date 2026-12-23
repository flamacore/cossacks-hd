# clips of the hidden test game: rec(name,seconds,fps,step) -> [(ms, picture)]; webp() saves them. NOGAME=1: only load and save
import os,time
import numpy as np
from PIL import Image
if not os.environ.get("NOGAME"): from live import p
W=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),'work','clip'); os.makedirs(W,exist_ok=True)
def go(x,y): p('poke 0xb05d6c %d'%x); p('poke 0xb05d70 %d'%y)
def rec(name,sec,fps=20,step=None):
    f=os.path.join(W,name+'.raw'); n=int(sec*fps); p('rec %s %d %g'%(f,n,fps)); t=time.time(); k=0
    while int(p('rec')) and time.time()-t<sec*3+5:
        if step: step(time.time()-t)
        time.sleep(.02)
    return load(name)
def load(name):
    d=np.memmap(os.path.join(W,name+'.raw'),np.uint8,'r'); w,h=np.frombuffer(d[:8].tobytes(),np.int32); z=4+w*h*3; o=[]
    for i in range((len(d)-8)//z):
        b=d[8+i*z:8+(i+1)*z]; o.append((int(np.frombuffer(b[:4].tobytes(),np.uint32)[0]),Image.fromarray(np.array(b[4:]).reshape(h,w,3)[::-1])))
    return o
def webp(frames,dst,size,q=42,crop=None):
    im=[f.crop(crop).resize(size,Image.LANCZOS) if crop else f.resize(size,Image.LANCZOS) for _,f in frames]
    t=[a for a,_ in frames]; d=[max(b-a,10) for a,b in zip(t,t[1:])]; d.append(d[-1])
    im[0].save(dst,save_all=True,append_images=im[1:],duration=d,loop=0,quality=q,method=4); print(dst,len(im),'frames',sum(d),'ms',os.path.getsize(dst)//1024,'KB')
