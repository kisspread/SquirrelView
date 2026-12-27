"""Read only UE's frame counters and sampled HDR values to audit a production take."""
import argparse
import csv
import json
from pathlib import Path
import re

import numpy as np

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('directory',type=Path,help='Take directory, e.g. Saved/Experiments/SquirrelView/Film')
parser.add_argument('--first',type=int,default=0)
parser.add_argument('--last',type=int,default=899)
parser.add_argument('--logs-only',action='store_true')
args=parser.parse_args()
d=args.directory.resolve()
profile=json.loads((d/'scene.json').read_text(encoding='utf-8-sig'))
W,H,N=(profile[k] for k in ('width','height','samples'))
events={}
logs=sorted(d.parent.glob(d.name+'-????-????*.log'),key=lambda x:x.stat().st_mtime)
frame=re.compile(r'SQUIRREL_FRAME (\d+).*?path=(\d+)/(\d+) shutter=(\d+) seconds=([\d.]+)')
bad=re.compile(r'Dynamic ray tracing instance skipped|Failed to compile Material .*SquirrelView|GPU crash|Fatal error|SQUIRREL_FAILED|Ensure condition failed:', re.I)
alerts=[]
for path in logs:
    lines=path.read_text(encoding='utf-8-sig',errors='replace').splitlines()
    checks=[]
    for line in lines:
        match=frame.search(line)
        if match:
            key,got,requested,steps,elapsed=match.groups()
            checks.append(int(key))
            events[int(key)]=(int(got),int(requested),int(steps),float(elapsed),path.name)
        if bad.search(line) and not 'plugin' in line.lower():
            alerts.append([path.name,line[:200]])
    if checks and not any('SQUIRREL_COMPLETE' in t for t in lines):
        alerts.append([path.name,'Capture did not report completion'])
rows=[]
for i in range(args.first,args.last+1):
    if i not in events:raise ValueError(f'Missing frame record {i}')
    got,requested,steps,seconds,log=events[i]
    if got!=N or requested!=N or not (1<=steps<=N and N%steps==0):
        raise ValueError(f'Frame {i} invalid path count {events[i]}')
    row=[i,log,got,steps,seconds]
    if not args.logs_only:
        p=d/f'f{i:04d}.rgba16f'
        if p.stat().st_size!=W*H*8: raise ValueError(f'Incomplete {p}')
        raw=np.memmap(p,mode='r',dtype='<f2',shape=(H,W,4))
        sample=raw[H//120::max(1,H//60),W//216::max(1,W//108),:].astype('f4')
        del raw
        col=sample[:,:,:3]
        if not np.isfinite(col).all() or col.max()<=0 or col.std()==0:
            raise ValueError(f'Check radiance {p}')
        y=col@np.float32([.2126,.7152,.0722])
        row.extend([float(round(q,6)) for q in np.percentile(y,[5,50,95])])
    rows.append(row)
with (d.parent/(d.name+'-capture.csv')).open('w',encoding='utf-8',newline='') as handle:
    writer=csv.writer(handle)
    writer.writerow(['frame','process_log','spp','shutter_samples','seconds']+
                    ([] if args.logs_only else ['p05','p50','p95']))
    writer.writerows(rows)
times=np.asarray([r[4] for r in rows])
summary=dict(**profile,
    frames=len(rows),measured_frame_time_seconds=round(float(times.sum()),2),
    median_seconds=round(float(np.median(times)),3),max_seconds=round(float(times.max()),3),
    time_samples=sorted(set(r[3] for r in rows)),alerts=alerts)
(d.parent/(d.name+'-capture.json')).write_text(json.dumps(summary,indent=2),encoding='utf-8')
print(json.dumps(summary,ensure_ascii=False))
if alerts:raise ValueError('Review the capture log alerts')
