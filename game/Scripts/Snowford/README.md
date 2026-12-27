# 雪渡 · Snowford

直接打开 `game/HOMG2.uproject`。工程用 UE 5.8.4 验证，启动关卡和游戏默认地图均为 `/Game/Maps/Snowford/L_Snowford`，打开时视口对准村中心。原菜单和 M1 试验场保留在 `/Game/Maps/M1`。本关在 World Settings 中单独使用 `ASnowfordMode`。

维护入口见 [文档索引](../../../doc/README.md)、[玩家指令与单发 RPG](../../../doc/PlayerOrders.md) 和 [编译与回归](../../../doc/Testing.md)。

## 8 对 8 步兵歼灭战

在雪渡关卡点击「播放」或启动 Windows 版游戏，进入「战前部署」。双方各 8 人，默认分布在村镇东西两侧。点击「开始游戏」后，双方从各自的部署位置出发，自主搜索和交战。顶部显示可战斗人数和已用时间。头顶色块表示阵营，数字为队内编号，下方细条表示血量。

胜利条件为对方的可战斗人数降到零。倒地和阵亡都不计入可战斗人数。仍有队友能行动时，倒地者可以在 60 秒内获救并重新参战。最后一人倒地时立即结算，同一模拟步内双方全灭为平局。对局不限时。大楼和广场是可下令清理的地标，留在其中不会得分。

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
| 右键单击地面，或按 M 后左键点地 | 谨慎移动。遇敌先避险或对峙，有掩护时分段前进，到达后分散警戒 |
| 右键单击红方士兵或标牌 | 攻击按下时脚下的区域。白环保持在原处，敌人离开后不会跟随 |
| 右键点击「楼」「场」标记，或按 X 后左键指定区域 | 先清理目标周边，再进入区域驻守。大楼和广场使用各自的地标边界，普通地面使用半径 15 米的范围 |
| 选中至少一名重装兵，点击「发射 RPG」，左键指定地面或建筑墙面 | 指派一人发射一枚火箭弹。右键取消选点。数字显示所选重装兵的火箭弹总余量 |
| 点击「取消打击」 | 撤销该重装兵尚未出膛的指定打击，保留原移动或攻击任务。框选多名已接单的重装时显示「全部取消」，仅作用于选中队员 |
| 点击「自主」或按 V | 清除选中士兵的指令，交还班组 AI |
| 点空地，或在指定目标时右键取消 | 清空选择或取消本次瞄准，保留已确认的命令 |

选中单位脚下有蓝色光圈。移动和攻击的目标使用贴地的半透明白色双环，外径固定为 2.5 米，内外圈反向旋转。拉远镜头时双环随地面缩小，压低视角时会自然变扁。蓝色移动虚线和橙色攻击虚线从士兵脚下流向外圈，选中多名士兵时同一目标只显示一组双环。虚线表示指令方向，实际行进沿路网避障。点击下方的移动、攻击按钮也能指定目标。右键拖动仍用于转动相机。救援、换弹、投掷和正在进行的点射可以先完成，士兵倒地、回合结束或重新部署会清除相应命令。

指定打击独立于移动和区域攻击。绿色扇面按当前站位和遮挡估算地面射界，水平射程为 24.5 至 320 米。鼠标处会单独复查表面、射线和友军。点地面时白环贴地，琥珀色虚圈表示以该点为中心的 10 米爆炸半径。点实墙时白环贴在墙上，底部显示「墙面」和水平距离。可以直接点二楼或三楼，无需有敌军。混选时每次只指派一名能安全执行的重装兵。

