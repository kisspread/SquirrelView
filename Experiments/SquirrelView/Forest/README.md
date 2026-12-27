# 松鼠视角的森林和树洞

独立工程的 `L_SquirrelView` 通过本目录的脚本和 [SquirrelForest.cpp](../../../Source/SquirrelView/SquirrelForest.cpp) 生成 UE 静态网格、实例化组件和原生材质。现有关卡直接加载已保存的资产。最终画面由 UE 相机和光照渲染。

几何和材质配色来自 Zambrini 的 Squirrel View，源版本为 `58a137cf65fce8c2e81041c948b04234eba3e2e8`，授权见 [MIT 许可证](../LICENSE.squirrel-view)。重建示例假定原仓库位于 `../squirrel-view-opus-5-6`。重建前须已有原工程生成的 `build/geo`、`build/tex` 和 `build/track.npz`。

## 复现

在独立工程根目录运行 [Rebuild.ps1](../Rebuild.ps1)，需刷新已有网格时加 `-RebuildMeshes`。单独检查环境转换可在 PowerShell 运行以下命令。Blender 使用后台独立进程，脚本不写回原工程。

```powershell
$src = '../squirrel-view-opus-5-6'
$blender = 'blender'
$python = "$src/.venv/Scripts/python.exe"
$forest = "$PWD/Experiments/SquirrelView/Forest"
$saved = "$PWD/Saved/Experiments/SquirrelView/Forest"
& $blender -b --factory-startup --python-exit-code 1 -P "$forest/export_forest.py" -- --source $src
& $python -B "$forest/prepare_textures.py" --source $src
& $blender -b --factory-startup --python-exit-code 1 -P "$forest/reference_forest.py" -- --source $src
& $python -B "$forest/validate_forest.py" --reference "$saved/reference_forest.npz" --assets
```

`--assets` 检查已在 UE 中生成的材质和网格分片。首次运行 UE 导入前可省略此选项。中间文件都位于 `Saved/Experiments/SquirrelView/Forest`，可以从源数据重新生成。UE 编辑器执行 [build_materials.py](build_materials.py) 的 `build()` 后，再由 [Map.py](../Map.py) 导入几何。需要重导像素时使用 `build(reimport=True)`。

## 验收数据

| 核对项 | 本机结果 |
|---|---:|
| 远景地表覆盖范围 | 420 m × 420 m |
| 树洞内壁外包尺寸 | 33.89 × 25.48 × 32.63 cm |
| 树枝长度沿 X 轴投影 | 460.50 cm |
| 独立网格原型 | 148 |
| 去重后的三角面 | 13,441,830 |
| 实例与动画分组 | 165 |
| 原始对象和实例 | 86,137 |
| 其中由几何节点散布 | 85,297 |
| 全部实例展开后的三角面 | 1,289,072,280 |
| UE 网格资产 | 172 |
| UE 实例化静态网格组件 | 193 |
| 分片后的 UE 实例数 | 88,075 |

[reference_forest.py](reference_forest.py) 从 Blender 重新求值的依赖图提取第 100 帧所有环境对象及几何节点的实际实例变换。[validate_forest.py](validate_forest.py) 独立解析二进制数据，逐个匹配对象位置、旋转、缩放和每种原型的面数。位置最大误差 0.000987 cm，旋转缩放基向量的最大相对误差 0.000000611。导出时还对 130 条原动画轨道逐一抽查 9 帧，包含起点、落地和片尾。读回未发现零面积三角面。卷曲叶片、菌盖和地表褶皱中的平滑法线偏差计数与源网格逐项相符。

UE 侧每个静态网格分片最多 360,000 个三角面。分片会增加实例计数，同名 `prototype` 共享同一份网格。离线路径追踪应同时把 Nanite 普通回退网格和独立光追代理的目标设置为保留 100% 三角面。项目默认生成独立光追代理，忽略这一项会把树冠大片叶簇减到很少的三角面。实时预览里，巢穴的细草束单独使用全精度回退网格，防止直接跳到归巢特写时因 Nanite 页面还没加载而出现大三角片。

## 几何和运动

[export_forest.py](export_forest.py) 调用原版 `scene.Film` 构造森林，保留树干位移、树洞内壁、巢穴草屑、十颗库存橡子、远景树木、枝条、叶毯、蕨类、苔藓、蘑菇、腐殖土和拾取点周围的精细地表。第十一颗橡子和空中落叶由 [Animal](../Animal) 驱动。场景采用作者的近景枝条模型贯穿全片，避免视线转向时发生模型切换。风摆和着陆枝条下弯按原动画采样，落地枝上的 1,500 株苔藓随母枝整体运动。拾取橡子时被拨开的土粒在第 555 至 565 帧移开。

