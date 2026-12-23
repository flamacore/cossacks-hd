# soak.py MINUTES  jumps, zooms, clicks and fights at random; memory and errors at the end
import random,sys,time,subprocess
from live import p
from units import units
def mem():
    o=subprocess.run(['tasklist','/fo','csv','/nh'],capture_output=True,text=True).stdout
    return {l.split('","')[0].strip('"'):l.split('","')[4].strip('"\n') for l in o.splitlines() if l.startswith(('"cosx','"cossrt'))}
random.seed(3); t0=time.time(); k=0; print(p('check'),mem(),flush=True)
while time.time()-t0<60*float(sys.argv[1]):
    k+=1; u=random.choice(units())
    p('poke 0xb05d6c %d'%max(1,int(u[4])-30)); p('poke 0xb05d70 %d'%max(1,int(u[5])-34)); p('set zoom %.2f'%random.uniform(.6,2.2))
    x,y=random.randrange(50,1600),random.randrange(60,800)
    p(random.choice(['click','rclick'])+' %d %d'%(x,y)); time.sleep(random.uniform(.2,1.2))
    if k%12==0: [p('poke8 0x%x 0x10'%(v[1]+0x97)) for v in units() if v[2]==5 and not v[6] and abs(v[4]-u[4])<20 and abs(v[5]-u[5])<20 and v[0]%2] # (= mutiny.py)
    if k%60==0: print('%.0f s'%(time.time()-t0),mem(),p('stats')[:110],flush=True)
print('done',k,mem())
