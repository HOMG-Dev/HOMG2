# M2/D1 Combat Projectile Resolution

## 范围

D1 在 M2 固定步中完成直射与范围弹体的**游戏结算计算**，只产出稳定、可复放的事件。它不写入 Mass 健康，不处理失能、组织度、动画、音效或玩家 HUD 的 `VisibleIntel`；这些分别属于后续 D2、D3 和表现层。

本阶段的关键边界是：

- Combat 与 M1 解耦。
- Combat 输入使用同一步的不可变单位快照和 C1 本地观测。
- Combat 不产生世界坐标剧本，也不从 `FFieldMatchSnapshot::VisibleIntel` 推导目标。
- `UUnitModel::SetHealth` 不被调用。Mass 健康在 D1 前后必须保持不变。

## 数据流

```text
UM2FixedStepSimulation::ExecuteFixedStep
  sample authoritative UUnitModel state once
    -> C1 local perception
    -> C2 tactical decision
    -> D1 combat fire processing
    -> build intents
    -> commit intents in stable GUID order
```

`UM2CombatSimulationSubsystem::ProcessFire` 接收：

- `StepIndex`
- `StepSeed`
- 同一采样阶段的 `TConstArrayView<FUnitSimulationSnapshot>`
- 按 `MemberId` 存储的 C1 `FM2LocalUnitObservation`

每名存活、属于 Vanguard 或 Opposition 的 shooter 每步最多尝试一个弹体。目标只能来自该 shooter 自己的 `VisibleEnemies`；Combat 仍会再次检查阵营、存活、射程和当前快照，避免使用过期或不一致的观测数据。

## 配置与装备

`FM2CombatSimulationConfiguration` 只负责节奏和内存边界：

| 字段 | 约束 | 含义 |
| --- | --- | --- |
| `DirectFireCooldownSteps` | 有限正整数 | 直射两次发射之间的固定步数 |
| `AreaEffectCooldownSteps` | 有限正整数 | 范围弹体两次发射之间的固定步数 |
| `ProjectileRingCapacity` | 有限正整数 | 保留的 projectile event 上限 |
| `DamageRingCapacity` | 有限正整数 | 保留的 damage event 上限 |
| `DiagnosticRingCapacity` | 有限正整数 | 保留的拒绝与结算诊断上限 |

伤害、射程和半径来自每个 shooter 当前的 `FUnitEquipmentProfile`，不写死游戏平衡数值。无效装备不会发射：

\[
Damage > 0,\qquad Range > 0,\qquad Radius \ge 0
\]

AreaEffect 额外要求 Radius 为正。DirectFire 的 Radius 可以为 0。

配置或装备存在非有限值时，处理阶段拒绝发射并写入明确诊断。

## 目标选择

### DirectFire

对每个 shooter，Combat 遍历其本地可见敌军，并按以下条件筛选：

\[
TargetTeam \in Opposing(ShooterTeam),\qquad Health > 0,\qquad
\lVert P_{shooter}-P_{target}\rVert \le Range
\]

候选按距离升序排序；距离完全相同时按 `MemberId` 升序。DirectFire 只选择首个目标。

生成 projectile 后，在 resolution 阶段再次调用 `AM2SceneService::QueryLineOfSight`。若 Scene blocker 或 cover 挡住射线，结果为 `Blocked`，不产生 damage event。活动 Wire 按 C1 的统一 LOS 语义被忽略，因此不会阻断 Combat。

### AreaEffect

AreaEffect 首先选择射程内最近的、可见的、存活的敌军位置作为 impact center：

\[
Impact = P_{primaryTarget}
\]

然后从同一份 authoritative samples 中选择实际受影响者：

\[
Team = Opposing(ShooterTeam)
\]

\[
Health > 0,\qquad MemberId \ne ShooterId,\qquad P \ne Shooter
\]

\[
Dist2D(P,\ Impact) \le Radius
\]

受影响目标按二维距离升序；距离相同时按 `MemberId` 升序。友军、Neutral、死亡单位、shooter 自身和半径外单位都不产生 damage event。AreaEffect 不使用 DirectFire 的射线阻挡检查；impact center 已经由 C1 的可见性验证。

## 事件模式

### `FM2CombatProjectileEvent`

