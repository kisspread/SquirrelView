# Squirrel View

A first-person woodland prototype for Unreal Engine 5.8. Balance on an oak branch, jump to the next tree, climb down into the leaf litter and bring an acorn home.

[中文说明](README.md)

![Leaping toward the next moss-covered branch](Docs/branch.jpg)

## Play on Windows

Use Unreal Engine 5.8, Visual Studio 2022 with the Game development with C++ workload and a DirectX 12 GPU with Shader Model 6. Development and testing used UE 5.8.4. The repository contains the map, generated meshes, textures, pose data, collision data and sounds. A regular clone or the GitHub source ZIP is sufficient. No Git LFS or Marketplace plugins are required.

```powershell
git clone https://github.com/kisspread/SquirrelView.git
cd SquirrelView
.\Play.cmd
```

The first run compiles the C++ module and shaders. [Build.cmd](Build.cmd) builds the editor target. [Editor.cmd](Editor.cmd) opens the woodland map. You can also press Play in the editor.

If you have several installations, set `UE_ROOT` to the folder containing the `Engine` directory or put that path on one line in `Saved/UE_ROOT.txt`. For a source installation, build UnrealEditor first.

```powershell
$env:UE_ROOT = 'D:\Epic Games\UE_5.8'
.\Play.cmd
```

For source engines, the launcher checks module versions. If another project has refreshed the same editor, it verifies the existing binaries before asking UnrealBuildTool to refresh stale plugin manifests.

## Controls

The in-game hints are in Chinese. Press **G** to show the direction and distance to the next objective. Press **3** to try the branch jump or **6**, then **E**, to pick up the acorn.

| Input | Action |
| --- | --- |
| WASD, mouse, Shift | Move, look, run |
| Space | Jump or push off a trunk |
| Hold C or left Ctrl | Grip a tree. Use W and S to climb, A and D to move around it |
| E or left click | Pick up the acorn, carry it in your mouth, inspect it or store it inside the hollow |
| Q, right click | Drop the acorn, focus up close |
| 1–7, R | Choose a starting point or reset the run |
| G, F1, F3, H | Navigation, help, frame timing, toggle HUD |
| Tab, Esc | Switch to the original real-time camera route or quit the game |

![The squirrel holding an acorn in the live game](Docs/acorn.jpg)

## Under the hood

The [C++ module](Source/SquirrelView/) runs movement, climbing, contact, grasping and camera adaptation. Two [compute shader passes](Shaders/Private/Coat.usf) deform both paws and generate fur ribbons through [Unreal's render graph](Source/SquirrelView/SquirrelCoatCompute.cpp). The default coat uses 65,334 of the original 196,000 forelimb hairs. Large surfaces have collision geometry. Fine vegetation can be crossed.

Run the continuous traversal benchmark in PowerShell 7.2 or later. It drives the same movement and interaction code as the player. It checks that the squirrel jumps, climbs, retrieves the acorn and stores it without switching checkpoints.

```powershell
.\Experiments\SquirrelView\Benchmark.ps1 -Name Woodland -Uncapped
```

The default game runs in a 1920 × 1080 window at 100% resolution with a 60 FPS cap. Benchmark reports and frame times are written to `Saved/Experiments/SquirrelView/Gameplay/`. Only optional video recording with `-Record` requires FFmpeg, ffprobe and NVENC. The [development notes](Experiments/SquirrelView/README.md) cover movement tests, scene validation and rebuilding source assets.

## License

[MIT](LICENSE) for the included project code and original or adapted content. Unreal Engine is distributed separately by Epic Games.

## Acknowledgements

Thank you to [Zambrini](https://github.com/Zambrini) for publishing [squirrel-view-opus-5-6](https://github.com/Zambrini/squirrel-view-opus-5-6). The procedural woodland, squirrel rig, motion, optics and sound design build on [upstream commit 58a137c](https://github.com/Zambrini/squirrel-view-opus-5-6/tree/58a137cf65fce8c2e81041c948b04234eba3e2e8). The [original MIT notice](Experiments/SquirrelView/LICENSE.squirrel-view) is included.
