# M2/E2 — 结算摘要、目标与重开验收

## 单回合终止顺序

每个固定步完成 D1/D2、C2 决策、导航提交和 Mass 位置提交后，GameMode 的完成步回调一次采样本步终态，再做决策：

1. 若双方 HQ 在同一固定步均有活着的对方地面成员进入配置半径，则平局。
2. 单方 HQ 被进入则该方取胜。
3. 未发生 HQ 占领且一方全员失能，则另一方胜；双方全失能为平局。
4. 固定步继续运行，直到部署/战斗阶段时间用尽。战斗时限生成明确 `TimeLimit` 平局。

HQ 判定在整步战斗与移动后同时收集两个布尔事件，再统一选择胜负，不依赖阵营/成员遍历先后。当前 HQ 半径 250 UU 为可编辑起始值，尚无地图到现实距离的配置基准。

终止时 Session 一次性保存胜者、停止原因、完成步数、投射物总数、直射命中/脱靶数及双方存活/失能数，切到 Settlement。GameMode 冻结 fixed-step 后最终化超时摘要；Settlement 计时结束，UI 显示结果并允许 RestartSingleRound。

## 结果界面与重开

- Settlement 顶部显示胜者/平局、原因、模拟步数、射击数、直射命中与脱靶数。
- Settlement action bar 显示双方失能和存活摘要与 Restart 控件。
- 结果快照在结算结束后持续保留；重复事件不能覆盖首个终止原因。
- Restart 从完整菜单/地图 travel 创建新 Session、恢复两边六人 Mass 力量和新模拟 run。

## 自动化验证

- `HOMG2.M2.SingleRoundLifecycle`：验证 TimeLimit 进入/完成 Settlement，结果原因和摘要保留，结束只通知一次；重开创建新 Session；独立 Session 验证 survivor attrition win 的结果数据持久化。
- `HOMG2.M2.DefaultForces`：GameMode 级测试将 Vanguard 标为失能且把 Opposing 生存力量放在目标外，推进一个真实 fixed-step，验证全员失能被检测、Opponent 获胜、模拟冻结；重开世界再用一名 Vanguard 到达 Opposition HQ，验证实际 GameMode 单方 HQ 胜出并冻结。
- 包装后 Win64 `HOMG2.exe -M2SingleRoundSmokeTest`：由菜单打开完整 M2 地图，首局在一个 fixed-step 内将双方单位放在彼此 HQ，运行真实结算与平局 UI 状态；Settlement 后通过实际 `RestartSingleRound` 开第二个新 Session。第二局不修改位置、生命、半径，也不注入终止原因，等待 15s Deployment 与 95s Spectating 时钟形成自然 TimeLimit Draw。smoke 运行退出码为 0。
- 2026-12-08 最终回归：M2 42 tests passed；M1 14 tests passed；Framework 2 tests passed；Win64 Development UAT cook/stage/package/archive 成功。
- M2 单回合 spectating 95 秒由 0.05 秒 fixed-step 计时，严格运行 1900 步；墙上时钟只更新显示，不决定最终战斗步。
- seed 1337 在两次独立 Win64 进程中均为 1900 步、237 发、直射 0 命中 / 146 脱靶、0 人失能；12/12 成员曾选掩体，6/12 曾探身，掩体/探身同时峰值 9/4 人，同阵营重复 claim 峰值 2，最近敌距 311 UU、0 个间距违规步。五类事件 transcript 的 SHA-256 逐文件完全一致。回放位于 `game/Saved/M2E2/Win64/HOMG2/Saved/M2E0Evidence/Seed_1337/Run_1796722660_Step_1900/` 与 `.../Run_1796722770_Step_1900/`。
- seed 1338 双进程重放也得到相同的逐步 transcript 哈希；1900 步、66 发、直射 0/0、1 人失能，12/12 曾选掩体、4/12 曾探身，0 个间距违规步。
- 八个不同 seed（1337、1338、1339、1340、1342、1343、1349、1351）共 979 发、573 次直射判定（2 命中、571 脱靶）、5 人次失能；8/8 局为 1900 步，12/12 成员每局曾选掩体，8/8 局间距违规为 0。距离 0–500/500–1000/1000–1400 UU 分箱分别为 2/105、0/93、0/375。seed 级别与按移动/组织度分箱数据见 [`post-fixed-step-seed-batch.csv`](evidence/post-fixed-step-seed-batch.csv) 和 [`post-fixed-step-direct-fire-strata.csv`](evidence/post-fixed-step-direct-fire-strata.csv)。该小样本用于验证可复播与参数行为，不足以代表真实战场率。
- 同队导航让行按照双方可能同时移动的相对步长判断。42 项 M2 自动化通过；逐步导航检查记录最大重叠 streak=0、分离门限违规 0 步。Win64 自然交战视频 `game/Saved/M2E2/m2-e0-full-battle-seed-1337.mp4` 重录覆盖完整 1900 步，95.04 秒、1440×956。
- 每次对局的逐发 Combat 和 tactical/navigation/coordination/suppression transcript 保存至新的 `Seed_<seed>/Run_<timestamp>_Step_1900/` 目录，不会覆盖先前记录。#106 的现实装备/距离校准与全队轮换对射仍未完成，因此尚不能关闭。

> Attrition 验证属于测试夹具：GameMode 测试在一个 fixed-step 前置入失能状态，以隔离终止边界；Win64 自主战斗 smoke 不改生命值，且没有声称 95 秒自然回合必定发生全员失能。

本机归档包位于 `game/Saved/M2E2/Win64/`。相关构建、自动化和包装 smoke 日志保留在 `game/Saved/M2D4/`，没有把生成日志放入源码仓库。
