# BC1 GPU 验证与 Direct3D 上传边界修复

2027-01-01 在 Windows x64、MSVC 19.50 和真实 D3D11 backbuffer 上补齐安装 SDK 的纹理像素验证。
本轮承接 [Editor BC1 验收](editor-bc1-import-windows.md) 中明确未做的 GPU 检查，
修复了非整块 BC 基础尺寸导致的原生上传崩溃，并更新本机完整 SDK。

## 原始复现与修复

原正式 SDK 为 0.6.0，Build ID `bfc0fe4ad113869b1c42a0dae855813f40951e327107f9b15e45205e16320ead`。
独立安装消费者使用 PNG、公开 cooked 上传接口和 Sprite2D，显式请求 D3D11。
8×8 BC1 的 mip 开关与全部 RGBA8 对照通过，5×3 和 1×1 BC1 的四个进程均以
`3221225477`（`0xC0000005`）退出，stdout 和 stderr 均为空。四次崩溃均保留为失败。

Direct3D BC 资源要求基础宽高为 4 的倍数。原实现只调用 `bgfx::isTextureValid`，
该接口不接收宽高，无法过滤这些无效创建。提交 `d31de341` 在私有上传入口分配内存和
调用 bgfx 之前，对 D3D11/12 的 BC1、BC3、BC7 执行尺寸检查，返回
`RenderErrorCode::InvalidTextureUpload`。错误消息说明应使用 RGBA8 或补齐源图尺寸。
合法基础层的 2×2、1×1 尾部 mip 继续允许，其他后端保持原有检查策略。

没有修改第三方 bgfx、公开 API、公开数据布局或资源 schema，也没有自动改变资源格式。
Cooker 能表示非整块逻辑尺寸，调用方仍需遵守目标 GPU 后端的创建限制。

## 验证入口与环境

- 当时的 `Bc1GpuProbe.cpp` 只链接安装的 `Tina::GameSDK`，通过
  `Desktop::CreateEngine`、`IGameState`、cooked 上传和 Sprite2D 实际提交画面。
- 当时的 `check_bc1_gpu.py` 生成独立 PNG，调用安装版资源工具，解码 cooked payload 并比较 GPU 读回。
  独立 BC1 解码器检查 RGB565 端点、selector、块行顺序、填充裁剪和 alpha。
- 固定 Linear 色彩空间、Point/Clamp、ambientScale=1，显式 D3D11，放大区域为 256×256 物理像素。
  比较时避开 texel 边界附近 1.5 物理像素，容许每 RGB 通道最多 1 级硬件取整差异。
- mip 输入另缩至 1 个物理像素，与最后一级 1×1 mip 比较。无 mip 不冒充缩小过滤验收。
- 显示设备清单包含 Intel Iris Xe（驱动 `27.20.100.9415`）和 GameViewer Virtual Display Adapter。
  本轮未直接查询实际选中的 DXGI adapter 身份。

