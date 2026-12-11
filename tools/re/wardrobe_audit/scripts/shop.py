import json,collections as C
from text import T
d=json.load(open('/home/claude/re/out/categorize/scratch/catalog_shop_sp.json'))
SEC=C.defaultdict(list)
for lst in (d['e85aa04f'],d['1c51e604']):
  for s in lst:
    for e in s['a8a86a60']+s.get('f7ca4011',[]):
      h=e['c4fe8af4']; nm=T[h][0][0] if h in T else '#%08X'%h
      SEC['%08X'%e['d3b360c4']].append(nm)
