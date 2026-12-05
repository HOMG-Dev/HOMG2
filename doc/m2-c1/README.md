# M2/C1 单兵局部观测与掩体候选

## 范围

C1 为每个 M2 单兵生成独立的只读局部观测。观测只包含当前 observer 在观察半径内的队友、敌人 LOS 检查、掩体候选及动作候选，不选择优劣、不提交移动，也不写入 `FFieldMatchSnapshot.VisibleIntel`。玩家 HUD 仍只读取 MatchSession 自己的授权情报。

固定步执行顺序保持：

```text
sample -> local observation -> decision intents -> stable GUID commit
```

`UM2FixedStepSimulation::ExecuteFixedStep()` 在决策前使用同一份 `Samples` 调用
`UM2LocalPerceptionSubsystem::UpdateObservations()`。决策回调通过
`FM2ParticipantDecisionInput::Observation` 获得 observer 自己的只读快照；该指针不能写入 Mass。
替换或解绑观测 Subsystem 时，旧 Subsystem 的 observation cache 会先被清空。

## 数据

`FM2LocalUnitObservation` 包含：

- `ObserverId/Team/ObserverLocation/ObservationRadius`
- `EnemyObservations`：半径内每个敌人及 LOS 结果、遮挡 scene GUID 或 world actor
- `VisibleEnemies`：确认无遮挡的敌人
- `Allies`：同队局部信息，不跨 observer 共享
- `Candidates`：Hold、Advance、ApproachVisibleThreat、SeekCover、Disengage
- `CoverDiagnostics`：每个掩体的候选或拒绝原因
- `CoverageDiagnostic`：本 observer 的采样/LOS/候选覆盖摘要

每个 `FM2LocalCandidate` 都带有：

- `Kind`、目标位置、关联敌人和可选 cover GUID
- `bFeasible`
- `bNavigationProjected`、`bCompletePath`
- `Reason`：生成依据
- `CoverageDiagnostic`：NavMesh 投影和完整路径结果

默认阈值：

| 字段 | 默认值 |
|---|---:|
| ObservationRadius | 3500 |
| MaxCoverSearchDistance | 3000 |
| AdvanceDistance | 500 |
| DisengageDistance | 600 |
| Cover approach padding | 70 |
| Cover occupancy radius | 140 |
| LOS eye offset | 60 |

`ObservationRadius`、cover 搜索距离、advance 和 disengage 距离必须是有限正数。

## 掩体候选

`AM2SceneService::QueryPotentialCoverCandidates()` 从 observer/threat 几何关系生成
cover-side approach point：

1. 用 `UStaticMeshComponent::GetLocalBounds()` 取得未缩放 mesh local center/extent。
2. 通过 mesh component transform 得到世界中心、旋转和完整 scale；世界 local extent 的每个轴先乘 `abs(scale)`。
3. 方向取 `normalize2D(WorldCoverCenter - ThreatLocation)`。
4. 将反威胁方向变换到 cover local rotation space，使用缩放后 OBB 在该方向上的 support radius，附加 70uu 站立间距。
5. approach point 的 Z 统一到 observer 地面高度；先检查未投影距离，再做 Recast 投影。
6. 投影后重新计算 observer 到 approach point 的距离，并再次执行 `MaxDistance` 过滤。
7. 在投影后的 approach point 到 threat 之间重新做真实 `ECC_Visibility` trace。
8. 只接受 first blocking scene ID 等于该 cover 的候选。
9. 要求同步完整 Recast path，不接受 partial path。
10. 以 observer 到投影 approach point 的距离排序；距离相同按 stable cover GUID。

OBB support 使用 scaled local extents。设 mesh local bounds 的半尺寸为 \(e=(e_x,e_y,e_z)\)，component transform 的缩放为 \(s=(s_x,s_y,s_z)\)，cover 世界中心为 \(\mathbf c\)，反威胁单位方向为 \(\mathbf d\)，cover 世界旋转为 \(R\)，approach padding 为 \(p=70\)。则缩放宽后的轴支持半径为

$$
r=\sum_{i\in\{x,y,z\}}\left|(R^{-1}\mathbf d)_i\right|\,|s_i|\,e_i
$$

approach 点位置为

$$
\mathbf a_{xy}=\mathbf c_{xy}+(r+p)\mathbf d,\qquad a_z=z_{\mathrm{observer}}
$$

其中 \(e_i=(LocalMax_i-LocalMin_i)/2\)，\(s_i=|ComponentScale_i|\)。因此 rotation、component relative scale 和 actor scale 都会参与 approach 位置计算。

