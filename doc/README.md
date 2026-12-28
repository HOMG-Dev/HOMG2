# HOMG2 文档索引

先确定正在运行哪张图。默认的 `/Game/Maps/Snowford/L_Snowford` 使用 `ASnowfordBattle`。菜单里的 Field 和 Basin 走 M1/M2 及 Mass 路径。两套模拟有不同的角色、时钟与结算条件。

## 默认地图「雪渡」

[GitHub #121](https://github.com/HOMG-Dev/HOMG2/issues/121) 记录了重装兵单发指定打击的操作、验收结果和本轮文档调整。

| 想解决的问题 | 先读 | 直接看实现 |
| --- | --- | --- |
| 第一次打开、部署、开始游戏、镜头按键 | [雪渡操作手册](../game/Scripts/Snowford/README.md) | [SnowfordMode.cpp](../game/Source/HOMG2/Snowford/SnowfordMode.cpp) |
| 雪渡自动观战、交火关系和镜头复盘 | [部署与复测](snowford-staging/07-部署与实测.md) · [实际试映、长局与对照](snowford-staging/08-试映记录.md) · [启动和检查](../game/Scripts/Snowford/README.md#自动观战导演) · [摄影 v1 基线](雪渡镇自动导演摄影系统设计案.md)与[参数](snowford-lens/director-design-v1.json) | [摄影入口](../game/Source/HOMG2/Snowford/SnowfordPhotography.cpp) · [关系判断](../game/Source/HOMG2/Snowford/SnowfordStageFacts.cpp) · [选镜](../game/Source/HOMG2/Snowford/SnowfordPhotographyEdit.cpp) · [运镜](../game/Source/HOMG2/Snowford/SnowfordStageEntry.cpp) |
| 雪渡导演研究与调度设计 | [总案与阅读顺序](snowford-staging/README.md) · [镜内调度](snowford-staging/04-镜内调度.md) · [整场台本](snowford-staging/05-整场导演台本.md) · [工程与验收](snowford-staging/06-工程与验收.md) | [动态分镜试映室](snowford-staging/rehearsal.html) · [历史实战复盘](snowford-staging/01-实战复盘.md) · [逐帧审片](../game/Scripts/Snowford/staging_audit.py) |
| 摄影依据与旧版对照 | [高级运镜与取景研究](雪渡镇高级运镜与取景研究.md) · [原导演设计与实现](雪渡镇自动导演设计框架.md) | [控制权与策略分派](../game/Source/HOMG2/Snowford/SnowfordDirector.cpp) · [几何、节奏和参数](../game/Source/HOMG2/Snowford/SnowfordLens.h) |
| AI 在哪里判断开火、隐蔽、撤退、救援或胜负 | [通用战斗与地图边界](CombatSystemArchitecture.md) | [CombatBattle.cpp](../game/Source/HOMG2/Combat/CombatBattle.cpp) |
| 枪口白烟、曳光、雪粉和硬表面弹着 | [表现与材质](../game/Scripts/Snowford/README.md#枪口曳光与弹着) · [实机检查](Testing.md#枪口和弹着实机检查) | [CombatGunEffects.cpp](../game/Source/HOMG2/Combat/CombatGunEffects.cpp) · [SmallArms.ush](../game/Shaders/Combat/SmallArms.ush) |
| 如何框选、改变移动或攻击意图、指定一发 RPG | [玩家指令](PlayerOrders.md) | [输入](../game/Source/HOMG2/Snowford/SnowfordOrders.cpp) · [指定打击](../game/Source/HOMG2/Combat/CombatRocketOrders.cpp) |
| 受压或遇到友军时为何等待、怎样区分自主与指定开火 | [单次任务生命周期](PlayerOrders.md#一次指定打击的生命周期) | [支援决策与出手](../game/Source/HOMG2/Combat/CombatOrdnance.cpp) |
| 跑步滑步、持枪、包扎、拖救与物理倒地 | [角色和救援](CombatSystemArchitecture.md#角色和救援) | [步兵表现](../game/Source/HOMG2/Combat/CombatInfantry.cpp) · [救援](../game/Source/HOMG2/Combat/CombatRescue.cpp) |
| 抛物、烟幕、爆炸烟尘、音效和远近听感 | [投掷物手册](../game/Scripts/Snowford/README.md#投掷物烟幕与重装兵) · [战斗声音](../game/Scripts/Snowford/README.md#战斗声音) | [表现组件](../game/Source/HOMG2/Combat/CombatEffectsComponent.cpp) · [混音](../game/Source/HOMG2/Combat/CombatAcoustics.cpp) |
| 循环查看爆炸、固定随机种子或复用蓝图 | [独立爆炸资产](../game/Scripts/Snowford/README.md#独立爆炸资产) · [验收与录制](Testing.md#独立爆炸资产) | [蓝图](../game/Content/Combat/FX/BP_ProceduralExplosion.uasset) · [预览关卡](../game/Content/Combat/FX/L_SnowfordExplosionPreview.umap) · [播放 Actor](../game/Source/HOMG2/Combat/CombatExplosion.cpp) |
| 调整爆炸序列、余烬和烟团 | [爆炸烟尘](../game/Scripts/Snowford/README.md#爆炸烟尘) · [雪渡地面命中](Testing.md#雪渡地面命中) · [本机爆炸序列](Testing.md#本机爆炸序列) | [序列与烟幕](../game/Source/HOMG2/Combat/CombatBlastSheet.cpp) · [材质](../game/Shaders/Combat/BlastSheet.ush) · [烟尘和碎块](../game/Source/HOMG2/Combat/CombatEjecta.cpp) · [播放与灯光](../game/Source/HOMG2/Combat/CombatBlastVolume.cpp) · [余烟材质](../game/Shaders/Combat/BlastPuff.ush) |
| 调整虚拟阴影和 Lumen 显存 | [阴影与光照显存复测](Testing.md#阴影与光照显存复测) · [投影策略](../game/Scripts/Snowford/README.md#虚拟阴影贴图) | [项目画质分档](../game/Config/DefaultScalability.ini) |
| 试用高帧率模式、定位 GPU 满载或检查 Nanite 几何缓存 | [本局画质切换](../game/Scripts/Snowford/README.md#本局画质切换) · [几何缓存与实战帧率](Testing.md#几何缓存与实战帧率) | [渲染参数](../game/Config/DefaultScalability.ini) · [对照检查](../game/Scripts/Snowford/check_render.py) |
| 雪渡默认补光、房屋采光与倒塌后光照 | [混合光照](../game/Scripts/Snowford/README.md#混合光照) · [复测](Testing.md#混合光照与破坏复测) | [楼层预计算](../game/Scripts/Snowford/bake_indirect.py) · [房屋状态](../game/Source/HOMG2/Snowford/SnowfordLighting.cpp) · [着色器](../game/Shaders/Snowford/Indirect.usf) |
| 核对爆炸时序与并发开销 | [GPU 与显存](Testing.md#gpu-与显存) · [自动化检查](Testing.md#自动化检查) | [预览测试](../game/Source/HOMG2/Snowford/SnowfordExplosionPreviewPIETest.cpp) · [本地素材准备](../game/Scripts/Combat/prepare_blast_sheets.py) |
| 道路炸坑、碎砖、房屋倒塌、树干掩体和路线更新 | [破坏与动态掩体](Destruction.md) | [破坏组件](../game/Source/HOMG2/Combat/CombatDestruction.cpp) · [路线更新](../game/Source/HOMG2/Snowford/SnowfordRoutes.cpp) |
| 改道路、楼层、植被、冬季光照或来源授权 | [场景编辑](../game/Scripts/Snowford/README.md#编辑) · [素材出处](../game/Scripts/Snowford/SCANS.md) | [地图生成器](../game/Scripts/Snowford/) · [编辑器导入](../game/Source/SnowfordEditor/SnowfordBuildCommandlet.cpp) |
| 编译、跑 PIE、无画面对战、保存截图、查断言 | [编译与回归](Testing.md) | [日志检查器](../game/Scripts/Snowford/check_battle.py) |

## 其他运行路径和设计资料

- [根目录维护指南](../AGENTS.md) 给出完整工程的目录分工和检索方法。
- [框架概览](框架/README.md) 与 [开发指南](框架/开发指南.md) 介绍 Mass 单位、授权快照和展示。旧战场的打包、联机与回放工具见 [Field 工具](../game/Scripts/Field/README.md)。
- [游戏策划案](游戏策划案.md)（[PDF](游戏策划案.pdf)）和 [决策 Board](决策%20Board.md)（[PDF](决策%20Board.pdf)）记录设计目标。具体按键、阵容与胜利条件以对应场景实现为准。
- [双兵种研究](Defilade_AI_研究与双兵种原型.md) 和 [谷地交锋 18 对 18](谷地交锋-18对18.md) 配合 [M2AI 原型](../game/Scripts/M2AI/) 阅读。默认地图使用 C++ 模拟。
- 历史里程碑及原始验证材料可从 [清理前的文档树](https://github.com/HOMG-Dev/HOMG2/tree/ec261f1a47dc4cda212e3a1f1da99986c7a61384/doc) 或 `git log -- doc` 查找。维护记录见 [GitHub issues](https://github.com/HOMG-Dev/HOMG2/issues)。
