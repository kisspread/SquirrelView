# Squirrel View 镜头、光学与声音

## 实时游戏

[实时眼睛材质](create_eye_live.py) 使用 [eye_live.hlsl](eye_live.hlsl) 采样 UE 游戏视口的真实场景颜色与深度，进行鱼眼投影、眼睑、色彩微调、天空及距离散射。焦点来自实际角色视线与碰撞数据，握持时跟踪果实。可用 `Play.cmd -SquirrelClassicEye` 对比基础材质。启动游戏不需要 Python。

[音效生成](make_live_audio.py) 复用原作者的程序合成方法，输出两个循环和 17 个单次音效。用 [游戏音效导入脚本](import_live_audio.py) 创建 Audio 目录下的 SoundWave。背景、跑动、树枝、落叶、攀爬、跳跃、着陆、拾取、存放和鸟鸣在运行时各自触发。原始 30 秒固定声音只在原片镜头演示中播放。

## 早期离线对照

以下工具保留给源项目视觉对照。实时玩法、性能测试和游戏窗口录像均独立运行。

以下命令从 SquirrelView 仓库根目录运行。准备 Python 3.13、[uv](https://docs.astral.sh/uv/) 和 PATH 下的 ffmpeg、ffprobe。资产、轨迹和音效均随仓库提供。播放已有场景或处理 UE 捕获无需安装 Blender，也无需外部松鼠源码库。

单帧检视使用 [Capture.ps1](../Capture.ps1) 已经生成的 Probe。帧号可以用逗号或加号分隔，范围包含两端。

```powershell
$opt = "Experiments/SquirrelView/Optics"
$saved = "Saved/Experiments/SquirrelView"
uv run --no-project --python 3.13 --with-requirements "$opt/requirements.txt" python -B "$opt/finish.py" --input "$saved/Probe" --frames 600+75+140+315+525+852 --output "$saved/Optics/Frames"
```

全片使用包含 0 至 899 帧的 Film。19 帧完全闭眼时，后期可直接按原轨迹生成眼睑颜色。若其余帧缺失或尺寸不符，程序在编码前报告具体路径。

```powershell
uv run --no-project --python 3.13 --with-requirements "$opt/requirements.txt" python -B "$opt/finish.py" --input "$saved/Film" --frames 0-899 --workers 5 --video "$saved/SquirrelView_UE.mp4"
```

编码时，完成的帧按顺序流入 ffmpeg，省去整套 PNG 中间文件。末尾用 ffprobe 校验帧数、画幅、帧率、音频采样率和时长，通过后才替换目标文件。截取单个连续范围时，音轨随范围对齐，每帧对应 1600 对立体声样本。

### 参数选择

| 条件 | 用法 |
| --- | --- |
| 原生 UE 景深和快门 | 保留默认 `--dof 0 --motion 0`，防止重复模糊。 |
| 无景深、无快门的中心帧 | `--dof 1 --motion 1` 按球面焦点、深度以及相机、前肢和橡子运动估计散焦与拖影。遮挡变化和毛发摆动以 UE 多时刻采样为准。 |
| 已各自捕获多个快门时刻 | `--input 目录A 目录B 目录C` 按快门先后排列。默认等权平均线性 RGB，中间样本提供遮挡深度。多个目录自动关闭估计运动模糊。 |
| UE 使用非默认光圈或快门 | 将捕获时的光圈直径倍数和快门时长传给 `--native-aperture 1 --native-shutter 0.42`，只影响离线空气散射与太阳光盘的覆盖率。若已启用相应离线镜头模拟，它们默认为 0。 |
| UE 原始辐亮度需要校准 | `--gain 1` 控制整体亮度，`--balance 1 1 1` 分别乘 R、G、B，保留轨迹的逐帧 EV。 |
| UE 已经生成雾、太阳光盘 | 依需要加 `--no-haze` 和 `--no-sun`。默认沿用原方案的消光和散射，距离大于等于 `--sky-distance 200` 米的深度视为天空。 |
| 低采样噪声大 | `--temporal` 启用原作者的前后三帧重投影。此项增加处理时间，会跳过快速转头镜头。 |

## 镜头约定

[export_camera.py](export_camera.py) 把原动画的三个时刻分别写入 [camera_open.csv](camera_open.csv)、[camera.csv](camera.csv) 和 [camera_close.csv](camera_close.csv)。每张表有 900 行，从第 0 帧开始，第 384 和 780 帧为两次切镜。两侧采样在帧中心前后 0.25 帧，实际曝光时长 0.42 帧，原生渲染在中心到两侧之间插值。

- 源坐标以米为单位。位置换算为 UE 厘米后是 `(x, -y, z) × 100`。源旋转矩阵的右、上、后向轴转换为 UE 前、右、上轴，按 `FQuat(X,Y,Z,W)` 存储。写表后用与 `FQuat::RotateVector` 等价的交叉乘积逐行回读三个轴。
- 透视源为横向 112°，画幅 16∶9，原始文件名为 `f0000.rgba16f` 至 `f0899.rgba16f`。逐行从上到下，每像素 8 字节，四个小端半精度浮点值。RGB 为线性场景颜色，A 为沿视轴的厘米深度。程序由文件长度识别尺寸。1920 × 1080 和 2880 × 1620 已做投影回归。
- 21 mm 等立体角鱼眼配 36 mm 传感器宽度，满足 `r = 2 f sin(θ / 2)`。水平视野约 101.508°，保留四角需要至少 110.640° 的透视横向视野。[lens.py](lens.py) 对边角按径向与切向缩放分别取样，并把轴深转成沿光线的距离。
- 原始全景相机以 50 mm 常规镜头定义光圈直径。UE 使用 36 mm 传感器、112° 横向视野和 1 倍挤压时，光圈值为原始值乘 `18 / tan(56°) / 50 ≈ 0.242823`。UE 原生焦面为平面，原全景相机为球面，离轴散焦可能有差异。

### 原生路径追踪的大气遮挡

UE 路径追踪的颜色会在镜头和快门采样间累积。引擎的 `PathTracingCore.ush` 中，`WriteDepth` 则保留反向 Z 的最大值，即最近的命中深度。焦外树枝的边界可能在颜色中很柔和，在该深度通道中却非常清晰。直接按最近深度加雾，会在焦外背景留下颗粒状硬边。

[atmosphere.py](atmosphere.py) 先计算每条射线的大气消光量和可见太阳辐亮度，再在透视空间按轴深、焦距、光圈和相机快门运动对这两项积分。它将结果变换到鱼眼坐标，最后与 UE 颜色合成。UE 的场景颜色不参与这次模糊。单个最近深度值无法恢复所有被遮挡的远景射线，快速扫过细叶时，离线太阳可见度仍属于估计。

## 来源与验证

[Source](Source) 按 [MIT 许可](Source/LICENSE) 收录 [Zambrini 的 Squirrel View 版本 58a137c](https://github.com/Zambrini/squirrel-view-opus-5-6/tree/58a137cf65fce8c2e81041c948b04234eba3e2e8) 的必要代码和数据。后期保留作者的光柱、尘埃、眩光、眼睑、AgX、色差、暗角及颗粒处理。源后期的帧读取入口由 UE 线性画面和深度替代。阴影数据仅含树洞外正交光线距离和坐标参数。音轨由作者的脚步、呼吸、鸟鸣和环境声脚本合成。

```powershell
uv run --no-project --python 3.13 --with-requirements "$opt/requirements.txt" python -B "$opt/export_camera.py" --output "$saved/Optics/CameraCheck"
uv run --no-project --python 3.13 --with-requirements "$opt/requirements.txt" python -B "$opt/test_optics.py" --encode
```

光学测试使用数学标定图，涵盖 UV 逆投影、轴向深度、虚焦光斑、太阳遮挡、前肢运动估计、闭眼、双进程流式编码及音频截取。测试完成后移除校验图。独立重算音效可执行 `python -B Source/src/audio.py 输出文件.wav`。

只有更新上游资产时才需 [bundle_source.py](bundle_source.py)。用装有 NumPy 和 OpenEXR 的 Python 运行 `python -B bundle_source.py --source 原仓库根目录`，再重建相机表。该脚本从已完成前置烘焙的源码树提取所需字段，跳过所有成片及场景彩色图。保留原仓库时，`finish.py` 和 `export_camera.py` 也可传 `--source 原仓库根目录`，使用原版后期需要额外安装 OpenEXR。
