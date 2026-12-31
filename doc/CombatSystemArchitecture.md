# 雪渡战斗系统

默认地图的战斗是单机、固定步长的 C++ 模拟。[战术 AI](TacticalAI.md) 负责感知、分组协同、单兵决策与车辆支援。`Combat` 决定士兵能做什么，`Snowford` 提供本地图的空间查询、角色资源和本地交互。本文中的文件名均相对 [Combat](../game/Source/HOMG2/Combat/) 或 [Snowford](../game/Source/HOMG2/Snowford/)。

## 从编辑器播放到结算

1. [SnowfordMode.cpp](../game/Source/HOMG2/Snowford/SnowfordMode.cpp) 负责地图模式和本地控制器。`ASnowfordBattle::SetupMap` 注册地面、破坏配置和关卡对象，`FSnowfordRoutes` 提供碰撞、路网、室内与地标查询。关卡的大楼与广场用于位置标记和区域行动。
2. `CombatDeployment.cpp` 的 `BeginDeployment` 冻结战斗时间，待机表现仍可播放。自动出生和拖放都排除步兵的道路站位，拖放还验证楼层、间距和可达性。拖动预览不写入资产，取消恢复最近确认的点。`StartEncounter` 在已确认阵型上开战。退格重置当前局并回到部署，保留本次运行确认过的阵型。 默认部署优先使用相邻且连通的掩体。
   移动时由 [CoverRoute.cpp](../game/Source/HOMG2/AI/CoverRoute.cpp) 预订下一处实际掩体，[Exposure.cpp](../game/Source/HOMG2/AI/Exposure.cpp) 检查折线沿途的威胁视线与真实烟幕，[RoadCrossing.cpp](../game/Source/HOMG2/AI/RoadCrossing.cpp) 执行连续穿越。玩家长期命令与当前行进段独立保存。[通用行为和参数](TacticalAI.md#掩体间移动与烟幕) 适用于所有地图。
3. [CombatBattle.cpp](../game/Source/HOMG2/Combat/CombatBattle.cpp) 的 `StepSimulation` 推进对局。`Present` 消费状态并驱动角色与特效。测试可跳过部分表现，画面和骨骼插槽仍需 PIE 验证。
4. `ResolveElimination` 按可战斗人数结算。任一方为零即停止，对方获胜，同步归零为平局。倒地者不计入存活战力。地标占有和时钟不触发胜利。结束时停止点射、清空指令、在途弹体和救援，末次爆炸表现可以继续消散。

| 频率 | 顺序与职责 |
| --- | --- |
| 120 Hz | `ClockHz` 固定时钟。推进弹体、安排每发射击、核对歼灭。按武器的发射时间累计，步枪间隔 0.115 秒，机枪间隔 0.075 秒 |
| 60 Hz | `Destruction->Animate` 推进破坏表现 |
| 30 Hz | `TickOrdnance` 复核准备中的投掷物，更新伤势、组织度、体力和压制，执行 `Walk`、姿态与射击 |
| 30 Hz 内按需 | 临近手雷、感知、个人决策和车辆。感知按交火状态调整间隔，紧急反应单独检查 |
| 默认 5 Hz | `CoordinateForces` 更新编组、任务、协同、救援和投掷需求。开战第一次移动更新也会执行 |

## 数据与决策

详细说明和 12 对 12 演示入口见[战术 AI](TacticalAI.md)。

- `FCombatWorldState::Roster` 保存每个人的阵营、所属小队、阵营内编号和队内编号。默认雪渡沿用蓝方 0–6 与 14、红方 7–13 与 15。新场景应从实际名单读取，不要从编号推导阵营。每个小队有自己的情报、救援和支援冷却。
- [Intelligence.cpp](../game/Source/HOMG2/AI/Intelligence.cpp) 产生目视、听觉、来火和无线电报告。[SquadCommand.cpp](../game/Source/HOMG2/AI/SquadCommand.cpp) 更新持续任务和个人分工。[SoldierBrain.cpp](../game/Source/HOMG2/AI/SoldierBrain.cpp) 处理任务中断、个人战斗和恢复。[CoverCombat.cpp](../game/Source/HOMG2/AI/CoverCombat.cpp) 负责选点和探身。
- [CombatFire.cpp](../game/Source/HOMG2/Combat/CombatFire.cpp) 根据姿势、散布、人体和首个障碍结算普通枪弹。近失影响射线段旁的多名敌兵。烟幕和掩体后的伸枪射击分别判断。
- [CombatOrders.cpp](../game/Source/HOMG2/Combat/CombatOrders.cpp) 中的移动和区域攻击是持续意图。指定 RPG 保留独立的单次任务。见[玩家指令](PlayerOrders.md)。

### 当前阵容

| 每方 | 武器及点射 | 手雷 | 烟雾弹 | RPG |
| --- | --- | --- | --- | --- |
| 1、2、3、5、6、7 号步兵 | 步枪，3–5 发 | 4 | 2 | 0 |
| 4、8 号重装 | 轻机枪，9–16 发 | 4 | 3 | 8 |

[CombatOrdnance.h](../game/Source/HOMG2/Combat/CombatOrdnance.h) 中的 `FCombatLoadout::FromSpec` 生成个人初始库存。`PlanSupport`、`TryRocketAttack` 和 `TickOrdnance` 决定准备与实际扣弹。自主支援根据近期情报、危险程度和余量选择，允许整局保留道具。手雷和烟雾弹使用重力、碰撞、反弹及引信，RPG 使用直线扫掠和首次接触。弹体实现在 `CombatProjectile.cpp`。

## 角色和救援

倒地时清理指令和准备动作，记录倒地次数与时刻。首次倒地默认有 104 秒完成接近、必要的拖行和急救。可安全接触时就地救治，遇阻时优先恢复当前任务。正常治疗需要 11.5 秒有效时间，医疗兵用时乘 0.52。救援不会补充消耗品。后续倒地、特殊中止和换点规则见[通用战术 AI](TacticalAI.md#地图与行动)。

`ACombatInfantry` 管理 UE Manny、布娃娃、`spine_03` 拖拽锚点和恢复。`CombatRifleAnimation.cpp` 管理持枪和方向步态，按位移驱动步态，结合脚部固定减轻滑步。`SnowfordInfantry.cpp` 指定本地图的枪声和枪口资源。换骨架要同时核对物理资产、手部、枪口和拖拽锚点。

## 视线、地形与表现

- `FCombatRouteProvider` 是地图接口。`FSnowfordRoutes` 以实际碰撞采样可行走图、遮挡和掩体，使用 A* 寻路。场景覆盖约 2 km × 2 km，现有战斗路网集中在村镇。改变室内剖视只影响显示与鼠标选点，射击仍会撞墙。
- `Detonate` 先按现有遮挡处理伤害和压制，再由 `DamageSurroundings` 触发破坏并通知地图刷新路线、掩体与救援。详见 [破坏与动态掩体](Destruction.md)。
- 战术烟雾弹经 `Obscuration` 和 `VisibleLine` 降低穿烟精度并阻断新目视，允许用近期情报继续压制。表现层的火箭尾迹、爆炸黑烟和扬尘不提供同样的遮蔽。`CombatEffectsComponent.cpp` 负责尾迹和战术烟幕。`CombatBlastSheet.cpp`、`CombatBlastVolume.cpp` 和 `CombatEjecta.cpp` 按命中时间驱动爆炸序列、发光和余烟。`CombatAcoustics.cpp` 按实际听者位置调整远近声音。
- 其他地图复用时实现 `FCombatRouteProvider`，注册出生、地标与破坏材质，适配角色资源和输入。将地图坐标和资产名留在地图层。旧菜单的 `UFieldMatchSession`、Mass 快照与 M2 网络结算仍自成路径，见 [框架](框架/README.md)。

验证入口见 [编译与回归](Testing.md)。
