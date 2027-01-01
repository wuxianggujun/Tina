# BC3 安装 SDK 的透明混合像素验证

2027-01-01 在 Windows 11 x64 上完成安装版 0.6.0 的 D3D11 专项。功能提交为 `f399fe51`。

本轮承接 [BC1 GPU 记录](bc1-gpu-windows.md) 中尚缺的 BC3 真 GPU 验收，
范围为安装 SDK 的 PNG cook、cooked 上传、Sprite2D 透明混合和帧读回。
不修改 Runtime、Editor、公开 API、资源 schema 或安装目录，不重复 BC1 发布。

## 设计与入口

- 共用探针为 `tests/sdk_consumer/BcTextureGpuProbe.cpp`，外部 target 为 `tina_sdk_bc_texture_gpu_probe`。
  只链接安装的 `Tina::GameSDK`，显式请求 D3D11。
- `tools/validation/check_bc_texture_gpu.py --compression bc3` 使用独立 BC3 解码器，
  检查 RGB565 颜色、两种 alpha 调色板和 48 位 selector。旧 BC1 入口已迁到同一工具，
  通过 `--compression bc1` 单独选择，未保留转发别名。
- 8×8、12×8、5×3、1×1 RGBA PNG 分别组合 RGBA8/BC3 和 mip 开/关，共 16 场景。
  BC3 只接受前两组基础尺寸，后两组必须以 `InvalidTextureUpload` 正常拒绝并结束进程。
- 使用 Linear、Point/Clamp、ambientScale=1 和不透明白色背景，按独立解码后的源 alpha 计算混合 RGB。
  同时检查未绘制背景、三类 alpha 的实际比较数量和最后一级 1×1 mip。
  每通道容许 1 LSB 的硬件取整差异。

## 集中验证结果

| 范围 | 结果 |
| --- | --- |
| BC1/BC3 解码与像素检查器回归 | 16 项通过，0 failure/error，0.011 秒 |
| Core 类型检查 | 1973 个文件，0 violation |
| 独立消费者 Release configure/build | 退出 0，CMake 4.5.1、MSVC 19.50.35728.0 |
| 正式安装路径 D3D11 矩阵 | 16 场景通过，12 个像素场景、4 个安全拒绝场景 |
| 放大像素 | 694504 个，最大 RGB 通道误差 1 LSB，符合预设容差 |
| BC3 不透明像素 | 27840 个 |
| BC3 全透明像素 | 55680 个 |
| BC3 半透明像素 | 139200 个 |
| 末级 1×1 mip | 5 个像素均精确匹配，包含 2 个 BC3 和 3 个 RGBA8 |

RGBA8 cooked 基础层逐像素匹配源 PNG。负向场景检查指定错误原因、1 帧正常退出、
没有 PPM 和没有纹理退役记录。每个正常场景验证上传层数、帧读回与退役成功。
检查器没有重试失败场景，本轮矩阵首次执行即通过。

外部消费者只构建一个 Release 探针，未构建引擎、Editor 或其他测试目标。
未运行 GoogleTest、BC1 GPU 矩阵或 2D/3D Editor smoke。
显示设备清单含 Intel Iris Xe `27.20.100.9415` 和 GameViewer Virtual Display Adapter，
没有直接查询选中 DXGI adapter 的身份。

## 安装身份与发布决定

| 项目 | 值 |
| --- | --- |
| 正式 SDK 路径 | `D:/ProgramData/Tina` |
| 版本 | `0.6.0` |
| 双配置 Build ID | `ebeeeed14533350e59f626a59c90781656317e66da8210fc37e44e2b521cfed7` |
| Release `Tina.lib` SHA256 | `a43565fcacc40f73038bceefd07cb00680fe477ab1364e26a5aef9eb8ed36ee6` |
| Debug `Tina.lib` SHA256 | `4a408875c514b71cda1d07db93e24e366536a6e32868e9a8acdd1c22d4a05f9a` |
| 资源工具 SHA256 | `f743c17504ce1575bfc9a0e6dfac05471f469eb930e8d2446cf848521e093547` |
| Release 探针 SHA256 | `a0b6a762fd7728896030c5db250fd5068b96f3ce61b58bb4ec024de1ea25532c` |

本轮只有验收工具和文档变化，当前正式 SDK 已通过 BC3 专项，因此没有升版、重编或重新安装。
收尾重新计算双配置 manifest、核心归档和资源工具 SHA256，全部与开工快照相同。

## 证据与清理

原始命令、退出码、PID、双流、耗时、payload、PPM 和 summary 保存在本机
`out/verification/bc3-gpu-f399fe51/`，未加入版本控制。
矩阵自动回收 `11175` 字节临时 PNG/Catalog，已核验其独立临时路径不存在。

`cleanup-bc3-gpu.ps1` 先预览，再核验已推送提交、干净工作树、SDK 和探针身份、
绝对路径、reparse point、消费者 CMake source 绑定和占用进程，随后执行精确清理。

| 回收对象 | 清理前字节 | 清理后字节 |
| --- | --- | --- |
| `D:/Tina-bc3-gpu-3792638e` 功能工作树 | 4695411 | 0，路径不存在 |
| `D:/Tina-bc3-gpu-check-f399fe51` 外部消费者构建及缓存 | 11198391 | 0，路径不存在 |
| 合计 | 15893802 | 0 |

功能提交已合入并推送，功能分支已删除。聊天工作树已归档并解绑，
恢复引用为 `f399fe51219a8af9c2d07682af321f45f020b381`。

| 保留的常驻增量构建树 | 本轮前后字节 | 保留原因 |
| --- | --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | 11950416974 | Editor 增量开发 |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | 7063821232 | 完整 SDK 增量发布 |

两棵常驻树本轮未写入，大小保持相同。编译、测试、Editor 和探针进程的收尾匹配数为 0。
本轮没有创建 container、volume、image、子 agent、helper 或 watchdog。
外部 CMake 缓存随临时根回收，原始证据保留。没有清空历史 D 盘目录，
没有重试其他会话曾被自动审批拒绝删除的路径，三处跨平台未提交修改保持原哈希。

## 验收边界

仅覆盖 Windows D3D11 的 Sprite2D、Linear 和当前压缩生产路径。
不覆盖 BC7、D3D12、其他后端、sRGB、UI Image、人工键鼠、IME 或性能基准。
已知块的两种 alpha 模式单测不能冒充两种模式均由 PNG cooker 产出并在 GPU 验证。
CLI 的[间歇空输出](asset-cli-json-diagnostics-windows.md)仍单独跟踪。
