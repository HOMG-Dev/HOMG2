# M2/B3 铁丝网通行成本

## 目标与验收

本卡将 `EFieldSkillType::Wire` 从 HUD 预览数据接入真实单回合 M2 场景：

- 铁丝网放置后，同一 NavMesh 起终点的路径成本或路径本身发生变化。
- 移除铁丝网后，路径成本、长度和路径 fingerprint 恢复到放置前。
- 灰盒线体、`ECC_Pawn` footprint、NavModifier 区域使用同一 actor 变换和 footprint。
- 固定步导航策略在穿越 wire 区域时使用确定的减速倍率，并留下诊断。
- M1 没有 M2 实际场景时仍只保留 preview marker，文案显示 `WIRE PLACEMENT PREVIEW: SLOW ZONE`；M2 已物化时显示 `WIRE OBSTACLE: ACTIVE SLOW ZONE`。

## 成本与碰撞语义

- `UM2NavArea_WireCost` 的 `DefaultCost = 10.0`。它是导航移动成本倍率，不是速度倍率。
- `AM2SceneWire::GetTraversalCostMultiplier()` 和 scene snapshot 直接读取该 NavArea CDO 的实际 `DefaultCost`，不存在单独可编辑但未生效的 actor 成本字段。
- wire 使用 `UNavModifierComponent` 和 `FailsafeExtent` 把 footprint 覆盖为高成本 NavArea，并设置 `bIncludeAgentHeight`，确保区域覆盖 NavMesh 表面。
- `UBoxComponent` 是唯一 query footprint：`ECC_Pawn` 为 `Overlap`，允许实体穿越但可被查询命中；视觉 mesh 不参与物理阻挡或导航几何。
- 禁用 wire 时调用 `SetNavigationRelevancy(false)`，完全移除该 NavModifier；不会写入 `UNavArea_Default`，因此多条 wire 交叠时不会覆盖其他 wire 的成本区域。
- 再次启用时恢复 `UM2NavArea_WireCost` 和 nav relevancy；移除后底层 NavMesh area 保留原状态。

默认线体尺寸为 `FVector(25, 400, 100)`，GameMode 将预览落点作为地面位置，actor 中心抬升 100uu。

## 场景 API

`AM2SceneService` 提供：

- `PlaceWire(Location)`：使用默认尺寸、朝向和新 GUID 创建 wire。
- `PlaceWire(Location, Extent, Rotation, StableId)`：确定性地创建 wire；相同 StableId 已存在时保持幂等。
- `SetWireAvailable(WireId, bAvailable)`：同步视觉、碰撞、NavModifier relevancy 和 snapshot。
- `RemoveWire(WireId, bDestroyActor)`：先禁用，再销毁或保留 unavailable snapshot。
- `GetWires()` 和 `GetCompositionSnapshot().Wires`：访问稳定顺序的 wire 状态。

`AFieldGameMode::HandleMatchChanged()` 消费 session 中已提交的 `Wire` preview，按 session/round/preview index 派生稳定 GUID，仅在 `PlaceWire` 成功后推进处理游标。session/round/deployment 重启会清理已物化 wire，并消费旧 preview，不会在同一 deployment snapshot 中重复生成。

## 固定步减速

`FM2NavigationConfiguration` 新增：

- `WireSpeedMultiplier = 0.35`，范围 `[0.05, 1.0]`。

决策只在固定步 `sample -> decision -> commit` 流程中产生 intent，Mass 写入仍统一由 `UM2FixedStepSimulation::SubmitIntent()` 完成。候选位移与 wire 的旋转 footprint 相交时，单步位移上限乘以该倍率；进入 wire 时写入 `WireSlowdown` 事件和 `WireSlowdownDecisionCount` 诊断。

## 验证

UE 5.8.4：`F:\Program Files\Epic Games\UE_5.8`。在仓库根目录执行：

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$Build = Join-Path $EngineRoot "Engine\Build\BatchFiles\Build.bat"
& $Build HOMG2Editor Win64 Development "-Project=$ProjectFile" -NoHotReload -WaitMutex
& $Build HOMG2 Win64 Development "-Project=$ProjectFile" -NoHotReload -WaitMutex

$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.WireCostMapPIE" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -nosplash -NoSound
```

真实 `L_M2_Field` Standalone PIE 结果：

| 状态 | Path cost | Path length | Fingerprint |
|---|---:|---:|---|
| before | 5696.908 | 5350.000 | `BD4358EE` |
| active | 7061.932 | 5350.000 | `4E0D2FB8` |
| removed | 5696.908 | 5350.000 | `BD4358EE` |

其他断言：

- wire NavArea ID 为 `2`，wire 最近 NavMesh poly 的 area ID 也是 `2`。
- 真实 `UM2FixedStepSimulation::StartSimulation()` 以单个 Mass member 执行 `AdvanceRenderTime(FixedStepSeconds)`，从 `UnitModel` 读回提交后位置：基准位移 `21.000uu`，实际位移 `7.350uu`，倍率 `0.350`，`WireSlowdownDecisionCount=1`。
- 测试在 baseline、active step 和 removed path 查询前后均确认 fixed-step subsystem 未残留 Running；执行后 freeze，并恢复原 Mass 位置。
- session Begin/Commit 只生成一个 wire actor，stable id 与 snapshot 一致。
- 活动时 Pawn overlap、视觉可见、NavModifier relevant；移除后无 overlap、视觉隐藏、NavModifier irrelevant。
- `UFieldMatchSession::SetTestMatchPhase()` 经 `Spectating -> Settlement -> Deployment` 后，已物化 wire 被清理。
- 移除后的 cost/length 容差为 `max(1.0, baselineCost * 0.001)`，fingerprint 必须完全一致。

完整回归：`HOMG2.M2` 9/9、`HOMG2.M1` 14/14、`HOMG2.Framework` 2/2。

## 当前限制

- 线体朝向暂由 `PlaceWire` 显式 rotation 决定；HUD 只提交落点，默认沿 actor 本地 Y 轴展开。
- NavMesh 更新是异步构建；布局提交后到路径查询生效之间存在一个构建窗口。正式玩法可依靠 dynamic navmesh update，自动化会显式等待构建完成。
- 视觉 mesh 是灰盒线体，不模拟钢丝细分拓扑或单兵翻越动画。
