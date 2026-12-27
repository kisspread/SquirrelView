# 松鼠、橡子与空中物件

运行 [Play.cmd](../Play.cmd) 进入实时游戏，按 `Tab` 在自由行动和 900 帧原片演示间切换。游戏读取本目录的 `Animal.bin` 和相邻 `Optics` 里的三份镜头轨迹。直接游玩无需 Blender，也无需预渲染画面。

## 动作驱动

[FSquirrelAnimal](../../../Source/SquirrelView/SquirrelAnimal.h) 将同一套动画用于两种控制方式。

- `SetFrame` 重现原片里的身体位置、双爪、橡子、尾巴、影子、飞鹰和 74 片落叶。手持段可在 568–640 帧检查指尖接触，入巢段可在 825–848 帧检查双爪放果。
- `SetGamePose` 分别接收动作帧和环境时间。跑步、攀爬和握持各用自己的动作片段，风中落叶和鹰按环境时间播放。飞叶进入和离开场景时有约八帧的大小过渡。
- `GetSourceBody` 的原点为原片眼位，朝向用原始身体前方和上方生成，排除了相机转头和扫视。令 `Relocate = GetSourceBody(PoseFrame).Inverse() * DesiredBody`，即可将双腕、手指和手中橡子刚性变换到玩家所在位置。单位为厘米。
- `World` 采用传入的完整世界变换，适合落地、滚动和放回巢穴。`Held` 跟随原片握持轨迹。`Hidden` 用于叼住橡子。靠近时第 561 帧橡子局部位置约为前方 12.4、下方 6.7，双爪举起后约为前方 6、下方 2.5。

## 实时渲染

[SquirrelCoatCompute.cpp](../../../Source/SquirrelView/SquirrelCoatCompute.cpp) 通过 UE 原生渲染依赖图（RDG）执行 [Coat.usf](../../../Shaders/Private/Coat.usf) 中的两个计算着色器。皮肤顶点、权重和毛根只在启动时上传。两个计算着色器先执行 36 个骨骼的蒙皮，再以变形后的三角形为局部基底展开毛发。每次姿态更新上传 126 个四维向量，共 2,016 字节。

[build_live.py](build_live.py) 在 UE 编辑器内运行，生成 `M_DigitsLive` 和 `M_FurLive`。前者复用 `M_Digits` 的爪垫细纹和角质遮罩，后者为双面透光材质。UV0、UV1 保留未变形皮肤坐标，UV2 固定指向每个顶点在 GPU 纹理中的地址。三行分别记录本帧位移、前帧位移与世界法线。材质通过 Previous Frame Switch 输出变形速度，供时域抗锯齿和运动模糊使用。

实时网格使用光栅阴影。UE 的程序化网格光追代理只包含原始绑定姿态，因此这几组变形网格关闭硬件光追可见性，避免绑定姿态误投影。启动时会根据每个骨骼的影响范围、全部 2,700 个采样和最长毛发计算保守包围盒。

| 命令行参数 | 作用 |
| --- | --- |
| `-SquirrelDemo` | 从原片演示启动 |
| `-SquirrelFurStep=3` | GPU 默认每三根保留一根，使用固定毛根，双臂共 65,334 根。设为 1 可绘制全部前肢毛发 |
| `-SquirrelFurWidth=0.96` | GPU 默认宽度倍率。近距离额外收细以保留单根轮廓 |
| `-SquirrelCPU` | 切换到 CPU 参考实现。比较开销时请为两边指定相同的毛发步长与宽度 |
| `-SquirrelBib=1`、`-SquirrelMouth=1` | 调整胸前白毛和树洞口补光，设为 0 即可关闭 |

启动日志出现 `SQUIRREL_GPU_READY` 表示 GPU 管线已建立。默认设置在 GPU 上更新 676,432 个顶点。若出现 `SQUIRREL_GPU_FALLBACK`，请检查 SM6 支持、Shaders 目录和两个实时材质是否齐全。构建模块会把姿态、碰撞和镜头数据列入运行时依赖。

## 重新导出和验证

以下命令需要原仓库的 `src` 代码、已生成的 `build/geo`、`build/tex` 和 `build/track.npz`。导出使用原仓库的骨架解算器、叶片运动函数及对象变换，复用相邻 `Forest/forest_colors.py` 的叶片与橡子颜色函数。所有输入都在原仓库中只读访问。传入第二个输出路径可以把候选版本写到 `Saved` 比较。

```powershell
$repo = '../squirrel-view-opus-5-6'
$blender = 'blender'
$cast = '.\Experiments\SquirrelView\Animal'
& $blender -b --factory-startup --python-exit-code 1 -P "$cast\export_animal.py" -- $repo
& "$repo\.venv\Scripts\python.exe" -B "$cast\verify_animal.py" $repo --all-frames
& $blender -b --factory-startup --python-exit-code 1 -P "$cast\verify_rigid.py" -- $repo
```

