# 地表、建筑与动态掩体

## 从爆点追到场景

[CombatProjectile.cpp](../game/Source/HOMG2/Combat/CombatProjectile.cpp) 计算投掷物的位置、碰撞与到期。玩家指定打击、自主 RPG 和手雷共用 [CombatOrdnance.cpp](../game/Source/HOMG2/Combat/CombatOrdnance.cpp) 的 `Detonate`。物理爆点与鼠标指定点可以不同。

1. 烟雾弹在此加入战术烟幕后返回。其他爆炸先用 **命中前** 的墙面和遮挡结算敌方伤害与压制，避免同一发穿过刚炸开的洞再伤人。
2. `UCombatGroundComponent::Excavate` 决定能否形成弹坑。若地面改变，重新贴合附近士兵的前后脚点、掩体、探身点和路线点。
3. `DamageSurroundings` 调用 `UCombatDestructionComponent::Strike`，返回变化边界、通行开口与倒塌范围。`FSnowfordRoutes::RefreshGeometry` 再刷新局部通路和掩体。
4. 已丢失的掩体会释放预留。救援点被毁则取消该次转移，路径受阻则重新规划。屋内人员会重新贴地并更新路线。重开时恢复场景和战术碰撞。

## 地表和视觉效果

- [CombatGround.cpp](../game/Source/HOMG2/Combat/CombatGround.cpp) 与 [CombatGroundDeform.inl](../game/Source/HOMG2/Combat/CombatGroundDeform.inl) 处理可变形地面、坑沿和碰撞。贴地爆炸才会挖坑，地表分类区分土壤、硬路面和覆盖层。`FCombatBlastProfile` 的伤害半径、峰值及对地作用系数决定基础尺寸，再叠加 ±30% 波动和不规则边界。泥地上手雷基础半径约 0.64 米，RPG 约 1.85 米，硬路面另乘 0.89。
- [CombatEjecta.cpp](../game/Source/HOMG2/Combat/CombatEjecta.cpp) 等表现代码生成飞溅。土壤飞散更远，硬路面抛出较短程的碎块。白闪折射、火星、火焰、爆炸体积烟和尾迹与伤害计算分离。`-NoImpactRefraction` 可用于画面对照。
- 贴地喷土与黑烟共用起爆方向。[CombatBlastVolume.cpp](../game/Source/HOMG2/Combat/CombatBlastVolume.cpp) 从喷流生成独立运动的烟团，[ImpactVolume.cpp](../game/Source/HOMG2Volumes/Private/ImpactVolume.cpp) 和 [ImpactGas.usf](../game/Shaders/Combat/ImpactGas.usf) 计算三维密度和受光，[ProceduralBlast.ush](../game/Shaders/Combat/ProceduralBlast.ush) 合成烟尘。默认烟团在 4 秒内淡出，不影响弹坑和场景破坏的存续时间。烟雾弹的 AI 遮蔽另查 `FCombatSmoke` 与 `Obscuration`。
- [独立预览蓝图](../game/Scripts/Snowford/README.md#独立爆炸资产)只播放视觉效果与可选音效。验证弹坑时使用[雪渡地面命中](Testing.md#雪渡地面命中)，对照 `GroundFX crater` 行的 `radius` 和 `actual` 核对半径和实际深度，单位为厘米。

## 砖墙按局部受损

`UCombatDestructionComponent::WallTag()` 标识可点选的建筑与砖石构件。替换破损表面时将标记传给程序网格。`StrikeWallAt` 按原始坐标及法线复查局部墙芯，避免原网格被替换后丢失指定任务。见[指定墙面与精度](PlayerOrders.md#指定墙面与精度)。

入口为 [CombatDestruction.cpp](../game/Source/HOMG2/Combat/CombatDestruction.cpp)。每次 RPG 爆炸只在修改前的几何上选择一个直接命中的可切墙面，手雷不会推动砖墙贯通阶段。以每个构件的 `FWallSite` 为单位记录朝向、原点、受击阶段和已去除的砖格。同面邻近约半米才会累积到同一处，拐角、相邻房间和其他立面分别计数。

| 同一位置有效命中 | 取材与结果 |
| --- | --- |
| 第 1 发 | 以 3–5 格为预算切下表面小块，保留内芯和遮挡 |
| 第 2 发 | 再取 7–9 格，沿已有破损扩大，仍不能贯通 |
| 第 3 发 | 以 20–25 格为预算切穿局部几何，按深度分层，洞口附近其余墙面继续遮挡 |

[CombatMasonry.inl](../game/Source/HOMG2/Combat/CombatMasonry.inl) 的 `ExtractBricks` 将原三角面按错缝砖行裁切，砖格宽约 20.5 厘米、高约 8.5 厘米。边缘、已有孔洞和实际面数会改变最终数量。找不到可切表面会回退阶段。`cells` 表示受损格数，`pieces` 包含分层后的物理片数。`LaunchBrick` 给局部碎块添加 Chaos 速度和旋转，小砖不充当新的战术掩体。连续三个玩家点击同一点仍会有弹道散布，复核局部破坏应使用受控命中夹具。

## 整栋倒塌与残骸

- [SnowfordBattle.cpp](../game/Source/HOMG2/Snowford/SnowfordBattle.cpp) 的 `SetupMap` 按网格路径、名称和材质槽分类。某栋楼的楼层和屋顶依靠共同放置原点归组。新资产需明确登记类型及可切墙面材质。未分类物件不会自动取得相同破坏行为。
- `House.Support` 存的是累计支撑损失，达到 1 才触发 `Collapse`。损失受楼体尺寸、层高、受击阶段、表面朝向和材质系数影响。单个局部洞口不等于整栋倒塌。
- [CombatFracture.inl](../game/Source/HOMG2/Combat/CombatFracture.inl) 提供几何切分。整栋倒塌时，垂直墙面按砖行切分，[CombatWallFall.inl](../game/Source/HOMG2/Combat/CombatWallFall.inl) 按材质合批，分别计算碎片的重力、旋转、落地反弹和静止。楼板与屋顶单独分片。采用批量模拟以控制开销，整楼碎砖不逐个建立 Chaos 刚体。
- 倒塌本身不追加人员伤害。人员和伤员附近留出撤离空间。真正阻挡移动、视线和射击的是残墙、树干及废墟碰撞，这些可以继续被摧毁。木制围栏等软目标可被手雷或 RPG 切碎，RPG 也能放倒树木。
- [SnowfordRoutes.cpp](../game/Source/HOMG2/Snowford/SnowfordRoutes.cpp) 将 `Combat.Trunk`、`Combat.Rubble`、`Combat.Breach` 分别映射为 `TreeTrunk`、`Rubble`、`BreachedWall`。救援日志检查器也识别这些表面。新增动态掩体类别时一起更新 `rescue_metrics`。

## 破坏后的光照

雪渡默认使用[混合光照](../game/Scripts/Snowford/README.md#混合光照)。太阳光和虚拟阴影继续根据场景几何绘制。房间间接光另从预计算数据读取。只有墙芯实际贯通时，`FCombatGeometryChange::Openings` 才记录建筑原点、洞口、法线及移除砖格数。新通行点也可能来自倒树或废墟，不能据此判断窗洞。

[SnowfordLighting.cpp](../game/Source/HOMG2/Snowford/SnowfordLighting.cpp) 将贯通点变换到建筑本地，在洞口两侧查找所属房间。接近外墙的洞口引入较强天光，内墙之间只做弱补光，顶层上方的洞口使用更长的垂直衰减。补光在 0.32 秒内淡入，限制到对应楼层和相邻房间。房间分区沿用原始隔断，多次贯通不会重新计算整个户型的光线反弹。

整楼倒塌优先于同一击的局部开洞。倒塌时清除本楼的采光点，并在 3 档隐藏属于中央大楼的原有顶灯。重置对局时恢复。图形关闭时不需要数据，视觉更新不参与弹道、命中、碰撞及寻路。见[混合光照与破坏复测](Testing.md#混合光照与破坏复测)。

## 烘焙和排错

[Geometry](../game/Content/Maps/Snowford/Geometry/) 中的 `DA_ImpactGround.uasset` 与 `DA_Fracture.uasset` 分别提供地面分区和可切源网格。只改指令、UI 或伤害逻辑不要求重烘焙。修改相应源网格后，从根目录初始化 [编译与回归](Testing.md) 的 `$Editor` 和 `$Project`，按需执行下列一条。它们会写回对应资产。

```powershell
& $Editor $Project -run=SnowfordBuild -BakeGround -nullrhi -unattended -nop4
& $Editor $Project -run=SnowfordBuild -BakeFracture -nullrhi -unattended -nop4
```

- 开启 `-CombatTrace` 查 `masonry` 的 `step`、`cells`、`pieces`、`max_cm`、`support`。坐标单位以该日志为准，`masonry` 中的 XYZ 为厘米。
- [SnowfordFractureTest.cpp](../game/Source/HOMG2/Snowford/SnowfordFractureTest.cpp) 验证不同建筑第三次才贯通、邻墙完好、碎块尺寸、树干、人员与伤员可撤离、废墟可掩护和重开复原。使用 [无画面专项回归](Testing.md#无画面专项回归)。
- 视觉复核查 [场景破坏与动态掩体](../game/Scripts/Snowford/README.md#场景破坏与动态掩体) 的 `-FractureScene` 选项。`-FractureReveal` 和 `-GroundReveal` 仅用于看清受损部位，不能用来评估正常烟尘寿命。
