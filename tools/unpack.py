import sys,struct,zlib,os,re
src,outdir=sys.argv[1],sys.argv[2]; os.makedirs(outdir,exist_ok=True)
d=open(src,'rb').read()
mg,ns,ts,sp,nsym,oh,fl=struct.unpack('>HHIIIHH',d[:20])
o=20+oh; secs=[]
for i in range(ns):
    h=d[o:o+44]; o+=44
    name=h[:8].split(b'\0')[0].decode('latin1'); pa,va,sz,ptr,rel,ln,nr,nl,f=struct.unpack('>IIIIIIIII',h[8:])
    data=b''
    if ptr and sz:
        try:
            z=zlib.decompressobj(-15); data=z.decompress(d[ptr:ptr+sz]); st='inflated'
        except Exception as e:
            data=d[ptr:ptr+sz]; st='RAW('+str(e)[:30]+')'
        open(f"{outdir}/{i:02d}_{name}_{va:08x}.bin",'wb').write(data)
    else: st='nobits'
    print(f"{i:2} {name:8} va={va:08x} pa={pa:08x} csz={sz:6x} usz={len(data):6x} fl={f:08x} {st}")
