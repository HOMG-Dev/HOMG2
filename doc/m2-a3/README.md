# M2 A3 固定步进和决策诊断记录 (#69)

## 交付范围

A3 在 M2 单回合运行中提供固定步模拟、稳定 GUID 决策顺序、种子随机源、统一提交和可重放诊断。渲染层只读取固定步状态并做插值，不回写 Mass 权威状态。

本卡不实现 #71 的导航、局部避让、编队执行或战斗 AI。`AFieldGameMode` 的生产默认策略始终为无战术意图的 `Hold`，原因是 `m2_no_policy_hold`；确定性移动策略只存在于自动化测试。

## 配置与默认值

配置入口是 `AFieldGameMode::M2FixedStepConfiguration`，类型为 `FM2FixedStepConfiguration`，可在 M2 GameMode 默认值中编辑。子系统为 `UM2FixedStepSimulation`，每个 World 一个实例。

| 字段 | 默认值 | 约束 | 语义 |
| --- | ---: | --- | --- |
| `FixedStepSeconds` | `0.05` 秒 | 有限且不小于 `0.001` | 一个模拟步长；默认固定 20 Hz |
| `MaxCatchUpStepsPerTick` | `8` | 不小于 `1` | 单次渲染 Tick 最多追上多少固定步 |
| `DiagnosticRingCapacity` | `128` | 不小于 `1` | 内存诊断环形缓冲容量 |
| `Seed` | `1337` | 有符号 32 位 | 单局基础随机种子；启动时转换为 `uint32` |

M2 单回合只启动一套固定步会话。`StartSimulation` 会清空上一轮运行时状态、诊断和 checksum，随后从当前 Mass 快照建立 `Previous = Current = Initial`。

## 固定步累加器与超载策略

渲染 `DeltaSeconds` 只进入累加器：

\[
A \leftarrow A + \Delta t_{\text{render}}
\]

每个 Tick 最多处理 `MaxCatchUpStepsPerTick` 步。处理条件是：

\[
A + 10^{-7} \ge \Delta t_{\text{fixed}}
\]

每执行一步，累加器减去固定步长；结果落入 `1e-7` 容差内时归零。若处理到上限后模拟仍在运行且累加器仍足够执行一步，则：

- `CatchUpOverloadCount` 加一；
- 完整 backlog 保留，**不丢步**；
- 下一 Tick 继续追帧；
- 测试可通过 `AdvanceRenderTime(0)` 连续排空 backlog。

模拟时间始终根据步数恢复，而不是累加浮点渲染帧：

\[
t_{\text{sim}} = N_{\text{step}} \cdot \Delta t_{\text{fixed}}
\]

因此 30、60、120 FPS 的回放只要覆盖相同的固定步边界，就得到相同的步号、事件和终态。

如果某次追赶期间模拟因参与者不可用等原因冻结，已经保留的 backlog 不会在冻结后再被误记为一次超载。

## 种子派生

随机源是“基础种子 → 步种子 → 参与者种子”的父子结构，而不是只记录一个与参与者随机流无关的 fingerprint。

基础种子为 \(S_{\text{base}}\)，步号为 \(n\)：

\[
S_{\text{step}} =
\operatorname{Mix32}\left(
\operatorname{Mix32}\left(2166136261, S_{\text{base}}\right),
\operatorname{uint32}(n)
\right)
\]

\[
S_{\text{step}} =
\operatorname{Mix32}\left(S_{\text{step}}, \operatorname{0x9E3779B9}\right)
\]

每个参与者的实际随机种子由步种子和稳定 Member GUID 派生：

\[
H_0 = \operatorname{Mix32}(2166136261, S_{\text{step}})
\]

\[
H_1 = \operatorname{Mix32}(H_0, G_A), \quad
H_2 = \operatorname{Mix32}(H_1, G_B)
\]

\[
H_3 = \operatorname{Mix32}(H_2, G_C), \quad
H_4 = \operatorname{Mix32}(H_3, G_D)
\]

\[
S_{\text{participant}} =
\operatorname{Mix32}(H_4, \operatorname{0xA511E9B3})
\]

其中 `Mix32` 为：

\[
\operatorname{Mix32}(h,v) = ((h \oplus v) \cdot 16777619) \bmod 2^{32}
\]

每个兵使用 `FRandomStream(static_cast<int32>(S_participant))`。日志和诊断同时记录：

- 步级 `StepSeed`：该步所有参与者共享的父种子；
- 每条 intent 的 `RandomSeed`：该兵实际使用的参与者种子；
- `HOMG2.M2.FixedStepDeterminism` 会断言
  `StepSeed == ComputeStepSeed(baseSeed, step)` 且
  `intent.RandomSeed == DeriveParticipantRandomSeed(StepSeed, memberId)`。

