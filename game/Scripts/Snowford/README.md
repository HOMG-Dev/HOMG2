# 雪渡 · Snowford

直接打开 `game/HOMG2.uproject`。工程用 UE 5.8.4 验证，启动关卡和游戏默认地图均为 `/Game/Maps/Snowford/L_Snowford`，打开时视口对准村中心。原菜单和 M1 试验场保留在 `/Game/Maps/M1`。本关在 World Settings 中单独使用 `ASnowfordMode`。

## 7 对 7 步兵争夺战

在雪渡关卡点击「播放」，或直接启动 Windows 版游戏，即可进入「战前部署」。每方 7 名士兵，默认分布在村镇东西两侧。点击右下角「开始游戏」后，双方从当前部署位置出发，自动争夺中央大楼一层和中心广场。顶部显示剩余时间、双方有效兵力、据点归属和积分。头顶色块代表阵营，数字是队内编号，下方细条是血量。每局最长 180 秒。人数占优会推进占领，控制方在敌人离开据点后每秒得 1 分。一方失去全部可战斗人员时提前结束，否则到时比较积分。

### 战前部署

部署期间倒计时停在 03:00，士兵保持待机，战斗决策、伤情计时、弹药消耗和据点积分暂停。可以自由移动镜头，选择红蓝双方任意士兵。

1. 左键点击士兵、头顶武器标牌或顶部队员卡。左下角四个图标依次为生命值、组织度、体力和压制。鼠标停在头像、状态图标或装备上可查看中文详情。点击资料卡右上角的准星图标定位士兵。
2. 按住左键把士兵拖到新位置，松开确认。按数字键 4 查看大楼一层，按 3 查看广场，按 1 查看村心，按 0 返回全景。可以从顶部队员卡直接拖入当前画面，右键取消拖动。
3. 落点须位于村镇可通行的地面或一层，与其他士兵间距至少 1.5 米。落在屋顶、墙内、断开的区域或界面上时会提示原因，松开后回到原位。镜头可以浏览整张地图，部署受现有战斗路网限制。
4. 右下角问号图标可查看操作说明，弯箭头可撤销最近 32 次调整，环形箭头让双方恢复默认阵型，也可以撤销。按「开始游戏」锁定位置，进入战斗。按退格键会重开并返回部署，保留本次运行内已确认的开局位置。退出游戏后恢复默认阵型。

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

模型、步枪和基础动画沿用 UE 的 `SKM_Manny_Simple`、`Weapons/Rifle` 和 `Characters/Mannequins/Anims/Rifle`。持枪、跑步、侧移、射击叠加、换弹和受击由 `Combat/CombatRifleAnimation.cpp` 与 `Combat/CombatInfantry.cpp` 驱动。Snowford 的枪声和枪口特效由 `Snowford/SnowfordInfantry.cpp` 配置。躯干和头顶标牌按队伍着色。

### 跑步和自行包扎

普通兵与重装兵共用八方向持枪跑步和步行动画。角色在连续的移动采样之间插值，按实际走过的距离播放步态。切换方向时对齐左右脚落地时刻，支撑脚的前脚掌短时固定在世界坐标。跑步使用原始站姿，接敌时继续站姿跑向掩体，抵达后下蹲。拖拽、缩回掩体和治疗保留低姿态。

自行包扎沿用 2.55 秒的治疗时长。士兵把主武器放在身侧，低头用右手将敷料缠到左前臂，然后恢复持枪。战斗模拟当前只记录伤情，所有自行包扎统一展示在左前臂。完成后敷料留在角色身上，重新开局时清除。拖拽伤员后的急救仍使用独立的双人动作。

### 投掷物、烟幕与重装兵

每队仍为 7 人，其中第 4 号队员是重装兵，其余 6 人为普通步兵。普通步兵初始携带 2 枚手雷和 1 枚烟雾弹。重装兵携带轻机枪、背包和手持榴弹发射器，另有 4 枚手雷、3 枚烟雾弹和 3 发榴弹。投掷物在出手时扣除库存，救援不会补充，重新开局才会重置。

步枪和轻机枪都按每分钟 800 发处理。普通步兵每次 3 至 5 发点射，重装兵每次 6 至 9 发压制点射。重装兵优先承担较远的支援火力，其他队员交替推进并寻找掩体。

