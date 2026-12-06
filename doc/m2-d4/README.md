# M2/D4：按观察情报呈现交火

## 验收

- [x] 普通观战只显示观察方自身与 C1 当前可见的敌方单位；未获准敌军标记和未获准射手的弹道表现会隐藏。
- [x] D2 伤情只在目标信息已获准时更新；失去视线的联系人保留最后一次已知位置，并标记为 `LAST KNOWN`。
- [x] M2 固定测试情报样例已移除，结算历史只复制已知联系人。
- [x] 全图调试切换仅扩大显示；情报快照与同 seed 模拟校验和不变。

开发中的全图视图可以通过 `ToggleM2IntelFullMapDebug` 控制台命令切换；HUD 会标出 `FULL MAP DEBUG - UNFILTERED`。这个开关只改变观察投影和绘制，不会写入模拟状态。

## 实现与验证

- `UFieldMatchSession::SetM2VisibleIntel` 仅接受本局对方 roster 中的有效唯一 ID、有限坐标和非空标签。帧级情报刷新不触发会驱动回合状态机的 `OnChanged` 委托。
- `AM2UnitPresentation` 从 C1 `VisibleEnemies` 建立联系人及 last-known 位置；D2 可见目标的伤情随 canonical event 更新。
- HUD、营标记和单位标记使用相同的观察授权过滤。表现 cue 关闭时，模拟和 D4 情报投影仍继续推进。
- `HOMG2.M2.IntelSnapshot.OnlyKnownObserverContacts` 验证 fixture 清空、拒绝未知或重复目标、拒绝非有限坐标、结算只复制已知情报。
- `HOMG2.M2.UnitState.MapPIE` 对相同 seed 比较表现开启、表现关闭和全图调试 replay。三者均完成 120 步，combat/state/key/terminal checksum 一致；D4 可见情报快照一致。
- C1 `LocalPerceptionMapPIE` 额外验证启停局部观察 debug draw 不改变 D4 观察投影和模拟结果。
- Windows Development 构建和 M2（38 项）、M1（14 项）、Framework（2 项）Automation suite 全部通过。

## 实况录像

[观看 6 秒对战录像](evidence/M2D4_issue81_observer_battle_20261206.mp4) · [逐段画面总览](evidence/M2D4_issue81_contact_sheet_20261206.png)

录像由 UE 5.8.4 的真实 RHI、`VisualCaptureMapPIE` 场景 PIE 捕获生成，呈现 seed 1337 的普通观战模式；包含交火、移动、D2 伤情与失能状态。画面以 30 FPS 编码，覆盖 120 个固定步（6 秒）；不含进入结算后的静止画面。

逐帧记录：[画面时间线](evidence/d4_frame_timeline_20261206.csv) · [战斗事件时间线](evidence/d4_event_timeline_20261206.csv)。UE 自动截图有 9 帧捕获到 editor overview 尺寸；交付序列仅以相邻真实 viewport 帧替换这些帧，原始 300 帧捕获保存在本机 `game/Saved/M2D3/d3_frames_20261206_231830/`，未作修改。其他帧保持原样。

## 自动化测试命令

```powershell
$Engine = "F:\Program Files\Epic Games\UE_5.8"
$Project = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

& $EditorCmd $Project "-ExecCmds=Automation RunTests HOMG2.M2" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi -log
```
