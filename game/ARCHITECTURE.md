# HOMG2 战斗架构与维护

前四阶段已完成，M1、M2 已删除。Snowford 是当前默认地图。下图以 `Source/HOMG2/` 为根，箭头表示调用或引用。

```text
Snowford/SnowfordMode.cpp → Snowford/SnowfordBattle.cpp → Combat/CombatBattle.cpp（战斗模拟）
                                     └→ CombatMapData.h → CombatRules.h
Snowford/SnowfordDirectorAdapter.h → Combat/（读取战况、事件与地形）
                                 └→ Director/DirectorPorts.h（实现观战接口）
Director/（选镜与摄影）→ Director/DirectorPorts.h
```

## 从哪里改

- **共用规则**　在 `/Game/Combat/DA_CombatRules` 调整武器、兵种、决策与场景参数。字段见 `CombatRules.h`。修改会影响引用它的地图。
- **地图数据**　`/Game/Maps/Snowford/DA_CombatMap` 的 `CombatRules` 指向上述规则。地表、破坏图集、结构绑定和道具布局见 `CombatMapData.h`。`Placements` 的中心与间距用米，`GroundSpanCm` 用厘米。战斗初始化时调用 `CombatMapData.cpp` 中的 `CheckMap()`。
- **启动关卡**　`Config/DefaultEngine.ini` 的 `GameDefaultMap` 和 `EditorStartupMap` 当前均指向 `/Game/Maps/Snowford/L_Snowford`。

## 新增地图

1. 创建关卡及独立的 `UCombatMapData` 数据资产，绑定规则并填写地图资源。按 `CheckMap()` 核对必填项。
2. 参照 `Snowford/SnowfordBattle.cpp` 实现新地图的战斗类，绑定自己的 `MapData`，接入 `SetupMap()` 和 `SpawnInfantry()`。现有构造函数固定加载 Snowford 数据，复制关卡仍会使用原路径。
3. 参照 `Snowford/SnowfordMode.cpp` 让新地图的 GameMode 生成对应战斗类，在关卡世界设置中指定 GameMode Override。按地图实现部署、路线和观战适配，参考 `Snowford/` 下的 `SnowfordDeployment.h`、`SnowfordRoutes.h` 和 `SnowfordDirectorAdapter.h`。
4. 在 `Config/DefaultGame.ini` 的 `[/Script/UnrealEd.ProjectPackagingSettings]` 下追加 `+MapsToCook`，沿用当前条目 `+MapsToCook=(FilePath="/Game/Maps/Snowford/L_Snowford")` 的格式，替换为新关卡包名。需要切换默认关卡时再更新启动配置。

## 打包与回归

在含 `HOMG2.uproject` 的工程根目录打开 PowerShell。两脚本均可用 `-EngineRoot` 指定 UE 安装根目录。

```powershell
.\Scripts\Package.ps1 -Configuration Development -DryRun
.\Scripts\Package.ps1 -Configuration Development
.\Scripts\Package.ps1 -Configuration Shipping
.\Scripts\Regression.ps1 -Map /Game/Maps/Snowford/L_Snowford -TimeoutSeconds 300
```

- **Win64 打包**　首行预检，随后两行按需选一种配置。脚本读取 `MapsToCook` 和 Git 版本，默认归档到 `Saved/Packages/Win64/` 下的配置子目录，可用 `-ArchiveDirectory` 指定目录。查阅 `BuildCookRun.log` 和 `Version.json`。
- **回归判据**　脚本以固定 60 FPS、无渲染和无声模式运行 5001、5002 两轮，逐条比对 `Scripts/Regression.baseline.gz`。成功输出 `PASS exit=0 events=12785`。失败时从首个差异和 `Saved/Regression/` 日志定位。画面、镜头和音效需另行验收。
- **8v8 限制**　当前基线固定每轮 16 人，检查单位编号 0–15、回合边界及事件总数。扩编时需同步核查部署、模拟与脚本断言。`-Map` 只切换启动关卡，仍使用同一基线。新地图或有意改变战斗行为时需单独验收预期结果。
