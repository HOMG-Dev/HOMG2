# 编译与回归

从仓库根目录用 PowerShell 运行。示例按本机 UE 5.8.4 安装路径编写，换机器只需调整 `$Engine`。日常播放使用已入库的关卡和资产，无需执行地图生成或打包。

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
| [OrdersPIE](../game/Source/HOMG2/Snowford/SnowfordOrdersPIETest.cpp) | 框选、点地、贴地标记、指令保留、指定 RPG、发射与库存 |

只测指令时，将测试过滤器改为 `HOMG2.Snowford.OrdersPIE`，日志检查列表也只保留 `OrdersPIE`。`--orders-pie` 单独读取一次带 `-CombatTrace` 的编辑器测试。它检查两次确认、一次主动取消、原坐标不变、一次物理发射、扣一枚和实际碰撞。它只适用于该测试的受控操作序列。其他对局允许自主发射多枚 RPG。

截图位于 `game/Saved/Support/Orders/`，可查看 `RocketReach.png`、`RocketQueued.png`、`RocketLaunch.png` 和 `RocketDone.png`。把 `-SnowfordPIEShots` 换成 `-SnowfordStrikeFrames -UseFixedTimeStep -FPS=30` 可将选点至发射的连续帧保存到 `StrikeFrames/Strike_*.png`。不同轮次会复用文件名，合成时以当次日志中的末帧为准。

## 无画面专项回归

先从「构建」段设置路径变量。`-nullrhi` 适合逻辑和碰撞测试，不验证屏幕布局、真实阴影或混音。以下两项不依赖整局日志。

```powershell
$Base = @('-game','-nullrhi','-unattended','-nop4','-NoSplash','-NoSound','-UseFixedTimeStep','-FPS=60','-CombatTrace')
& $Editor $Project @Base -CombatSupportTest "-abslog=$Out\support.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\support.log" -Pattern 'support_test cases=[1-9]\d* failures=0\b')) { throw '支援检查未通过' }
& $Editor $Project @Base -CombatFractureTest "-abslog=$Out\fracture.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\fracture.log" -Pattern 'fracture_test cases=[1-9]\d* failures=0\b')) { throw '场景破坏检查未通过' }
```

- [支援测试](../game/Source/HOMG2/Combat/CombatOrdnanceTests.cpp) 覆盖有限库存、烟幕、友军横穿、冷却、危险中止、单次指定和自主任务并存等。检查日志内 `support_test failed` 定位失败项。
- [破坏测试](../game/Source/HOMG2/Snowford/SnowfordFractureTest.cpp) 在已知位置逐次命中，直接验证墙体、树干、废墟的射线、通路和重置。测试点位随地图几何一起维护。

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

## 其他回归入口

| 改动 | 检查 |
| --- | --- |
| 室内接敌或拖救 | `-CombatCQBProbe`、`-CombatEvacTest`、`-CombatDropTest` 和 `-CombatRescueWindowTest` 的组合见 [专项命令](../game/Scripts/Snowford/README.md#复测) |
| 爆炸、弹坑或精度 | [实际碰撞和落点检查](../game/Scripts/Snowford/README.md#爆炸折射与地表破坏) 与 [破坏文档](Destruction.md) |
| 声音、混音 | [战斗声音](../game/Scripts/Snowford/README.md#战斗声音) 使用 `-AudioMixer` 和 `-CombatMixCheck`，去掉 `-NoSound` |
| 材质、地图生成和冬季植被 | [重新生成与检查](../game/Scripts/Snowford/README.md#重新生成)。全量重导入会覆盖同名地图和生成资产 |
| 旧战场和双客户端 | [Field 工具](../game/Scripts/Field/README.md) 使用独立的菜单和地图 |
| Python 战斗原型 | `python -B -m unittest discover -s game/Scripts/M2AI -p test_battle.py`，结果只适用于原型 |