小队没有每局最低投掷数量。推进、自己开火、到达据点或进入倒计时都不能单独触发投掷。准备动作结束时，士兵会再次检查战况、弹道与队友位置。若目标分散、队友已经隐蔽、救援中断，或道具来不及在回合结束前生效，士兵会保留库存。

- 烟雾弹用于掩护暴露的救援，以及连续遭到射击或中弹的推进、撤退队员。投掷者可以向周围任一方向投出，最远约 42 米。小队在受保护队友与威胁之间选择能挡住视线的落点，沿威胁方向通常距离队友 9 至 30 米。系统检查现有烟幕及在途烟弹，最后一枚烟雾弹留给救援或紧急情况。
- 手雷和发射器榴弹用于近期目视确认的敌群，或者向友军造成实际压制或伤害的火力点。弹量仅剩一枚时，需要至少三个有效目标或紧急支援需求。爆炸按落点、距离和遮挡判定伤害与压制。

烟幕会随时间扩散和消散，持续约 18 秒。浓烟阻断 AI 的直视识别。士兵仍会根据短时内最后观察到的位置继续压制射击，烟幕越浓，射击精度越低，每发子弹仍会检查墙体碰撞。头顶状态会显示投雷、投烟、榴弹、压制和盲射，近距离可查看剩余库存，按住左 Alt 可查看远处余量。

### 倒地与救援

负伤倒地和直接阵亡都会从当时的骨骼姿势和移动速度切换到 Manny 的 `PA_Mannequin` 物理模拟。倒地后有 60 秒完成救援，接近、拖拽和急救都计入时限。超时未救起或复苏后 27 秒内再次倒地会阵亡。阵亡者留在自然落地的位置。重新开局会释放拖拽约束、关闭布娃娃并恢复角色动画。

小队指派一名状态合适的队友去接近伤员。救援者沿实际地形寻找能同时保护两人的位置，抓住伤员的上身，倒退拖行并放下。路线上通过的拐点会留给伤员依次通过。掩护方向取自伤员中弹时的来袭方向。急救前和施救中都会检查两人是否离开道路、掩体能否遮挡、伤员实际躯干是否在预定位置附近。完整物理模拟还会检查头、骨盆、双脚是否离开路面。连续满足条件 3.2 秒才能复苏。如果找不到合适位置、施救者失去行动能力或掩护失效，救援会中断，仍有时间时再尝试。按 Backspace 可随时重开。

### 虚拟阴影贴图

雪村的建筑、地形、道路和其他静态投影网格使用 Nanite，碰撞回退网格保留原始三角形。田草保留四档 LOD 和原有风摆，树冠沿用遮罩材质。导入器会设置参与 Nanite 渲染的材质。已有生成数据时，可用 `-run=SnowfordBuild -UpgradeShadows` 单独升级静态资产，保留关卡布局和材质节点。

### 如何摆放掩体

开局时 `ASnowfordBattle::SetupMap` 用村庄现有模型补上两侧田界、木柴堆、停靠车辆和广场的矮石墙。它们只出现在游戏世界，编辑原地图时不会多出永久物件。之后 `SurveyCover` 从可达位置向四周检测几何体。添加新掩体时让网格体启用查询碰撞并阻挡 Visibility，在背后留出步兵活动空间，再重新播放。无需标记掩体点。只作装饰的植被、细柱和有较大空隙的栏杆不能稳定遮住身体。扫描范围是交战的村心和东西两侧进场区。移动或破坏物件后不会实时重建整张路线图。

一人目击后全队共享最后观测位置。同队按距离、能否遮住蹲姿的头部和两肩、可见射界及队友预留位置选择掩体。过低或挡不住来敌方向的物件会被跳过。矮墙允许起身射击，高墙需要侧面可通行的探身位置。若视线被挡，压制射击只能朝短时记忆位置开火，每发再次检测碰撞。

