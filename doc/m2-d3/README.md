# M2/D3 由模拟事件驱动的单位、弹道与命中表现

## 范围

D3 为生产场景中的 M2 单回合增加独立表现消费层。它读取 D1 canonical projectile/damage、D2 applied damage/condition transition 和 Mass 权威状态，表现移动、开火、直射、范围弹体、命中、条件转换和失能；不写 Mass、simulation intent、Combat queue、D2 ledger，也不改变目标、伤害或结算。

主导模块：

- `AM2UnitMarker`：沿用两阵营蓝/红圆柱和固定步插值，增加移动、开火、伤情和持续失能姿态。
- `AM2UnitPresentation`：每个生产 M2 回合一个表现 Actor，按累计事件序号消费 canonical ring。
- `AM2PresentationCue`：短生命周期、无碰撞的世界 cue。
- `AFieldGameMode`：生产初始化、回合激活/停止、清理和 render toggle。

## 生产接线

仅当真实 scene-backed M2 单回合完成 `ConfigureM2FixedStepSimulation()` 后，`AFieldGameMode` 才创建 `AM2UnitPresentation` 并绑定：

- `UUnitModel`
- `UM2FixedStepSimulation`
- `UM2CombatSimulationSubsystem`
- `UM2UnitStateResolverSubsystem`
- GameMode 自己拥有的 12 个 `AM2UnitMarker`

表现默认开启。`AFieldGameMode::SetM2PresentationEnabled()` 和 `AM2UnitPresentation::SetPresentationEnabled()` 是显式 render toggle。关闭时：

- 不创建 projectile/damage/condition cue。
- 标记恢复直立、原始阵营色，隐藏额外状态。
- 仍推进 canonical event frontier，防止重新开启时回放旧事件。
- 不触碰 simulation 的任何输入或状态。

生命周期：

```text
Deployment
  -> clear production M2 forces/presentation
  -> initialize Mass + markers
  -> configure fixed-step / D1 / D2 / C4
  -> create AM2UnitPresentation (enabled by default)

Spectating
  -> StartSimulation reset subsystems/run generations
  -> AM2UnitPresentation::ActivateRound()

Settlement / Deployment
  -> AM2UnitPresentation::DeactivateRound()
  -> clear transient cues, retain persistent final marker conditions
  -> freeze simulation

Round cleanup / EndPlay
  -> presentation Shutdown + Destroy
  -> markers and Mass entities destroyed
```

## 事件消费与 exactly-once

D1/D2 增加只读 frontier/generation 访问：

- `UM2CombatSimulationSubsystem::GetTotalProjectileEventsAppended()`
- `UM2CombatSimulationSubsystem::GetTotalDamageEventsAppended()`
- `UM2CombatSimulationSubsystem::GetRunGeneration()`
- `UM2UnitStateResolverSubsystem::GetTotalAppliedDamageEvents()`
- `UM2UnitStateResolverSubsystem::GetRunGeneration()`

表现 Actor 不使用“当前 ring 数组是否为空”作为新事件判断，而是保存每类事件的累计 ordinal cursor。每次消费：

1. 由 `total - retainedCount` 计算当前 bounded ring 的可读起点。
2. cursor 落后于起点时，只增加 skipped count，不重复旧事件。
3. 从 cursor 到 total 逐个读取 retained event。
4. cursor 推进到 total。

run generation 改变时，清除旧 cue、重置 cursor 和 run-local统计，并从新 ring 的可读起点继续。这样覆盖：

- ring 饱合并丢弃旧事件
- 一帧执行多个 fixed steps
- frame skip / catch-up
- same-world reset 与新 seed replay
- round teardown 后重新创建

## 单位状态

`AM2UnitMarker` 继续每帧使用 `GetInterpolatedSimulationUnit()` 做位置插值和两阵营颜色，并增加 presentation-only 状态：

| 条件 | 表现 |
| --- | --- |
| Healthy | 原阵营色直立圆柱 |
| MOVING | 最近一次固定步位置变化时显示 `MOVING` |
| FIRING | 新 projectile 从 shooter 触发 0.65s 黄色脉冲和 `FIRING` |
| Wounded | 黄色状态环 + `WOUNDED` |
| Critical | 橙色状态环 + `CRITICAL` |
| Incapacitated | 完整长度圆柱变为倒地姿态，红色状态环 + 持续 `INCAPACITATED` |

HUD/世界标签使用稳定短 ID，如 `V A7C1` / `O 4B90`。标签朝向跟随当前 camera，避免背面镜像。阵营颜色不被状态色替代。

## 世界 cue

`AM2PresentationCue` 根据 canonical event 复制必要字段，不持有模拟子系统。所有 effect mesh 和 text component：

