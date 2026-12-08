# GAP/X1：装备刷新与镜头按键口径

## 已交付

- `D` 只绑定镜头平移；装备商店刷新沿用 `R` 和 HUD 刷新按钮。
- `R` 只在 `IE_Pressed` 时处理，重复事件不会再次扣费。
- `Shift` 等无关按键不会刷新商店。
- HUD 明确显示 `Refresh  R`，策划文档中的“D 牌”表示装备卡牌操作，不表示 `D` 键。

## 验证

`HOMG2.M1.EquipmentShop` 覆盖：

- `R` 单次扣费、`R` 重复事件不重复扣费；
- `Shift` 和 `D` 不改变货架、金币或通知次数；
- 两名玩家货架和金币相互隔离；
- 观战阶段刷新被拒绝且状态不变。

## 入口

- 代码：`game/Source/HOMG2/M1/FieldPlayerController.cpp`
- 测试：`game/Source/HOMG2/M1/Tests/FieldEquipmentShopTests.cpp`
- 玩法口径：`doc/游戏策划案.md` §7
