# M2/C3 用局部信号形成交替掩护

## 范围

C3 在固定步中增加 `sample -> local perception -> coordination -> tactical utility -> combat -> intents -> commit` 阶段。协调阶段只使用同一份 pre-commit samples 和 C1 observer-local observations；不读取 `VisibleIntel`，不跨阵营共享信息，也不直接写 Mass。

## 实现

- `UM2TeamCoordinationSubsystem` 在 C1 后将同一营、相互局部可见且在 `SupportRadius` 内的存活友军配成稳定 GUID 对。
- 每对产生 `Mover` 与 `FireSupport` 角色；角色评分作为 C2 的 `team_role` 组件，局部友军信号作为 `ally_signal` 组件。
- `RefreshCoverLeases` 记录短时 `CoverId` lease。有效 lease 由先到者持有；后续竞争者不能覆盖，C2 的 `cover_lease` 组件降低重复占点评分。
- 协调器从上一固定步读取 D1 projectile/damage event，只有支援者命中了移动者上一步可见的敌方目标，才标记 `bPairCompletePreviousStep` 和 `bActualFireSupportPreviousStep`。
- 固定步将本步 `FireEligibility` 传给 `ProcessFire`。启用 C3 时，D1 只允许真实 `FireSupport` 角色进入原有目标、射程、冷却、C1 LOS 和查重门槛；关闭 C3 时传空指针，保持旧 D1 行为。
- 信号记录 step、seed、observer/source/partner GUID、角色、swap、实际移动/火力证据、D1 event GUID、FireTarget、lease CoverId/UntilStep。checksum 与有界 transcript 可重放。

## 自动化

- `HOMG2.M2.Coordination.RoleSignalsFireEligibilityAndReplay`
- `HOMG2.M2.Coordination.CoverLeaseAndLegacyDisable`
- `HOMG2.M2.CoordinationMapPIE`

真实地图测试使用 `/Game/Maps/M2/L_M2_Field`。初始位置、装备和掩体只属于一次性 automation actor-state fixture；固定步运行期间不在步骤之间写坐标。每个 seed 先运行启用 C3，再以相同 fixture/seed 运行关闭 C3 的负对照。

### 3-seed PIE 记录（日志路径 `game/Saved/M2B1Work/automation-c3-map-pie-final-homg2.log`）

| seed | C3 | pairComplete | validD1Pair | role swaps | movers/supporters | D1 damage |
|---:|:---:|---:|---:|---:|---:|---:|
| 0xC300B001 | 启用 | 14 | 14 | 4 | 2/2 | 16 |
| 0xC300B001 | 关闭 | 0 | 0 | 0 | 0/0 | 17 |
| 0xC300B002 | 启用 | 12 | 12 | 3 | 2/2 | 11 |
| 0xC300B002 | 关闭 | 0 | 0 | 0 | 0/0 | 17 |
| 0xC300B003 | 启用 | 14 | 14 | 4 | 2/2 | 16 |
| 0xC300B003 | 关闭 | 0 | 0 | 0 | 0/0 | 17 |

三个启用场景均满足“至少两组”要求；负对照无协调信号和角色交换，D1 damage 数量及 checksum 与启用场景不同。

## 运行命令

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.Coordination." "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.CoordinationMapPIE" "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
```

## 限制

- C3 不直接结算伤害；D2 仍负责 Mass health/失能。
- 角色交换在最短角色驻留时间满足且上一步形成移动+D1覆盖后发生，最长驻留时间提供确定性兜底。
- D1 的封锁结果不标记为成功覆盖；配对证据要求真实 damage event。
