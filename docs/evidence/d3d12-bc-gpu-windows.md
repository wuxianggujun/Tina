# D3D12 安装 SDK 压缩纹理像素验证

2027-01-01 在 Windows 11 x64 完成正式安装版 0.6.0 的专项。功能提交为 `ba5cd6a0`。

## 范围与设计

本轮承接 [BC1 D3D11 记录](bc1-gpu-windows.md)和 [BC3 D3D11 记录](bc3-gpu-windows.md)，
补齐安装 SDK 的 D3D12 上传、Sprite2D 绘制、帧读回和退役证据。
不重复运行 D3D11 矩阵，不修改 Editor、Runtime、公开 API 或安装目录。

共用探针 `tests/sdk_consumer/BcTextureGpuProbe.cpp` 显式选择 D3D11 或 D3D12，
只链接安装的 `Tina::GameSDK`。启动时校验实际归档的版本与 Build ID，输出链接配置。
显式后端禁用 fallback，Runtime 初始化另行核对实际后端与请求一致。
Python 检查器要求 `--api`，拒绝与请求不同的后端报告和跨场景 SDK 身份变化。

源码与文档完成后统一构建外部 Release 探针，运行检查器回归及 D3D12 BC1、BC3 矩阵。
每个格式使用四组 PNG，各组合 RGBA8/BC 和 mip 开/关，共 16 场景。
5×3、1×1 的 BC 基础层应正常拒绝，其他场景按独立解码的纹理像素检查。
BC3 另检查不透明、全透明和半透明的白底混合，以及最后一级 mip。

## 集中验证结果

| 范围 | 结果 |
| --- | --- |
| 独立解码、像素检查、后端选择与 SDK 身份回归 | 18 项通过，0 failure/error，0.016 秒 |
| Core 类型检查 | 1973 个文件，0 violation |
| 全新外部消费者 Release configure/build | 退出 0，CMake 4.5.1、MSVC 19.50.35728.0 |
| D3D12 BC1 矩阵 | 16 场景通过，12 个像素场景、4 个安全拒绝场景 |
| D3D12 BC3 矩阵 | 16 场景通过，12 个像素场景、4 个安全拒绝场景 |
| BC1 放大像素 | 694504 个，最大通道误差 0 |
| BC3 放大像素 | 694504 个，最大通道误差 1 LSB，符合预设容差 |
| 最后一级 1×1 mip | 两套矩阵共 10 个，均精确匹配 |

BC3 格式实际比较不透明像素 27840 个、全透明像素 55680 个、半透明像素 139200 个。
各场景均核对 PNG cook、格式、尺寸、mip 数、实际链接 SDK 身份、帧读回和退役。
RGBA8 cooked 基础层逐像素匹配源 PNG。负向场景核对特定上传拒绝原因、1 帧正常退出、
没有 PPM 和没有纹理退役记录。两套矩阵首次执行即通过，没有自动重试。

探针只构建一个 Release target，未重编引擎或 Editor，未运行 GoogleTest、D3D11 矩阵或 Editor smoke。
设备清单包含 Intel Iris Xe，驱动 `27.20.100.9415`，以及 GameViewer Virtual Display Adapter。
没有直接查询实际选择的 DXGI adapter。

## 安装身份与发布决定

| 项目 | 值 |
| --- | --- |
| 正式 SDK 路径 | `D:/ProgramData/Tina` |
| 版本 | `0.6.0` |
| 双配置 Build ID | `ebeeeed14533350e59f626a59c90781656317e66da8210fc37e44e2b521cfed7` |
| Release `Tina.lib` SHA256 | `a43565fcacc40f73038bceefd07cb00680fe477ab1364e26a5aef9eb8ed36ee6` |
| Debug `Tina.lib` SHA256 | `4a408875c514b71cda1d07db93e24e366536a6e32868e9a8acdd1c22d4a05f9a` |
| 资源工具 SHA256 | `f743c17504ce1575bfc9a0e6dfac05471f469eb930e8d2446cf848521e093547` |
| Release 探针 SHA256 | `5395ebbc62a499d926a3647eedc56782b9a2aeed1145a24bac7479f45590bacc` |

本轮只有验收工具和文档变化，正式 SDK 已通过 D3D12 专项，因此没有升版、重编或重新安装。
验证前后双配置 manifest、核心归档及资源工具的 SHA256 均相同。

## 证据与资源

本机 `out/verification/d3d12-bc-gpu-b2b4187f/` 保留命令日志、退出码、PID、双流、
payload、PPM、summary 和资源快照，未加入版本控制。
两套矩阵自动回收合计 21883 字节临时 PNG/Catalog，独立临时目录均已核验不存在。
推送核对后，`cleanup-d3d12-bc-gpu.ps1` 先预览，检查精确绝对路径、reparse point、
已推送提交、工作树未提交内容、CMake source 绑定、SDK 与探针哈希以及占用进程，再执行删除。

| 回收对象 | 清理前字节 | 清理后字节 |
| --- | --- | --- |
| `D:/Tina-d3d12-gpu-b2b4187f` 功能工作树 | 4704613 | 0，路径不存在 |
| `D:/Tina-d3d12-bc-check-b2b4187f` 外部消费者构建及缓存 | 11312284 | 0，路径不存在 |
| 合计 | 16016897 | 0 |

功能分支已删除，工作树聊天关联已归档并解绑，恢复引用为
`ba5cd6a0046b458a10c29251a63ab844411fba23`。外部 CMake 缓存随临时根回收。
原始证据保留，没有清空历史 D 盘目录，也没有重试其他会话曾被自动审批拒绝删除的路径。
三处跨平台未提交修改保持原哈希，未提交或覆盖。

| 保留的常驻增量构建树 | 验证前后字节 | 保留原因 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | 11950416974 | Editor 增量开发 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | 7063821232 | 完整 SDK 增量发布 |

两棵常驻树本轮未写入，清理后的大小仍相同。验证结束时编译、测试、Editor 和探针进程匹配数为 0。
最终清理快照存在另一个 `GamePorts/sevendays-portkit` 项目的 CMake 构建，未终止该进程。
本轮工作树和构建路径没有残留编译、测试或探针进程。
本轮没有创建 container、volume、image、子 agent、helper 或 watchdog。

## 验收边界

只覆盖当前机器、安装版 SDK、Linear、Point/Clamp 和 Sprite2D。
不覆盖 BC7、sRGB、UI Image、其他后端、人工键鼠、IME 或性能基准。
已知 BC3 alpha 调色板单测不证明 PNG cooker 在 GPU 矩阵中产出了所有 selector 组合。
CLI 的[间歇空输出](asset-cli-json-diagnostics-windows.md)仍独立跟踪，本轮没有复现。
