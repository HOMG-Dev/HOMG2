# M2/C2 单兵效用评分与战术偏好

## 范围

C2 在 C1 局部观测之上，为每个 M2 单兵独立选择行动。Utility 只输出行动意图、目标、分数和诊断；Navigation 继续负责 Recast 路径、局部避让与 Wire 慢行；`UM2FixedStepSimulation::SubmitIntent()` 仍是唯一 Mass 写入路径。

C2 的 Attack/Engage 仅表示战术选择和行动意图，不包含 D1 的伤害结算。

## 数据流

```text
M1 CommittedBattalionOrders
    -> AFieldGameMode anti-corruption mapping
    -> FM2BattalionOrder (M2-owned type)
    -> fixed-step sample in stable GUID order
    -> C1 FM2LocalUnitObservation
    -> UM2TacticalDecisionSubsystem utility scoring + hysteresis
    -> selected action / goal / score
    -> UM2NavigationController Recast path + local avoidance + Wire cost
    -> SubmitIntent -> Mass
```

`AFieldGameMode::SyncM2BattalionOrders()` 是唯一 M1 -> M2 命令边界。M2 Utility/Navigation 不包含 `EFieldBattalionOrderSnapshot`、`EFieldBattalionTactic` 等 M1 类型。开局配置及 MatchSession 命令变化都会同步到 tactical subsystem；实质目标/战术变化会使每兵当前 action 立即失效。

## 每兵候选

Utility 从 observer 自己的 C1 观测、快照和已提交 order 生成：

- `Hold`
- `Advance`：目标是 authoritative order target
- `ApproachVisibleThreat`
- 每个可行 cover 的 `SeekCover`
- `Disengage`

C1 的 local `Advance` 是短距离局部 steering 候选，不能代表 command target 的完整可达性。C2 对 command `Advance` 独立执行 NavMesh 投影和完整 Recast path 查询：

$$
\text{cost}_{\mathrm{advance}} =
\text{Length}\left(\operatorname{Path}(s,\mathbf g_{\mathrm{order}})\right)
$$

只有目标投影成功且 path 为 complete 时该候选才 feasible。局部 C1 Advance 的 `PathCost` / `bFeasible` 不会被复用。

## Utility 构成

每个候选分数是显式 component 的和：

$$
S(a)=
w_{\mathrm{action}}x_{\mathrm{action}}
+w_{\mathrm{push}}x_{\mathrm{push}}
+w_{\mathrm{cover}}x_{\mathrm{cover}}
+w_{\mathrm{order}}x_{\mathrm{order}}
+w_{\mathrm{progress}}x_{\mathrm{progress}}\\
+w_{\mathrm{path}}x_{\mathrm{path}}
+w_{\mathrm{threat}}x_{\mathrm{threat}}
+w_{\mathrm{health}}x_{\mathrm{health}}
+w_{\mathrm{support}}x_{\mathrm{support}}\\
+w_{\mathrm{equipment}}x_{\mathrm{equipment}}
+w_{\mathrm{noise}}x_{\mathrm{noise}}
$$

每个 component 都保存 `Name/RawValue/Weight/Contribution/Rationale`，其中：

$$
C_i = x_i w_i
$$

`ScoreBreakdown` 与 action transcript 会写入这些分量，便于回放和调试。

主要输入：

- 已提交目标、Attack/Defend、Aggressive/Conservative
- CurrentHealth / MaximumHealth
- Equipment kind/range
- 最近 visible threat 距离
- 局部队友数量与支援比例
- command target 的独立路径成本
- C1 candidate path cost/feasibility

Tactic 只修改偏好或 component 权重，不存在 `if Aggressive then ForceAdvance` 之类的强制脚本。

## 默认权重与倾向

默认换意图 margin 为 `0.08`，decision event ring 为 `4096`，`OrderArrivalTolerance` 为 `100uu`。GameMode 在配置 Utility 时直接复用 `FM2NavigationConfiguration.ArrivalTolerance`，因此 Utility 的 order-arrival cutoff 与 Navigation arrival 判定使用同一个值。

Tactic 不改变任何 feature 的 raw value，只选择 feature weight。两个 tactic-independent raw feature 是：

| Feature | Hold | Advance | Approach | SeekCover | Disengage |
|---|---:|---:|---:|---:|---:|
| `push_preference_raw` | 0 | +1 | +1 | -1 | -1 |
| `cover_preference_raw` | 0 | 0 | 0 | +1 | 0 |

主要 normalized 权重：

| Component | Aggressive | Conservative |
|---|---:|---:|
| `push_preference_raw` weight | 0.24 | -0.08 |
| `cover_preference_raw` weight | 0.00 | 0.14 |
| threat | 0.82 | 1.18 |
| health/safety | 0.78 | 1.28 |
| order progress | 0.92 | 0.58 |
| local support | 0.48 | 0.34 |
| path | 0.62 | 0.62 |
| equipment | 0.48 | 0.48 |
| deterministic noise | 0.025 | 0.025 |

