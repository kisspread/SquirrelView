"""Build the SquirrelView experiment in the existing editor project."""
from pathlib import Path
import unreal as u

root='/Game/Experiments/SquirrelView'
asset=root+'/L_SquirrelView'
levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
editor=u.get_editor_subsystem(u.UnrealEditorSubsystem)
actors=u.get_editor_subsystem(u.EditorActorSubsystem)
library=u.EditorAssetLibrary
src=Path(__file__).resolve().parents[2]/'Saved/Experiments/SquirrelView/Forest'

def get(name):
    obj=library.load_asset(root+'/'+name)
    assert obj, name
    return obj

def actor(cls,label,pos=(0,0,0),rot=None):
    existing=[a for a in actors.get_all_level_actors() if a.get_actor_label()==label and isinstance(a,cls)]
    result=existing[0] if existing else actors.spawn_actor_from_class(cls,u.Vector(*pos))
    assert result, label
    result.set_actor_label(label)
    if rot is not None:
        result.set_actor_rotation(u.Rotator(roll=0,pitch=rot[0],yaw=rot[1]),False)
    return result

def inspect():
    assert levels.load_level(asset)
    assert 'PluginBrowser' in u.PluginBlueprintLibrary.get_enabled_plugin_names()
    assert 'AssetData' in map(str,u.get_editor_subsystem(u.ContentBrowserDataSubsystem).get_active_data_sources())
    world=editor.get_editor_world()
    assert world.get_world_settings().get_editor_property('default_game_mode') == u.SquirrelViewMode.static_class()
    directors=[x for x in actors.get_all_level_actors() if isinstance(x,u.SquirrelView)]
    assert len(directors)==1
    groups=directors[0].get_components_by_class(u.InstancedStaticMeshComponent)
    count=sum(g.get_instance_count() for g in groups)
    assert count>=86000 and all(g.get_editor_property('static_mesh') for g in groups)
    assets=library.list_assets(root)
    assert len(assets)>150
    # Inspect the graph after a fresh load, separate from intermediate recompiles
    # while a graph is being wired by the material builders.
    if 'SquirrelVerifyOnly' in u.SystemLibrary.get_command_line():
        shapes={m.get_editor_property('static_mesh') for m in groups}
        for shape in shapes:
            proxy=shape.get_editor_property('ray_tracing_proxy_settings')
            assert proxy.get_editor_property('enabled'), shape.get_name()
            assert abs(proxy.get_editor_property('fallback_percent_triangles')-1.)<1e-6
            assert abs(proxy.get_editor_property('fallback_relative_error'))<1e-6
        for item in assets:
            if item.split("/")[-1].startswith("M_"):
                mat=library.load_asset(item)
                if isinstance(mat,u.Material):
                    errors=u.MaterialEditingLibrary.recompile_material(mat)
                    if errors:raise RuntimeError(f"{item} {list(errors)}")
        u.log(f"SQUIRREL_VERIFY_MESHES {len(shapes)} high-detail proxies")
    u.log(f'SQUIRREL_MAP_READY PluginBrowser AssetData {asset} groups={len(groups)} placements={count} assets={len(assets)}')

def build():
    if library.does_asset_exist(asset):
        assert levels.load_level(asset)
    else:
        assert levels.new_level(asset)
    world=editor.get_editor_world()
    world.get_world_settings().set_editor_property('default_game_mode', u.SquirrelViewMode.static_class())
    actor(u.PlayerStart,'Squirrel Start',(0,0,650))
    director=actor(u.SquirrelView,'Squirrel View')
    director.set_editor_properties(dict(skin=get('M_Skin'),coat=get('M_FurTrans'),path_traced_coat=get('M_FurHair'),
                                         leaf=get('Forest/MI_Leaf'),
                                         eye_effect=get('Optics/M_Eye'),live_optics=get('Optics/M_EyeLive'),soundtrack=get('audio')))
    sun=actor(u.DirectionalLight,'Autumn Sun',(280,260,1400),(-27,145))
    beam=sun.get_component_by_class(u.DirectionalLightComponent)
    beam.set_mobility(u.ComponentMobility.MOVABLE)
    beam.set_intensity(9.5)
    beam.set_light_color(u.LinearColor(1.,.83,.62,1.))
    beam.set_editor_properties(dict(light_source_angle=.533, contact_shadow_length=.06))
    sky=actor(u.SkyLight,'Woodland Sky',(100,0,1500)).get_component_by_class(u.SkyLightComponent)
    sky.set_mobility(u.ComponentMobility.MOVABLE)
    sky.set_editor_properties(dict(source_type=u.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP,
                                   lower_hemisphere_is_black=False,cubemap_resolution=512))
    sky.set_cubemap(get('T_WoodlandSky'))
    sky.set_intensity(1.)
    dome=actor(u.StaticMeshActor,'Sky for live view').get_component_by_class(u.StaticMeshComponent)
    dome.set_mobility(u.ComponentMobility.MOVABLE)
    dome.set_static_mesh(library.load_asset('/Engine/BasicShapes/Sphere'))
    dome.set_material(0,get('M_WoodlandDome'))
    dome.set_world_scale3d(u.Vector(640,640,640))
    dome.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    dome.set_editor_properties(dict(cast_shadow=False,visible_in_ray_tracing=False,
                                    affect_distance_field_lighting=False))
    mist=actor(u.ExponentialHeightFog,'Forest air').get_component_by_class(u.ExponentialHeightFogComponent)
    mist.set_fog_density(.06)
    mist.set_fog_height_falloff(.001)
    mist.set_fog_inscattering_color(u.LinearColor(.23,.29,.35,1.))
    mist.set_directional_inscattering_color(u.LinearColor(.86,.71,.52,1.))
    mist.set_directional_inscattering_exponent(20.)
    mist.set_start_distance(100.)
    if 'SquirrelLookOnly' not in u.SystemLibrary.get_command_line():
        u.log('SQUIRREL_IMPORT_BEGIN')
        assert director.import_woodland(str(src))
    # The thinnest straw can fill the screen in a single camera cut. Pin
    # this one batch to the unabridged fallback instead of waiting for pages.
    straw=[g for g in director.get_components_by_class(u.InstancedStaticMeshComponent)
           if g.get_editor_property('static_mesh').get_name()=='SM_strands_00']
    assert len(straw)==1
    straw[0].set_editor_property('disallow_nanite',True)
    actors.select_nothing()
    editor.set_level_viewport_camera_info(u.Vector(66,25,680),u.Rotator(roll=0,pitch=-14,yaw=-8))
    assert levels.save_current_level()
    inspect()

if __name__=='__main__':
    if 'SquirrelVerifyOnly' in u.SystemLibrary.get_command_line():
        inspect()
    else:
        build()
