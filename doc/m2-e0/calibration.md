# 校准边界：从初始命中配置走向可核对的数据

本文与 [`README.md`](README.md) 的参数、公式和自动化统计配套。

## 当前状态

当前实现已经做到：无遮挡直射会逐发进行随机判定；距离、射手移动、目标移动与组织度都会改变概率；miss 有真实弹着点且不造成目标伤害；固定 seed 确定性复播。

当前还不能说“完整复现真实战场命中率”。此前自动化概率曲线的静止满组织点射基础档仍是 10%；2026-12-08 的 Win64 自主回合把 Vanguard 直射和 Opposition 范围武器 aim 基础档调为 1%，把范围散布半径调为 1000 UU。以上是为降低可见对战的消灭速度而选的开发游戏参数，不是从真实武器数据拟合出的结论。武器类别没有落到正式装备清单，距离没有从 UE UU 映射成作战距离，目标姿势/暴露面积和局部遮蔽比例也未建模。当前硬掩体按 C1 LOS 二值挡住直射；穿过/遮住多少目标的“部分暴露”还没有命中修正。AreaEffect 扩散使用二维均匀面积取点，不是从目标和武器实测的椭圆散布数据拟合。

用户提出的“100 发可能零命中”已作为低概率回归压力场景，不能当作所有武器和距离的通用经验率。

美国陆军 PEO Soldier 2011 年白皮书转述 under-stress 估计：200 米命中率低于 20%，300 米 10%，600 米 5%；它将这些数字归于 2008 年 NDIA 一场演讲，且没有按本项目缺少的目标姿势、射手训练、移动和掩体暴露因素拆分。因此这只能作为特定来源的量级参照，不是能直接拟合所有步枪/交战条件的通用曲线。[PEO Soldier 白皮书](https://www.army.mil/article/63248/white_paper_soldier_battlefield_effectiveness) / [官方 PDF](https://api.army.mil/e2/c/downloads/215919.pdf#page=14)。

自主回合的命中报告必须分清 aim 命中 roll、弹着点和伤害事件：AreaEffect 自带 350 UU 伤害半径，区域弹着还有 1000 UU 散布；范围投射物不得计入直射命中分母。

同一 fixed-step 时限构建的八个 seed（1337、1338、1339、1340、1342、1343、1349、1351）共 573 次直射判定：2 命中、571 脱靶，观察率 0.349%；按逐发配置概率相加，期望命中数为 2.3396。按 0–500 / 500–1000 / 1000–1400 UU 分箱为 2/105、0/93、0/375；射手静止/移动为 2/539、0/34；目标静止/移动为 2/421、0/152；组织度 <0.5 / 0.5–0.8 / ≥0.8 为 0/11、0/101、2/461。完整数据见 [`post-fixed-step-seed-batch.csv`](evidence/post-fixed-step-seed-batch.csv) 和 [`post-fixed-step-direct-fire-strata.csv`](evidence/post-fixed-step-direct-fire-strata.csv)。这些样本来自八场模拟对局，同场射击共享射手、目标和态势，不能当作独立伯努利样本计算现实命中率置信区间。观察值接近模型当前配置的期望，验证的是实现行为与配置一致，不是配置与真实战场一致。

seed 1337 与 1338 各自的两次独立 Win64 回放均严格为 1900 fixed steps，并分别得到 combat/tactical/navigation/coordination/suppression 五份事件文件完全一致的 SHA-256。完整自然局视频：[seed 1337 对战](../../game/Saved/M2E2/m2-e0-full-battle-seed-1337.mp4)。

每个 Win64 回合的逐发 transcript 保存在新的 `Saved/M2E0Evidence/Seed_<seed>/Run_<timestamp>_Step_<count>/combat.tsv`；同目录也保存 tactical、navigation、coordination、suppression transcript。旧 Run 目录保留，因此复跑不会覆盖原事件。
## 配置与观测点

- 装备：`FUnitEquipmentProfile::HitProbability`、`DispersionRadius`。
- 全局修正：`FM2CombatSimulationConfiguration::HitProbabilityAtMaximumRange`、`MinimumHitProbability`、移动修正和组织度下限修正。
- 每发 D1 事件保存 seed、射手/目标 ID、aim/impact、有效命中概率、roll、距离 UU、射手组织度、移动状态和实际散布半径。
- 直射移动状态由相邻 fixed-step 位置识别，当前阈值为 UU；下一步需要按“射手速度/瞄准时间”而不是一个 position delta 来校准。
- 逐发真实集成日志：[100 发低命中率 D1 回放](../m2-e1/evidence/E0_direct_fire_100_seed_D100E108.log)。大样本条件采样和 Wilson 95% 区间见 E1 M2 总日志 `game/Saved/M2D4/automation-e1-evidence-final-M2.log`（本机 Saved，不提交仓库）。

## 需要的校准数据

每条参考数据至少包含：来源/年代、武器和射速、距离、可见/暴露、目标姿势/尺度、移动状态、射手训练/组织、掩体、射击数、命中定义与置信区间。必须留一组保留数据验证拟合，并按距离和条件分箱检查概率校准误差；否则只能把配置标为游戏起始值。

## 已核对参考

美国陆军 PEO Soldier 2011 年的《Dual Path Strategy Series, Part III — Soldier Battlefield Effectiveness》指出战场效能同时依赖 Soldier、weapon、ammunition、optic 和 training；论文还把枪械机械散布与人为/训练因素分开讨论。它总结：人对人体尺度目标的稳定命中能力在 300 米之外不超过一半（靶场资格条件），高压环境数字显著更低；文中未提供可直接映射本项目全部枪械/姿态/距离的统一命中曲线。这支持分层建模，不足以把本文 10%/8% 配置称为已校准真实值。

该一手文件还用 MOA 说明理想机械散布随距离线性增加；那些 rifle group 数据不是战场人在火力下的命中率。参考文件：[美国陆军 PEO Soldier PDF](https://api.army.mil/e2/c/downloads/215919.pdf)。
