import re,sys
import os; f=open(os.environ.get('DUMP','/mnt/c/Users/aniba/Documents/Proyectos/1100D_extras/RAM4.BIN'),'rb')
lim=int(sys.argv[1],16); minrun=int(sys.argv[2],16)
K=0x400
def c(b):
    if b.count(0)>len(b)*0.9: return 'z'
    if b.count(0xff)>len(b)*0.9: return 'F'
    if b.count(0xff)==len(b): return 'F'
    return '#'
s=[]
pos=0
while pos<lim:
    d=f.read(0x100000)
    for i in range(0,len(d),K): s.append(c(d[i:i+K]))
    pos+=0x100000
s=''.join(s)
# 16 kB blocks aligned: untouched if pattern zzzz + 8 non-z + zzzz
u=[]
for b in range(0,len(s)//16):
    blk=s[b*16:b*16+16]
    u.append(bool(re.fullmatch(r'z{4}#{8}z{4}',blk) or re.fullmatch(r'z{4}F{8}z{4}',blk) or (re.fullmatch(r'z{4}[#F]{8}z{4}',blk) and blk.count('F')<6)))
runs=[];st=None
for i,x in enumerate(u+[False]):
    if x and st is None: st=i
    if not x and st is not None: runs.append((st*0x4000,i*0x4000)); st=None
tot=0
for a,e in runs:
    if e-a>=minrun: print('%08x-%08x %6d kB'%(a,e,(e-a)//1024)); tot+=e-a
print('total listed: %d kB'%(tot//1024))
