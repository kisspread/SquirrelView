"""Decode the delivered film, audit timing and brightness, and make a review sheet."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import cv2
import numpy as np

BASE=Path(__file__).resolve().parent
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('movie',type=Path)
parser.add_argument('--first',type=int,default=0)
parser.add_argument('--last',type=int,default=899)
args=parser.parse_args()
file=args.movie
expected=args.last-args.first+1
streams=json.loads(subprocess.check_output(['ffprobe','-v','error','-show_streams','-of','json',str(file)]))['streams']
video,=[x for x in streams if x['codec_type']=='video']
audio,=[x for x in streams if x['codec_type']=='audio']
assert (video['width'],video['height'],video['r_frame_rate'],int(video['nb_frames']))==(1920,1080,'30/1',expected)
assert abs(float(video['duration'])-expected/30)<.001
assert int(audio['sample_rate'])==48000 and int(audio['channels'])==2
assert abs(float(audio['duration'])-expected/30)<.002
pcm=np.frombuffer(subprocess.check_output(['ffmpeg','-v','error','-i',str(file),'-map','0:a','-f','f32le','-']),'<f4').reshape(-1,2)
assert len(pcm)>=expected*1600 and np.isfinite(pcm).all()
if expected>120:
    assert min(np.std(pcm,axis=0))>.001
with (BASE/'Optics/camera.csv').open(encoding='ascii',newline='') as f:
    lids=[float(row['lid']) for row in csv.DictReader(f)]
checkpoints=[45,75,115,140,188,249,280,315,334,409,460,490,525,576,600,665,682,725,838,866]
if expected<900:
    checkpoints=np.linspace(args.first,args.last,min(12,expected)).astype(int).tolist()
thumbs=[]
cap=cv2.VideoCapture(str(file))
records=[]
suspects=[]
previous=None
while True:
    ok,picture=cap.read()
    if not ok: break
    i=args.first+len(records)
    reduced=cv2.resize(picture,(384,216),interpolation=cv2.INTER_AREA)
    light=cv2.cvtColor(reduced,cv2.COLOR_BGR2GRAY)
    delta=None if previous is None else float(cv2.absdiff(reduced,previous).mean())
    if lids[i]<.90 and (light.mean()<4 or light.mean()>249 or delta==0.):
        suspects.append(i)
    previous=reduced
    energy=pcm[len(records)*1600:(len(records)+1)*1600]
    records.append([i,round(i/30,4),round(lids[i],4),round(float(light.mean()),3),
                    round(float(light.std()),3),round(float(np.mean(light<3)),5),
                    round(float(np.mean(light>252)),5),None if delta is None else round(delta,3),
                    round(float(np.sqrt(np.mean(energy*energy))),6)])
    if i in checkpoints:
        box=np.full((248,388,3),(23,24,24),np.uint8)
        box[3:219,2:386]=reduced
        cv2.putText(box,f'{i//30:02d}s {i%30:02d}f',(12,240),cv2.FONT_HERSHEY_DUPLEX,.50,(207,220,222),1,cv2.LINE_AA)
        thumbs.append(box)
cap.release()
assert len(records)==expected, (len(records),expected)
with file.with_suffix('.csv').open('w',newline='',encoding='utf-8') as f:
    report=csv.writer(f)
    report.writerow(['frame','timeline_s','lid','luma','contrast','shadow_ratio','highlight_ratio','abs_delta','stereo_rms'])
    report.writerows(records)
n=min(4,len(thumbs))
while len(thumbs)%n: thumbs.append(np.full_like(thumbs[0],(23,24,24)))
sheet=np.vstack([np.hstack(thumbs[i:i+n]) for i in range(0,len(thumbs),n)])
assert cv2.imwrite(str(file.with_suffix('.jpg')),sheet,[cv2.IMWRITE_JPEG_QUALITY,95])
print(f'Inspected {expected} frames. {video["codec_name"]} {video["width"]}x{video["height"]} at {video["r_frame_rate"]} fps. '
      f'Audio {audio["duration"]} seconds, peak {np.abs(pcm).max():.3f}. Open-eye checks: {suspects}')
if suspects:
    raise ValueError(f'Inspect black, white or repeated frames {suspects}')
