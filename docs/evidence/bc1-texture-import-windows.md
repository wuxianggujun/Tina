# BC1 源纹理导入与 Windows SDK 发布记录

本页记录 2027-01-01 在 Windows x64 / MSVC 19.50 上完成的 BC1 不透明源纹理导入验证及本机 SDK 切换。验证范围覆盖导入、Catalog 读回、安装包完整性和外部链接。

## 交付身份

| 项目 | 实测值 |
| --- | --- |
| SDK 源码截止提交 | `5640faf30063644edece369435cdc4ec3f5b0c9b` |
| 功能原始提交 | `07d8823d489bbc159e5ab3751903b887c7500ba1` |
| 正式安装目录 | `D:/ProgramData/Tina` |
| SDK 版本 | `0.6.0`，本轮沿用版本号，以 Build ID 标识新构建 |
| 新 Build ID | `bfc0fe4ad113869b1c42a0dae855813f40951e327107f9b15e45205e16320ead` |
| 原 Build ID | `208b30af8f7c16eff3615ba15a85df4c0b3c3f9dad2be4ce8f714ddae9c25045` |
| Debug Tina.lib SHA256 | `d0997d9057a4c70b5170d81dc41abb58d595e4181ece5f6de1d8664acb1acc27` |
| Release Tina.lib SHA256 | `82bdfbd47d04dd8897eba595496bfecb198212cb1c5e77e02706cea671e82f66` |
| 安装版编辑器 | `D:/ProgramData/Tina/TinaEditor/TinaEditor.exe`，Release |

正式包来自完整 SDK 构建图。与原安装的能力清单逐项比较一致，保留 Physics3D、NetworkTls、Tracy、多渲染后端及 GLSL/SPV/DXBC/ESSL/MTL shader profiles。两种配置的归档和全部 388 个公开头均已按各自 manifest 核对 SHA256，公开头第三方边界扫描通过。

## 导入行为

- 公开 API 新增 `TextureImportCompression::Bc1`，CLI 新增 `--texture-compression bc1`。
- 仅接受全部 alpha 为 255 的源图。透明与半透明输入返回 `InvalidCatalogConfig`，错误说明建议使用 BC3 或 RGBA8。
- 使用既有 `Texture2DPixelFormat::Bc1Rgba`，每个 4×4 块为 8 字节，端点和 selector 保证不透明输入使用不透明颜色。
- 覆盖非整块边缘、mip、取消、派生缓存、增量导入、失败后的恢复重试。切换 BC1/BC3 保持原纹理 AssetId。
- `Automatic` 继续使用既有 RGBA8/BC3 选择策略。枚举追加到末尾，现有值、公开结构布局及 wire schema 保持原样。
- 现有 SDK 调用可继续使用。本轮 BC1 设置通过公开 API 和 CLI 使用，Editor 压缩选择面板尚未增加 BC1 项。

