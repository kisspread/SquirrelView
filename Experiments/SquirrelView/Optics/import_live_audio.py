"""Run in UE Python. Import the interactive Squirrel View sounds as USoundWave."""
from pathlib import Path
import wave
import unreal as ue

SOURCE = Path(__file__).resolve().parent / "LiveAudio"
ROOT = "/Game/Experiments/SquirrelView/Audio"
LOOPS = ("SW_Woodland", "SW_Rush")
NAMES = (*LOOPS, *(f"SW_{surface}_{i:02d}"
                   for surface in ("Branch", "Leaf", "Climb") for i in range(1, 4)),
         "SW_Jump", "SW_Land", "SW_Pickup", "SW_Store",
         *(f"SW_Bird_{i:02d}" for i in range(1, 5)))


def build(reimport=False):
    editor = ue.EditorAssetLibrary
    if not editor.does_directory_exist(ROOT):
        editor.make_directory(ROOT)
    tasks = []
    for name in NAMES:
        filename = SOURCE / (name + ".wav")
        with wave.open(str(filename), "rb") as data:
            channels = 2 if name in LOOPS else 1
            if ((data.getnchannels(), data.getsampwidth(), data.getframerate())
                    != (channels, 2, 48000) or data.getnframes() < 2400):
                raise ValueError(f"Bad audio format or length {filename}")
        path = ROOT + "/" + name
        if reimport or not editor.does_asset_exist(path):
            task = ue.AssetImportTask()
            task.set_editor_properties(dict(
                automated=True, filename=str(filename), destination_path=ROOT,
                replace_existing=reimport, save=False))
            tasks.append(task)
    if tasks:
        ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)

    waves = {}
    for name in NAMES:
        sound = editor.load_asset(ROOT + "/" + name)
        if not isinstance(sound, ue.SoundWave):
            raise RuntimeError(f"SoundWave not imported: {name}")
        # A small PCM bank avoids codec padding at loop seams and keeps actions
        # resident. The first paw strike should not have to wait for streaming.
        sound.set_editor_property("looping", name in LOOPS)
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        sound.set_editor_property("loading_behavior", ue.SoundWaveLoadingBehavior.FORCE_INLINE)
        if sound.get_editor_property("looping") != (name in LOOPS):
            raise RuntimeError(f"Bad loop flag: {name}")
        if not editor.save_loaded_asset(sound, only_if_is_dirty=False):
            raise RuntimeError(f"Could not save {name}")
        waves[name] = sound
    ue.log(f"SQUIRREL_LIVE_AUDIO_READY {len(waves)} sounds, {len(LOOPS)} loops")
    return waves


if __name__ == "__main__":
    build("SquirrelReimportAudio" in ue.SystemLibrary.get_command_line())
