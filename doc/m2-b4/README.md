# M2/B4 地雷游戏事件与单次消耗

## 范围

B4 把 AP/AT 地雷从纯 UI 预览接入真实单回合固定步模拟：稳定触发体、GameplayTag 匹配、单次消费、伤害事件、消费表现和确定性重放。它不实现伞兵/工兵部署经济、跨回合布雷库存或音效资产。

主导模块：

- `AM2SceneMine`：带 stable GUID、触发球体碰撞、Armed/Triggered 表现和消费状态的真实场景 Actor。
- `AM2SceneService`：发现、放置、查询和消费地雷；Mine 不遮挡模拟 LOS。
- `UM2MineSimulationSubsystem`：固定步 Mine phase，唯一消费 ledger、trigger/effect event、damage event 和 bounded transcript/checksum。
- `UM2CombatSimulationSubsystem`：接收 canonical mine damage ingress，与 D1 damage 一起进入同一个 D2 队列。
- `AFieldGameMode` / `UFieldMatchSession` / `AFieldHud`：Preview stable identity、材料化、HUD Armed/Triggered alignment。

## 固定步顺序

```text
sample
  -> C1 perception
  -> C3 coordination
  -> D1 combat projectiles/damage
  -> B4 mine trigger/effect/damage events
  -> D2 exactly-once authoritative damage application
  -> post-damage sample
  -> C2 tactical / intents / commit
```

Mine phase 消费的是 D2 之前的同一份 Sample。命中会产生 `FM2CombatDamageEvent`，随后由既有 D2 resolver 按 `DamageEventId` 排序并仅应用一次。B4 不直接写 Mass health。

## 分类标签与触发规则

Native GameplayTags：

- `M2.Unit.Infantry`：AP mine 默认匹配标签。
- `M2.Unit.Vehicle.Proxy`：AT mine 测试代理标签。
- `M2.Mine.AntiPersonnel` / `M2.Mine.AntiTank`：地雷类型 identity tags。

默认想定：

| 类型 | Damage | Trigger radius | Unit tag |
| --- | ---: | ---: | --- |
| AP | `55` | `100` | `M2.Unit.Infantry` |
| AT | `140` | `130` | `M2.Unit.Vehicle.Proxy` |

触发必须同时满足：

- Mine 尚未消费且 stable GUID 有效。
- 单位与 Mine owner 敌对。
- 2D 距离位于触发球体半径内。
- 单位 tag 匹配 Mine 要求的 GameplayTag。
- 单位 health 有限且大于 0。

多个合格单位同时占位时，按距离、再按 stable unit GUID 选择唯一触发者。无匹配、友军、Neutral 或失能单位都不消耗 Mine。

## 单次消费

`MineId` 是唯一消费键。成功 admission 后立即：

1. 写入 `ConsumedMineIds`。
2. `AM2SceneService::SetMineConsumed(MineId, true)`。
3. 关闭触发碰撞并显示 Triggered effect ring / label。
4. 追加 trigger/effect event 与 D2 damage event。

同一固定步重入会因 `LastProcessedStepIndex` 被诊断为 `DuplicateStep`；跨固定步重复 overlap 因 consumed ledger 不会再次产生事件或伤害。`StartSimulation` 会显式 rearm 场景 Mine、清空 consumed ledger、Combat damage IDs 与 D2 applied ledger，使同 seed replay 使用相同初始状态。

## Canonical 128-bit IDs

Mine event/damage/diagnostic GUID 使用 schema-versioned little-endian byte stream：

```text
schema magic/version
domain (trigger/effect, damage, diagnostic)
MineId
StepIndex
StepSeed
TriggeringUnitId
subtype (diagnostic code / event kind)
ordinal
```

完整字段流经 `FMD5` 得到 16-byte digest，再按 little-endian 组装 `FGuid`。不再由单个 32-bit FNV hash 派生四个 GUID word。

`HOMG2.M2.MineSimulation.DeterministicIdentityAndDefaultConfiguration` 对 8192 个不同 tuple 验证 event/damage 联合 16384 个 GUID 无碰撞，并验证同 tuple 完整 ID 重现、step/seed/unit 变化与 event/damage domain 分离。

## Preview → Scene → Event → D2 对齐

`FFieldSkillPreview::StableId` 在 commit 时由 SessionId、Round、Skill type、ordinal 和 Location 派生。GameMode 使用该 StableId 材料化 `AM2SceneMine`，HUD 再按同一 StableId 查询 Actor：

- Actor missing：placement preview。
- Actor armed：ARMED。
- Actor consumed：TRIGGERED / CONSUMED。

HUD 不使用 Preview 位置来声称命中；命中只来自 Mine subsystem 的 trigger event 和 D2 applied event。

## 自动化与验收映射

| 验收点 | 用例 |
| --- | --- |
| AP 匹配标签触发、同 Mine 只触发一次 | `TriggerConsumeExactlyOnceAndReplay`、`MapPIE` |
| AT 走测试 vehicle tag proxy | `TagGateAtProxyAndDeadTrigger`、`MapPIE` |
| 标签不匹配不触发 | `TagGateAtProxyAndDeadTrigger`、`MapPIE` |
| 失能单位不触发、不重复 | `TagGateAtProxyAndDeadTrigger`、`MapPIE` |
| trigger/effect event 的 MineId 对应消费 Actor，Triggered ring 可见 | `TriggerConsumeExactlyOnceAndReplay`、`MapPIE` |
| trigger event DamageEventId = Combat/D2 Applied event | 所有 targeted 与 `MapPIE` |
| 同固定步重入 / 次步 overlap exactly-once | `TriggerConsumeExactlyOnceAndReplay`、`MapPIE` |
| replay reset 视觉、queue、ledger 一致 | 两个 gameplay tests |
| 128-bit deterministic IDs 与数千 tuple 无碰撞 | `DeterministicIdentityAndDefaultConfiguration` |
| 真实地图 Preview/materialization identity | `MapPIE` |
| same-seed transcript/checksum replay | `TriggerConsumeExactlyOnceAndReplay`、`MapPIE` |

## 测试命令

```powershell
$EditorCmd = "F:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.MineSimulation." `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M1" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
```

## 验证记录

正式日志写入 `game/Saved/M2B1Work/`：

- Editor build：`build-editor-20261206-b4-final3.log`
- Game build：`build-game-20261206-b4-final3.log`
- Mine targeted：`automation-b4-all-20261206-final4.log`，4/4 Success。
- 全 M2：`automation-m2-full-20261206-b4-final.log`，31/31 Success。
- 全 M1：`automation-m1-full-20261206-b4-final2.log`，14/14 Success。
- Framework：`automation-framework-full-20261206-b4-final2.log`，2/2 Success。
- Replay seed：`0xB400A401`。
