# M2/C4 允许受压后撤并重新组织

## 范围

C4 在 M2 固定步模拟中实现确定性的受压、后撤、重整状态机。它消费当前健康/组织度、D1 实际伤害事件、C1 局部敌情与附近敌火，输出逐单兵行为指令。C4 不写 Mass，不恢复组织度，不实现表现层动画、音效或 D2 失能规则。

主导模块：`UM2SuppressionSimulationSubsystem`。固定步仍由 `UM2FixedStepSimulation::ExecuteFixedStep()` 统一调度，Mass 写入仍只发生在 `SubmitIntent()`。

生产接线由 `AFieldGameMode::ConfigureM2FixedStepSimulation()` 完成：仅在场景服务存在的真实 M2 world 中，读取 GameMode 的默认 `M2SuppressionConfiguration`，配置 `UM2SuppressionSimulationSubsystem` 并绑定到 fixed-step。`ClearM2Forces()` 会解绑并 reset C4；MapPIE 在施加测试专用配置前，先断言生产初始化已完成 Configure/Set，最后再验证生产清理路径。

## 固定步顺序

```text
sample
-> C1 local observation
-> C3 coordination
-> D1 direct fire / combat projectiles
-> B4 mines
-> D2 authoritative health/organization damage
-> post-damage sample refresh
-> C4 suppression/disengage/reorganization state
-> C2 post-damage utility scoring
-> intents
-> stable-GUID commit
```

C4 只有在 `SuppressionSimulationSubsystem && LocalObservationSubsystem` 同时存在时执行，因此无观测环境不会解引用空指针。

## 压力输入

`FM2SuppressionEvidence` 在证据窗口内聚合：

- 当前 `HealthRatio / OrganizationRatio` 及风险。
- 本单兵实际承受的 D1 伤害事件数和伤害量。
- 本单兵实际发出的 D1 伤害事件数和伤害量。
- observer 局部半径内确认的敌方 D1 弹体数量。
- 局部可见敌军、盟友数量和局部劣势。
- 上述证据的确定性 `PressureScore`。

默认压力分为：

$$
P = w_o(1-r_o) + w_h(1-r_h) + w_r \min(1,D_r/50) + w_n \min(1,N_f/3) + w_d D_l + w_s \min(1,D_s/50)
$$

其结果 clamp 到 \([0,1]\)。每个成员的撤退阈值由稳定 GUID 和首步 seed 推导出有界 jitter；不共享随机流。

## 状态机

| 状态 | 进入条件 | 行为 |
| --- | --- | --- |
| `Steady` | 压力低于 warning threshold | C2 正常评分 |
| `Suppressed` | 动态局部压力达到 warning threshold，但未达到个人撤退阈值 | 强制 Hold，可回击，不推进 |
| `Disengaging` | 达到个人撤退阈值且存在可见威胁 | force-retreat；C2 目标被撤退目标覆盖 |
| `Reorganizing` | 到达真实 cover 且动态压力消退 | 有界持续时间，可移动、可开火 |
| `ConservativeHold` | 安全后组织度仍可接受且战术保守 | 有界 Hold，可开火，不移动 |
| `Incapacitated` | D2 健康归零 | 本 run 内永久拦截动作/开火，恢复血值也不能绕过 |

`Reorganizing` 结束后进入 `ConservativeHold`，后者结束回到 `Steady`。受压回归时重新进入 `Suppressed` 或 `Disengaging`。

## 后撤与重选

C4 每步遍历 C1 的可行 `SeekCover` 候选，候选必须同时满足：

- `bFeasible`
- `bNavigationProjected`
- `bCompletePath`
- 稳定 cover GUID 与路径成本

候选评分结合路径成本和距最近威胁的安全距离。当前 cover 仍有效时，只有更优候选超过 `RecenterPathCostDelta` 才切换，避免无意义振荡。以下情况立即提高 `RetreatGoalRevision`：

- 当前 cover 不再可行。
- 新最佳 cover 显著更优。
- 同一 cover 的完整路径成本变化超过阈值。
- 撤退目标位置改变。

`AFieldGameMode::ConfigureM2FixedStepSimulation()` 在真实 scene-backed 单回合中配置并绑定 C4 suppression subsystem；MapPIE 验证 GameMode 实例已配置且绑定到 fixed-step。Navigation 对 `FM2PressureDirective::bForceRetreat` 使用明确优先级：撤退目标覆盖普通 C2 目标；`GoalRevision` 改变会强制 `PreparePath(..., bForceReplan=true)`，即使目标坐标未超过通常的 50uu 差异。动态障碍造成的路径拓扑变化因此进入 `PathReplaced`，而不是等待 stall。

无可见敌人时 C1 不再生成 cover 候选。若单兵已经位于此前验证过的 cover 点，C4 保留该点用于压力消退，避免把“威胁消失”误判为路线消失。

## C2 高压评分

C2 `EvaluateAction()` 新增独立 component `pressure_behavior`，默认权重 `0.34`：

