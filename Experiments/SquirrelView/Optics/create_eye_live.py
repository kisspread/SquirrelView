"""Run in UE Python. Create a separate live eye material without changing M_Eye."""
from pathlib import Path
import unreal as ue
import sys
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animal"))
from reset_graph import clear as clear_graph


ASSET_PATH = "/Game/Experiments/SquirrelView/Optics"
NAME = "M_EyeLive"
SCALARS = (("HFov", 112.), ("Lid", 0.), ("Warm", .3), ("Wake", 0.), ("Fade", 1.),
           ("LiveMix", 1.), ("SkyStrength", 1.), ("AirStrength", 1.),
           ("SunStrength", 1.), ("GrainStrength", 1.))
CODE = Path(__file__).with_name("eye_live.hlsl").read_text(encoding="utf-8")


def enum_member(enum, name):
    key = name.replace("_", "").lower()
    for member in dir(enum):
        if member.replace("_", "").lower() == key:
            return getattr(enum, member)
    raise ValueError(f"Missing {name} on {enum}")


def build():
    editor = ue.EditorAssetLibrary
    graph = ue.MaterialEditingLibrary
    path = ASSET_PATH + "/" + NAME
    if editor.does_asset_exist(path):
        mat = editor.load_asset(path)
    else:
        if not editor.does_directory_exist(ASSET_PATH):
            editor.make_directory(ASSET_PATH)
        mat = ue.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, ASSET_PATH, ue.Material, ue.MaterialFactoryNew())
    if not mat:
        raise RuntimeError("Cannot create " + path)
    clear_graph(mat)
    mat.set_editor_property("material_domain", ue.MaterialDomain.MD_POST_PROCESS)
    mat.set_editor_property("blendable_location", enum_member(ue.BlendableLocation, "BL_SceneColorAfterTonemapping"))
    nodes = {}
    for index, (name, kind) in enumerate((("Original", "PPI_PostProcessInput0"), ("DepthInput", "PPI_SceneDepth"))):
        tex = graph.create_material_expression(mat, ue.MaterialExpressionSceneTexture, -900, -515+200*index)
        tex.set_editor_property("scene_texture_id", enum_member(ue.SceneTextureId, kind))
        tex.set_editor_property("filtered", index == 0)
        nodes[name] = tex
    for index, (name, value) in enumerate(SCALARS):
        scalar = graph.create_material_expression(mat, ue.MaterialExpressionScalarParameter, -900, -100+155*index)
        scalar.set_editor_properties(dict(parameter_name=name, default_value=value))
        nodes[name] = scalar
    custom = graph.create_material_expression(mat, ue.MaterialExpressionCustom, -350, -140)
    pins = []
    for name in nodes:
        pin = ue.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    custom.set_editor_properties(dict(
        inputs=pins, output_type=ue.CustomMaterialOutputType.CMOT_FLOAT3,
        description="Live eye, 21 mm equisolid, scene depth and atmosphere", code=CODE))
    for name, node in nodes.items():
        if not graph.connect_material_expressions(node, "", custom, name):
            raise RuntimeError("Cannot wire " + name)
    if not graph.connect_material_property(custom, "", ue.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError("Cannot connect emissive output")
    errors = graph.recompile_material(mat)
    if errors:
        raise RuntimeError(str(list(errors)))
    if not editor.save_loaded_asset(mat, only_if_is_dirty=False):
        raise RuntimeError("Cannot save " + path)
    ue.log("SQUIRREL_LIVE_EYE_READY " + path)
    return mat


if __name__ == "__main__":
    build()