大楼近距离（约 18 米内）的脚步和枪声会让同楼敌人进入“室内接敌”状态。AI 记住声音的大致方位，沿通路寻找门口，直到目视到敌人。声音线索不会当成可见目标。越过墙体的射击仍被碰撞射线阻挡，探身射击需要实际看到目标。如果室内已目视到近距离敌人、附近又没有可用掩体，普通步兵会完成一轮 3 至 5 发点射，重装兵完成一轮 6 至 9 发压制点射后重新判断状态；队友横穿枪线时会立即中断。两组交替推进，最多两人留在有效的远程火力点。后撤、换弹、包扎和施救仍由伤情、压制和体力等状态触发。

### 步枪点射

武器使用 120 Hz 固定时钟，每隔 9 个时钟发射一发，射速为 800 发/分钟。每轮 3 至 5 发，弹匣不足 3 发时先回到掩体换弹。倒地、友军横穿枪线或对局结束可以中断。弹药消耗、碰撞、压制、枪口光和后坐逐发处理。每轮用一个可中断的音频组件播放对应发数的非循环音效，避免帧率和混音缓冲区改变枪声间距。每种长度有三个变体。48 kHz 的音频中相邻两发相隔 3600 个采样点。高空观战保留方向和距离感，音量随距离缓慢减小。

音频资产在 `Content/Maps/Snowford/Audio`。如需重制，先用带 NumPy 和 SciPy 的 Python 执行 `game/Scripts/Snowford/rifle_sounds.py`，再用该项目的 UnrealEditor-Cmd 和 `-run=pythonscript -script=<同一脚本的绝对路径>` 导入。正常游玩直接使用已生成的 uasset。

### 复测

在仓库根目录运行下面的命令。测试使用编辑器目标，在本地生成日志，最后由 Python 读取。正常游玩无需执行。

```powershell
$Engine = 'F:\Program Files\Epic Games\UE_5.8\Engine'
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

投掷专项测试使用实际决策和出手代码，检查安静推进直到局末、单次近失、过期情报、救援取消、友军闯入落点等情形。多局检查按人核对每次准备、取消、出手和局末余量，允许全局零投掷。另检查射击间隔、掩体预留、缩回后的遮挡、室内接敌和救援顺序。保留 `-CombatPhysics` 会照常推进 Chaos 物理。省略它时只加速测试战斗逻辑。县道测试预设倒地时刻，单独验证物理落地、拖拽、急救和中断松手。给 `-CombatEvacTest` 加上 `-CombatRescueWindowTest` 可验证倒地 30 秒后才派人救援，以及无人救援时超过 60 秒才阵亡。阴影测试必须使用实际渲染。下例录制默认高空视角 17 秒的 UE 主混音到 `Master.wav`，并保留每次开火的记录。后台录制使用的音量选项只对本次命令生效。

```powershell
& "$Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $Project -game -RenderOffscreen -unattended -windowed -ResX=768 -ResY=432 -ForceRes -AudioMixer -CombatAudio -CombatTrace -CombatScene=0 -CombatListen=1000 -CombatFrames=510 "-CombatRecord=$Checks\Sound" "-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0" "-ExecCmds=au.NeverDisableSubmixes 1,t.MaxFPS 60" "-abslog=$Checks\Sound.log"
```

## 冬季田间植被

麦秆、叶片、穗头和草丛用封闭截面生成。近景能看见折断的秆节、弯叶、细芒和倒伏的秸秆。田垄与地面积雪共用方向和轮距，车辙处降低株高并保留缺口。休耕田上的散生草丛按斑块分布。植被批量实例化，四档几何随屏幕占比切换，远处的小草按距离剔除。材质 `M_WinterFibre` 以第二套 UV 存储弯曲幅度和相位，根部固定。风摆在 54 米外停用。

模型位于 `/Game/Maps/Snowford/Geometry/HarvestGrass`，本次调整限于地表植被。树冠的细枝和松针仍使用原有遮罩材质。对比图和环绕视频在 `artifacts/Snowford/Grass`。

## 冬季光照与地表

关卡使用斜向冬日阳光、天空漫射和固定曝光。中央大楼一层的房间与走廊用 12 盏短距离矩形光模拟天花板反射，不额外投射动态阴影。地表保留积雪、露出的土壤、路肩雪带和轮迹，彩钢屋面按坡面和波纹分布积雪。烘焙参数在 `geo.py`、`surfaces.py` 和 `valley.py`，灯光设置由 `SnowfordBuildCommandlet.cpp` 统一维护。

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