坐标由 Blender 的 `(x, y, z)` 米转换到 UE 的 `(x, -y, z) × 100` 厘米，UV 使用 `(u, 1-v)`，四元数采用 `(-x, y, -z, w)`。根据原场景的尖端轮廓生成方向修正了果壳和部分菌盖的内向法线。叶柄沿用原图集中同一取色点，重复 UV 是有意保留的。橡子的表面由顶点色和几何起伏着色，靠近旋转轴的密集顶点用于保持轮廓。

`forest.json` 的 `meshes` 每项用 `offset` 索引 `forest.bin` 内一组小端数据。每组依次写入下列数组，组间无填充。

| 数组 | 数量 | 单项布局 |
|---|---:|---|
| 顶点 | `vertices` | 位置 float3、法线 float3、UV float2、RGBA uint8，共 36 字节 |
| 索引 | `indices` | uint32，每三个组成一面 |
| 实例 | `instances` | 平移 float3、旋转 float4、缩放 float3，共 40 字节 |
| 动画 | 仅 `animated` 组 | 帧优先排列 900 帧的相同变换，各帧的数量为 `instances`，`rigid` 组每帧仅一个整体变换 |

## 材质

[forest_colors.py](forest_colors.py) 把原始 `c` 属性、局部坐标噪声和材质配色烘焙为顶点数据。除橡树叶片外，颜色采用线性反照率的平方根量化，UE 材质再将其平方，改善暗色的 8 位精度。叶片 RGB 表示原图集的乘数，Alpha 表示衰老组。树皮 Alpha 记录苔藓覆盖，腐殖土 Alpha 记录远景混合。静态和动态网格使用相同字节约定。

[prepare_textures.py](prepare_textures.py) 从原版纹理生成 UE 所用的 10 张贴图。叶片图集保留 8 个生长期和原始 UV，竖向重采样实现完整 mip 链。树皮大起伏使用真实几何，较小的起伏、表皮纤维、叶脉和泥土高度转成 DirectX 切线法线。7 个双面主材质形成 23 个实例。薄叶和小型植被使用双面植被着色，树皮逐像素混合细纹和苔藓。原始 Cycles 节点的三维噪声与透射模型采用 UE 中的近似实现，像素会随渲染器和采样设置变化。


### 橡子清漆和微表面

[seed_finish.py](seed_finish.py) 是可单独调用的 UE 编辑器脚本。它使用实例本地坐标计算三维细纹及切线斜率，坚果的细纹随果实旋转。现有关卡使用 `M_SV_SeedFinish`。果壳和杯冠共用这个主材质，由 `Polish` 区分，杯冠不涂清漆。果壳的 `CoatWeight` 和 `CoatRoughness` 分别为原作的 0.25 和 0.12。`MicroRelief` 控制额外法线起伏，设为 0 可关闭。

在独立工程根目录关闭正在写入这两个资产的编辑器进程后，选用下列一个参数运行。

| 参数 | 作用 |
|---|---|
| `-SeedFinishBuildOnly` | 只编译并保存候选主材质 `M_SV_SeedFinish`，不改变现有实例 |
| `-SeedFinishOn` | 编译候选主材质，并切换 `MI_Nut` 和 `MI_Cup` 的父材质 |
| `-SeedFinishOff` | 把这两个实例的父材质切回 `M_SV_Seed`，保留候选主材质 |

```powershell
. ./Scripts/Engine.ps1
$editor = "$(Get-SquirrelEngine)/Binaries/Win64/UnrealEditor-Cmd.exe"
$finish = "$PWD/Experiments/SquirrelView/Forest/seed_finish.py"
& $editor "$PWD/SquirrelView.uproject" /Engine/Maps/Entry "-ExecutePythonScript=$finish" -SeedFinishBuildOnly -RenderOffscreen -dx12 -sm6 -unattended -nop4 -NoSound -NoLiveCoding -NoAutoSave
```

切换时保留已有的 `Gain`、`Specular`、`Roughness` 和 `Polish` 设置。脚本完成后应看到 `SQUIRREL_SEED_READY`。移动橡子与巢内橡子共用这两个实例，重新打开关卡即可生效。单独重建全部基础材质会切回基础版，要恢复正式效果，请接着运行 `-SeedFinishOn` 和 [FinishLook.py](../FinishLook.py)。[Rebuild.ps1](../Rebuild.ps1) 已包含这两个步骤。
