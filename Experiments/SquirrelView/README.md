# 松鼠眼中的世界 · UE 5.8 实时玩法

[启动游戏](Play.cmd)　·　[游戏关卡](../../Content/Experiments/SquirrelView/L_SquirrelView.umap)　·　[性能测试脚本](Benchmark.ps1)

在树洞口外的橡树枝上开始。鼠标看向枝尖，按住 **W** 前进。抵达枝端时按空格跨过缺口。靠近邻树的树干，按住 **C + S** 下树。沿着落叶和蕨丛找橡子，按 **E** 拿起来。带着它回到家树，按住 **C + W** 向上爬，进入树洞后按 **E** 存入巢穴。

只想近看材质和抓握时，按 **6** 到橡子旁，按 **E** 拾起，用鼠标环顾。打开 [SquirrelView.uproject](../../SquirrelView.uproject) 和本关卡，在编辑器内点 Play 也能操作。默认游戏窗口为 1920 × 1080，内部渲染比例 100%，帧率上限 60。已为游戏进程开启高 DPI 支持，Windows 桌面缩放不改变目标分辨率。实时画面直接来自 UE 游戏视口，使用 DX12 和 SM6。游戏不读取离线画面，不依赖 Blender、Python 或 FFmpeg。

## 键位

| 键位 | 动作 |
| --- | --- |
| WASD、鼠标 | 行走与环顾，方向键也能调视角 |
| Shift、空格 | 奔跑、起跳。在枝端朝对面跳会自动校正初速度，空中仍可转向 |
| C 或左 Ctrl | 抓树。W 和 S 上下攀爬，A 和 D 环树横移，空格蹬离 |
| 右键 | 按住近距离对焦 |
| E 或左键 | 拾取、叼住、重新举到眼前。入巢后存放 |
| Q | 放下橡子，松手后计算下落与接触 |
| G | 切换目标方向和距离提示 |
| R | 重置本轮和橡子位置 |
| 1–7 | 树洞、主枝、起跳点、邻枝、林地、橡子、家树根部 |
| F1、F3、H | 帮助、性能数据、隐藏或恢复界面 |
| Tab | 在自由操控与原始路线的实时演示间切换 |
| Esc | 退出独立游戏窗口 |

原始路线演示可以用空格暂停、左右键跳转、Home 回到开头。在编辑器内打开 [LS_SquirrelView](../../Content/Experiments/SquirrelView/LS_SquirrelView.uasset) 并锁定相机切换轨道，可按原始 30 fps 时间轴检查镜头与姿态。**手动游戏独立计算位置、速度、碰撞和交互，不依赖时间轴推进。**

## 复测实际游戏

在 SquirrelView 根目录的 PowerShell 7 运行。游戏和性能测试使用同一套 UE 组件、运动求解器和实时材质。测试从树洞内出发，用状态机发出玩家能执行的移动、转向、跳跃及交互输入。脚本读回当前位置和碰撞状态决定下一步，过程中没有换点。直接打开 `Play.cmd` 可以自己走同样的路。

```powershell
# 不录制，测默认 60 FPS 上限下的帧时间
.\Experiments\SquirrelView\Benchmark.ps1 -Name NativeGame

# 不设帧率上限，检查本机余量
.\Experiments\SquirrelView\Benchmark.ps1 -Name Uncapped -Uncapped -SkipBuild

# 直接取游戏交换链和游戏自己的混音，生成 60 FPS 实机记录
.\Experiments\SquirrelView\Benchmark.ps1 -Name SquirrelLive -Record -SkipBuild
```

