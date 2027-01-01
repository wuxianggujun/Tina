# BC7 已知块的安装 SDK GPU 验证

2027-01-01 在 Windows x64 完成正式安装版 0.6.0 的 BC7 mode 5／6 专项。
被测工具源码提交为 `07576c9d`，随后只补充结果文档。

## 范围和实现

当前 PNG 导入器没有 BC7 编码选项。已有公开 Texture2D v2 payload、recipe 和 GPU 上传支持 BC7，
本轮补齐这条现有路径的已知块验收，不新增编码器、Runtime 能力、公开 API 或资源 schema。

- 共用外部消费者为 `tina_sdk_bc_texture_gpu_probe`，只链接安装的 `Tina::GameSDK`，默认不构建。
  消费者接受 BC7，沿用 Catalog 加载、`uploadTexture2DFromCooked`、Sprite2D、帧读回和纹理退役流程。
- 新工具 `tools/validation/check_bc7_texture_gpu.py` 使用独立 Python 整数解码器，
  仅接受单子集 mode 5／6。已知字段生成预期 texel 后另行打包，固定十六进制块回归核对零值、
  白色、通道交换和 p-bit。其余模式显式拒绝，不推断为已经验收。
- mode 5 检查四种 RGBA rotation、独立颜色和 alpha 索引。mode 6 检查四种端点 p-bit 组合
  及四位索引。两个模式分别处理首像素缩短的 anchor index、端点展开与整数权重插值。
- 通过公开 `asset Texture2D` recipe 发布已知块，经安装版工具写 Catalog。
  消费者载入后的整个 payload 必须逐字节匹配输入。
- 每后端 24 场景，每种模式／变体分别以 4×4、单级和完整 mip 链运行，另有 8×8 混合块、
  12×8、5×3 和 1×1 的两种 mip 意图。后两组应以特定 `InvalidTextureUpload` 原因正常拒绝。
- 固定 Linear、Point/Clamp、ambientScale=1、不透明白色背景与 PremultipliedAlpha。
  对照放大区域和末级 1×1 mip，预设每 RGB 通道 1 LSB 容差，并要求三类 alpha 有实际比较像素。

## 集中验证结果

先完成代码和文档，再统一配置、构建和验证。没有重跑 BC1／BC3 GPU 矩阵。

| 范围 | D3D11 | D3D12 |
| --- | --- | --- |
| 总场景 | 24 通过 | 24 通过 |
| 像素场景 | 20 | 20 |
| 基础尺寸安全拒绝 | 4 | 4 |
| 放大比较像素 | 1206784 | 1206784 |
| 最大 RGB 通道误差 | 0 | 0 |
| 不透明／全透明／半透明比较像素 | 57828／58908／1090048 | 57828／58908／1090048 |
| 末级 mip 比较像素 | 10，误差 0 | 10，误差 0 |

共用和新增 Python 检查器回归 33 项通过，0 failure/error，测试计时 0.040 秒。
全新外部 Release consumer configure 和单 target build 均退出 0，使用 CMake 4.5.1、MSVC 19.50.35728.0。
两后端矩阵首次执行均通过，没有自动重试，没有放宽容差。

额外结果审计重新检查场景名称唯一性、总数、payload 哈希、SDK 身份、两类命令的 PID、
退出码和原始 JSON、拒绝场景没有 PPM，以及临时目录确已不存在。
每个成功 GPU 场景核对 24 帧正常退出、精确上传层数和退役成功。每个拒绝场景核对 1 帧退出、
没有 PPM、没有上传统计和退役记录。每个实际捕获均为 1280×800。

探针显式请求对应 API，禁用 fallback，Runtime 初始化另行核对实际后端。
本轮未运行 GoogleTest、CTest、2D/3D sample、Editor、人工键鼠或 IME 验收。

## 安装身份和发布决定

| 项目 | 值 |
| --- | --- |
| 正式 SDK 路径 | `D:/ProgramData/Tina` |
| 版本 | `0.6.0` |
| 双配置 Build ID | `ebeeeed14533350e59f626a59c90781656317e66da8210fc37e44e2b521cfed7` |
| Release `Tina.lib` SHA256 | `a43565fcacc40f73038bceefd07cb00680fe477ab1364e26a5aef9eb8ed36ee6` |
| Debug `Tina.lib` SHA256 | `4a408875c514b71cda1d07db93e24e366536a6e32868e9a8acdd1c22d4a05f9a` |
| 资源工具 SHA256 | `f743c17504ce1575bfc9a0e6dfac05471f469eb930e8d2446cf848521e093547` |
| Release 探针 SHA256 | `3827eba9cccaf330550d3393f61aee23e2ee1ae186d28253a6d261a5e042feb2` |

本轮只有验收工具和文档变化，正式 SDK 已通过本项，决定不升版、不重编引擎、不重新安装。
没有修改游戏工程，也不能据此声称游戏已经重新链接。

## 证据和临时资源

原始命令、PID、退出码、双流、payload、PPM、summary 和结果审计保存在本机
`out/verification/bc7-gpu-4b2fa3e7/`，没有加入版本控制。
两后端各自动回收 18284 字节已知块、recipe 和 Catalog，合计 36568 字节，
两个独立临时目录均已核验不存在。

## 验收边界

只覆盖当前机器、安装版 Release SDK、D3D11／D3D12 和 BC7 mode 5／6。
不覆盖其余六种 BC7 模式、PNG 到 BC7 编码、sRGB、UI Image、3D 材质、其他后端或固定负载性能。
alpha 通过白底 RGB 混合检查，不单独证明透明 render target 的 alpha 存储。
公开上传不读取源 PNG，也没有在 Runtime 引入 CPU 解压回退。
