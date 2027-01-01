# BC3 安装 SDK 的透明混合像素验证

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

## 验证状态

源码与文档已完成，集中验证结果将在执行后补入。

## 验收边界

仅覆盖 Windows D3D11 的 Sprite2D、Linear 和当前压缩生产路径。
不覆盖 BC7、D3D12、其他后端、sRGB、UI Image、人工键鼠、IME 或性能基准。
已知块的两种 alpha 模式单测不能冒充两种模式均由 PNG cooker 产出并在 GPU 验证。
CLI 的[间歇空输出](asset-cli-json-diagnostics-windows.md)仍单独跟踪。