确认后记录世界坐标。切换选区不影响任务。准备期间墙皮局部剥落仍可继续瞄准，目标被打穿或倒塌则取消，保留弹药。指定打击保留偏差，约 50% 的落点在 10 米内，约 90% 在 20 米内。按原始指定点到首次实际碰撞点的水平距离累计。墙边的偏射可能落到墙外。自主支援沿用独立的散布。实现和验收见[玩家指令](../../../doc/PlayerOrders.md#指定墙面与精度)。

接单后，重装兵会在正常作战中等待安全机会，利用当前掩体、探身射击位置或无威胁时的短暂停步。不会为完成任务冲向目标。救援、近身威胁、压制、伤势、冷却和友军经过都会影响出手。准备时遇险就先中断，待安全后再尝试。只在实际发射时扣一枚并结束任务，最后一枚也可用于玩家指令。准备下一次指定打击需要重新选点。自主支援按原有规则继续，不再使用上次指定的位置。没有安全机会时可随时撤销，倒地、交还指挥、回合结束和重新部署也会清除未发射的任务。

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

战斗开始后，镜头操作闲置 3 秒，导演接管当前观察相机。WASD、滚轮、右键拖动或跳转预设机位可立即接手。只移动鼠标不会打断导演。战前部署和战中指挥操作保持不变。

在仓库根目录执行以下命令可以直接观看一场战斗。去掉 `-CombatAutoStart` 可先部署。帧率上限只对本次启动生效，不写入本地配置。实际帧率取决于场景和硬件。

```powershell
$Editor = 'E:\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
& $Editor $Project /Game/Maps/Snowford/L_Snowford -game -windowed -ForceRes -ResX=1600 -ResY=900 -SnowfordMaxFPS=165 -CombatAutoStart -CombatSeed=3607 -SnowfordDirectorDebug
```

| 选项 | 用途 |
|---|---|
| `-NoSnowfordDirector` | 本次运行只手动观察 |
| 不加版本参数 | 导演 v2：默认选题与镜内调度，仍然使用玩家相机。想看干净画面只需去掉 `-SnowfordDirectorDebug` |
| `-SnowfordDirectorV1` | 仅使用摄影 v1，作为同场战斗的对照 |
| `-SnowfordStageShadow` | v1 实播，v2 独立推演；后者不控制相机，不能当成实拍 |
| `-SnowfordStageStoriesOnly` / `-SnowfordStageMotionOnly` | 分别只启用 v2 选题或 v2 调度；二选一 |
| `-SnowfordStageNoRisk` / `-SnowfordStageNoAid` / `-SnowfordStageNoEcho` | 对照用：分别停用投射分级、救援提前解锁、地点和人物回访 |
| `-SnowfordStageNoArc` / `-SnowfordStageNoPan` / `-SnowfordStageNoPassage` | 对照用：分别去掉短弧、定点摇摄、净空穿越和前景擦边候选，不取消遮挡检查 |
| `-SnowfordStageNoDepth` | 不试长焦纵深构图；普通肩拍、双人和远景仍可入选 |
| `-SnowfordDirectorLegacy` | 摄影 v1 之前的旧版导演驱动相机 |
| `-SnowfordDirectorShadow` | 旧版驱动，v1 在内存中独立推演。配合 Trace 看 `shadow=1`，不能拿影子计划当成实机画面 |
| `-SnowfordDirectorDebug` | 开启七页中文导演面板，默认从故事线开始。无需启用日志 |
| `-SnowfordDirectorPage=3` | 配合调试开关选择启动页（1～7），这里是选镜页 |
| `-SnowfordDirectorTrace -CombatTrace` | 记录镜头和战斗事件。日志用全局士兵 ID，游戏标牌用队内编号 |
| `-SnowfordDirectorCapture` | 编辑器目标下按事件截图，便于排查构图 |
| `-SnowfordMotionWindows=5-16+37-43` | 配合逐帧日志记录指定时段的连续画面 |

**读导演面板**：`PgUp` / `PgDn` 循环翻页，`↑` / `↓` 滚动，`←` / `→` 把面板放到左或右侧，`End` 收起或展开。按 `Insert` 冻结同一时刻的所有页面，再按恢复。帧率始终实时更新。冻结不暂停战斗、不接管相机，手动夺回相机或重新部署会清除快照。调试键仅在开启面板后生效。

| 页 | 如何读数 |
|---|---|
| 1 故事线 | 当前问题、行动标识、要交代与已确认的事实、尚未核实的战区、播出时间线。镜内续拍不是直切 |
| 2 交火 | 原目标、当前关联者、反打许可、最后开火对象、最近来袭、持续入画时间及待核战区 |
| 3 选镜 | 同一问题的守、走、切三方案，分数、机位卡和被拒原因。通过许可不等于最终胜出 |
| 4 可读性 | 当前几何投影与持续读图分开。人物 0.20 秒、关系 0.30 秒、结果 0.40 秒、战线 0.50 秒。读到行动不代表读到战果 |
| 5 运镜 | 轨道、进度、计划与实机位姿差、线速、角速、加速度、参照画速与制动。切点不跨帧求导 |
| 6 节奏 | 五态热度、预测、预算与预留、实际切点计数、持镜保护、短组冷却 |
| 7 投射 | 当前及近期投射与救援，实际出手、接收窗口、取消、漏证、受击名单和已读伤者 |

复查时可按 `Insert` 停住读数，先从第 1 页确认人物与行动，再翻到第 3、4 页核对选择与实际画面。标题中蓝红编号是队内编号，ID 是日志里的全局编号。实现见[调试读数](../../Source/HOMG2/Snowford/SnowfordDirectorDebug.cpp)与[面板绘制](../../Source/HOMG2/Snowford/SnowfordHUD.cpp)。

**默认导演 v2**：[入口](../../Source/HOMG2/Snowford/SnowfordPhotography.cpp)只读 Combat 见证。先看[局面变化](../../Source/HOMG2/Snowford/SnowfordStageFacts.cpp)，再按[篇幅和关系](../../Source/HOMG2/Snowford/SnowfordStageEdit.cpp)判断值得留多久。队形分开、同向接应、相向运动、换弹与来火、掩护失效等都可成为问题，不需要等爆炸触发。14 张机位卡仍提供角度和退路；[镜内调度](../../Source/HOMG2/Snowford/SnowfordStageEntry.cpp)还会比较从哪一端看、是否要打开第二层。机身和视线各有时钟，人物自己完成交接也可以守住机位。所有方案共用[剪辑许可](../../Source/HOMG2/Snowford/SnowfordPhotographyEdit.cpp)：五秒内普通剪辑至多两切，安全恢复与结算例外但仍计数。

第 1 页的 L0–L4 是篇幅上限：记录、顺带入画、一笔、可展开、局势转折，不是承诺切镜。第 5 页分开显示机身与视线进度、原地对照和预计显露；第 7 页分开显示投射风险、实际受击者和已读伤者。无直接风险的随手一发不为它跨区，拖行或治疗已读清时释放独占，不等动画播完。未确认的猜测不能计为接手或战果。详见[实装说明](../../../doc/snowford-staging/07-部署与实测.md)。

投射分别记录准备、出手、落区和真实受击。RPG 尽量在同一角度交代射手和落区；需要接收侧时，只有来弹、落区、人物和剩余时长都可用才切。手雷按引信计时，不按首次落地计时。墙边的投手和接收侧能讲清行动时，不强追小弹体。烟尘、掩体和树冠会否决机位；没有足够画面证据的伤亡不能记作已看清。相关阈值和失败退路见[设计案](../../../doc/雪渡镇自动导演摄影系统设计案.md)。

`proposal` 按 `decision_id` 对比候选；`plan` 记录提交理由、轨道、代价和 `edit_id`；`evidence` 用 `engineframe` 对接相机实况，`valid` 是当前所需事实是否齐全，`learned` 是已满足持续阈值的事实；`predicted_vs_observed` 汇报实际受击与确认名单。不要用 `plan_id` 或 `thread` 的变化代替切镜次数，也不要把原瞄准目标当作受击对象。老版保留在 [SnowfordDirector.cpp](../../Source/HOMG2/Snowford/SnowfordDirector.cpp) 供同条件对照。

同一投射或救援用 `event_uid` 串联，`proof_id` 指向这一拍的证据。近处主要人物看 `near`，另一名指定对象看 `secondary`，两者在接收侧可能是同一人；`actor` 是行动方，`aimed` 是原瞄准者。用全局 ID 的位掩码查 `participant_mask`（画面参照）、`affected`（实际受击）、`eligible_victims`（尚未再受伤或被救起）、`victim_frame`（当帧可辨）和 `observed_victims`（逐人连续读足 0.40 秒）。新伤不能为旧伤续时，过去已看清的结果不撤回。不能将两人各出现 0.20 秒拼成一个已读结果。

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

每次开火，`CombatBattle.cpp` 的 `Fire` 先结算命中和掩体碰撞，再把同一发的枪口、射向、命中结果交给 [CombatGunEffects.cpp](../../Source/HOMG2/Combat/CombatGunEffects.cpp)。`CombatInfantry.cpp` 保留随武器闪烁的局部灯光和点射音频。枪焰迅速冷却，白烟喷出后独立随风移动。步枪与轻机枪共用材质，轻机枪的喷流更大。曳光的亮头与短尾在世界空间绘制，使用场景深度遮挡，俯视时适当放宽可见宽度。HUD 不再重复绘制子弹。

命中人物时不产生地面飞溅。已有遮挡时直接使用首个命中面。无阻挡的未命中射线从原散布点向前分段延伸，最多再查 320 米，未碰到实体时不生成弹着。这段延伸、视觉飞行时间与碎粒只影响画面。伤害、压制、弹药、视野和随机序列仍由原模拟控制。普通枪口烟和扬尘不会遮断 AI 视野。

地面分类读取炸坑系统的实际碰撞层，裸露的坑底用土色。雪渡通过 `SnowfordBattle.cpp` 提供镇中心 500 米的 `T_AtlasVillage` 地表色图，体积材质据此混合积雪和泥土颜色。道路溅起低矮的灰尘和石屑，砖石、木材和金属按命中面方向喷出不同的粉尘、碎屑或火星。近景弹痕最多保留 48 处，4 秒内淡出，普通子弹不会开挖地面。演出以战斗时钟推进，重开清空。

修改 [SmallArms.ush](../../Shaders/Combat/SmallArms.ush) 后，在 UE 内运行 [gun_effects.py](../Combat/gun_effects.py) 重新保存 `M_SmallArmsGas` 和 `M_StrikeGrain`。此着色器源码嵌入材质，单独改文本不会更新运行时资产。弹痕和曳光分别复用 `M_ImpactResidue` 和 `M_ImpactSpark`。固定视角、逐发日志和自动检查见[编译与回归](../../../doc/Testing.md#枪口和弹着实机检查)。

### 跑步和自行包扎

普通兵与重装兵共用八方向持枪跑步和步行动画。角色在连续的移动采样之间插值，按实际走过的距离播放步态。切换方向时对齐左右脚落地时刻，支撑脚的前脚掌短时固定在世界坐标。跑步使用原始站姿，接敌时继续站姿跑向掩体，抵达后下蹲。拖拽、缩回掩体和治疗保留低姿态。

自行包扎沿用 2.55 秒的治疗时长。士兵把主武器放在身侧，低头用右手将敷料缠到左前臂，然后恢复持枪。战斗模拟当前只记录伤情，所有自行包扎统一展示在左前臂。完成后敷料留在角色身上，重新开局时清除。拖拽伤员后的急救仍使用独立的双人动作。

### 投掷物、烟幕与重装兵

每队为 8 人，其中第 4、8 号队员是重装兵，其余 6 人为普通步兵。新增重装兵追加到阵容末尾，保留原有士兵的编号与出生位置。普通步兵初始携带 4 枚手雷和 2 枚烟雾弹。重装兵携带轻机枪、背包和 RPG 发射筒，另有 4 枚手雷、3 枚烟雾弹和 8 发火箭弹。每队共 32 枚手雷、18 枚烟雾弹和 16 发火箭弹。投掷物在出手时扣除库存，救援不会补充，重新开局才会重置。

步枪和轻机枪都按每分钟 800 发处理。普通步兵每次 3 至 5 发点射，重装兵每次 6 至 9 发压制点射。重装兵优先承担较远的支援火力，其他队员交替推进并寻找掩体。

以下为自主支援规则。单次指定打击的条件见[战中指挥](#战中指挥)。小队每次决策都会评估支援需求，使用道具没有每局最低数量。推进、自己开火和经过地标都不能单独触发投掷。准备动作结束时，士兵会再次检查战况、弹道与队友位置。若目标分散、队友已经隐蔽或救援中断，士兵会保留库存。

- 烟雾弹用于掩护暴露的救援、连续遭到射击或中弹的推进与撤退队员，以及被压制而停在掩体外的队友。投掷者可以向周围任一方向投出，最远约 42 米。小队在受保护队友与威胁之间选择能挡住视线的落点，沿威胁方向通常距离队友 9 至 30 米。系统检查现有烟幕及在途烟弹，最后一枚烟雾弹留给救援或紧急情况。
- 手雷和 RPG 可以用于目视确认的敌群、造成压制或伤害的火力点。弹量充足时，小队也会主动攻击刚观察到开火的单个敌人，或玩家指定攻击区域内已确认的守军。手雷多于 2 枚、RPG 多于 1 发时，士兵也会主动攻击自己正在瞄准的近时目视目标，无需等对方先开枪。库存降低后继续按敌群、敌方火力和玩家攻击指令决定使用。只剩最后一枚时，保留给至少两名敌人聚集或紧急支援。爆炸按落点、距离和遮挡判定伤害与压制。
- 重装兵会在掩体后和既有的探身射击位置评估 RPG，最远考虑 320 米内的小队目视情报。确定单个目标或敌群中心后，记录原始瞄准点，再按距离、压制、情报时效与烟幕加入随机散布。选定落区后检查地形和掩体。出手前重新检查目标需求、实际弹道、正在横穿的队友与预计爆点，探身发射或取消后缩回原掩体。已有的短暂瞄准动作可以延长到完成发射，但受伤、被压制、失去视野或友军进入危险区仍会取消。
- 发射 RPG 后个人冷却 2.15 秒，隔烟压制时为 2.55 秒，手雷和烟雾弹分别为 3.2 秒和 6 秒。发射 RPG 后小队攻击道具冷却 0.55 秒，投出手雷后为 1.2 秒，烟雾弹另计 11 秒。准备动作、缩回掩体、观察战况和重新瞄准也需要时间。最多两名队员同时准备支援火力，其余队员继续掩护。一个区域已有友军准备攻击或投掷物正在飞行时，会优先选择其他目标，烟幕也不会重复预约同一需求。

手雷和烟雾弹从手中脱离后，每秒进行 120 次物理更新，受重力影响，碰到路面、墙体和角色会反弹，接触地面后会滚动减速。硬路面和软地面的回弹不同。从出手开始计时，手雷 3.15 秒后在真实位置爆炸，烟雾弹 2.85 秒后在真实位置起烟。

RPG 沿发射筒对准的方向以 225 米/秒匀速直飞，飞行中不下坠、不跟踪。连续扫掠碰撞会在第一处接触点引爆，未命中时到期移除。尾焰跟随火箭，后喷烟和沿途凝结的烟迹留在世界空间。尾迹会在约 4.6 秒内扭曲、消散。战斗烟幕独立计算遮挡，装饰性尾迹与爆炸烟尘不参与烟雾弹的视线判定。

RPG 调校目标为约 50% 的落点距原始瞄准点不超过 20 米，约 90% 不超过 50 米。统计以实际首次碰撞和准备时保存的瞄准点之间的水平距离为准。20 米内的落点也计入 50 米内。近距离射击时限制散布，确保发射方向朝前。伤到敌人的比例另行统计。隔烟压制采用最近目视报告，在烟里移动的敌人不会改变已选落点。小队可使用约 6 秒内的目视情报，浓烟下可延长到 18 秒。单局没有发射数量或命中率配额。

RPG 的伤害半径为 10 米，中心伤害 92，按三维距离线性递减，压制延伸到 15.5 米。硬质遮挡可以阻断效果。发射前会检查原瞄准点、散布后的目标和预估碰撞点附近的友军。自主支援保留最后一发给紧急支援或敌群。玩家指定打击可用最后一发。

烟幕会随时间扩散和消散，持续约 18 秒。浓烟阻断 AI 的直视识别。士兵仍会根据短时内最后观察到的位置继续压制射击，烟幕越浓，射击精度越低，每发子弹仍会检查墙体碰撞。头顶状态会显示投雷、投烟、发射 RPG、压制和盲射，近距离可查看剩余库存，按住左 Alt 可查看远处余量。

### 爆炸折射与地表破坏

- 起爆白闪同步触发局部空气折射。RPG 的折射持续约 0.168 秒，手雷约 0.133 秒。编辑器对照测试可加 `-NoImpactRefraction`。
- 手雷或火箭弹贴地爆炸时，地面碰撞决定材质。硬路面抛出较短程的碎块，泥地溅出更远的碎土。空爆、撞墙和烟雾弹不会在下方地面挖坑。
- 弹坑半径随爆炸范围、伤害与对地作用强度缩放，再随机浮动 ±30%。泥地基础半径约为手雷 0.64 米、RPG 1.85 米，硬路面乘以 0.89。凹陷、坑沿、覆盖的积雪与可行走的碰撞面同时更新。弹坑和落地碎块保留到重新部署。
- `DA_ImpactGround` 保存雪渡地图室外地面的分区几何。正常运行直接加载。修改道路、地面网格后用编辑器命令行 `-run=SnowfordBuild -BakeGround -nullrhi -unattended -nop4` 重新生成。材质由 `Scripts/Combat/impact_ground.py` 生成，初次导入泥土贴图使用 `Scripts/Snowford/scans.py` 缓存的 `farm_soil`，来源见 `SCANS.md`。
- 用下面的命令复查整局。日志中的 `rpg_plan` 保存原始瞄准点，`rocket` 保存真实发射射线，`rpg_accuracy` 记录碰撞误差。统计脚本独立复算距离，另列到期消失和结束时尚在飞行的弹药。测试时限只标记未完成对局，不产生胜负。

```powershell
$Editor = 'F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Out = (New-Item -Path game\Saved\Support\ImpactAudit -ItemType Directory -Force).FullName
& $Editor $Project -game -nullrhi -unattended -nosound -nop4 -NoSplash -UseFixedTimeStep -FPS=60 -CombatCheck -CombatTrace -CombatSeed=5001 -CombatRounds=32 -CombatAuditLimit=1200 "-abslog=$Out\sample_0.log"
python -X utf8 game/Scripts/Combat/check_ground_fire.py "$Out\sample" --strict --expected 32 --out "$Out\sample.json"
```

多个批次可同时把日志前缀传给 `check_ground_fire.py`。大样本回归时可加 `--accuracy-tolerance 2`，检查距原瞄准点 20 米和 50 米内的累计比例与 50%、90% 各自相差不超过 2 个百分点。这个选项只用于离线检查，不影响游戏决策。

编辑器预览在 `-CombatDeploymentCheck` 下使用 `-ProjectileView=20` 至 `24`，依次为路面 RPG、泥地 RPG、路面手雷、泥地手雷和两种坑的对比。可选 `-GroundReveal` 在预览第 2.6 秒移除当时的烟尘，只用于近看坑形。正常对战仍使用完整的烟尘寿命。

### 独立爆炸资产

打开 `/Game/Combat/FX/L_SnowfordExplosionPreview`，点「播放」。镜头对准雪地爆点，0.35 秒后自动起爆，每 4 秒重播，按 **空格** 可以随时重来。关卡只取雪渡的地表、道路与灯光，独立运行，不启动部署和交战。

将 [BP_ProceduralExplosion](../../Content/Combat/FX/BP_ProceduralExplosion.uasset) 拖进本项目的其他关卡也可直接播放。Actor 原点是爆点，本地 Z 轴是接触面法线。蓝图只负责表现，不结算伤害或改变地形。下面的默认值适用于这个蓝图。

| 在详情面板中操作 | 效果 |
| --- | --- |
| `Auto Play`、`Auto Play Delay`、`Loop Playback` | 默认自动循环，延迟仅作用于首次播放。若由事件触发单次爆炸，关闭自动播放和循环，调用 `Play Explosion`。`Stop Explosion` 会取消等待并清除正在播放的效果 |
| `Vary Playback`、`Variation Seed` | 默认开启变化，从 0 开始，每次起爆换一组喷土、碎块和烟团参数。关闭变化后，同一位置和环境下可以重现指定种子。相机移动不改变本轮种子 |
| `Large Blast`、`Surface`、`Wind` | 默认是泥地 RPG。关闭大爆炸可查看手雷。表面可选土壤、硬路面、其他实体表面和空气。风速使用世界坐标，单位为厘米每秒 |
| `Smoke Width Scale`、`Smoke Rise Scale`、`Smoke Density Scale` | 默认依次为 1.00、0.78、1.36，分别调节烟柱的横向展开、抬升和烟芯浓度 |
| `Play Sound`、`Ground Colour` | 独立蓝图默认静音。预览关卡里的实例另绑定雪渡地表颜色图，供雪粉取色 |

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

雪渡 RPG、手雷与独立蓝图默认共用 4 秒的粒子和体积烟效果。碰撞位置、法线、地表和风决定运动方向。起爆时短促白闪照亮周围，空气折射与喷土同时出现，火星遇到实体熄灭，碎块会在地面或墙面弹跳。低位尘土和雪粉向外铺开，黑烟沿喷土的分叉抬升、回卷、随风漂移。约 2.73 秒开始整体淡出。战术烟雾弹的视线遮蔽和爆炸伤害另行计算。

- [CombatEffectsComponent.cpp](../../Source/HOMG2/Combat/CombatEffectsComponent.cpp) 的 `RenderImpactLights` 复用短时点光源，所有爆炸闪光均关闭动态投影。命中陡峭接触面或蓝图的 `Solid Surface` 时，[M_ImpactFlash](../../Content/Combat/Support/M_ImpactFlash.uasset) 按爆点和法线保留正面直射光，在爆点后方 6 至 15 厘米内衰减到零。这个平面近似不处理墙角、孔洞和其他独立遮挡物。地面命中复用同一盏灯时清除遮光材质。
- [CombatEjecta.cpp](../../Source/HOMG2/Combat/CombatEjecta.cpp) 生成喷流、碎块和火星。[CombatBlastVolume.cpp](../../Source/HOMG2/Combat/CombatBlastVolume.cpp) 根据喷流方向布置烟团，并补充贴地灰尘和较慢抬升的烟根。随机数只用于初始化运动参数。近景泥地 RPG 的一次录制中有 42 股喷流、186 个碎块、112 个火星和 64 个烟尘粒子。
- [ImpactVolume.cpp](../../Source/HOMG2Volumes/Private/ImpactVolume.cpp) 调度 [ImpactGas.usf](../../Shaders/Combat/ImpactGas.usf)，将粒子写入三维密度场并计算向阳面和天空方向的遮光。每次起爆沿用选定的网格。爆点共享 96³ 涡流场，[显存与耗时](../../../doc/Testing.md#gpu-与显存)列出选档规则和测试条件。
- [ProceduralBlast.ush](../../Shaders/Combat/ProceduralBlast.ush) 在粒子占据的空间内沿视线采样，按场景深度截断，合成烟尘、泥土与火光。修改后运行 [procedural_blast.py](../Combat/procedural_blast.py) 重新生成 `/Game/Combat/Support/M_ProceduralBlast`，步骤见[维护生成资产](../../../doc/Testing.md#维护生成资产)。
- 视觉验收需要启用渲染。`-nullrhi` 仅用于不依赖画面的逻辑检查。观察实际挖坑、积雪和碎块碰撞时请用[雪渡地面命中](../../../doc/Testing.md#雪渡地面命中)的专项镜头。

#### 完整流体诊断

`-HOMG2HighCostBlast` 启用保留的完整流体求解器。下列参数、长尾烟寿命和读回检查只用于这个模式。RPG 和手雷的余烟上限分别为 42 秒和 23 秒。回合结束后余烟继续演化，重新部署时清空。详细网格见[完整体积流体诊断](../../../doc/Testing.md#完整体积流体诊断)。

- `CombatBlastVolume.h` 中的 `HotPhaseDurationScale` 统一控制黄色火焰、火星和周围的暖光，持续时间为原来的 1.5 倍。火星遇到实体后仍会熄灭，浓烟也能遮住火焰。白闪、碎石和烟尘按原来的速度变化。
- `Source/HOMG2Volumes` 在 PostConfigInit 注册计算着色器。主游戏模块保持原有加载顺序。`Shaders/Combat/ImpactGas.usf` 在起爆后的前 0.31 秒注入热烟，随后卷入的低位尘土最迟在 1.62 秒停止注入。中央烟气随浮力向上运动，较重的尘土相对气流下沉并沿地面向外铺开。停止注入后，GPU 归约抑制重采样造成的烟量增长。
- `CombatBlastVolume.cpp` 从关卡获取太阳方向和局部表面高度，使用战斗风向移动计算域。近档 RPG 的采样分辨率为 96 × 96 × 80，手雷为 64 × 64 × 56。高度场是爆点周围 31.2 米见方的静态采样，仅存每列一处表面。多层室内、房檐和移动遮挡物仍会有近似误差。
- 每场战斗共享一份 96 × 96 × 96 的三维涡流细节。三个方向的首尾采样面逐点相同。各个爆点独立输送局部位移，四个尺度的细节随烟体变形。远处或时间较长时，细小烟丝逐步混入空气。
- `M_ImpactSmoke` 沿视线积分，分别使用朝太阳和朝天空的光学厚度计算受光。场景深度只截断视线，不重新分配整条射线上的采样点。二维噪声只负责错开相邻像素的采样起点。投影贴花仅用于爆点表面的灼痕。
- 体积速度场在起爆后的前段注入两个时序错开的回卷层。中心上升流负责把热烟从内部顶出，上部回卷负责把烟团向外翻开，边缘回流和重力碎块负责形成回落层。诊断日志中的 column、rise、outward 和 return 分别记录中心烟量占比、中心上升速度、外侧向外速度和外侧回流速度。
- 材质参数 `SootSunResponse` 控制炭黑颗粒受日光照射时的亮度。默认 0.31，取值越小，向阳面的亮边越暗。烟与扬尘混合时按两者的消光贡献过渡，亮边的衰减强于暗部漫反射。此参数不改变太阳、场景曝光、火焰发光或气体运动。
- 使用编辑器 Python 脚本 `Scripts/Combat/impact_detail.py`、`impact_sparks.py`、`impact_smoke.py` 和 `ordnance_flow.py` 生成细节、火星、爆炸烟和尾烟材质。正常游玩使用已导入的资源。调整材质脚本后需重新生成对应资源。
- 视觉计算需要 GPU。使用 `-nullrhi` 的测试仍可检查武器与伤害判定。只有显式传入 `-BlastInspect` 时才读回体素数据，检查三轴接缝、黑烟与尘土的重心、冷却、风向和衰减。

从仓库根目录运行下面的编辑器测试可复核完整流体模式的翻卷、扩散方向、衰减、手雷及回合结束后的余烟。每次在 `game/Saved/Support/SupportUse` 下生成新的结果目录。视角 9 用于绕拍，11 用于近景，13 测试墙面碰撞，14 测试三团烟重叠。17、18、19 分别为路面俯视、火星近景和楼前雪地。加上 `-SparkClip` 可加密起爆阶段的采样。视角 8、9、18 和 19 可用 `-PlumeYaw=112` 指定跟拍起始方位，光照、弹道和随机种子保持不变。楼前建议用 `-PlumeYaw=-42` 避开屋顶。预览使用预设接敌条件和镜头，正常游戏不触发。

```powershell
$Editor = 'F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$Out = (New-Item -Path "game\Saved\Support\SupportUse\$Stamp" -ItemType Directory -Force).FullName
$Render = @('-game','-RenderOffscreen','-windowed','-ForceRes','-ResX=640','-ResY=360','-unattended','-nop4','-nosound','-UseFixedTimeStep','-FPS=60','-CombatDeploymentCheck','-CombatTrace','-ProjectileQuick','-HOMG2HighCostBlast','-BlastInspect')
foreach ($i in 8,12,14,15,16,20,21,22,23) {
    & $Editor $Project @Render "-ProjectileView=$i" "-ProjectileFramesDir=$Out\frames\$i" "-abslog=$Out\plume_$i.log"
    if ($LASTEXITCODE) { throw "View $i failed" }
}
python -B game\Scripts\Combat\check_impact.py --dir "$Out" --burst
if ($LASTEXITCODE) { throw 'Smoke checks failed' }
```

### 倒地与救援

负伤倒地和直接阵亡都会从当时的骨骼姿势和移动速度切换到 Manny 的 `PA_Mannequin` 物理模拟。倒地后有 60 秒完成救援，接近、拖拽和急救都计入时限。超时未救起或复苏后 27 秒内再次倒地会阵亡。阵亡者留在自然落地的位置。重新开局会释放拖拽约束、关闭布娃娃并恢复角色动画。

小队指派一名状态合适的队友去接近伤员。救援者沿实际地形寻找能同时保护两人的位置，抓住伤员的上身，倒退拖行并放下。路线上通过的拐点会留给伤员依次通过。掩护方向取自伤员中弹时的来袭方向。急救前和施救中都会检查两人是否离开道路、掩体能否遮挡、伤员实际躯干是否在预定位置附近。完整物理模拟还会检查头、骨盆、双脚是否离开路面。连续满足条件 3.2 秒才能复苏。如果找不到合适位置、施救者失去行动能力或掩护失效，救援会中断，仍有时间时再尝试。按 Backspace 可随时重开。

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

大楼近距离（约 18 米内）的脚步和枪声会让同楼敌人进入“室内接敌”状态。AI 记住声音的大致方位，沿通路寻找门口，直到目视到敌人。声音线索不会当成可见目标。越过墙体的射击仍被碰撞射线阻挡，探身射击需要实际看到目标。如果室内已目视到近距离敌人、附近又没有可用掩体，普通步兵会完成一轮 3 至 5 发点射，重装兵完成一轮 6 至 9 发压制点射后重新判断状态；队友横穿枪线时会立即中断。两组交替推进，最多两人留在有效的远程火力点。后撤、换弹、包扎和施救仍由伤情、压制和体力等状态触发。

### 步枪点射

武器使用 120 Hz 固定时钟，每隔 9 个时钟发射一发，射速为 800 发/分钟。每轮 3 至 5 发，弹匣不足 3 发时先回到掩体换弹。倒地、友军横穿枪线或对局结束可以中断。弹药消耗、碰撞、压制、枪口光和后坐逐发处理。每轮用一个可中断的音频组件播放对应发数的非循环音效，避免帧率和混音缓冲区改变枪声间距。每种长度有三个变体。48 kHz 的音频中相邻两发相隔 3600 个采样点。高空观战保留方向和距离感，音量随距离缓慢减小。

音频资产在 `Content/Maps/Snowford/Audio`。如需重制，先用带 NumPy 和 SciPy 的 Python 执行 `game/Scripts/Snowford/rifle_sounds.py`，再用该项目的 UnrealEditor-Cmd 和 `-run=pythonscript -script=<同一脚本的绝对路径>` 导入。正常游玩直接使用已生成的 uasset。

### 连续运镜检查

在编辑器目标下同时启用 `-SnowfordDirectorTrace` 和 `-SnowfordMotionWindows=5-16+37-43`。时间使用战斗秒数，各段左闭右开。指定时段的每个导演采样会请求一张 640×360 JPEG，写入 `Saved/Snowford/Motion/<运行编号>`，包括转场、直切和投掷物跟随。请求随渲染命令排队，避免新窗口首张照片误采上一帧。若前一请求在下一次请求抵达前仍未拿到画面，清单会记为 `missing_readback`。先按 Slate back buffer 的实际视口尺寸异步读回，去除各行末尾的对齐填充，再缩放并交给 ImageWriteQueue 后台压缩和写盘。建议以 1280×720 或 1600×900 的 16∶9 视口录制。旧采集器在视口比读回纹理大时，可能只在左上角留有有效画面。光流工具会拒绝这种样本，请用修复后的采集器重录后再做画面对照。待读回最多 3 帧、待写入最多 8 帧，超出时会明确记录丢帧原因。每次采集结束会生成 `manifest.csv`。日志中的 `sample` 将相机记录与图片一一对应，`engineframe`、战斗时间和镜头序号还会交叉核对。异步写入完成顺序可能变化，检查工具会按采样号配对并恢复相机顺序。停机时先完成已提交的绘制，再解除 back buffer 回调并排空最后一帧读回，不修改全局 `framegrabber.framelatency`。读回仍会增加 GPU 和内存带宽开销，压缩与写盘则在后台进行，因此采集帧率或丢帧情况应以实际日志为准。不要与单张采样参数 `-SnowfordDirectorCapture` 一起用。正常游玩无需启用。需要无标记录像时，可在命令中加入 `'-ExecCmds=showhud'` 关闭本次运行的 HUD。

下面的命令从仓库根目录运行，只在本地安装分析工具的依赖。已有 NumPy 和 OpenCV 可跳过安装。用浏览器打开输出的独立 HTML。空格播放，左右键逐帧，点击曲线或异常时间可直接定位。CSV 提供逐帧数据。

```powershell
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Log = Join-Path (Split-Path $Project) 'Saved\Logs\MotionStudy.log'
& 'E:\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1280 -ResY=720 -CombatAutoStart -CombatTrace -CombatSeed=318 -benchmark -fps=30 -seconds=44 -unattended -nosplash -NoSound -SnowfordDirectorTrace '-SnowfordMotionWindows=5-16+37-43' "-abslog=$Log"
python -m pip install --target game\Saved\MotionDeps numpy opencv-python-headless Pillow imageio-ffmpeg
$env:PYTHONPATH = (Resolve-Path game\Saved\MotionDeps).Path
python -B -X utf8 game\Scripts\Snowford\review_motion.py $Log
```

切点、采样缺口、特征点不足会使对应光流数据留空。光流按屏宽每秒计算，包含画面内物体和部分 HUD 的运动。主体位移测量同一名士兵的屏幕投影变化。相机速度为 cm/s，水平和俯仰转速为度/秒。CSV 中 `change` 为相邻帧速度向量差的模（m/s），`turn` 为转速向量差的模（度/秒）。这两项比较时应固定采样帧率。检查台不测实时渲染掉帧。

检查台可以从发射、等待穿烟、再次举筒、松手、第二次来袭、爆炸、倒地、治疗、跟随跃进、迎面跟拍、障碍前制动及直切处跳转。`smoke_wait` 只记录留在射手身上的时长，不计入弹体入画时长。`fallen` 是镜头内正在关注的倒地者编号，缺省为 -1。事件时间来自控制器采样时的战斗时钟，同一帧中稍后更新的渲染特效可能先于相机记录一帧出现。普通留镜相邻两帧转速向量差超过 6°/秒会标记，普通留镜或转场的光流中位数连续 0.15 秒高于每秒 0.8 个屏宽会标记。两项均为本项目在 30 Hz 下的复看提示。先复看原速片段，再按帧检查烟尘和掩体，避免把士兵自己的动作误判成相机抖动。

用同一组依赖导出原速无声录像。单片依次连接选取的时间窗。并排版要求两份日志具有相同的显式战斗种子、分辨率和整数固定帧率，按战斗时间对齐共同采集的帧。左侧是旧版，右侧是新版。对照时可以加上 `--verify-combat`，按事件类型逐条核对共同录像结束前的战斗记录。两份日志均需启用 `-CombatTrace`。种子相同也可能因战斗逻辑或时钟变化产生不同战局。请先设置 `$Log` 为新日志的路径。如有同样方法采集的旧版日志，设置 `$Reference` 后再运行第二条命令。

```powershell
python -B -X utf8 game\Scripts\Snowford\export_motion.py $Log --out game\Saved\Snowford\DirectorReview\Director.mp4
python -B -X utf8 game\Scripts\Snowford\export_motion.py $Log --reference $Reference --verify-combat --blind-review --out game\Saved\Snowford\DirectorReview\Comparison.mp4
```

加入 `--blind-review` 会在并排录像旁边生成 `Comparison.blind.html`。把 HTML 与 MP4 放在同一个文件夹里，用浏览器打开 HTML。页面随机分配 A 和 B，隐藏对照栏，直接裁出同一条视频的左侧或右侧。用 A、B 键切换同一时刻的机位，空格播放，左右键逐帧，再点「揭晓版本」。原画面中的游戏界面保持不变。

### 实时帧间隔和声音

在编辑器的游戏模式下，`-SnowfordDirectorTrace -SnowfordDirectorAudit=45` 会在运行约 45 秒后退出，可用时长为 5 到 600 秒。另加 `-SnowfordDirectorAudio` 可从导演接管开始录制 UE 主混音到 `game/Saved/Snowford/DirectorAudio/时间戳/Master.wav`。本次后台录音临时允许非焦点窗口发声。正常启动无需这些参数。不要把另一次运行的 WAV 当成连续截图的同步音轨。

```powershell
$Editor = 'E:\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Project = (Resolve-Path game\HOMG2.uproject).Path
$Log = Join-Path (Split-Path $Project) 'Saved\Logs\DirectorAudit.log'
& $Editor $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -SnowfordMaxFPS=165 -unattended -nosplash -CombatAutoStart -CombatTrace -CombatSeed=527 -SnowfordDirectorDebug -SnowfordDirectorTrace -SnowfordDirectorAudit=45 -SnowfordDirectorAudio -AudioMixer '-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0' '-ExecCmds=au.NeverDisableSubmixes 1' "-abslog=$Log"
python -B -X utf8 game\Scripts\Snowford\analyze_director.py --save $Log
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

在仓库根目录运行下面的命令。测试使用编辑器目标，在本地生成日志，最后由 Python 读取。正常游玩无需执行。

导演专项自检会编译编辑器目标，运行导演自动化测试和烟雾视线检查，再用固定种子渲染完整对局。它会生成逐帧导演日志、镜头统计、异常截图和截图联络表。日志包含镜头编号、阶段、参与士兵、相机位移速度、水平与俯仰转速、实际切镜标记、构图入画率、遮挡原因、投掷物屏幕位置和火箭距离。RPG 与手雷都会检查从准备、出手、飞行到爆炸的连续性。自检会在投掷物丢失、爆炸后出现异常跳动或支持测试失败时退出。

分析器会按镜头阶段统计直切频率、短镜头、速度突变、移动方向反转、转场峰值速度、构图丢失时长和局部跳区。它还会将异常帧加入联络表，避免只看平均值掩盖单次故障。可以单独复查已有日志。投掷物检查使用单轮日志。专项自检还会检查逐帧数据缺失、明显速度突变和未直切时的大幅反向。分析器对普通留镜的转速差按实际采样间隔折算到每秒，超过 180°/秒² 时报警，其中包括减速和转场落地的第一帧。启动剪辑工具前可以先运行 `python -B -X utf8 game\Scripts\Snowford\test_director_review.py` 验证离线检查。若两个准备镜头复用同一事件标识，或出手、飞行、爆炸的时间早于对应的准备镜头，检查会报告事件标识和时间。

摄影 v1 与导演 v2 均按实际换画面记录切点，包括从同一发弹体的出手切到接收侧或后果。开场首次取镜单列。连续横移、同一构图内带出同伴或等待举筒不算切。滚动 5 秒最多 2 切，只有确实失构、碰撞或结算可例外；救援、发射和短组都计入总数。安全恢复后至少 1.60 秒不做普通补切。运动时优先完成已确定的单程轨迹，人物收枪、换姿或另一区有人开火不会单独触发追随。当前画面能交代动作时可以继续留镜。

**v2 逐拍审片**：自检默认 `-DirectorMode Staging`，可换 `Photography`（v1）、`StoriesOnly`、`MotionOnly`、`StageShadow`、`Legacy` 或 `Shadow`。同一固定步长、种子和布局成对复测：

```powershell
$Check = 'game\Scripts\Snowford\run_director_selfcheck.ps1'
& $Check -Seeds 3607 -DurationSeconds 120 -MotionWindows '4-119' -CleanView -DirectorMode Photography
& $Check -Seeds 3607 -DurationSeconds 120 -MotionWindows '4-119' -CleanView -DirectorMode Staging -SkipBuild -SkipTests
$Logs = Get-ChildItem game\Saved\Logs\DirectorAuto-*-Seed3607.log | Sort-Object LastWriteTime -Descending
python -B -X utf8 game\Scripts\Snowford\staging_audit.py $Logs[0].FullName --reference $Logs[1].FullName --strict --timeline --pixels --out game\Saved\Editorial\Staging\Review
```

打开输出的 `index.html`，按镜头种类或局次选片，点击缩略图定位到调度起幅。点击镜号或曲线定位，空格播放，左右方向键逐帧。原始 JPEG 需保留在本机。无图复测可省去 `--pixels --timeline`。如比较 v1 与 `StageShadow`，用 `--verify-live` 逐帧核对实播相机；另用 `--shadow` 只查内存推演，不用实拍图替它作证。每次只传一轮的日志；匹配多局时 `--reference` 可给同目录前缀，后缀为 `-Seed数字.log` 或 `-L阵型-Seed数字.log`。

[部署与实测](../../../doc/snowford-staging/07-部署与实测.md) · [试映与逐人对照](../../../doc/snowford-staging/08-试映记录.md)解释了风险预留、穿越、[长焦纵深](../../Source/HOMG2/Snowford/SnowfordStageDepth.cpp)、[爆炸烟尘](../../Source/HOMG2/Snowford/SnowfordStagePlume.cpp)和对照方法。审片页的长焦时间按同一镜里**原始前后两人**的最长连续可读段计算，不因后来另一人补位增加；不代表这段时间都在互射。落选方案只有记录，没有实拍。

**四版同场试映**：在相同种子、部署和相同的单个连续 `-MotionWindows` 区间下，依次以 `Photography`、`StoriesOnly`、`MotionOnly` 和 `Staging` 录四局，全部加 `-CleanView`。按录制顺序传入四个不同的日志，而不是四个视频：

```powershell
$Logs = @(Get-ChildItem game\Saved\Logs\DirectorAuto-*-Seed527.log | Sort-Object LastWriteTime | Select-Object -Last 4)
python -B -X utf8 game\Scripts\Snowford\staging_screening.py --v1 $Logs[0].FullName --stories $Logs[1].FullName --motion $Logs[2].FullName --v2 $Logs[3].FullName --out game\Saved\Editorial\Staging\Screen-527
```

需要 Pillow 和 imageio-ffmpeg。工具先核对九个版本开关、部署、战斗记录与所有时间戳，再导出单一的四格 `views.mp4`。请打开同目录下的 `index.html` 而非视频文件本身。四个字母在每次载入时随机对应；先看一版写印象，再按字母切换同一帧，保存匿名记录后揭晓。不会自动上传数据。移动试映材料时将这两个文件一起带走即可，不依赖原图。相同故事看过一遍后，后面的版本只用于对照，不作为独立的首次理解样本。

`-StageLayout 1`、`2`、`3` 是自检脚本的中部收束、两翼拉开、偏侧近距三种测试部署。对应引擎参数 `-SnowfordStageLayout=N` 仅在编辑器目标同时开 `-unattended -CombatAutoStart -SnowfordDirectorTrace` 时生效；必须 16 人合法落位。普通玩家部署不读这些阵型。对照前核对 `stage_layout`、首帧坐标及装备，不能只认种子。 整批盲测在 `--reference` 之外加 `--suite doc/snowford-staging/holdout-v2.json` 验证布局、种子及导演选项；这份清单揭盲后只能用于回归。

`stage_fact` 是当时的战斗见证；`stage_delta` 为关系变化；`beat_offer`、`beat_design`、`beat_angles` 是候选，不算播出。`beat_commit` / `beat_sample` / `beat_exit` 以 `beat_id` 串联；`beat_stop` 区分提前制动、原曲线收尾与逐步守卫；`beat_aid`、`beat_hit`、`beat_background` 用于追查画面里的实际动作。实拍以 `shadow=0` 和同一 `engineframe` 为准。

调试时区分“没有必要重选”和“不能重选”：`no_gain` 表示原位已足够或尚未到复查条件，`moving` 表示当前轨迹未落稳，`safe_read` 表示保护刚恢复的画面。若要追溯一次漏播，先在 `predicted_vs_observed` 找 `event_uid`，再按 `question_id` 和 `decision_id` 对照 `proposal` 与 `plan`。提案通过不等于已经播出；应以对应 `engineframe` 的 `camera` 和 `evidence` 为准。

用 `editorial_audit.py` 复查实际呈现的镜头。每局单独一个日志，可一次输入多局。脚本会输出各局的 JSON 指标、按时间排列的 CSV 以及合并的中文复查页。页面里的时间是战斗秒数，统计时长按每帧的 `dt` 加权。应使用同种子、相同帧率和相同记录范围的样本比较。

```powershell
$Runs = (Get-ChildItem game\Saved\Logs\DirectorAuto-*-Seed*.log).FullName
python -X utf8 game\Scripts\Snowford\analyze_director.py --json --save --contact-sheet @Runs
python -X utf8 game\Scripts\Snowford\check_director.py @Runs
python -B -X utf8 game\Scripts\Snowford\editorial_audit.py `
    --out-dir game\Saved\Editorial\Audit --html @Runs
```

打开 `editorial_audit.html`，选择一局，在时间轴点击色带或从右侧列表定位。列表可以只看长镜头、切点或优先复查项。先用原速看完整动作，再慢放或逐帧看切点前后。网页按相对路径读取本地 JPEG，移动报告时要保留图片目录。未录制时段仅有投影示意。数据解释如下。

- 以实际应用的 `cut=1` 统计直切。开场和接管后重回导演的第一帧不计。`seq` 是故事段编号，同一段内可有多次直切，一镜也能连拍多个动作。五秒内每组相邻三次直切各计一次，重叠的组会合并为一段提示。跨段没有共同人物的切换另计。角色编号关联只说明故事关系，不保证当时两人都在画面上。
- 关注同一个可见人物在切镜前后的落点，超过画宽四成时提示。双人交火还会检查机位是否跨过双方连线。贴边按归一化画面坐标绝对值至少 0.8 且持续 0.2 秒判断。构图失效可能只是对手伏低，不能直接等同于空镜。
- 弹体尺寸按 1280 像素画宽、水平视场角、投影坐标和距离还原光轴深度，用战斗碰撞直径近似，火箭弹为 11.6 厘米，破片手雷为 8.2 厘米。可见且数据齐全的飞行帧按时长加权，连续至少 0.2 秒不足一个像素会提示复看。这个数值不含尾迹和火光，640 像素宽的预览中相应直径还要减半。缺数据时不估算。
- “飞行中换机位”只看同一弹体在飞行阶段内的直切。记录切前连续不可见时长和切入首帧可见性。切前最后可见位置距切点的遮挡不超过 0.15 秒且切入可见时，换算两次投影相差的画宽比例，达到 40% 会提示。缺帧、跨弹体、切入飞行的首帧不连算。偏移包含弹体自身运动。
- 静止留镜提示同时记录可见同伴的投影移动幅度。若同伴在走动，需判断画面中的动作是否仍有信息。
- 长镜头列表从六秒起列出。同一被动动作持续至少 2.4 秒，同时机位及人物投影几乎静止，才提示留镜可能乏味。速度变化按三维向量检查，跨切点和采样中断不计算。阈值用于筛选复查片段，画面舒适度需要结合实录判断。`--strict` 仅在出现警告级提示时返回非零。
- RPG 和手雷按事件标识核对可见出手、至少一次可见飞行和实际采用的爆炸机位。仅拍到接收端也会记入飞行，但不会借用别次出手凑完整链路。弹体可见率是已跟拍飞行时段内的可见时间比例，全局发射次数需启用 `-CombatTrace`。在“实战发射与跟拍”列表中可以逐发定位到出手时刻。工具用投射物类型、发射者和战斗时间匹配出手事件，再按事件标识关联后续画面。准备期画面从出手前 0.85 秒到前 0.28 秒取样，描述同时出现的动作，不推断未跟拍的原因。
- “直切保留可见人物”只统计直切两侧都在画内、视线通过的人物。共享事件编号或画外目标不算，弹体、地标和动作方向也能帮助衔接，因此无需每切都保留人物。用“切入后主角可见性”查看从局部镜头直切到主角第一次连续可见 0.2 秒的起始帧间隔。达到 0.35 秒或片段中始终未满足条件时提示。换主角、飞行、直切和缺帧都会中止观察。这里的可见性取自人物投影与场景视线，不能代替实拍检查和眼动实验。
- “落点与受击者”按事件编号查找真实命中后的第一帧。用该点深度估算一段与成像面平行的 1.8 米线段占画宽的百分比。有人受击且占比小于 3% 时提示远景。该尺度排除了爆炸特效大小和人物姿态。爆点可见性单独检测烟柱底部附近。链路成立不代表受伤反应也清楚。
- 摄影 v1 将原瞄准者 `aimed`、实际波及者 `affected_ids`、全段确认者 `observed_ids` 分列。爆后首段另看最初 0.60 秒，按 `event_uid + engineframe` 查指定伤者本人是否已连续读到 0.40 秒，不借用同伴的读数。资料不足保留未知；旧日志缺少逐人证据时才回退到旧的 `outcome_read`，再缺失才用连续 0.20 秒可见估计。新伤或救起会收窄 `eligible_victims`，若当帧 `victim_frame` 超出该范围，复查页标为 `stale_outcome_frame`。
- 静止留镜仍按主角统计，另标记同伴在画内开火或明显位移，方便区分等待与有信息的静止镜头。
- 连续图像交给 `review_motion.py` 测光流。批量添加 `--csv-only` 可免去在 HTML 中保存整套图片的副本，计算和 CSV 不变。`cut_offset` 为空表示缺少可核对的前后两帧或邻域还有切点，非零表示邻帧画面变化显著大于记录切点，需排查爆炸、闪光或图像错位。脚本不会擅自移动时间戳。

`run_director_selfcheck.ps1` 在 `game/Saved/Editorial/Audit/<时间戳>` 写入这次运行的审查报告，随后执行运动和投掷物检查。建议在同一次采集里记录关心的完整动作及前后留镜。

自检默认运行摄影 v1。加 `-CleanView` 不给回放开启导演面板，并用 `-ExecCmds=showhud` 隐藏该次游戏 HUD；保留日志，不改正常游玩设置；`-DirectorMode Legacy` 和 `-DirectorMode Shadow` 分别跑旧版及影子。比较不同版本前先确认战斗事件一致。固定步长只用于复现轨迹，不能当作实时帧率测试。

审查页的“稳定时构图有效”始终采用原始 `camera.comp`。摄影专项按 `engineframe + seq` 与非影子证据对齐；“事实齐全”比“有可读参照”更严格，丢失一个次角不一定是空镜。RPG 弹体不可见仍单独报警；手雷另计本键投手与落区/接收者，或接收者与落区同时可辨的画面。弹体或有效参照至少覆盖一半飞行时间、且有连续 0.16 秒才算飞行可读，出手和爆点另验。检查器的 `grenade_context_violations` 列出未满足要求的键，不能只看退出码。

- 对比不同版本时另看 `camera_leads / camera_chains`。从真实出手按弹种、射手和时间关联唯一 `release_in_frame`，不沿用此条的可见结论。在同键镜头中，出手前连续至少 0.28 秒可见射手算前导；再要求飞行中至少一次弹体可见、首次爆炸阶段画面爆点可见，且前导至爆炸间没有缺帧，才计三段。飞行中合法切到接收侧不算中断。它不是手势识别、命中确认或观众理解率。没有唯一出手标识的发射仍计入战斗总数。
- `windup_cuts` 通过行动编号查准备期的直切提案及拒绝次数。它只说明当时考虑过什么，同一发可能在不同帧因不同理由落选；`none` 表示通过许可，不等于实际播出。影子不混进实机计数。
- “实战发射与跟拍”保留真实出手时间 `t`，点击优先定位该次出手所在的引擎帧。控制器取样可能先于同帧战斗推进，因此 `release_camera_t` 可以比 `t` 早一帧。用两条日志共同的帧标签定位，以战斗步进的 0.25 秒上限加 0.01 秒余量排除回绕，只有唯一匹配才写 `release_engineframe`，不唯一则按战斗秒就近定位。它说明出手在哪一帧发生，不保证画面看得清，也不改变前导和三段计分。
- `check_director.py` 遇到带 `plan_id` 的实机直切记录声明 `axisflip=1` 时按失败退出，输出日志路径和战斗秒。对照前后 `shot` 的人物和机位，检查是否从已交代左右关系的定向镜跳去了同一对人物的另一侧。
- 以 `now` 检查滚动五秒的切点；仅有 `recovery=1` 不能免责，还须有碰撞或累计失构至少 0.35 秒的记录。结算单列。失去主要动作和有效参照连续满 0.35 秒的片段会标记供复查，不能一律读成画面全空。运动加速度与加加速度按各档上限加 2% 数值余量检查，切镜、断帧、接管处不跨界求导。

只复查已有日志时直接运行上面的 Python 命令。`-EngineRoot` 可指定 Unreal Engine 安装目录。`-NoCapture` 关闭截图以缩短复测时间，在 PowerShell 内调用脚本可传 `-Seeds @(318,527,323)` 复现不同战局。

```powershell
pwsh -NoProfile -File game\Scripts\Snowford\run_director_selfcheck.ps1
& .\game\Scripts\Snowford\run_director_selfcheck.ps1 -SkipBuild -CleanView -Seeds '527' -MotionWindows '5-16+37-46+88-96'
& .\game\Scripts\Snowford\run_director_selfcheck.ps1 -SkipBuild -SkipTests -CleanView -DirectorMode Legacy -Seeds '527' -NoCapture
& .\game\Scripts\Snowford\run_director_selfcheck.ps1 -SkipBuild -NoCapture -DurationSeconds 145 -Seeds @(318,527,323)
& .\game\Scripts\Snowford\run_director_selfcheck.ps1 -SkipBuild -Seeds '527,848' -MotionWindows '5-25+60-80+88-100'
```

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

投掷专项测试使用实际决策和出手代码，检查长时间安静推进、单次近失、过期情报、救援取消、友军闯入落点等情形。物理检查还会在两个采样位置之间放置 2 厘米厚的碰撞板，检查高速直射、拦截、反弹、停稳、引信和爆炸位置。多局检查按人核对每次准备、取消、出手和局末余量，允许全局零投掷。另检查射击间隔、掩体预留、缩回后的遮挡、室内接敌和救援顺序。保留 `-CombatPhysics` 会照常推进 Chaos 物理。省略它时只加速测试战斗逻辑。县道测试预设倒地时刻，单独验证物理落地、拖拽、急救和中断松手。给 `-CombatEvacTest` 加上 `-CombatRescueWindowTest` 可验证倒地 30 秒后才派人救援，以及无人救援时超过 60 秒才阵亡。阴影测试必须使用实际渲染。下例录制默认高空视角 17 秒的 UE 主混音到 `Master.wav`，并保留每次开火的记录。后台录制使用的音量选项只对本次命令生效。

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
