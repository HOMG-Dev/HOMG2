# M2 B2 导航与局部避让 (#71)

## 交付范围

B2 把 M2 单回合的自主移动接到固定步模拟：导航控制层只生成 `FM2UnitDecisionIntent`，`UM2FixedStepSimulation` 仍是唯一 Mass 位置写入入口。`AFieldGameMode` 只在真实场景服务存在的 M2 World 绑定该控制层；M1 和没有 `AM2SceneService` 的合成测试 World 保持 A3 的 `m2_no_policy_hold`。

```text
UM2FixedStepSimulation::ExecuteFixedStep
  sample all participants in stable GUID order
  -> UM2NavigationController::BuildDecisionIntent
       scene target + Recast full path + waypoint
       deterministic neighbor/sweep/nav candidate scoring
  -> stable GUID ordered SubmitIntent
  -> UnitModel::SetUnitLocation
```

Actor tick 和 `AM2UnitMarker` 只读取模拟结果并插值展示，不写回 Mass。

## 生产接线

- `AFieldGameMode::ConfigureM2FixedStepSimulation()` 获取 `UM2NavigationController` World subsystem。
- 找到 `AM2SceneService` 时先 `RefreshScene()`，再配置导航控制层；配置失败会让 M2 默认兵力初始化失败，不会静默退回 Hold。
- 只有无 SceneService 的合成 World 允许继续使用 no-policy hold。
- `Ready()` 进入 Spectating 后固定步会话启动并保留导航 controller。
- Settlement 先冻结固定步，再清空 controller 绑定；World teardown 同样清理。
- controller 发射路径时，同队目标来自 `AM2SceneService` 的 target；测试使用仅 Editor 编译存在的目标 override，避免依赖菜单/玩家操作。

## 配置

`AFieldGameMode::M2NavigationConfiguration` 暴露以下参数：

| 字段 | 默认值 | 含义 |
| --- | ---: | --- |
| `MaxSpeedUUPerSecond` | `420` | 固定步位移上限，20 Hz 下每步最多 `21uu` |
| `AgentRadius` | `35` | marker 圆柱匹配半径，用于 sweep 与邻兵间距 |
| `SeparationPadding` | `12` | 两队/邻兵额外间距；目标最小中心距为 `2*35+12=82uu` |
| `WaypointTolerance` | `45` | 进入该半径后推进到下一 waypoint；避免圆柱在 35uu 墙厚拐角过早切角 |
| `ArrivalTolerance` | `100` | 距目标该半径内记为到达 |
| `ProjectionExtent` | `(160,160,220)` | 候选点投影到 Recast NavMesh 的搜索范围 |
| `StallReplanSteps` | `20` | 对当前 waypoint 无进展的固定步阈值 |
| `BlockedReplanSteps` | `6` | 所有候选均被 sweep/邻居拒绝的连续固定步阈值 |
| `RepathCooldownSteps` | `2` | 路径失败后的确定性重试间隔 |

## 路径、候选和局部避让

### 完整路径缓存

- 以稳定 GUID 顺序处理每个 participant。
- `UNavigationSystemV1::ProjectPointToNavigation` 投影起点和本队目标。
- `FindPathToLocationSynchronously` 必须返回 `IsValid()`、非 partial、至少两个点的完整路径。
- 路径按 participant 缓存；缓存保存 goal、waypoint index、路径点、fingerprint、上次规划步、无进展步数、阻挡步数和 replan 次数。
- 到达当前 waypoint 的 `WaypointTolerance` 后按固定顺序推进。路径耗尽或距 goal 小于 `ArrivalTolerance` 时 Hold。
- 首次查找失败后保持 `bHasPath=false`，但记录 `LastPlannedStep`；之后同 goal 仍会在 `RepathCooldownSteps` 到达后重新调用 `FindPath`，可在动态 Recast 更新完成后恢复。
- goal 变化、无进展或连续阻挡都会触发强制重规划。

### 局部候选

每一步从整步只读 `SampledParticipants` 快照出发，目标方向为当前 waypoint 方向。候选角顺序以稳定 GUID 决定让行侧，包含：

```text
0, +/-30, +/-60, +/-90, +/-135, 180 degrees
```

每个候选必须：

1. 投影到 NavMesh，且投影误差不超过 `2*AgentRadius`。
2. 从当前位置到候选点以 `AgentRadius=35` 球体对 `ECC_Pawn` 做 sweep，不能碰到 WorldStatic/WorldDynamic。
3. 与快照中所有其他单位保持至少 `82uu` 中心距离。
4. 用前向投影、最近邻间距和偏转角评分；同分由固定候选顺序与 GUID 让行方向决定。

