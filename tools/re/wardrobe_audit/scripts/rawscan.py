import json,glob,struct,collections
from load import *
ids={int(x['id'],16):x for x in W}
files=glob.glob('/home/claude/re/tools/re/*.zmt')+glob.glob('/home/claude/re/tools/re/cat/*.zmt')+glob.glob('/home/claude/re/x/*.zmt')
for f in files:
    d=open(f,'rb').read()
    n=len(d)//4
    hits=collections.Counter()
    for off in range(0,len(d)-3):
        v=struct.unpack_from('<I',d,off)[0]
        if v in ids: hits[off%4]+=1
    # count distinct
    s=set()
    for off in range(0,len(d)-3,1):
        v=struct.unpack_from('<I',d,off)[0]
        if v in ids: s.add(v)
    print(f.split('/re/')[-1],len(d),dict(hits),len(s))
