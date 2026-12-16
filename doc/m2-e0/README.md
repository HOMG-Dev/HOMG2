# HOMG2 M2/E0–E1：命中散布与四组场景验证

策划基线：`doc/游戏策划案.md` v0.2（2026-11-19）。策划稿将地图尺度、正式装备参数和部分战斗参数列为未定项。下方弹道统计测试使用 10%/8% 参数曲线；当前 Win64 自主战斗包使用 1%/1% 起始 aim 概率、1000 UU 区域散布。这些都是游戏配置，尚未完成真实武器校准。

## 命中与散布模型（#106）

- 直接火力武器有基础 `HitProbability`。弹道统计自动化夹具基准使用 10%；当前生产 Vanguard 自主战斗包初始值为 1%；命中概率根据射程比例、射手组织度、射手移动状态和目标移动状态调节。最大射程概率系数 0.20，零组织度系数 0.20，射手移动系数 0.25，目标移动系数 0.65，概率下限 0.25%。
- 固定随机 roll 由比赛 seed、步号、射手 ID 和目标 ID 派生。同一状态同一 seed 可复播；偏差方向和大小也由稳定身份字段派生。
- 直接火力受实体/场景 LOS 检查约束；未命中会记录 `Missed`、实际弹着点、命中率和 roll，不进入 D2 目标伤害队列。命中特效和压制证据读取同一 canonical projectile event。
- 武器显式保存瞄准点和散布半径。弹道统计自动化曲线使用 Opposition 范围武器 8% aim 基准；当前 Win64 包使用 1% aim 概率、1000 UU 散布半径；aim 命中 roll 决定正常/扩大的散布分布，实际弹着点决定范围伤害。投射物 telemetry 分开记录 aim/impact，散布改动参与 checksum。直射 miss 的距离散布比例也可通过战斗配置调节。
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

这些数据验证模型和可重复性，不等同于真实世界战场校准。当前距离仍以 UE UU 表示；正式装备目录、地图测距、部分掩体暴露、目标姿势/截面积、瞄准时长、弹药射速和对应实测数据尚未作为统一标定输入。也就是说，机制与统计回归已建立，实际武器/战场校准仍未完成。作者方案及待标定项目在 [校准说明](calibration.md)。

## 自主交战位置与掩体循环（2026-12-08）

- 未提交命令的部队接收前往地图目标的保守命令，按阵营分开接近。接敌后由局部 LOS、射程、导航、掩体占用和租约共同影响寻掩体、探身和开火。场景有 16 座实体掩体；两条六座线在 X=±650 UU 错开，避开南北绕行通道；中央阻挡物保留原长度。
- 同队导航让行距离按两名移动者每步都可能移动计算：`2 × MaxSpeed × FixedStepSeconds`。自主 M2 `SeparationPadding=150 UU`，总中心间距门限 220 UU。每个固定步采样全部存活友军间距。40 FPS/导航重规划等自动化共 42 项 M2 通过；`NavigationMapPIE` 报告最长碰撞重叠为 0、分离门限违规 0 步。
- 单回合 Spectating 限时由固定步数控制。95 秒 / 0.05 秒 = 1900 steps；墙上时钟不再抢先截断或追加战斗步。新 Win64 Development 包的 seed 1337 在两个独立进程中均为 1900 步、237 发、直射命中/脱靶 0/146、0 人失能；双方 12 人全部曾选择掩体，6/12 曾探身，峰值同时选择掩体 9 人、探身 4 人，最多 2 名同阵营成员争同一掩体，敌情峰值 22，最近敌距 311 UU，分离违规 0 步。
- 两局 seed 1337 保存的 combat、tactical、navigation、coordination、suppression 五份 transcript 的 SHA-256 全部一致。证据目录分别为 `game/Saved/M2E2/Win64/HOMG2/Saved/M2E0Evidence/Seed_1337/Run_1796722660_Step_1900/` 与 `.../Run_1796722770_Step_1900/`；每次复跑创建新的目录，不覆盖既有回放。
- 第二个 seed 1338 同样经过两进程验证：均为 1900 步、66 发、直射 0 命中 / 0 脱靶、1 人失能；12/12 曾选掩体、4/12 曾探身，间距违规 0 步；五份逐步证据哈希一致。两个 seed 结果不同，且每个 seed 复播一致，满足不同随机流产生差异与 seed 回放的基本机制检查。
- 八个不同 seed（1337、1338、1339、1340、1342、1343、1349、1351）的同一 fixed-step 构建共 979 发、573 次直射判定、2 次命中、571 次脱靶、5 人次失能；8/8 局均 1900 steps、12/12 人曾寻掩体、分离阈值违规均为 0 步。曾探身人数均值 3.5、中位数 3.5。此批 direct-fire hit rate 为 0.35%；按逐发配置概率合计的期望命中数为 2.34。直射按距离 0–500/500–1000/1000–1400 UU 分别命中 2/105、0/93、0/375；移动状态和组织度分层见[seed 汇总](evidence/post-fixed-step-seed-batch.csv)和[命中分层](evidence/post-fixed-step-direct-fire-strata.csv)。只有 8 个 seed，且同局多发相关；这是实现和当前配置的描述性样本，不是现实武器校准，也不能据此套用独立同分布置信区间。
- Win64 观战视频：2026-12-16 代码基线 `637d925` 重录，加入掩体优先开火、掩体位 Peek、共享坐标压制及受压还击精度下降；seed 1337/1338 均完整运行 1900 fixed steps 后自然超时结算。每段源采 949 帧，1440×956、约 10 FPS、94.96 秒：[seed 1337](evidence/m2-e0-full-battle-seed-1337.mp4)、[seed 1338](evidence/m2-e0-full-battle-seed-1338.mp4)。新日志、截图及逐步 combat/tactical/navigation/coordination/suppression 证据保存在本地 `Artifacts/HOMG2-Win64-Dev-CoverFirstSharedSuppressive-637d925/Windows/HOMG2/Saved/`；独立画面验收见 [#84 观战清单](../m2-e3/README.md)。本次两个正式回放均没有撤退转移，不能用受控 C4 PIE 测试代替这个实战缺口。
- 2026-12-12 调整排期。#106 本轮按已验证的游戏机制、固定种子回放、统计与场景验收收尾。部分掩体暴露、姿势、全员行为和真实数据校准移至[下一阶段路线图](future-roadmap.md)，这些项目尚未验收。#84 的独立观战反馈仍待提交，见[验收清单及帧时间报告](../m2-e3/README.md)。

`HOMG2.M2.TacticalCoverPeekCycle` 验证探身一 fixed step 后返回同一掩体；`HOMG2.M2.TacticalOrderFormationSpacing` 验证分离接近和接敌停止推进。当前 M2 自动化 44 项通过；Win64 Development build/cook/stage/package/archive 成功。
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
- 重跑完整场景：`Automation RunTests HOMG2.M2`，运行命令见下方。
- M2：42 项通过；M1：14 项通过；Framework：2 项通过；Win64 Development build 通过。

```powershell
$Engine = "F:\Program Files\Epic Games\UE_5.8"
$Project = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2.Combat" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
```
