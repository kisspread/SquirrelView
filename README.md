# Squirrel View · 松鼠眼中的世界

在一棵长满苔藓的橡树上醒来。沿树枝跑到尽头，跳上邻树，从树干爬下去。在落叶和蕨丛之间找到橡子，再把它带回树洞。

A playable first-person squirrel prototype built with Unreal Engine 5.8 and C++. [English quick start](README.en.md)

![松鼠跃向邻树时看到的秋日林冠](Docs/branch.jpg)

## 开始游戏

需要 Windows 64 位、Unreal Engine 5.8、Visual Studio 2022 的 C++ 游戏开发工具和支持 DX12 / SM6 的显卡。开发环境为 UE 5.8.4。仓库包含关卡、模型、纹理、动作、碰撞和声音。普通 Git 克隆即可运行，无需 Git LFS、第三方 UE 插件或上游仓库。

```powershell
git clone https://github.com/kisspread/SquirrelView.git
cd SquirrelView
.\Play.cmd
```

也可以下载 ZIP，解压后双击 [Play.cmd](Play.cmd)。第一次启动会编译 C++ 和着色器，可能需要几分钟。[Editor.cmd](Editor.cmd) 会打开森林关卡，在编辑器里点 Play 即可操作。[Build.cmd](Build.cmd) 只编译工程。

脚本会查找已注册的 UE 5.8。用自编译引擎时，请先编译引擎的 UnrealEditor 目标。需要指定安装位置时，将 `UE_ROOT` 设为包含 `Engine` 子目录的路径，或把路径单独写一行放在本地的 `Saved/UE_ROOT.txt`。

```powershell
$env:UE_ROOT = 'D:\Epic Games\UE_5.8'
.\Play.cmd
```

使用源码版引擎时，启动脚本会核对编辑器和插件的构建标识。如果其他工程刚更新过同一套引擎，脚本会先检查模块文件，再按需调用 UnrealBuildTool 刷新清单。

## 第一次上树

按 **G** 看路线和距离。在枝尖按 **空格** 跳过去，靠近树干后按住 **C + S** 下树。带着橡子回到大橡树，按住 **C + W** 爬回树洞，再按 **E** 存入巢穴。

| 键位 | 动作 |
| --- | --- |
| WASD、鼠标、Shift | 移动、环顾、奔跑 |
| 空格 | 起跳，攀爬中蹬离树干 |
| C 或左 Ctrl | 抓住树干，W / S 上下爬，A / D 绕树 |
| E 或左键 | 拾取、叼住、举到眼前、入巢存放 |
| Q、右键 | 放下橡子、近距离对焦 |
| 1–7、R | 选择体验位置、重置本轮 |
| G、F1、F3、H | 引路、按键说明、帧时间、隐藏界面 |
| Tab、Esc | 切换原作路线的实时演示、退出游戏 |

想先看抓握细节，按 **6** 到橡子前，再按 **E**。想体验树冠间的跳跃，按 **3** 到起跳点。

![实时拾取时的松鼠双爪、毛发和橡子](Docs/acorn.jpg)

## 工程里有什么

这个项目把原作的程序化数据转换为可编辑的 UE 资产，并把松鼠的移动、抓握、镜头和声音接到实时输入。独立工程只需自己的游戏模块与 UE 内置插件，开发和发布可以脱离其他实验。

- [森林关卡](Content/Experiments/SquirrelView/L_SquirrelView.umap) 使用 Nanite 网格和实例化组件渲染林地、树洞、树皮、苔藓与落叶。
- [移动求解器](Experiments/SquirrelView/Movement/README.md) 处理平衡、起跳、空中转向、落地与攀爬。细枝和轻质草叶使用简化接触，部分可直接穿过。
- [双爪和毛发](Source/SquirrelView/SquirrelCoatCompute.cpp) 用两个 [UE 原生计算着色器](Shaders/Private/Coat.usf) 驱动。默认从原始 196,000 根前肢毛中稳定取样 65,334 根。
- [视角和交互](Source/SquirrelView/SquirrelPlay.cpp) 根据视线、动作和场景深度控制焦点、眨眼、曝光和脚步声。Tab 可在同一个 3D 场景里切换原作轨迹。
- [运行说明与复测](Experiments/SquirrelView/README.md) 包括性能测试、实机录像和可选的资源重建流程。仅重建上游原始数据时才需要 Blender 和外部 Python 环境。

## 性能复测

默认游戏窗口为 1920 × 1080，渲染比例 100%，上限 60 FPS。可用 PowerShell 7.2 或更高版本解除上限，运行约 36 秒的连续取果测试。

```powershell
.\Experiments\SquirrelView\Benchmark.ps1 -Name Woodland -Uncapped
```

测试程序根据位置、碰撞和物品状态发出玩家输入，连续完成跳跃、下树、拾取和入巢。帧时间 CSV、摘要 JSON 和日志位于 `Saved/Experiments/SquirrelView/Gameplay/`。只有加上 `-Record` 录制实机视频时才需要 FFmpeg、ffprobe 和 NVENC。

## 许可

项目代码和随附的原创及改编内容使用 [MIT 许可](LICENSE)。Unreal Engine 由 Epic Games 提供，需另行安装。

## 致谢

感谢 [Zambrini](https://github.com/Zambrini) 开源原作 [squirrel-view-opus-5-6](https://github.com/Zambrini/squirrel-view-opus-5-6)。森林、松鼠模型、关节运动、镜头与程序化音效均以原作 [58a137c](https://github.com/Zambrini/squirrel-view-opus-5-6/tree/58a137cf65fce8c2e81041c948b04234eba3e2e8) 为基础。仓库保留了[原作者的 MIT 许可和版权声明](Experiments/SquirrelView/LICENSE.squirrel-view)。
