# 雪渡玩家指令与单发 RPG

同一次框选下令的队员将按所属小队组成[持续任务组](TacticalAI.md)。改派部分队员只改变受令者的归属，其他人继续执行原指令。在多人指挥的配置中，本地界面只操作蓝方零号指挥席的可战斗人员。


## 操作

开战后，左键点模型或头顶标签选择蓝方士兵，按住左键拖框可多选。Shift 点选切换单人，Shift 框选追加。Ctrl 点选蓝方士兵选择其可指挥的整支小队，Ctrl + Shift 点选另一队成员可以追加整队。按住左 Alt 查看小队、队长、分工和库存。点击空地清空选择，队员继续执行已确认的任务。未选中的红方和蓝方照常模拟。

| 操作 | 结果 |
| --- | --- |
| 右键地面，或 M 再左键 | 向可达落点谨慎移动。选中多人时分配不同站位 |
| 右键敌人、楼或场，或 X 再左键 | 清理指定区域后就地警戒。普通区域半径 15 米，地标使用实际范围。敌人移动时目标仍留在下令时的位置 |
| 选蓝方 4 号或 8 号重装 → 发射 RPG → 左键点地面或建筑墙面 | 对点击处下达一次打击。可选高层外墙，保留点击高度，无需目标单位 |
| 在选点期间单击右键 | 放弃本次选点。已下达的任务保留 |
| 取消打击 | 仅撤销所选队员未发射的指定打击，原移动或攻击继续。已发射的弹体不会被召回 |
| 自主或 V | 选中队员的普通指令与待发指定打击一并撤销 |
| 退格 | 清空战斗状态，恢复初始库存，回到部署 |

普通步兵单选时没有 RPG 按钮。混选会显示所选重装的合计剩余量。可用弹为零时按钮变灰。一次选点只交给一名重装兵，优先选能安全出手、冷却较短且条件合适的人。已经有人接单的选区显示取消操作。需要分别指挥两人时，单选每人各指定一次。再框选两人会显示「全部取消」，只影响选中人的指定打击。

## 怎样读范围和提示

- 青绿色区域按选中重装兵的当前位置估算通畅射界。白色内圈表示最短射程。游戏设定为水平距离 24.5 至 320 米，含两端。地形和墙体会截断预览。
- 白色双环贴合选中的表面。点地面时，琥珀色虚圈表示以这里为爆心的 10 米伤害半径。点墙面时，双环转到墙上，中心用琥珀色短线对准，底部提示显示「墙面」和水平距离。确认后只给接单者显示琥珀色流动虚线。发射后恢复原移动或攻击指示。
- 范围预览用每人 240 条扫掠近似，间隔 0.24 秒或移动超过 65 厘米时更新，投影随相机每帧变化。狭窄门缝、掩体边缘和移动友军附近，以鼠标处的实时校验为准。红叉和提示表示不可提交，仍可继续选点。
- 任务接收后若显示「射线受阻」「等待友军离开」「优先救援」等提示，士兵会继续作战并等待。没有强制超时，也不会专门跑向爆点。若已移动到长期无法开火的位置，可取消后重新指定。

## 指定墙面与精度

压低镜头，把鼠标放在朝向重装兵的一侧实墙上。瞄准窗口时，取鼠标射线实际碰到的表面。若楼前有障碍、目标在房屋背面或友军进入危险范围，按底部提示调整。墙皮被剥掉后，剩余墙芯仍能被指定。等待期间指定处被打穿或楼房倒塌，任务取消并保留弹药。

| 发射方式 | 10 米内 | 20 米内 | 50 米内 |
| --- | --- | --- | --- |
| 玩家指定地面或墙面 | 约 50% | 约 90% | — |
| 士兵自主支援 | — | 约 50% | 约 90% |

比例均为累计值，误差从原始瞄准点量至弹体首次实际碰撞点，按水平距离统计。玩家指定时，`FCombatThrow::DesignatedRadius` 独立采样。派单时锁定随机种子，准备被打断后保留同一散布半径。瞄准墙面时优先沿立面偏移，保留选中的楼层。若偏出墙边或遇到窗洞，可能落在附近其他可见表面。发射后仍会被移动人员或变化的地形截住。单次打击不保证命中同一块砖。

## 一次指定打击的生命周期

