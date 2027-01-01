# Windows 资源 CLI 报告输出验收

2027-01-01 完成资源工具报告输出边界修复，功能提交为
`22cd18d814e452479cdddf5031a59ff7140abf57`。
范围为 `tina_assetc`、`tina_catalog_validate`、私有共享 helper、定向测试与文档。
本页接续[间歇空输出诊断](asset-cli-json-diagnostics-windows.md)，历史间歇异常的根因仍未确定。

## 现象与定位

原实现未检查 `JsonWriter::failed()/balanced()`，也未在返回成功前显式刷新并检查 stdout。
`JsonWriter` 会在内部记录序列化或输出失败，缓冲流还可能在最终刷新时才报错。
成功完成资源操作的分支会继续返回 `0`，错误分支则可能缺少可见诊断。

对正式安装版的同输入对照覆盖只读 stdout 文件句柄和 Windows 无读端管道。
每种输出分别运行普通 cook、import-state 干净复用、Catalog 验证，以及两款工具各自的资源错误路径。

| 原版行为 | 结果 |
| --- | --- |
| 6 个成功操作的输出失败场景 | 全部返回 `0`，stderr 为空 |
| 4 个资源错误的输出失败场景 | 返回 `1`，stderr 为空 |
| 专项总结果 | 10 个场景未满足报告交付要求，检查器返回 `1` |

这是可稳定注入的错误处理缺口。它不能证明此前正常管道中的偶发空输出由同一原因造成。

## 修复与状态语义

两款工具复用 `tools/common/JsonReport.hpp`，所有 JSON 成功和错误报告均经过该入口。
报告序列化完成后检查 writer 状态，再写入换行、刷新并检查输出流。
失败返回 `1`，尽力向 stderr 写出 `could not write a complete JSON report to stdout`。
输出流和诊断流抛出的异常被包含在这个边界内。既有参数错误仍返回 `2`。

Catalog 发布先于报告写出。报告失败不会回滚已提交包和导入状态，调用方应先检查发布状态再决定后续操作。
没有加入自动重试、放宽 JSON 校验或从其他流猜测报告的逻辑。

## 集中验证

复用 `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk`，Debug/Release 串行增量构建。
未创建新的构建树，没有修改核心 Runtime 或公开头。

| 检查 | 结果 |
| --- | --- |
| Debug 两款 CLI 与 `tina_asset_tests` 构建 | 退出 `0` |
| `AssetCliJsonReportTest.*` | 9 项通过，0 失败、0 跳过，22 ms |
| Debug 真实报告 I/O 专项 | 10 个输出失败场景通过，正常管道/文件、发布状态和干净复用检查通过 |
| Debug 纹理批处理与 BC1 专项 | 两项通过 |
| Release 两款 CLI 构建 | 退出 `0` |
| Release 暂存报告 I/O 专项 | 10 个场景通过，使用现安装版依赖 DLL |
| 正式安装路径报告 I/O 专项 | 10 个场景通过 |
| 正式安装路径纹理批处理、移除、图集重切 | 通过，临时文件 `11387 → 0` 字节 |
| 正式安装路径 BC1 格式切换、alpha 拒绝与恢复 | 通过，临时文件 `4127 → 0` 字节 |

单测还覆盖序列化失败、未完成的报告、正文/换行写入失败、延迟刷新失败、流异常和诊断流同时不可用。
报告 I/O 专项每次生成的临时文件均为 `2921 → 0` 字节。
本轮未执行完整 GoogleTest、Editor 交互、2D/3D smoke、GPU 或性能验收。

可复现入口如下，运行这些检查需要测试授权。

```powershell
<build>/bin/Debug/tina_asset_tests.exe --gtest_filter=AssetCliJsonReportTest.*
py -3 -B tools/validation/check_asset_cli_report_io.py `
  --assetc <build>/bin/Debug/tina_assetc.exe `
  --validator <build>/bin/Debug/tina_catalog_validate.exe
```

## 本机交付

本轮只更新 `D:/ProgramData/Tina/bin/` 下两款 Release 工具，未重新发布整个 SDK。
先在专用目录验证候选工具，再逐文件原子替换，正式路径复验后清除旧工具备份。
替换期间失败可恢复旧文件。操作回执时间为 `2027-01-01T02:38:46Z`。

SDK 版本保持 `0.6.0`，Build ID 保持
`bfc0fe4ad113869b1c42a0dae855813f40951e327107f9b15e45205e16320ead`。
该 ID 表示核心源码/配置指纹，宿主工具源码不参与其计算。
Debug/Release 核心 archive、SDK manifest 与依赖清单的哈希在替换前后均未变化。
没有更新头文件、依赖 DLL 或安装版 Editor，游戏无需因此重新链接。

| 已安装工具 | SHA256 |
| --- | --- |
| `tina_assetc.exe` | `5f63cfeb157c90ff397809973bf94066bd6349a32bf68ad191abc97297bfdc61` |
| `tina_catalog_validate.exe` | `0b64a15cecb69eaaca39b3ba2e09e63f1fafbcdeab083ab11a8a7ab64c432b5a` |

## 清理与协作

功能分支已合入 dev。独立工作树 `D:/Tina-asset-cli-report-64f9c984` 从 `5990940 → 0` 字节，
专用发布目录和旧工具备份从 `2580992 → 0` 字节，两处均核验不存在，功能分支已删除并保存恢复提交。
未操作其他会话曾被拒绝清理的目录，三处其他会话跨平台未提交文件的哈希保持原样。

| 保留构建树 | 本轮前 → 后字节 | 原因 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | `11904732908 → 11904732908` | Editor / 2D 增量复用，本轮未写入 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | `7059670665 → 7059273816` | 完整 SDK 增量复用 |

收尾未观察到编译或资源工具进程。本轮未创建 build tree、container、volume、image 或子 agent，Python 使用 `-B`。
日志、哈希回执、清理脚本与资源记录保留于本机 `out/verification/asset-cli-report-22cd18d8/`。
其中脚本指向本轮已删除的临时路径，不能直接当作下一轮发布或清理入口复用。
已向 Editor 协作会话和游戏会话同步分工与交付。Editor 会话最近运行受服务错误阻塞，消息送达不代表已执行。