结果写在 `Saved/Experiments/SquirrelView/Gameplay/`，以测试名区分 CSV、JSON、日志和可选录像。记录时使用本机 FFmpeg 和 NVENC，`-CleanView` 可关闭信息面板。测试时间约 36 秒，另计工程启动和资源预热。默认从开启声音的游戏窗口测量。JSON 从 UE 日志读取当前 CPU、GPU 和输出分辨率，并报告最慢一帧。可加 `-Offscreen` 运行无窗口测试。该模式在未录制时关闭声音，解锁帧率时提交节奏可能和正常游戏不同。游戏帧间隔和 GPU 耗时不能直接相加。CSV 中的 `present_ms` 来自相邻两次游戏 Tick 的实时时钟间隔，`gpu_ms` 来自 RHI。1% Low 为最慢 1% 帧的平均用时换算得到的帧率。录像进行音视频封装时保持游戏像素不变，按实时时钟匹配固定视频帧率。日志中的 repeated 和 skipped 用于区分重复采样和队列丢帧。

## 实现和取舍

- [移动与碰撞](Movement/README.md) 使用真实场景导出的近场三角面、树干截面、树枝和地面数据。轻质草叶允许穿过，碰撞层不跟随每片风吹的叶子变形。主枝和落脚枝有攀附与落地辅助。
- [松鼠和橡子](Animal/README.md) 采用 GPU 蒙皮和附着在皮肤三角形上的毛发曲带。游戏从原始 196,000 根前肢毛中均匀取 65,334 根，用稳定的毛根索引减少闪烁，爬树、摇晃和伸手的速度由游戏状态控制。爪垫纹理随手指弯曲。
- [森林](Forest/README.md) 使用 172 个网格分片、UE 原生实例组件、Nanite、太阳和环境光。游戏中风摆、飞叶、焦点和眼睑随时间和视线变化。手持橡子时，镜头根据朝向和壳面到眼睛的距离对焦。设置只作用于该关卡和运行进程。近景微距景深采用临时近裁距离，退出后恢复。
- [实时镜头](Optics/eye_live.hlsl) 使用等立体角投影，按当前视线与场景深度处理空气透视、太阳和暗角。两条循环和 17 个动作与鸟鸣音效由 [声音脚本](Optics/make_live_audio.py) 生成，已导入为 SoundWave。脚步按行走距离触发，拾取、放置、跳跃和落地响应游戏事件。
- [运行代码](../../Source/SquirrelView/) 位于独立的 SquirrelView 模块。目录中的 [Optics](Optics/README.md) 另含最初的离线对照工具，默认启动和上述性能测试都不启用它们。

## 构建

首次检出或修改 C++ 后双击根目录的 [Build.cmd](../../Build.cmd) 编译。准备好 UE 5.8 和 Visual Studio 2022 的 C++ 游戏开发工具后，[Play.cmd](../../Play.cmd) 会自动执行增量构建并启动游戏。[Editor.cmd](../../Editor.cmd) 打开编辑器。要手动指定引擎路径，把包含 Engine 目录的安装路径写入本地 Saved/UE_ROOT.txt。

以下检查使用 PowerShell 7.2 或更高版本。第一条命令打开关卡并检查资源、材质和时间轴。第二条验证不同模拟频率下的移动、攀爬和连续取果路径。

~~~powershell
.\Experiments\SquirrelView\Rebuild.ps1 -VerifyOnly
.\Experiments\SquirrelView\Movement\Test-Movement.ps1
~~~

仅重新生成场景时才需要上游的 Blender 和 Python 环境。完整的 [Rebuild.ps1](Rebuild.ps1) 需要上游已生成的 build/geo、build/tex 和 build/track.npz，可通过 -Source 和 -Blender 传入路径。加 -RebuildMeshes 可重导网格。请先保存本地资产修改。游戏启动、实机测试和关卡验证都可以直接使用仓库内现有的 UE 资源。

## 致谢

感谢 [Zambrini 的 squirrel-view-opus-5-6](https://github.com/Zambrini/squirrel-view-opus-5-6) 提供程序化森林、松鼠模型、动作、镜头和声音脚本。移植基于 [58a137c](https://github.com/Zambrini/squirrel-view-opus-5-6/tree/58a137cf65fce8c2e81041c948b04234eba3e2e8)，原始 [MIT 许可](LICENSE.squirrel-view) 随仓库保留。
