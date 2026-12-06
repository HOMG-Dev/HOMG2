# M2/D2 伤害、失能与组织度接入 Mass

## 范围

D2 把 D1 的 projectile/damage 事件接入权威 Mass 状态，并让 C2、M1 安全快照与失能规则消费同一份权威结果。D1 本身仍只产出事件，不写 Mass。D2 不实现视觉弹道、音效、动画、目标计分界面或跨回合战役结算。

主导模块：

- `UUnitModel`：Mass health/organization fragment、权威伤害 API、DamageEventId ledger、失能单位移动拒绝、objective contest eligibility。
- `UM2UnitStateResolverSubsystem`：每个固定步唯一的 damage/organization 结算 phase。
- `UM2FixedStepSimulation`：采样、D1、D2、伤后重采样、C2、intent、commit 的编排边界。
- `AFieldGameMode` / `UFieldMatchSession`：Mass `EUnitCondition` 到 M1 condition-only snapshot 的桥接。

## 固定步顺序

```text
sample pre-damage authoritative Mass state
  -> C1 perception
  -> C3 coordination
  -> D1 combat event calculation
  -> D2 stable-sort DamageEventId and apply exactly once
  -> post-damage resample
  -> remove incapacitated C3 roles / fire eligibility
  -> C2 tactical scoring with post-damage organization
  -> generate intents; incapacitated units skip policy/navigation
  -> stable commit
```

D1 是同一 pre-damage sample 上的齐射。D2 在齐射后形成单一步边界；本步因伤害失能的单位不会获得移动 intent，也不会在后续固定步再次开火。

## Mass 权威状态

`FUnitHealthFragment` 保持现有 health 语义。D2 新增 `FUnitOrganizationFragment`，单位创建时 current/max organization 均为 `FUnitSpawnDefinition::MaximumOrganization`。

服务端 `FUnitSimulationSnapshot` 包含 health/organization 数值；`FUnitSnapshot` 只包含：

```text
FGuid Id
EUnitCondition { Healthy, Wounded, Critical, Incapacitated }
```

客户端世界无法读取 `FUnitSimulationSnapshot`，M1 HUD、场景标记和网络安全快照不含 health/organization 数值。

## 权威伤害 API

`UUnitModel::ApplyAuthoritativeDamage` 校验：

- 当前 world 为服务端且 Mass 不在 processing 中。
- `DamageEventId` 和 `TargetId` 有效。
- health/organization damage 有限且非负；health damage 必须为正。
- 同一 `DamageEventId` 在权威 ledger 中只能处理一次。
- 目标存在且尚未失能。

定义：

\[
Health_{after} = \max(0, Health_{before} - HealthDamage)
\]

\[
Organization_{after} = \max(0, Organization_{before} - OrganizationDamage)
\]

死亡目标的后续事件会被消费为 `TargetIncapacitated`，不会重复写 Mass。ledger 只在显式 run reset 时清空；同一固定步和后续 step 都不会自动清空。

## 组织度与 C2

D2 resolver 默认使用：

\[
OrganizationDamage = OrganizationLossPerHealthDamage \times HealthDamage
\]

默认 `OrganizationLossPerHealthDamage = 0.75`。组织度只随伤害下降；C2 每步重新评分不会把组织度回满。

C2 新增 `organization` score component：

- `Disengage` 和 `SeekCover` 随 organization risk 增加防御收益。
- `Advance` 不因 organization risk 获得推进收益。
- 高/低 organization 行为对照由 `HOMG2.M2.TacticalOrganizationRisk` 验证。

## 失能规则

当 Mass health 为 0：

- `UUnitModel::SetUnitLocation` 拒绝移动。
- D1 后续步将 shooter 诊断为 `ShooterDead`，不产生 projectile。
- 固定步不调用 participant policy/navigation，生成带 `Skipped` 的 `m2_incapacitated_no_action` diagnostic intent。
- `CanParticipateInObjectiveContest` 返回 false；该 gate 同时写入每步 intent 的 `bObjectiveContestEligible`，供后续 objective/scoring consumer 使用。
- C3 会移除失能者及其 pair 的 role、fire eligibility、cover lease 和 local signal。
- C2 删除失能 participant state。

## M1 condition 桥接

`AFieldGameMode` 监听 `UUnitModel::OnChanged`，仅将 `UUnitModel::ReadUnit` 得到的 `EUnitCondition` 批量映射为 `EFieldUnitCondition`。不会把 health/organization 数值复制到 MatchSession。

