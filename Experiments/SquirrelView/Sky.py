"""Bake the original analytic sky as a linear latlong for UE's skylight. No scene geometry."""
import bpy, sys, math
from pathlib import Path
args = sys.argv[sys.argv.index('--') + 1:]
source = Path(args[0])
sys.path.insert(0, str(source / 'src'))
from stage import light
from bl import device
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = device(4, False, 2048, 1024)
light(sun=9.5, sky=.21, col=(1.,.83,.62))
cam = bpy.data.cameras.new('LatLong')
cam.type = 'PANO'
cam.panorama_type = 'EQUIRECTANGULAR'
sc.camera = bpy.data.objects.new('Environment', cam)
sc.collection.objects.link(sc.camera)
# UE long-lat centre is -Y (Blender +Y), with east = +X.
sc.camera.rotation_euler = (math.pi / 2, 0, 0)
sc.render.image_settings.file_format = 'HDR'
sc.render.image_settings.color_mode = 'RGB'
sc.render.filepath = str(Path(args[1]).resolve())
bpy.ops.render.render(write_still=True)
assert Path(sc.render.filepath).stat().st_size > 20000
