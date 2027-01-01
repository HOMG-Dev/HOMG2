# HOMG2 维护入口

从仓库根目录工作。当前主场景是 UE 5.8 的「雪渡」单机 8 对 8 歼灭战，已在 5.8.4 验证。打开 [game/HOMG2.uproject](game/HOMG2.uproject)，进入 `L_Snowford`，点编辑器「播放」后先部署，再点界面右下角「开始游戏」。战前可调整两队，战中只指挥蓝方。

先看 [文档索引](doc/README.md)，按任务进入 [战斗架构](doc/CombatSystemArchitecture.md)、[指令与单发 RPG](doc/PlayerOrders.md)、[地表与建筑破坏](doc/Destruction.md) 或 [编译与回归](doc/Testing.md)。地图制作、镜头、按键和专项参数集中在 [雪渡手册](game/Scripts/Snowford/README.md)。

## 按需求找代码

| 任务 | 从这里开始 |
| --- | --- |
| 默认关卡与启动 | [DefaultEngine.ini](game/Config/DefaultEngine.ini) 的 `EditorStartupMap` 和 `GameDefaultMap`。雪渡关卡覆盖全局菜单模式，实际入口为 [SnowfordMode.cpp](game/Source/HOMG2/Snowford/SnowfordMode.cpp)。打包地图清单在 [DefaultGame.ini](game/Config/DefaultGame.ini) |
| 单兵决策、感知、多班协同、车辆与姿态 | [AI 说明](doc/TacticalAI.md) 及 [AI](game/Source/HOMG2/AI/) 目录。普通枪弹与压制见 [CombatFire.cpp](game/Source/HOMG2/Combat/CombatFire.cpp) |
| 兵种、状态、指挥、战斗时钟 | [Combat](game/Source/HOMG2/Combat/) 中的 `CombatTypes.h`、`CombatOrdnance.h`、`CombatBattle.cpp`。共用规则留在这里 |
| 寻路、掩体、救援、运动与角色 | `CombatMovement.cpp`、[小队任务](game/Source/HOMG2/AI/SquadCommand.cpp)、`CombatRescue.cpp`、`CombatInfantry.cpp`、`CombatRifleAnimation.cpp`。地图查询接口在 `CombatRouteProvider.h` |
| 战前拖放、框选、目标圈、行动栏、观察相机 | [Snowford](game/Source/HOMG2/Snowford/) 中的 `SnowfordDeployment*`、`SnowfordOrders*`、`SnowfordOrderHUD.cpp`、`SnowfordHUD.cpp`、`SnowfordCamera.h`。规则端查 `CombatDeployment.cpp`、`CombatOrders.cpp`、`CombatRocketOrders.cpp` |
| 场景摆放、碰撞、道路与建筑 | `SnowfordBattle.cpp` 和 `SnowfordRoutes.cpp`。关卡及资产在 [Content/Maps/Snowford](game/Content/Maps/Snowford/)，地图制作入口在 [Scripts/Snowford](game/Scripts/Snowford/) 与 [SnowfordEditor](game/Source/SnowfordEditor/) |
| 弹体、爆炸、声音与破坏 | `CombatOrdnance.cpp`、`CombatProjectile.cpp`、`CombatEffectsComponent.cpp`、`CombatAcoustics.cpp`、`CombatGround.cpp`、`CombatDestruction.cpp` 及同目录的 `.inl`。体积烟查 [HOMG2Volumes](game/Source/HOMG2Volumes/) 和 [ImpactGas.usf](game/Shaders/Combat/ImpactGas.usf) |
| 人物、武器、UI 与特效资源 | [Characters](game/Content/Characters/)、[Weapons](game/Content/Weapons/)、[Combat/UI](game/Content/Combat/UI/)、[Combat/Support](game/Content/Combat/Support/)。素材和导入工具在 [Scripts/Combat](game/Scripts/Combat/) |
| 菜单、旧战场、联机和 Mass | [M1](game/Source/HOMG2/M1/)、[M2](game/Source/HOMG2/M2/)、[Framework](game/Source/HOMG2/Framework/) 是另一条运行路径。见 [框架指南](doc/框架/README.md)、[Field 工具](game/Scripts/Field/README.md)。[M2AI](game/Scripts/M2AI/) 是 Python 原型，`Variant_Strategy` 和 `Variant_TwinStick` 是模板代码 |

## 修改与验证

1. 先看 `git status --short` 和相关差异，保留其他人的未提交工作。用 `rg -n '符号名' game/Source game/Scripts doc` 追踪入口、调用和测试。UE 的 `/Game/` 对应 `game/Content/`。
2. 改默认玩法先查 `Combat` 与 `Snowford`。保持逻辑和展示分开，HUD 只预览并提交意图。人物编号通过 `FCombatRoster` 映射，追加的两名重装兵没有连续编在各自阵营后面。
3. 改 C++ 后优先构建 `HOMG2Editor Win64 Development` 并跑相关 PIE。游戏构建目标为 `HOMG2`。按 [验证手册](doc/Testing.md) 核对测试结果行和失败数。只看进程退出码会漏掉错误。
4. 正常游玩直接使用已入库的 `Content`。全量 `SnowfordBuild` 会重写地图和生成资产。仅变更玩法时无需重建地图。几何修改按 [破坏手册](doc/Destruction.md) 选择性重烘焙。
5. 日志、截图和生成中间件在 `game/Saved/`，本机预览在 `artifacts/`。`Binaries/`、`Intermediate/` 和派生缓存可重新生成。不要让运行时代码依赖本机证据目录。
6. 玩法或测试入口变动时一并更新相关手册及链接。历史里程碑请查 Git 历史和 GitHub issues。查库、框架、SDK、API、CLI 或云服务的当前文档时，先用 Context7 的 `resolve-library-id` 选库，再用 `query-docs` 查询具体问题。项目业务逻辑直接查源码。公式使用 LaTeX。