若必须共同接近的双方都基于旧快照移动，会因异步提交产生穿透。为避免该竞态，数值较小 GUID 在 `82 + 2*单步位移` 范围内拥有让行权；较后者 Hold。由此不依赖随机数、输入顺序或 actor tick 顺序。

### 诊断

`FM2NavigationEvent` 记录：

- `PathBuilt` / `PathRejected` / `PathReplaced`
- `Blocked` / `Arrived`
- 固定步号、稳定 Member GUID
- `PreviousPathFingerprint` 和 `NewPathFingerprint`
- 路径点数、目标、原因

Path fingerprint 忽略 `PathPoints[0]` 动态起点，仅固定量化哈希后续 waypoint/goal；因此同路线不同 Start 得相同 fingerprint，南口封闭后的北口拓扑必须不同。`PathReplaced` 的旧 fingerprint 来自重建前状态，新 fingerprint 来自本次 `FindPath` 结果。事件缓冲最多保留最新 4096 条，`FM2NavigationRunSummary` 累计 decision/path/build/replacement/block/wait/arrival 数量。

## 真实地图 PIE 自动化

测试名：`HOMG2.M2.NavigationMapPIE`。

测试文件：`game/Source/HOMG2/M2/M2NavigationTests.cpp`。

流程：

1. `FEditorLoadMap` 加载 `/Game/Maps/M2/L_M2_Field`。
2. 地图加载完成后由 latent command 请求 PIE，等待真实 GameMode/SceneService/Recast/子系统出现。
3. `AFieldGameMode::InitializeM2ForcesForTest()` 启用 M2 单回合、创建 12 个 Mass 单位和导航绑定；测试 fixture 使用固定的 Session/Battalion/Member GUID，保证稳定 GUID 让行顺序可复现。
4. 在已有中央墙两端临时构造两个真实碰撞、参与 NavMesh 的窄口：
   - Vanguard lane：`y=-1200`
   - Opposition lane：`y=+1200`
   - 开口宽 `320uu`
5. 调用 `UNavigationSystemV1::Build()`，等待构建结束，并断言两队 gate 起终点均能投影和取得完整同步路径。
6. 6 个 Vanguard 单位放在南 lane，6 个 Opposition 单位放在北 lane；分别覆盖到对面目标。
7. 暂停 match clock，并通过 `SetTestAutomaticTickEnabled(false)` 由测试紧密循环喂 synthetic render delta。
8. 每个固定步读取全部 Member 位置并检查：
   - 单步位移不超过 `420*0.05 + 2uu`
   - 每个实际移动段用 35uu 球体 sweep 无阻挡
   - 任意 pair 小于 `70uu` 的连续步数不超过 2
   - 至少一个 Vanguard 从南口跨越 `x=0`，至少一个 Opposition 从北口跨越
9. 30/60/120 FPS 各跑 600 个固定步（30 秒模拟时间）；比较 key-event checksum、terminal checksum、simulation transcript、navigation transcript、全部终态 transforms。
10. 封路回合先跑基线；当首个 Vanguard 接近南门、真实 sweep 开始阻挡时，在南 lane 生成真实 blocker、保留旧路径并暂时关闭测试路径查询、触发 `NavigationSystem::Build()`；由 `StallReplanSteps`/`BlockedReplanSteps` 触发固定步重规划并记录多次 `PathRejected`，`PathRejected` detail 包含 `cause=stall` 或 `cause=blocked`，冷却后恢复查询，等待 Recast 生成北口替代路径并产生 `PathReplaced(old != new)`。
11. closure 回合继续运行到 3000 固定步上限，断言：
    - 无进展达到 `StallReplanSteps` 后产生 `StallReplanCount > 0`
    - 每名 participant 的连续 `PathRejected` StepIndex 间隔不小于 `RepathCooldownSteps=2`
    - 恢复查询后出现 old/new fingerprint 不同的 `PathReplaced`
    - 至少 5/6 Vanguard 通过北门替代路线
    - `Navigation->GetRunSummary().ArrivalCount > 0`
12. baseline 回合用 `TSet<FGuid>` 分别统计每队唯一穿过指定 gate 的 Member：Vanguard 必须 6/6 过南门，Opposition 必须 6/6 过北门；30/60/120 三种帧驱动均通过 fixed-step observer 统计，gate/arrival 计数必须一致。closure 回合要求至少 5/6 Vanguard 从北门改道，并记录最终位置和实际路径点。

> 测试将 `UFieldMatchSession` clock 停止后手动推进固定步。每轮 DriveRun 在一次 latent `Update()` 内紧密完成，不等待真实 95 秒 Spectating timer，因此不会与 Settlement 自动冻结竞态。

## 命令

Editor Development：

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path

& (Join-Path $EngineRoot "Engine\Build\BatchFiles\Build.bat") `
  HOMG2Editor Win64 Development `
  "-Project=$ProjectFile" -NoHotReload -WaitMutex
