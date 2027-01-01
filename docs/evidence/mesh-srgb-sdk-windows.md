# Mesh3D sRGB 安装 SDK GPU 验证

## 本轮范围

本项补齐 `RENDER-SRGB-DECODE-001` 的 Windows 安装消费者颜色验收。
只添加公开 SDK 消费者、Python 参考检查器和文档，不修改 Runtime、Editor、公开 API 或 schema。

消费者通过 `Desktop::CreateEngine` 和正常 State 生命周期绘制受控 Mesh3D 色块。
16 行分别组合 static/skinned、base color/emissive、Opaque/Blend、Srgb/Linear，
每行 24 个色块。Linear 纹理以向上量化和 float factor 补偿恢复相同线性亮度，
避免将 RGBA8 量化误差误判为解码缺陷。alpha 保持原值。

每个图形后端分别运行直接呈现和 HDR tone mapping=None，
Python 独立计算 sRGB 传递曲线、固定环境反射和对应空间的白底混合。
绝对参考预设 1 LSB 容差，两输入对照预设 2 LSB，运行后不扩大。

代码和文档已准备，尚未执行本轮构建或运行验收。结果将在统一验证后填写。

## 能力边界

单 joint identity palette 只验证 skinned 绘制路径，不证明真实动画形变。
不覆盖动态光源、法线贴图、PNG/glTF cook、BC 压缩、Mask、其它 tone-mapping 算子或后端，
也不读取 HDR 原始浮点目标或测量性能。alpha 通过白底 RGB 混合检查，不单独证明目标 alpha 存储。
