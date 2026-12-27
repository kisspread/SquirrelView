"""Optional A/B look for the acorn. Use only in a UE editor process.

-SeedFinishBuildOnly compiles the candidate master without touching any instances.
-SeedFinishOn binds the candidate to the two existing acorn instances.
-SeedFinishOff restores the original M_SV_Seed parent.
"""
import unreal as ue
import sys
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animal"))
from reset_graph import clear as clear_graph

DEST = '/Game/Experiments/SquirrelView/Forest/'
BASE = 'M_SV_Seed'
CANDIDATE = 'M_SV_SeedFinish'
ED = ue.EditorAssetLibrary
GRAPH = ue.MaterialEditingLibrary


# LocalPosition is in centimetres for both the instanced cache and the moving nut.
# A 3D field evaluated in local space follows the shell without a UV wrap seam.
# Differentiate the interpolant analytically. Screen derivatives are not available
# to all ray hit shaders. Pole fade matches the lathed, millimetre-scale profile.
SEED_DETAIL = r"""
float isNut = saturate(Polish);
float3 rate = lerp(float3(15,15,15),float3(9,9,.60),isNut);
float3 p = SeedPoint.xyz * rate + float3(7.063,16.71,-4.325);
float field = 0.0;
float3 gradient = float3(0,0,0);
float weight = .68;
float freq = 1.0;
[unroll] for (int oct = 0; oct < 3; ++oct)
{
    float3 base = floor(p);
    float3 f = frac(p);
    float3 t = f*f*(3.0-2.0*f);
    float3 dt = 6.0*f*(1.0-f);
    [unroll] for (int j = 0; j < 8; ++j)
    {
        float3 bit = float3(j&1,(j>>1)&1,(j>>2)&1);
        float3 seed = frac((base+bit)*float3(.1603,.1379,.1147));
        seed += dot(seed,seed.yzx+17.89);
        float h = frac((seed.x+seed.z)*seed.y) - .5;
        float3 coeff = lerp(1.0-t,t,bit);
        float3 dc = (2.0*bit-1.0)*dt;
        field += h * weight * coeff.x * coeff.y * coeff.z;
        gradient += (h*weight*freq)*dc*coeff.yzx*coeff.zxy;
    }
    p = 2.03*p + float3(11.234,-5.375,7.539);
    freq *= 2.03;
    weight *= .51;
}
float radius = length(SeedPoint.xy);
float2 around = float2(SeedPoint.y,-SeedPoint.x) / max(radius,.001);
float dhdu = dot(gradient.xy,around);
float dhdv = gradient.z * lerp(-1.0, .06667, isNut);
float bump = lerp(.24,.0648,isNut) * smoothstep(.03,.22,radius) * MicroRelief;
ShellNormal = normalize(float3(-bump*dhdu,-bump*dhdv,1.0));
ShellRough = clamp(Matte + .14*Fleck*isNut + .024*field, .12, .98);
float3 tint = Pigment.rgb * Pigment.rgb;
float luma = dot(tint,float3(.2126,.7152,.0722));
float3 richer = lerp(luma.xxx, tint, 1.075) * float3(1.035,.956,.855);
tint = lerp(tint*.95, richer, isNut);
return max(0., tint * Strength * (1.0 + field*lerp(.32,.17,isNut)));
"""


def load(label):
    obj = ED.load_asset(DEST+label)
    if not obj: raise RuntimeError('Missing '+DEST+label)
    return obj


def save(obj):
    if not ED.save_loaded_asset(obj,False):
        raise RuntimeError('Could not save '+obj.get_path_name())


