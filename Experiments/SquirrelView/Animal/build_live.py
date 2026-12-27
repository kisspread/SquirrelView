"""Run in UE Python to regenerate only the two live GPU deformation materials."""
from pathlib import Path
import sys
import unreal as u

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_skin
import build_fur

if __name__ == '__main__':
    build_skin.build(live=True)
    build_fur.build(hair=False, live=True)
    u.log('SQUIRREL_LIVE_COAT_READY')
