# 雪渡 · Snowford

默认仍为雪渡 8 对 8。在编辑器目标编译完成后，可以运行 [play_combined_arms.ps1](play_combined_arms.ps1) 体验每边 12 名士兵、两个小队、三辆无人支援车的独立示例。正常启动进入部署，加 `-AutoStart` 直接开战。详见[战术 AI 与编制](../../../doc/TacticalAI.md)。


直接打开 `game/HOMG2.uproject`。工程用 UE 5.8.4 验证，启动关卡和游戏默认地图均为 `/Game/Maps/Snowford/L_Snowford`，打开时视口对准村中心。全局默认模式为 `GameModeBase`，本关在 World Settings 中单独使用 `ASnowfordMode`。

维护入口见 [文档索引](../../../doc/README.md)、[玩家指令与单发 RPG](../../../doc/PlayerOrders.md) 和 [编译与回归](../../../doc/Testing.md)。

## 8 对 8 步兵歼灭战

在雪渡关卡点击「播放」或启动 Windows 版游戏，进入「战前部署」。双方各 8 人，默认分布在村镇东西两侧。点击「开始游戏」后，双方从各自的部署位置出发，自主搜索和交战。顶部显示可战斗人数和已用时间。头顶色块表示阵营，数字为队内编号，下方细条表示血量。

胜利条件为对方的可战斗人数降到零。倒地和阵亡都不计入可战斗人数。仍有队友能行动时，首次倒地者可以在 104 秒内获救并重新参战。最后一人倒地时立即结算，同一模拟步内双方全灭为平局。对局不限时。大楼和广场是可下令清理的地标，留在其中不会得分。

### 本局画质切换

进入雪渡的部署或战斗画面后，按键盘左上角的 `~` 打开游戏控制台。输入 `stat fps` 看实时帧率，输入 `stat unit` 看帧耗时。可在同一局内随时切换下列设置。

| 控制台命令 | 实际变化 |
| --- | --- |
| `SnowfordFast 3` | **雪渡默认**。动态太阳和阴影、天空光、预计算房间遮蔽和局部补光。墙洞增加附近采光，整楼倒塌撤掉室内补光 |
| `SnowfordFast 0` | 移除雪渡的临时覆盖，使用进入游戏前的引擎画质。适合对照 Epic Lumen |
| `SnowfordFast 1` | 保留 Lumen，减少反射、间接光和环境遮蔽的采样 |
| `SnowfordFast 2` | 优先帧率。保留太阳光、天空光、室内灯及动态阴影，停用动态全局光照，改用屏幕空间反射。室内和墙角较暗，画面外物体的反射可能缺失 |

[加速设置](../../Config/DefaultScalability.ini)针对 Epic 调整。1～3 档使用 TAA 并减少太阳软阴影采样，细草、屋檐及运动中的远处轮廓可能变软。2、3 档使用屏幕空间反射。保持 Nanite、虚拟阴影、植被密度、输出分辨率、屏幕百分比设置和帧率上限。引擎画质参数会影响同一进程的其他视口，停止播放时自动恢复。房间补光只作用于雪渡游戏视图。独立游戏可用 `-SnowfordFast=0` 至 `-SnowfordFast=3` 指定启动档位，原来的 `-SnowfordFast` 仍选择 1 档。

