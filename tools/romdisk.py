# Dump the DVD-N501 ROM disk (flash 0x120000: .bbo scripts, .npg pages, .npx images, .stg strings).
# usage: python -I romdisk.py dvd-n501_xaa_ver1.2.nic11 outdir
import struct,zlib,sys,os
d=open(sys.argv[1],'rb').read()
B=0x120000; out=sys.argv[2]; os.makedirs(out,exist_ok=True)
def name(o):
    e=d.index(b'\0',B+o); return d[B+o:e].decode('latin1')
o=B+0xc; ents=[]
while True:
    n,off,sz=struct.unpack('>III',d[o:o+12]); o+=12
    if n<0x700 or n>0x1200: break
    ents.append((name(n),off,sz))
for nm,off,sz in ents:
    comp=bool(sz&0x80000000); s=sz&0x7fffffff; raw=d[B+off:B+off+s]; st=''
    if comp:
        for wb in (-15,15):
            try: data=zlib.decompressobj(wb).decompress(raw); st=f'inflate{wb}->{len(data):x}'; break
            except Exception as e: data=raw; st='?'+str(e)[:25]
    else: data=raw
    p=os.path.join(out,nm.replace('/','_')); open(p,'wb').write(data)
    print(f"{nm:28} off={off:6x} sz={s:6x} {'C' if comp else ' '} {st} {data[:8]!r}")
print(len(ents),'entries')
