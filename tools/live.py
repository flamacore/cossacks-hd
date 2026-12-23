# reads the running test game's memory: rd(addr,n) -> bytes
import struct,os
from cos import Pipe,ROOT
p=Pipe(); TMP=ROOT+r'\work\live.bin'
def rd(a,n):
    r=p('dump 0x%x %d %s'%(a,n,TMP)); assert r=='ok',(r,hex(a),n)
    return open(TMP,'rb').read()
def u32(a): return struct.unpack('<I',rd(a,4))[0]
def i32(a): return struct.unpack('<i',rd(a,4))[0]
def zlist():
    n=u32(0x75d368); b=rd(0x7db370,n*28); o=[]
    for i in range(n):
        q=b[i*28:i*28+28]; f,s=struct.unpack_from('<Hh',q); k,pr=struct.unpack_from('<iI',q,4); x,y,sx,sy=struct.unpack_from('<4h',q,13); un,=struct.unpack_from('<I',q,21); lc,=struct.unpack_from('<h',q,25)
        o.append(dict(i=i,f=f,s=s,k=k,p=pr,n=q[12],x=x,y=y,fx=sx,fy=sy-256,u=un,lc=lc))
    return o