- `ECollisionEnabled::NoCollision`
- 不生成 overlap
- 不投影
- 生命周期有限
- Actor 到期自毁
- presentation Actor 最多保留 96 个 live cue，超限淘汰最旧项

事件到表现：

- `MuzzleFlash`：shooter 位置、黄色、`V/O FIRE DIRECT/AREA`
- `DirectTrace`：shooter 到 canonical impact 的细线 trace
- `AreaProjectile`：从 shooter 到 canonical impact 的弧形移动球体
- `Impact`：impact 位置脉冲，显示 `HIT` / `BLOCKED` / `NO DAMAGE`
- `DamageHit`：每个 D1 damage target 的 team-color 命中脉冲和伤害数值
- `Condition`：D2 `ConditionBefore != ConditionAfter` 时显示 `WOUNDED` / `CRITICAL` / `INCAPACITATED`

失能不由定时 cue 决定。D2 后 Mass 仍为 zero-health，marker 每帧读取权威条件，因此倒地和状态标签跨固定步、frame skip 和 Settlement 持续存在。

## 自动化覆盖

### `HOMG2.M2.Presentation.CueAndMarkerContract`

- Wounded/Critical/Incapacitated 到倒地、红环、`INCAPACITATED` 的映射
- render toggle 隐藏并恢复表现
- toggle 不改变 Mass health
- cue 禁用 collision/overlap
- cue 到期销毁
- area projectile 在 canonical 端点间动画

### `HOMG2.M2.Presentation.MapPIE`

真实地图 `/Game/Maps/M2/L_M2_Field`，生产 GameMode 初始化/清理路径、真实 scene、Mass、C1/C2/C3/C4、D1/D2、navigation 和 `AM2UnitPresentation`。测试建立可达 cover 和真实压力，不使用替代 simulation。

同一 seed 执行 presentation on/off 两次，每次 120 fixed steps：

- 比较 projectile/damage/combat/state/key-event/terminal checksum 和 transcript
- 比较 applied damage 数量、最终 Mass health/organization/location、safe condition 和 objective eligibility
- 比较 production `FieldMatchSession` condition result
- 验证 enabled 有 cue，disabled cue 为 0
- 验证 cue 数量不超过上限且全部无碰撞
- 在事件 frontier 不变时额外刷新两次，验证 cue 数量不重复
- 验证真实 moving intent 已提交、12 单位发生移动、6 单位失能

### `HOMG2.M2.Presentation.VisualCaptureMapPIE`

需要真实 RHI，不允许 `-nullrhi`。UE automation 使用 30 FPS 请求 300 张 game-viewport PNG，并写 frame/event CSV。120 fixed steps 后进入真实 `Settlement` 并停表，避免 Spectating 下条件更新再次启动 simulation。

NullRHI 全量回归中该测试显式输出 skip 信息并保持 suite green；RHI 捕获作为单独验收命令执行。

## 验收录像与时间戳

本地证据目录：`game/Saved/M2D3/`。

- 视频：`M2D3_issue80_presentation_20261206.mp4`
- Contact sheet：`M2D3_issue80_contact_sheet_20261206.png`
- 原始渲染帧：`d3_frames_20261206_212026/`，300 张
- 最终统一尺寸序列：`d3_frames_final_20261206/`，300 张，`1274x682`
- 事件时间线：`d3_event_timeline_20261206_212026.csv`
- 帧时间线：`d3_frame_timeline_20261206_212026.csv`
- 证据说明：`M2D3_issue80_visual_manifest_20261206.txt`
- RHI automation 日志：`automation-d3-visual-capture-20261206-final.log`

视频规格：H.264 / yuv420p / 30 FPS / 300 frames / 10.0s / 1274×682。

时间戳：

| 视频时间 | 可视事件 |
| ---: | --- |
| `00:00.000` | Opposition area fire；area projectile cue |
| `00:00.150` | 追加 area projectile / condition mutation |
| `00:00.400` | Vanguard direct trace；首批失能转换 |
| `00:00.450` | direct fire / 第二次失能转换 |
| `00:01.200` | direct fire / 失能转换 |
| `00:01.450` | direct fire / 失能转换 |
| `00:01.850` | direct fire / 失能转换 |
| `00:02.450` | 最后一次失能转换；随后继续移动 |
| `00:06.000` | 进入 Settlement；6 个失能单位保持倒地姿态和红色标签 |
| `00:06.000-00:10.000` | 最终结果保持，无重复 cue |

实际捕获统计：

```text
frames=300 nonEmpty=300
moved=12 incap=6 ordered=12
projectile/damage/condition cues=11/29/9
```

Capture polish 说明：原始 300 帧中，索引 `1/5/13/14/37/44/56/74` 错捕到 editor overview（`1082x557`）。最终序列仅用各自前一张真实 game-viewport 帧替换这 8 项；原始捕获目录未修改。其他帧保持原样，ffmpeg 不再发生 runtime resolution reconfiguration。