Aggressive 给相同 `push_preference_raw` 正权重，因此 Advance/Approach 获益而 SeekCover 的负 raw 值产生负贡献；Conservative 给 `push_preference_raw` 负权重并给 `cover_preference_raw` 正权重，因此偏好 SeekCover。同一 action、同一状态下的 raw feature 完全一致，只有 tactic weight 和 contribution 改变。Aggressive/Conservative 的 base action、order fit、threat/progress/safety weight 仍共同参与总和，不是互斥规则。

## 持久行动与重选

每个 soldier 保存：

- current action / goal / score
- cover GUID、related threat、order target/type/tactic
- 最近一次评估及 ranked alternatives
- 最近 step 与 score breakdown

选择规则：

1. 所有 evaluation 先按 `bFeasible` 分区；只有 feasible evaluations 进入 Best/ranked list，infeasible 候选保留在 `RejectedEvaluations`，不会因分数高而阻塞 Hold/SeekCover。
2. 当前 action 仍是同一 order 下的可行候选，则重算当前分数。
3. 新最优 action 要满足
   $$
   S_{\mathrm{new}} \ge S_{\mathrm{current}}+\mathrm{margin}
   $$
   才切换，避免微小分数变化造成抖动。
4. 当前 cover 被禁用、被存活单位占用、C1 candidate 消失、当前 action 不可行或 order 实质变化时，不等待 margin，立即重选。
5. 分数先量化为稳定整数 key；同桶时用精确 float score fallback。后续 stable tie-break 为 action kind -> cover GUID -> related GUID -> goal X/Y/Z。坐标也先量化为整数 key，同桶再使用精确 finite X/Y/Z fallback，避免 epsilon 近似破坏严格弱序。
6. Navigation 每个 fixed step 检测 selected goal 变化；已有路径但 goal 改变时立即重建 path，不等 `RepathCooldownSteps`。

## 回放接口

Utility 提供：

- `GetDecision(MemberId)`
- `GetDecisionEvents()`
- `GetDecisionTranscript()`
- `GetDecisionChecksum()`
- `GetOrdersChecksum()`
- `GetOrdersRevision()`

同一个初始 Mass state、同一 order/tactic、同一 seed 会得到相同的 action events、intent checksum、terminal checksum 和 navigation transcript。Deterministic noise 由 step seed、member GUID、order checksum、action、goal、cover GUID 计算，不依赖 world time 或随机全局状态。

## 自动化

Pure scoring / hysteresis：

```powershell
$EditorCmd = "F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = (Resolve-Path "game/HOMG2.uproject").Path
& $EditorCmd $Project `
  "-ExecCmds=Automation RunTests HOMG2.M2.Tactical" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi
```

真实 `/Game/Maps/M2/L_M2_Field` 多 seed PIE：

```powershell
& $EditorCmd $Project `
  "-ExecCmds=Automation RunTests HOMG2.M2.TacticalUtilityMapPIE" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi
```

真实 PIE 使用 3 个固定 seed。每个 seed 都恢复完全相同的 Mass 初始位置/血量、相同已提交 order target，再分别独立运行 Aggressive 与 Conservative 24 个 fixed steps。测试统计实际 `FM2TacticalDecisionEvent::Action`，并断言：

- Aggressive 的 Advance/Approach 事件率高于 Conservative
- Conservative 的可行 SeekCover 事件率高于 Aggressive
- `FM2TacticalDecision::OrderTarget` 来自 MatchSession committed order，而非 scene team target
- 运行中更新 committed target 后，Utility goal、Navigation goal 和 path fingerprint 在下一 fixed step 更新
- disable 当前 cover 后下一 fixed step 立即换到另一可行 cover
- 活人占用当前 cover approach 后下一 fixed step 再次换选
- 同 seed 同 tactic 两次 replay 的 intent/action/navigation transcript 和 checksum 一致
- infeasible command Advance 不会被选为 Best，也不会阻塞可行 SeekCover/Hold
- order-arrival cutoff 在 100/125/150 边界与 NavConfig 共享值一致
- 3 个近分、链式近似 X/Y/Z 候选在多种输入排列下得到相同顺序

最近证据日志：

```text
C:\Users\10415\AppData\Local\Temp\HOMG2_C2_TacticalSuite_finalrun1.log
```

实际 action event 聚合：

| Tactic | Advance/Approach | SeekCover |
|---|---:|---:|
| Aggressive | 120 | 0 |
| Conservative | 0 | 69 |

Replay checksum：

```text
KeyEvent = D98EBF86
Terminal = 6BC4EF1F36C73786
```

## 限制

- 当前每个 soldier 每 fixed step 的 command Advance 可能执行一次同步 NavMesh path 查询；后续性能阶段可加入 order-target 路径缓存或分帧预算。
- 当前 C1 candidate 生成仍是单点 LOS 与直接候选查询，不包含视锥、掩体方向偏好或多人协同分配。
- Utility 是单兵独立评分，附近队友只作为 support 权重，不做集中式 squad planner。
- Attack/Approach 在 C2 不造成伤害；D1 负责实际交战结算。
- Hysteresis 是固定 margin；后续可由装备、士气或指挥状态动态调节。
- 当前 PIE 验证 3 个固定 seed 的行为倾向与确定性，不代表 Shipping/长时间性能或所有地图都无回归。