```

真实地图 PIE 定向：

```powershell
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2.NavigationMapPIE" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi `
  "-abslog=C:\Users\10415\AppData\Local\Temp\HOMG2_B2_NavigationMapPIE.log"
```

M2/Framework/M1 回归：

```powershell
& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi `
  "-abslog=C:\Users\10415\AppData\Local\Temp\HOMG2_B2_M2.log"

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi `
  "-abslog=C:\Users\10415\AppData\Local\Temp\HOMG2_B2_Framework.log"

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M1" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi `
  "-abslog=C:\Users\10415\AppData\Local\Temp\HOMG2_B2_M1.log"
```

## issue #71 验收映射

| issue 验收 | 自动化证据 |
| --- | --- |
| 两组分别通过狭口 | baseline 用每队唯一 Member GUID 的 TSet 断言 Vanguard 6/6 过南口、Opposition 6/6 过北口；真实 Recast 路径已在启动前验证 |
| 圆柱不穿障碍 | 每个采样固定步使用 35uu 球体对 `ECC_Pawn` blocking geometry sweep |
| 不长期重叠 | 每步 pairwise distance 统计；中心距低于 70uu 连续超过 2 步即失败 |
| 封住原路线可转向替代通路 | 南口动态 blocker + `Build()`；要求先 `PathRejected`、再旧/新 fingerprint 不同的 `PathReplaced`，随后从北口跨越并到达 |
| 由 M2 单回合固定步驱动 | 所有位移只经 `UM2FixedStepSimulation::SubmitIntent`；PIE 使用真实 Mass、Recast、World collision，并验证 30/60/120 render delta 一致性 |

## 已知限制

- 当前导航只负责移动意图；战斗、导航权重战术、编队、铁丝网、地雷和效用决策属于后续卡片。
- 单位是 NavMesh 上的圆柱代理，不替换成 CharacterMovement；其他 Actor 若不在 Mass 参与者快照中，不会被单位避让逻辑主动绕开，但仍会被 capsule/sphere sweep 阻挡。
- Recast 动态更新仍是引擎异步过程；controller 通过固定步重试和阻挡阈值等待更新，生产延迟取决于 NavMesh tile 构建时间。
- 测试为验证窄口和封路，会临时生成真实碰撞 blocker 并使用测试专用 goal/path gate；不保存这些 Actor 到地图资产。
- 诊断环形事件只保留最新 4096 条；完整关键事件 checksum、终态 checksum 和累计计数不依赖事件缓冲是否截断。
- 固定步/导航状态仍是本地权威、game thread；本卡不新增网络复制或客户端预测。

## 本机验证记录

2026-12-05，UE 5.8.4，工作树分支 `codex/m2-b2`，基线 `d5429ae892e991d96dac3c3bb69fc8a881fd504b`。

- `HOMG2Editor Win64 Development`：`Result: Succeeded`，exit 0。
- `HOMG2 Win64 Development`：`Result: Succeeded`，exit 0，输出 `game/Binaries/Win64/HOMG2.exe`。
- `HOMG2.M2.NavigationMapPIE`：Targeted 1/1 Success，exit 0。
  - 30/60/120 FPS 均 600 fixed steps，gate 均为 Vanguard 6/6、Opposition 6/6。
  - closure：`StallReplanCount=936`、`PathRejected=45`、连续 rejection 最小 Step spacing 为 `RepathCooldownSteps=2`、`PathReplaced=12`、north-after-closure crossings 6/6。
  - 至少 5 条 replacement `PathPoints` 实际跨北门；initial closure paths 实际跨南门。
  - 同终点不同 Start 的 `ComputePathFingerprint` 相等；南口封路后的 replacement fingerprint 与旧南口 fingerprint 不同。
- 完整 `HOMG2.M2` 连续运行两次：两次均 8/8 Success，exit 0；两次 PIE checksum 均为 `89340389`。
- `HOMG2.Framework`：2/2 Success，exit 0。
- `HOMG2.M1`：14/14 Success，exit 0。
- 逐固定步：35uu sweep、速度上限、Z 恒定、70uu 直径重叠最长连续 0 步均通过。
- 日志：
  - `C:\Users\10415\AppData\Local\Temp\HOMG2_B2_NavigationMapPIE_44.log`
  - `C:\Users\10415\AppData\Local\Temp\HOMG2_B2_Final9_M2.log`
  - `C:\Users\10415\AppData\Local\Temp\HOMG2_B2_Final10_M2.log`
  - `C:\Users\10415\AppData\Local\Temp\HOMG2_B2_Final3_Framework.log`
  - `C:\Users\10415\AppData\Local\Temp\HOMG2_B2_Final3_M1.log`