| 字段 | 说明 |
| --- | --- |
| `ProjectileId` | 由 step seed、step、shooter GUID 和武器类型派生的稳定 GUID |
| `StepIndex`, `StepSeed` | 来源固定步 |
| `ShooterId`, `ShooterTeam` | 发射者及结算时阵营 |
| `WeaponKind` | `DirectFire` 或 `AreaEffect` |
| `PrimaryTargetId` | DirectFire 的目标或 AreaEffect 的 impact-center 目标 |
| `AffectedTargetIds` | 实际产生伤害事件的稳定成员列表 |
| `ShooterLocation`, `ImpactLocation` | 同一 pre-commit 快照中的位置 |
| `Damage`, `Range`, `Radius` | 发射时的装备值 |
| `Outcome` | `Hit`、`Blocked` 或 `NoDamage` |
| `BlockingSceneId`, `BlockingActorName` | DirectFire 被阻挡时的 Scene 诊断 |
| `Diagnostic` | 人类可读的 resolution 说明 |

### `FM2CombatDamageEvent`

每个受影响目标产生一个 damage event：

- `DamageEventId` 由 projectile GUID、target GUID 和稳定 ordinal 派生。
- 事件包含 `ProjectileId`、shooter、target、target team、weapon kind、impact 和 damage。
- D1 只记录该事件，不修改目标健康。

### `FM2CombatDiagnostic`

诊断码覆盖：

- `Cooldown`
- `NoObservation`
- `NoTarget`
- `OutOfRange`
- `InvalidEquipment`
- `DuplicateProjectile`
- `Blocked`
- `Resolved`
- `TargetInvalid`
- `LosQueryFailed`
- `ShooterDead`

## 冷却、去重和重放

固定步 seed 计算：

\[
StepSeed = H(H(BaseSeed, StepIndex), \ 0x9E3779B9)
\]

Projectile GUID 计算示意：

\[
ProjectileId = MD5\_{128}(Magic, StepSeed, StepIndex, ShooterId, WeaponKind)
\]

所有字段先序列化为显式 little-endian byte stream，再进行确定性的 128-bit MD5 摘要；MD5 在项目中只作为非安全、跨运行稳定的 identity digest。Damage GUID 使用独立的 schema magic，并吸收 projectile GUID、target GUID 和 stable ordinal。同 seed、step、shooter 和 weapon 必须产生同一 GUID；不同 step、member、seed 或 damage tuple 产生不同 GUID。自动化还包含 32,768 个 projectile tuple 与 8,192 个 damage tuple 的无碰撞回归。

Cooldown 使用“上次实际发射 step”判断：

\[
StepIndex - LastFireStep < CooldownSteps
\]

命中或 blocked 都会消耗一次 cooldown。无目标、超射程、死亡 shooter 或无效装备不会发射，因此不会消耗 cooldown。同一 step 重入不会重复发射；重复 resolution 由 `ProjectileId` 去重。

`ProcessFire()` 的返回值表示**本次调用是否实际 append 了至少一个 projectile event**，包括最终为 `Blocked` 或 `NoDamage` 的已发射尝试；它不依赖保留 ring 的当前 `Num()`。因此 ring 已满、新事件导致最旧事件被丢弃时，返回值仍为 true。累计 append 计数与 bounded ring occupancy 分开维护。

`ResolveProjectileForTest` 是仅测试编译可见的 replay 接缝，即使绕过正常的 `ProcessFire`，仍重新验证：

- shooter 存在于 samples 中且存活
- shooter 的当前 Team 与事件一致
- 当前装备类型、Damage、Range、Radius 与事件一致
- `ProjectileId` 确实由事件稳定字段派生
- shooter、impact 位置与当前 samples 一致
- 主目标存活、敌对且在射程内
- `StepSeed` 严格位于 `0..UINT32_MAX`，禁止负值或 64-bit 溢出后截断
- 输入事件中的 `Outcome`、`AffectedTargetIds`、blocking 字段和 `Diagnostic` 全部清空
- 输出 outcome、受影响目标、blocking 信息和 diagnostic 只由当前 samples 与真实 LOS 重算
- 伪造 replay 不产生 projectile 或 damage event

## 检查点与诊断

Combat 保留有界 event ring 和 diagnostic ring，并分别维护：

- `ProjectileChecksum`
- `DamageChecksum`
- `DiagnosticChecksum`
- `CombatChecksum`

`GetCombatTranscript()` 输出 projectile、damage 和 diagnostic 行，适合与固定步 replay transcript 一起比较。Ring 溢出时丢弃最旧事件并累计 dropped count；Checksum 在事件产生时增量更新，因此不依赖 ring 是否仍保留旧事件。

`ResetRun()` 清空事件、冷却、已 resolution ID 和诊断计数。`StartSimulation` 会主动调用 Combat reset，因此每次同一 seed 的新运行从相同初始状态开始。

