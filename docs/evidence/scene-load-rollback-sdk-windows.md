# Windows 安装 SDK 场景加载失败回滚

## 结论与范围

安装在 `D:/ProgramData/Tina` 的正式 SDK 0.6.0 已通过本项消费者验证。
`loadWorld2DSceneFromFile()` 在索引构建返回失败或 gameplay 字节复制抛出一次性分配异常时，
会撤销本次创建的实体，保留原有实体，并允许立即在同一 World 重试。
本轮只增加独立消费者、运行说明和证据，Runtime、Editor、公开 API、schema 和安装目录均未改动。
因此不重新发布 SDK，不增加版本号，也不重复此前颜色与 BC 纹理验证。

本项不证明持续内存耗尽、C allocator、任意用户回调异常、3D 场景、Editor 真实交互或性能指标。
World 可以保留准备好的空闲空间，新实体被销毁后 generation 和 revision 无须恢复原值。

## 安装身份与环境

- Windows 11 `10.0.26200`，x64
- CMake 4.5.1，Visual Studio 18 2026，MSVC `19.50.35728.0`
- Python 3.13.0 只作进程管理和独立报告检查
- SDK 版本 `0.6.0`
- Build ID `ebeeeed14533350e59f626a59c90781656317e66da8210fc37e44e2b521cfed7`
- Debug `Tina.lib` 为 337,134,266 字节，SHA256 `4a408875c514b71cda1d07db93e24e366536a6e32868e9a8acdd1c22d4a05f9a`
- Release `Tina.lib` 为 53,307,258 字节，SHA256 `a43565fcacc40f73038bceefd07cb00680fe477ab1364e26a5aef9eb8ed36ee6`

消费者只通过 `find_package(Tina 0.6.0 EXACT CONFIG REQUIRED COMPONENTS GameSDK)` 和
`Tina::GameSDK` 编译、链接，不包含源码树或第三方头。CMake 预期身份与实际归档的 `Core::buildInfo()` 必须一致。
SDK 构建源码点 `d31de341` 至本轮基线 `e0b8beee` 的 `include/tina/scene`、`src/scene` 和
`src/asset_format/World2DSnapshot.cpp` 无提交差异。主树原有三处未提交文件未纳入消费者。

## 代码和验证方法

