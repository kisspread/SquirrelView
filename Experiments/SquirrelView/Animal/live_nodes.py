"""GPU pose samples for UE local vertex factories.

Each vertex addresses one fixed column and three rows of the render target.
Rows contain world-space displacement, its history and a world-space normal.
The previous-frame switch gives TSR the full deformation velocity, including
joint rotations and strand movement relative to each wrist component.
"""
import unreal as u

G = u.MaterialEditingLibrary
P = u.MaterialProperty


def animate(mat, pad=None):
    def node(kind, **attrs):
        obj = G.create_material_expression(mat, getattr(u, 'MaterialExpression'+kind), -1900, -720)
        if attrs:
            obj.set_editor_properties(attrs)
        return obj

    def link(value, target, pin='', channel=''):
        if not G.connect_material_expressions(value, channel, target, pin):
            raise RuntimeError(f'{value.get_name()} {channel} to {target.get_name()} {pin}')

    def custom(name, code, links):
        inputs = []
        for key in links:
            field = u.CustomInput()
            field.set_editor_property('input_name', key)
            inputs.append(field)
        expr = node('Custom', code=code, description=name, inputs=inputs,
                    output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
        for key, item in links.items():
            if isinstance(item, tuple):
                link(item[0], expr, key, item[1])
            else:
                link(item, expr, key)
        return expr

    # The editor only needs a default Texture2D object. A transient linear
    # RGBA32F render target replaces it at runtime before mesh registration.
    placeholder = u.EditorAssetLibrary.load_asset('/Engine/EngineResources/DefaultTexture')
    assert placeholder
    texture = node('TextureObjectParameter', parameter_name='PoseAtlas', texture=placeholder,
                   sampler_type=u.MaterialSamplerType.SAMPLERTYPE_COLOR)
    address = node('TextureCoordinate', coordinate_index=2)

    def fetch(title, row):
        shader = (f'int2 xy = int2(round(Addr.xy)); xy.y=3*xy.y+{row}; '
                  'return Texels.Load(int3(xy,0)).xyz;')
        return custom(title, shader, {'Addr': address, 'Texels': texture})

    motion = node('PreviousFrameSwitch')
    current, previous = G.get_material_expression_input_names(motion)
    link(fetch('Pose displacement', 0), motion, current)
    link(fetch('Previous displacement', 1), motion, previous)
    assert G.connect_material_property(motion, '', P.MP_WORLD_POSITION_OFFSET)
    # Do this lookup at the vertices, before the rasterizer interpolates the
    # address across a triangle. Interpolating the address would mix strands.
    vertex = node('VertexInterpolator')
    link(fetch('Posed normal', 2), vertex, 'VS')
    mat.set_editor_property('tangent_space_normal', False)
    if pad is None:
        normal = node('Normalize')
        link(vertex, normal)
    else:
        normal = custom('Cell bevels in the posed claw basis', r"""
float3 n = normalize(PosedNormal.xyz);
float3 axis = abs(n.z) < .85 ? float3(0,0,1) : float3(0,1,0);
float3 t = normalize(cross(axis,n));
return normalize(n*Pores.z+t*Pores.x+cross(n,t)*Pores.y);
""", {'PosedNormal': vertex, 'Pores': (pad, 'PoreNormal')})
    assert G.connect_material_property(normal, '', P.MP_NORMAL)
