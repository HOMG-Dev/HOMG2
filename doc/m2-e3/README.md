# Win64 单回合观战验收

2026-12-16，UE 5.8.4 Development，代码基线 `bafaf50`（PR #116）。归档包位于本地 F 盘 `m2-nav-f-drive/Artifacts/HOMG2-Win64-Dev-SharedIntel-SingleResponder/Windows/HOMG2.exe`；打包目录不提交 Git。当前代码在营内共享实时敌情，由协调器优先给不同可见威胁各分配一名射手；射手仍须有自己的清晰枪线，其他队员根据共享敌位找掩体和射击位置。

## 独立观战清单

请体验者观看本次 2026-12-16 重新录制的 [1337](../m2-e0/evidence/m2-e0-full-battle-seed-1337.mp4) 与 [1338](../m2-e0/evidence/m2-e0-full-battle-seed-1338.mp4)。两段均由当前 PR 源码生成的 Win64 包运行，完整跑满 1900 个固定步。请特别查看交火线后方单位是否依据共享敌情移动/提供火力、遭遇侧翼接触时是否有队伍响应，以及是否能从画面辨认掩体、交替掩护和撤退重组。遥测中的 Disengage 决策只用于定位观察时段，不能替代画面验收。

本地检出仓库后，用浏览器打开 [观战页](viewer.html)，可切换录像、放大中央、慢放并为每项观察插入种子和时间点。也可以在仓库根目录运行 `python doc/m2-e3/bundle_viewer.py` 生成含两段录像的单文件 `game/Saved/HOMG2-Review-84.html`。页面不保存或自动提交记录，请在关闭前复制。录像为 1440×956、10 FPS、94.9 秒；每两模拟步捕获一张正常呈现帧，step 2–1898 共 949 张。没有插值或合成单位位置。

请在 #84 记录体验日期、版本或录像种子、时间点、画面区域和实际看到的动作。如果看不出某种行为，请填“未观察到”，并说明原因。自动化行为记录不能代替这份反馈。

| 需要辨认的事件 | 种子和时间点 | 画面中的依据 |
|---|---|---|
| 借掩体 | 待独立体验者填写 | |
| 交替覆盖 | 待独立体验者填写 | |
| 撤退和重组 | 1337，遥测窗口 22.3–34.6 秒；1338，15.3–21.5 秒（请核对画面是否真能看出集体撤退/重组） | |

## 重新录制（2026-12-16，营级共享敌情）

旧版录像收到单位显隐/CONTACT 闪烁反馈后，M2 单回合已关闭 LOS 观战权限投影。本次在此基础上加入同营实时视野合并、目标响应分配和个人枪线约束，再重建 Win64 Development 归档包。

| 种子 | 固定步 | PNG 捕获 | 行为遥测摘要 | 完整视频 |
|---|---:|---:|---|---|
| 1337 | 1900 | 949 | 326 发；30 条伤害事件；遥测有 222 步 Disengage、涉及 4 人、峰值同时 3 人 | [seed 1337](../m2-e0/evidence/m2-e0-full-battle-seed-1337.mp4) |
| 1338 | 1900 | 949 | 244 发；19 条伤害事件；遥测有 87 步 Disengage、涉及 8 人、峰值同时 3 人 | [seed 1338](../m2-e0/evidence/m2-e0-full-battle-seed-1338.mp4) |

两段均来自上述本地 Win64 Development 归档包，在可见窗口运行；每局都由单回合 smoke 走完完整生命周期，并以自然超时平局在 1900 固定步结算。固定步 overloads=0、dropped=0。战斗帧采集每两步一帧，视频没有插值。逐步战斗记录保存在本地归档包 `Saved/M2E0Evidence/Seed_<seed>/Run_<run>_Step_1900/`。

1337 帧间隔样本 12312，平均 7.715 ms、中位 6.256 ms、P95 17.714 ms、P99 20.559 ms、最大 31.162 ms。1338 样本 12369，平均 7.679 ms、中位 6.246 ms、P95 17.672 ms、P99 20.043 ms、最大 31.903 ms。结果是在当前 Windows 11、Ryzen 7 7800X3D、RTX 3060 Ti 机器上采集。

## 打包实测

打包命令为 UE 5.8.4 AutomationTool `BuildCookRun -project=<HOMG2.uproject> -noP4 -platform=Win64 -clientconfig=Development -build -cook -stage -pak -archive -prereqs -allmaps -nodebuginfo -utf8output -unattended -archivedirectory=<F盘归档目录>`，结果 BUILD SUCCESSFUL。使用 `-M2SingleRoundSmokeTest -M2RecordBattleFrames -M2Seed=1337` 和 `1338` 分别运行；首个一帧循环验证同时 HQ 结算及重开，录像只捕获第二个未改动的 95 秒回合。

## 已知问题

- 独立体验者尚未对本次两段新录像填写掩体、交替覆盖、撤退重组和侧翼响应的时间点及画面依据；遥测中的状态变化不能代替这项目视验收，#84 保持打开。
- 联机和单机的盆地场次曾出现不同结局，跨模式复播一致性尚未验证。双客户端同场结算一致。
- 主菜单展示四类装备目录，实际单回合使用两套共用档案。空中支援采用简化的区域工事清除效果。
- 行为与命中率标定已列入[下一阶段路线图](../m2-e0/future-roadmap.md)。
