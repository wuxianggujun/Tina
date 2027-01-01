# Windows 资源 CLI Unicode 命令行验收

2027-01-01 在 Windows、系统 ANSI 代码页 `936` 下完成两款资源工具的输入边界修复。
功能提交为 `a30418e568da32027a176b050394763f3bcf58fc`，专项数据修正为
`56965868ac8665b0c71c24da3f62e3c52738af85`。范围为私有工具入口、定向测试与文档，未修改 Runtime 或公开 API。

## 现象与定位

`tina_assetc` 和 `tina_catalog_validate` 原先从窄字符 `main` 接收 Windows CRT 转换后的参数，
后续路径 API 按 UTF-8 解释这些字节。MSVC 的 `/utf-8` 只设置编译时编码，不会将运行时 ANSI argv 改为 UTF-8。
两款工具没有宽字符入口或 UTF-8 进程代码页 manifest。

在更新前的正式安装版上运行同一专项，结果如下。

| 输入 | 结果 |
| --- | --- |
| 中文、空格和 emoji 的来源、输出与导入状态路径 | assetc 异常退出 `3221226505`，stdout/stderr 均为空 |
| 已存在的中文根目录与中文自定义包名 | validator 返回 `1`，JSON 报告 `catalog root path is invalid` |
| assetc 的孤立高 surrogate 参数 | 进入资源处理后返回 `1`，报告 `failed to create staging root`，没有在入口返回 `2` |

旧版对照专项返回 `1`，临时文件 `1916 → 0` 字节，原始命令与输出保存在本机基线日志。
异常退出码只能证明该命令失败，本轮没有将其解释为特定内存破坏原因。

该问题与[历史正常管道间歇空输出](asset-cli-json-diagnostics-windows.md)分别跟踪。
历史记录为退出 `0` 且没有输出，本次旧版 Unicode 命令的异常退出不构成同一根因的证据，历史问题继续保持未定位。

## 实现

两款工具在 Windows 使用 `wmain`，通过 `tools/common/Utf8Arguments.hpp` 将全部 UTF-16 参数严格转换为 UTF-8，
然后进入原有解析与资源流程。字符串存储在调用期间保持稳定，并保留空参数与 `argv[argc]` 的空指针终止项。
已经由 CRT 完成的分词保持不变，未加入第二次命令行拆分。

转换复用 Core 的严格 Unicode 转换函数。孤立高、低 surrogate 会在调用资源解析器之前返回 `2`，
stderr 记录零基参数下标。参数缓存的分配失败返回 `1`，诊断流不可用时仍保持失败结果。
应用回调自己的异常继续使用原有边界。其他平台保留原生 `main`，MinGW 目标增加 `-municode`。
没有改变系统语言、控制台代码页、资源格式或 recipe 文件的分词规则。

## 集中验证

先完成代码、定向测试源码与使用说明，再复用完整 SDK 常驻树集中构建验证。
构建目录为 `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk`，Debug/Release 串行执行。

| 范围 | 结果 |
| --- | --- |
| Debug 两款 CLI 与 `tina_asset_tests` 构建 | 退出 `0` |
| `AssetCliUtf8ArgumentsTest.*` 与 `AssetCliJsonReportTest.*` | 14 项通过，0 失败、0 跳过，11 ms |
| Debug 真实 Unicode CLI 专项 | 通过 |
| Debug 报告 I/O、纹理批处理和 BC1 专项 | 全部通过 |
| Release 两款 CLI 构建 | 退出 `0` |
| Release 暂存 Unicode 与报告 I/O 专项 | 全部通过，使用现安装版依赖 DLL |
| 正式安装路径 Unicode、报告 I/O、纹理批处理与 BC1 专项 | 全部通过 |

Unicode 专项覆盖中文、空格与 emoji 路径下的双纹理导入、四格 Sprite 图集、干净复用、增量暂存、
AssetId 稳定、基线不变及原始 PNG 字节保留。独立验证自定义中文包名、依赖计划、实际资源载入与缺失包错误。
向两款 Windows 工具各传入孤立高、低 surrogate，四种情况均返回 `2`，提供参数下标，未创建文件或目录。

首轮专项错误地预期单输入变化会报告 `incremental-recook`，实际 `full-recook` 符合现有策略。
修正专项数据时增加一张不变纹理，最终明确检查一次重烘焙与一个对象复用。保留首轮失败日志，未修改产品策略或放宽断言。
修正仅影响 Python 专项，未重跑已经通过的 Debug 构建和 14 项单测。

各次 Unicode 专项临时文件均为 `8403 → 0` 字节。报告 I/O 每次覆盖 10 个输出故障场景，
临时文件为 `2921 → 0` 字节。正式路径纹理批处理、移除及重切为 `11387 → 0` 字节，BC1 为 `4127 → 0` 字节。
未执行完整 GoogleTest、Editor 交互、2D/3D smoke、GPU、性能、MinGW 或其他 OS 验收。

## 本机更新

本轮只更新 `D:/ProgramData/Tina/bin/` 中的两款 Release 工具。先通过独立暂存验证，再逐文件原子替换，
正式路径复验成功后删除旧工具备份。发布回执时间为 `2027-01-01T03:07:01Z`。

SDK 保持 `0.6.0`，核心 Build ID 保持
`bfc0fe4ad113869b1c42a0dae855813f40951e327107f9b15e45205e16320ead`。
该 ID 表示核心源码与配置，宿主工具源码不参与其计算。Debug/Release `Tina.lib`、SDK manifest 与依赖清单哈希在更新前后均未变化。
未更新公开头、核心库、依赖 DLL 或安装版 Editor，游戏无需为此重新链接。

| 已安装工具 | SHA256 |
| --- | --- |
| `tina_assetc.exe` | `a339f7f2248fed44647324ba9bc4765fbb0ddb1f7b53801e5ee79660c87705a6` |
| `tina_catalog_validate.exe` | `bd5ecd867a2f30d6af54febfc2c3e2dfa507211426df2320919b46c6deb5e3c0` |

## 清理与协作

独立分支已快进合入 dev 并推送，恢复提交已归档。工作树 `D:/Tina-asset-cli-unicode-3c0faee6`
从 `6754101 → 0` 字节，专用发布目录和旧工具备份从 `2582528 → 0` 字节。两处均核验不存在，功能分支已删除。
合计回收 `9336629` 字节，未触及此前其他会话被拒绝清理的目录。

| 保留构建树 | 本轮前 → 后字节 | 原因 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | `11904732908 → 11904732908` | Editor/2D 常驻增量树，本轮未写入 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | `7059273816 → 7062186072` | 完整 SDK 常驻增量树 |

收尾未观察到编译、资源工具或 Asset 测试进程。本轮未创建临时 build tree、container、volume、image 或子 agent，
Python 全程使用 `-B`。原有三处跨平台未提交文件保持原哈希，未纳入本轮提交。

已向 Editor 协作会话和游戏会话同步分工与交付。读取 Editor 最近 turn 仍为 `503 service_paused`，
没有调整其模型或设置，也不将消息送达视为任务执行回执。收尾再次明确交还主树、Git 集成与常驻 2D 树。

原始日志、发布与清理脚本、哈希和资源回执位于本机 `out/verification/asset-cli-unicode-a30418e5/`。
其中脚本引用本轮已经删除的临时路径，不能直接重跑。
