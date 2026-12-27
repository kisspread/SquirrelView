"""Run inside Unreal's editor Python. Rebuilds the dedicated PIE post-process material."""

import unreal as ue
import sys
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animal"))
from reset_graph import clear as clear_graph


ASSET_PATH = "/Game/Experiments/SquirrelView/Optics"
NAME = "M_Eye"
SCALARS = (("HFov", 112.), ("Lid", 0.), ("Warm", .3), ("Wake", 0.), ("Fade", 1.))
# Projection and eyelids adapted from Zambrini's Squirrel View (2026), MIT.
# This version runs after the UE tone mapper in Play. Do not blend it into
# the ungraded offline capture, whose full-resolution finish.py applies it once.
CODE = r"""
#if POST_PROCESS_MATERIAL && !SHADING_PATH_MOBILE
float2 svUV = GetViewportUV(Parameters);
float2 svAspect = float2(1.0, 9.0 / 16.0);
float2 svRadius = (svUV - 0.5) * svAspect;
float2 svS = svRadius * (36.0 / 42.0);
float svS2 = dot(svS, svS);
// Equisolid r = 2 f sin(theta / 2). Recover tan(theta) for SceneColor.
float svScale = sqrt(max(0.0, 1.0 - svS2)) /
    (max(0.001, 1.0 - 2.0 * svS2) * tan(radians(clamp(HFov, 1.0, 179.0)) * 0.5));
float2 svP = svS * svScale / svAspect;
const int svScene = PPI_PostProcessInput0;
float2 svTex = ClampSceneTextureUV(ViewportUVToSceneTextureUV(0.5 + svP, svScene), svScene);
float3 svRGB = SceneTextureLookup(svTex, svScene, true).rgb;
[branch]
if (Wake > 0.5)
{
    float2 svBlur = Wake * svScale * (36.0 / 42.0) / float2(1920.0, 1080.0);
    [unroll]
    for (int svTap = 0; svTap < 24; ++svTap)
    {
        float svA = svTap * 2.39996323;
        float2 svOff = float2(cos(svA), sin(svA)) * sqrt((svTap + 0.5) / 24.0);
        float2 svUVTap = ViewportUVToSceneTextureUV(0.5 + svP + svBlur * svOff, svScene);
        svRGB += SceneTextureLookup(ClampSceneTextureUV(svUVTap, svScene), svScene, true).rgb;
    }
    svRGB *= 1.0 / 25.0;
}
else
{
    float2 svRed = ViewportUVToSceneTextureUV(0.5 + svP * 0.99945, svScene);
    float2 svBlue = ViewportUVToSceneTextureUV(0.5 + svP * 1.00055, svScene);
    svRGB.r = SceneTextureLookup(ClampSceneTextureUV(svRed, svScene), svScene, true).r;
    svRGB.b = SceneTextureLookup(ClampSceneTextureUV(svBlue, svScene), svScene, true).b;
}
float svK = saturate(Lid);
float svOpen = pow(saturate(1.0 - svK), 0.85);
float svMid = 0.5 + 0.17 * svK;
float svEdge = 105.0 / 1080.0;
float svX = svUV.x * 2.0 - 1.0;
float svH = lerp(-svEdge, 0.8, svOpen) * (1.0 - 0.3 * svX * svX * svOpen);
float svTop = svMid - svH * 1.06;
float svBottom = svMid + svH * 0.86;
float svMask = smoothstep(svTop - svEdge, svTop + svEdge, svUV.y) *
               (1.0 - smoothstep(svBottom - svEdge, svBottom + svEdge, svUV.y));
float3 svLids = float3(0.100, 0.016, 0.0001) * pow(saturate(Warm), 1.35);
float svVig = 1.0 - 0.15 * pow(smoothstep(0.35, 1.12, 2.0 * length(svRadius) / length(svAspect)), 1.2);
return lerp(svLids, svRGB, pow(saturate(svMask), 1.5)) * (svVig * saturate(Fade));
#else
return Original.rgb;
#endif
"""


def enum_member(enum, name):
    # UE's Python name generation differs for acronyms across releases.
    key = name.replace("_", "").lower()
    for member in dir(enum):
        if member.replace("_", "").lower() == key:
            return getattr(enum, member)
    raise ValueError("Cannot find %s in %s" % (name, enum))


def build():
    editor = ue.EditorAssetLibrary
    graph = ue.MaterialEditingLibrary
    path = ASSET_PATH + "/" + NAME
    if editor.does_asset_exist(path):
        mat = ue.load_asset(path)
    else:
        editor.make_directory(ASSET_PATH)
        mat = ue.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, ASSET_PATH, ue.Material, ue.MaterialFactoryNew())
    if not mat:
        raise RuntimeError("Cannot create " + path)
    clear_graph(mat)
    mat.set_editor_property("material_domain", ue.MaterialDomain.MD_POST_PROCESS)
    mat.set_editor_property("blendable_location", enum_member(ue.BlendableLocation, "BL_SceneColorAfterTonemapping"))
    scene = graph.create_material_expression(mat, ue.MaterialExpressionSceneTexture, -850, -340)
    scene.set_editor_property("scene_texture_id", enum_member(ue.SceneTextureId, "PPI_PostProcessInput0"))
    scene.set_editor_property("filtered", True)
    nodes = {"Original": scene}
    for index, (name, value) in enumerate(SCALARS):
        scalar = graph.create_material_expression(mat, ue.MaterialExpressionScalarParameter,
                                                  -850, -135 + 170 * index)
        scalar.set_editor_properties(dict(parameter_name=name, default_value=value))
        nodes[name] = scalar
    custom = graph.create_material_expression(mat, ue.MaterialExpressionCustom, -350, -100)
    pins = []
    for name in nodes:
        pin = ue.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    custom.set_editor_properties(dict(
        inputs=pins, output_type=ue.CustomMaterialOutputType.CMOT_FLOAT3,
        description="Squirrel eye, 21 mm equisolid", code=CODE))
    for name, node in nodes.items():
        if not graph.connect_material_expressions(node, "", custom, name):
            raise RuntimeError("Cannot connect " + name)
    if not graph.connect_material_property(custom, "", ue.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError("Cannot connect emissive output")
    errors=graph.recompile_material(mat)
    if errors: raise RuntimeError(str(list(errors)))
    if not editor.save_loaded_asset(mat, only_if_is_dirty=False):
        raise RuntimeError("Cannot save " + path)
    ue.log("SQUIRREL_EYE_READY " + path)
    return mat


if __name__ == "__main__":
    build()
