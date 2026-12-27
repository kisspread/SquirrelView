"""An editable 30 fps Level Sequence with one continuous, retimeable frame driver."""
import csv
from pathlib import Path
import unreal as ue

HERE=Path(__file__).resolve().parent
ROOT="/Game/Experiments/SquirrelView"
NAME="LS_SquirrelView"
PATH=ROOT+"/"+NAME
LIB=ue.EditorAssetLibrary
EDITOR=ue.LevelSequenceEditorBlueprintLibrary
LEVELS=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
ACTORS=ue.get_editor_subsystem(ue.EditorActorSubsystem)
WORLD=ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
CONTROL=[45,115,315,525,600,682,838,866]

def build(actor):
    if LIB.does_asset_exist(PATH):
        sequence=LIB.load_asset(PATH)
        for b in sequence.get_bindings():
            b.remove()
        for t in sequence.get_tracks():
            sequence.remove_track(t)
    else:
        sequence=ue.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME,ROOT,ue.LevelSequence,ue.LevelSequenceFactoryNew())
    assert sequence
    sequence.set_display_rate(ue.FrameRate(30,1))
    sequence.set_playback_start(0)
    sequence.set_playback_end(900)
    sequence.set_view_range_start(0)
    sequence.set_view_range_end(30)
    target=sequence.add_possessable(actor)
    clock=target.add_track(ue.MovieSceneFloatTrack)
    clock.set_property_name_and_path("SequenceFrame","SequenceFrame")
    performance=clock.add_section()
    performance.set_range(0,900)
    performance.set_completion_mode(ue.MovieSceneCompletionMode.RESTORE_STATE)
    channel,=performance.get_all_channels()
    # Original blink cuts between the falling and running shots are at 384 and 780.
    for i in (0,108,240,288,384,519,639,780,846,899):
        channel.add_key(ue.FrameNumber(i),float(i),0.,ue.MovieSceneTimeUnit.DISPLAY_RATE,ue.MovieSceneKeyInterpolation.LINEAR)
    cuts=sequence.add_track(ue.MovieSceneCameraCutTrack)
    for a,b in ((0,384),(384,780),(780,900)):
        cut=cuts.add_section()
        cut.set_range(a,b)
        cut.set_camera_binding_id(sequence.get_binding_id(target))
    sound=sequence.add_track(ue.MovieSceneAudioTrack).add_section()
    sound.set_sound(LIB.load_asset(ROOT+"/audio"))
    sound.set_range(0,900)
    assert LIB.save_loaded_asset(sequence,False)
    ue.log("SQUIRREL_SEQUENCE_SAVED "+PATH)
    return sequence

def verify(seq,actor):
    assert seq.get_playback_start()==0 and seq.get_playback_end()==900
    assert seq.get_display_rate().numerator==30
    assert len(seq.get_bindings())==1
    with (HERE/'Optics/camera.csv').open(encoding='ascii',newline='') as f:
        source=list(csv.DictReader(f))
    assert EDITOR.open_level_sequence(seq)
    state={'ticks':0}
    ue.EditorPythonScripting.set_keep_python_script_alive(True)
    def stop():
        ue.unregister_slate_post_tick_callback(state['handle'])
        EDITOR.close_level_sequence()
        actor.release_sequence()
        ue.EditorPythonScripting.set_keep_python_script_alive(False)
    def tick(dt):
        state['ticks']+=1
        t=state['ticks']
        try:
            if t==8:
                EDITOR.pause()
                EDITOR.set_lock_camera_cut_to_viewport(True)
            if t<10:return
            order,phase=divmod(t-10,9)
            if order>=len(CONTROL):
                stop()
                ue.log("SQUIRREL_SEQUENCE_READY 900 frames with sound and 3 camera sections")
                return
            i=CONTROL[order]
            if phase==0:
                params=ue.MovieSceneSequencePlaybackParams()
                when=ue.FrameTime()
                when.set_editor_property("frame_number",ue.FrameNumber(i))
                params.set_editor_property("frame",when)
                EDITOR.set_global_position(params)
            if phase==7:
                value=actor.get_editor_property('sequence_frame')
                assert abs(value-i)<.002,(i,value)
                eye=actor.get_editor_property('eye')
                loc=eye.get_world_location()
                target=ue.Vector(*(float(source[i][k]) for k in ('x','y','z')))
                assert (loc-target).length()<.002,(loc,target)
                view_loc,view_rot=WORLD.get_level_viewport_camera_info()
                ue.log(f"SQUIRREL_VIEWPORT {i} distance={(view_loc-target).length():.6f} cm")
                assert EDITOR.is_camera_cut_locked_to_viewport()
                assert (view_loc-target).length()<.002,(i,view_loc,target)
                direct=eye.get_forward_vector()
                assert (view_rot.get_forward_vector()-direct).length()<.0002,(i,view_rot,direct)
                cast=ue.GameplayStatics.get_all_actors_of_class(WORLD.get_editor_world(),ue.Actor)
                assert any(len(a.get_components_by_class(ue.ProceduralMeshComponent))>=80 for a in cast)
                ue.log(f"SQUIRREL_SCRUB {i} location={loc}")
        except Exception:
            stop()
            raise
    state['handle']=ue.register_slate_post_tick_callback(tick)

assert LEVELS.load_level(ROOT+'/L_SquirrelView')
director,=[x for x in ACTORS.get_all_level_actors() if isinstance(x,ue.SquirrelView)]
seq=LIB.load_asset(PATH) if '-SquirrelVerifyOnly' in ue.SystemLibrary.get_command_line() else build(director)
verify(seq,director)
