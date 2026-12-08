# HOMG2 M2/E0–E1：命中散布与四组场景验证

策划基线：`doc/游戏策划案.md` v0.2（2026-11-19）。策划稿将地图尺度、正式装备参数和部分战斗参数列为未定项，因此本文记录的 10%/8% 命中和 500/1000 UU 散布是可复跑的首版游戏配置，不宣称已完成真实武器校准。

## 命中与散布模型（#106）

- 直接火力武器有基础 `HitProbability`。生产 Vanguard 直射初始值 10%；命中概率根据射程比例、射手组织度、射手移动状态和目标移动状态调节。最大射程概率系数 0.20，零组织度系数 0.20，射手移动系数 0.25，目标移动系数 0.65，概率下限 0.25%。
- 固定随机 roll 由比赛 seed、步号、射手 ID 和目标 ID 派生。同一状态同一 seed 可复播；偏差方向和大小也由稳定身份字段派生。
- 直接火力受实体/场景 LOS 检查约束；未命中会记录 `Missed`、实际弹着点、命中率和 roll，不进入 D2 目标伤害队列。命中特效和压制证据读取同一 canonical projectile event。
- 武器显式保存瞄准点和散布半径。Opposition 范围武器初始命中配置为 8%，散布半径为 500 UU；散布弹着点决定实际范围伤害。投射物 telemetry 分开记录 aim/impact，散布改动参与 checksum。
- 100% 命中率只用于聚焦机制因果关系的自动化夹具；生产装备使用低命中率档案。

## 量化结果

Automation `HOMG2.M2.Combat.BallisticsProbabilityAndDispersion`：

| 条件 | 期望概率 | 固定 seed 命中 |
|---|---:|---:|
| 静止、满组织、点射程 | 10.0% | 基础输入断言 |
| 静止、满组织、最大射程 | 2.0% | 400 / 20,000 |
| 满射程、移动射手 | 0.5% | 107 / 20,000 |
| 满射程、移动目标 | 1.3% | 287 / 20,000 |
| 满射程、零组织度 | 0.4% | 92 / 20,000 |
| 低命中压力档 | 0.25% 下限 | 48 / 20,000；200 组百发中 155 组为 0 命中 |

集成 D1 回放：1% 基础档、半射程，固定 seed 产生 **0/100 命中、100/100 脱靶**。测试核实实际落点离开目标位置且没有 D2 伤害。

范围武器散布回放：固定 seed、20 发、1000 UU 散布半径；20 发落点均偏离 aim，18 发落在全部有效目标之外；同 seed 的 transcript 与 combat checksum 完全一致。

这些数据验证模型和可重复性，不等同于真实世界战场校准。当前距离仍以 UE UU 表示；正式装备目录、地图测距、人员暴露姿势、目标截面积、弹药射速和经验数据尚未作为统一标定输入。作者方案及待标定项目在 [校准说明](calibration.md)。

## 四组可复跑行为场景（#82）

四组均使用固定 seed、生产单回合 WorldSubsystem / Mass / C1 / D1 / D2 / C2 / C3 / C4 流程。候选评估只读取局部 observations。自动化四组是用来定位机制和测量边界的受控测试；其角色位置、命令与单一变量对照均在源码显式列出，不作为自由实况或“完全真实战斗”的冒充证据。

- **开阔地与有掩体对照**：同一三个 seed、同一命令与观察方、只切换所有 scene covers 的 availability。日志结果：开阔地有效掩体动作 `0`，有掩体 `69`。这一对照曾捕获测试夹具只关闭三座新掩体、却留下地图 authored cover 的错误；现已改为遍历场景中所有掩体。
- **保守与积极推进**：三个 seed 比较实际 C2 动作和目标进展。记录显示保守组 69 次 cover、0 次推进；激进组 120 次推进、0 次 cover。同步统计同队低于导航期望间距的步数/最大重叠对、重复掩体认领、停滞重规划、等待、阻挡与到达。
- **掩体通道和交替覆盖**：C3 对三 seed 各比较共享局部小队信号开关。启用组均出现实际移动/火力支援角色、角色交换以及 D1 paired-fire 信号；采样到同队间距重叠为 0 步、最大重叠对为 0、重复掩体 claim 为 0。详细事件落在 C3 evidence 目录。
- **受压撤退和工事改道**：C4 三 seed 均记录部分成员撤退、保留控制组、弃用被禁用的首选掩体并重选、在新增动态障碍后更新路径、组织重整、重新移动和恢复射击。每个 seed 的 suppression/tactical/navigation/combat transcript 已保存。

正式路径长时间执行 `HOMG2.M2.NavigationMapPIE`，包括 30/60/120 FPS 下相同固定步数与 checksum 对照（600/600/600）、路径重规划和 997 条导航事件；C3/C4 另有上述按场景目的设置的 seed 批次。

## 证据与入口

- 本次可提交证据目录：[evidence/](evidence/)，每个 C2/C3/C4 固定种子各有独立事件记录。
- Automation 总日志：`game/Saved/M2D4/automation-e1-evidence-final-M2.log`（未纳入仓库）。
- X1 按键口径和回归测试：[`doc/m2-x1/README.md`](../m2-x1/README.md)。
- #84 两段完整回合观战录像：seed 1337 与 1338，见 [`doc/m2-e0/README.md`](../m2-e0/README.md)。独立体验者验收仍待团队执行。
- 重跑完整场景：`Automation RunTests HOMG2.M2`，运行命令见下方。
- M2：39 项通过；M1：14 项通过；Framework：2 项通过；Win64 Development build 通过。

```powershell
$Engine = "F:\Program Files\Epic Games\UE_5.8"
$Project = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2.Combat" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
```
