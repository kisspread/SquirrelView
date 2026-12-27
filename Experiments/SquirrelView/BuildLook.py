"""Create native UE assets for lighting, camera previews, sound and coat response."""
from pathlib import Path
import sys
import unreal as u
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent / "Animal"))
from reset_graph import clear as clear_graph

base = Path(__file__).resolve().parent
sys.path.insert(0, str(base / 'Optics'))
from create_eye_material import build as make_lens


out = base.parents[1] / 'Saved/Experiments/SquirrelView'
root = "/Game/Experiments/SquirrelView"
ed = u.EditorAssetLibrary
graph = u.MaterialEditingLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
prop = u.MaterialProperty
ed.make_directory(root)

def material(name):
    path = root+'/'+name
    mat = ed.load_asset(path) if ed.does_asset_exist(path) else tools.create_asset(name,root,u.Material,u.MaterialFactoryNew())
    assert mat
    clear_graph(mat)
    mat.set_editor_property('two_sided', True)
    return mat

def node(mat, kind, x, y, **properties):
    expr = graph.create_material_expression(mat,getattr(u, 'MaterialExpression'+kind),x,y)
    if properties:
        expr.set_editor_properties(properties)
    return expr

def save(mat):
    graph.layout_material_expressions(mat)
    errors=graph.recompile_material(mat)
    if errors: raise RuntimeError(str(list(errors)))
    assert ed.save_loaded_asset(mat, only_if_is_dirty=False)

def import_file(path):
    if not ed.does_asset_exist(root+'/'+path.stem):
        task=u.AssetImportTask()
        task.set_editor_properties(dict(automated=True, filename=str(path), destination_path=root, replace_existing=False,save=True))
        tools.import_asset_tasks([task])
    obj = ed.load_asset(root+'/'+path.stem)
    assert obj, str(path)
    return obj

def coat(fuzzy):
    mat = material('M_Fur' if fuzzy else 'M_Skin')
    color = node(mat,'VertexColor',-700,0)
    assert graph.connect_material_property(color,'',prop.MP_BASE_COLOR)
    assert graph.connect_material_property(color,'A',prop.MP_ROUGHNESS)
    specular=node(mat,'Constant',-240,300,r=.32 if fuzzy else .38)
    assert graph.connect_material_property(specular,'',prop.MP_SPECULAR)
    if fuzzy:
        mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_CLOTH)
        fuzz=node(mat,'Multiply',-360,350,const_b=.32)
        assert graph.connect_material_expressions(color,'',fuzz,'A')
        assert graph.connect_material_property(fuzz,'',prop.MP_SUBSURFACE_COLOR)
    save(mat)

def dome(sky):
    mat=material("M_WoodlandDome")
    mat.set_editor_properties(dict(shading_model=u.MaterialShadingModel.MSM_UNLIT,is_sky=True))
    camera=node(mat,'CameraVectorWS',-740,0)
    invert=node(mat,'Multiply',-480,0,const_b=-1.)
    tex=node(mat,'TextureSample',-200,0,texture=sky,sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    assert graph.connect_material_expressions(camera,'',invert,'A')
    assert graph.connect_material_expressions(invert,'',tex,'UVs')
    assert graph.connect_material_property(tex,'',prop.MP_EMISSIVE_COLOR)
    save(mat)

def main():
    make_lens()
    sky=import_file(out/'T_WoodlandSky.hdr')
    assert isinstance(sky,u.TextureCube)
    assert u.SquirrelView.make_sky_portable(sky)
    sky.set_editor_property('max_texture_size',512)
    ed.save_loaded_asset(sky)
    sound=import_file(base/'Optics/Source/build/audio.wav')
    assert isinstance(sound,u.SoundWave)
    coat(False)
    coat(True)
    dome(sky)
    u.log("SQUIRREL_LOOK_READY")

if __name__ == '__main__':
    main()