公开静态函数 `ComputeStepSeed` 和 `DeriveParticipantRandomSeed` 就是这两个可复现契约。

## 每步执行顺序

每步严格分成三个阶段：

1. **Sample**：按稳定 GUID 排序读取全部参与者 Mass 快照，计算 sampled-state checksum。此阶段不写 Mass。
2. **Decision intents**：为每个参与者创建独立 `FRandomStream`，调用策略并生成完整 intent。所有参与者决策完成前，不执行第一次 Mass 写入。
3. **Stable commit**：按同一稳定 GUID 顺序统一提交位置意图；每次提交后重新读取 Mass 快照作为该参与者的 `Current`。提交结果标记为 `Applied` 或 `Rejected`，失败原因写入 intent。

策略只能看到只读采样、当前快照和本地随机流；即使策略改写 `MemberId` 或 `RandomSeed`，固定步调度器也会在回调后恢复为采样中的稳定 GUID 和该参与者实际 seed。提交顺序和参与者输入顺序无关。

## 诊断、checksum 与保留语义

`FM2FixedStepDiagnostic` 记录：

- 步号与固定步开始时间；
- 父 `StepSeed`；
- sampled-state checksum；
- 全部参与者 GUID；
- 每条 intent 的 Member GUID、实际 `RandomSeed`、决策类型、目标、理由和提交状态。

不同 checksum 的范围不同：

- **Sample checksum**：按稳定 GUID 顺序折叠每个参与者的完整采样状态，位置和数值按 `0.001` 量化。
- **Intent checksum**：参与者 GUID、实际随机种子、决策类型、提交状态、目标 XYZ、理由字符串。
- **Key event checksum**：整局累积，不受 ring 截断影响；包含种子初始化、步号、GUID、实际随机种子、决策类型、提交状态、目标 XY 和理由，不包含目标 Z 或采样状态。
- **Terminal state checksum**：冻结时按稳定 GUID 顺序折叠全部 `Current` 状态，包括 GUID、阵营、位置 XYZ、生命和装备数值，数值按 `0.001` 量化。

诊断环形缓冲满后删除最旧一步并递增 `DroppedDiagnosticCount`。`GetKeyEventTranscript()` 只导出当前保留的 ring，因此 transcript 是有界重放视图；它不声称包含被丢弃的早期步骤。完整步数、模拟时间、backlog、超载次数、累计 event checksum 和 terminal checksum 始终保存在 `FM2FixedStepRunSummary`，即使 ring 已截断。

日志至少输出：

- 启动种子、固定步长、catch-up 上限、ring 容量和参与者数；
- 超载发生时的 backlog 与累计超载次数；
- 冻结原因、步数、模拟时间、terminal checksum、event checksum、超载数和丢弃诊断数。

## 渲染插值

每一步保存 `Previous` 与 `Current` 快照。渲染 alpha 为：

\[
\alpha =
\operatorname{Clamp}\left(\frac{A}{\Delta t_{\text{fixed}}},0,1\right)
\]

位置显示为：

\[
P_{\text{render}} = \operatorname{Lerp}(P_{\text{previous}}, P_{\text{current}}, \alpha)
\]

运行中 `AM2UnitMarker` 读取插值位置；尚未启动时从 Mass 读取权威位置，不能被绑定后的默认值移动到原点。未启动子系统的 render alpha 为 `0`；只有 `EndReason != None` 的明确冻结态才返回 `1`，因此 partial accumulator 不会让冻结画面停在两步之间。模拟冻结后 marker 在冻结转换后的下一 Tick 再刷新一次，并落到 Mass 权威终态。Boundary test 还会在冻结后继续喂 render time，断言步号、current 和插值位置都不再变化。

`AM2UnitMarker::SetActorLocation` 只移动表现 Actor，不写 `UUnitModel` 或 Mass。Mass 位置只在固定步统一提交阶段由 `SubmitIntent` 写入。自动化测试会断言 partial render alpha 下的插值位置仍位于 previous/current 之间，并且 Mass 仍等于 current。

## 单局生命周期

- **Deployment**：初始化/冻结状态，固定步不运行；若仍在运行，冻结原因记为 `MatchDeploymentPhase`。
- **Spectating**：会话广播后启动固定步，使用配置 seed 和 M2 全部稳定 Member GUID。
- **Settlement**：立即冻结，原因记为 `MatchSettlementPhase`；终态 checksum、summary 和已保留诊断不被清空。
- **EndPlay / WorldTeardown**：仍在运行则冻结并记录 `WorldTeardown`，随后清理运行时状态和 ring。
- **重启新局**：新世界从 Deployment 开始；开始 Spectating 时创建全新 run，不继承上一局步号或终态。

## 可复制的 UE 5.8 命令

以下命令从仓库根目录执行。本机引擎为 Unreal Engine 5.8.4，路径为
`F:\Program Files\Epic Games\UE_5.8`。

