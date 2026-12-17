import struct,sys,pickle,os
d=open(__import__('os').environ.get('ROM1','/tmp/rom/ROM1.BIN'),'rb').read(); base=0xff000000
n=len(d)//4; W=struct.unpack('<%dI'%n,d[:n*4])
def ror(v,r): return ((v>>r)|(v<<(32-r)))&0xffffffff
out={}
for i,w in enumerate(W):
    if (w&0x0fff0000) in (0x028f0000,0x024f0000):
        imm=ror(w&0xff,2*((w>>8)&0xf)); pc=base+4*i+8
        t=(pc+imm if (w&0x0fff0000)==0x028f0000 else pc-imm)&0xffffffff
        out.setdefault(t,[]).append(base+4*i)
    if (w&0x0f7f0000)==0x051f0000:
        imm=w&0xfff; pc=base+4*i+8; a=pc+imm if w&0x00800000 else pc-imm
        if base<=a<base+len(d): out.setdefault(W[(a-base)//4],[]).append(base+4*i)
pickle.dump(out,open('/tmp/re/xref.pkl','wb'))
