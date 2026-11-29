import sys,struct,zlib
src,dst=sys.argv[1],sys.argv[2]; d=open(src,'rb').read()
mg,ns,ts,sp,nsym,oh,fl=struct.unpack('>HHIIIHH',d[:20]); opt=d[20:20+oh]
o=20+oh; secs=[]
for i in range(ns):
    h=d[o:o+44]; o+=44
    name=h[:8]; pa,va,sz,ptr,rel,ln,nr,nl,f=struct.unpack('>IIIIIIIII',h[8:])
    data=None
    if ptr:
        if sz:
            try: data=zlib.decompressobj(-15).decompress(d[ptr:ptr+sz])
            except: data=d[ptr:ptr+sz]
        else: data=b''
    secs.append([name,pa,va,sz,data,f])
hdrsz=20+oh+44*ns; total=hdrsz+sum(len(s[4]) for s in secs if s[4] is not None)
pos=hdrsz; body=b''; hdrs=b''
for name,pa,va,sz,data,f in secs:
    if data is not None:
        hdrs+=name+struct.pack('>IIIIIIIII',pa,va,len(data),pos,total,total,0,0,f); body+=data; pos+=len(data)
    else: hdrs+=name+struct.pack('>IIIIIIIII',pa,va,sz,0,total,total,0,0,f)
out=struct.pack('>HHIIIHH',mg,ns,ts,total,0,oh,fl)+opt+hdrs+body
open(dst,'wb').write(out); print('wrote',dst,hex(len(out)))