本机编辑器默认在接近 120 帧处等待。希望在编辑器中测试更高帧率时，可另输入 `t.MaxFPS 150`。这一项独立于画质开关，停止播放后仍会影响当前编辑器进程。若原值是 0，测完用 `t.MaxFPS 0` 恢复。详见[几何缓存与实战帧率](../../../doc/Testing.md#几何缓存与实战帧率)。

### 战前部署

部署期间士兵保持待机，战斗、计时和弹药消耗暂停。可以自由移动镜头，选择红蓝双方任意士兵。

1. 左键点击士兵、头顶武器标牌或顶部队员卡。左下角四个图标依次为生命值、组织度、体力和压制。鼠标停在头像、状态图标或装备上可查看中文详情。点击资料卡右上角的准星图标定位士兵。
2. 按住左键把士兵拖到新位置，松开确认。按数字键 4 查看大楼一层，按 3 查看广场，按 1 查看村心，按 0 返回全景。可以从顶部队员卡直接拖入当前画面，右键取消拖动。
3. 落点须位于村镇可通行的地面或一层，与其他士兵间距至少 1.5 米。落在屋顶、墙内、断开的区域或界面上时会提示原因，松开后回到原位。镜头可以浏览整张地图，部署受现有战斗路网限制。
4. 右下角问号图标可查看操作说明，弯箭头可撤销最近 32 次调整，环形箭头让双方恢复默认阵型，也可以撤销。按「开始游戏」锁定位置，进入战斗。按退格键会重开并返回部署，保留本次运行内已确认的开局位置。退出游戏后恢复默认阵型。

### 战中指挥

点击「开始游戏」后可指挥蓝方。红方和没有收到命令的蓝方成员继续由班组 AI 调度。开战前仍可部署双方。

| 操作 | 效果 |
|---|---|
| 左键点击模型或头顶标牌，按住左键拖框 | 选择一名或多名蓝方士兵。按住 Shift 框选可追加，Shift 点选可切换单人 |
| Ctrl 点选，Ctrl + Shift 点选 | 选择整支蓝方小队，或追加另一支小队。只包含本席可指挥的成员 |
| 按住左 Alt 查看战术分工 | 显示所属小队、队长、个人分工、备用弹匣、补给点和车辆支援对象 |
| 右键单击地面，或按 M 后左键点地 | 谨慎移动。遇敌先避险或对峙，有掩护时分段前进，到达后分散警戒 |
| 右键单击红方士兵或标牌 | 攻击按下时脚下的区域。白环保持在原处，敌人离开后不会跟随 |
| 右键点击「楼」「场」标记，或按 X 后左键指定区域 | 先清理目标周边，再进入区域驻守。大楼和广场使用各自的地标边界，普通地面使用半径 15 米的范围 |
| 选中至少一名重装兵，点击「发射 RPG」，左键指定地面或建筑墙面 | 指派一人发射一枚火箭弹。右键取消选点。数字显示所选重装兵的火箭弹总余量 |
| 点击「取消打击」 | 撤销该重装兵尚未出膛的指定打击，保留原移动或攻击任务。框选多名已接单的重装时显示「全部取消」，仅作用于选中队员 |
| 点击「自主」或按 V | 清除选中士兵的指令，交还班组 AI |
| 点空地，或在指定目标时右键取消 | 清空选择或取消本次瞄准，保留已确认的命令 |

选中单位脚下有蓝色光圈。移动和攻击的目标使用贴地的半透明白色双环，外径固定为 2.5 米，内外圈反向旋转。拉远镜头时双环随地面缩小，压低视角时会自然变扁。蓝色移动虚线和橙色攻击虚线从士兵脚下流向外圈，选中多名士兵时同一目标只显示一组双环。虚线表示指令方向，实际行进沿路网避障。点击下方的移动、攻击按钮也能指定目标。右键拖动仍用于转动相机。救援、换弹、投掷和正在进行的点射可以先完成，士兵倒地、回合结束或重新部署会清除相应命令。

指定打击独立于移动和区域攻击。绿色扇面按当前站位和遮挡估算地面射界，水平射程为 24.5 至 320 米。鼠标处会单独复查表面、射线和友军。点地面时白环贴地，琥珀色虚圈表示以该点为中心的 10 米爆炸半径。点实墙时白环贴在墙上，底部显示「墙面」和水平距离。可以直接点二楼或三楼，无需有敌军。混选时每次只指派一名能安全执行的重装兵。

确认后记录世界坐标。切换选区不影响任务。准备期间墙皮局部剥落仍可继续瞄准，目标被打穿或倒塌则取消，保留弹药。指定打击保留偏差，约 50% 的落点在 5 米内，约 90% 在 10 米内。按原始指定点到首次实际碰撞点的水平距离累计。墙边的偏射可能落到墙外。自主支援沿用独立的散布。实现和验收见[玩家指令](../../../doc/PlayerOrders.md#指定墙面与精度)。

接单后，重装兵会在能掩护发射方向的位置等待机会。当前掩体没有射界时，可以换到另一处掩体。路程太长、烟幕难以遮住全程时，会尝试先到沿途的掩体，再等下一段的烟幕。不会冲向指定点，也不会在空地停下发射。救援、近身威胁、压制、伤势、冷却和友军经过都会影响出手。准备时遇险就先中断，待安全后再尝试。只在实际发射时扣一枚并结束任务，最后一枚也可用于玩家指令。准备下一次指定打击需要重新选点。自主支援按原有规则继续，不再使用上次指定的位置。没有安全机会时可随时撤销，倒地、交还指挥、回合结束和重新部署也会清除未发射的任务。

接敌时，两种命令都保留原来的目标。近处可见威胁和多方向夹击优先打断行军。能安全退入身边的掩体就隐蔽，退路不安全时停步还击。移动组不会主动追查墙后的声响。攻击组优先处理目标区内确认的敌情，受到近身威胁时仍然先自保。保留区域指令时，士兵清理完区域会留在附近警戒。点击「自主」可让他们重新参加全队搜索。

在编辑器中运行 `HOMG2.Snowford.IntentPIE` 可验证近距离停步还击、夹击下反复下令、脱险恢复移动、区域内威胁优先级、超过三分钟仍持续作战、全队失去战斗力后的结算和平局。

在编辑器中运行 `HOMG2.Snowford.OrdersPIE` 可验证框选、预览与确认的落点、贴花尺寸与方向、重装兵地面打击与取消、广场点选二楼墙面和实际命中、取消选择、相机旋转、编队落位、攻击和重新部署。加 `-SnowfordPIEShots` 将当前视口截图保存到 `Saved/Support/Orders`。要记录指定打击，在 `-UseFixedTimeStep -FPS=30` 后附加 `-SnowfordStrikeFrames` 录制地面回合，或 `-SnowfordWallFrames` 录制墙面回合。配合 `-CombatTrace` 可用 `check_battle.py --orders-pie 日志路径` 单独核对这项测试。

### 观察操作

| 操作 | 效果 |
|---|---|
| 滚轮 | 向上滚降低高度，向下滚升高。低处细调，高处快速缩放 |
| 按住鼠标右键移动 | 左右转向，上移抬头，下移低头。可以连续越过正上方和正下方 |
| WASD，按住 Shift 加快 | W 沿视线在 XY 平面上的投影前进，S 后退，A/D 向画面左右平移。正上视或正俯视时按水平朝向前进。平移保持离地高度，越高移动越快 |
| 0 或 Home，1，3，4 | 双方开局全景、村心、广场、大楼一层。切换后继续自由移动 |
| Tab，Backspace | 战斗时隐藏或显示战场标记，重开并返回部署、更换随机种子 |
| R | 按完整建筑、一层、二层、三层循环切换，影响全村房屋的可见性 |
| 2、5、6、7、8、9 | 桥头、二楼、主街、农场、河岸、村庄鸟瞰 |
| F、G、H、J | 麦田、独立草丛、河岸香蒲、田垄 |

大楼进人后会自动隐藏上层和屋顶。按 R 可以手动剖层。上述键位只在游戏中生效，关卡编辑器的数字键书签不变。默认首局使用种子 323，双方会根据接敌情况调整进攻方向。按 Backspace 会切换到下一个种子。

### 自动观战导演

开始战斗后，停止操作相机和指令 3 秒，导演从当前相机位置接手。开局先看两队和街区。跟拍时镜头保持在同一片交战区域，靠近时从正面或斜前方看接敌一侧，双方距离缩短后尽量把两端和中间掩体留在同一画框。队形变化、其他方向离开画面过久或局部战斗结束时，镜头会后撤、拉高。结算后回到全景。

正面跟拍结束后，如果队员仍往前走、双方尚未靠近且后方视线通畅，可以补一小段身后跟拍。两次补镜至少间隔 35 秒。自动构图保留原有全景和局部俯角，超过 52° 的俯角会受限，遇到遮挡先尝试侧移。玩家手动观察和战前部署保持原来的角度范围。

| 操作 | 效果 |
| --- | --- |
| 在自动观战中按住空格 | 平滑拉高并保持全景。松开后恢复自动调度 |
| Tab | 显示或隐藏人物标牌和局部方位图，顶部人数与计时保留 |
| 按住左 Alt | 展开兵种、动作和随身弹药。松开后自动观战恢复简化标牌，金角表示重装 |
| 右键拖动、滚轮、WASD、相机书签或下达指令 | 立即接管。只移动鼠标不会打断观战 |

局部画面右上角的方位图与部署时同向，北在上。蓝红方块表示队员，短线表示移动方向，十字表示倒地。楼和场是大楼、广场。淡金区域为镜头与地面相交的范围，建筑和烟幕仍会挡住视线。全景、关闭标牌、过小窗口和右侧调试面板打开时省去方位图。

在仓库根目录启动一局。去掉 `-CombatAutoStart` 可先部署。

```powershell
$Editor = 'F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
& $Editor $Project /Game/Maps/Snowford/L_Snowford -game -windowed -ForceRes -ResX=1600 -ResY=900 -CombatAutoStart -CombatSeed=323
```

| 选项 | 用途 |
| --- | --- |
| `-NoSnowfordDirector` | 本局只手动观察 |
| `-SnowfordDirectorDebug` | 显示战场范围、交战区域和相机运动三页读数 |
| `-SnowfordDirectorPage=2` | 开启调试后从指定页进入，范围为 1 到 3 |
| `-SnowfordDirectorTrace` | 在日志记录实机相机位置、画内人数、观察区域和遮挡 |
| `-SnowfordMotionWindows=5-16+37-43` | 编辑器目标配合 Trace 录制指定时段的连续画面 |

调试面板用 PgUp、PgDn 切页，上下键滚动，左右键换边，End 收起。Insert 冻结或解冻读数，战斗继续。手动接管自动清除冻结读数。

[导演](../../Source/HOMG2/Director/BattleDirector.cpp)只通过[雪渡适配器](../../Source/HOMG2/Snowford/SnowfordDirectorAdapter.cpp)读取战场并驱动同一相机。[战场判断](../../Source/HOMG2/Director/Battlefield.cpp)观察相向移动、朝向、地形通视和两端的支援。在同一片掩体接替的队员可以自然进入画面。开火、救援和倒地都没有独立切镜指令。[构图](../../Source/HOMG2/Director/Framing.cpp)按画幅和每个人的深度安排距离，提前沿移动路线看前景。[相机运动](../../Source/HOMG2/Director/CameraMotion.cpp)连续保留位移、角速度和推拉惯性，用球形扫掠检查每一步。

旧摄影、调度和影子运行模式都已移除。旧设计及其审片工具仅用于查阅历史录像。

### 部署验收

检查时从仓库根目录执行以下命令。使用可渲染的游戏视口，测试通过控制器输入路径点选和拖放，日志末尾应有 `Deployment checks complete` 和 `failures=0`。

```powershell
$Engine = 'F:\Program Files\Epic Games\UE_5.8\Engine'
$Project = (Resolve-Path game\HOMG2.uproject).Path
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -unattended -nop4 -nosound -UseFixedTimeStep -FPS=60 -CombatDeploymentCheck
```

`-CombatDeploymentCheck` 也可用于开发版可执行文件。截图保存在运行项目的 `Saved/Support/Deployment`。将验收参数换成 `-CombatDeploymentFilm` 可记录拖动双方队员并开战的演示帧。只想让对战直接开始可使用 `-CombatAutoStart`。既有战斗回归和录制命令保留自动开战行为。

界面图集为 `/Game/Combat/UI/T_Deployment`。正常运行只需已导入的资源。如需修改原创图标，在 Python 环境安装 Pillow、NumPy 和 PyMuPDF，运行 `game/Scripts/Combat/deployment_art.py` 后用 UE Python 命令行运行 `game/Scripts/Combat/import_deployment.py` 重新导入。

### 实现范围

通用战斗模拟、状态、救援和布娃娃代码位于 `Source/HOMG2/Combat`。地图路线、目标位置、部署点和碰撞采样由 `Source/HOMG2/Snowford` 适配器提供。模拟使用实际碰撞生成的通路图和 A* 寻路，支持分组掩护、局部敌情、小队共享、体力、组织度、弹药、压制和伤员救援。

模型、步枪和基础动画沿用 UE 的 `SKM_Manny_Simple`、`Weapons/Rifle` 和 `Characters/Mannequins/Anims/Rifle`。持枪、跑步、侧移、射击叠加、换弹和受击由 `Combat/CombatRifleAnimation.cpp` 与 `Combat/CombatInfantry.cpp` 驱动。步枪声由 `Snowford/SnowfordInfantry.cpp` 配置。躯干和头顶标牌按队伍着色。

### 枪口、曳光与弹着

每次开火，`CombatFire.cpp` 的 `Fire` 先结算命中和掩体碰撞，再把同一发的枪口、射向、命中结果交给 [CombatGunEffects.cpp](../../Source/HOMG2/Combat/CombatGunEffects.cpp)。`CombatInfantry.cpp` 保留随武器闪烁的局部灯光和点射音频。枪焰迅速冷却，白烟喷出后独立随风移动。步枪与轻机枪共用材质，轻机枪的喷流更大。曳光的亮头与短尾在世界空间绘制，使用场景深度遮挡，俯视时适当放宽可见宽度。HUD 不再重复绘制子弹。

命中人物时不产生地面飞溅。已有遮挡时直接使用首个命中面。无阻挡的未命中射线从原散布点向前分段延伸，最多再查 320 米，未碰到实体时不生成弹着。这段延伸、视觉飞行时间与碎粒只影响画面。伤害、压制、弹药、视野和随机序列仍由原模拟控制。普通枪口烟和扬尘不会遮断 AI 视野。

地面分类读取炸坑系统的实际碰撞层，裸露的坑底用土色。雪渡通过 `SnowfordBattle.cpp` 提供镇中心 500 米的 `T_AtlasVillage` 地表色图，体积材质据此混合积雪和泥土颜色。道路溅起低矮的灰尘和石屑，砖石、木材和金属按命中面方向喷出不同的粉尘、碎屑或火星。近景弹痕最多保留 48 处，4 秒内淡出，普通子弹不会开挖地面。演出以战斗时钟推进，重开清空。

修改 [SmallArms.ush](../../Shaders/Combat/SmallArms.ush) 后，在 UE 内运行 [gun_effects.py](../Combat/gun_effects.py) 重新保存 `M_SmallArmsGas` 和 `M_StrikeGrain`。此着色器源码嵌入材质，单独改文本不会更新运行时资产。弹痕和曳光分别复用 `M_ImpactResidue` 和 `M_ImpactSpark`。固定视角、逐发日志和自动检查见[编译与回归](../../../doc/Testing.md#枪口和弹着实机检查)。

### 跑步和自行包扎

普通兵与重装兵共用八方向持枪跑步和步行动画。角色在连续的移动采样之间插值，按实际走过的距离播放步态。切换方向时对齐左右脚落地时刻，支撑脚的前脚掌短时固定在世界坐标。接敌跑动时会俯身。士兵可在掩体后举枪或侧伸射击，暴露受压时会卧倒，并按条件匍匐和卧射。拖拽、缩回掩体和治疗保留低姿态。

自行包扎沿用 2.55 秒的治疗时长。士兵把主武器放在身侧，低头用右手将敷料缠到左前臂，然后恢复持枪。战斗模拟当前只记录伤情，所有自行包扎统一展示在左前臂。完成后敷料留在角色身上，重新开局时清除。拖拽伤员后的急救仍使用独立的双人动作。

### 投掷物、烟幕与重装兵

每队为 8 人，其中第 4、8 号队员是重装兵，其余 6 人为普通步兵。新增重装兵追加到阵容末尾，保留原有士兵的编号与出生位置。普通步兵初始携带 4 枚手雷和 2 枚烟雾弹。重装兵携带轻机枪、背包和 RPG 发射筒，另有 4 枚手雷、3 枚烟雾弹和 8 发火箭弹。每队共 32 枚手雷、18 枚烟雾弹和 16 发火箭弹。投掷物在出手时扣除库存，救援不会补充。返库领弹时可从阵营独立的烟弹储备补充携行烟。

普通步兵使用 30 发弹匣，备弹两个弹匣，基础射速约每分钟 522 发。轻机枪使用 100 发弹箱，另带一箱，基础射速每分钟 800 发。弹药充足时普通步兵每次 3 至 5 发点射，重装兵每次 9 至 16 发压制点射。随着余量下降，士兵逐步缩短点射，最低单发。重装兵优先承担较远的支援火力，其他队员交替推进并寻找掩体。

步枪手可在低墙后举枪盲射，或蹲移到拐角，从左右侧伸枪压制。掩体保护头部、枪口射界畅通并且没有友军挡线时才开火。同小队士兵会错开点射的首发和末发，仍可同时还击。见[掩体射击和节奏](../../../doc/TacticalAI.md#掩体射击和节奏)。

以下为自主支援规则。单次指定打击的条件见[战中指挥](#战中指挥)。小队每次决策都会评估支援需求，使用道具没有每局最低数量。推进、自己开火和经过地标都不能单独触发投掷。准备动作结束时，士兵会再次检查战况、弹道与队友位置。若目标分散、队友已经隐蔽或救援中断，士兵会保留库存。

- 烟雾弹用于掩护暴露的救援、连续遭到射击或中弹的推进与撤退队员，以及被压制而停在掩体外的队友。投掷者可以向周围任一方向投出，最远约 42 米。小队在受保护队友与威胁之间选择能挡住视线的落点，沿威胁方向通常距离队友 9 至 30 米。系统检查现有烟幕及在途烟弹，普通支援将最后一枚烟雾弹留给救援、紧急情况和必要的道路穿越。
- [步兵在掩体之间移动](../../../doc/TacticalAI.md#掩体间移动与烟幕)。道路、路肩、田野和广场都按敌方视线检查。从来敌方向看，烟幕能持续遮住士兵至少六成身宽，就可以贴着烟边低姿跑过，不必等到全身都被挡住。两侧都有敌人时，两边都要有遮挡。烟不足时先在路线和敌人之间补烟，烟弹还在飞时不算遮挡。战前禁止在车道上部署步兵。
- 手雷和 RPG 可以用于目视确认的敌群、造成压制或伤害的火力点。弹量充足时，小队也会主动攻击刚观察到开火的单个敌人，或玩家指定攻击区域内已确认的守军。手雷多于 2 枚、RPG 多于 1 发时，士兵也会主动攻击自己正在瞄准的近时目视目标，无需等对方先开枪。掩体后的士兵还有 2 枚以上手雷时，可以向刚确认的单一目标主动投雷。破片手雷瞄准误差扩大 12%，烟雾弹沿用原来的投掷规则。只剩最后一枚时，保留给至少两名敌人聚集或紧急支援。爆炸按落点、距离和遮挡判定伤害与压制。
- 重装兵会在掩体后和既有的探身射击位置评估 RPG，最远考虑 320 米内的小队目视情报。确定单个目标或敌群中心后，记录原始瞄准点，再按距离、压制、情报时效与烟幕加入随机散布。选定落区后检查地形和掩体。出手前重新检查目标需求、实际弹道、正在横穿的队友与预计爆点，探身发射或取消后缩回原掩体。已有的短暂瞄准动作可以延长到完成发射，但受伤、被压制、失去视野或友军进入危险区仍会取消。
- 发射 RPG 后个人冷却 2.15 秒，隔烟压制时为 2.55 秒，手雷和烟雾弹分别为 2.65 秒和 6 秒。发射 RPG 后小队攻击道具冷却 0.55 秒，投出手雷后为 0.95 秒，烟雾弹另计 11 秒。准备动作、缩回掩体、观察战况和重新瞄准也需要时间。最多两名队员同时准备支援火力，其余队员继续掩护。一个区域已有友军准备攻击或投掷物正在飞行时，会优先选择其他目标，烟幕也不会重复预约同一需求。

手雷和烟雾弹从手中脱离后，每秒进行 120 次物理更新，受重力影响，碰到路面、墙体和角色会反弹，接触地面后会滚动减速。硬路面和软地面的回弹不同。从出手开始计时，手雷 3.15 秒后在真实位置爆炸，烟雾弹 2.85 秒后在真实位置起烟。

RPG 沿发射筒对准的方向以 225 米/秒匀速直飞，飞行中不下坠、不跟踪。连续扫掠碰撞会在第一处接触点引爆，未命中时到期移除。尾焰跟随火箭，后喷烟和沿途凝结的烟迹留在世界空间。尾迹会在约 4.6 秒内扭曲、消散。战斗烟幕独立计算遮挡，装饰性尾迹与爆炸烟尘不参与烟雾弹的视线判定。

自主 RPG 的随机瞄准偏差半径减半，调校参考为约 50% 的落点距原始瞄准点不超过 10 米，约 90% 不超过 25 米。统计以实际首次碰撞和准备时保存的瞄准点之间的水平距离为准。10 米内的落点也计入 25 米内。近距离射击时限制散布，确保发射方向朝前。伤到敌人的比例另行统计。隔烟压制采用最近目视报告，在烟里移动的敌人不会改变已选落点。小队可使用约 6 秒内的目视情报，浓烟下可延长到 18 秒。单局没有发射数量或命中率配额。

RPG 的伤害半径为 10 米，中心伤害 92，按三维距离线性递减，压制延伸到 15.5 米。硬质遮挡可以阻断效果。发射前会检查原瞄准点、散布后的目标和预估碰撞点附近的友军。自主支援保留最后一发给紧急支援或敌群。玩家指定打击可用最后一发。

烟幕会随时间扩散和消散，持续约 18 秒。浓烟阻断 AI 的直视识别。士兵仍会根据短时内最后观察到的位置继续压制射击，烟幕越浓，射击精度越低，每发子弹仍会检查墙体碰撞。头顶状态会显示投雷、投烟、发射 RPG、压制和盲射，近距离可查看剩余库存，按住左 Alt 可查看远处余量。

### 爆炸与地表破坏

- 起爆闪光、火球、碎块和余烟共用命中点。画面按[爆炸烟尘](#爆炸烟尘)的序列和发射器播放。火箭飞行尾迹按自身时间消散。
- 手雷或火箭弹贴地爆炸时，地面碰撞决定弹坑类型。空爆、撞墙和烟雾弹不会在下方地面挖坑。
- 弹坑半径随爆炸范围、伤害与对地作用强度缩放，再随机浮动 ±30%。泥地基础半径约为手雷 0.64 米、RPG 1.85 米，硬路面乘以 0.89。凹陷、坑沿、覆盖的积雪与可行走的碰撞面同时更新。弹坑保留到重新部署。爆炸碎块与场景破坏产生的实体残骸各有独立寿命。
- `DA_ImpactGround` 保存雪渡地图室外地面的分区几何。正常运行直接加载。修改道路、地面网格后用编辑器命令行 `-run=SnowfordBuild -BakeGround -nullrhi -unattended -nop4` 重新生成。材质由 `Scripts/Combat/impact_ground.py` 生成，初次导入泥土贴图使用 `Scripts/Snowford/scans.py` 缓存的 `farm_soil`，来源见 `SCANS.md`。
- 用下面的命令复查整局。日志中的 `rpg_plan` 保存原始瞄准点，`rocket` 保存真实发射射线，`rpg_accuracy` 记录碰撞误差。统计脚本独立复算距离，另列到期消失和结束时尚在飞行的弹药。测试时限只标记未完成对局，不产生胜负。

```powershell
$Editor = 'F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Out = (New-Item -Path game\Saved\Support\ImpactAudit -ItemType Directory -Force).FullName
& $Editor $Project -game -nullrhi -unattended -nosound -nop4 -NoSplash -UseFixedTimeStep -FPS=60 -CombatCheck -CombatTrace -CombatSeed=5001 -CombatRounds=32 -CombatAuditLimit=7200 "-abslog=$Out\sample_0.log"
python -X utf8 game/Scripts/Combat/check_ground_fire.py "$Out\sample" --strict --expected 32 --out "$Out\sample.json"
```

多个批次可同时把日志前缀传给 `check_ground_fire.py`。大样本回归时可加 `--accuracy-tolerance 2`，检查距原瞄准点 10 米和 25 米内的累计比例与 50%、90% 各自相差不超过 2 个百分点。这个选项只用于离线检查，不影响游戏决策。

编辑器预览在 `-CombatDeploymentCheck` 下使用 `-ProjectileView=20` 至 `24`，依次为路面 RPG、泥地 RPG、路面手雷、泥地手雷和两种坑的对比。可选 `-GroundReveal` 在预览第 2.6 秒移除当时的烟尘，只用于近看坑形。正常对战仍使用完整的烟尘寿命。

### 独立爆炸资产

打开 `/Game/Combat/FX/L_SnowfordExplosionPreview`，点「播放」。镜头对准雪地爆点，0.35 秒后自动起爆，默认保留完整余烟后重播，按 **空格** 可以随时重来。关卡只取雪渡的地表、道路与灯光，独立运行，不启动部署和交战。

预览和实战均需要[本机爆炸序列](../../../doc/Testing.md#本机爆炸序列)。点一下预览视口，用主键盘数字键直接切换。切换会停止上一个效果并重设镜头。正常对战仍使用原有数字键。

| 键 | 预览效果 | 每轮时长 |
| --- | --- | --- |
| 1 / 2 | 手雷 / RPG，按弹种选择时长和尺寸 | 17.05 秒 |
| 3 | 载具爆炸 | 17.05 秒 |
| 4 / 5 | 重炮 / 空袭 | 28 秒 |
| 6 | 烟雾弹，三种雪地白烟 | 18 秒 |
| 7 | 烟雾弹，44 个随风翻滚的烟团 | 18 秒 |

将 [BP_ProceduralExplosion](../../Content/Combat/FX/BP_ProceduralExplosion.uasset) 拖进本项目的其他关卡也可直接播放。Actor 原点是爆点，本地 Z 轴是接触面法线。蓝图只负责表现，不结算伤害或改变地形。下面的默认值适用于这个蓝图。

| 在详情面板中操作 | 效果 |
| --- | --- |
| `Auto Play`、`Auto Play Delay`、`Loop Playback` | 默认自动循环，延迟仅作用于首次播放。若由事件触发单次爆炸，关闭自动播放和循环，调用 `Play Explosion`。`Stop Explosion` 会取消等待并清除正在播放的效果 |
| `Vary Playback`、`Variation Seed` | 默认开启变化，从 0 开始，每次起爆切换序列、碎块和烟团种子。关闭变化后，同一位置和环境下可以重现指定种子。相机移动不改变本轮种子 |
| `Explosion Style` | 在其他关卡选 `Standard`、`Vehicle`、`Heavy Artillery`、`Air Bomb`、`Smoke Screen` 或 `Smoke Puffs`。雪渡战斗只按手雷、RPG、烟雾弹三种实际弹种驱动，不新增载具或支援武器 |
| `Large Blast`、`Surface`、`Wind` | 默认是泥地 RPG。关闭大爆炸可查看手雷。表面可选土壤、硬路面、其他实体表面和空气。风速使用世界坐标，单位为厘米每秒 |
| `Play Sound` | 独立蓝图默认静音，打开后沿用战斗音效 |

[自动化测试与录制](../../../doc/Testing.md#独立爆炸资产)包含固定镜头、绕拍、连续起爆、雪渡实弹命中和重新生成资产的方法。正常播放直接使用工程里的蓝图和材质。

### 场景破坏与动态掩体

代码分工、各阶段切砖预算、碰撞和日志说明见[破坏与动态掩体](../../../doc/Destruction.md)。

游戏和编辑器 PIE 在开局时读取 `Geometry/DA_Fracture`。地图适配器 `ASnowfordBattle::SetupMap` 按网格指定材质类别，共用的 `UCombatDestructionComponent` 处理受损、切口、支撑、塌落与复原。组成同一栋房屋的楼层和屋顶共用摆放原点，耐久按建筑实例独立记录。编辑器原地图不被改写。

- 木栏、木门、木箱和木柴堆直接从原始网格切出脱落三角形。手雷和 RPG 都会让这些片段飞散，剩余网格继续留在原处并可以再次受击。烟雾弹不造成结构破坏。
- 民房外墙、中心楼和独立石墙按局部受击点记录损伤。同一面墙约半米内连续命中，第一发从原表面切下 3–5 块、第二发再切下 7–9 块，空隙和边缘处按实际可用面数处理。第三发切穿局部墙体。每个砖面约 20.5 × 8.5 厘米，贯通时再分深度层。单次爆炸只计算一个直接命中的墙面，其他位置保留独立耐久。脱落砖块使用 Chaos 物理碰撞，不阻挡 AI 视线或寻路。
- 树木保留原树体和树干掩体，倒下时沿爆点和可用空间选择方向，树体本身翻倒并在落地后留下碰撞。车辆、灯杆和电线也从各自原始网格切分，碎片落地后进入场景碰撞。
- 只有建筑整体支撑不足时才触发倒塌。垂直墙面按砖行切分并按材质批量绘制，碎片按重力、旋转和简化地面反弹计算落点。楼板和屋顶单独分片，战术遮挡由保留的残墙和废墟碰撞提供。
- 原爆炸按受击前的遮挡结算。倒塌没有第二次伤害。残墙和落地碎片绕开撤离通道与人员，伤员也预留通道。能阻挡射线的残墙和废墟可继续被炸毁。
- 回合重置时还原植被、建筑、碰撞和路线图。改动可破坏建筑、树木或车辆的原始网格后，用 `-run=SnowfordBuild -BakeFracture -nullrhi -unattended -nop4` 重新烘焙网格数据。新类型还需要在地图适配器中指定类别。

编辑器命令行专项测试使用 `-game -nullrhi -CombatAutoStart -CombatFractureTest -CombatTrace -unattended -nosound`，检查日志中的 `fracture_test`。受控展示使用 `-FractureScene=1`（中心楼倒塌）、`2`（木围栏）、`3`（树干）、`4`（中心楼连续三发）或 `5`（民房连续三发），配合 `-CombatRecord` 和 `-CombatScene=27` 使用。可加 `-FractureExterior` 保持外观视角。民房近景可用 `-FractureScene=5 -CombatX=-5710 -CombatY=1340 -CombatHeight=143 -CombatYaw=109 -FractureClose -FractureExterior`。加 `-FractureReveal` 可在命中约半秒后清除这次演示的烟尘，方便检查断面。普通对局不会触发这些预设爆点。

### 爆炸烟尘

雪渡实战和独立预览共用[爆炸序列](../../Source/HOMG2/Combat/CombatBlastSheet.cpp)。运行时只加载本项目中的 [BlastSheets](../../Content/Combat/FX/BlastSheets/)，换机器时要复制该目录或按[本机爆炸序列](../../../doc/Testing.md#本机爆炸序列)重新导入。缺少必需素材时日志会报错，相应爆炸无法显示。旧版爆炸开关已经移除。

| 效果 | 片名 | 主画面跨度 | 主动画约长 | 最长一轮 |
| --- | --- | --- | --- | --- |
| 手雷 | Snap、Cinder | 9.89 米 | 4.52 秒 | 17.05 秒 |
| RPG | Snap、Cinder | 12.04 米 | 6.25 秒 | 17.05 秒 |
| 载具 | Smoulder、Ember | 11 米 | 8.94 秒 | 17.05 秒 |
| 重炮 | Shell58、Shell63 | 41.6、54.2 米 | 10.05 秒 | 28 秒 |
| 空袭 | Bomb25、Bomb61 | 53.8、64.2 米 | 12.05、11.01 秒 | 28 秒 |

- [播放组件](../../Source/HOMG2/Combat/CombatBlastVolume.cpp)按碰撞时刻选片，按弹种确定播放速度。先积分素材里的三段速度曲线，再按原始采样时刻定位相邻两帧。只有最后一段按序列进度溶解。相机切换、暂停和短时掉帧不重播已经发生的爆炸。
- [主材质](../../Shaders/Combat/BlastSheet.ush)用双向光流插值，按热度和黑体色发光。普通爆炸与大烟柱分别处理预乘透明度。起爆光晕持续 0.32 秒，局部暖光延续至 1.8 秒。重炮、空袭和载具还有短暂冷凝壳。主画面朝向镜头，受烘焙视角限制。地面投影跟随太阳方向。
- [烟团和碎块](../../Source/HOMG2/Combat/CombatEjecta.cpp)用独立种子，不消耗战斗随机数。普通地面爆炸依次叠加贴地烟浪、主体烟、烟冠、喷烟，并生成一组预热烟尘和一组延迟余烟。主画面结束后[余烟](../../Shaders/Combat/BlastPuff.ush)继续飘散。重型预设使用自己的长尾烟。爆炸发射器产生的碎块只供显示，墙体脱落、倒塌尘土和弹坑仍由破坏系统管理。
- 每个组件最多保留 16 个爆点，先保留刚起爆的闪光，再保留主画面，最后保留余烟。同一阶段优先近处。回合结束后继续播放，重新部署或主动停止时清空。
- [自动观战导演](../../Source/HOMG2/Snowford/SnowfordDirectorAdapter.cpp)从实际显示的爆点估算遮挡。主画面按当前帧读取 Snap 或 Cinder 的透明度缩略图，独立烟团沿镜头到人物的视线计算遮光。烟尘持续挡住交战区域时，相机会尝试抬升或侧移。早期导入的本机资产可[单独更新导演数据](../../../doc/Testing.md#本机爆炸序列)。
- 烟雾弹走[独立烟幕材质](../../Shaders/Combat/ScreenSheet.ush)，采用三种雪地白烟，`-HOMG2ProceduralSmoke` 可单独切换为粒子烟。`FCombatSmoke` 控制烟幕半径和密度，13 至 18 秒消散。爆炸黑烟不改变 AI 视线、伤害、压制或地形碰撞。

### 倒地与救援

负伤倒地和直接阵亡都会从当时的骨骼姿势和移动速度切换到 Manny 的 `PA_Mannequin` 物理模拟。首次倒地后有 104 秒完成救援，接近、拖拽和急救都计入时限。超时未救起或复苏后 27 秒内再次倒地会阵亡。阵亡者留在自然落地的位置。重新开局会释放拖拽约束、关闭布娃娃并恢复角色动画。

小队指派一名状态合适的队友接近伤员。两人已在安全位置时直接治疗，受威胁时先拖到路边掩体或安全地形再放下。拖拽和救治会复核位置、通视和遮挡，短时受阻后继续。普通士兵需要 11.5 秒有效治疗时间，医疗兵需要 5.98 秒。详细规则见[通用战术 AI](../../../doc/TacticalAI.md#地图与行动)。按 Backspace 可随时重开。

### 虚拟阴影贴图

[项目渲染配置](../../Config/DefaultEngine.ini)将 Nanite 的流送页池设为 96 MiB，根页单独分配。这一项影响所有关卡。扩建地图、换用高密度资产或测试其他地图时，请按[几何缓存与实战帧率](../../../doc/Testing.md#几何缓存与实战帧率)复测。

[DefaultScalability.ini](../../Config/DefaultScalability.ini) 为项目的 High 和 Epic 阴影档各预留 1,024 个虚拟阴影物理页。建筑、人物和树木继续投影。方向光阴影细节偏移、过滤采样与引擎自动调节保持各档原值。大范围改灯、加密植被或调整镜头后，按[阴影与光照显存复测](../../../doc/Testing.md#阴影与光照显存复测)检查快速缩放时的请求量和空闲页数。

雪渡的 `HarvestGrass` 实例接受场景光照和其他物体的阴影，自身不投影。[grass.py](grass.py) 在生成时关闭草丛投影，[CombatGround.cpp](../../Source/HOMG2/Combat/CombatGround.cpp) 在加载已有地图、登记弹坑影响范围内的植被时应用相同设置。直接播放即可生效，无需重建地图。

爆炸点光源的六向投影会放大大量田草实例的显存开销。排查时应在雪渡主地图中对比 [RPG 命中前后的显存](../../../doc/Testing.md#雪渡主地图的爆炸显存)，独立预览关卡没有这些田草。

雪村的建筑、地形、道路和其他静态投影网格使用 Nanite，碰撞回退网格保留原始三角形。田草保留四档 LOD 和原有风摆，树冠沿用遮罩材质。导入器会设置参与 Nanite 渲染的材质。已有生成数据时，可用 `-run=SnowfordBuild -UpgradeShadows` 单独升级静态资产，保留关卡布局和材质节点。

### 混合光照

[预计算脚本](bake_indirect.py)按原始楼层网格切片，在两个高度估计环境遮蔽，沿 24 个水平方向采样门窗可见度，用门楣上方的墙区分房间。材质为 Window 的窗玻璃允许漫射光进入。每个样本占四字节，间隔约 15 厘米。12 种民房与中央大楼的结果保存在 [Rooms.bin](../../Content/Maps/Snowford/Lighting/Rooms.bin)，同一户型的不同朝向共用数据。只在改动建筑、门窗、家具布局或预计算方式后运行 `python -B game/Scripts/Snowford/bake_indirect.py`。移动已有房屋无需重烘焙。新增户型时同步检查 [SnowfordLighting.cpp](../../Source/HOMG2/Snowford/SnowfordLighting.cpp) 的户型编号、楼面高度和楼层数。

[渲染扩展](../../Source/HOMG2Volumes/Private/SnowfordIndirect.cpp)在不透明材质绘制后、雾和透明烟尘之前，按像素的世界位置、法线、表面颜色查表增加漫反射亮度。只有房屋内部使用这部分近似。场景中真实投影继续由动态阴影负责。3 档没有 Lumen 的多次反弹及离屏反射，室内明暗、木材颜色和废墟细节可能与 0 档不同。画面临时隐藏屋顶不触发结构破坏。参见[破坏响应](../../../doc/Destruction.md#破坏后的光照)和[验证步骤](../../../doc/Testing.md#混合光照与破坏复测)。

### 如何摆放掩体

开局时 `ASnowfordBattle::SetupMap` 用村庄现有模型补上两侧田界、木柴堆、停靠车辆和广场的矮石墙。它们只出现在游戏世界，编辑原地图时不会多出永久物件。之后 `SurveyCover` 从可达位置向四周检测几何体。添加新掩体时让网格体启用查询碰撞并阻挡 Visibility，在背后留出步兵活动空间，再重新播放。无需标记掩体点。只作装饰的植被、细柱和有较大空隙的栏杆不能稳定遮住身体。扫描范围是交战的村心和东西两侧进场区。爆炸破坏会局部复查穿过受损区域的通路，增加破口和出口节点，撤销失效的掩体预留，并为残墙重新采样射界。

一人目击后全队共享最后观测位置。同队按距离、能否遮住蹲姿的头部和两肩、可见射界及队友预留位置选择掩体。过低或挡不住来敌方向的物件会被跳过。矮墙允许起身射击，高墙需要侧面可通行的探身位置。若视线被挡，压制射击只能朝短时记忆位置开火，每发再次检测碰撞。

大楼近距离（约 18 米内）的脚步和枪声会让同楼敌人进入“室内接敌”状态。AI 记住声音的大致方位，沿通路寻找门口，直到目视到敌人。声音线索不会当成可见目标。越过墙体的射击仍被碰撞射线阻挡，探身射击需要实际看到目标。如果室内已目视到近距离敌人、附近又没有可用掩体，普通步兵会完成一轮 3 至 5 发点射，重装兵完成一轮 9 至 16 发压制点射后重新判断状态；队友横穿枪线时会立即中断。两组交替推进，最多两人留在有效的远程火力点。后撤、换弹、包扎和施救仍由伤情、压制和体力等状态触发。

### 步枪点射

武器使用 120 Hz 固定时钟，按武器发射间隔累计每发的计划时间。倒地、友军横穿枪线或对局结束可以中断。弹药消耗、碰撞、压制、枪口光和后坐逐发处理。符合原有录音节奏与长度时播放整段，其他组合按每次实际发射播放录音中的最后一发。

音频资产在 `Content/Maps/Snowford/Audio`。如需重制，先用带 NumPy 和 SciPy 的 Python 执行 `game/Scripts/Snowford/rifle_sounds.py`，再用该项目的 UnrealEditor-Cmd 和 `-run=pythonscript -script=<同一脚本的绝对路径>` 导入。正常游玩直接使用已生成的 uasset。

### 连续运镜检查

编辑器目标可按战斗时间录制一段连续画面。下例按每秒 30 帧录制第 4 至 40 秒，保存 640×360 JPEG、清单和日志。使用 `-CleanView` 可以隐藏整个 HUD，包含方位图。

```powershell
& .\game\Scripts\Snowford\run_director_selfcheck.ps1 -Seeds 323 -DurationSeconds 45 -MotionWindows '4-40'
$Log = (Get-ChildItem game\Saved\Logs\DirectorAuto-*-Seed323.log | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
python -m pip install --target game\Saved\MotionDeps Pillow imageio-ffmpeg
$env:PYTHONPATH = (Resolve-Path game\Saved\MotionDeps).Path
python -B -X utf8 game\Scripts\Snowford\export_motion.py $Log --out ([IO.Path]::ChangeExtension($Log, 'mp4'))
```

`Saved/Snowford/Motion/<运行编号>/manifest.csv` 记录异步写入结果。用 `sample` 对齐 `camera` 与 `motion_frame` 两种记录，`engineframe`、`seq` 和时间交叉核对。每个 `seq` 代表一段运镜意图，`cut=1` 记录实际切镜，`phase=rear` 表示身后补镜。画框内的 `blue` 与 `red` 统计投影位置，未扣除建筑遮挡。看遮挡请结合 `light` 和连续画面。旧版的事件评分、切点和投掷物覆盖标准不适用于此导演。

### 实时帧间隔和声音

在编辑器的游戏模式下，`-SnowfordDirectorTrace -SnowfordDirectorAudit=45` 会在运行约 45 秒后退出，可用时长为 5 到 600 秒。另加 `-SnowfordDirectorAudio` 可从导演接管开始录制 UE 主混音到 `game/Saved/Snowford/DirectorAudio/时间戳/Master.wav`。本次后台录音临时允许非焦点窗口发声。正常启动无需这些参数。不要把另一次运行的 WAV 当成连续截图的同步音轨。

```powershell
$Editor = 'F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Log = Join-Path (Split-Path $Project) 'Saved\Logs\DirectorAudit.log'
& $Editor $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -SnowfordMaxFPS=165 -unattended -nosplash -CombatAutoStart -CombatTrace -CombatSeed=527 -SnowfordDirectorDebug -SnowfordDirectorTrace -SnowfordDirectorAudit=45 -SnowfordDirectorAudio -AudioMixer '-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0' '-ExecCmds=au.NeverDisableSubmixes 1' "-abslog=$Log"
python -B -X utf8 game\Scripts\Snowford\analyze_director.py --timing $Log
```

单独测量导演开销时，仅保留 `-SnowfordDirectorAudit=45` 即可定时退出。关掉 `-SnowfordDirectorTrace`、`-CombatTrace`、截图和录音可减少额外开销。对比手动相机时再加 `-NoSnowfordDirector`。运行 `python -B -X utf8 game\Scripts\Snowford\analyze_director.py --timing $Log` 可读取两种模式的计时。`tickms` 计入同步调用 `Director.Tick` 的时间，包括当帧启用的诊断工作。`dt` 是进入本次更新时的上一帧间隔。两次运行看到的场景可能不同。

若要核对同一局的声音和画面，改用 `-SnowfordDirectorTake`，不要与固定步长、`-NoSound`、`-SnowfordMotionWindows` 或其他抓帧工具混用。以下命令沿用上段的 `$Editor` 和 `$Project`。UE 开发版的 `-muteaudio` 只在主混音之后静音扬声器，供后台录制使用，不是正常游玩参数。

```powershell
$Log = Join-Path (Split-Path $Project) ('Saved\Logs\DirectorTake-' + (Get-Date -Format yyyyMMdd-HHmmss) + '.log')
& $Editor $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1280 -ResY=720 -SnowfordMaxFPS=60 -unattended -nosplash -CombatAutoStart -CombatSeed=323 -CombatTrace -SnowfordDirectorTrace -SnowfordDirectorAudit=75 -SnowfordDirectorTake -AudioMixer -muteaudio '-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0' '-ExecCmds=showhud,au.NeverDisableSubmixes 1' "-abslog=$Log"
python -B -X utf8 game\Scripts\Snowford\export_motion.py $Log --live --out ([IO.Path]::ChangeExtension($Log, 'mp4'))
```

`--live` 只读该次录制目录中的 `take_*.jpg` 与 `Master.wav`。按提交画面的墙钟时间 `wall` 重排到每秒 60 个输出采样点，保留长帧，不插值、不拉伸声音。60 不是游戏实测帧率。缺失帧号、重复时间、录制未结束、混音与墙钟总长相差超过 0.10 秒会拒绝导出。抓屏本身会降低速度，不用这段视频衡量正常运行帧率。

真实时钟下报告的是导演接管期间的相机更新频率和帧间隔分布。固定步长只反映指定的采样率。两者都不测量显示器实际呈现时间。日志中的 `Snowford MaxFPS=165 source=command` 表示本次启动的上限。

### 复测

只检查观战接管时，运行 `game/Scripts/Snowford/run_director_selfcheck.ps1 -SkipReplay`。已编译可加 `-SkipBuild`，只录制可加 `-SkipTests`。其他战斗检查按需单独运行。

```powershell
$Engine = 'E:\UE_5.8\Engine'
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Checks = (New-Item -ItemType Directory -Force game\Saved\Snowford\Skirmish).FullName
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -unattended -nosound -UseFixedTimeStep -FPS=60 -CombatCameraCheck "-abslog=$Checks\mainkeys.log"
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -unattended -nosound -UseFixedTimeStep -FPS=60 -CombatTrace -CombatSupportTest "-abslog=$Checks\support.log"
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -unattended -nosound -UseFixedTimeStep -FPS=60 -CombatCheck -CombatPhysics -CombatTrace -CombatSeed=323 -CombatRounds=12 "-abslog=$Checks\mainrounds.log"
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -unattended -nosound -UseFixedTimeStep -FPS=60 -CombatTrace -CombatEvacTest "-abslog=$Checks\rescue.log"
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -unattended -nosound -UseFixedTimeStep -FPS=60 -CombatTrace -CombatEvacTest -CombatDropTest "-abslog=$Checks\interrupted.log"
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -RenderOffscreen -unattended -nosound -UseFixedTimeStep -FPS=60 -windowed -ForceRes -ResX=1600 -ResY=900 -CombatCameraCheck "-abslog=$Checks\shadow.log"
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -unattended -nosound -UseFixedTimeStep -FPS=60 -CombatCheck -CombatTrace -CombatCQBProbe "-abslog=$Checks\cqb.log"
python game\Scripts\Snowford\check_battle.py --support "$Checks\support.log" --cqb "$Checks\cqb.log" --evac "$Checks\rescue.log" --interrupted "$Checks\interrupted.log" --shadows "$Checks\shadow.log"
```

用相同种子在三档帧率下检查前脚掌着地滑动、髋部高度、绷带位置和治疗后持枪状态。运行时使用上文的 `$Engine`、`$Project` 和 `$Checks`。

```powershell
foreach ($Rate in 30,60,120) {
    & "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -nullrhi -nosound -unattended -nop4 -UseFixedTimeStep "-FPS=$Rate" -CombatPoseTrace -CombatSeed=323 -benchmark -benchmarkseconds=11 -seconds=11 "-abslog=$Checks\stance$Rate.log"
}
python game\Scripts\Snowford\check_animation.py $Checks
```

投掷专项测试使用实际决策和出手代码，检查长时间安静推进、单次近失、过期情报、救援取消、友军闯入落点等情形。物理检查还会在两个采样位置之间放置 2 厘米厚的碰撞板，检查高速直射、拦截、反弹、停稳、引信和爆炸位置。多局检查按人核对每次准备、取消、出手和局末余量，允许全局零投掷。另检查射击间隔、掩体预留、缩回后的遮挡、室内接敌和救援顺序。保留 `-CombatPhysics` 会照常推进 Chaos 物理。省略它时只加速测试战斗逻辑。县道测试预设倒地时刻，单独验证物理落地、拖拽、急救和中断松手。给 `-CombatEvacTest` 加上 `-CombatRescueWindowTest` 可验证倒地 30 秒后才派人救援，以及无人救援时超过本局首次倒地时限（默认 104 秒）才阵亡。阴影测试必须使用实际渲染。下例录制默认高空视角 17 秒的 UE 主混音到 `Master.wav`，并保留每次开火的记录。后台录制使用的音量选项只对本次命令生效。

```powershell
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -RenderOffscreen -unattended -windowed -ResX=768 -ResY=432 -ForceRes -AudioMixer -CombatAudio -CombatTrace -CombatScene=0 -CombatListen=1000 -CombatFrames=510 "-CombatRecord=$Checks\Sound" "-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0" "-ExecCmds=au.NeverDisableSubmixes 1,t.MaxFPS 60" "-abslog=$Checks\Sound.log"
```

## 战斗声音

枪声、手雷爆炸、RPG 爆炸与发射声经过共用的 `/Game/Combat/Support/SM_Combat` 混音。手雷与 RPG 各有三种音色，变化使用独立的表现层计数，不消耗 AI 随机序列。原始音频由 `Scripts/Combat/combat_audio.py` 生成，使用 48 kHz 单声道 PCM，未使用硬削波或双曲正切饱和。素材在合成后保留峰值余量，混音里的数字限幅器使用 −11 dB 阈值、5 ms 前瞻和 120 ms 释放，只在声源叠加过强时起作用。限幅设置同时保存到资产的 `Settings` 属性，确保重开编辑器和打包后生效。

`CombatAcoustics.cpp` 统一定义观战相机与声源之间的三维距离曲线，包含高度差。距离增加时，音量与低通截止频率持续下降。爆炸的高频衰减比枪声更快，保留低沉的主体。播放中的声音也随镜头移动变化。AI 听觉、射程与射击间隔由战斗模拟维护，声音表现不参与这些判定。800 发/分钟的连发在 PCM 内保持每发 3,600 个采样，即 75 ms。

重新制作音频先用普通 Python 运行 `Scripts/Combat/combat_audio.py`，再用 UE 的 PythonScript 命令运行同一脚本导入资产。原有的 `rifle_sounds.py` 和 `support_media.py` 也调用相同的声音生成方法。

编辑器专用参数 `-CombatMixCheck` 会冻结测试局的 AI，用真实观战相机依次验证 12 米、70 米、260 米高度、260 米水平距离、爆炸尾音中途拉高镜头，以及十六路枪声与四次爆炸同时播放。使用实时 `-AudioMixer`、`-CombatRecord=目录` 和 `-ExecCmds="au.NeverDisableSubmixes 1,t.MaxFPS 60"` 录制，约 54 秒，结果是 UE 主混音的 `Master.wav`。这个参数只用于显式开启的编辑器验收，不进入玩家流程。

## 冬季田间植被

麦秆、叶片、穗头和草丛用封闭截面生成。近景能看见折断的秆节、弯叶、细芒和倒伏的秸秆。田垄与地面积雪共用方向和轮距，车辙处降低株高并保留缺口。休耕田上的散生草丛按斑块分布。植被批量实例化，四档几何随屏幕占比切换，远处的小草按距离剔除。材质 `M_WinterFibre` 以第二套 UV 存储弯曲幅度和相位，根部固定。风摆在 54 米外停用。

模型位于 `/Game/Maps/Snowford/Geometry/HarvestGrass`，本次调整限于地表植被。树冠的细枝和松针仍使用原有遮罩材质。对比图和环绕视频在 `artifacts/Snowford/Grass`。

## 冬季光照与地表

关卡使用斜向冬日阳光、天空漫射和固定曝光。中央大楼一层的房间与走廊用 12 盏短距离矩形光模拟天花板反射，不额外投射动态阴影。地表保留积雪、露出的土壤、路肩雪带和轮迹，彩钢屋面按坡面和波纹分布积雪。烘焙参数在 `geo.py`、`surfaces.py` 和 `valley.py`，灯光设置由 `SnowfordBuildCommandlet.cpp` 统一维护。

[项目画质配置](../../Config/DefaultScalability.ini) 在 0、1 档可使用 Lumen，雪渡默认 3 档使用[混合光照](#混合光照)。High、Epic 的 Lumen 表面缓存图集边长为 2,048 像素。Epic 的屏幕探针辐射缓存每个探针使用 16 × 16 的方向采样，与 High 相同。原有卡片密度、探针数量和光源设置保持不变。Cinematic 档保留引擎预算。修改档位配置后重启编辑器即可验证，不用重新烘焙灯光或地表。

执行下方的 `build.py` 会同时生成 `Saved/Snowford/winter.json`。已有雪渡地图只需刷新灯光与这 22 张地表相关贴图时，可在 `-run=SnowfordBuild` 后加上 `-RefreshWinter`。同时传入 `-LightOnly` 只更新光照。两种方式都保留原有建筑、道路网格和相机书签。

## 编辑

村心为坐标原点。向东为正 X，向南为正 Y。地形覆盖 X、Y 各正负 100,000 厘米，外侧山坡是无碰撞远景。县道含路肩宽 8.4 米，两条车道各约 3.4 米。河道中心线长约 2.66 千米。河桥在原点西侧约 435 米、南侧约 356 米。

在世界大纲的 `05 Village` 下可按院落选中建筑。楼层和屋顶独立保存。移动一整栋时要同时选择所属楼层与屋顶。树、芦苇和田间残茬用实例化静态网格体批量放置。地表采用 64 个连续地形网格，每块 250 米。可按路径调整网格、材质与灯光。

关卡有 64 栋住宅、1 栋三层公共楼、43 间附房、6 个农场棚和 3 组粮仓。门洞及多层建筑的楼板开口是实际几何。楼层剖视只控制显示，隐藏的层仍保留碰撞。房门以敞开姿态固定。水面、车辆为场景布置。

## 重新生成

正常编辑和播放只使用 Content 内的资产，无需 Python 或联网。以下步骤只用于重新制作地图。重新导入会覆写同名地图及生成资产，保留手工编辑请先另存副本。先关闭正在运行的编辑器，从仓库根目录执行。

```powershell
$Engine = 'F:\Program Files\Epic Games\UE_5.8\Engine'
$Project = (Resolve-Path game\HOMG2.uproject).Path
& "$Engine\Build\BatchFiles\Build.bat" HOMG2Editor Win64 Development "-Project=$Project" -WaitMutex -NoHotReloadFromIDE
python -m pip install -r game\Scripts\Snowford\requirements.txt
python game\Scripts\Snowford\scans.py
python game\Scripts\Snowford\build.py
python game\Scripts\Snowford\bake_indirect.py
python game\Scripts\Snowford\verify.py
python game\Scripts\Snowford\check_grass.py
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -run=SnowfordBuild -nullrhi -nosound -unattended -nop4 -NoShaderCompile
```

使用 Python 3.13 验证。材质原图来自 Poly Haven 的 CC0 扫描，来源和作者见 [SCANS.md](SCANS.md)。制作工具把中间文件写入 `game/Saved/Snowford`，编辑器命令只读取这份中间数据。关卡中使用的树木枝条、草叶、建筑、家具、道路和车辆几何由本目录的脚本生成。复测日志和统计结果默认写入 `game/Saved/Snowford/Skirmish`。

| 文件 | 用途 |
|---|---|
| build.py、geo.py | 视角、灯光、场景和网格数据 |
| valley.py、farms.py | 地貌、田界、道路、桥、水面和农场 |
| buildings.py、village.py | 分层建筑、房间、楼梯和院落 |
| surfaces.py、patina.py、trees.py、props.py | 材质、积雪、植被和街道细节 |
| verify.py | 地图边界、道路采样、入口净空和楼梯几何检查 |
| grass.py、check_grass.py | 枝叶截面、田间分布、各档网格封闭性和根部位置检查 |
| Source/SnowfordEditor | 仅编辑器使用的 UE 资产导入命令 |
| Source/HOMG2/Combat | 步兵战斗、掩体决策、救援、动画和布娃娃 |
| Source/HOMG2/Snowford | 关卡适配、路线采样、观战相机和楼层控制 |

## 引擎截图

```powershell
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -RenderOffscreen -unattended -nosound -windowed -ForceRes -ResX=2560 -ResY=1440 -SnowfordShots=1234567890 -SnowfordWarmup=84
```

截图保存为 `game/Saved/Snowford/View_*.png`。加上 `-SnowfordFrames=120` 可按每段 120 帧保存带运镜的 PNG 序列。关闭截图参数时，游戏不自动拍摄或退出。
