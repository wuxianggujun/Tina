# 安装 SDK 的 UI 与精灵颜色读回

2027-01-01 在 Windows 11 x64 完成正式安装版 0.6.0 的直接呈现颜色专项。
功能提交为 `ecc1a8af`，只新增安装消费者、检查器、回归和文档。
未修改 Runtime、Editor、公开 API、资源 schema 或安装目录。

## 范围与实现

现有 `tina_ui_image_color_probe` 在源码内通过私有设备夹具测试 D3D11。
本轮补齐公共安装 SDK 和 D3D12 路径，没有重跑既有内部测试或 BC 纹理矩阵。

`tina_sdk_direct_color_gpu_probe` 只链接安装的 `Tina::GameSDK`，使用 `Desktop::CreateEngine`、
正常 State 生命周期、root-scoped 图片 resolver、Retained UI 图片和纯色 Panel，以及 Sprite2D。
它直接上传测试生成的 RGBA8 字节，分别创建 Linear、Srgb 两张 Point/Clamp/无 mip 纹理。
本项不经过 PNG 解码、Cooker 或 Catalog，不把它作为这些管线的验收。

274 个色块中，前三个通道各覆盖全部 256 个字节值。另用 `(21,20,39)`、`(54,199,188)`
两组颜色分别覆盖 alpha 0、1、32、64、127、128、192、254、255。
五行依次为 Sprite Linear、Image Linear、UI 纯色、Image Srgb、Sprite Srgb。
Python 独立计算 sRGB 解码与白底 alpha 合成，检查全部色块的内部像素。

探针显式指定 D3D11 或 D3D12，禁用后端回退，Runtime 初始化还会核对实际后端与请求一致。
CMake 注入预期版本和 Build ID，探针用 `Core::buildInfo()` 核对实际链接归档。
驱动另核对 Build ID、完整报告、PPM 长度、窗口尺寸和探针运行前后的 hash。

## 集中验证

先完成源码、回归与文档并提交独立分支，再集中执行验证。

| 项目 | 结果 |
| --- | --- |
| 检查器回归 | 9 项通过，0 failure/error，1.210 秒 |
| 外部消费者 Release 构建 | 退出 0，CMake 4.5.1、MSVC 19.50.35728.0 |
| D3D11 | 24 帧，87,680 个像素通过，无重试 |
| D3D12 | 24 帧，87,680 个像素通过，无重试 |
| Linear Sprite、Image 与 UI 纯色 | 每种后端各三行，最大误差均为 0 |
| Srgb Sprite 与 Image | 每种后端各两行，最大误差均为 1 LSB，符合预设容差 |
| 布局与资源 | 每种后端都验证两张图片的已发布布局、48 次 resolver 调用、96 次 frame pin 释放和两张纹理退役 |

两个窗口均为 640×240 逻辑像素、1280×480 framebuffer，报告 content scale 为 2×2。
每种后端每行比较 17,536 个像素，其中不透明 16,512、全透明 128、半透明 896。
9 项回归包括已知曲线值、全部输入字节和 alpha 边界、模拟 100%／125%／200% 采样、
漏解码、重复预乘、Linear 不透明偏差、硬件舍入容差、损坏捕获及身份和生命周期拒绝。
模拟比例的检查器回归不代表实际切换系统 DPI。

首次 configure 遗漏了配置限制，Visual Studio 默认生成安装包未提供的 MinSizeRel 和 RelWithDebInfo，
因此 generation 失败，尚未启动编译。保留首次输出，修正文档为 `CMAKE_CONFIGURATION_TYPES=Release`
后复用同一临时目录成功。检查器回归没有重跑，两种 GPU 运行首次均通过。
只构建一个外部 Release target，没有重编引擎或 Editor，没有运行 GoogleTest 或 Editor smoke。

设备清单包含 Intel Iris Xe，驱动 `27.20.100.9415`，以及 GameViewer Virtual Display Adapter。
没有直接查询实际选中的 DXGI adapter，不据此断言具体 GPU 型号。

## 接入结论与发布决定

直接呈现时，保留 PNG 原 RGB 数值的图集应以 Linear 上传，使用白色 tint、straight alpha、Point/Nearest。
本轮测试生成的同色字节，在 Sprite2D、Retained UI Image 和纯色 Panel 上一致。
以 Srgb 上传的 `(54,199,188)` 实测为 `(9,146,128)`，`(21,20,39)` 实测为 `(2,2,5)`，
符合硬件采样解码后直接写主窗口的现行语义。完整接入说明见[像素图集与纯色对齐](../ui.md#像素图集与纯色对齐)。

本轮只有验收工具和文档变化，正式安装版已满足本专项，所以保持 0.6.0，不重新编译、升版或安装。
未操作游戏工程，不能据此声称游戏已重新链接或完成玩家交互验收。

| 身份 | 值 |
| --- | --- |
| SDK 路径 | `D:/ProgramData/Tina` |
| 双配置 Build ID | `ebeeeed14533350e59f626a59c90781656317e66da8210fc37e44e2b521cfed7` |
| Release 核心归档 SHA256 | `a43565fcacc40f73038bceefd07cb00680fe477ab1364e26a5aef9eb8ed36ee6` |
| Debug 核心归档 SHA256 | `4a408875c514b71cda1d07db93e24e366536a6e32868e9a8acdd1c22d4a05f9a` |
| Release 探针 SHA256 | `269f50e8633ace78bd3538e2cdc668bb16513a3cfb57e475e07b553b6351d415` |

## 证据与边界

本机 `out/verification/direct-color-70bd414f/` 保留构建输出、每次进程的命令/PID/双流/退出码、
PPM、逐行统计及资源快照，不默认提交原始产物。
只覆盖 RGBA8、Point/Clamp、直接呈现和当前安装版，不覆盖后处理、3D 材质、场景光照、
其他图形 API、真实键鼠、IME 或性能基准。
