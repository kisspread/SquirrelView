"""Build the native Squirrel View forest materials and instances in the UE editor.

Run prepare_textures.py first with the project Python, then call build() here from
Unreal. Rebuilds only our named assets. Use build(reimport=True) to refresh pixels.
"""
import json
from pathlib import Path
import unreal as u
import sys
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Animal"))
from reset_graph import clear as clear_graph

DEST = '/Game/Experiments/SquirrelView/Forest'
BUILD = Path(__file__).resolve().parents[3]/'Saved/Experiments/SquirrelView/Forest'
LIB = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary
TOOLS = u.AssetToolsHelpers.get_asset_tools()
MP = u.MaterialProperty

# For each name: parent, roughness, specular, diffuse transmission, brightness variation.
SURFACES = {
    'BarkHero': ('Bark',.80,.32,0,.00),
    'BarkTree': ('Bark',.85,.32,0,.17),
    'Leaf':     ('Leaf',.40,.42,.83,.12),
    'Humus':    ('Humus',.88,.25,0,0),
    'Hollow':   ('Fibre',.82,.28,0,0),
    'Bedding':  ('Fibre',.90,.20,0,0),
    'Strand':   ('Thin',.70,.30,.24,.07),
    'Nut':      ('Seed',.21,.60,0,0),
    'Cup':      ('Seed',.85,.20,0,0),
    'Crumb':    ('Soil',.92,.22,0,.70),
    'Moss':     ('Thin',.60,.35,.49,.19),
    'Fern':     ('Thin',.60,.15,.61,.13),
    'Sorrel':   ('Thin',.42,.35,.72,.16),
    'Grass':    ('Thin',.42,.35,.54,.16),
    'Mycap':    ('Thin',.35,.45,.69,.06),
    'Mygill':   ('Thin',.60,.50,.67,.06),
    'Mystem':   ('Thin',.40,.50,.47,.05),
    'Bcap':     ('Thin',.38,.45,.13,.04),
    'Bstem':    ('Thin',.70,.50,.16,.04),
    'Acap':     ('Thin',.22,.50,.22,.03),
    'Agill':    ('Thin',.60,.50,.54,.03),
    'Astem':    ('Thin',.60,.50,.27,.03),
    'Awart':    ('Thin',.80,.50,.20,.03),
}

# Use short custom expressions for the parts of mats.py that vary per pixel.
# All non-leaf RGB bytes are sqrt-encoded before vertex quantisation.
BARK = """
float3 moss = Pigment.rgb * Pigment.rgb;
float grain = 2.0 * FineMask.r;
float coverage = saturate(Growth + (FineMask.g - 0.5) * 0.6 * Growth * (1.0 - Growth));
float3 dry = BarkTint.rgb * grain;
float3 green = moss * (0.52 + 0.96 * FineMask.g);
float3 n = BarkSlope.rgb;
float2 detail = FineSlope.xy * FineWeight;
SurfaceSlope = normalize(float3(n.xy + detail * n.z, max(0.12, n.z)));
SurfaceRough = lerp(Matte, 0.95, coverage);
return lerp(dry, green, coverage) * (1.0 + Scatter * (2.0 * RandValue - 1.0)) * Strength;
"""
LEAF = """
float old = saturate(AgeMask);
float3 tint = Pigment.rgb * 2.0 * LeafTint.rgb;
tint *= Strength * (1.0 + Scatter * (2.0 * RandValue - 1.0));
float back = saturate(-FacingValue);
float3 face = lerp(tint, float3(.26,.27,.19), back * .32);
ThroughTint = tint * float3(1.06,1.02,.86) * lerp(1.0,.39,old) * Through;
SurfaceRough = lerp(Matte, .66, old);
SurfaceSpec = lerp(Glint, .15, old);
return face * lerp(.72,.86,old);
"""
HUMUS = """
float3 farPigment = Pigment.rgb * Pigment.rgb;
return lerp(Earth.rgb * .85, farPigment, Growth) * Strength;
"""
THIN = """
float variation = 1.0 + Scatter * (2.0 * RandValue - 1.0);
float3 tint = Pigment.rgb * Pigment.rgb * Strength * variation;
ThroughTint = tint * float3(1.045,1.0,.90) * Through;
return tint * (1.0 - .32 * Through);
"""
SOIL = """
float dry = pow(saturate(RandValue), 4.0);
float variation = lerp(1.0, 0.3 + 0.9 * RandValue + 2.7 * dry, Scatter);
return Pigment.rgb * Pigment.rgb * Strength * variation;
"""
SEED = """
SurfaceRough = Matte + Polish * 0.14 * Fleck;
return Pigment.rgb * Pigment.rgb * Strength;
"""
FIBRE = """
float grain = clamp(1.0 + 1.45 * (FibreMask.r - .507) + .78 * (Across.g - .505), .42, 1.64);
float2 slope = FibreSlope.xy * 1.6 + AcrossSlope.yx * float2(-1.,1.) * .87;
SurfaceSlope = normalize(float3(slope * Relief, max(.35,FibreSlope.z)));
return Pigment.rgb * Pigment.rgb * Strength * grain;
"""


