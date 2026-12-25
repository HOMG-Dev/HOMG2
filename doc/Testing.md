# 编译与回归

从仓库根目录用 PowerShell 运行。示例按本机 UE 5.8.4 安装路径编写，换机器只需调整 `$Engine`。日常播放使用已入库的关卡和资产，无需执行地图生成或打包。

## GPU 与显存

雪渡对战和[独立爆炸资产](#独立爆炸资产)共用粒子和体积烟。每个表现组件最多显示离相机最近的 16 个爆炸烟团。每次分配烟团时，按当前视距和该组件的活动爆点数选择网格。RPG 取实际距离，手雷按实际距离的 1.5 倍选档。先判断低档，再判断中档。已在播放的烟团保留网格和种子，移动相机不会从头起爆。

| 档位 | 新爆点选档条件 | 网格 | 每个爆点两张纹理 |
| --- | --- | ---: | ---: |
| 低 | 距离超过 125 米或至少 6 发 | 40³ | 0.98 MiB |
| 中 | 距离超过 65 米或至少 3 发 | 56³ | 2.68 MiB |
| 高 | 其余情况 | 80³ | 7.81 MiB |

每个网格使用两张 `PF_FloatRGBA` 三维纹理存储密度与光照等信息。所有爆点共用一个 96³ 涡流场，约 6.75 MiB。表中为原始纹理大小，未计入复用池、临时缓冲、显存分配对齐和其他场景资源。用 `stat gpu`、`stat rhi`、`stat streaming sortby=name maxhistoryframes=1` 和 `ProfileGPU` 可进一步定位开销。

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

在 `L_Snowford` 的默认 16 人对战检查闪光与植被投影。只跑独立爆炸关卡无法覆盖这项开销。[DeploymentPIE](../game/Source/HOMG2/Snowford/SnowfordPIETest.cpp) 会核对田草存在且投影实例数为 0。[SnowfordExplosionPreviewPIE](../game/Source/HOMG2/Snowford/SnowfordExplosionPreviewPIETest.cpp) 检查墙面闪光不投影、遮光材质的命中面参数正确、同一灯光复用于地面命中时已移除遮光材质。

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

以下为阴影与光照缓存调整前的爆炸专项基线。UE 5.8.4 编辑器游戏模式，RTX 3060 Ti、Ryzen 7 7800X3D、D3D12 SM6、1280×720、限帧 60。场景为同一机位的雪地近景。下表时间单位为毫秒，除 P95 外均取中位数。GPU 和本地显存包含整个场景，透明通道也含其他透明物体。此处没有运行雪渡 8 对 8 模拟。

| 同时起爆的 RPG | 全场 GPU | 全场 GPU P95 | 透明通道 | CPU 爆炸更新 | 本地显存 MiB |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 5.77 | 6.51 | 0.003 | 0.001 | 3019.03 |
| 1 | 7.95 | 9.04 | 1.291 | 0.090 | 3038.91 |
| 4 | 9.31 | 10.51 | 3.304 | 0.193 | 3046.16 |
| 8 | 10.07 | 11.31 | 3.416 | 0.250 | 3048.03 |

先设置下节的 `$Editor` 和 `$Project`。按以下方式录制，每个 CSV 包含 1450 个数据帧。用 `ExplosionPhase` 定位首个完整周期，预热后再跳过首轮，取接下来四个完整周期。本次对应从 0 开始计数的第 360 至 1319 帧。核对 `ExplosionPlumes` 与目标数量相同。P95 取 960 个值升序排列后第 913 个。八发首次激活的 `GameThread/ExplosionUpdate` 为 4.57 毫秒，后四轮峰值 1.83 毫秒。

```powershell
$Map = '/Game/Combat/FX/L_SnowfordExplosionPreview'
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
foreach ($Count in 0,1,4,8) {
    $Name = "SnowBlast-$Stamp-$Count.csv"
    & $Editor $Project $Map -game -RenderOffscreen -windowed -ForceRes -ResX=1280 -ResY=720 -unattended -nop4 -NoSplash -NoSound -DisablePython -csvGpuStats -csvCompression=0 -ExitAfterCsvProfiling "-SnowfordExplosionCount=$Count" "-ExecCmds=t.MaxFPS 60,csvprofile STARTFILE=$Name,csvprofile FRAMES=1450"
    if ($LASTEXITCODE -or !(Test-Path "game/Saved/Profiling/CSV/$Name")) { throw "未生成 $Name" }
}
```

### 完整体积流体诊断

用 `-HOMG2HighCostBlast` 切换到完整流体求解器。该模式每个爆点使用三张 `PF_FloatRGBA` 三维纹理，保存速度、气体与传输光照。已有烟场会随相机距离重采样，按世界坐标保留运动。两个分界分别有 270 至 310 米、570 至 630 米的回差区间，避免在边界反复切档。下表仅适用于该模式。

| 爆点类型与镜头距离 | 网格尺寸 | 三张常驻 3D 纹理估算 | 相对满精度 |
| --- | ---: | ---: | ---: |
| RPG，近于 300 米 | 96 × 96 × 80 | 16.88 MiB | 100% |
| RPG，300 至 600 米 | 72 × 72 × 60 | 7.12 MiB | 42% |
| RPG，远于 600 米 | 56 × 56 × 48 | 3.45 MiB | 20% |
| 手雷，近于 300 米 | 64 × 64 × 56 | 5.25 MiB | 100% |
| 手雷，300 至 600 米 | 48 × 48 × 42 | 2.21 MiB | 42% |
| 手雷，远于 600 米 | 40 × 40 × 36 | 1.32 MiB | 25% |

[烟场诊断步骤](../game/Scripts/Snowford/README.md#完整流体诊断)使用 `-HOMG2HighCostBlast -BlastInspect` 读回体素，检查衰减、重心和回卷。诊断读回会干扰性能测量。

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

在编辑器打开 [L_SnowfordExplosionPreview](../game/Content/Combat/FX/L_SnowfordExplosionPreview.umap)，点击「播放」。[BP_ProceduralExplosion](../game/Content/Combat/FX/BP_ProceduralExplosion.uasset) 默认延迟 0.35 秒起爆，每 4 秒循环。按空格立即重播。[蓝图使用说明](../game/Scripts/Snowford/README.md#独立爆炸资产)列出风、地表和随机变化选项。

### 自动化检查

在[构建](#构建)一节设置好变量后运行。`SnowfordExplosionPreviewPIE` 检查起爆碎块、三维纹理、镜头移动时的烟团连续性、停止与重播、随机变化和固定种子复现、24 发时最多 16 个烟团及到期清理。`ImpactSmokeLOD` 检查完整流体模式的分档和回差。两项均应成功。

```powershell
$Map = '/Game/Combat/FX/L_SnowfordExplosionPreview'
$Run = Join-Path $Out ("Blast-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $Run | Out-Null
& $Editor $Project $Map -RenderOffscreen -windowed -ForceRes -ResX=1600 -ResY=900 -unattended -nop4 -NoSplash -NoSound -NoLiveCoding -NoRestoreOpenAssetTabs '-ExecCmds=Automation RunTests HOMG2.FX;Quit' '-TestExit=Automation Test Queue Empty' "-ReportExportPath=$Run\Report" "-abslog=$Run\PIE.log"
if ($LASTEXITCODE) { throw '爆炸测试进程失败' }
$Report = Get-Content "$Run\Report\index.json" -Raw -ErrorAction Stop | ConvertFrom-Json
$Log = Get-Content "$Run\PIE.log" -Raw -ErrorAction Stop
foreach ($Case in 'ImpactSmokeLOD','SnowfordExplosionPreviewPIE') {
    if (!$Log.Contains("Result={Success} Name={$Case}")) { throw "$Case 未通过" }
}
if ($Report.failed -or $Report.notRun -or $Report.succeededWithWarnings -or $Report.succeeded -lt 2) { throw '请核对爆炸测试报告' }
```

要一并复查部署、指令和指定打击，将过滤器改为 `HOMG2.FX+HOMG2.Snowford`，添加 `-CombatTrace -SnowfordPIEShots`。核对以上两项与[三项雪渡测试](#验证指令与真实视口)，再用 `check_battle.py --orders-pie` 检查本次日志。

### 固定机位、绕拍与连续起爆

以下命令从第 0 帧起爆，录制 60 fps、4 秒的 PNG 序列。每次使用新目录。绕拍时给编辑器追加 `-SnowfordExplosionOrbit=115`。连续看三轮时将 `$Count` 改为 720。用 `-SnowfordExplosionSeed=1` 指定起始变化值，附加 `-SnowfordExplosionFixed` 让同一爆点重复同一轮运动。

```powershell
$Map = '/Game/Combat/FX/L_SnowfordExplosionPreview'
$Count = 240
$Frames = (New-Item -ItemType Directory -Path (Join-Path $Out ("Explosion-" + (Get-Date -Format 'yyyyMMdd-HHmmss')))).FullName
& $Editor $Project $Map -game -RenderOffscreen -windowed -ForceRes -ResX=960 -ResY=960 -unattended -nop4 -NoSound -NoSplash -DisablePython -UseFixedTimeStep -FPS=60 "-SnowfordExplosionFrames=$Frames" "-SnowfordExplosionFrameCount=$Count" -SnowfordExplosionImpactFrame=0 "-abslog=$Frames\Capture.log" '-LogCmds=LogCombat Verbose'
if ($LASTEXITCODE) { throw '录制失败' }
$Log = Get-Content "$Frames\Capture.log" -Raw -ErrorAction Stop
if (!$Log.Contains('Played BP_ProceduralExplosion') -or !$Log.Contains("Captured $Count frames")) { throw '录制日志不完整' }
foreach ($Index in 0..($Count - 1)) {
    if (!(Test-Path (Join-Path $Frames ('Explosion_{0:D4}.png' -f $Index)))) { throw "缺少第 $Index 帧" }
}
```

`Particle blast seed=` 记录起爆时的变化值。录制器在最后一张图写完后才退出，日志末尾可能出现下一轮的起爆记录。需要检查原有音效时，去掉 `-NoSound`，单独使用 `-AudioMixer -SnowfordExplosionAudioOnly` 和新目录录制 `Explosion.wav`。实时录音时去掉固定步长参数，保持相同的起爆帧并核对录音时长。

### 雪渡地面命中

用主地图的专项镜头检查弹道、接触面、喷土和弹坑。`-ProjectileView=21` 为泥地 RPG，`23` 为泥地手雷。去掉 `-ProjectileQuick` 以获得连续画面。日志中应有实际 `impact`、`GroundFX crater` 与 `blast` 记录。普通对局保留自主射击的随机散布。

```powershell
$Field = (New-Item -ItemType Directory -Path (Join-Path $Out ("Field21-" + (Get-Date -Format 'yyyyMMdd-HHmmss')))).FullName
& $Editor $Project -game -RenderOffscreen -windowed -ForceRes -ResX=1080 -ResY=720 -unattended -nop4 -NoSplash -DisablePython -NoSound -UseFixedTimeStep -FPS=60 -CombatDeploymentCheck -CombatTrace -BurstView -BurstRange=2410 -BurstAngle=36 -PlumeYaw=76 -ProjectileView=21 "-ProjectileFramesDir=$Field" "-abslog=$Field\Field21.log"
if ($LASTEXITCODE) { throw '雪渡地面命中录制失败' }
Select-String -Path "$Field\Field21.log" -Pattern 'Display: impact ','GroundFX crater','Display: blast '
```

### 维护生成资产

仅在改动相应源文件时运行对应命令。材质生成脚本会把 [ProceduralBlast.ush](../game/Shaders/Combat/ProceduralBlast.ush) 写入 `M_ProceduralBlast`。最后一条命令会保存蓝图并重建独立预览关卡，源地图 `L_Snowford` 只读。已有预览关卡且省略 `-RebuildPreview` 时仅更新蓝图。

```powershell
# 修改闪光的命中面遮光范围时，只需重建 M_ImpactFlash。
$Flash = (Resolve-Path game/Scripts/Combat/impact_flash.py).Path
& $Editor $Project -run=pythonscript "-script=$Flash" -nullrhi -unattended -nop4 -NoSound
if ($LASTEXITCODE) { throw '生成闪光遮光材质失败' }

$Script = (Resolve-Path game/Scripts/Combat/procedural_blast.py).Path
& $Editor $Project -run=pythonscript "-script=$Script" -nullrhi -unattended -nop4 -NoSound
if ($LASTEXITCODE) { throw '生成体积材质失败' }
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

爆炸验证见[雪渡地面命中](#雪渡地面命中)和[爆炸烟尘](../game/Scripts/Snowford/README.md#爆炸烟尘)。只有在编辑器的 `-CombatDeploymentCheck -ProjectileView` 测试镜头中跳过自主火箭弹的随机散布，保留碰撞检查。普通对局和常规 PIE 均使用原有散布。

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
