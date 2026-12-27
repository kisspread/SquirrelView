"""Prepare a local comparison *after* UE rendering, never as UE render input."""
from pathlib import Path
import argparse
import cv2
import shutil

here=Path(__file__).resolve().parent
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--out',type=Path,default=here.parents[1]/'Saved/Experiments/SquirrelView')
parser.add_argument('--reference',type=Path,default=Path("../squirrel-view-opus-5-6/build/frames"))
args=parser.parse_args()
d=args.out/'Comparison'
d.mkdir(parents=True,exist_ok=True)
file=args.out/'SquirrelView_UE.mp4'
movie=cv2.VideoCapture(str(file))
assert movie.isOpened() and int(movie.get(cv2.CAP_PROP_FRAME_COUNT))==900
def write(im,name):
    assert im is not None and cv2.imwrite(str(d/name),im,[cv2.IMWRITE_JPEG_QUALITY,97])
chapters=(45,75,115,249,315,490,525,600,682,838)
for frame in sorted((*chapters,*range(568,598))):
    name=f'p{frame:04d}.png'
    reference=args.reference/name
    if not reference.is_file():reference=args.out/'CyclesCheck'/name
    assert reference.is_file(),reference
    if int(movie.get(cv2.CAP_PROP_POS_FRAMES))!=frame:
        movie.set(cv2.CAP_PROP_POS_FRAMES,frame)
    ok,im=movie.read()
    assert ok and int(movie.get(cv2.CAP_PROP_POS_FRAMES))==frame+1
    write(cv2.imread(str(reference)),f'cycles{frame}.jpg')
    write(im,f'ue{frame}.jpg')
    if frame in chapters:
        write(cv2.resize(im,(320,180),interpolation=cv2.INTER_AREA),f'thumb{frame}.jpg')
movie.release()
shutil.copyfile(here/'Compare.html',d/'index.html')
print(d/'index.html')