1. **选点**　[SnowfordOrders.cpp](../game/Source/HOMG2/Snowford/SnowfordOrders.cpp) 将临时工具保存到 `FSnowfordOrderInput::Tool`。`TargetRocket` 使用 `TraceCommandSurface` 取鼠标下第一处可见碰撞表面，跳过移动指令的路网吸附和单位标签快捷定位。左键确认前只调用 `CheckRocketStrike`。
2. **派单**　[CombatRocketOrders.cpp](../game/Source/HOMG2/Combat/CombatRocketOrders.cpp) 的 `IssueRocketStrike` 重新验证队伍、战斗阶段、状态、库存、表面、射程、遮挡和友军安全。世界坐标存入接单者的 `FCombatFighter::Strike.Target`，`WallNormal` 为墙面法线，地面使用零向量。`FCombatOrder` 仍保存移动或攻击。多选重复提交不会把同一任务分给第二个人。
3. **等待**　[CombatOrdnance.cpp](../game/Source/HOMG2/Combat/CombatOrdnance.cpp) 的 `PlanSupport` 和 `TryRocketAttack` 都能调用 `TryPlayerStrike`。先核对小队支援名额、区域重复预约、冷却及 `RocketPositionSafe`。近身威胁、交叉火力、撤退、救援、包扎或强压制优先。可以利用已有掩体或探身机会，无局部威胁时也可原地短暂停步。等待期间该士兵不会新选另一个自主 RPG 目标。
4. **准备**　`PrepareThrow` 使用 `ECombatRequest::PlayerStrike` 和 `Beneficiary=INDEX_NONE`，原始指定点存在 `RocketAim`，散布后的物理瞄准位置存在 `End`。`PlanDesignatedRocket` 负责玩家指定弹的射线，`PlanAutomaticThrow` 负责自主支援。两条路径共用碰撞预测和库存结算。准备不扣弹。若先前已有自主 RPG 在准备，`AvailableRockets` 预留那一枚。已有的自主发射不会完成新任务。玩家可以指定最后一枚尚未预留的火箭弹。
5. **出手**　`TickOrdnance` 中断危险的准备动作。准备和出手前都通过 `RefreshStrikeLane` 检查指定点是否仍存在。出手时以实际角色发射位置复核目标、飞行路径、预计碰撞点、友军与救援点。被打断可保留原坐标重新判断。只有 `Spend` 成功并调用 `ReleaseProjectile` 才记录 `LastLaunch` 并立即清空目标。成功条件是发射一次，偏离或被墙拦截都不会触发补射。
6. **收尾**　倒地、交还自主、回合结束和重新部署会清理未完成的打击。重新选择、换镜头和隐藏标记不会撤销已确认的任务。之后的自主支援仍遵循情报与库存规则，不复用玩家指定点。

### 修改时联查

- [SnowfordOrderHUD.cpp](../game/Source/HOMG2/Snowford/SnowfordOrderHUD.cpp) 同时维护行动栏绘制和热区。`DrawRocketReach` 负责射界，`DrawOrderLines` 负责虚线。世界贴花由控制器在更新本帧相机后复用，半径 125 厘米。材质生成器 [order_material.py](../game/Scripts/Combat/order_material.py) 默认生成 `M_OrderGround`，命令行加 `-OrderWall` 生成 `M_OrderWall`。两个资产均在 `/Game/Combat/UI`。编辑器模式由 `ASnowfordController::BeginPlay` 在部署阶段后台准备这两个材质，避免首次选墙闪出绿色占位方块。
- [CombatOrdnance.h](../game/Source/HOMG2/Combat/CombatOrdnance.h) 的 `FCombatRocketTask`、`FCombatThrow` 与 `FCombatBlastProfile` 统一射程、弹体半径和伤害半径。调整时同步核对范围、正式发射和 [专项测试](../game/Source/HOMG2/Combat/CombatOrdnanceTests.cpp)。
- [OrdersPIE](../game/Source/HOMG2/Snowford/SnowfordOrdersPIETest.cpp) 通过真实视口输入测试重装按钮、取消、切换选区、发射和重置。测试临时调整 4 号站位并延后首次准备，以覆盖取消操作。正式默认布阵保持不变。

## 日志排查

带 `-CombatTrace` 运行。坐标和距离日志以米为单位，C++ 世界坐标以厘米为单位。日志中的 `3` 是蓝方 4 号，`14` 是蓝方 8 号。

| 事件 | 如何判断 |
| --- | --- |
| `strike_order` / `strike_cancel` | 接收或撤销。参数依次以时间、全局士兵 ID 开头，接收时还记录原始 XYZ 和表面类型 `ground` 或 `wall` |
| `rpg_plan` / `prepare` | 记录原始指定点与散布后的预定点。`player_strike -1` 允许没有对应敌人 |
| `cancel_throw` | 取消当前准备。若无 `strike_cancel`，任务仍可能重试 |
| `rocket` / `release` | 前者为物理发射，后者为库存和原因。用 `rpg player_strike -1` 以及 `designation 0` 区分玩家任务与自主攻击 |
| `impact` / `rpg_accuracy` / `blast` | 碰撞点、相对原始瞄准点的水平误差及爆炸。到期或结算截断的弹体可能没有命中事件 |

[回归命令](Testing.md#验证指令与真实视口) 包含一次单独的指定打击日志校验。初次接入与验收记录见 [GitHub #121](https://github.com/HOMG-Dev/HOMG2/issues/121)。
