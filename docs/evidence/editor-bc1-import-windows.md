# Editor BC1 导入设置与本机更新记录

2027-01-01 在 Windows x64 / MSVC 19.50 完成 Editor BC1 设置接入、集中验证和本机编辑器更新。
本轮沿用已有 BC1 cooker 和公开 API，只补齐 Editor 的选择、格式显示和重开设置恢复。

## 交付范围

| 项目 | 实测值 |
| --- | --- |
| Editor 功能提交 | `e72996393f12dcb6d8289f4ca0d87e73e240ab87` |
| 发布源码截止 | `1a96557ec17efdc09e48a758cebcbd35b401b553` |
| 正式编辑器 | `D:/ProgramData/Tina/TinaEditor/TinaEditor.exe`，Release |
| 编辑器字节 | `13801984` |
| 编辑器 SHA256 | `29fc43c95311c702a02394b910f94909a8d4433c156e492b509ca90753869e16` |
| 核心 SDK | 保持 `0.6.0`，Build ID `bfc0fe4ad113869b1c42a0dae855813f40951e327107f9b15e45205e16320ead` |

Inspector 压缩按钮按 Auto → RGBA8 → BC1 → BC3 → Auto 循环，草稿与实际纹理摘要都能显示 BC1。
项目重开时，常见预设匹配和 cooked 格式解析均识别 BC1。自定义采样、mip 意图、规则图集和显式 AssetId 沿用既有恢复流程。
Automatic 的选择策略、透明输入拒绝、资源事务、公开数据布局和资源 schema 均保持原样。

## 集中验证

| 验证项 | 结果 |
| --- | --- |
| 主仓 Debug Editor、Editor tests、Editor App tests 增量构建 | 三个 target 均编译链接成功 |
| `tina_editor_tests` | 147 项完成，0 failure、error、disabled、skip，退出 0 |
| `tina_editor_app_tests` | 45 项完成，0 failure、error、disabled、skip，退出 0 |
| BC1 无窗口专项 | 112 项检查，0 失败，退出 0 |
| Core 类型检查 | 1972 个源文件，0 violation |
| 资源工具类型修正的相关构建 | `tina_assetc`、`tina_catalog_validate`、`tina_asset_tests` 均退出 0 |
| `AssetCliJsonReportTest.*` 与 `AssetCliUtf8ArgumentsTest.*` | 14 项完成，0 failure、error、disabled、skip，退出 0 |
| 完整 SDK 图的 Release Editor 增量构建 | `tina_editor_desktop` 退出 0 |
| Release 候选短运行 | 2D、3D 各 70 帧，报告均为 `status=ok`，退出 0 |
| 正式安装路径短运行 | 2D、3D 各 70 帧，报告均为 `status=ok`，退出 0 |

两套 Editor GoogleTest 由现有 runner 直接启动 executable，只选择对应 target，没有运行 CTest。
无窗口专项使用真实 PNG、导入 pipeline、Catalog 和 Editor 设置恢复函数，另通过 Retained UI facade 调用真实 Inspector 命令。
临时头文件副本只增加 friend 声明供探针读取私有状态，产品头没有增加测试入口。

专项覆盖 BC1 默认设置、Linear / Point / Mirror / 无 mip、Point / Clamp 的 2×2 图集、1×1 图片的两种 mip 意图和显式稳定 AssetId，
并对照 BC3、RGBA8、Automatic。每组检查导入状态提交、cooked 格式、重开设置恢复、干净复用和元数据字节不变。
Inspector 检查压缩循环、实际 BC1 摘要、草稿隔离、Revert 和无变化 Apply。
半透明源图请求 BC1 时拒绝导入，原 Catalog 包和状态字节保持不变，改用 BC3 后重试成功且纹理 AssetId 保持。

旧库对照已复现 BC1 被识别为错误压缩格式，以及默认 BC1 设置重开时返回 `Unrecognized media import settings in project metadata`。
旧版探针随后因其手工资源描述不合法而停止，未将整组旧版专项登记为完成。修复版使用更正后的资源浏览器构建方式和全新输入目录，完成上述 112 项检查。

首次集中构建的类型门禁发现上一轮资源工具代码中的三处 `std::size_t`。提交 `1a96557e` 统一为 `Core::usize`，
随后只补做直接相关构建和 14 项回归，类型门禁归零。Release 构建另有运行依赖脚本的路径规范化 CMake 开发警告，构建退出 0。

## 安装核对

只替换正式路径下的 `TinaEditor.exe`。13 个 Editor 依赖 DLL 与候选逐一比较，SHA256 全部相同，无需替换。
SDK 的双配置 `Tina.lib`、双配置 manifest、依赖清单及两款资源 CLI 的字节数与 SHA256 均保持本轮基线，游戏消费者无需因本次 Editor 更新重新链接。
因此保留核心版本号和 Build ID，以 Editor 源码提交及可执行文件 SHA256 标识本次更新。

更新脚本首次调用文件替换时，PowerShell 将空备份路径绑定为空字符串，替换未执行，原编辑器保持原哈希。
脚本改用明确备份路径，并核对已生成备份、候选和原文件后继续完成替换。正式路径复验通过后才清除备份，最终无 pending 文件。

## 清理与保留资源

清理脚本先预览，再核对功能提交已合入并推送、工作树无改动、目标为指定绝对路径、树内无 reparse point，且没有使用这些目录的进程。
已保留聊天归档恢复引用。未触及其他会话此前被自动审批拒绝删除的目录。

| 回收对象 | 清理前字节 | 清理后字节 |
| --- | --- | --- |
| `D:/Tina-editor-bc1-53b9f513` 功能工作树 | 8316686 | 0，路径不存在 |
| `D:/Tina-editor-bc1-check-e7299639` 探针、输入、短运行目录和切换备份 | 375318046 | 0，路径不存在 |
| 本轮两份独立 Editor 诊断目录 | 103 | 0，两条精确路径均不存在 |
| 合计 | 383634835 | 0 |

两份诊断日志已复制到证据目录，自动生成的两份候选 Catalog 临时根也已核验不存在。
功能分支 `codex/editor-bc1-import` 已删除。以下两棵当前构建树保留，供 Editor 与完整 SDK 增量构建复用。

| 保留路径 | 本轮前字节 | 本轮后字节 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | 11904732908 | 11949395925 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | 7062186072 | 7062187237 |

收尾查询的编译、链接、CMake、Editor、测试及探针进程匹配数为 0。
本轮 container、volume、image、子 agent 创建数均为 0。一次性构建缓存随探针目录删除，两棵登记的常驻树缓存保留。
本机原始日志、探针源码、更新与清理脚本、资源记录保存在 `out/verification/editor-bc1-e7299639/`，未加入版本控制。

## 验收边界

本轮未进行真实鼠标、键盘、输入法人工验收，未进行 BC1 GPU 像素比较或帧率、内存峰值基准。
历史资源 CLI 退出 0 且 stdout/stderr 为空的间歇问题仍未定位，见 [原始诊断记录](asset-cli-json-diagnostics-windows.md)。
其他会话在 `src/audio/CMakeLists.txt`、`src/core/hash/ContentHashDigest.cpp` 和 `src/platform/html5/Html5Platform.cpp` 的三处未提交修改保持接手时哈希，未纳入本轮提交。
