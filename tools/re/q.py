import pickle,bisect,struct,re,sys
import os
IMAGE=os.environ.get('NPLUS_IMAGE','default.pe')
P=pickle.load(open(os.path.splitext(IMAGE)[0]+'.xref.pkl','rb'))
funcs=P['funcs']; xrefs=P['xrefs']; calls=P['calls']
fst=[f[0] for f in funcs]
d=open(IMAGE,'rb').read(); BASE=0x82000000
def func_of(a):
    i=bisect.bisect_right(fst,a)-1
    return funcs[i][0] if i>=0 and a<funcs[i][0]+funcs[i][1] else None
def fsize(f):
    i=bisect.bisect_left(fst,f); return funcs[i][1]
def str_addr(s):
    b=s.encode(); out=[]; i=d.find(b)
    while i>=0: out.append(BASE+i); i=d.find(b,i+1)
    return out
def refs_to(addr):  return sorted({func_of(a) for a in xrefs.get(addr,[]) if func_of(a)})
def callers(f): return sorted({func_of(a) for a in calls.get(f,[]) if func_of(a)})
def callees(f):
    n=fsize(f); out=set()
    for i in range(f,f+n,4):
        w=struct.unpack('>I',d[i-BASE:i-BASE+4])[0]
        if w>>26==18 and (w&3)==1:
            li=w&0x3fffffc
            if li&0x2000000: li-=0x4000000
            out.add((i+li)&0xffffffff)
    return sorted(out)
def strings_in(f):
    n=fsize(f); out=[]
    for t,lst in xrefs.items():
        if any(f<=a<f+n for a in lst):
            off=t-BASE
            if 0<=off<len(d):
                m=re.match(rb'[\x20-\x7e]{4,}',d[off:off+120])
                if m: out.append((hex(t),m.group().decode()))
    return out
