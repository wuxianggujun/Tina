# D3D12 安装 SDK 压缩纹理像素验证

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

## 验证状态

代码与验收设计已完成，等待集中验证。运行结果、安装身份和临时资源回收将在验证后记录。

## 验收边界

只覆盖当前机器、安装版 SDK、Linear、Point/Clamp 和 Sprite2D。
不覆盖 BC7、sRGB、UI Image、其他后端、人工键鼠、IME 或性能基准。
设备清单与实际选用的 DXGI adapter 分别记录，未查询实际 adapter 时不作归因。
