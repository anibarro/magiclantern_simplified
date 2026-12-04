import sys
import os; f=open(os.environ.get('DUMP','/mnt/c/Users/aniba/Documents/Proyectos/1100D_extras/RAM4.BIN'),'rb')
s=int(sys.argv[1],16); e=int(sys.argv[2],16); G=int(sys.argv[3],16)
f.seek(s); d=f.read(e-s)
line=''
for a in range(0,e-s,G):
    b=d[a:a+G]
    if b.count(0)==len(b): c='.'
    elif b.count(0xff)==len(b): c='F'
    elif b==b[:4]*(len(b)//4): c='p'
    elif b.count(0)>len(b)*0.9: c='z'
    else: c='#'
    line+=c
    if len(line)==64: print('%08x %s'%(s+a-63*G,line)); line=''
if line: print(line)
