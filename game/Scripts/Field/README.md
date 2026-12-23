# Field 工具

这里保留旧菜单与 Field 战场仍需使用的验证工具。默认「雪渡」的编译和对战检查见 [回归手册](../../../doc/Testing.md)。从仓库根目录运行下列示例。`$EngineRoot` 指向 UE 安装目录，下一层才是 `Engine`。

| 文件 | 用途与输出 |
| --- | --- |
| `Package-M1I1.ps1` | 运行 Win64 Development 构建、烹饪、归档和菜单冒烟测试。默认输出 `game/Saved/M1I1/Win64` |
| `Package-M1I2.ps1` | 调用 M1I1，按 Git 版本归档并写入 `BuildInfo.json` |
| `Package-M2A1.ps1` | 复用 M1I1，再核对 M2 单回合、结算及重启日志 |
| `Package-M2B1.ps1` | 为 M2A1 选择独立归档目录 |
| `Test-FieldNetwork.ps1` | 启动本机回环服务端与两个客户端，验证两席位、授权和一致结算，日志在 `game/Saved/FieldNet-*`。可指定 `-Map L_M2_Field_Basin` |
| [Review/viewer.html](Review/viewer.html) | 查看历史种子 1337 和 1338 两段本地回放，需同目录的两个 MP4。生成反馈只写入页面文本框 |
| [Review/bundle_viewer.py](Review/bundle_viewer.py) | 将两段视频内联到 `game/Saved/HOMG2-Review-84.html`，得到可离线打开的单文件 |

```powershell
$EngineRoot = 'F:\Program Files\Epic Games\UE_5.8'
python -B game/Scripts/Field/Review/bundle_viewer.py
& .\game\Scripts\Field\Test-FieldNetwork.ps1 -EngineRoot $EngineRoot
```

需要打包验收时按目标选一个 `Package-*.ps1`，传相同的 `-EngineRoot` 参数。打包会写入大量中间文件。冒烟启动显式传入 `/Game/Maps/M1/L_M1_Menu`，保留项目默认雪渡入口。旧战场与网络模块见 [框架说明](../../../doc/框架/README.md)。
