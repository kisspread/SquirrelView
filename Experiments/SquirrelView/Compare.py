"""Compare independently rendered frames. Reads finished pictures only for review."""
from pathlib import Path
import argparse
import csv
import cv2
import numpy as np

p=argparse.ArgumentParser(description=__doc__)
p.add_argument("take", type=Path)
p.add_argument("--source", type=Path, default=Path("../squirrel-view-opus-5-6/build/frames"))
p.add_argument("--check", type=Path, default=Path(__file__).resolve().parents[2]/"Saved/Experiments/SquirrelView/CyclesCheck")
p.add_argument("--ids",default="75,140,315,525,600,852")
p.add_argument("--label",default="UE 5.8")
p.add_argument("--width",type=int,default=544)
p.add_argument("--out", type=Path)
a=p.parse_args()
ids=[int(i) for i in a.ids.split(",")]
out=a.out or a.take/"Comparison.jpg"
rows=[]
report=[]
for i in ids:
    name=f'p{i:04d}.png'
    f=a.source/name
    if not f.is_file():f=a.check/name
    images=[cv2.imread(str(q)) for q in [f,a.take/name]]
    if any(x is None for x in images): raise ValueError(f'Pair missing for {name}')
    labels=['Cycles',a.label]
    tiles=[]
    row=[i]
    for pic, label in zip(images,labels):
        h=a.width*9//16
        small=cv2.resize(pic,(a.width,h),interpolation=cv2.INTER_AREA)
        tile=np.full((h+28,a.width+2,3),(25,22,18),np.uint8)
        tile[27:-1,:-2]=small
        cv2.putText(tile,f'{label}     {i//30:02d}s {i%30:02d}f',(10,19),cv2.FONT_HERSHEY_DUPLEX,.52,(222,230,234),1,cv2.LINE_AA)
        tiles.append(tile)
        y=cv2.cvtColor(pic,cv2.COLOR_BGR2GRAY)
        row.extend([*pic.mean(axis=(0,1))[::-1],np.std(y),np.mean(y<=2),np.mean(y>=253)])
    # Large-scale agreement in scene layout and exposure. Fine detail should differ.
    thumb=[cv2.resize(cv2.cvtColor(im,cv2.COLOR_BGR2GRAY),(96,54),interpolation=cv2.INTER_AREA) for im in images]
    row.append(np.corrcoef(*(x.ravel() for x in thumb))[0,1])
    report.append([i]+[round(float(v),5) for v in row[1:]])
    rows.append(np.hstack(tiles))
assert cv2.imwrite(str(out),np.vstack(rows),[cv2.IMWRITE_JPEG_QUALITY,95])
with out.with_suffix('.csv').open('w',newline='',encoding='utf-8') as handle:
    writer=csv.writer(handle)
    writer.writerow(['frame']+[f'{s}_{q}' for s in ['cycles','ue'] for q in ['R','G','B','sigma','blacks','whites']]+['luma_corr'])
    writer.writerows(report)
print(out)
for r in report:print(r)
