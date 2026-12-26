#!/usr/bin/env python3
"""fdtmerge.py BASE.dtb OVERLAY.dtbo OUT.dtb"""
# apply a DT overlay by the format's rules, naming whatever cannot be resolved
import struct,sys
def parse(b):
    _,tot,os_,ost,_,ver,_,boot,sst,sso=struct.unpack('>10I',b[:40]);p=os_;stack=[];root=None
    while 1:
        t,=struct.unpack('>I',b[p:p+4]);p+=4
        if t==1:
            e=b.index(b'\0',p);n=[b[p:e].decode(),{},[]];p=(e+4)&~3
            if stack: stack[-1][2].append(n)
            else: root=n
            stack.append(n)
        elif t==2: stack.pop()
        elif t==3:
            l,o=struct.unpack('>2I',b[p:p+8]);p+=8;e=b.index(b'\0',ost+o)
            stack[-1][1][b[ost+o:e].decode()]=bytearray(b[p:p+l]);p=(p+l+3)&~3
        elif t==9: return root
def child(n,c):
    for x in n[2]:
        if x[0]==c: return x
    m=[x for x in n[2] if x[0].split('@')[0]==c]
    return m[0] if len(m)==1 else None
def walk(n,path):
    for c in path.strip('/').split('/'):
        if c: n=child(n,c)
        if n is None: return None
    return n
def every(n):
    yield n
    for c in n[2]: yield from every(c)
u=lambda b,o=0:struct.unpack_from('>I',b,o)[0]
def put(b,o,v): struct.pack_into('>I',b,o,v)
def apply(base,ov):
    top=max(u(n[1]['phandle']) for n in every(base) if 'phandle' in n[1])
    for n in every(ov):
        for k in('phandle','linux,phandle'):
            if k in n[1]: put(n[1][k],0,u(n[1][k])+top)
    def lf(a,b):
        for k,v in a[1].items():
            for i in range(0,len(v),4): put(b[1][k],u(v,i),u(b[1][k],u(v,i))+top)
        for c in a[2]: lf(c,child(b,c[0]))
    l=child(ov,'__local_fixups__');l and lf(l,ov)
    sym=child(base,'__symbols__')[1]
    for lab,v in child(ov,'__fixups__')[1].items():
        t=walk(base,sym[lab].rstrip(b'\0').decode())
        if t is None or 'phandle' not in t[1]: print('UNRESOLVED',lab,sym[lab],file=sys.stderr);continue
        for r in v.rstrip(b'\0').decode().split('\0'):
            p,k,o=r.rsplit(':',2);put(walk(ov,p)[1][k],int(o),u(t[1]['phandle']))
    byph={u(n[1]['phandle']):n for n in every(base) if 'phandle' in n[1]}
    def merge(d,s):
        d[1].update(s[1])
        for c in s[2]:
            e=next((x for x in d[2] if x[0]==c[0]),None)
            if e is None: d[2].append(c)
            else: merge(e,c)
    ofr={}
    for f in ov[2]:
        o=child(f,'__overlay__')
        if not o: continue
        t=byph.get(u(f[1]['target'])) if 'target' in f[1] else walk(base,f[1]['target-path'].rstrip(b'\0').decode())
        if t is None: print('NO TARGET',f[0],f[1],file=sys.stderr);continue
        merge(t,o)
        byph.update({u(n[1]['phandle']):n for n in every(base) if 'phandle' in n[1]})
    base[1].update(ov[1])
def dump(root):
    s=bytearray();st=bytearray();off={}
    def w(n):
        nonlocal s
        s+=struct.pack('>I',1)+n[0].encode()+b'\0';s+=b'\0'*(-len(s)%4)
        for k,v in n[1].items():
            if k not in off: off[k]=len(st);st.extend(k.encode()+b'\0')
            s+=struct.pack('>3I',3,len(v),off[k])+v;s+=b'\0'*(-len(s)%4)
        for c in n[2]: w(c)
        s+=struct.pack('>I',2)
    w(root);s+=struct.pack('>I',9);h=56
    return struct.pack('>10I',0xd00dfeed,h+len(s)+len(st),h,h+len(s),40,17,16,0,len(st),len(s))+b'\0'*16+s+st
b=parse(open(sys.argv[1],'rb').read());apply(b,parse(open(sys.argv[2],'rb').read()));open(sys.argv[3],'wb').write(dump(b))