## 最终源代码复核录像（2026-12-06 21:49，Asia/Shanghai）

主代理在最终提交 `5597825`（含更短 V/O 单位标签）之后，重新运行真实 RHI 捕获：

- PR 可直接查看的最终录像：[M2D3_issue80_presentation_20261206.mp4](evidence/M2D3_issue80_presentation_20261206.mp4)；工作区原件：`game/Saved/M2D3/M2D3_issue80_presentation_master_review_20261206.mp4`。
- Contact sheet：[M2D3_issue80_contact_sheet_20261206.png](evidence/M2D3_issue80_contact_sheet_20261206.png)。
- 原始本次捕获：`game/Saved/M2D3/d3_frames_20261206_214947/`，300 张 PNG。
- 交付视频序列：`game/Saved/M2D3/d3_frames_master_review_20261206_214947/`，300 张 PNG，1274x682。
- 事件和帧时间线：[d3_event_timeline_20261206.csv](evidence/d3_event_timeline_20261206.csv)、[d3_frame_timeline_20261206.csv](evidence/d3_frame_timeline_20261206.csv)。
- 最终源码 RHI automation：`game/Saved/M2D3/automation-d3-visual-capture-20261206-master-review.log`。

RHI test 1/1 成功，300/300 帧非空；统计为 moved=12、incap=6、projectile/damage/condition cues=11/29/9。录像编码为 H.264/yuv420p、1274x682、30 FPS、10 秒。

原始捕获中帧 1、5、13、14、37、44、56、74 是 1082x557 的 editor overview；交付序列只在这 8 个索引复用前一张 1274x682 的真实 viewport 帧。其余帧不变，原始 300 帧保持完整。

最终源码复核日志：D3 targeted 3/3、全 M2 37/37、全 M1 14/14、Framework 2/2，分别见 `automation-d3-targeted-20261206-master-review.log`、`automation-m2-full-20261206-master-review.log`、`automation-m1-full-20261206-master-review.log`、`automation-framework-full-20261206-master-review.log`。Win64 Development Editor/Game 最终构建成功，见上方 `final3` 构建日志。

## 当前验证记录（2026-12-06）

- `HOMG2Editor Win64 Development`：成功；`game/Saved/M2D3/build-editor-20261206-d3-final3.log`。
- `HOMG2 Win64 Development`：成功；`game/Saved/M2D3/build-game-20261206-d3-final3.log`。
- D3 targeted：3/3；`game/Saved/M2D3/automation-d3-targeted-20261206-postbuild.log`。其中 visual capture 在 NullRHI 中明确 skip。
- D3 RHI visual capture：1/1 Success；`game/Saved/M2D3/automation-d3-visual-capture-20261206-final.log`。
- 全 M2：37/37；`game/Saved/M2D3/automation-m2-full-20261206-d3-final.log`。
- 全 M1：14/14；`game/Saved/M2D3/automation-m1-full-20261206-d3-final.log`。
- Framework：2/2；`game/Saved/M2D3/automation-framework-full-20261206-d3-final.log`。

MapPIE on/off 最终记录：

```text
enabled  projectiles=7/4 damage=29 applied=28 transitions=9 moved=12 incap=6 cues=11/29/9
disabled projectiles=7/4 damage=29 applied=28 transitions=9 moved=12 incap=6 cues=0/0/0
checksums combat=A4AE3E90 state=517A64E4 key=355E2A24 terminal=32DC323FB12EED1A
```

## 测试命令

```powershell
$Engine = "F:\Program Files\Epic Games\UE_5.8"
$Project = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2.Presentation" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M1" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
```

真实 RHI 捕获：

```powershell
& $EditorCmd $Project `
  "-ExecCmds=Automation RunTests HOMG2.M2.Presentation.VisualCaptureMapPIE" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -NoSound `
  -RenderOffscreen -ResX=1280 -ResY=720 -ForceRes -log
```

## 已知限制

- cue 是基础几何占位表现，不含音效、骨骼动画、Niagara 粒子或 camera shake。
- 单位标签在近距重叠时仍可能互相遮挡；短 ID 和持续时间已降低歧义，但不是完整 HUD。
- VisualCaptureMapPIE 使用 120 steps / 6s 的决定性交战 fixture，不是完整 95s 回合录像；完整生产生命周期与 on/off 数据等价由 MapPIE 覆盖。
- capture 期间个别 UE screenshot request 会错捕到 editor viewport；最终发布序列采用相邻真实 game-viewport 帧替换，并保留原始目录供审计。
- PR、GitHub issue 更新和远端推送不在本任务执行范围内。