营级 condition 为当前成员中最严重状态。UI 支持 `Healthy / Wounded / Critical / Incapacitated`，场景和 HUD 不显示内部数值。

## 自动化与验收映射

| 验收点 | 用例 |
| --- | --- |
| Direct/AoE 命中产生可读伤情 | `HOMG2.M2.UnitState.IncapacitatedFixedStepAndReplay`、`HOMG2.M2.UnitState.MapPIE` |
| health/organization 实际下降 | `MassDamageContract`、fixed-step lethal/non-lethal、3-seed map PIE |
| Wounded/Critical/Incapacitated safe snapshot | `MassDamageContract`、M1 `ConditionSnapshot`、map PIE target mapping |
| 失能不能移动/射击 | fixed-step lethal 与后续 step；Mass `SetUnitLocation` 拒绝 |
| 失能不能争夺/计分资格 | `CanParticipateInObjectiveContest` + `bObjectiveContestEligible` + C3 role pruning |
| 同 DamageEvent exactly-once | Mass duplicate contract、同事件重放、跨 step ledger、same-seed replay |
| UI/场景无数值泄漏 | M1 snapshot reflection checks and condition-only mapping |
| organization 影响 C2 | `HOMG2.M2.TacticalOrganizationRisk` 高/低对照 |

## 真实地图 3-seed 记录

测试地图：`/Game/Maps/M2/L_M2_Field`。每个 seed 都走真实 fixed step、C1、C3、D1 和 D2；随后读取 M1 `FieldMatchSession` condition snapshot，并重复同 seed 验证 checksum/transcript。

| seed | scenario | projectiles | damage events | applied | safe conditions | fire support | D2 checksum |
|---:|:---:|---:|---:|---:|---:|---:|---:|
| `0xD200A001` | Direct | 6 | 6 | 6 | 6 | 6 | `9DC47570` |
| `0xD200A002` | Vanguard AreaEffect | 6 | 21 | 21 | 21 | 6 | `4BBF7116` |
| `0xD200A003` | Opposition AreaEffect | 6 | 21 | 21 | 21 | 6 | `FD06FE7D` |

## 测试命令

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$Build = Join-Path $EngineRoot "Engine\Build\BatchFiles\Build.bat"
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $Build HOMG2Editor Win64 Development "-Project=$ProjectFile" -NoHotReload -WaitMutex
& $Build HOMG2 Win64 Development "-Project=$ProjectFile" -NoHotReload -WaitMutex

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.UnitState." `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M1" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
```

## 当前验证记录（2026-12-06）

- `HOMG2Editor Win64 Development`：成功；`game/Saved/M2B1Work/build-editor-20261206-d2-final.log`。
- `HOMG2 Win64 Development`：成功；`game/Saved/M2B1Work/build-game-20261206-d2-final.log`。
- D2 targeted（pure + map PIE）：3/3；`game/Saved/M2B1Work/automation-d2-pure-20261206-finalpre.log`。
- 全 M2：27/27；`game/Saved/M2B1Work/automation-m2-full-20261206-d2-run3.log`。
- 全 M1：14/14；`game/Saved/M2B1Work/automation-m1-full-20261206-d2.log`。
- Framework：2/2；`game/Saved/M2B1Work/automation-framework-full-20261206-d2.log`。
- C2 organization 对照：1/1；`game/Saved/M2B1Work/automation-c2-org-20261206-finalpre.log`。
- M1 condition-only：1/1；`game/Saved/M2B1Work/automation-m1-condition-20261206-d2-finalpre.log`。
- D1 map 在完整 D2 suite 中仍须保持事件隔离：`CombatSimulationMapPIE` 显式解绑 D2 resolver，避免 Deployment phase guard 因 condition 更新冻结固定步；单跑通过日志 `automation-d1-map-pie-20261206-d2-isolation.log`。
- C1/C2 legacy map fixture 同样显式隔离 D2，保留原有 perception/scoring 单变量契约。

## 已知限制

- 尚无独立 objective capture/scoring gameplay pipeline；D2 提供权威 `CanParticipateInObjectiveContest` 和每步 eligibility seam，后续 objective 系统必须消费此 gate，不能自行缓存 health。
- Organization 是单兵 Mass fragment；M1 营级快照只聚合定性 condition，不复制数值。
- D1 齐射在伤害边界前完成；本步命中产生的失能禁止本步移动和后续射击，不在同一齐射内反向取消已计算的其他射手事件。
- DamageEvent ledger 以一次 simulation run 为作用域；显式 `StartSimulation/ResetRun` 会开启新 ledger。
*** End Patch