后续 Editor 已接入 BC1 的选择、实际格式显示与重开恢复。当前操作方式见 [Editor 纹理导入](../editor-2d.md)，
相应验证范围见 [Editor BC1 导入设置](../testing.md#editor-bc1-导入设置)。本页其余内容保留为首次 SDK 发布时的记录。
后续 Editor 更新的实际结果见 [Editor BC1 验收](editor-bc1-import-windows.md)。

详细用法见 [资源文档](../resources.md) 与 [公开 API](../public-api.md)。

## 已执行验证

| 验证项 | 结果 |
| --- | --- |
| 主树 Debug 增量构建 | `tina_asset_tests`、`tina_assetc`、`tina_catalog_validate`、`tina_core_type_check` 均退出 0 |
| 主树相关 GoogleTest | 67/67，通过，0 failure、disabled、error |
| 完整 SDK Debug 构建 | `tina_sdk_install_artifacts`、`tina_asset_tests` 退出 0 |
| 完整 SDK 新增回归 | 8/8，通过，0 failure、disabled、error |
| 完整 SDK Release 构建 | `tina_sdk_install_artifacts`、`tina_editor_desktop` 退出 0 |
| Core 类型边界检查 | 1968 个文件，0 violation |
| 暂存外部消费者 | Debug/Release 的 BC1 probe 和 archive identity 均通过 |
| 正式路径外部消费者 | Debug/Release 的 BC1 probe 和 archive identity 均通过 |
| 正式路径 CLI 专项 | 两种消费者配置分别完成导入、读回、复用、格式切换、拒绝 alpha、恢复重试和再次复用 |

GoogleTest 直接运行测试程序。主树使用过滤器 `TextureBc1ImportTests.*:MediaCookTests.*:TextureMipChainTests.*:SourceImportProbeTests.*:AssetGpuTextureTests.*`，完整 SDK 使用 `TextureBc1ImportTests.*:MediaCookTests.Bc1*`。后者与前者有覆盖重合，分别记录各构建图的结果。

外部验证将 [SDK consumer 源码](../../tests/sdk_consumer/) 复制到独立发布目录，以 `find_package(Tina 0.6.0 EXACT CONFIG REQUIRED COMPONENTS GameSDK)` 配置，只链接安装后的 `Tina::GameSDK`。配置限定为正式提供的 Debug 和 Release，并检查安装目标路径。新入口由 [Bc1TextureImportProbe.cpp](../../tests/sdk_consumer/Bc1TextureImportProbe.cpp) 实际调用。

[CLI 专项](../../tools/validation/check_assetc_bc1_import.py) 同时导入一张 BC1 图和一张 RGBA8 图，确认格式切换时只重导入变化单元，另一单元继续复用。5×3 图的 payload 大小如下，包含 v2 头及 mip 描述。

| 设置 | payload 字节 |
| --- | --- |
| BC1，完整 mip 链 | 88 |
| BC3，完整 mip 链 | 120 |
| BC1，关闭 mip | 56 |

每次 CLI 专项的生成文件为 4127 字节，退出后均核验临时目录不存在。

## 发布过程中的问题与限制

1. 首次外部 CMake 生成使用了 Visual Studio 默认的四种配置，其中 MinSizeRel 和 RelWithDebInfo 没有安装归档。验证脚本已明确限制为 Debug/Release，随后配置与链接通过。
2. 暂存 Release 检查和首次正式路径 Debug 检查各出现一次 `Expecting value: line 1 column 1 (char 0)`。初次日志未记录完整子进程输出，尚未确定异常来自哪一次命令及其原始输出。首次正式切换因此自动恢复原 SDK，恢复结果已核对。
3. 随后增加只读的子进程 stdout/stderr 诊断，连续 10 次定向复验、全新外部消费者验证和最终正式路径双配置验证均通过。该间歇解析现象的根因仍待定位，当前记录保留为已知问题。正式 SDK 按最终门禁结果完成切换，游戏会话已收到恢复构建通知。
4. 本轮未执行 GPU 画面验收、Editor 真实交互验收或新增 2D/3D smoke，也未将这些范围登记为通过。

后续已将子进程原始输出诊断合入共享 Python 检查器，并捕获一次安装版 `tina_assetc` 退出 `0`、
stdout/stderr 均为空的失败。13 项检查器回归和后续正式路径专项通过，根因仍待定位，
详见 [Windows 资源 CLI 输出诊断记录](asset-cli-json-diagnostics-windows.md)。

## 清理与资源核验

清理脚本先预览，再验证正式安装的双配置身份与归档哈希，确认目标为预期的 D 盘绝对路径、无 reparse point、无使用进程、功能工作树干净且已合并后执行删除。未重试其他会话此前被自动审批拒绝的目录。

| 回收对象 | 清理前字节 | 清理后字节 |
| --- | --- | --- |
| `D:/Tina-bc1-sdk-bfc0fe4a`，含旧 SDK 备份及三个消费者构建目录 | 949771257 | 0，路径不存在 |
| `D:/Tina-asset-bc1-86e18926`，已合并的功能工作树 | 7402432 | 0，路径不存在 |
| 合计 | 957173689 | 0 |

功能分支 `codex/asset-bc1-import` 已删除。以下两棵当前增量构建树保留，以供后续 Editor 和完整 SDK 集成复用。完整 SDK 构建仍绑定其独立源码工作树。

| 保留路径 | 字节 | 用途 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | 11904732908 | Editor / 2D 常驻增量构建 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | 7059670665 | 完整 SDK Debug/Release 增量构建 |

本轮编译、测试及消费者会话均已结束，相关进程匹配数为 0。container、volume、image、子 agent 本轮创建数均为 0。消费者构建缓存随三个临时目录删除，上述两棵当前构建树的缓存保留。

本机原始日志、发布辅助脚本和资源记录保存在 `out/verification/bc1-import-07d8823d/`，未加入版本控制。其他会话在 `src/audio/CMakeLists.txt`、`src/core/hash/ContentHashDigest.cpp`、`src/platform/html5/Html5Platform.cpp` 的未提交修改保持原哈希，未纳入本轮提交。