def save(obj):
    if not LIB.save_loaded_asset(obj,False):
        raise RuntimeError('Unable to save '+obj.get_path_name())


def asset(name, kind, factory):
    path = DEST+'/'+name
    obj = LIB.load_asset(path) if LIB.does_asset_exist(path) else TOOLS.create_asset(name,DEST,kind,factory)
    if not isinstance(obj,kind):
        raise RuntimeError('Unexpected asset type at '+path)
    return obj


def texture(name, reimport):
    stem = 'T_SV_'+name
    path = DEST+'/'+stem
    if LIB.does_asset_exist(path) and not reimport:
        tex = LIB.load_asset(path)
    else:
        source = BUILD/'Textures'/(stem+'.png')
        if not source.is_file(): raise FileNotFoundError(source)
        task = u.AssetImportTask()
        task.set_editor_properties(dict(filename=str(source),destination_path=DEST,
            destination_name=stem, automated=True, replace_existing=True,
            replace_existing_settings=True, save=False, factory=u.TextureFactory()))
        TOOLS.import_asset_tasks([task])
        objs = [o for o in task.get_objects() if isinstance(o,u.Texture2D)]
        if len(objs) != 1 or objs[0].get_name() != stem:
            raise RuntimeError(f'Expected {path}, imported {objs}')
        tex = objs[0]
    comp = u.TextureCompressionSettings
    mode = {'N':comp.TC_NORMALMAP,'C':comp.TC_DEFAULT,'M':comp.TC_MASKS}[name[-1]]
    tex.set_editor_property('compression_settings',mode)
    tex.set_editor_property('srgb',name.endswith('_C'))
    if name.endswith('_N'):
        tex.set_editor_property('flip_green_channel',False)
    save(tex)
    return tex


class Graph:
    def __init__(self, kind, images):
        self.mat = asset('M_SV_'+kind,u.Material,u.MaterialFactoryNew())
        self.images = images
        self.y = -690
        self.params = {}
        clear_graph(self.mat)
        shading = u.MaterialShadingModel
        self.mat.set_editor_properties(dict(two_sided=True,
            shading_model=shading.MSM_TWO_SIDED_FOLIAGE if kind in ('Thin','Leaf') else shading.MSM_DEFAULT_LIT))

    def node(self, cls, **fields):
        expr = EDIT.create_material_expression(self.mat,getattr(u,'MaterialExpression'+cls),-900,self.y)
        self.y += 140
        if fields: expr.set_editor_properties(fields)
        return expr

    def scalar(self, label, default):
        if label not in self.params:
            self.params[label] = self.node('ScalarParameter', parameter_name=label, default_value=float(default))
        return self.params[label]

    def connect(self, name, src, dst, channel=''):
        if not EDIT.connect_material_expressions(src, channel, dst, name):
            raise RuntimeError(f'Cannot wire {src.get_name()}.{channel} to {dst.get_name()}.{name}')

    def output(self, src, prop, channel=''):
        if not EDIT.connect_material_property(src,channel,prop):
            raise RuntimeError(f'Cannot wire {src.get_name()}.{channel} to {prop}')

    def tex(self, key, tiling=None, label=None):
        sampler = {'N':'NORMAL','M':'MASKS','C':'COLOR'}[key[-1]]
        args = dict(texture=self.images[key],
                    sampler_type=getattr(u.MaterialSamplerType,'SAMPLERTYPE_'+sampler))
        if label: args['parameter_name']=label
        expr = self.node('TextureSampleParameter2D' if label else 'TextureSample',**args)
        if tiling:
            uv = self.node('TextureCoordinate',u_tiling=float(tiling[0]),v_tiling=float(tiling[1]))
            self.connect('',uv,expr)
        return expr

    def shader(self, label, code, links, outputs):
        ty = u.CustomMaterialOutputType
        ins,outs = [],[]
        for name in links:
            p = u.CustomInput()
            p.set_editor_property('input_name',name)
            ins.append(p)
        for key,(prop,dim) in outputs.items():
            q = u.CustomOutput()
            q.set_editor_properties(dict(output_name=key,output_type=getattr(ty,'CMOT_FLOAT'+str(dim))))
            outs.append(q)
        expr = self.node('Custom', description='Oak woodland - '+label,
            inputs=ins, additional_outputs=outs,output_type=ty.CMOT_FLOAT3,code=code)
        for name,p in links.items():
            obj,channel = p if isinstance(p,tuple) else (p,'')
            self.connect(name,obj,expr,channel)
        for key,(prop,_) in outputs.items():
            self.output(expr,prop,key)
        self.output(expr,MP.MP_BASE_COLOR)


