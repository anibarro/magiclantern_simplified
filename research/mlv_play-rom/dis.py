import pickle,struct,sys,subprocess,re
d=open(__import__('os').environ.get('ROM1','/tmp/rom/ROM1.BIN'),'rb').read(); base=0xff000000
a0=int(sys.argv[1],16); a1=int(sys.argv[2],16)
open('/tmp/re/slice.bin','wb').write(d[a0-base:a1-base])
out=subprocess.run(['arm-none-eabi-objdump','-D','-b','binary','-marm','--adjust-vma=0x%x'%a0,'/tmp/re/slice.bin'],capture_output=True,text=True).stdout
def s_at(a):
    if base<=a<base+len(d):
        o=a-base; e=d.find(b'\0',o,o+120)
        if e>o+3:
            t=d[o:e]
            if all(32<=c<127 or c in (9,10) for c in t): return t.decode()
    return None
W=lambda a: struct.unpack('<I',d[a-base:a-base+4])[0]
for line in out.splitlines():
    m=re.match(r'\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(.*)',line)
    if not m: continue
    a=int(m.group(1),16); w=int(m.group(2),16); ins=m.group(3)
    note=''
    mm=re.search(r'\[pc, #(-?\d+)\]',ins)
    if mm and 'ldr' in ins:
        la=a+8+int(mm.group(1)); v=W(la); s=s_at(v); note=' ; =%08x %s'%(v, repr(s) if s else '')
    mm=re.search(r'(add|sub)\s+\w+, pc, #(\d+)',ins)
    if mm:
        v=a+8+(int(mm.group(2)) if mm.group(1)=='add' else -int(mm.group(2))); s=s_at(v); note=' ; ->%08x %s'%(v, repr(s) if s else '')
    print('%08x %s%s'%(a,ins,note))