消费者为 `tests/sdk_consumer/SceneLoadRollbackProbe.cpp`，target
`tina_sdk_scene_load_rollback_probe` 默认不构建。完整复现命令见[测试说明](../testing.md#安装-sdk-的场景加载失败回滚)。
临时构建目录是 `D:/Tina-sdk-scene-check-e0b8beee`，与任何常驻 CMake binaryDir 分离。
没有重新构建引擎或 Editor，没有运行 GoogleTest、CTest、sample、GPU 或产品 gate。

每个配置分别运行普通场景和带三级 Prefab 的场景，各使用初始预留 0 和 128。
场景含 70 个 authored 节点，Prefab 另展开三个节点，gameplay 固定为 3,071 字节。

1. 创建并发布原有三个实体，包含父子关系、metadata、Marker 和 Camera，并保留一个旧失效 ID。
2. 成功基线记录可注入的分配次数，再对每个位置注入一次 `std::bad_alloc`。
3. 注入点同步保存 World 中的 ID，用于辨认本次创建且后来撤销的实体。
4. 失败返回后检查原实体的 ID、组件地址、metadata、local/world transform、父级和序列化字节。
5. 在同一 World 立即重新加载，检查索引、重名查询、gameplay 全部字节和 Prefab 后代。
6. 确认失败场景的 ID 在重试后仍无效，再显式卸载新场景并核对原有数据。
7. World 和结果 owner 析构后，受跟踪的存活块数与字节数必须都为 0。

替换分配器仅存在于该单进程消费者。文件读取的默认 PMR 和 World 的显式 PMR 进入同一计数器，
普通 C++ 分配也参与统计。一次错误注入之后允许错误构造和回滚继续分配。
MSVC Debug 不对与 `std::_Container_proxy` 同大的 16 字节分配注入错误，
也包括同尺寸的普通数据分配。这些块仍参与泄漏统计。Release 没有该豁免。
Debug 各基线分别记录 172、172、182、182 次此类分配。

## 最终结果

下表的可注入失败点、索引失败、gameplay 失败和创建后失败数在 Debug 与 Release 一致。
每个失败点均返回错误，原有实体检查通过，随后立即重试成功。

| 场景 | 初始预留 | 失败点／立即重试 | 索引失败 | gameplay 复制失败 | 新实体创建后的失败 |
| --- | --- | --- | --- | --- | --- |
| 普通 | 0 | 175 | 12 | 1 | 13 |
| 普通 | 128 | 164 | 12 | 1 | 13 |
| 三级 Prefab | 0 | 184 | 12 | 1 | 14 |
| 三级 Prefab | 128 | 173 | 12 | 1 | 14 |
| 每配置合计 | | 696 | 48 | 4 | 54 |

两个配置合计 1,392 个失败点和 1,392 次立即重试，八次成功基线。
后期索引和 gameplay 失败均保留 `CoreErrorCode::OutOfMemory`。
Debug 与 Release 执行耗时分别为 4.496 和 0.683 秒，仅记录本次测试墙钟，不构成性能基准。
受跟踪的临时分配峰值分别为 188,745 和 185,713 字节，不代表进程 RSS。
所有 trial 在 owner 析构后的存活分配均为 0。

- Debug 消费者 SHA256 `27579e1751204f0a3576f510a1de6cbc401f1003a9d63b7dc7f2e7e28cea9969`
- Release 消费者 SHA256 `a7325f42c7bac944a0a37c5ca498e86dd6052226cb79ed341ec4cc216b5fb7e0`

独立 Python 检查器核对了每个 case 的连续失败序号、报告行数、索引与 gameplay 失败数、
SDK 身份、原有实体数量、撤销 ID 数量和 3,071 字节复制请求。

## 首次失败与修正

首次 configure 和两配置编译成功。后续三种测试器问题均保留了原始输出。

- 初版 PMR adapter 未限定辅助函数名，调用解析至基类 `allocate()`，在进入加载验证前递归栈溢出，
  Debug 返回 `3221225725`。已改为完整限定 `AllocationProbe::allocate()`。
- 对 MSVC Debug 的 16 字节 STL 迭代器 proxy 注入错误会穿过 `noexcept` 构造并触发 `terminate`。
  该次进入 CRT abort 对话框，已核验路径后停止我方 PID 14736。
  之后将诊断定向到 stderr，避免阻塞测试，并通过失败位置 1、16 字节及 `bad allocation` 记录核实原因。
  最终采用上文公开的 Debug 同尺寸注入豁免，没有放宽 SDK 错误处理。
- 初版将 gameplay 设置为 8,191 字节，用裸分配大小辨认阶段时遗漏 MSVC 大块分配对齐开销，
  Release 在完成第一组 176 次失败与重试后，由检查器拒绝该阶段标记。
  最终 fixture 改为低于对齐阈值的 3,071 字节，独立检查到复制失败。

源码集中修正后，仅增量重建受影响的外部消费者并复验，没有重复 configure 或引擎构建。
本轮没有发现需要修改 Runtime 或重新发布 SDK 的缺陷。

## 原始证据

本机目录 `out/verification/scene-rollback-e0b8beee/` 保留以下记录，不默认提交原始产物。

- `configure.log`、各配置的首次与增量 build 日志
- `processes.json`、`processes-retry.json`、`processes-diagnostic.json`、`processes-scoped.json`
- `run-debug-diagnostic.log` 及各次 run 日志
- `debug-scoped/summary.json`、`debug-scoped/trials.jsonl`
- `release-scoped/summary.json`、`release-scoped/trials.jsonl`
- `checked-results.json`、`resources-before.json`
- `old-generated-audit.json`，包含旧缓存的文件指纹及保留源码指纹

## 集成与清理

实现和验证记录已在 `da1411c1` 合入 `dev` 并推送，本地、`origin/dev` 和 GitHub 远端当时一致。
Core 类型检查覆盖 1,975 个第一方源码文件，0 violation。被测最终源码 `964a0e90` 到
`da1411c1` 只增加文档，消费者和 CMake 未变。原有三处未提交修改的哈希始终相同，未纳入本轮提交。

随后执行一次性 `cleanup-scene-rollback.ps1`。先验证精确绝对路径、无 reparse point、
干净且已推送的功能树、CMake source 绑定、两配置探针哈希、SDK 身份和占用进程。
旧生成目录逐文件对照先前审计的大小与 SHA256，并保留对应源码指纹。
脚本首次预览遇到 Windows PowerShell 的 hashtable 属性统计错误，尚未执行删除，
改用 `PSCustomObject` 后预览和执行均退出 0。

| 已删除目录 | 删除前字节 | 删除后字节 |
| --- | --- | --- |
| `D:/Tina-sdk-scene-e0b8beee` | 4,785,007 | 0 |
| `D:/Tina-sdk-scene-check-e0b8beee` | 47,802,022 | 0 |
| `D:/Tina-glyph-consumer-d066a8f4/b` | 506,578 | 0 |
| `D:/Tina-sdk-pixel-grid-Rseq1DtE/build` | 5,879,107 | 0 |
| `D:/Tina-sdk-texture-check-KFpZQB3F/build` | 5,663,115 | 0 |
| `D:/Tina-sdk-pixel-grid-Rseq1DtE/install` | 5,008,896 | 0 |
| `D:/Tina-sdk-texture-check-KFpZQB3F/consumer install` | 4,989,156 | 0 |
| 合计 | 74,633,881 | 0 |

七处目录均确认不存在。五处历史目录只含经 CMakeCache 和安装清单识别的可再生消费者生成物，
对应源码和原始日志保留，源码指纹在清理后再次匹配。功能分支 `codex/sdk-scene-rollback` 已删除，
worktree 关联归档到已推送恢复引用 `da1411c171ad070d903967078a0b29122a3630b8` 后解绑。

正式安装的两配置 manifest、归档以及 `tina_assetc.exe` 哈希在前后清单中相同，未切换 SDK。
两棵常驻 build tree 本轮未写入，清理前后大小一致，继续用于增量开发和发布。

| 保留的常驻树 | 字节 | 原因 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | 11,950,416,974 | Editor 增量开发 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | 7,063,821,232 | SDK 增量发布，绑定源码树仍保留 |

资源状态为本轮临时 buildTree 和 CMake cache 已回收，匹配编译／测试／探针进程为 0，
未创建 container、volume、image、agent、helper 或 watchdog。本轮相关后台任务均已退出。
其他历史源码、脚本和原始证据保留，没有宣称全盘清空 D 盘。
`D:/Tina-editor-remove-check-948c4ad8` 与主仓 `out/asset-pointer-check-a8ktfj3k`
保持原状，没有重试其他会话已被自动审批拒绝的删除。

最终资源与删除结果见 `resources-final.json`、`cleanup-plan.json` 和 `cleanup-result.json`。
已向用户指定的 Editor 会话发送范围、集成和交还通知。消息工具接受投递，
该会话执行遇到额度错误，不能据此声称对方已确认接手或已完成新的编辑器工作。
