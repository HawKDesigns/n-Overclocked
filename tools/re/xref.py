import struct, re, sys, bisect, json
BASE=0x82000000
import os
IMAGE=sys.argv[1] if len(sys.argv)>1 else 'default.pe'
d=open(IMAGE,'rb').read()
pe=struct.unpack('<I',d[0x3c:0x40])[0]
nsec=struct.unpack('<H',d[pe+6:pe+8])[0]; opt=struct.unpack('<H',d[pe+20:pe+22])[0]
so=pe+24+opt; secs={}
for i in range(nsec):
    s=d[so+i*40:so+(i+1)*40]; name=s[:8].rstrip(b'\0').decode(); vsz,va,rsz,raw=struct.unpack('<IIII',s[8:24]); secs[name]=(BASE+va,vsz,raw)
def rd(addr,n):
    off=addr-BASE; return d[off:off+n]   # image is loaded (va==file offset in decoded image)
tva,tsz,_=secs['.text']
pva,psz,_=secs['.pdata']
funcs=[]
for i in range(psz//8):
    b,info=struct.unpack('>II',rd(pva+i*8,8))
    if b==0: continue
    flen=((info>>8)&0x3fffff)*4
    funcs.append((b,flen))
funcs.sort(); fstarts=[f[0] for f in funcs]
def func_of(a):
    i=bisect.bisect_right(fstarts,a)-1
    if i>=0 and a<funcs[i][0]+funcs[i][1]: return funcs[i][0]
    return None
code=rd(tva,tsz)
xrefs={}   # target addr -> [insn addr]
calls={}   # callee -> [caller insn addr]
lis={}
cur_func=None
for i in range(0,len(code)-3,4):
    a=tva+i; w=struct.unpack('>I',code[i:i+4])[0]
    f=func_of(a)
    if f!=cur_func: lis={}; cur_func=f
    op=w>>26; rD=(w>>21)&31; rA=(w>>16)&31; imm=w&0xffff; simm=imm-0x10000 if imm&0x8000 else imm
    if op==15 and rA==0: lis[rD]=(imm<<16)&0xffffffff; continue
    if op in (14,32,34,36,38,40,44,48,50,52,54,58,62) and rA in lis:   # addi, lwz, lbz, stw, stb, lhz, sth, lfs, lfd, stfs, stfd, ld, std
        t=(lis[rA]+simm)&0xffffffff
        xrefs.setdefault(t,[]).append(a)
        if op==14 and rD!=rA: lis[rD]=None
        if op==14: lis.pop(rD,None) if rD!=rA else None
        continue
    if op==24 and rD in lis and lis[rD] is not None:  # ori rA, rS, imm (rS=rD field)
        t=lis[rD]|imm; xrefs.setdefault(t,[]).append(a); continue
    if op==18 and (w&3)==1:   # bl
        li=w&0x3fffffc
        if li&0x2000000: li-=0x4000000
        calls.setdefault((a+li)&0xffffffff,[]).append(a)
import pickle
pickle.dump({'funcs':funcs,'xrefs':xrefs,'calls':calls,'secs':secs},open(os.path.splitext(IMAGE)[0]+'.xref.pkl','wb'))
print(len(funcs),'functions',len(xrefs),'xref targets',len(calls),'call targets')
