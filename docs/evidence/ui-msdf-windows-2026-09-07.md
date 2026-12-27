# MSDF 与多语言 Windows 验证记录（2026-09-07）

以下结果适用于当时的源码、工具链和构建配置。当前管线见[多语言与 MSDF](../ui-text-msdf-report.md)。

复用 `out/build/windows-msvc-vnext-bgfx-product-2d`，MSVC 19.50 / Debug；HarfBuzz 14.2.0、FriBidi 1.0.16、msdfgen 1.13、FreeType 2.14.3。首次依赖下载中断后重下并核对 SHA-512；没有 clean-first。结果如下，原始日志/XML/截图位于 `artifacts/ui-msdf-20260907`（不提交生成物）。

| 验证 | 结果 |
| --- | --- |
| UI | 全套 846 项，首次 845 通过；旧的分段 selection paint 顺序断言迁移后，相关 emitter 10/10 通过，未重复运行整套 |
| UIFreetype / TextShaper | 最终 12/12，无 skip；真实 CJK、Arabic 数字前缀 BiDi、Devanagari/Thai 标记、Latin ligature、Emoji ZWJ/color、fallback、cache、seed 和轮廓内外符号 |
| UI-Render integration / bgfx | 33/33、143/143；exact float glyph edges、DPI shared baseline、RGBA upload、bgfx shader 编译 |
| Runtime UI | 全套 151 项，首次 150 通过；Enter 已是 submit 消费事件，补回调 exactly-once 断言后失败项复测通过 |
| Core/Runtime/Render | 全套 654 项，首次 651 通过；修正 JSON 正整数安全 signed 读取，迁移已公开的 binding-key 回收断言，相关 24/24 通过（含新增 JSON 边界用例） |
| Asset | 397/397，最终复测 397/397；旧交接列出的 retirement/GPU-owner 失败没有在当时的工作树复现 |
| Editor / EditorApp | 146/146、25/25；TinaEditor 2D/3D 各 70 帧 auto-demo 退出 0 |
| Scene / RenderScene / UIA | 193/193、95/95、14/14 |
| Gameplay / Gameplay2D / AI | 129/129、1/1、3/3；不把基础 AI 单测称为产品消费闭环 |
| Navigation2D / Navigation3D / Localization | 39/39、38/38、20/20；Navigation3D 仍是 voxel A*，不是 navmesh |
| 字体 cook | 实际字符串产生 114 个唯一 glyph、missing=0、imageBytes=590724，输出 PNG/JSON/TMSDF；未枚举 charmap |
| 产品与截图 | 2D 300 帧、3D 30 帧均退出 0。2D 的 70 帧试跑未到完整玩法验收条件，之后使用正式 300 帧。Windows 1920×1080 截图两帧连续非空，首帧白屏被 gate 排除 |

真实截图发现并修复了一项新管线缺陷：CFF 与 TrueType 的 winding 相反，未经统一时 MSDF 符号颠倒、形成反色矩形。按 msdfgen exterior-distance 判据统一轮廓方向，补 CFF/TTF 的外部透明、内部有墨迹像素测试，最终截图确认反色底块消失。另按上游 PNG writer 语义饱和无对应边通道的 infinity sentinel，仍拒绝 NaN。不能用“单测通过/画面非空”替代这一检查。

SDK 已完成 Debug 构建/安装、341 个安装头的第三方边界扫描、独立 DesktopBootstrap consumer configure/build。仅安装 Debug，因此 consumer 明确 `CMAKE_CONFIGURATION_TYPES=Debug`；未声称 Release SDK 验证。字体工具的实际 PE DLL 闭包随 SDK 安装，脚本一并发布，安装版工具已实际烘焙成功。

COLRv1 paint graph、OpenType-SVG、Thai 词典断行、完整 Unicode 编辑、真机 IME、多显示器混合 DPI、跨 GPU 像素金标、Linux/Android/iOS 和 Physics3D 本轮未验证。没有实测性能提升倍数。字体链缺少字符/序列时仍会缺字，不能凭算法生成不存在的字形。