def make_candidate():
    mat = (load(CANDIDATE) if ED.does_asset_exist(DEST+CANDIDATE) else
           ue.AssetToolsHelpers.get_asset_tools().create_asset(CANDIDATE,DEST[:-1],ue.Material,ue.MaterialFactoryNew()))
    if not isinstance(mat,ue.Material): raise TypeError(CANDIDATE)
    clear_graph(mat)
    mat.set_editor_properties(dict(shading_model=ue.MaterialShadingModel.MSM_CLEAR_COAT,
                                   use_material_attributes=True,two_sided=True,tangent_space_normal=True))

    def node(kind,**props):
        n = GRAPH.create_material_expression(mat,getattr(ue,'MaterialExpression'+kind),-500,0)
        if props: n.set_editor_properties(props)
        return n

    def scalar(key,val):
        return node('ScalarParameter',parameter_name=key,default_value=float(val))

    def connect(source,channel,target,pin):
        if not GRAPH.connect_material_expressions(source,channel,target,pin):
            raise RuntimeError(f'Failed to connect {source.get_name()}.{channel} to {pin}')

    pigment = node('VertexColor')
    polish = scalar('Polish',1)
    links = {'Pigment':(pigment,''),'Fleck':(pigment,'A'),
             'SeedPoint':(node('LocalPosition'),''),
             'Polish':(polish,''),'Strength':(scalar('Gain',1),''),
             'Matte':(scalar('Roughness',.2),''),'MicroRelief':(scalar('MicroRelief',1),'')}
    ty = ue.CustomMaterialOutputType
    inputs = []
    for label in links:
        pin = ue.CustomInput()
        pin.set_editor_property('input_name',label)
        inputs.append(pin)
    outputs = []
    for label,dim in (('ShellRough',ty.CMOT_FLOAT1),('ShellNormal',ty.CMOT_FLOAT3)):
        pin = ue.CustomOutput()
        pin.set_editor_properties(dict(output_name=label,output_type=dim))
        outputs.append(pin)
    shell = node('Custom',description='Acorn fibres and scaly cup',code=SEED_DETAIL,
                 inputs=inputs,output_type=ty.CMOT_FLOAT3,additional_outputs=outputs)
    for label,(expr,ch) in links.items(): connect(expr,ch,shell,label)
    coat = node('Multiply')
    connect(polish,'',coat,'A')
    connect(scalar('CoatWeight',.25),'',coat,'B')
    # MP_CustomData0/1 are hidden from some Python bindings. MakeMaterialAttributes
    # exposes both clear-coat inputs as normal, named graph sockets.
    attrs = node('MakeMaterialAttributes')
    sockets = {name.replace(' ','').lower():name for name in GRAPH.get_material_expression_input_names(attrs)}
    for name,src,channel in (
        ('BaseColor',shell,''),('Normal',shell,'ShellNormal'),('Roughness',shell,'ShellRough'),
        ('Specular',scalar('Specular',.55),''),('ClearCoat',coat,''),
        ('ClearCoatRoughness',scalar('CoatRoughness',.12),'')):
        connect(src,channel,attrs,sockets[name.lower()])
    if not GRAPH.connect_material_property(attrs,'',ue.MaterialProperty.MP_MATERIAL_ATTRIBUTES):
        raise RuntimeError('Could not connect material attributes')
    GRAPH.layout_material_expressions(mat)
    for usage in (ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES,ue.MaterialUsage.MATUSAGE_NANITE):
        GRAPH.set_base_material_usage(mat,usage,True)
    errors = GRAPH.recompile_material(mat)
    if errors: raise RuntimeError('Seed material compile failed '+str(list(errors)))
    save(mat)
    return mat


def switch(enabled):
    """Retain the four shared scalar values when swapping parents."""
    original = load(BASE)
    target = make_candidate() if enabled else original
    parts = [load('MI_Nut'),load('MI_Cup')]
    previous = [(mi,mi.get_editor_property('parent'),
                 {key:GRAPH.get_material_instance_scalar_parameter_value(mi,key)
                  for key in ('Polish','Specular','Roughness','Gain')}) for mi in parts]
    if any(parent.get_name() not in (BASE,CANDIDATE) for mi,parent,values in previous):
        raise RuntimeError('An acorn instance has a different parent. Preserve the manual edit.')
    def reparent(mi,parent,values):
        GRAPH.set_material_instance_parent(mi,parent)
        for name,value in values.items():
            GRAPH.set_material_instance_scalar_parameter_value(mi,name,value)
        GRAPH.update_material_instance(mi)
        assert mi.get_editor_property('parent') == parent
        for name,value in values.items():
            assert abs(GRAPH.get_material_instance_scalar_parameter_value(mi,name)-value)<1.e-5
    try:
        for mi,old,values in previous: reparent(mi,target,values)
        for mi in parts: save(mi)
    except Exception:
        for mi,old,values in previous:
            reparent(mi,old,values)
            save(mi)
        raise
    ue.log('SQUIRREL_SEED_READY '+target.get_name())


if __name__=='__main__':
    cmd = ue.SystemLibrary.get_command_line()
    options = [q for q in ('-SeedFinishBuildOnly','-SeedFinishOn','-SeedFinishOff') if q in cmd]
    if len(options) != 1:
        raise ValueError('Select -SeedFinishBuildOnly, -SeedFinishOn or -SeedFinishOff')
    if options[0] == '-SeedFinishBuildOnly':
        make_candidate()
        ue.log('SQUIRREL_SEED_READY Candidate')
    else:
        switch(options[0]=='-SeedFinishOn')