每个 cover 都会产生 `FM2CoverCandidateDiagnosticSnapshot`。状态包括：

- `Inactive`
- `Occupied`
- `InvalidGeometry`
- `DistanceExceeded`
- `NavigationUnavailable`
- `ProjectionFailed`
- `PathFailed`
- `LosNotBlocked`
- `Candidate`

占用判断使用其他**存活**参与者的当前位置，二维距离不超过 140uu。`CurrentHealth <= 0` 的单位不加入占用集合，因此不会阻止单位选择掩体。覆体禁用或占用后，下一次固定步会重新生成候选，其他有效掩体可成为替代候选；全部不可用时生成带 `no-valid-cover` 原因的非可行 SeekCover。

## Wire 与 LOS

`AM2SceneService::QueryLineOfSight()` 在查询参数中忽略活动的 `AM2SceneWire` actor。Wire 仍然是可穿越的导航成本区和可见灰盒障碍：

- 模拟 LOS：Wire 不遮挡。
- PlayerController/UI 直接 `ECC_Visibility` trace：仍能命中 Wire，用于选择或操作 Wire。
- Blocker、Cover 和其他 world collision：仍遮挡 LOS。

## 调试视图

PlayerController Exec：

```text
ToggleM2ObservationDebug
```

打开后绘制：

- observer 的观察半径
- visible 敌人绿色射线，遮挡敌人橙色射线及原因
- 各 kind 的候选点、feasible 状态、生成原因和 coverage 诊断
- 每个 cover 的状态与拒绝原因

debug 开关只控制 Subsystem Tick 绘图。自动化会断言 debug draw Tick 确实执行，并验证 debug off/on 不改变 observation transcript、intent/terminal checksum、fixed-step transcript 或 Mass state transcript。

## 自动化

真实 `/Game/Maps/M2/L_M2_Field` PIE：

```powershell
$EditorCmd = "F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = (Resolve-Path "game/HOMG2.uproject").Path

& $EditorCmd $Project `
  "-ExecCmds=Automation RunTests HOMG2.M2.LocalPerceptionMapPIE" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi
```

场景无 NavMesh 的 M1 隔离：

```powershell
& $EditorCmd $Project `
  "-ExecCmds=Automation RunTests HOMG2.M2.LocalPerceptionIsolation" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi
```

真实 PIE 覆盖：

- 无遮挡时 enemy 可见且 SeekCover 有完整路径
- 活动 Wire 横跨 observer/threat 射线时，直接 UI trace 命中 Wire，而 Simulation LOS 仍可见敌人且 SeekCover 不误拒
- 0°/45°/90° cover 都生成 threat-opposite approach；测试按实际 scaled/rotated OBB support 断言 approach 位于实体外
- 插入 WorldStatic blocker 后 enemy 从 visible 集合移除，并精确断言 blocker stable GUID 和 actor name
- cover 禁用或活人占用后固定步候选消失，另一 cover 仍可选中；死亡单位位于 approach 点时不会占用 cover
- 全部 cover 不可用时生成明确 `no-valid-cover`
- observer key、队伍、半径外成员、局部候选关联威胁以及不同 observer 数据隔离
- `VisibleIntel` 内容在固定步前后完全一致
- 注入一个显式读取 `FM2ParticipantDecisionInput::Observation` 的测试决策策略，验证 observation 指针和 reason/coverage 内容
- debug off/on 前恢复相同初始位置，两次同 seed 回放得到相同 observation transcript、key-event checksum、terminal checksum、fixed-step transcript 和 Mass state transcript

隔离测试还覆盖：

- `ObservationRadius` 拒绝 NaN/Infinity，接受有限正数
- M1 scene-less fixed-step 不绑定 perception
- 解绑 LocalObservationSubsystem 会清空旧 observation cache
- M1 `VisibleIntel` transcript 不变

## 限制

- C1 只产生候选，不评分、不选择、不提交移动；C2 负责行动裁决。
- SeekCover、Advance、Approach 和 Disengage 以最近可见敌人为关联威胁。
- 当前 LOS 是单点 eye trace，不是视锥或多点躯干采样。
- 候选路径检查为同步查询，后续可在性能阶段缓存或分帧。
- Wire 的模拟 LOS 豁免依赖 SceneService 查询；其他系统若直接使用 `ECC_Visibility`，仍会看到 Wire 碰撞。
- 当前 OBB 支持覆盖 uniform/non-uniform positive scale 和 rotation；负 scale 通过 abs 处理，但镜像几何仍需后续视觉验证。
