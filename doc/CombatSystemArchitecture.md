# 雪渡战斗系统

默认地图的战斗是单机、固定步长的 C++ 模拟。`Combat` 决定士兵能做什么，`Snowford` 提供本地图的空间查询、角色资源和本地交互。本文中的文件名均相对 [Combat](../game/Source/HOMG2/Combat/) 或 [Snowford](../game/Source/HOMG2/Snowford/)。

## 从编辑器播放到结算

1. [SnowfordMode.cpp](../game/Source/HOMG2/Snowford/SnowfordMode.cpp) 负责地图模式和本地控制器。`ASnowfordBattle::SetupMap` 注册地面、破坏配置和关卡对象，`FSnowfordRoutes` 提供碰撞、路网、室内与地标查询。关卡的大楼与广场用于位置标记和区域行动。
2. `CombatDeployment.cpp` 的 `BeginDeployment` 冻结战斗时间，待机表现仍可播放。拖放会验证道路、楼层、间距和可达性。拖动预览不写入资产，取消恢复最近确认的点。`StartEncounter` 在已确认阵型上开战。退格重置当前局并回到部署，保留本次运行确认过的阵型。
3. [CombatBattle.cpp](../game/Source/HOMG2/Combat/CombatBattle.cpp) 的 `StepSimulation` 推进对局。`Present` 消费状态并驱动角色与特效。测试可跳过部分表现，画面和骨骼插槽仍需 PIE 验证。
4. `ResolveElimination` 按可战斗人数结算。任一方为零即停止，对方获胜，同步归零为平局。倒地者不计入存活战力。地标占有和时钟不触发胜利。结束时停止点射、清空指令、在途弹体和救援，末次爆炸表现可以继续消散。

| 频率 | 顺序与职责 |
| --- | --- |
| 120 Hz | `ClockHz` 固定时钟。推进弹体、安排每发射击、核对歼灭。800 发每分钟对应相邻两发相隔 9 个时钟步 |
| 60 Hz | `Destruction->Animate` 推进破坏表现 |
| 30 Hz | `TickOrdnance` 复核准备中的投掷物，更新伤势、组织度、体力和压制，执行 `Walk`、姿态与射击 |
| 5 Hz | `Sense` 感知，`Command` 分别调度双方，`Decide` 逐员决定动作。开战后首次移动更新也会执行一次 |

## 数据与决策

[CombatTypes.h](../game/Source/HOMG2/Combat/CombatTypes.h) 定义战斗状态。`FCombatFighter` 存个人生命、体力、组织度、压制、近期威胁、当前动作、路径、掩体预留、装备和玩家意图。`FCombatSquad` 持有目视和开火记录、交替掩护、撤退、救援与支援冷却。`FCombatContact` 保存观测时的位置和时间。

- `FCombatRoster` 把队伍与队内编号映射成全局 ID。UI 编号从 1 开始，`Number` 从 0 开始。蓝方 ID 为 0–6 和 14，红方为 7–13 和 15。新增兵员时用 `SoldierId`、`TeamFor` 和 `NumberFor`，同时核对出生、传感器数组、界面和日志脚本。
- 近距离目视、近期来火和交叉威胁写入 `FCombatPressure`。小队调度掩护、推进、撤退和救援。个人仍能停止行军、就近分散隐蔽、探身还击或包扎。查行动反复切换时先看 `Decide` 和 `CombatMovement.cpp`，再查 `CombatSearch.cpp` 及实际路网。
- `CombatOrders.cpp` 中的移动和区域攻击是持续意图。`CombatRocketOrders.cpp` 使用独立单次任务。切换选区不改战斗数据，出手前危险检查仍可中断。详见 [玩家指令](PlayerOrders.md)。

### 当前阵容

| 每方 | 武器及点射 | 手雷 | 烟雾弹 | RPG |
| --- | --- | --- | --- | --- |
| 1、2、3、5、6、7 号步兵 | 步枪，3–5 发 | 4 | 2 | 0 |
| 4、8 号重装 | 轻机枪，6–9 发 | 4 | 3 | 8 |

[CombatOrdnance.h](../game/Source/HOMG2/Combat/CombatOrdnance.h) 中的 `FCombatLoadout::For` 生成个人初始库存。`PlanSupport`、`TryRocketAttack` 和 `TickOrdnance` 决定准备与实际扣弹。自主支援根据近期情报、危险程度和余量选择，允许整局保留道具。手雷和烟雾弹使用重力、碰撞、反弹及引信，RPG 使用直线扫掠和首次接触。弹体实现在 `CombatProjectile.cpp`。

## 角色和救援

`DownFighter` 清理指令和准备动作，记录倒地时间。仍有可战斗队友时，`CombatRescue.cpp` 选择施救者和安全掩体，接近伤员、拖拽、放下、复核双方遮挡，再完成急救。**60 秒窗口包含接近、转移和治疗**。被打断会松手并释放任务，超过期限仍未获救则阵亡。自行包扎使用独立动作。救援不会补充消耗品。

`ACombatInfantry` 管理 UE Manny、布娃娃、`spine_03` 拖拽锚点和恢复。`CombatRifleAnimation.cpp` 管理持枪和方向步态，按位移驱动步态，结合脚部固定减轻滑步。`SnowfordInfantry.cpp` 指定本地图的枪声和枪口资源。换骨架要同时核对物理资产、手部、枪口和拖拽锚点。

## 视线、地形与表现

- `FCombatRouteProvider` 是地图接口。`FSnowfordRoutes` 以实际碰撞采样可行走图、遮挡和掩体，使用 A* 寻路。场景覆盖约 2 km × 2 km，现有战斗路网集中在村镇。改变室内剖视只影响显示与鼠标选点，射击仍会撞墙。
- `Detonate` 先按现有遮挡处理伤害和压制，再由 `DamageSurroundings` 触发破坏并通知地图刷新路线、掩体与救援。详见 [破坏与动态掩体](Destruction.md)。
- 战术烟雾弹经 `Obscuration` 和 `VisibleLine` 降低穿烟精度并阻断新目视，允许用近期情报继续压制。表现层的火箭尾迹、爆炸黑烟和扬尘不提供同样的遮蔽。`CombatEffectsComponent.cpp` 负责尾迹和战术烟幕。`CombatBlastSheet.cpp`、`CombatBlastVolume.cpp` 和 `CombatEjecta.cpp` 按命中时间驱动爆炸序列、发光和余烟。`CombatAcoustics.cpp` 按实际听者位置调整远近声音。
- 其他地图复用时实现 `FCombatRouteProvider`，注册出生、地标与破坏材质，适配角色资源和输入。将地图坐标和资产名留在地图层。旧菜单的 `UFieldMatchSession`、Mass 快照与 M2 网络结算仍自成路径，见 [框架](框架/README.md)。

验证入口见 [编译与回归](Testing.md)。
