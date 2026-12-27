# 松鼠移动与碰撞

[FSquirrelMovement](../../../Source/SquirrelView/SquirrelMovement.h) 由 [SquirrelPlay.cpp](../../../Source/SquirrelView/SquirrelPlay.cpp) 驱动。鼠标控制视角，WASD 按视角控制前后左右，按住 Shift 加速，空格跳跃。到树干附近按住 C 或左 Ctrl 抓树，W 向上，S 向下，A 和 D 环绕。攀爬时按空格可以蹬离树干。朝家树洞口继续上爬，松鼠会翻过树洞下缘进入巢穴。

## 连续玩一遍

1. 按 1 从树洞出发，正对洞口按住 W。沿枝前进时松鼠会顺着树枝弯曲的方向保持平衡。枝尖可以停住观察，横向走出边缘会落下。
2. 在枝尖朝邻树按空格，跨过缺口。沿邻枝靠近树干，转身面向林地，按住 C 和 S 下树。
3. 沿落叶间的空地绕到橡子向阳的一侧。靠近后对准橡子，按 E 或鼠标左键拿起。再次按 E 可以收起，Q 可以丢下。
4. 朝大橡树跑过倒木，按住 C 和 W 回到树洞，面向库存橡子按 E 存入。

按 R 重置。数字键可以分别测试各段，下表中编号从 0 开始。

| 键 | 编号 | 起点 | 可复现动作 |
|---|---:|---|---|
| 1 | 0 | 巢内 | 保持初始视角，W 约 1 秒走出树洞 |
| 2 | 1 | 主枝根部 | W 约 3.32 秒，在枝尖按空格，约 0.66 秒后落到邻枝 |
| 3 | 2 | 起跳位置 | W 和空格一起按，起跳后可松开 W |
| 4 | 3 | 邻枝 | 按 D 离枝落地，或沿枝走向邻树并按 C 和 S 下树 |
| 5 | 4 | 林地起点 | W 约 1.77 秒自动跨过低倒木，松开约 0.2 秒停在橡子前 |
| 6 | 5 | 橡子前 | 眼睛离橡子中心约 14 cm，初始视角已对准果实 |
| 7 | 6 | 家树根部 | 同时按 C 和 W 约 4.9 秒入巢，按住 Shift 约 3 秒 |

## 数据和计算

正常游玩只读取本目录随 Git 分发的 [Collision.bin](Collision.bin)，当前格式为 `SQCOL004`，大小 6,770,736 字节。UE 坐标以厘米为单位。场景由原始程序化网格和 [森林导出](../Forest/README.md) 的实例变换生成。

- [ContactCore.h](ContactCore.h) 读取三层地面高程、树根径向剖面、主枝与邻枝和倒木横截面、3,317 株树干的渐细截面，以及近处 163,454 个三角面的分层包围盒。射线查询用于地面、树木、树洞、巢穴和库存橡子。活动橡子由游戏单独处理。
- [Locomotion.h](Locomotion.h) 处理支撑、加减速、抓枝、起跳、空中转向、落地、攀爬和翻越洞口。跳跃在起跳时解算速度，重力为 981 cm/s²。相邻树枝间的顺向跳跃以原片未慢放时的 0.655 秒作为目标飞行时间。转向或横向输入可以改变落点。
- 树根处同时检查脚尖、胸口和树皮的实际截面。地面路线上用落叶实例的顶点高度估算踩实后的厚度，减少眼睛穿过叶层的情况。贴身地形与薄树枝采用简化接触面。远处树干用分段锥台近似，轻质蕨叶、飘落叶和细枝可穿过。静态碰撞不跟随风摆和枝端的微幅弯曲。
- [WoodlandRoute.h](WoodlandRoute.h) 为无传送实机回放生成与手动操作相同的输入。仅初始出生点设为 0。之后根据落脚、实际位置、物品状态和视角驱动 15 段动作。路线经过邻树、蕨丛南侧、向阳的取果点和倒木，再攀回家树。典型 60 Hz 下约 34 秒完成。

## 回归检查

在独立工程根目录用 PowerShell 7.2 或更高版本运行。默认编译器为本机 Visual Studio 2022 Community，也可以从已有 MSVC 开发环境启动。

```powershell
& ./Experiments/SquirrelView/Movement/Test-Movement.ps1
```

[Test-Movement.ps1](Test-Movement.ps1) 将独立测试程序和报告写入 `Saved/Experiments/SquirrelView/Movement/`。它直接编译游戏使用的移动代码，检查下列项目。

- 15、24、30、48、60、72、90、120、144 和 240 Hz 的移动、跳跃、近场射线、倒木和抓树测试。
- 同一组固定频率以及 7 至 62 ms 随机帧间隔下的连续输入回放。日志中的 `0 Hz` 代表随机步长。交互用反馈桩检查按键次序，最终抓取、收起和入库由 UE 实机测试确认。
- 每隔 1° 接近一次家树，检查 360 个方向的脚尖、眼睛和抓树距离。
- 12,000 次移动加射线查询的 CPU 耗时，按每次循环报告微秒。

引擎内使用 `-WoodlandTest` 运行 30、60、120 Hz 自检，成功标记为 `SQUIRREL_MOVEMENT_TEST_OK`。连续实机测试使用 `-WoodlandExercise -WoodlandTime=36`，日志应从 `WOODLAND_POINT 0` 连续到 `WOODLAND_ROUTE 15`，并输出 `WOODLAND_TEST jump=1 pickup=1 climbed=1 stored=1`。

## 重新生成

[Rebuild.ps1](../Rebuild.ps1) 已串联森林导出和碰撞生成。要单独重建，先准备原仓库的 `build/geo`、`build/track.npz` 及独立工程 `Saved/Experiments/SquirrelView/Forest/forest.json`、`forest.bin`，再从工程根目录运行以下命令。

```powershell
$src = '../squirrel-view-opus-5-6'
& "$src/.venv/Scripts/python.exe" -B ./Experiments/SquirrelView/Movement/build_contact.py --source $src
& ./Experiments/SquirrelView/Movement/Test-Movement.ps1
```

需要比对重建结果时，可给 [build_contact.py](build_contact.py) 传 `--out` 将新数据写到临时目录，并给测试脚本传 `-ContactFile` 指定该文件。原始场景和动作来自 Zambrini 的 Squirrel View，见 [MIT 许可证](../LICENSE.squirrel-view)。
