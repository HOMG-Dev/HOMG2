# HOMG2 战斗系统代码归属

## 名字的含义

`Snowford` 是当前地图的名字。它的代码负责这张地图的路线、道路、建筑内部、掩体采样、战斗出生点、目标点、地图角色资源和观察界面。

`Combat` 是跨地图复用的战斗代码。救援状态机、伤员状态、战斗状态、步兵物理倒地和拖拽都归这一层。

早期原型使用过 `VillageBattle` 这个名字。它已从当前运行代码中移除。场景内容里仍可能出现 `Village`，例如村庄道路标识或场景层级 `05 Village`，这些描述地图内容，不代表系统依赖这个原型。

## 目录约定

```text
Combat/
  CombatTypes.h              战斗状态、班组状态、救援任务数据
  CombatBattle.h/.cpp        通用战斗模拟和决策
  CombatInfantry.h/.cpp      通用步兵表现、布娃娃、拖拽物理
  CombatRescue.cpp           搜索救援者、转移伤员、掩体急救
  CombatRifleAnimation.*     共用步枪动画混合
  CombatRouteProvider.h      地图必须提供的路线和空间查询接口

Snowford/
  SnowfordBattle.*           Snowford 战斗场景适配器
  SnowfordRoutes.*           这张地图的道路、掩体、室内和目标点实现
  SnowfordInfantry.*         这张地图专用的枪声和枪口效果
  SnowfordHUD.*              这张地图专用的观察界面
  SnowfordRescueTest.cpp     依赖 Snowford 道路坐标的救援场景夹具
```

## 地图如何复用救援和布娃娃

`ACombatBattleSimulation` 调用 `FCombatRouteProvider` 查询当前位置是否可走、是否在道路上、是否有掩体、路线在哪里以及目标点在哪里。Snowford 通过 `FSnowfordRoutes` 提供这些答案。

救援系统只使用这些查询决定伤员能否拖到安全地点，以及施救者和伤员是否都位于掩体后。新地图提供自己的 `FCombatRouteProvider` 实现和战斗场景适配器，就能复用同一套救援决策和拖拽流程。

布娃娃启动、停止、物理拖拽和动画恢复都在 `ACombatInfantry`。Snowford 的步兵只添加地图专用音效和特效资源。

当前共用步兵使用 UE Manny 骨架及其 `spine_03` 拖拽锚点。换成不同骨架时，还需为该骨架配置物理资产和拖拽锚点，救援状态机本身不需要复制。

## 与 M1 状态框架的边界

项目里的 M1 指挥界面使用 `UUnitModel` 和 `UFieldMatchSession` 管理单位健康快照。那条路径目前没有供布娃娃和拖拽使用的实体士兵，所以这次没有把 M1 数据层改成战斗模拟器的角色数据。当前共用层可供其他 3D 战斗地图继承使用。以后若 M1 也需要现场救援表现，应给 M1 的单位模型增加到 `FCombatFighter` 和实体角色的适配，再调用同一套救援和物理表现。

## 验证范围

[雪渡复测说明](../game/Scripts/Snowford/README.md#复测)列出了 UE 5.8 下的测试命令。使用 `-CombatPhysics` 进行 12 局对战，并分别检查室内寻敌、墙体遮挡、伤员拖离道路后急救、施救者倒地后松手、重开时物理重置和观战相机。阴影队列测试使用实际渲染。

此次接入的是雪渡 7 对 7 单机争夺战。原有 M2 Mass 模拟、网络同步和结算仍沿用各自的实现。