def master(kind,images):
    g = Graph(kind,images)
    vc = g.node('VertexColor')
    links = dict(Pigment=vc,Strength=g.scalar('Gain',1.0))
    outputs = {}
    code = {'Bark':BARK,'Leaf':LEAF,'Thin':THIN,'Humus':HUMUS,'Fibre':FIBRE,'Seed':SEED,'Soil':SOIL}[kind]
    if kind in ('Bark','Leaf','Thin','Soil'):
        links.update(Scatter=g.scalar('Variation',.1),RandValue=g.node('PerInstanceRandom'))
    if kind in ('Bark','Leaf','Seed'):
        links['Matte'] = g.scalar('Roughness',.7)
        outputs['SurfaceRough'] = (MP.MP_ROUGHNESS,1)
    else:
        g.output(g.scalar('Roughness',.7),MP.MP_ROUGHNESS)
    if kind != 'Leaf':
        g.output(g.scalar('Specular',.3),MP.MP_SPECULAR)
    if kind in ('Leaf','Thin'):
        links['Through'] = g.scalar('Transmission',.55)
        outputs['ThroughTint'] = (MP.MP_SUBSURFACE_COLOR,3)
    if kind == 'Bark':
        links.update(Growth=(vc,'A'),BarkTint=g.tex('Bark_C'),
                     BarkSlope=g.tex('Bark_N',label='Relief'),
                     FineMask=g.tex('Detail_M',(8,16)),FineSlope=g.tex('Detail_N',(8,16)),
                     FineWeight=g.scalar('Grain',.75))
        outputs['SurfaceSlope'] = (MP.MP_NORMAL,3)
    elif kind == 'Leaf':
        links.update(AgeMask=(vc,'A'),Glint=g.scalar('Specular',.42),
                     FacingValue=g.node('TwoSidedSign'),LeafTint=g.tex('Leaf_C'))
        outputs['SurfaceSpec'] = (MP.MP_SPECULAR,1)
        g.output(g.tex('Leaf_N'),MP.MP_NORMAL)
    elif kind == 'Humus':
        links.update(Growth=(vc,'A'),Earth=g.tex('Humus_C'))
        g.output(g.tex('Humus_N'),MP.MP_NORMAL)
    elif kind == 'Fibre':
        links.update(FibreMask=g.tex('Detail_M',(4,5)), Across=g.tex('Detail_M',(2.3,1.9)),
                     FibreSlope=g.tex('Fibre_N',(4,5)), AcrossSlope=g.tex('Fibre_N',(2.3,1.9)),
                     Relief=g.scalar('ReliefScale',1.))
        outputs['SurfaceSlope']=(MP.MP_NORMAL,3)
    elif kind == 'Seed':
        links.update(Polish=g.scalar('Polish',1),Fleck=(vc,'A'))
    g.shader(kind,code,links,outputs)
    EDIT.layout_material_expressions(g.mat)
    for flag in ('MATUSAGE_INSTANCED_STATIC_MESHES','MATUSAGE_NANITE'):
        EDIT.set_base_material_usage(g.mat,getattr(u.MaterialUsage, flag),True)
    errors = EDIT.recompile_material(g.mat)
    if errors: raise RuntimeError(f'{kind} failed shader compilation: {list(errors)}')
    save(g.mat)
    return g.mat


def build(reimport=False):
    LIB.make_directory(DEST)
    keys = ('Bark_C','Bark_N','ForestBark_N','Detail_N','Detail_M','Humus_C',
            'Humus_N','Leaf_C','Leaf_N','Fibre_N')
    images = {k:texture(k,reimport) for k in keys}
    parents = {}
    result = {}
    for label,(kind,rough,spec,trans,variation) in SURFACES.items():
        if kind not in parents:
            parents[kind] = master(kind,images)
        mi = asset('MI_'+label,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew())
        EDIT.set_material_instance_parent(mi,parents[kind])
        params = {'Gain':1.,'Roughness':rough,'Specular':spec}
        if kind in ('Thin','Leaf'): params['Transmission']=trans
        if kind in ('Thin','Leaf','Bark','Soil'): params['Variation']=variation
        if kind == 'Seed': params['Polish']=1 if label=='Nut' else 0
        if kind == 'Bark':
            params['Grain']=.90 if label=='BarkHero' else .24
            img = images['Bark_N' if label=='BarkHero' else 'ForestBark_N']
            EDIT.set_material_instance_texture_parameter_value(mi,'Relief',img)
            if EDIT.get_material_instance_texture_parameter_value(mi,'Relief') != img:
                raise RuntimeError('No Relief parameter on '+label)
        for name,value in params.items():
            EDIT.set_material_instance_scalar_parameter_value(mi,name,float(value))
            if abs(EDIT.get_material_instance_scalar_parameter_value(mi,name)-float(value)) > 1e-5:
                raise RuntimeError(f'No {name} parameter on {label}')
        EDIT.update_material_instance(mi)
        save(mi)
        result[label] = mi
    if (BUILD/'forest.json').is_file():
        meta = json.loads((BUILD/'forest.json').read_text(encoding='utf-8'))
        assert set(m['material'] for m in meta['meshes']) == set(result)
    u.log(f'SQUIRREL_FOREST_MATERIALS_READY textures={len(images)} masters={len(parents)} instances={len(result)}')
    return result


if __name__=='__main__':
    build()
