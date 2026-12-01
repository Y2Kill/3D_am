#!/usr/bin/env python3
"""Signature list for S1: reads the first 16 bytes of each archive. Usage: sig.py <root> <find.tsv> <out.tsv>"""
import sys,os,collections
root=sys.argv[1];rows=[l.rstrip('\n').split('\t',1) for l in open(sys.argv[2],encoding='utf-8')]
def kind(b):
    if b.startswith(b'PK\x03\x04') or b.startswith(b'PK\x05\x06') or b.startswith(b'PK\x07\x08'):return 'zip'
    if b.startswith(b'Rar!\x1a\x07\x01\x00'):return 'rar5'
    if b.startswith(b'Rar!\x1a\x07\x00'):return 'rar4'
    if b.startswith(b'7z\xbc\xaf\x27\x1c'):return '7z'
    if all(x==0 for x in b):return 'zeros'
    return 'other:'+b[:8].hex()
c=collections.Counter();out=open(sys.argv[3],'w',encoding='utf-8',newline='\n')
for size,p in rows:
    full=os.path.join(root,p)
    try:
        with open(full,'rb') as f:b=f.read(16)
    except OSError as e:k='error'
    else:k=kind(b)
    ext=p.lower().rsplit('.',1)[-1];c[(ext,k)]+=1;out.write(f'{k}\t{size}\t{p}\n')
for (e,k),n in sorted(c.items()):print(n,e,k)