## M1 隔离

Combat subsystem 只有在真实 scene-backed M2 world 中才会被 `AFieldGameMode::ConfigureM2FixedStepSimulation()` 配置并绑定：

- 存在 `AM2SceneService`
- C1 local perception 成功配置
- Combat 配置成功

没有 Scene 绑定、没有 C1 observation 的 M1 / scene-less 固定步框架不会通过 `ProcessFire`，因此既有 M1 模拟路径保持不变。

## 自动化覆盖

纯测试前缀：

```powershell
HOMG2.M2.CombatSimulation
```

主要用例：

- 配置拒绝零 cooldown。
- 无目标、超射程、死亡 shooter 不发弹。
- DirectFire clear LOS 产生单弹单伤害。
- DirectFire blocker/cover 产生 blocked 且无伤害。
- 活动 Wire 不阻断直射。
- area effect 多目标、排除友军/Neutral/死亡/radius 外目标。
- hit 与 blocked 都消耗 cooldown。
- 同 step 重入和重复 resolution 只记一次。
- 同 seed transcript/checksum 一致。
- projectile/damage GUID 跨 step、member、seed 保持确定性。
- 伪造 replay 被严格校验拒绝。
- D1 前后 Mass 健康不变。
- `VisibleIntel` 不变。
- 有界 ring、饱和后 append 成功语义和 dropped count。
- 128-bit projectile/damage ID 大量 tuple 无碰撞回归。

真实地图 PIE：

```powershell
HOMG2.M2.CombatSimulationMapPIE
```

它使用 `/Game/Maps/M2/L_M2_Field` 的 12 单位 single-round fixture，并通过 `UM2FixedStepSimulation::AdvanceRenderTime -> ExecuteFixedStep` 的真实集成路径，覆盖真实 Scene LOS、活动 Wire、C1 遮挡联动、cooldown、area effect 多目标和同 seed 重放；PIE 不直接调用 `ProcessFire`。

### 运行命令

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$Build = Join-Path $EngineRoot "Engine\Build\BatchFiles\Build.bat"
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $Build HOMG2Editor Win64 Development "-Project=$ProjectFile" -NoHotReload -WaitMutex
& $Build HOMG2 Win64 Development "-Project=$ProjectFile" -NoHotReload -WaitMutex

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.CombatSimulation" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.CombatSimulationMapPIE" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M1" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
```

### 当前验证记录（2026-12-06）

- `HOMG2Editor Win64 Development` 成功；日志 `game/Saved/M2B1Work/build-editor-20261206-d1-deferred-fix.log`。
- `HOMG2 Win64 Development` 成功；日志 `game/Saved/M2B1Work/build-game-20261206-d1.log`。
- 纯 Combat 自动化 3/3 通过；日志 `game/Saved/M2B1Work/automation-d1-pure-20261206-deferred-fix.log`。
- 真实地图 Combat PIE 1/1 通过；日志 `game/Saved/M2B1Work/automation-d1-map-pie-20261206-deferred-fix.log`。
- 全 M2 自动化 20/20 通过；日志 `game/Saved/M2B1Work/automation-m2-full-20261206-d1.log`。
- M1 回归 14/14 通过；日志 `game/Saved/M2B1Work/automation-m1-full-20261206-d1.log`。
- Framework 回归 2/2 通过；日志 `game/Saved/M2B1Work/automation-framework-full-20261206-d1.log`。
- 首轮失败不是放宽断言：runtime blocker/cover 的 Static 根组件在 `SpawnActor()` 后无法重新定位，测试改为 deferred spawn，在注册碰撞前设置最终 transform；同时在结算前直接断言同一 `SceneService::QueryLineOfSight` 返回 blocked 且 stable GUID 正确。AreaEffect fixture 的近目标坐标也已修正，确保 `CenterTarget` 确实是距离 shooter 最近的可见敌人。

## 已知限制

- D1 不应用伤害；Mass 健康、失能和组织度留给 D2。
- projectile event 只是结算快照，不承担视觉飞行、命中特效或音效。
- AreaEffect 为影响半径内的全员装备伤害，不包含衰减、误伤或随机暴击。
- 目标可见性完全来自 C1；D1 不扩展到全知视野。
- 同步 NavMesh 与多次 LOS 查询不在 D1 热路径中，但运行时疯狂 catch-up 的性能仍应在后续压力测试中测量。
- 真实地图的 pure/PIE 与 M1/Framework 黑盒回归均已完成；后续 D2 接入伤害应用时需要重新验证 Mass 状态变更边界。