后续 BC3 专项将共用入口迁到 `tests/sdk_consumer/BcTextureGpuProbe.cpp` 与
`tools/validation/check_bc_texture_gpu.py`。当前命令见 [测试说明](../testing.md#bc1--bc3-安装-sdk-的-gpu-像素专项)，
本页历史矩阵和原始数据保持不变。

## 集中验证结果

| 项目 | 结果 |
| --- | --- |
| 独立 BC1 解码器自测 | 6 项通过 |
| Core 类型检查 | 1973 个源文件，0 violation |
| 主树 Debug `tina_render_bgfx_tests` 增量构建 | 退出 0 |
| `BgfxTexture2DUploadContractTest.*` | 18 项通过，0 failure、error、disabled、skip |
| 完整 SDK Debug/Release 构建及 Release Editor | 均退出 0，使用同一常驻 SDK 树串行增量构建 |
| 候选和正式路径的外部消费者 | 两处各完成 Debug/Release configure、build 和 archive identity probe，均退出 0 |
| 安装头边界与内容检查 | 两处各验证 388 个公开头，无第三方泄漏，文件哈希全部符合 manifest |
| 候选 Release D3D11 GPU 矩阵 | 16 个场景通过，含 12 个像素场景和 4 个安全拒绝场景 |
| 正式路径 Release D3D11 GPU 矩阵 | 全新消费者构建，16 个场景通过，分类同上 |
| 候选和正式路径的 Release Editor | 两处各完成 2D、3D 各 70 帧，报告 `status=ok`，退出 0 |

矩阵对 8×8、12×8、5×3、1×1 图片分别组合 RGBA8/BC1 与 mip 开/关。
12×8 另外覆盖非 2 次幂但满足 BC 块尺寸的输入。每套矩阵分别比较 694504 个放大像素，
最大通道误差实测为 0，5 个末级 mip 像素也全部精确匹配。RGBA8 基础层同时逐像素符合源 PNG。
四个负向场景检查指定错误原因、1 帧正常退出、没有生成 PPM 和没有纹理退役记录，单独登记为 rejection。

18 项上传契约测试包括 D3D11/12、BC1/BC3/BC7、多个无效基础尺寸、合法 12×8、
RGBA8 小图、尾部 mip 和其他后端策略。该部分使用 fake backend，不能替代 BC3/BC7 或 D3D12 实机证据。

最初一次验证脚本遗漏 `--source-root`，资源工具正常返回 2。补齐 provenance 参数后才取得上述旧版 GPU 复现。
第一次候选 configure 使用仅含 `sdk` component 的不完整暂存目录，因缺少预编译依赖失败。
改用现有 `InstallFullSdk.ps1` 补齐依赖与 Release Editor 后，复用消费者目录完成验证。首次失败日志均保留。
运行依赖打包仍有既有 CMake CMP0207 开发警告，构建退出 0。

## 本机发布身份

| 项目 | 实测值 |
| --- | --- |
| 修复源码截止 | `d31de341` |
| 正式安装根 | `D:/ProgramData/Tina` |
| 核心版本 | `0.6.0` |
| 双配置 Build ID | `ebeeeed14533350e59f626a59c90781656317e66da8210fc37e44e2b521cfed7` |
| Debug `Tina.lib` SHA256 | `4a408875c514b71cda1d07db93e24e366536a6e32868e9a8acdd1c22d4a05f9a` |
| Release `Tina.lib` SHA256 | `a43565fcacc40f73038bceefd07cb00680fe477ab1364e26a5aef9eb8ed36ee6` |
| 完整安装文件 | 1463 个，810586442 字节，正式路径全部逐个匹配候选哈希 |
| Release Editor 字节 | `13802496` |
| Release Editor SHA256 | `62585b20c814371b2653d10c3e814e2ff15a01455c4e2c98a63f6ce1512724a1` |

公开头与完整 feature 集和旧版一致，因此沿用 0.6.0，以新 Build ID 标识后端修复。
发布前已核对 Release Editor、shaderc、资源工具、字体、DLL 与预编译依赖齐全，文件集没有缺项。
切换采用同盘目录移动，保留原安装供回滚，随后从正式路径重新完成全部外部验证。
游戏会话已收到切换完成通知。已有静态链接游戏须重新链接才能得到修复，项目 API 无需迁移。

## 资源收尾

原始失败、构建日志、双配置身份、PPM、payload、进程双流、发布及清理脚本保存在
`out/verification/bc1-gpu-7df410d2/`，未加入版本控制。

`cleanup-bc1-gpu.ps1` 先预览，再核对正式 SDK 身份和归档哈希、功能提交已合入并推送、
功能工作树无改动、目标绝对路径、无 reparse point 和无使用进程，之后才执行清理。
删除功能树前保存聊天恢复引用 `7674fc15507ef0ea8aceedc748bcccc44f3c8160`，再解绑并移除工作树。

| 回收对象 | 清理前字节 | 清理后字节 |
| --- | --- | --- |
| `D:/Tina-bc1-gpu-54ec4822` 功能工作树 | 3259819 | 0，路径不存在 |
| `D:/Tina-bc1-gpu-check-7df410d2` 外部构建、旧 SDK 回滚备份及临时输入 | 1202838073 | 0，路径不存在 |
| 本轮四份 Editor 临时诊断目录 | 208 | 0，四条精确路径均不存在 |
| 合计 | 1206098100 | 0 |

四份诊断日志已复制到证据目录并校验哈希。两套 GPU 矩阵各自自动回收了 10708 字节临时 Catalog，
均核验临时根不存在。功能分支 `codex/bc1-gpu-validation` 已删除，
原正式 SDK 的备份已随本轮临时目录一并删除。没有重试其他会话此前被自动审批拒绝删除的目录。

| 保留的常驻增量构建树 | 本轮前字节 | 本轮后字节 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | 11949395925 | 11950416974 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | 7062187237 | 7063821232 |

收尾查询的编译、链接、CMake、Editor、测试和探针进程匹配数为 0，探针对应的系统 crash dump 匹配数为 0。
本轮未创建 container、volume、image、子 agent、helper 或 watchdog。临时构建缓存随外部构建目录删除，
两棵当前常驻构建树及其缓存保留以供后续增量开发，原始证据与历史探针源码不作为缓存删除。

## 验收边界

本轮没有 BC3/BC7、D3D12、OpenGL/Vulkan/Metal 的真实 GPU 像素验收，
没有 sRGB、UI Image、真实鼠标键盘、输入法人工验收，也没有帧率或内存峰值基准。
Debug 仅验证构建、安装内容和外部归档身份，完整 GPU 矩阵使用 Release。
[历史 CLI 空输出问题](asset-cli-json-diagnostics-windows.md) 仍未定位，不能因本轮 GPU 验证通过而宣称已解决。
三处其他会话的跨平台未提交修改保持接手时哈希，未纳入本轮提交。
