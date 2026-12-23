#!/usr/bin/env python3
"""List every vibration in the tap detection log and whether the IMU reported a tap (INT).

Usage: analyze_taps.py measurements/2026-12-18_final_3_tap_detection.log
"""
import re,sys
import numpy as np
L=open(sys.argv[1],errors='replace').read().splitlines()
R=re.compile(r"Z,(\d+),(\d+),(\d+),(\d+),([0-9a-f]{64})$")
z=[];t=[];edges=[];ui=[];bad=0;prev=0;pt=None
for l in L:
    if 'Z,' in l:
        m=R.search(l)
        if not m: bad+=1; continue
        T,e,et=int(m[1]),int(m[2]),int(m[3])
        v=[((int(m[5][i:i+4],16)+32768)%65536-32768)*.061e-3 for i in range(0,64,4)]
        start=pt if pt and T-pt<60 else T-34.3
        t+=list(start+(T-start)*(np.arange(1,17)/16)); z+=v; pt=T
        if e>prev: edges.append((et,e-prev)); prev=e
    else:
        m=re.search(r"\[0*(\d+)\].*\[METRO\] (.*)",l)
        if m: ui.append((int(m[1]),m[2]))
z=np.array(z);t=np.array(t)
s=np.abs(np.diff(z,prepend=z[0]))/2   # slope filter, as the IMU's tap logic
# group activity: events = slope > TH_EV, merged within 120 ms
def events(th,gap=120):
    idx=np.where(s>th)[0]; ev=[]
    for i in idx:
        if ev and t[i]-t[ev[-1][1]]<gap: ev[-1][1]=i
        else: ev.append([i,i])
    return ev
if __name__=="__main__":
    print("samples",len(z),"bad",bad,"dur %.0f s"%((t[-1]-t[0])/1000),"INT edges",sum(n for _,n in edges),"noise slope p99.9 %.4f"%np.percentile(s,99.9), "max z dev %.2f"%np.max(np.abs(z-np.median(z))))
    btn=[(a,b) for a,b in ui if re.match(r"\d+ BPM$",b)]
    print("button steps",len(btn),btn[:3],btn[-3:])
    ev=events(0.03)
    E=[a for a,_ in edges]
    print("events slope>0.03g:",len(ev))
    last=0
    for a,b in ev:
        seg=slice(a,b+1); T0=t[a]
        hits=[e-T0 for e in E if -5<=e-T0<=200]
        dz=np.abs(z[max(0,a-2):b+3]-np.median(z[max(0,a-60):max(1,a-5)])).max()
        over=np.where(s[a:b+1]>0.25)[0]; o2=np.where(s[a:b+1]>0.125)[0]
        dur=(t[a+over[-1]]-t[a+over[0]]) if len(over) else -1
        nb=[x for x,_ in btn if abs(x-T0)<250]
        print(f"{T0/1000:8.2f}s dt{(T0-last)/1:7.0f} slope {s[seg].max():5.2f}g dev {dz:5.2f}g >.25g for {dur:5.0f} ms  INT {['%.0f'%h for h in hits] if hits else 'NONE':} {'BTN' if nb else ''}")
        last=T0
