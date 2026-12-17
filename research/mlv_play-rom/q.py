import pickle,struct,sys,re
d=open(__import__('os').environ.get('ROM1','/tmp/rom/ROM1.BIN'),'rb').read(); base=0xff000000
X=pickle.load(open('/tmp/re/xref.pkl','rb'))
W=lambda a: struct.unpack('<I',d[a-base:a-base+4])[0]
def fstart(a):
    # walk back to STMFD sp!,{...lr}
    for k in range(0,0x2000,4):
        w=W(a-k)
        if (w&0xffff4000)==0xe92d4000: return a-k
    return None
def find(s):
    res=[]
    for m in re.finditer(re.escape(s.encode()),d):
        a=base+m.start()
        # string start
        st=a
        while d[st-base-1]>=32 and d[st-base-1]<127: st-=1
        res.append(st)
    return res
for s in sys.argv[1:]:
    for st in find(s):
        refs=X.get(st,[])
        txt=d[st-base:d.index(b'\0',st-base)].decode('latin1')
        print('%08x %r'%(st,txt[:70]), ' '.join('%08x(f%s)'%(r,('%08x'%fstart(r)) if fstart(r) else '?') for r in refs[:8]))
