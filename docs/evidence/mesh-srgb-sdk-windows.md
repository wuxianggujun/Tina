# Mesh3D sRGB 安装 SDK GPU 验证

## 本轮范围

本项补齐 `RENDER-SRGB-DECODE-001` 的 Windows 安装消费者颜色验收。
添加公开 SDK 消费者、Python 参考检查器和文档，并修正两份内置顶点声明的实例语义。
不修改 Editor、公开 API 或 schema。

消费者通过 `Desktop::CreateEngine` 和正常 State 生命周期绘制受控 Mesh3D 色块。
16 行分别组合 static/skinned、base color/emissive、Opaque/Blend、Srgb/Linear，
每行 24 个色块。Linear 纹理以向上量化和 float factor 补偿恢复相同线性亮度，
避免将 RGBA8 量化误差误判为解码缺陷。alpha 保持原值。

每个图形后端分别运行直接呈现和 HDR tone mapping=None，
Python 独立计算 sRGB 传递曲线、固定环境反射和对应空间的白底混合。
绝对参考预设 1 LSB 容差，两输入对照预设 2 LSB，运行后不扩大。

## 首轮失败与修复

2027-01-01 首轮外部 Release 构建和 15 项 Python 回归通过。正式 SDK 0.6.0、
Build ID 前缀 `ebeeeed145333` 的 D3D11 和 D3D12 均在首行 static 色块失败，
实际为白色背景，参考为 `(16,16,16)`，误差 239。两次探针均正常运行 24 帧且完成资源退役，
不能据此记为像素通过。skinned 区域有实际颜色。

增加 `static-only` 隔离入口及可见数量后，D3D11 再次显示 192 个 static 可见 item、96 个 batch，
整幅 1280×720 读回仍全白。该结果排除了 skinned 覆盖 static 的解释。

锁定的 bgfx API 178 后端按 `BGFX_CONFIG_INSTANCE_DATA_FIRST_TEXCOORD=31` 向下读取实例属性，
上游 `examples/05-instancing/varying.def.sc` 也已使用 31..27。Tina 的主绘制和阴影声明仍用 7..3，
导致 static 的矩阵与颜色实例流未匹配。两份声明统一迁到 31..27，不修改第三方或公开 API。

修复后的候选 SDK 统一验证尚待执行，不会把首轮失败目录覆盖为成功。

## 能力边界

单 joint identity palette 只验证 skinned 绘制路径，不证明真实动画形变。
不覆盖动态光源、法线贴图、PNG/glTF cook、BC 压缩、Mask、其它 tone-mapping 算子或后端，
也不读取 HDR 原始浮点目标或测量性能。alpha 通过白底 RGB 混合检查，不单独证明目标 alpha 存储。
