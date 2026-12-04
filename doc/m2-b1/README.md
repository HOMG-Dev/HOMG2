# M2 B1 Field Scene Foundation (#70)

## 交付范围

B1 只提供 M2 场景底座、查询 API 和自动化验收，不实现 #71 的局部避让、编队导航执行或战斗 AI。

M2 菜单开始与 M2 单局重开现在只使用独立地图：

- M1 菜单开始：`/Game/Maps/M1/L_M1_Menu` → `/Game/Maps/M1/L_M1_Field`
- M2 菜单开始（`-M2SingleRound` 或 `-M2SingleRoundSmokeTest`）：`/Game/Maps/M1/L_M1_Menu` → `/Game/Maps/M2/L_M2_Field`
- M2 单局重开：重新加载 `/Game/Maps/M2/L_M2_Field?M2SingleRound`
- M1 的启动、战场、暂停、返回菜单和重开路径保持原样。

`L_M2_Field.umap` 是独立保存的 M2 灰盒地图，由 Editor Python 脚本创建并写入仓库；它不是运行时生成物，也不是 M1 地图的别名。

## 场景内容

| 类型 | 数量 | 说明 |
| --- | ---: | --- |
| 双方出生点 | 2 | Vanguard / Opposition，稳定 GUID |
| 双方目标 | 2 | Vanguard / Opposition，稳定 GUID |
| 阻挡体 | 2 | 中央长墙与东侧堡垒，真实碰撞并影响导航 |
| 掩体候选 | 4 | 真实碰撞掩体，稳定 GUID |
| 通路 | 2 | 中央接近路线与南侧替代通路 |
| 调试标注 | 2 | 可用控制台命令显隐 |
| 场景服务 | 1 | `AM2SceneService` |

稳定 GUID 写在场景 Actor 的 `StableGuid` 字段中。地图验证脚本会检查 GUID 非空且全局唯一。

`AM2SceneService` 提供：

- `QueryTargetReachability`：通过 `UNavigationSystemV1` 查询起点到目标是否可达。
- `QueryRouteReachability`：沿指定路线的 waypoint 逐段查询导航可达性。
- `QueryLineOfSight`：使用 `ECC_Visibility` 对真实碰撞体做 line trace。
- `QueryCurrentCoverCandidates`：按观察点/威胁点返回当前有效、真实能够遮挡视线的稳定 GUID 掩体。
- `SetCoverAvailable`：关闭碰撞并移除候选；恢复时重新加入查询。
- `SetDebugDrawingEnabled` / `ToggleDebugDrawing`：切换路线、出生点、目标、阻挡体、掩体和 LOS 调试图元。
- `ValidateScene`：执行场景组合、双方目标可达、替代路线、真实 LOS、掩体移除后 LOS/候选同步变化的完整验收。

运行中的 M2 战场可使用 PlayerController 的 Exec 命令切换调试显示：

```text
ToggleM2SceneDebug
```

## 地图复现

先编译 Editor 目标，再从仓库根目录运行：

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $EngineRoot "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"

& $EditorCmd $ProjectFile `
  -run=pythonscript `
  -script="$(Resolve-Path 'game/Scripts/M2/create_m2_field_map.py')" `
  -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile `
  -run=pythonscript `
  -script="$(Resolve-Path 'game/Scripts/M2/validate_m2_field_map.py')" `
  -unattended -nop4 -nullrhi
```

脚本位于：

- `game/Scripts/M2/create_m2_field_map.py`
- `game/Scripts/M2/validate_m2_field_map.py`

生成资产：

- `game/Content/Maps/M2/L_M2_Field.umap`

## 编译与自动化

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $EngineRoot "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"

& (Join-Path $EngineRoot "Engine/Build/BatchFiles/Build.bat") `
  HOMG2Editor Win64 Development `
  -Project=$ProjectFile -NoHotReload -WaitMutex

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" `
  -unattended -nop4 -nullrhi
```

`HOMG2.M2` 当前包含 5 项：

- `HOMG2.M2.DefaultForces`
- `HOMG2.M2.FieldMapStage`
- `HOMG2.M2.SceneCoverAndLineOfSight`
- `HOMG2.M2.SceneMap`
- `HOMG2.M2.SingleRoundLifecycle`

其中 `HOMG2.M2.SceneMap` 真正加载 `L_M2_Field`，并断言双方目标导航可达、替代通路可达、真实碰撞 LOS 阻挡、移除掩体后 LOS 解除且稳定 GUID 候选消失。

## Win64 打包 Smoke

```powershell
.\doc\m2-b1\Package-Win64.ps1 `
  -EngineRoot "F:\Program Files\Epic Games\UE_5.8" `
  -ArchiveDirectory "<绝对输出目录>"
```

脚本执行 Win64 Development 的 build/cook/stage/pak/archive，并运行：

- M1：`M1PackageSmokeTest`
- M1：`M1PackageExitSmokeTest`
- M1：`M1ReturnToMenuSmokeTest`
- M1：`M1FinalAcceptanceSmokeTest`
- M2：`M2SingleRoundSmokeTest`

M2 packaged smoke 断言：

- 菜单旅行目标为 `/Game/Maps/M2/L_M2_Field`。
- 运行时地图为 `L_M2_Field`，不是 `L_M1_Field`。
- `AM2SceneService` 场景组合完整。
- 双方目标导航可达，替代通路可达。
- 真实碰撞导致直接 LOS blocked。
- 移除验证掩体后 LOS unblocked，且对应 cover candidate 消失。
- M2 Mass 兵力、HUD、重启清理与单局生命周期继续通过。
- 两次 M2 新地图加载均有完整场景/API 校验并通过。

## 2026-12-04 本机验证记录

- Unreal Engine：5.8.4。
- 工作区 HEAD：`dea102e6f2e763ad4b782c3ab8c86a0a20ab10b6`。
- Editor Win64 Development 编译：exit 0。
- `HOMG2.Framework`：2 项通过，exit 0。
- HOMG2.M2：5 项通过，exit 0。
- HOMG2.M1：14 项通过，exit 0（M1 回归）。
- Editor Python 地图创建：exit 0，生成 187,089-byte 原生 `.umap`。
- Editor Python 地图验证：exit 0；2/2/2/4/2/2 场景对象齐全，NavMeshBounds 为 12000×8000。
- Win64 Development BuildCookRun：BUILD SUCCESSFUL，exit 0。
- Packaged M1 四项 smoke：全部通过，exit 0。
- Packaged M2 scene + restart smoke：通过，exit 0。
- 本次最终验证导出目录：`game/Saved/M2B1/Win64-final-20261204`。后续构建产物写入 `-ArchiveDirectory` 指定的位置。
