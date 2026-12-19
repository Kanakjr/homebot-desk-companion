#!/usr/bin/env python3
"""Prototype of the on-board tap classifier, run on recorded takes (build/gestures/<label>/*.csv).

  python3 tools/gestures/classify.py

Onset: accel change >= 0.30 g between two samples (2 ms). Direction from the first 6 ms (sideways y vs
front/back z) and the rotation over 32 ms. Double: a second hit 60..450 ms later after a quiet stretch.
Prints what each take would have fired and the score; noise takes should fire nothing.
"""
import sys, glob, math, statistics as st, collections
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
from analyze import load
ONSET=0.30   # g per sample (2 ms)
def gestures(s):
    """Board-side logic: onset -> features from the first 32 ms -> wait for a 2nd hit 120..450 ms later."""
    j=[0]+[math.dist(s[k][1:4],s[k-1][1:4]) for k in range(1,len(s))]
    out=[]; i=30
    while i < len(s)-250:
        if j[i] < ONSET: i+=1; continue
        base=[st.mean(p[k] for p in s[i-30:i-5]) for k in (1,2,3)]
        gb=[st.mean(p[k] for p in s[i-30:i-5]) for k in (4,5,6)]
        a=[max((s[n][k+1]-base[k] for n in range(i-1,i+3)), key=abs) for k in range(3)]
        rot=[sum(s[n][k+4]-gb[k] for n in range(i-1,i+15))*0.002 for k in range(3)]
        pk=max(j[i:i+5])
        # second hit: quiet (<15% of peak for 30 ms) then >= 40% of peak, within 120..450 ms
        second=False; quiet=0
        for n in range(i+30, i+225):
            if j[n] < 0.25*pk: quiet+=1
            elif j[n] >= max(ONSET, 0.25*pk) and quiet>=10: second=True; break
            else: quiet=0
        ay,az=a[1],a[2]
        if abs(ay) >= 0.5 and abs(ay) >= 0.45*abs(az): d='right' if ay>0 else 'left'
        elif rot[1] > 1.0 or az < -0.5: d='back'
        else: d='front'
        out.append((d+('x2' if second else ''), round(pk,2)))
        i += 225 if second else 100   # skip the ring / the whole double
        # a real board would also wait the full 450 ms before acting on a single
    return out
want={'tap-right':'right','tap-left':'left','tap-top':'front','tap-bottom':'front','knock-back':'backx2','double-tap-right':'rightx2'}
tot=ok=0
for lab in list(want)+['noise-typing','noise-mouse','noise-desk','noise-screen-tap']:
    s=load(glob.glob(f'build/gestures/{lab}/*.csv')[0]); g=gestures(s)
    good=sum(x[0]==want.get(lab) for x in g)
    if lab in want: tot+=5; ok+=good
    print(f'{lab:18s} -> {[x[0] for x in g]}  {"%d/5"%good if lab in want else "(false: %d)"%len(g)}  weakest {min([x[1] for x in g], default="-")} g')
print(f'\noverall {ok}/{tot}')
