# RamCleaner

RamCleaner 是一个 Windows x64 内存清理工具。它启动后清理一次，显示结果，然后退出。

## 使用

从 [GitHub Releases](https://github.com/Daily-emo/RamCleaner/releases) 下载 `RamCleaner.exe` 后双击运行，按 Windows 提示授予管理员权限。清理结束后，「内存清理」弹窗显示清理前后系统可用物理内存的净增量，自动选择 MB 或 GB。可用内存没有增加时显示 `0 MB`。弹窗约 3 秒后自动关闭，也可以点「确定」提前关闭。

同一时间只会运行一次清理。自动化调用时可读取退出码，权限提升被拒绝或取消则由 Windows 报告启动错误。

| 退出码 | 含义 |
| --- | --- |
| 0 | 清理和内存采样成功 |
| 1 | 管理员令牌或清理特权不可用 |
| 2 | 另一个实例正在运行 |
| 3 | 无法创建进程间互斥体 |
| 4 | 至少一项清理操作失败 |
| 5 | 清理前或清理后的内存采样无效 |

## 最小构建与测试

在 Visual Studio 2022 或 Build Tools 2022 中安装「使用 C++ 的桌面开发」、MSVC v143 x64 工具和 Windows SDK `10.0.26100.0`。打开面向 x64 的 Visual Studio 开发者 PowerShell，在仓库根目录运行以下命令。

```powershell
msbuild .\RamCleaner.vcxproj /t:Build /p:Configuration=Release /p:Platform=x64
powershell -NoProfile -File .\tests\run-tests.ps1 -Executable .\artifacts\bin\RamCleaner.exe
```

生成文件为 `artifacts\bin\RamCleaner.exe`。从普通权限的开发者 PowerShell 运行测试即可检查清理顺序、退出码、并发、弹窗和 Windows 的管理员启动要求。测试使用替身验证清理调用。

## 开发过程

1. 从 Mem Reduct v3.5.2 提取清理逻辑，保留默认掩码 `0xE7` 和操作顺序。引擎及内存采样位于 [src/memory_cleaner.c](src/memory_cleaner.c)。
2. 添加单次运行入口，处理管理员权限、并发和退出码。入口位于 [src/silent_main.c](src/silent_main.c)。
3. 添加原生 Windows 清理结果弹窗和三秒计时。弹窗位于 [src/result_popup.c](src/result_popup.c)，版本资源位于 [src/silent_version.rc](src/silent_version.rc)。

## 上游与许可证

- 以 Henry++ 的 Mem Reduct v3.5.2 为基础，原始版权声明保留在源文件与 EXE 文件注释中。[上游版本](https://github.com/henrypp/memreduct/releases/tag/v.3.5.2) · [GNU GPL v3](LICENSE)
- 构建直接使用仓库中的 routine SDK 源码，版本固定为 `5c3d2844547c414e7b5c03d8d49af383289b9f15`。[上游归档提交](https://github.com/henrypp/routine/commit/5c3d2844547c414e7b5c03d8d49af383289b9f15) · [routine 许可证](vendor/routine/LICENSE)
