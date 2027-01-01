# Mesh3D sRGB 安装 SDK GPU 验证

## 结果

2027-01-01，候选与正式安装路径的 D3D11/D3D12、direct/HDR 共八组读回均通过。
正式安装位于 `D:/ProgramData/Tina`，版本保持 0.6.0，
Build ID 为 `bf809ef4cfe728a6d3e63adb592782430d4f2fa365f51c24a9a0bd684cf203d3`。
公开头文件及 feature 清单与前版逐项相同，游戏重新链接静态库即可采用本次后端修复。
本轮不修改版本号、公开 API 或 Editor。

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

修复后首轮候选的 D3D11 direct 像素检查通过。HDR 原始探针报告了 24 次后处理，
检查器却将 State 退出时的 `liveRenderTextures=0` 误判为没有中间目标。
源码确认 `EngineHost` 在调用 State `onExit` 前已关闭主后处理目标。
探针改为帧内记录 `peakLiveRenderTextures` 并要求 HDR 峰值至少为 2，
同时要求退出后的 live 数为 0。像素容差不变，原始失败证据保留。

Release 首次集中命令在 SDK 和 Editor 产物完成后，因附加了此配置未生成的
`tina_sample_3d` 而报 MSB1009。移除该额外目标后的增量构建退出 0。

## 最终统一验证

SDK producer 固定到 `d719676b`，使用其绑定的常驻 SDK 构建树。
消费者的生命周期统计修正位于 `c66049de`，不影响 SDK Build ID。
SDK Debug、Release 与 Release Editor 的增量构建均退出 0。
`tina_render_bgfx_tests.exe` 的 158 项测试通过，0 失败、0 跳过。
修正统计时机后 Python 参考及负向回归 16 项通过，Core 类型检查为 1,976 个文件、0 violation。

| 安装位置 | API | 路径 | 帧数 | 内部像素 | 最大参考误差 | 最大成对误差 |
| --- | --- | --- | --- | --- | --- | --- |
| 候选 | D3D11 | direct | 24 | 110,592 | 1 LSB | 0 |
| 候选 | D3D11 | HDR | 24 | 110,592 | 1 LSB | 1 LSB |
| 候选 | D3D12 | direct | 24 | 110,592 | 1 LSB | 0 |
| 候选 | D3D12 | HDR | 24 | 110,592 | 1 LSB | 1 LSB |
| 正式 | D3D11 | direct | 24 | 110,592 | 1 LSB | 0 |
| 正式 | D3D11 | HDR | 24 | 110,592 | 1 LSB | 1 LSB |
| 正式 | D3D12 | direct | 24 | 110,592 | 1 LSB | 0 |
| 正式 | D3D12 | HDR | 24 | 110,592 | 1 LSB | 1 LSB |

所有行均包含 192 个 static、192 个 skinned 可见项，24 帧累计 18,432 个 pin 全部释放。
192 个 material 解绑、48 个 mesh 和两张纹理接受退役且完成回调。
HDR 每组执行 24 个后处理链与 24 个 pass，中间目标峰值为 2，State 退出时为 0。
Debug 与 Release 安装 archive 的外部消费者均校验版本、Build ID 和配置后退出 0。

正式安装清单为 1,463 个文件、810,586,874 字节，切换后逐文件校验大小和 SHA256。
Debug `Tina.lib` 的 SHA256 为 `d2a7e781d7537b30d370211c214448188eae83b567e24a80f7752b34aa8d2aaa`。
Release `Tina.lib` 的 SHA256 为 `670bb5b776bfa434e57050afab39a399bcf8ea36af3b086f882a6fbd1e0b2fbc`。

首次切换在生成清单汇总时遇到 PowerShell 对象统计错误，脚本自动回滚，旧安装身份与 archive 哈希随后核对正确。
修正对象类型并提前计算汇总后重试，一次因其它项目正在编译而在移动目录前停止。
该进程自然结束后切换成功，随后从正式路径重新配置、链接并完成上述最终矩阵。

原始日志、PID、退出码、读回与清单保存在本机 `out/verification/mesh-srgb-d302661c/`，
包括旧安装失败、候选统计误判和最终成功的独立目录，没有覆盖失败证据。

## 合入与清理

功能及结果在 `b850d83b` 合入 dev 并核对 GitHub 远端，随后执行有精确路径预览的
`out/verification/mesh-srgb-d302661c/cleanup-mesh-srgb.ps1`。
功能工作树已保存恢复引用、删除并解绑，已合入的 `codex/sdk-mesh-srgb` 分支已删除。

| 路径 | 清理前字节 | 清理后字节 | 状态 |
| --- | --- | --- | --- |
| `D:/Tina-sdk-mesh-srgb-d302661c` | 5,730,757 | 0 | 功能工作树已回收 |
| `D:/Tina-sdk-mesh-srgb-check-d302661c` | 834,450,316 | 0 | 外部消费者构建及旧安装备份已回收 |
| 上一行中的 `previous-sdk` | 810,586,442 | 0 | 包含在上一行，不重复计数 |
| `D:/Tina-sdk-mesh-srgb-stage-d302661c` | 已移入正式路径 | 0 | 暂存路径不存在 |

合计回收 840,181,073 字节，约 801.3 MiB，删除后已核验上述临时路径不存在。
保留主仓 `out/build/windows-msvc-vnext-bgfx-product-2d`，实测 11,950,416,974 字节，
本轮未使用，供 Editor 后续增量验证。保留 SDK producer 的
`D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk`，实测 7,184,579,247 字节，
用于当前已验证 SDK 的后续增量构建。两棵构建树内的依赖缓存继续随树保留。

最终 process 审计没有编译或测试进程。本轮未创建 container、volume、image、子 agent、
独立 helper 或 watchdog，相应本轮资源均为 0。`cleanup-result.json` 和 `resources-after.json`
保留逐项审计。三处既有跨平台未提交修改的 SHA256 与开工一致，未加入本轮提交。
两处曾被审批拦截且由其他会话要求保留的目录，以及历史证据、脚本与测试 source 均未删除。

## 能力边界

单 joint identity palette 只验证 skinned 绘制路径，不证明真实动画形变。
不覆盖动态光源、法线贴图、PNG/glTF cook、BC 压缩、Mask、其它 tone-mapping 算子或后端，
也不读取 HDR 原始浮点目标或测量性能。alpha 通过白底 RGB 混合检查，不单独证明目标 alpha 存储。
