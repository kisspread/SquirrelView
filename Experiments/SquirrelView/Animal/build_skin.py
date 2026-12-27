"""Palm and fingertip micro-structure in UE, driven by original rest-space cm."""
import sys
from pathlib import Path
import unreal as u
sys.path.insert(0,str(Path(__file__).resolve().parent))
from reset_graph import clear

ROOT='/Game/Experiments/SquirrelView'
ED=u.EditorAssetLibrary
GRAPH=u.MaterialEditingLibrary
PROP=u.MaterialProperty
CODE=r"""
float3 p = float3(RestXY.xy, RestZ.x) * 15.0;
float3 ip=floor(p);
float3 fp=frac(p);
float f1=10, f2=10;
float3 closest=0, runner=0;
[unroll] for(int k=0;k<27;k++)
{
    float3 cell=float3((k%3)-1,((k/3)%3)-1,(k/9)-1);
    float3 q=frac((cell+ip+10.34)*float3(.1031,.11369,.13787));
    q+=dot(q,q.yxz+19.19);
    float3 hash=frac((q.xxy+q.yzz)*q.zyx);
    float3 delta=cell+.5+.86*(hash-.5)-fp;
    float dist2=dot(delta,delta);
    if (dist2<f1)
    {
        f2=f1; runner=closest; f1=dist2; closest=delta;
    }
    else if (dist2<f2)
    {
        f2=dist2; runner=delta;
    }
}
float3 axis = runner-closest;
float inverse=rsqrt(max(dot(axis,axis),1.e-7));
float edge=.5*(f2-f1)*inverse;
float pad=smoothstep(.30,.41,Matte);
float bevel=smoothstep(.0,.15,edge);
float3 slope=(axis*inverse)*(1.-bevel)*.37;
float detail=lerp(1.,.57+.49*bevel,pad);
PoreNormal=normalize(float3((slope.xy+slope.z*float2(.29,.73))*pad,1.));
float3 tint=Pigment.rgb*detail;
// UE sends the entire diffuse lobe through the random walk. Match the
// source's partial 12% scatter by scaling the RMS travel distance.
Profile=float3(.12,.042,.024)*sqrt(.12)*pad;
Scatter=tint*float3(.23,.115,.08)*pad;
Hardness=1.-.12*pad;
return tint * lerp(1.,1.07,pad);
"""

def build(live=False):
    name='M_DigitsLive' if live else 'M_Digits'
    path=ROOT+'/'+name
    mat=ED.load_asset(path) if ED.does_asset_exist(path) else u.AssetToolsHelpers.get_asset_tools().create_asset(name,ROOT,u.Material,u.MaterialFactoryNew())
    assert mat
    clear(mat)
    mat.set_editor_properties(dict(shading_model=u.MaterialShadingModel.MSM_SUBSURFACE,
                                    two_sided=True,tangent_space_normal=True))
    def node(kind,**values):
        expr=GRAPH.create_material_expression(mat,getattr(u,'MaterialExpression'+kind),-500,0)
        if values: expr.set_editor_properties(values)
        return expr
    color=node('VertexColor')
    links={'Pigment':(color,''),'Matte':(color,'A'),
           'RestXY':(node('TextureCoordinate',coordinate_index=0),''),
           'RestZ':(node('TextureCoordinate',coordinate_index=1),'')}
    pins=[]
    for key in links:
        pin=u.CustomInput()
        pin.set_editor_property('input_name',key)
        pins.append(pin)
    ty=u.CustomMaterialOutputType
    outputs=[]
    for key in ('PoreNormal','Profile','Scatter','Hardness'):
        pin=u.CustomOutput()
        pin.set_editor_properties(dict(output_name=key,output_type=ty.CMOT_FLOAT1 if key=='Hardness' else ty.CMOT_FLOAT3))
        outputs.append(pin)
    shader=node('Custom',code=CODE,description='Skin cells and keratin',inputs=pins,
                additional_outputs=outputs,output_type=ty.CMOT_FLOAT3)
    for key,(expr,ch) in links.items():
        assert GRAPH.connect_material_expressions(expr,ch,shader,key)
    connected=GRAPH.get_inputs_for_material_expression(mat,shader)
    if len(connected)!=len(links) or any(expr is None for expr in connected):
        raise RuntimeError(f'{name} incomplete skin graph')
    for key,prop in (('',PROP.MP_BASE_COLOR),('PoreNormal',PROP.MP_NORMAL),
                     ('Scatter',PROP.MP_SUBSURFACE_COLOR),('Hardness',PROP.MP_OPACITY)):
        if live and key=='PoreNormal':
            continue
        assert GRAPH.connect_material_property(shader,key,prop)
    if live:
        # Only skin uses the softer highlight. Preserve the keratin response
        # on the claw tips and the original M_Digits reference material.
        pad_input=u.CustomInput()
        pad_input.set_editor_property('input_name','Matte')
        pad=node('Custom',code='return smoothstep(.30,.41,Matte);',description='Palm mask',
                 inputs=[pad_input],output_type=ty.CMOT_FLOAT1)
        assert GRAPH.connect_material_expressions(color,'A',pad,'Matte')
        spec=node('LinearInterpolate',const_a=.445,const_b=.375)
        rough=node('LinearInterpolate',const_b=.505)
        assert GRAPH.connect_material_expressions(color,'A',rough,'A')
        for slot,target in ((PROP.MP_ROUGHNESS,rough),(PROP.MP_SPECULAR,spec)):
            assert GRAPH.connect_material_expressions(pad,'',target,'Alpha')
            assert GRAPH.connect_material_property(target,'',slot)
    else:
        assert GRAPH.connect_material_property(color,'A',PROP.MP_ROUGHNESS)
        assert GRAPH.connect_material_property(node('Constant',r=.445),'',PROP.MP_SPECULAR)
    if live:
        from live_nodes import animate
        animate(mat, shader)
    else:
        medium=node('SubsurfaceMediumMaterialOutput')
        names=GRAPH.get_material_expression_input_names(medium)
        assert GRAPH.connect_material_expressions(shader,'Profile',medium,names[0])
    GRAPH.layout_material_expressions(mat)
    errors=GRAPH.recompile_material(mat)
    if errors: raise RuntimeError(str(list(errors)))
    assert ED.save_loaded_asset(mat,False)
    u.log('SQUIRREL_SKIN_READY '+path)

if __name__=='__main__':
    build()
