# units.py  every unit of the running test game: units() -> [(index, address, mask, type, x, y in cells, building)]
import struct,collections
from live import rd,p
def units():
    t=struct.unpack('<8192I',rd(0xfe07ac,32768)); a0=min(a for a in t if a>0x10000); a1=max(t)
    m=rd(a0,a1-a0+264); o=[] # they lie in one array, 264 bytes each
    for i,a in enumerate(t):
        if a<0x10000: continue
        b=m[a-a0:a-a0+264]
        if struct.unpack_from('<H',b,0x14)[0]==i: o.append((i,a,b[0x92],struct.unpack_from('<I',b,8)[0],struct.unpack_from('<i',b,0xa7)[0]/512,struct.unpack_from('<i',b,0xab)[0]/512,b[0x27]>>4&1))
    return o
if __name__=='__main__':
    u=units(); print(len(u))
    for m in sorted({x[2] for x in u}):
        v=[x for x in u if x[2]==m]; c=collections.Counter((int(x[4]//30)*30,int(x[5]//30)*30) for x in v if not x[6])
        print(m,len(v),'buildings',sum(x[6] for x in v),'at',c.most_common(6))