```powershell
$EngineRoot = "F:\Program Files\Epic Games\UE_5.8"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$Build = Join-Path $EngineRoot "Engine\Build\BatchFiles\Build.bat"
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $Build HOMG2Editor Win64 Development `
  "-Project=$ProjectFile" -NoHotReload -WaitMutex

& $Build HOMG2 Win64 Development `
  "-Project=$ProjectFile" -NoHotReload -WaitMutex
```

A3 定向自动化：

```powershell
& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2.FixedStepDeterminism" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2.FixedStepBoundary" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2.DefaultForces" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
```

M2 与回归自动化：

```powershell
& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.M1" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi

& $EditorCmd $ProjectFile `
  "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
```

## 自动化覆盖与容差

`HOMG2.M2.FixedStepDeterminism` 覆盖：

- 同一固定场景、同一 seed 连续三次；完整保留 transcript、key-event checksum、terminal checksum、seed-free `DecisionTranscript`（GUID + 完整 target + branch reason）以及单独的 step/participant seed 必须一致；
- 2 秒场景分别以 30、60、120 FPS 驱动；固定步数必须同为 40，simulation time 误差不超过 `1e-6`，残余 accumulator 小于一步；
- 参与者输入顺序反转后，稳定 GUID 化结果必须一致；
- 不同 seed 必须改变首步 step seed、首名参与者 seed，以及不含任何 seed 字段的 `DecisionTranscript`（branch/target/reason），避免仅因 seed 被 transcript 携带而假通过；
- 每一步诊断必须满足 `StepSeed → participant RandomSeed` 的父子派生关系。

`HOMG2.M2.FixedStepBoundary` 覆盖：

- 子步渲染不执行模拟，越过边界时只执行一步；
- 决策阶段按 GUID 顺序访问全部参与者，并在第一次提交前保持全部 Mass 采样不变；
- 统一提交后 Mass current 与固定步 current 一致；
- partial render alpha 插值不写回 Mass；
- catch-up 上限、retained backlog、backlog 排空和超载计数；
- ring capacity 为 4 时仅保留最新 4 步并正确报告 7 次丢弃；
- partial accumulator 下冻结后 render alpha 为 1，插值精确落到 current；继续喂 render time 后步号、current 和展示位置保持不变。

`HOMG2.M2.DefaultForces` 覆盖单局生命周期：Deployment 停止、Spectating 启动、Settlement 冻结且诊断/终态保留、EndPlay 清理，以及重启新局得到 fresh run。该测试同时确认生产默认策略是 no-policy hold，不移动 Mass 单位。

`0.001` 只是 checksum/hash 内部对位置与数值的量化精度，不是坐标正确性的测试容差。实际坐标断言使用 `1e-5`（`FVector::Equals`/current/插值一致性）；累加器边界 epsilon 是 `1e-7`；测试中的 simulation-time 容差是 `1e-6`。

## 当前限制

- 只在 M2 单回合路径启用；M1 World 保留子系统实例但从不启动。
- 不含 #71 的导航、局部避让、编队移动执行或战斗决策。
- 固定步与 Mass 写入依赖 game thread 和本地权威 World，当前不提供网络复制或客户端预测。
- 诊断只保存在内存，ring 满后早期 transcript 会被截断；终态 summary 和累计 checksum 保留。
- checksum 是快速回归指纹，不是加密哈希；浮点状态按 `0.001` 量化。
- 确定性验收覆盖固定步调度、种子派生、稳定顺序和统一提交；未宣称外部导航/物理系统在任意帧率下天然确定。

## 本机验证记录

2026-12-05，本机 Unreal Engine 5.8.4，工作树分支 `codex/m2-a3`，基线 HEAD `a3c287cbaf66946c46178079ea7400f827751c2e`：

- 首次 Editor Development 构建暴露测试 transcript 的 checked-format 参数顺序错误；修正后 Editor `HOMG2Editor Win64 Development` 构建 exit 0。
- 最终生产目标 `HOMG2 Win64 Development` 构建 exit 0，输出 `game/Binaries/Win64/HOMG2.exe`。
- A3 定向 automation：`HOMG2.M2.FixedStepDeterminism`、`HOMG2.M2.FixedStepBoundary`、`HOMG2.M2.DefaultForces` 均 1/1 Success，进程 exit 0。
- 最终全量回归：`HOMG2.M2` 7/7、`HOMG2.M1` 14/14、`HOMG2.Framework` 2/2，进程 exit 0。
- 最终 M2 套件包含 DefaultForces、FieldMapStage、FixedStepBoundary、FixedStepDeterminism、SceneCoverAndLineOfSight、SceneMap、SingleRoundLifecycle。
- 本轮未执行 BuildCookRun packaged smoke；A3 的 issue 验收由 Editor automation 与 Editor/Game Development 构建覆盖。
