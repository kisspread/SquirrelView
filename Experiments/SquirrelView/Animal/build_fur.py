"""Create the two-sided transmission and native Hair materials for the UE take.

Run inside Unreal Python after BuildLook.py. A separate asset is used for each
BSDF so test shots can switch materials without changing the capture timing.
"""
import sys
from pathlib import Path
import unreal as u
sys.path.insert(0, str(Path(__file__).resolve().parent))
from reset_graph import clear

ROOT = '/Game/Experiments/SquirrelView'
LIB = u.EditorAssetLibrary
GRAPH = u.MaterialEditingLibrary
MP = u.MaterialProperty


def build(hair, live=False):
    name = 'M_FurLive' if live else ('M_FurHair' if hair else 'M_FurTrans')
    path = ROOT + '/' + name
    mat = (LIB.load_asset(path) if LIB.does_asset_exist(path)
           else u.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, u.Material, u.MaterialFactoryNew()))
    if not isinstance(mat, u.Material):
        raise TypeError(path)
    clear(mat)
    model = u.MaterialShadingModel
    mat.set_editor_properties(dict(two_sided=True, tangent_space_normal=True,
                                   shading_model=model.MSM_HAIR if hair else model.MSM_TWO_SIDED_FOLIAGE))

    def node(kind, **attrs):
        expr = GRAPH.create_material_expression(mat, getattr(u, 'MaterialExpression'+kind), -700, 0)
        if attrs:
            expr.set_editor_properties(attrs)
        return expr

    def scalar(key, value):
        return node('ScalarParameter', parameter_name=key, default_value=value)

    def link(expr, target, pin='', output=''):
        if not GRAPH.connect_material_expressions(expr, output, target, pin):
            raise ValueError(f'{expr.get_name()} -> {target.get_name()}.{pin}')

    def prop(expr, output):
        if not GRAPH.connect_material_property(expr, '', output):
            raise ValueError(f'{expr.get_name()} -> {output}')

    def mul(left, right, left_channel=''):
        product = node('Multiply')
        link(left, product, 'A', left_channel)
        link(right, product, 'B')
        return product

    pigment = node('VertexColor')
    base = mul(pigment, scalar('PigmentScale', .92 if live else (1.62 if hair else 1.07)))
    rough = mul(pigment, scalar('RoughnessScale', 1.53 if live else 1.), 'A')
    # The path tracer uses F0 = 0.08 * Specular. Source coat IOR is 1.36.
    glint = scalar('Specular', ((1.36-1)/(1.36+1))**2/.08 if hair else (.17 if live else .42))
    if live:
        # Only the pale underside reaches these green and blue levels. Adjust
        # reflected light there, keeping the original pigment for transmission.
        pin = u.CustomInput()
        pin.set_editor_property('input_name', 'Coat')
        pale = node('Custom', code='return smoothstep(.045,.14,Coat.b)*smoothstep(.10,.22,Coat.g);',
                    description='Cream underside', inputs=[pin], output_type=u.CustomMaterialOutputType.CMOT_FLOAT1)
        link(pigment, pale, 'Coat')

        def underside(value, label, factor):
            scale = node('LinearInterpolate', const_a=1.)
            link(scalar(label, factor), scale, 'B')
            link(pale, scale, 'Alpha')
            return mul(value, scale)

        base = underside(base, 'CreamGain', .82)
        glint = underside(glint, 'CreamSpecular', .78)
        rough = underside(rough, 'CreamRoughness', 1.10)
    prop(base, MP.MP_BASE_COLOR)
    prop(rough, MP.MP_ROUGHNESS)
    prop(glint, MP.MP_SPECULAR)
    if hair:
        # The Hair model interprets Normal as the direction of the shaft.
        # FSquirrelAnimal places the shaft along the vertex normal for Hair,
        # matching the path tracer's WorldSmoothNormal convention on cards.
        direction = node('Constant3Vector', constant=u.LinearColor(0., 0., 1., 1.))
        prop(direction, MP.MP_NORMAL)
        # PathTracingHair.ush maps scatter to azimuthal roughness as 1 - .9*x.
        prop(scalar('Scatter', (1.-.48)/.9), MP.MP_METALLIC)
        backlit = getattr(MP, 'MP_CUSTOM_DATA_0', None) or getattr(MP, 'MP_CUSTOM_DATA0', None)
        if backlit is not None:
            prop(scalar('Backlit', 1.), backlit)
    else:
        through = node('SquareRoot')
        link(pigment, through)
        tint = node('VectorParameter', parameter_name='ThroughTint',
                    default_value=u.LinearColor(1.18, .89, .55, 1.))
        transmitted = mul(mul(through, tint), scalar('Transmission', .40 if live else .72))
        bounded = node('Saturate')
        link(transmitted, bounded)
        prop(bounded, MP.MP_SUBSURFACE_COLOR)
    if live:
        from live_nodes import animate
        animate(mat)
    GRAPH.layout_material_expressions(mat)
    errors=GRAPH.recompile_material(mat)
    if errors: raise RuntimeError(str(list(errors)))
    if not LIB.save_loaded_asset(mat, only_if_is_dirty=False):
        raise RuntimeError(path)
    u.log('SQUIRREL_FUR_READY '+path)


if __name__ == '__main__':
    build(False)
    build(True)
