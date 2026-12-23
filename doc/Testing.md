# 编译与回归

从仓库根目录用 PowerShell 运行。示例按本机 UE 5.8.4 安装路径编写，换机器只需调整 `$Engine`。日常播放使用已入库的关卡和资产，无需执行地图生成或打包。

## GPU 与显存

雪渡主关卡保留原有地图、纹理和渲染配置。这里不再通过画质面板或运行时动态分辨率改写画面。爆炸烟场仍按镜头距离选择近、中、远三档体积网格，远景烟场会减少体素数量，近景继续使用完整精度。

爆炸气体为每个活动爆点分配三张 \`PF_FloatRGBA\` 3D 纹理，分别保存速度、气体和传输光照。新爆点按到玩家镜头的距离选择精度，300 米内用近档，300 至 600 米用中档，600 米外用远档。已有烟场随镜头远近双向调节，并按世界坐标重采样以保留当前形态和速度。300 米附近用 270 至 310 米的回差区间，600 米附近用 570 至 630 米的区间，避免镜头停在分档边界时来回切换。

| 爆点类型与镜头距离 | 网格尺寸 | 三张常驻 3D 纹理估算 | 相对满精度 |
| --- | ---: | ---: | ---: |
| RPG，近于 300 米 | 96 × 96 × 80 | 16.88 MiB | 100% |
| RPG，300 至 600 米 | 72 × 72 × 60 | 7.12 MiB | 42% |
| RPG，远于 600 米 | 56 × 56 × 48 | 3.45 MiB | 20% |
| 手雷，近于 300 米 | 64 × 64 × 56 | 5.25 MiB | 100% |
| 手雷，300 至 600 米 | 48 × 48 × 42 | 2.21 MiB | 42% |
| 手雷，远于 600 米 | 40 × 40 × 36 | 1.32 MiB | 25% |

表中只估算每个爆点三张持久化纹理，不含计算着色器执行时的临时缓冲、其他特效、几何体、材质和 Lumen。近景爆炸保持原有 96 × 96 × 80 网格。运行时可用 \`stat gpu\`、\`stat rhi\`、\`stat streaming sortby=name maxhistoryframes=1\` 和 \`ProfileGPU\` 检查实际开销。

## 构建

```powershell
$Engine = 'F:\Program Files\Epic Games\UE_5.8\Engine'
$Project = (Resolve-Path .\game\HOMG2.uproject).Path
$Editor = Join-Path $Engine 'Binaries\Win64\UnrealEditor-Cmd.exe'
$Build = Join-Path $Engine 'Build\BatchFiles\Build.bat'
$Out = (New-Item -ItemType Directory -Force -Path .\game\Saved\Support\Regression).FullName
& $Build HOMG2Editor Win64 Development "-Project=$Project" -WaitMutex -NoHotReloadFromIDE
if ($LASTEXITCODE) { throw '编辑器构建失败' }
& $Build HOMG2 Win64 Development "-Project=$Project" -WaitMutex -NoHotReloadFromIDE
if ($LASTEXITCODE) { throw '游戏构建失败' }
```

`HOMG2Editor` 决定编辑器「播放」使用的模块。`HOMG2` 验证游戏目标能编译，分发版另需烹饪和打包。如果编辑器占用模块，先保存并关闭同项目的编辑器进程。新增源文件未被发现时，可在对应构建行追加 `-NoUBTMakefiles -gather`。

## 验证指令与真实视口

需要渲染器和 PIE 视口。以下命令在后台渲染，`-NoSound` 关闭本次测试声音。脚本检查过程日志和三条成功结果。

```powershell
& $Editor $Project -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -unattended -nop4 -NoSplash -NoSound -NoLiveCoding -NoRestoreOpenAssetTabs -CombatTrace -SnowfordPIEShots '-ExecCmds=Automation RunTests HOMG2.Snowford;Quit' '-TestExit=Automation Test Queue Empty' "-abslog=$Out\PIE.log"
if ($LASTEXITCODE) { throw 'PIE 进程失败' }
$PieLog = Get-Content -LiteralPath "$Out\PIE.log" -Raw
foreach ($Case in 'DeploymentPIE','IntentPIE','OrdersPIE') {
    if (!$PieLog.Contains("Result={Success} Name={$Case}")) { throw "$Case 未通过" }
}
if ($PieLog -match 'Fatal error:|Ensure condition failed|LogAutomationController: Error:') { throw '请检查 PIE.log' }
python -B -X utf8 game/Scripts/Snowford/check_battle.py --orders-pie "$Out\PIE.log"
if ($LASTEXITCODE) { throw '单次打击日志检查失败' }
```

| 测试 | 检查内容 |
| --- | --- |
| [DeploymentPIE](../game/Source/HOMG2/Snowford/SnowfordPIETest.cpp) | 战前状态、鼠标拖放、部署界面、正式开战和重开 |
| [IntentPIE](../game/Source/HOMG2/Snowford/SnowfordIntentPIETest.cpp) | 移动、区域攻击与接敌时的自保行为 |
| [OrdersPIE](../game/Source/HOMG2/Snowford/SnowfordOrdersPIETest.cpp) | 框选、点地、墙面选点、标记朝向、指令保留、指定 RPG、发射与库存 |

只测指令时，将测试过滤器改为 `HOMG2.Snowford.OrdersPIE`，日志检查列表也只保留 `OrdersPIE`。`--orders-pie` 单独读取一次带 `-CombatTrace` 的编辑器测试。它检查两个独立回合。地面回合确认两次、主动取消一次。广场回合点击大楼二层实墙，核对标记方向、命令高度及爆点高度。每回合只执行一次指定发射、扣一枚并记录首次实际碰撞。它只适用于该测试的受控操作序列。其他对局允许自主发射多枚 RPG。

截图位于 `game/Saved/Support/Orders/`，可查看 `RocketReach.png`、`RocketQueued.png`、`RocketLaunch.png` 和 `RocketDone.png`。墙面组选点、确认与碰撞分别为 `WallReach.png`、`WallQueued.png` 和 `WallImpact.png`。把 `-SnowfordPIEShots` 换成 `-SnowfordStrikeFrames -UseFixedTimeStep -FPS=30` 可将选点至发射的连续帧保存到 `StrikeFrames/Strike_*.png`。若要观察墙面指定、等待、自保和实际碰撞，改用 `-SnowfordWallFrames -UseFixedTimeStep -FPS=30`，连续帧保存在 `WallFrames/Strike_*.png`。录制时先固定战斗时钟展示选点，确认后恢复正常模拟。不同轮次会复用文件名，合成时以当次日志中的帧数为准。

## 独立爆炸资产

用渲染模式运行 `Automation RunTests HOMG2.FX.SnowfordExplosionPreviewPIE`。测试会打开 `L_SnowfordExplosionPreview`，验证关卡里的蓝图自动起爆、窄黑烟预设正确、原有体积烟可见、空格重播时爆闪复位，以及停止后可重新播放。预期结果为 `Result={Success} Name={SnowfordExplosionPreviewPIE}`。

关卡和蓝图已经保存于 `game/Content/Combat/FX`。如需在缺失时恢复原始版本，运行下列命令。命令会保留已有资产，也不会保存或改写雪渡主关卡。

```powershell
& $Editor $Project -run=SnowfordExplosionPreview -nullrhi -unattended -nop4 -NoSound
```

可以按下列方式从独立关卡录制 60 fps 图像序列。应看到日志里的 `Played BP_SnowfordExplosion_C_0`、`Captured 420 frames` 与 420 个连续编号的 PNG。

```powershell
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$Frames = (New-Item -ItemType Directory -Force -Path ".\game\Saved\Support\Explosion-$Stamp\Frames").FullName
& $Editor $Project /Game/Combat/FX/L_SnowfordExplosionPreview -game -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -unattended -nop4 -NoSound -UseFixedTimeStep -FPS=60 "-SnowfordExplosionFrames=$Frames"
```

需要声音时再用实时混音单独录一遍。两次都会触发同一个蓝图，画面在第 36 帧起爆。合成时可将 WAV 的爆声起点对准视频的 0.6 秒。

```powershell
$Audio = Join-Path (Split-Path $Frames) 'Audio'
& $Editor $Project /Game/Combat/FX/L_SnowfordExplosionPreview -game -AudioMixer -RenderOffscreen -windowed -ForceRes -ResX=640 -ResY=360 -unattended -nop4 '-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0,[Audio]:UseAudioThread=false' '-ExecCmds=au.NeverDisableSubmixes 1,t.MaxFPS 60' "-SnowfordExplosionFrames=$Audio" -SnowfordExplosionAudioOnly -SnowfordExplosionFrameCount=228
```

资产中黑烟宽度默认为 0.70，上升为 0.74，烟芯密度为 1.36。打开 Blueprint 的 `Explosion > Smoke` 可微调这三项。对战模拟使用宽度、上升和密度全为 1 的原设定。

## 无画面专项回归

先从「构建」段设置路径变量。`-nullrhi` 适合逻辑和碰撞测试，不验证屏幕布局、真实阴影或混音。以下两项不依赖整局日志。

```powershell
$Base = @('-game','-nullrhi','-unattended','-nop4','-NoSplash','-NoSound','-UseFixedTimeStep','-FPS=60','-CombatTrace')
& $Editor $Project @Base -CombatSupportTest "-abslog=$Out\support.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\support.log" -Pattern 'support_test cases=[1-9]\d* failures=0\b')) { throw '支援检查未通过' }
& $Editor $Project @Base -CombatFractureTest "-abslog=$Out\fracture.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\fracture.log" -Pattern 'fracture_test cases=[1-9]\d* failures=0\b')) { throw '场景破坏检查未通过' }
```

- [支援测试](../game/Source/HOMG2/Combat/CombatOrdnanceTests.cpp) 覆盖有限库存、烟幕、友军横穿、冷却、危险中止、单次指定和自主任务并存等。地面与墙面各用 16,384 个种子，在空旷测试场按 120 Hz 推进弹体到首次真实碰撞。筛选 `designation_accuracy` 查看 10 米和 20 米内的累计数量及 `wrong_height`。两项分别允许相对目标 50% 和 90% 偏差小于 2 个百分点，所有弹体必须发生碰撞，高墙测试不得掉层。检查日志内 `support_test failed` 定位失败项。
- [破坏测试](../game/Source/HOMG2/Snowford/SnowfordFractureTest.cpp) 在已知位置逐次命中，验证完整墙、替换后的墙芯、贯通后指定点失效，以及树干、废墟的射线、通路和重置。测试点位随地图几何一起维护。

## 相机与整局

沿用上段的 `$Base` 和 `support.log`。下面四局用于复查流程和库存，样本不足以推断阵营平衡或精度分布。

```powershell
& $Editor $Project @Base -CombatCameraCheck "-abslog=$Out\mainkeys.log"
if ($LASTEXITCODE) { throw '相机测试进程失败' }
& $Editor $Project @Base -CombatCheck -CombatSeed=323 -CombatRounds=4 -CombatAuditLimit=1200 "-abslog=$Out\mainrounds.log"
if ($LASTEXITCODE) { throw '整局测试进程失败' }
python -B -X utf8 game/Scripts/Snowford/check_battle.py --dir $Out --support "$Out\support.log"
if ($LASTEXITCODE) { throw '对战日志检查失败' }
```

`check_battle.py` 的常规模式会读取同一目录中的 `mainkeys.log` 和 `mainrounds.log`，生成 `checks.json`。单用 `--support` 不会跳过这两个文件。逐局检查 `end ... elimination remaining`、`inventory_end`、弹道和救援。`-CombatAuditLimit` 只是离线检查上限。需要推进角色物理时再加 `-CombatPhysics`。更多参数见 [雪渡复测](../game/Scripts/Snowford/README.md#复测)。

## 枪口和弹着实机检查

沿用构建段的路径变量。运行时直接使用已保存的材质。修改枪口或弹着着色器时才需要先执行材质生成命令。

```powershell
$Script = (Resolve-Path game/Scripts/Combat/gun_effects.py).Path
& $Editor $Project -unattended -nop4 -NoSplash -NoSound -run=pythonscript "-script=$Script" -nullrhi
if ($LASTEXITCODE) { throw '小型武器材质生成失败' }
```

用相同的射线排列检查积雪与县道。每组包含 5 发碰撞、1 发打向天空和 1 发模拟命中人体。新目录可避免混入上次截图。

```powershell
$Render = @('-game','-RenderOffscreen','-windowed','-ForceRes','-ResX=1440','-ResY=810','-unattended','-nop4','-NoSplash','-NoSound','-UseFixedTimeStep','-FPS=60','-CombatTrace','-CombatFXTrace')
foreach ($View in 25,26) {
    & $Editor $Project @Render -CombatDeploymentCheck "-ProjectileView=$View" "-ProjectileFramesDir=$Out\gun$View" "-abslog=$Out\gun$View.log"
    if ($LASTEXITCODE) { throw "弹着录制失败 $View" }
}
& $Editor $Project @Render -CombatSeed=323 -CombatScene=11 -CombatAtMs=2990 -CombatFrames=55 -CombatHeight=439 -CombatYaw=-70 -SnowfordWarmup=53 "-CombatRecord=$Out\rifle" "-abslog=$Out\rifle.log"
if ($LASTEXITCODE) { throw '步枪录制失败' }
python -B -X utf8 game/Scripts/Combat/check_gun_effects.py "$Out\gun25.log" "$Out\gun26.log" "$Out\rifle.log"
if ($LASTEXITCODE) { throw '逐发检查失败' }
```

检查 `FX25_0063.png` 到 `FX25_0090.png` 的喷溅、散开和弹痕，`FX25_0126.png` 的连续弹着，以及县道相同帧的区别。步枪检查第 12 到 25 帧。对照轻机枪可改用 `-CombatScene=13 -CombatAtMs=5400 -CombatHeight=480 -CombatYaw=-82 -CombatFrames=67`。日志中的 `gun_fx` 表示视觉事件，`surface` 数值 0 到 6 依次代表无表面、地面、路面、砖石、木材、金属、坑底。位置单位为厘米，飞行时间单位为秒。

爆炸验证沿用[烟场测试](../game/Scripts/Snowford/README.md#爆炸烟尘)。只有在编辑器的 `-CombatDeploymentCheck -ProjectileView` 测试镜头中跳过自主火箭弹的随机散布，保留碰撞检查。普通对局和常规 PIE 均使用原有散布。

烟场回归使用 `check_impact.py --burst` 覆盖县道、雪地 RPG、手雷和三团同时存在的场景。它检查早期尖锋和碎块回落，也检查起爆后 0.75 至 2 秒的黑烟重心是否继续升高、烟柱是否仍有厚度和回流、浅尘的重心是否留在黑烟下方。烟量单调衰减从 1.75 秒采样点开始检查，此时卷入的新尘已经停止。

对照《Defilade》时使用固定视角 21 并保留全画面。参考原片以 30 帧每秒播放，雪渡以 60 帧每秒连续录制。第一次明显白闪是参考第 1056 帧和雪渡截图第 63 帧。参考逐帧前进时，雪渡每次取后两帧，比较到爆闪后 3 秒。参考镜头随后会推进并抬出烟顶，因此逐帧对照片用于核对时序，固定视角也用来区分出画和消散。雪渡录制参数可用 `-ProjectileView=21 -BurstView -BurstAngle=38 -PlumeYaw=70 -BurstRange=3200`，并去掉 `-ProjectileQuick`。

## 其他回归入口

| 改动 | 检查 |
| --- | --- |
| 室内接敌或拖救 | `-CombatCQBProbe`、`-CombatEvacTest`、`-CombatDropTest` 和 `-CombatRescueWindowTest` 的组合见 [专项命令](../game/Scripts/Snowford/README.md#复测) |
| 爆炸、弹坑或精度 | [实际碰撞和落点检查](../game/Scripts/Snowford/README.md#爆炸折射与地表破坏) 与 [破坏文档](Destruction.md) |
| 声音、混音 | [战斗声音](../game/Scripts/Snowford/README.md#战斗声音) 使用 `-AudioMixer` 和 `-CombatMixCheck`，去掉 `-NoSound` |
| 材质、地图生成和冬季植被 | [重新生成与检查](../game/Scripts/Snowford/README.md#重新生成)。全量重导入会覆盖同名地图和生成资产 |
| 旧战场和双客户端 | [Field 工具](../game/Scripts/Field/README.md) 使用独立的菜单和地图 |
| Python 战斗原型 | `python -B -m unittest discover -s game/Scripts/M2AI -p test_battle.py`，结果只适用于原型 |