`verify_animal.py` 总会检查所有 2,700 个骨架采样。去掉 `--all-frames` 可以只复算 28 个代表帧中的顶点与毛发。`verify_rigid.py` 在全新的 Blender 后台进程中重建原版 F 曲线，逐一核对刚体变换及 900 帧可见落叶顶点。两项检查针对导出数据和数学重建。实际画面请进入游戏检查，或用演示分支复核相同镜头。

## 实现细节

- 原坐标为米，按 `(x, -y, z) × 100` 转换为 UE 厘米。第 0 至 899 帧各保存前四分之一帧、中心、后四分之一帧三个样本。对象在原片中瞬间藏到地底时，UE 直接切换可见性，避免跨几十米的插值拖影。
- 每侧 18 个骨骼驱动 30,328 个皮肤顶点和 1,456 个爪尖顶点，保留每点至多五个权重，包括肩部伸缩和各指关节的独立弯曲。每侧仅去掉 25 个小于 0.01 平方微米且没有绑定毛根的退化三角形。导出时断言全部毛根仍绑定同样的三顶点。
- 每侧 98,000 根毛都以三角形重心坐标附着。CPU 校验在双精度下重建局部基底，实时着色器使用单精度，以腕部为原点写入缓冲区，防止极短边的浮点误差放大到毛尖。每根毛的 4 个原始控制点沿视线展开为 6 个三角形，半径由根到尖依次乘以 1、0.95、0.62、0.1。UE 网格沿控制点分段线性连接，和 Cycles 的曲线细分存在差异。
- 尾部有 15,000 根 6 点毛发，另有 11,320 根只投影的身体毛发。原片中头部、耳朵、躯干和后肢只参与地面投影，UE 用隐藏投影复现。橡子、杯壳、柄、身体、鹰和 74 片落叶合计 83 条独立刚体轨道，共 379,084 个三角形。
- 树洞口 0.085 流明与胸前最高 0.036 流明的两盏矩形灯，以相同面积近似原来的椭圆补光，亮度单位沿用场景的相对日照标定。胸前光随身体朝向移动，第 557 至 658 帧有贡献。
- `build_fur.py` 在 UE 编辑器 Python 中生成两种可调材质，可单独重建。Hair 模式在顶点 Z 轴写入毛向，适配 UE 5.8 `PathTracingHair.ush` 读取的 `WorldSmoothNormal`。原版 IOR 1.36 对应约 0.291 的高光参数，散射参数约 0.578 对应方位粗糙度 0.48。在普通网格上，UE 的毛发截面采样固定在中心。透光模式沿 X 轴写入毛向，以双面次表面颜色控制透射。
- [build_skin.py](build_skin.py) 将爪垫在绑定姿态下的三维位置放进材质计算。爪垫细纹随手指弯曲，角质爪尖不使用皮肤散射。路径追踪采用按颜色分量设置的平均自由程，将原片混合散射的权重近似为有效传播距离。可用 `-SquirrelPlainPaws` 检查关闭细纹和次表面散射时的结果。
- [原项目的 MIT 许可证](../LICENSE.squirrel-view)随导出数据保留。脚本不需要原片的图像、视频或渲染序列。

## 运行时检查

在 SquirrelView 根目录用安装了 NumPy 的 Python 运行以下命令。此项只需工程内的数据文件，可单独使用。可选参数 `--log` 接受本次游戏的日志，`--step` 与 `--width` 对应启动时指定的毛发参数。

```powershell
python -B .\Experiments\SquirrelView\Animal\verify_live.py
```

[verify_live.py](verify_live.py) 检查二进制的首尾标记、物件顺序和运动轨道，重建身体空间中的抓握点，并计算所有毛发和皮肤顶点的纹理地址。传入日志后还会把顶点数、纹理尺寸和两臂包围盒与实际 UE 初始化记录比较。它不会将单精度近似值当成 GPU 读回值。

本次游戏沿用 `SVPAW005` 布局。GPU 绑定流在内存中由文件生成，未把固定抽样的结果写回原数据。默认配置的运行日志应与校验输出中的顶点数和 1024 × 1983 的纹理尺寸一致。修改原数据或毛发参数后，请重新运行脚本取得对应的测量值。离线数据的数值检查也可通过上面的 `verify_animal.py` 和 `verify_rigid.py` 重新生成，结果只反映重建坐标精度。

材质可单独在 UE 中重跑 [build_live.py](build_live.py)。[reset_graph.py](reset_graph.py) 对目标材质的表达式做快照，删除旧节点并验证数量归零，避免重复生成自定义输出。浅色毛的漫反射和高光可通过 `CreamGain`、`CreamSpecular`、`CreamRoughness` 调整。逆光透射由独立的 `Transmission` 和 `ThroughTint` 控制。