- `Disengaging`：SeekCover/Disengage 为显著正向，推进为显著负向。
- `Suppressed`：Hold/SeekCover 正向，推进负向。
- `ConservativeHold`：Hold 正向，推进负向。
- `Reorganizing`：不阻断正常 post-damage C2 utility。
- `Steady`：该 component 不改变正常评分。

Navigation 仍保留最终安全门：force-retreat 只接受 C4 选出的可达 cover 路线。

## 开火资格

C4 每步输出 `FireEligibility`：

- `Disengaging` 与 `Incapacitated` 禁止开火。
- `Suppressed`、`Reorganizing`、`ConservativeHold` 与 `Steady` 可开火。

固定步将 C3 与 C4 资格做 AND。C3 启用时缺失 key 保持 deny，沿用原 `ProcessFire` 语义；C4 缺失 key 默认放行。这样 C4 不改变未接入 C3 的路径。

## 组织度契约

C4 从不写入 Mass，也从不调用组织度恢复 API。组织度只可能因 D2 实际伤害继续下降。安全、重整或重新接敌都不回满。真实地图场景中，重新接敌后组织度为 `15.00 / 100`，低于最大值。

## 有界回放

`FM2SuppressionEvent` 按固定步、稳定 GUID 排序写入有界 ring：

- step/seed/member/state transition
- 压力与健康/组织度证据
- 接收/发出 D1、附近敌火、局部劣势
- 撤退阈值、目标、cover GUID、revision
- reason

`StateChecksum` 只混合量化后的确定性字段。相同 inputs/seed 的 `ResetRun` 重放得到相同 checksum 与 transcript。表现层开关不入 checksum。

## 自动化验收映射

| 验收点 | 用例 |
| --- | --- |
| 受压时部分个体选择后撤 | `SuppressionC4StateMachine`、`SuppressionC4MapPIE` |
| 障碍/cover 变化后重选路径 | `SuppressionC4StateMachine`、`SuppressionC4MapPIE` |
| 稳定后可重新行动 | fixed-step Reorganize 可移动/开火、MapPIE |
| 重新接敌组织度不回满 | pure replay + MapPIE 真实 D1/D2 |
| 无观测安全 | `SuppressionC4NoObservationAndReplay` |
| 失能持续拦截 | `SuppressionC4NoObservationAndReplay` |
| 确定性 replay | pure same-seed transcript/checksum |
| 重整/Hold 有限持久 | SuppressionC4StateMachine 验证两段 duration 后回 Steady |
| 表现不改状态 | pure state machine 不依赖表现对象 |

## 当前验证记录（2026-12-06）

- `HOMG2Editor Win64 Development`：成功；`game/Saved/M2B1Work/build-editor-20261206-c4-production-verified.log`。
- `Game Win64 Development`：成功；`game/Saved/M2B1Work/build-game-20261206-c4-production-verified.log`。
- C4 targeted（pure + MapPIE）：3/3；`game/Saved/M2B1Work/automation-c4-targeted-20261206-production-verified.log`。
- 全 M2：34/34；`game/Saved/M2B1Work/automation-m2-full-20261206-c4-production-verified.log`。
- M1：14/14；`game/Saved/M2B1Work/automation-m1-full-20261206-c4-production-verified.log`。
- Framework：2/2；`game/Saved/M2B1Work/automation-framework-full-20261206-c4-production-verified.log`。
- C3 回归复核：3 seed 均恢复 `restricted=1`；`game/Saved/M2B1Work/automation-m2-full-20261206-c4-production-wire.log`。

真实 `/Game/Maps/M2/L_M2_Field` 三 seed：

| seed | 撤退/受控 | cover revision | obstacle revision | Reorganize | 移动 | 恢复开火 | 再接敌组织度 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `0xC400A001` | 1 / 2 | 2 | 5 | Yes | 42.0uu | 1 | 15.00 / 100 |
| `0xC400A002` | 1 / 2 | 2 | 5 | Yes | 42.0uu | 1 | 15.00 / 100 |
| `0xC400A003` | 1 / 2 | 2 | 5 | Yes | 42.0uu | 1 | 15.00 / 100 |

每个 seed 还记录独立 suppression/key/terminal checksum；seed 间 checksum 不同，状态与回放稳定。

## 测试命令

```powershell
$Engine = "F:\Program Files\Epic Games\UE_5.8"
$Project = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2.SuppressionC4" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
```

## 已知限制

- cover 安全点为 C1 选出的真实可见威胁对侧 approach；无可见威胁时只保留已到达且此前验证过的 cover 点。
- C4 不恢复组织度，因此长时间交战后的低组织度只能由后续独立设计的安全恢复策略处理。
- 未实现 UI 压制图标、语音、撤退动画和音效；这些表现消费方不得回写 C4 状态。
- 局部附近敌火只统计 observer 半径内可定位的 D1 命中弹体；不使用全局情报。