import json
_t=json.load(open('/home/claude/re/text_en_all.json'))
T={}
for k,v in _t.items():
    try: T[int(k,16)]=[(v,'all')]
    except: pass
