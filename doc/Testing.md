# 编译与回归

从仓库根目录用 PowerShell 运行。示例按本机 UE 5.8.4 安装路径编写，换机器只需调整 `$Engine`。日常播放使用已入库的关卡，爆炸另需本地[序列资产](#本机爆炸序列)。无需执行地图生成或打包。

## GPU 与显存

雪渡对战和[独立爆炸资产](#独立爆炸资产)都使用[本机爆炸序列](#本机爆炸序列)。实战查 `Blast sheets loaded: impacts=2 screens=3`。独立预览初始显示 `screens=0`，切到白烟时才加载。每个组件最多显示 16 个爆点。主图、热度与光照、光流、地影四张图集在同组爆点间共享。每个爆点另有一组独立计时的实例烟团、碎块、余烬及无阴影暖光。普通爆炸无需三维烟场。96³ 静态涡流纹理只服务于枪械和战术烟幕。

### 几何缓存与实战帧率

[DefaultEngine.ini](../game/Config/DefaultEngine.ini) 的 `r.Nanite.Streaming.StreamingPoolSize=96` 作用于整个项目。雪渡的流送页池从 512 MiB 改为 96 MiB，另有 16 MiB 根页分配。在首发 RPG 前用 `rhi.DumpResourceMemory all Transient=all -csvfile` 查 `Nanite.StreamingManager.ClusterPageData` 的驻留、非瞬态条目，实测 528 → 112 MiB。不要把它再加到进程显存总数上。

复用[阴影与光照显存复测](#阴影与光照显存复测)的 4K 运镜命令，改用 `"-csvCategories=NaniteStreamingDetail,VSM"`。分别检查 `NaniteStreamingDetail/` 下的 `VisibleStreamingDataSizeMB` 峰值、`NewStreamingDataSizeMB` 和 `IORequestSizeMB` 累计值。根页见 `NaniteStreaming/RootAllocationMB`。本次 4K 运镜可见峰值 25.375 MiB，读取请求总量 20.32 MiB，调整前后相同。可见量只统计当帧所需细节。若持续接近流送池的 85%，或反复回到相同机位时重复读取、细节延迟出现，应复核容量。

以下对照使用[构建](#构建)一节的变量。保持同一视角和开局，按 0、3、2、1、2、0、1、3、1、2、3、0 档轮换，每段 680 帧。每段去掉头 180 帧和末 5 帧，每档保留 1485 帧。按总帧数除以实际耗时算平均帧率。检查器同时验证 3 档执行补光、其他档不执行。每组战况不同，爆炸、系统负载和频率会影响结果。不要用固定时间步、录制模式或限帧结果推算真实帧率。

```powershell
$Name = 'SnowFrames-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
$Capture = @(python -B -X utf8 game/Scripts/Snowford/check_render.py --capture-args $Name)
if ($LASTEXITCODE -or $Capture.Count -ne 2) { throw '生成采样参数失败' }
& $Editor $Project /Game/Maps/Snowford/L_Snowford -game -RenderOffscreen -windowed -ForceRes -ResX=2048 -ResY=1152 -unattended -nop4 -NoSplash -NoSound -DisablePython -CombatAutoStart -CombatTrace -CombatSeed=323 -csvCategories=NaniteStreamingDetail -csvGpuStats -csvCompression=0 -ExitAfterCsvProfiling @Capture "-abslog=$Out\$Name.log"
if ($LASTEXITCODE) { throw '实战采样失败' }
python -B -X utf8 game/Scripts/Snowford/check_render.py "$Out\$Name.log"
if ($LASTEXITCODE) { throw '画质切换或采样检查失败' }
```

UE 5.8.4、RTX 3060 Ti、D3D12 SM6、Epic、开局 323、不限帧。下表为开发环境 `-game` 的输出尺寸，屏幕百分比沿用引擎默认。编辑器内播放和打包版本应单独测量。

| 输出尺寸 | 平均帧率，0 / 1 / 2 / 3 档 | 整帧 P95，毫秒 | GPU 中位数，毫秒 |
| --- | ---: | ---: | ---: |
| 1558 × 697 | 101.3 / 121.7 / 150.4 / 145.9 | 11.22 / 10.27 / 7.80 / 8.49 | 8.88 / 7.04 / 5.73 / 5.85 |
| 2048 × 1152 | 88.9 / 117.9 / 141.6 / 142.1 | 12.89 / 9.90 / 8.41 / 8.28 | 10.21 / 7.39 / 6.17 / 6.19 |

0 档还原引擎设置，1 档降低 Lumen 采样，2 档用直接光和天空光，3 档在 2 档上增加房间补光。2048 × 1152 的 3 档补光中位数为 0.0246 毫秒。2、3 档帧率差异很小且顺序会随战况变化。0 与 3 档的差额还包括抗锯齿、阴影和反射的不同。

另以 0 档和默认 3 档分别启动两局，不切换设置。相同开局 323、2048 × 1152，按单位日志对齐模拟第 6～55 秒。平均帧率 85.9 → 143.5，整帧 P95 为 13.97 → 8.08 毫秒，GPU 中位数为 10.40 → 6.17 毫秒。进程本地显存峰值 2208 → 1607 MiB。第 38.425、43.450、52.325 秒三次 RPG 命中后各约一秒，3 档分别为 133.1、134.8、138.1 帧。整段最慢帧仍有 27.19 毫秒。切档时显存可能保留此前资源，两组读数分开使用。

在编辑器中也可用[本局画质切换](../game/Scripts/Snowford/README.md#本局画质切换)复查。检查各档切换前后及从 2 档退出播放后的抗锯齿、阴影、反射与全局光照参数。退出后应还原原值及其设置来源。另看田草、奔跑人物、屋檐和室内的画面稳定性。2 档用天空光和直接光，室内少了间接反弹光，尤其注意墙角和走廊。

编辑器默认 `t.MaxFPS 0` 仍可能触发编辑器自身的帧率范围限制。本机 1558 × 697 编辑器视口四档轮换，每段 6 秒，每档 3 段，按 0～3 档依次为 88.0 / 104.8 / 117.5 / 115.3 帧。历史 2 档专项交替将 `t.MaxFPS` 设为 0、150、0、150，每段 11 秒，依次为 118.7、140.7、117.6、135.7 帧。只在独立测试进程中临时改上限，测完恢复原值。

显存对照使用 0 档、1558 × 697、开局 323 和固定模拟步长 1/60 秒。以日志中第 43.450 秒同一发 RPG 命中为准，取命中前 60 帧的中位数和从命中起 90 帧内峰值。两次编辑器长对战的峰值均另取全程最大值。调整前的基线已经包含下节的阴影与光照优化。

| 运行模式 | 命中前进程显存 MiB | 命中峰值 MiB | 全程峰值 MiB |
| --- | ---: | ---: | ---: |
| 编辑器内播放 152 秒 | 3201 → 2767 | 3436 → 3003 | 3483 → 3050 |
| 独立游戏模式 59 秒 | 2527 → 2078 | 2536 → 2086 | 2617 → 2202 |

### 混合光照与破坏复测

使用上文的路径变量。先校验已入库的房间预计算数据，再运行带图形渲染的结构测试。`-nullrhi` 可用于纯破坏逻辑，但无法验证房间和灯光。确认在原有 55 项通过的同时，民房头两次损伤不启用洞口补光，第三发贯通才启用。中央大楼倒塌时室内灯应从 12 盏降到 0，重置后恢复到 12 盏。

```powershell
python -B -X utf8 game/Scripts/Snowford/bake_indirect.py --check
if ($LASTEXITCODE) { throw '房间预计算数据未同步' }
& $Editor $Project /Game/Maps/Snowford/L_Snowford -game -RenderOffscreen -windowed -ForceRes -ResX=1558 -ResY=697 -unattended -nop4 -NoSplash -NoSound -DisablePython -CombatTrace -CombatAutoStart -CombatFractureTest -CombatSeed=323 "-abslog=$Out\RoomDamage.log"
if ($LASTEXITCODE) { throw '破坏专项失败' }
python -B -X utf8 game/Scripts/Snowford/check_room_lighting.py "$Out\RoomDamage.log"
if ($LASTEXITCODE) { throw '房间补光或重置检查失败' }
```

画面对照单独使用固定模拟步长，只计算截图差异。下例保存 13 个一致机位。另可用[破坏手册](Destruction.md#破坏后的光照)中的演示核对局部洞口和废墟。对照结果的 RGB 平均绝对差使用 0～255 范围，SSIM 对亮度通道使用 11 × 11 高斯窗口。两者衡量静态图片差异，不能推导主观画质损失的百分比或运动闪烁。

实测以存档版的 0 档为参照。13 个机位等权平均，2 档与 3 档的亮度 SSIM 分别为 0.9086 和 0.9126，RGB 平均绝对差分别为 7.89 和 7.36。单独统计大楼内 7、26 号机位，平均绝对差为 13.26 和 10.31。民房贯通后的 SSIM 从 0.9340 到 0.9395，完整民房从 0.8085 到 0.7877，倒塌后从 0.9300 到 0.9244。完整民房门内比参照更亮，倒塌后按设计撤掉原有顶灯。

```powershell
$Pair = Join-Path $Out ('Rooms-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $Pair | Out-Null
foreach ($Mode in 0,2,3) {
    & $Editor $Project /Game/Maps/Snowford/L_Snowford -game -RenderOffscreen -windowed -ForceRes -ResX=2048 -ResY=1152 -unattended -nop4 -NoSplash -NoSound -DisablePython -CombatTrace -CombatSeed=323 -UseFixedTimeStep -FPS=60 -CombatSeries -CombatScene=27 -CombatX=18900 -CombatY=-11200 -CombatHeight=870 -CombatYaw=38 -CombatAtMs=600 -SnowfordWarmup=110 "-SnowfordFast=$Mode" "-CombatRecord=$Pair/$Mode" "-abslog=$Pair/$Mode.log"
    if ($LASTEXITCODE -or @(Get-ChildItem "$Pair/$Mode" -Filter 'View_*.png').Count -ne 13) { throw '机位采集失败' }
}
foreach ($Mode in 2,3) {
    python -B -X utf8 game/Scripts/Snowford/compare_lighting.py "$Pair/0" "$Pair/$Mode" "$Pair/Compare-$Mode.csv"
    if ($LASTEXITCODE) { throw '画面对照失败' }
}
```

### 阴影与光照显存复测

[DefaultScalability.ini](../game/Config/DefaultScalability.ini) 的常规分档只覆盖 High、Epic 的部分参数。阴影档控制虚拟阴影页池，全局光照档控制 Lumen 表面图集和探针分辨率。下表记录调整 Nanite 缓存前的历史结果。复测常规档时使用 `-SnowfordFast=0`。电影级仍可用于对照。

| 配置项 | Epic 引擎值 | 项目 Epic | 项目 High |
| --- | ---: | ---: | ---: |
| `r.Shadow.Virtual.MaxPhysicalPages` | 4096 | 1024 | 1024 |
| `r.LumenScene.SurfaceCache.AtlasSize` | 4096 | 2048 | 2048 |
| `r.Lumen.ScreenProbeGather.RadianceCache.ProbeResolution` | 32 | 16 | 16 |

在已优化爆炸闪光和田草投影的版本上复测。UE 5.8.4、RTX 3060 Ti、D3D12 SM6、1558 × 697 游戏视口，开局 323，默认 Epic。下表的虚拟阴影与 Lumen 为首发前资源快照中 `Resident=Yes`、`Transient=No` 且名称以 `Shadow.Virtual.` 或 `Lumen.` 开头的资源合计。进程读数为第 43.450 秒广场命中前 60 帧中位数和从命中起 90 帧的峰值，均以 MiB 计。资源快照已包含在进程读数内。

| 运行模式 | 虚拟阴影 | Lumen | 命中前进程显存 | 命中时进程峰值 |
| --- | ---: | ---: | ---: | ---: |
| 编辑器内游玩 | 1,271 → 377 | 1,236 → 435 | 4,886 → 3,208 | 4,997 → 3,443 |
| 独立游戏模式 `-game` | 645 → 200 | 634 → 233 | 3,367 → 2,527 | 3,375 → 2,536 |

设置好[构建](#构建)一节的路径变量后，使用下列测试覆盖 4K 下的拉近、拉远、平移和旋转。检查日志中实际生效的档位与上表一致。`-csvCategories=VSM` 启用阴影统计，`r.LumenScene.DumpStats 1` 输出采样帧的已用物理页。若要复测旧版 Epic，在单次测试的 `-ExecCmds` 开头追加上表旧值，避免修改本机的持久画质选择。

```powershell
$Name = 'SnowLight-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
$Dumps = (34,61,86,128,158,184,220,263,340,370 | ForEach-Object { "$($_):r.LumenScene.DumpStats 1" }) -join ','
& $Editor $Project /Game/Maps/Snowford/L_Snowford -game -RenderOffscreen -windowed -ForceRes -ResX=3840 -ResY=2160 -unattended -nop4 -NoSplash -DisablePython -NoSound -UseFixedTimeStep -FPS=60 -CombatCameraCheck -CombatTrace -CombatSeed=323 -SnowfordFast=0 -csvGpuStats -csvCompression=0 -csvCategories=VSM "-csvExecCmds=$Dumps" "-ExecCmds=csvprofile STARTFILE=$Name.csv,csvprofile FRAMES=388" "-abslog=$Out\$Name.log"
if ($LASTEXITCODE -or !(Test-Path "game/Saved/Profiling/CSV/$Name.csv")) { throw '光照采样失败' }
python -B -X utf8 -c "from pathlib import Path; import sys; sys.path.insert(0,'game/Scripts/Snowford'); import check_battle as c; p=Path(sys.argv[1]); print(c.camera(p),c.shadow_probe(p))" "$Out\$Name.log"
if ($LASTEXITCODE) { throw '相机或阴影验证失败' }
Select-String -Path "$Out\$Name.log" -Pattern 'physical pages out of','pool overflow','oversubscribed'
```

对照 CSV 中 `VSM/REQUESTED_THIS_FRAME_PAGES` 和 `VSM/FreePages`。只在有阴影请求时统计空闲页，避免把没有读回数据的零值当作耗尽。此次 4K 相机测试的单帧请求峰值为 727 页，最少剩余 297 页。十次 Lumen 采样中分配峰值为 145 / 256 页。还应目测远景、楼内转角和切换楼层时的阴影、亮度与闪烁。增加新的投影光源、几何体或大幅扩展可视范围后需要重新测量。

### 雪渡主地图的爆炸显存

在 `L_Snowford` 的默认 16 人对战检查闪光与植被投影。只跑独立爆炸关卡无法覆盖这项开销。[DeploymentPIE](../game/Source/HOMG2/Snowford/SnowfordPIETest.cpp) 会核对田草存在且投影实例数为 0。[SnowfordExplosionPreviewPIE](../game/Source/HOMG2/Snowford/SnowfordExplosionPreviewPIETest.cpp) 检查墙面闪光关闭动态投影，主材质按命中面法线裁切，再次命中地面时清除墙面方向。

实测使用 UE 5.8.4、RTX 3060 Ti、D3D12 SM6，游戏视口 1558 × 697。固定开局 323，第二发 RPG 在模拟时间 43.450 秒命中广场设施附近，取命中前 60 帧中位数及从命中开始 90 帧内的峰值。这组历史对照早于上节的阴影与光照缓存调整。表中为进程本地显存，单位 MiB。编辑器内游玩与 `-game` 模式分开比较。

| 运行方式 | 改动前，命中前 → 峰值 | 关闭闪光和田草投影后，命中前 → 峰值 | 超预算采样帧数变化 |
| --- | ---: | ---: | ---: |
| 编辑器内游玩 | 5,111 → 7,057 | 4,886 → 4,997 | 9 → 0 |
| 独立游戏模式 | 3,590 → 5,483 | 3,367 → 3,375 | 0 → 0 |

先运行[构建](#构建)一节的变量设置。以下命令用于独立游戏模式，按 60 Hz 固定步长复测，保留应用的全局画质。命中前和命中后约 0.12 秒分别保存图形资源快照。若战斗规则或关卡变更，需从日志重新核对命中时间和位置，再调整采样帧。

```powershell
$Name = 'SnowfordBlast-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
$Snapshots = '2170:rhi.DumpResourceMemory all Transient=all -csvfile,2613:rhi.DumpResourceMemory all Transient=all -csvfile'
& $Editor $Project /Game/Maps/Snowford/L_Snowford -game -RenderOffscreen -windowed -ForceRes -ResX=1558 -ResY=697 -unattended -nop4 -NoSplash -NoSound -DisablePython -CombatAutoStart -CombatTrace -CombatSeed=323 -UseFixedTimeStep -FPS=60 -csvGpuStats -csvCompression=0 -ExitAfterCsvProfiling "-csvExecCmds=$Snapshots" "-ExecCmds=t.MaxFPS 60,csvprofile STARTFILE=$Name.csv,csvprofile FRAMES=3540" "-abslog=$Out\$Name.log"
if ($LASTEXITCODE -or !(Test-Path "game/Saved/Profiling/CSV/$Name.csv")) { throw '显存采样失败' }
Select-String -Path "$Out\$Name.log" -Pattern 'Display: blast ', 'Capture Ended'
```

对 CSV 中预算有效的行逐帧比较 `GPUMem/LocalUsedMB` 和 `GPUMem/LocalBudgetMB`。查看 `game/Saved/Profiling/rhiDumpResourceMemory-*.csv` 的 `Shadow.Virtual.VisibleInstances`，同时核对 `TransientMemoryUsedMB`。瞬态缓冲可以共享分配，勿将其逐项相加后再次计入进程占用。此处的峰值随视口、光源位置、缓存和其他进程而变。

### 预览关卡实测

按下节设置 `$Editor` 和 `$Project`。下方场景以 60 Hz 反复测量起爆后的前 240 帧，每次记录 1450 帧。以 `ExplosionPhase` 定位第一个周期，跳过预热和首轮，再取连续四个完整周期。核对 `ExplosionPlumes` 等于目标数量。`GameThread/ExplosionUpdate` 是爆炸更新的 CPU 时间，GPU 和显存包含整个预览场景。此测试只覆盖最活跃的前 4 秒。检查完整消散使用[雪渡地面命中](#雪渡地面命中)的 `-BurstFullTake`。

```powershell
$Map = '/Game/Combat/FX/L_SnowfordExplosionPreview'
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
foreach ($Count in 0,1,4,8) {
    $Name = "SnowBlast-$Stamp-$Count.csv"
    & $Editor $Project $Map -game -RenderOffscreen -windowed -ForceRes -ResX=1280 -ResY=720 -unattended -nop4 -NoSplash -NoSound -DisablePython -csvGpuStats -csvCompression=0 -ExitAfterCsvProfiling "-SnowfordExplosionCount=$Count" "-ExecCmds=t.MaxFPS 60,csvprofile STARTFILE=$Name,csvprofile FRAMES=1450"
    if ($LASTEXITCODE -or !(Test-Path "game/Saved/Profiling/CSV/$Name")) { throw "未生成 $Name" }
}
```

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

需要渲染器和 PIE 视口。以下命令在后台渲染，`-NoSound` 关闭本次测试声音。脚本检查过程日志和四条成功结果。

```powershell
& $Editor $Project -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -unattended -nop4 -NoSplash -NoSound -NoLiveCoding -NoRestoreOpenAssetTabs -CombatTrace -SnowfordPIEShots '-ExecCmds=Automation RunTests HOMG2.Snowford;Quit' '-TestExit=Automation Test Queue Empty' "-abslog=$Out\PIE.log"
if ($LASTEXITCODE) { throw 'PIE 进程失败' }
$PieLog = Get-Content -LiteralPath "$Out\PIE.log" -Raw
foreach ($Case in 'DeploymentPIE','DirectorPIE','IntentPIE','OrdersPIE') {
    if (!$PieLog.Contains("Result={Success} Name={$Case}")) { throw "$Case 未通过" }
}
if ($PieLog -match 'Fatal error:|Ensure condition failed|LogAutomationController: Error:') { throw '请检查 PIE.log' }
python -B -X utf8 game/Scripts/Snowford/check_battle.py --orders-pie "$Out\PIE.log"
if ($LASTEXITCODE) { throw '单次打击日志检查失败' }
```

| 测试 | 检查内容 |
| --- | --- |
| [DeploymentPIE](../game/Source/HOMG2/Snowford/SnowfordPIETest.cpp) | 战前状态、鼠标拖放、部署界面、正式开战和重开 |
| [DirectorPIE](../game/Source/HOMG2/Snowford/SnowfordDirectorPIETest.cpp) | 观战镜头、冻结与恢复、手动接管时保持相机位置和朝向 |
| [IntentPIE](../game/Source/HOMG2/Snowford/SnowfordIntentPIETest.cpp) | 移动、区域攻击与接敌时的自保行为 |
| [OrdersPIE](../game/Source/HOMG2/Snowford/SnowfordOrdersPIETest.cpp) | 框选、点地、墙面选点、标记朝向、指令保留、指定 RPG、发射与库存 |

只测指令时，将测试过滤器改为 `HOMG2.Snowford.OrdersPIE`，日志检查列表也只保留 `OrdersPIE`。`--orders-pie` 单独读取一次带 `-CombatTrace` 的编辑器测试。它检查两个独立回合。地面回合确认两次、主动取消一次。广场回合点击大楼二层实墙，核对标记方向、命令高度及爆点高度。每回合只执行一次指定发射、扣一枚并记录首次实际碰撞。它只适用于该测试的受控操作序列。其他对局允许自主发射多枚 RPG。

截图位于 `game/Saved/Support/Orders/`，可查看 `RocketReach.png`、`RocketQueued.png`、`RocketLaunch.png` 和 `RocketDone.png`。墙面组选点、确认与碰撞分别为 `WallReach.png`、`WallQueued.png` 和 `WallImpact.png`。把 `-SnowfordPIEShots` 换成 `-SnowfordStrikeFrames -UseFixedTimeStep -FPS=30` 可将选点至发射的连续帧保存到 `StrikeFrames/Strike_*.png`。若要观察墙面指定、等待、自保和实际碰撞，改用 `-SnowfordWallFrames -UseFixedTimeStep -FPS=30`，连续帧保存在 `WallFrames/Strike_*.png`。录制时先固定战斗时钟展示选点，确认后恢复正常模拟。不同轮次会复用文件名，合成时以当次日志中的帧数为准。

## 独立爆炸资产

在编辑器打开 [L_SnowfordExplosionPreview](../game/Content/Combat/FX/L_SnowfordExplosionPreview.umap)，点击「播放」。[BP_ProceduralExplosion](../game/Content/Combat/FX/BP_ProceduralExplosion.uasset) 默认延迟 0.35 秒起爆，RPG 和手雷一轮 17.05 秒，包含余烟。按空格立即重播。[蓝图使用说明](../game/Scripts/Snowford/README.md#独立爆炸资产)列出风、地表和随机变化选项。

### 本机爆炸序列

序列来源为用户提供的 Defilade 0.1.277-ea 本地效果包。运行时只加载 `/Game/Combat/FX/BlastSheets` 下的 UE 资产，不访问 Steam、视频或导入目录。该目录由 [game/.gitignore](../game/.gitignore) 排除。拷贝本机工程时保留此目录，仅克隆代码时按下方步骤导入。缺失时会记录错误，该类爆炸无法显示。打包配置会收集本机已安装的序列。对外分发前请核实素材授权，只加运行参数并不会从包内剔除贴图。

要在其他机器上重建，先[编译编辑器](#构建)，用安装了 NumPy、OpenCV、Pillow 的系统 Python 执行第一个脚本。它校验选中贴图的 SHA-256、预乘标志、帧数和采样时刻，按帧分割并缩放图集，生成 `Saved/Support/BlastSheets` 下的临时文件。然后由编辑器导入。把下面的路径换成本地效果包目录。

```powershell
$Pack = 'F:/SteamLibrary/steamapps/common/Defilade/_analysis/Defilade_Explosion_Smoke_Reuse_Pack'
python -B -X utf8 game/Scripts/Combat/prepare_blast_sheets.py $Pack
if ($LASTEXITCODE) { throw '爆炸序列预处理失败' }
$Import = (Resolve-Path game/Scripts/Combat/import_blast_sheets.py).Path
& $Editor $Project -run=pythonscript "-script=$Import" -ReimportBlastSheets -nullrhi -unattended -nop4 -NoSound
if ($LASTEXITCODE) { throw '导入爆炸序列失败' }
```

完整生成应有 11 个 `DA_Blast_*`、45 张 `T_Blast_*` 和 5 个材质，共 61 个资产。45 张纹理含一张分通道的烟团图集。仅修改 [BlastSheet.ush](../game/Shaders/Combat/BlastSheet.ush)、[BlastPuff.ush](../game/Shaders/Combat/BlastPuff.ush) 或 [ScreenSheet.ush](../game/Shaders/Combat/ScreenSheet.ush) 时，保留已导入的资源，把最后一个编辑器命令里的 `-ReimportBlastSheets` 换成 `-BlastMaterialOnly`。不需要重建地图、原材质或蓝图。

Snap 和 Cinder 的数据资产各含 84 张 24 × 24 的透明度缩略图，供[导演](../game/Source/HOMG2/Snowford/SnowfordDirectorAdapter.cpp)估算爆点和余烟对当前视线的遮挡。已有相同版本的 61 个资产时，先重新执行预处理，再把导入命令的 `-ReimportBlastSheets` 换成 `-BlastDirectorOnly` 即可更新这两份数据。全新安装直接执行上面的完整流程。

- 预览关卡用[数字键 1–7](../game/Scripts/Snowford/README.md#独立爆炸资产)切换。命令行可给下方的录制命令加 `-SnowfordExplosionGrenade` 或 `-SnowfordExplosionStyle=Vehicle`、`HeavyArtillery`、`AirBomb`、`SmokeScreen`、`SmokePuffs`。每轮 60 Hz 录制帧数分别为标准和载具 1023、重炮和空袭 1680、两种烟幕 1080。固定种子 0 和 1 可查看同类型的两次不同起爆。标准预览加 `-SnowfordExplosionClose` 可用 35.264° 俯角近看手雷或 RPG，切换其他类型会恢复对应的预设机位。
- [雪渡地面命中](#雪渡地面命中)的编辑器测试可用 `-BlastTake=0` 或 `-BlastTake=1` 对照同一命中点的 Snap 和 Cinder。移除此参数后由爆点位置和战斗时刻决定。加 `"-LogCmds=LogCombat Verbose"` 可查看 `Impact sheet` 和 `Smoke sheet`。
- 复测战术白烟时使用 `-ProjectileView=27`，去掉 `-BurstView`。三枚测试烟雾弹在第 1.0、1.4、2.0 秒依次释放并经过短引信。确认三条 `cloud`、烟层依次消散，以及第 1230 帧路面重新可见。用 `-ProjectileQuick` 可减少截图。加 `-HOMG2ProceduralSmoke` 只替换为粒子烟。

### 自动化检查

在[构建](#构建)一节设置好变量后运行。`BlastSheetClock` 覆盖非均匀采样、起止时刻、两套速度曲线、火球与余烬的帧位和两秒后烟团进度。`BlastSheetContent` 检查 11 组序列、1016 帧、各组四张图集绑定、原始跨度和时长。`SnowfordExplosionPreviewPIE` 检查主材质已无旧烟场输入、七个预览按键、碎块与暖光、镜头切换、停止与重播、固定种子、超过 4 秒不重启、主画面停播后仍有余烟、完整周期后自动换片、24 发时最多 16 个爆点、余烟为新命中让位和到期清理。

```powershell
$Map = '/Game/Combat/FX/L_SnowfordExplosionPreview'
$Run = Join-Path $Out ("Blast-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $Run | Out-Null
& $Editor $Project $Map -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -unattended -nop4 -NoSplash -NoSound -NoLiveCoding -NoRestoreOpenAssetTabs '-ExecCmds=Automation RunTests HOMG2.FX;Quit' '-TestExit=Automation Test Queue Empty' "-ReportExportPath=$Run\Report" "-abslog=$Run\PIE.log"
if ($LASTEXITCODE) { throw '爆炸测试进程失败' }
$Report = Get-Content "$Run\Report\index.json" -Raw -ErrorAction Stop | ConvertFrom-Json
$Log = Get-Content "$Run\PIE.log" -Raw -ErrorAction Stop
foreach ($Case in 'BlastSheetClock','BlastSheetContent','SnowfordExplosionPreviewPIE') {
    if (!$Log.Contains("Result={Success} Name={$Case}")) { throw "$Case 未通过" }
}
if ($Report.failed -or $Report.notRun -or $Report.succeededWithWarnings -or $Report.succeeded -lt 3) { throw '请核对爆炸测试报告' }
```

要一并复查部署、观战、指令和指定打击，将过滤器改为 `HOMG2.FX+HOMG2.Snowford`，添加 `-CombatTrace -SnowfordPIEShots`。核对以上三项与[四项雪渡测试](#验证指令与真实视口)，再用 `check_battle.py --orders-pie` 检查本次日志。

### 固定机位、绕拍与连续起爆

以下命令从第 0 帧起爆，录制 60 fps 的完整 RPG 动画和残烟。每次使用新目录。绕拍时给编辑器追加 `-SnowfordExplosionOrbit=115`。连续看三轮时将 `$Count` 改为 3069。用 `-SnowfordExplosionSeed=1` 指定起始变化值，附加 `-SnowfordExplosionFixed` 让同一爆点重复同一轮运动。

```powershell
$Map = '/Game/Combat/FX/L_SnowfordExplosionPreview'
$Count = 1023
$Frames = (New-Item -ItemType Directory -Path (Join-Path $Out ("Explosion-" + (Get-Date -Format 'yyyyMMdd-HHmmss')))).FullName
& $Editor $Project $Map -game -RenderOffscreen -windowed -ForceRes -ResX=960 -ResY=960 -unattended -nop4 -NoSound -NoSplash -DisablePython -UseFixedTimeStep -FPS=60 "-SnowfordExplosionFrames=$Frames" "-SnowfordExplosionFrameCount=$Count" -SnowfordExplosionImpactFrame=0 "-abslog=$Frames\Capture.log" '-LogCmds=LogCombat Verbose'
if ($LASTEXITCODE) { throw '录制失败' }
$Log = Get-Content "$Frames\Capture.log" -Raw -ErrorAction Stop
if (!$Log.Contains('Played BP_ProceduralExplosion') -or !$Log.Contains("Captured $Count frames")) { throw '录制日志不完整' }
foreach ($Index in 0..($Count - 1)) {
    if (!(Test-Path (Join-Path $Frames ('Explosion_{0:D4}.png' -f $Index)))) { throw "缺少第 $Index 帧" }
}
```

日志中 `Impact sheet` 会记录所选贴图、种子、覆盖跨度、主动画和余烟的总时长。录制器在最后一张图写完后才退出，日志末尾可能出现下一轮的起爆记录。需要检查原有音效时，去掉 `-NoSound`，单独使用 `-AudioMixer -SnowfordExplosionAudioOnly` 和新目录录制 `Explosion.wav`。实时录音时去掉固定步长参数，保持相同的起爆帧并核对录音时长。

### 雪渡地面命中

用主地图的专项镜头检查弹道、接触面、火球、余烟和弹坑。`-ProjectileView=21` 为泥地 RPG，`23` 为泥地手雷。去掉 `-ProjectileQuick` 以获得连续画面。日志中应有实际 `impact`、`GroundFX crater` 与 `blast` 记录。普通对局保留自主射击的随机散布。

```powershell
$Field = (New-Item -ItemType Directory -Path (Join-Path $Out ("Field21-" + (Get-Date -Format 'yyyyMMdd-HHmmss')))).FullName
& $Editor $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1080 -ResY=720 -unattended -nop4 -NoSplash -DisablePython -NoSound -UseFixedTimeStep -FPS=60 -CombatDeploymentCheck -CombatTrace -BurstView -BurstRange=2410 -BurstAngle=36 -PlumeYaw=76 -ProjectileView=21 "-ProjectileFramesDir=$Field" "-abslog=$Field\Field21.log"
if ($LASTEXITCODE) { throw '雪渡地面命中录制失败' }
Select-String -Path "$Field\Field21.log" -Pattern 'Display: impact ','GroundFX crater','Display: blast '
```

同一发 RPG 的村口机位可将上面的输出尺寸改为 2560 × 1440，使用 `-BurstRange=2770 -BurstAngle=35 -PlumeYaw=78 -BurstX=-2620 -BurstY=3570 -CombatSeed=323` 并保留 `-ProjectileView=21 -BurstView`。村口低机位改用 `-BurstRange=2560 -BurstAngle=14 -PlumeYaw=72`。树旁雪地用 `-BurstRange=2880 -BurstAngle=39 -PlumeYaw=56 -BurstX=8650 -BurstY=3820`。每次单独创建输出目录。当前三组机位都在第 63 帧命中，先查日志核对。以第 63 帧为起点，Cinder 的第 75、93、123、183 帧分别对应 0.2、0.5、1、2 秒。对照时保持相同机位、种子、分辨率与画质档位。

加 `-BurstFullTake`，在 `-BurstView` 的 20 至 23 号机位每隔一帧保存一张，文件名保留原始 60 Hz 帧号。最后保存到 1109 帧，覆盖完整余烟及清空后的地面。叠加 `-ProjectileQuick` 可稀疏抽查。`-GroundReveal` 会主动清烟，检查消散时请去掉这个参数。

### 维护生成资产

爆炸材质和图集按[本机爆炸序列](#本机爆炸序列)生成。下方命令用于重新生成独立预览蓝图及其场景，源地图 `L_Snowford` 只读。已有预览关卡且省略 `-RebuildPreview` 时仅更新蓝图。

```powershell
& $Editor $Project -run=SnowfordExplosionPreview -RebuildPreview -nullrhi -unattended -nop4 -NoSound
if ($LASTEXITCODE) { throw '生成预览蓝图和地图失败' }
```

## 无画面专项回归

先从「构建」段设置路径变量。`-nullrhi` 适合逻辑和碰撞测试，不验证屏幕布局、真实阴影或混音。以下两项不依赖整局日志。

```powershell
$Base = @('-game','-nullrhi','-unattended','-nop4','-NoSplash','-NoSound','-UseFixedTimeStep','-FPS=60','-CombatTrace')
& $Editor $Project @Base -CombatSupportTest "-abslog=$Out\support.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\support.log" -Pattern 'support_test cases=[1-9]\d* failures=0\b')) { throw '支援检查未通过' }
& $Editor $Project @Base -CombatFractureTest "-abslog=$Out\fracture.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\fracture.log" -Pattern 'fracture_test cases=[1-9]\d* failures=0\b')) { throw '场景破坏检查未通过' }
```

- [支援测试](../game/Source/HOMG2/Combat/CombatOrdnanceTests.cpp) 覆盖有限库存、烟幕、友军横穿、冷却、危险中止、单次指定和自主任务并存等。独立试验场还检查低墙上举、两侧拐角、到位前禁射、友军横穿停火和掩体后投雷的库存与时效。指定 RPG 对地面与墙面各用 16,384 个种子，在空旷测试场按 120 Hz 推进弹体到首次真实碰撞。筛选 `designation_accuracy` 查看 5 米和 10 米内的累计数量及 `wrong_height`。两项分别允许相对目标 50% 和 90% 偏差小于 2 个百分点，所有弹体必须发生碰撞，高墙测试不得掉层。检查日志内 `support_test failed` 定位失败项。
- 支援测试的两条 `wall_approach` 对应广场围栏的两个起步位置。测试只指定第一处掩体，之后由实际寻路、烟幕、射位和弹体模拟处理。两次都必须到达首个掩体、等烟通行、保持指定散布、42 秒内出手一发、剩 7 枚并命中二层。与真实视口的 `OrdersPIE` 互补。
- [破坏测试](../game/Source/HOMG2/Snowford/SnowfordFractureTest.cpp) 在已知位置逐次命中，验证完整墙、替换后的墙芯、贯通后指定点失效，以及树干、废墟的射线、通路和重置。测试点位随地图几何一起维护。

## 战术 AI 与动作

战术专项 `-CombatTacticsTest` 使用协同示例和独立路网。后者经过平移、旋转，没有预设掩体，还能关闭道路标记。成功条件为 `ai_test` 的 `failures=0`。

- 路线：检查路外落点、受压离开车道、起步遇到台阶、出口受阻、穿越中途断路或缺弹、相向让行和折返识别。车辆堵路后再选的路线也须避开车身。短拐角后方无直连路点时可按来路接回，出现新障碍则不允许通过。`cover_rejoin` 只记录找到连接，实际放行仍看 `cover_leg`。
- 跨队室内选位：检查单个邻兵、另一小队预订出口、明确的玩家命令、迫近危险和仅剩一处掩体。整局对照可用 `-CombatCombinedArms -CombatCheck -CombatSeed=324`，比较 `group_5s` 和 `mixed_5s` 占 `samples` 的比例，同时核对结算与逐步保护。不同战斗时长不能直接比较累计次数。
- 烟幕：检查转弯、交叉火力、未送达的侧翼报告、路线上的烟、遮住整段路线的墙、烟幕衔接和补烟时延。友军车辆即将驶入落点时不能投烟。等待即将超时时烟弹才落地，仍需等烟团成形。
- 烟边：在两个相差 90 度的路网上分别检查左右两侧。身宽遮住六成可跑，五成和四成要等；在途、未成形、提前消散、反向火力仍可见时不能放行。两条 `smoke_edge_test` 应各走完 9 米，`width_pct=60`、`edge_steps` 大于 0，且 `gaps=0 stopped=0`。
- 战斗：检查空地禁射、原地急救、受阻续救、二次倒地和路外拖行。带物理的拖行另用 `-CombatEvacTest`，救援者倒地加 `-CombatDropTest`，救援截止时刻加 `-CombatRescueWindowTest`。
- 地图实测：`HOMG2.Snowford.IntentPIE` 包含外墙、树干和围栏旁的近敌对峙。检查短距离退路以及实际开火时的方向掩护。`OrdersPIE` 在实际视口验证三人绕行、落位和指定发射。非录制模式在模拟第 29 步重新确认地面指定，覆盖原先会找不到散布落点的情况。

### 检查掩体、烟幕与射击日志

从仓库根目录执行 `python -B -X utf8 game/Scripts/Combat/measure_tactics.py --check <日志路径...>`，每局输出一行 JSON。普通和协同场景均可使用。严格检查需要当前版本的 `-CombatTrace` 整局日志，包括 `end` 之后同一时刻的快照。`final_snapshot` 按 `posture` 核对各方存活人数，按每人的 `unit` 累计发射数核对逐发 `shot`。结算或审计缺失、移动或遮挡违规、漏记出膛等均返回非零。对照旧版或只分析一段日志时去掉 `--check`。

改动日志字段或检查器时，运行 `python -B -X utf8 game/Scripts/Combat/test_measure_tactics.py -v`。这组离线正反例不启动 UE，也不依赖本机录像或历史日志。它会检查多局日志中某一局失败后是否继续检查其余局。

- `road_audit` 是每秒 30 次按脚下道路标记记录的辅助检查，验证路面没有停步和作战动作。`exposure_audit` 独立核对所有行进段。`transit` 为行进采样，`stopped` 统计停步或开火等冲突动作，`sightlines` 记录需要烟幕的可见采样，`gaps` 记录这些位置的遮光不足，`no_shelter` 记录没有掩体的普通落点。预期 `stopped`、`gaps`、`no_shelter` 都为 0。
- `cover_leg.width_pct` 是起步前按沿途各采样点、各方向估计的最小遮挡身宽百分比。60 表示六成放行，100 表示全宽，0 表示地形等条件下这段无需烟幕。`exposure_edge` 单独记录实际脚步中只有六成至九成被挡住的位置和观察方向。`exposure_audit` 的 `edge_legs` 和 `edge_steps` 分别核对部分遮挡的放行段数与实际采样数。烟会继续扩散，二者不要求相等。整局统计中的 `six_tenths_legs` 与 `six_tenths_steps` 只计恰好六成的记录。
- `cover_leg` 记录起止点、路径长度、转弯、等待、射线和放行状态。`screen_impact` 按出手时保存的路线核对真实烟弹落点，`clear_m` 是到全部路径折线的最短距离，`between` 标记是否挡在行进段和威胁之间。`shot` 的 `protected_origin` 按实际射击方向验证，`offset_cm` 记录到可缩回位置的距离。`measure_tactics.py` 的 `protection` 汇总以上指标。原始 8 对 8 的整局检查要求幸存者预订过掩体，保留 `smoke_stock`、`smoke_delivery`、`smoke_issue` 和 `smoke_call` 的后方库存核对。
- `smoke` 分开统计本人投烟（`own`）、队友协助（`assisted`）和补给点直发（`depot`）。`delivered` 是到库数量，`issued` 是领走数量，`remaining` 是按阵营核算的期末库存。检查器还会对照每名士兵的初始携行量、领用、实际投掷和局末余量。阵营来自 `posture` 的 `team`，不按编号切半。
- 穿越烟按发射者、受护者和时间配对。手投烟等引信，补给点直发烟可以提前碰撞起烟。未匹配的发射只有在结算时尚未超过引信期限才计入 `airborne`，详情见 `in_flight`。超期、失效、重复或错配落点均判失败。时间允许 0.02 秒误差，涵盖模拟步和日志舍入。不能把局末在途弹计作实测落点。
- `spacing` 中的 `samples` 是可行动人员的每秒快照数。`pair_3m` 为 3 米内有友军的采样，`group_5m` 为 5 米内至少两名友军的采样，`group_5s` 要求连续至少 5 个这样的快照。`mixed_5s` 另要求每次都至少有一名来自友方其他小队。`longest_group` 是单人连续满足聚集条件的最长采样数。距离只按同阵营人员的水平坐标算，不区分墙的两侧，包含过门和短时交汇。同一秒多人同时满足条件会分别计数。旧日志未记阵营时只按原始两种示例的交替小队编号推断阵营。
- `road_still` 仅用于与旧版比对。它统计脚下是道路且过去约一秒累计路程增加不超过 20 厘米的采样。即将踏入车道前的等待也可能占去这一秒的大部分时间，验收停步应看逐步的 `stops`。`per_1000s` 仍保留历史口径，依次给出每千个可战斗人秒的无近期接敌停滞、路面静止战斗和短时折返。短时折返要求 2 至 5 秒走过至少 4.75 米且终点距起点不超过 1.55 米，排除开枪和探身等动作。该统计用于定位可疑时段，不能区分所有合理回撤与卡位。`posture` 记录任务和下个路点，`disperse`、`relocate` 记录分散和换位，`evac_retry`、`evac_cancel` 记录救援换点与释放任务。

输出的 `fire` 按实际出膛记录计算。`rifle_cover` 为有掩体的步枪点射总数，`overhead`、`left`、`right` 分别为上举、左伸、右伸。`shared_start` 和 `shared_end` 统计第一发或最后一发与同小队其他射手相差不超过 120 毫秒的点射轮数，分母是 `squad_bursts`。中断时按最后实际打出的一发计算。`frag_first_180s` 只算开局三分钟内真正出手的破片手雷，比较时使用相同的阵容和种子。

构建编辑器后，沿用上方的 `$Base`、`$Project`、`$Out` 和 `$Editor`。默认地图配置使用 8 对 8，`-CombatCombinedArms` 扩充为每边两个小队、三辆支援车。参见[配置与职责](TacticalAI.md)。

```powershell
& $Editor $Project @Base -CombatAutoStart -CombatCombinedArms -CombatTacticsTest -DisablePlugins=UnrealAgentLink "-abslog=$Out\tactics.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\tactics.log" -Pattern 'ai_test cases=[1-9]\d* failures=0\b')) { throw '战术检查失败' }

& $Editor $Project @Base -CombatCombinedArms -CombatCheck -CombatAIProfile -CombatSeed=323 -CombatRounds=1 -CombatAuditLimit=7200 -DisablePlugins=UnrealAgentLink "-abslog=$Out\combined.log"
if ($LASTEXITCODE -or !(Select-String -Quiet -Path "$Out\combined.log" -Pattern 'end .* elimination remaining')) { throw '协同对局未完成' }
python -B -X utf8 game/Scripts/Combat/measure_tactics.py --check "$Out\combined.log"
if ($LASTEXITCODE) { throw '协同对局移动或射击检查失败' }
```

[TacticsTests.cpp](../game/Source/HOMG2/AI/TacticsTests.cpp) 的独立用例覆盖成员归属、旧指令、跨队转报、阵营火力记忆、弹道近失、姿态、躲雷、补给、车辆和重置。另用 `HOMG2.Snowford` 运行编辑器内的部署、观战、战斗意图和指令用例。用 `-CombatCombinedArms -CombatDeploymentCheck` 启动独立游戏模式且保留部署界面，可以检查额外队员的选择、开局、Ctrl 选择小队及 Ctrl + Shift 追加小队。检查 `Combined deployment complete failures=0` 并查看 `game/Saved/Support/CombinedDeployment`。旧的 `check_battle.py` 包含原始阵容、旧日志格式和行为阈值，不用于新增的协同场景。`ai_profile` 按十秒模拟时间列出感知和战术地图、小队协调、车辆与个人决策的累计耗时，未含绘制、物理和图形驱动。

用以下命令复查举枪、左伸、右伸、卧倒和匍匐。加 `-CombatPoseTrace` 可用 `hand_pose` 核对头、枪口和双腕相对角色的位置，单位为厘米。该镜头在空路面演示姿势，只在编辑器开发模式且带 `-unattended` 时生效。要判断士兵有没有实际执行盲射，请看普通对局中的 `shot`，`hand=1` 且 `side` 为 0、-1、1 分别表示上举、左伸、右伸。`corner_step` 和 `sheltered_fire` 只记录靠边和准备动作。移除 `-CombatPoseStudy` 后，`-CombatScene=29 -CombatSubject=10` 可跟拍实战中的内部编号 10，`-CombatScene=30 -CombatVehicle=3` 可跟拍车辆 3。前者使用内部编号，与阵营内显示的序号不同。

```powershell
& $Editor $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1280 -ResY=720 -UseFixedTimeStep -FPS=60 -unattended -NoSound -nop4 -NoSplash -DisablePlugins=UnrealAgentLink -CombatAutoStart -CombatScene=29 -CombatYaw=-106 -CombatPoseStudy -CombatFrames=333 -SnowfordWarmup=18 "-CombatRecord=$Out\PoseStudy" "-abslog=$Out\PoseStudy.log"
```

## 相机与整局

沿用上段的 `$Base` 和 `support.log`。下面四局用于复查流程和库存，样本不足以推断阵营平衡或精度分布。

```powershell
& $Editor $Project @Base -CombatCameraCheck "-abslog=$Out\mainkeys.log"
if ($LASTEXITCODE) { throw '相机测试进程失败' }
& $Editor $Project @Base -CombatCheck -CombatSeed=323 -CombatRounds=4 -CombatAuditLimit=7200 "-abslog=$Out\mainrounds.log"
if ($LASTEXITCODE) { throw '整局测试进程失败' }
python -B -X utf8 game/Scripts/Combat/measure_tactics.py --check "$Out\mainrounds.log"
if ($LASTEXITCODE) { throw '整局移动或射击检查失败' }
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

爆炸验证见[雪渡地面命中](#雪渡地面命中)和[爆炸烟尘](../game/Scripts/Snowford/README.md#爆炸烟尘)。只有在编辑器的 `-CombatDeploymentCheck -ProjectileView` 测试镜头中跳过自主火箭弹的随机散布，保留碰撞检查。普通对局和常规 PIE 均使用原有散布。

自动观战使用 `HOMG2.Snowford.DirectorPIE` 和 `-SnowfordDirectorDebug`。核对 `Result={Success} Name={DirectorPIE}`，确认自动接管、手动交还和恢复都沿用同一架相机。要检查爆炸画面的前后遮挡、余烟与播放时钟，使用上面的 `SnowfordExplosionPreviewPIE`。要查看双方面对面、跟移和拉高的连续画面，见[雪渡实录](../game/Scripts/Snowford/README.md#连续运镜检查)。`camera` 的 `seq` 标记运镜意图变化，不能用来计数剪切。

对照《Defilade》时使用固定视角 21 并保留全画面。参考原片以 30 帧每秒播放，雪渡以 60 帧每秒连续录制。第一次明显白闪是参考第 1056 帧和雪渡截图第 63 帧。参考逐帧前进时，雪渡每次取后两帧，比较到爆闪后 3 秒。参考镜头随后会推进并抬出烟顶，因此逐帧对照片用于核对时序，固定视角也用来区分出画和消散。雪渡录制参数可用 `-ProjectileView=21 -BurstView -BurstAngle=38 -PlumeYaw=70 -BurstRange=3200`，并去掉 `-ProjectileQuick`。

## 其他回归入口

| 改动 | 检查 |
| --- | --- |
| 室内接敌或拖救 | `-CombatCQBProbe`、`-CombatEvacTest`、`-CombatDropTest` 和 `-CombatRescueWindowTest` 的组合见 [专项命令](../game/Scripts/Snowford/README.md#复测) |
| 爆炸、弹坑或精度 | [实际碰撞和落点检查](../game/Scripts/Snowford/README.md#爆炸与地表破坏) 与 [破坏文档](Destruction.md) |
| 声音、混音 | [战斗声音](../game/Scripts/Snowford/README.md#战斗声音) 使用 `-AudioMixer` 和 `-CombatMixCheck`，去掉 `-NoSound` |
| 材质、地图生成和冬季植被 | [重新生成与检查](../game/Scripts/Snowford/README.md#重新生成)。全量重导入会覆盖同名地图和生成资产 |
| 旧战场和双客户端 | [Field 工具](../game/Scripts/Field/README.md) 使用独立的菜单和地图 |
| Python 战斗原型 | `python -B -m unittest discover -s game/Scripts/M2AI -p test_battle.py`，结果只适用于原型 |
