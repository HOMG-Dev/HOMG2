# M2/E1 四组行为场景

游戏配置和统计测试分开记录，见 [E0](../m2-e0/README.md)。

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
