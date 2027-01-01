# Rendering

## 瞬态几何预算

`EngineConfig::renderTransientVertexBufferBytes` 和 `renderTransientIndexBufferBytes` 是创建设备时指定的单帧上限，
默认分别为 6 MiB 和 2 MiB。配置值须非零且按 16 字节对齐。主场景、离屏 pass 内的实例、精灵和粒子，以及 UI 共用预算。
预检和分配共用同一遍历顺序。先按声明顺序处理离屏场景，再处理主场景。每个场景依次处理实例、粒子、精灵和 UI，
包括延后合成的主窗口 UI。顶点偏移从 0 开始，按 64 位字节数累计。每个非空请求先向上对齐到自身步长的整数倍，
再加上顶点数据。空请求不产生填充。举例来说，一个精灵四边形占 192 字节，紧接着的 UI 四边形从偏移 208 开始，
最终共需 416 字节。索引独立按 U32 累加，两个四边形共需 48 字节。

设备先检查几何和视图上限，再创建所需的 framebuffer、同步字形图集并统一准备阴影资源。
后端逐项查询可用数量、分配并检查返回的缓冲区。
全部分配成功后才写入几何和提交绘制命令。限额超出或 bgfx 返回容量不足时，`submitFrame` 返回
`TransientBufferCapacityExceeded`，保留失败需求和峰值，且不消费该 Tina 帧号。若此前已尝试过分配，设备推进一次不呈现的
bgfx 内部帧以回收瞬态空间。此时前置创建的图集、阴影资源或 framebuffer 可由后续帧复用。

Tina 的预算按一个从零开始的连续逻辑字节流计算。后端独立管理物理分块。顶点与索引最低预留量分别取配置上限与
512 KiB、128 KiB 中的较小值。bgfx 可按峰值增加缓冲块，当前上游默认观察窗口为 60 帧，容量持续低效时可缩回预留量。
`RenderStatistics::geometryBudget` 中的 `vertexReservationBytes` 和 `indexReservationBytes` 表示最低预留量，Null 不提供预算。
后端样本分别报告顶点和索引的已分配数据字节数。bgfx 汇总各次分配的数据大小，未计入块间空余和块内对齐间隙。
多线程渲染下，设备在 present 后从 bgfx 回收的提交槽读取样本，因此统计可能落后于最近一次 Tina 预检。
单帧请求量、后端样本和配置值都不能用于推算实际显存。

每个 Sprite2D 场景按绘制顺序检查几何和排序，主纹理、法线、着色器、参数和混合方式中任一变化就开始新批次。
相邻项只有完整的资源引用相等才复用解析结果。写入直接使用已验证的几何，提交使用批次起点、数量和设备绑定键。
UI 对每个批次先检查全部命令，再用当前目标的像素范围和 scissor 剔除整个不可见批次。保留批次的几何和绝对索引紧密排列。
同一提交内的 UI 纹理按已验证的包内索引复用，返回时清空。暂停帧继续检查资源有效性。

方向光、聚光和点光源的阴影资源分别计数。主场景或任一离屏场景使用时清零，连续 120 个成功呈现帧未使用时销毁该组，
下次需要时按原配置重建。暂停、失败、后台 flush 不计入周期。`idleShadowReleases` 记录设备生命周期内的回收组数。

主相机和阴影通道共用帧资源。开启阴影时，屏外 Opaque/Mask 投影物可保留在帧内，点光和聚光按影响球过滤。
静态批次的 `cameraItemCount` 是主相机可见前缀，深度通道使用完整 `itemCount`。蒙皮项通过 `shadowOnly` 区分。
可见计数只覆盖主相机，屏外投影物另有统计。2D 在解析纹理前按投影后的 quad 剔除屏外精灵。

## 0.1.0 策略与执行边界

CSM split/包围球/texel snapping、Spot projection、Point 六面视图与纹理裁剪矩阵已迁至 `src/render/shadow`，
只使用 Tina Math 和显式深度/纹理原点约定，不包含或链接 bgfx/bx。对应 math 回归属于基础 `tina_tests`，
不再依赖启用 bgfx。bgfx adapter 仍负责读取真实 caps、创建 shadow map 与 GPU 提交。
CSM 稳定性、深度 padding 和六面方向不降级；矩阵沿用 Tina Math 的 double 累加、一次 float 舍入。

Tina 的公开 Render 边界是 backend-neutral `Tina::Render`；bgfx 只存在于 `tina_render_bgfx` 私有
实现。当前产品已经有 2D、3D、UI/Glyph 与 Texture2D/StaticMesh upload 路径，以及 EngineHost 侧
`RenderFramePacket` + FramePin + packet-local `FrameResourceRef` table + present-return CPU completion。Opaque3D 使用
metallic-roughness Cook-Torrance GGX：Scene extraction 将动态数量的 directional/point/spot lights + ambient
复制到 `RenderSceneBuilder` 自持、跨帧复用的 PMR storage；可选 `Mesh3DImageBasedLightingDesc` 再绑定一份 cooked
diffuse irradiance cubemap、prefiltered specular cubemap 与 BRDF LUT。`setMesh3DLighting()` 仍是低层 device
fallback/direct SPI。当前已有 PointLight3D 与 SpotLight3D、PerspectiveCamera3D influence-sphere culling，以及
固定4级联 directional CSM、单 SpotLight shadow、单 PointLight 全向 shadow、startup-only shadow extent 配置、
显式 alpha-blended Transparent3D 与确定性 pass scheduler；仍无通用 GPU submission fence；
Texture2D/GPU mesh/EnvironmentMap 已有独立、backend-proven 的 GPU resource retirement completion。

`RenderMesh3DLightingView` / `RenderSprite2DLightingView` 都只借用 Builder storage，随对应 `RenderSceneView`
失效。获取/复制 published view 不再复制容器或分配；重建前必须重新取得 view。CPU 列表按需增长不等于
GPU uniform 无限容量：当前 bgfx shader 实际支持 4 directional / 8 point / 8 spot，以及 Sprite2D 8 light /
32 shadow segment。C++ 上传、预检查与 shader 共用 `tina_lighting_limits.sh`，超出时在提交副作用前明确拒绝，
不静默截断，也不把这些私有硬件槽位重新伪装成 CPU 公共容量常量。

## Sprite2D 浮点乘加色

`Core::ColorTransform` 是 Scene、Render、Tile、Particle2D、Trail2D 的唯一精灵颜色契约：

```text
straight = sampled * multiply + add
alpha = clamp(straight.a, 0, 1)
output = (straight.rgb * alpha, alpha)
```

合成模式是独立的 `Core::BlendMode`：`PremultipliedAlpha` 为 `ONE / INV_SRC_ALPHA`，`Additive` 为 `ONE / ONE`。
它是 Sprite2D / Particle2D / Trail2D / Particle3D / UI 的 batch key。ColorTransform.add 不能代替加法混合；
glow 必须用 `BlendMode::Additive`。

`multiply` 与 `add` 都是 float RGBA；默认 `(1,1,1,1)` / `(0,0,0,0)`。RGB 按线性值解释，不提前
clamp/量化，允许 brightness > 1 和负乘数；NaN/Inf 与端点相加溢出在提交前拒绝。
例如反色是 RGB `multiply=-1, add=1`，alpha 保持 `multiply=1, add=0`；受击染白可用
RGB `multiply=1-t, add=t`。`ColorRgba::fromBytes` 只除以 255，不执行 sRGB 转换。

加色 alpha 确实改变覆盖率，可能使原来透明的纹理区域可见；普通闪白不要改 add.alpha。透明裁剪检查
整个采样 alpha 区间的最大值，不再仅检查一个 byte alpha。自定义 fragment 不做该内置语义裁剪。
RGB 能否最终保留 HDR 取决于当前输出 target/后处理；浮点通道不等于自动产生 bloom。

bgfx 每个 Sprite vertex 为 48 bytes：position.xy + uv.xy + 两个 float4 Color0/Color1。
颜色**不是 batch key**，同纹理/材质的不同染色仍可合批。自定义 Sprite fragment 的首行必须声明
`$input v_texcoord0, v_color0, v_color1, v_worldPos` 并包含 `tina_sprite2d.sh`，用 `tinaSpriteColor(sampled, v_color0, v_color1)`
取得 clamp-alpha 后的 straight color，完成光照后自行且仅一次 premultiply。
World2D v9 与 Fx2D v3 保存完整八个 float。旧 Shader 产物须用支持 v5 的 Cooker 重建。

Editor Sprite Inspector 按 Multiply RG/BA、Add RG/BA 编辑八个 float，支持负数/HDR 与逐通道 Mixed；
未编辑的混合通道保留各选中节点自己的值。显示采用可 round-trip 的 float 精度。

## Target 边界

| Target | 当前职责 |
| --- | --- |
| `tina_render` | `IRenderDevice`、RenderSurface、RenderFrame、RenderScene、UI DisplayList、GPU generation IDs、Null backend |
| `tina_render_bgfx` | WindowSurface/bgfx 生命周期、Sprite2D、Opaque3D/Transparent3D PBR/IBL、UI solid/glyph pass、GPU texture/mesh/environment storage |
| `tina_ui_render_integration` | committed UI paint → Render `UIDisplayList` |
| `tina_window_surface_integration` | Platform native surface → Render 的 move-only handoff |

公开头不得出现 bgfx/bx/GLFW/native window token。Scene、UI 与 Asset 只依赖 Tina 描述符和句柄。

## RenderFrame 借用契约

当前 `RenderFrame` 包含：

- frame index 与 interpolation；
- optional primary `RenderSurfaceState`；
- submit-call-local `FrameResourceTableView`；
- submit-call-local primary World `RenderSceneView`；
- submit-call-local primary UI `UIDisplayListView`；
- optional RGBA8 `UIGlyphAtlasPageView`。它带一个单调的 `pageRevision`：page 始终按满尺寸分配并逐帧传入，
  所以 backend 用它判断是否可以跳过整页上传，`0` 表示未知、必须上传。`UIGlyphAtlas::pageRevision()` 只在
  glyph 像素写入或 `clear()` 时自增。

所有 view/span/pixel pointer 只在 `IRenderDevice::submitFrame()` 调用期间有效。backend 必须同步消费，
返回后不能保存。`submitFrame()` 返回 `Submitted` 或 `SkippedSuspendedSurface`；只有前者允许 Runtime
调用 `present()`。

### native surface 重建（`nativeBindingRevision`）

`RenderSurfaceState::nativeBindingRevision` 单调递增，**仅在 surface 背后的 native window 被替换时**
递增——Android 切后台销毁 `ANativeWindow`、回前台给一个新的。它与 `surfaceRevision` 正交，后者表达
几何与可用性。

**它不能与 `Suspended` 合并**：`Suspended` 承诺资源仍然有效、只是暂停呈现；而新的 native window 意味着
backbuffer 的 surface 与 swapchain 必须重建。合并会让引擎持有一个依附于已消失窗口的 backbuffer
（[ADR 0034](adr/0034-native-surface-rebind.md)）。

校验集中在 `RenderSurfaceStateTracker`：递增必须伴随新的 `surfaceRevision` 与新的
`sourceMetricsRevision`（binding 变化本身就是一次 surface fact 变化），后退与 0 一律拒绝。tracker 在校验时返回
是否需要重绑，后端完成准备后才提交状态。bgfx 在初始化和重绑时要求 lease 与渲染快照的 binding revision 一致。
重绑校验失败时不分配瞬态几何、不提交窗口状态，也不推进帧号。尺寸超出 bgfx view 上限时同样拒绝本帧，设备仍可接收修正后的提交。

bgfx API 178 的后端把 `bgfx::SwapChain` 保存在 device 内。rebind 只替换其中的 native window handle，
要求 display 指针保持不变，然后用 `bgfx::reset(resetFlags, &swapChain)` 强制重建，**不调用
`bgfx::shutdown()`**。同尺寸恢复也会重建。重绑与 resize 或 VSync 更新同帧发生时，合并为一次 reset。

因此 **program/texture/mesh/shadow atlas 等 device 资源与全部 `AssetLease` 都存活**，没有资源被重新上传。
`RenderStatistics::nativeSurfaceRebinds` 记录次数；桌面恒为 0（native window 在 device 生命周期内不变），
产品 gate 可据此断言。`NativeWindowBindingChangedUnsupported` 保留给真正无法 rebind 的后端。

`RenderFramePacket` + `FramePin` + `ISubmissionCompletionLedger` 已接入 EngineHost：submit 前可登记
Surface/GlyphAtlas pin；失败路径 abandon；suspended skip 与成功 present 都确定性释放。Host 持有
`unique_ptr<ISubmissionCompletionLedger>`，可选 factory 只允许替换记账实现，**不能改变完成时点**。
`SubmissionTicket` 是不可复制、绑定签发 ledger 的唯一所有权 token；移动进 packet 后由 packet 在
complete/abandon、复用或析构时关闭，不能用副本或其他 ledger 重复消费 in-flight 计数。
EngineHost 只有在 packet abandon 成功后才可继续 State teardown；persistent failure 必须记录
`runtime.lifecycle` 并 fail-stop，不能带着 live frame owner 销毁 State。

`FrameResourceRef` 是 packet-local `{owner, generation, index}` token，不拥有资源。packet 的固定容量资源表
按 `{FrameResourceKind, deviceBindingKey}` intern：首次登记消费 owning `FramePin`，同帧重复登记立即释放
重复 pin 并返回同一 ref；invalid/capacity 失败不消费调用方 pin。`FrameResourceTableView::resolve()` 对
cross-packet、stale、越界与 wrong-kind ref fail closed。view/ref 在 complete、completeSkipped、abandon 或
packet 复用后立即失效，backend 只能在 `submitFrame()` 内同步解析。全部 Sprite2D 与 Mesh3D item 都只保存
packet-local ref；3D geometry/material 分别使用 `Mesh3DGeometry`/`Mesh3DMaterial` kind。Null/bgfx 在任何
提交副作用前验证 owner/generation/kind/index 与 `u32` device binding range。

所有 composition 采用唯一语义：`submitFrame()` 同步消费借用 view，成功 `present()` 返回后关闭 CPU
submission ticket 并释放 frame pin。该完成点只表示 Host/backend 已不再借用本帧 CPU 数据，**不表示 GPU
执行完成或 Asset 物理退役**。旧 `PresentSync`/`FrameDeferred` 分支、bgfx ledger wrapper、下一帧固定延迟
handoff 与 `bgfx::frame()` 假 fence token 已删除。GPU resource retirement 走下文独立 marker，不复用该
CPU ticket，也不把普通 frame number 描述为 fence。

Opaque3D metallic-roughness PBR：产品 registry 通过单次 `setMesh3DMaterialBinding()` 原子提交
baseColor/MR/normal/emissive 与 Cooked Material v3 metallic/roughness factor、alphaCutoff 和 emissive radiance；细粒度 setter 仅保留为低层 direct
SPI。submit 时分别绑定 `s_texColor`、`s_texMR`（glTF 打包：G=roughness、B=metallic）与
`s_texNormal`。`Mesh3DLightingDesc` 是唯一 lighting 描述模型：writer/device 均同步消费0..4个
backend-neutral directional light、0..8个 point light、0..8个 spot light 与 ambient；超容量、零方向、
非法 cone、非正 radius、负 RGB/ambient 或非有限值失败。
`RenderSceneWriter::setMesh3DLighting()` 将调用方 span 深拷贝进固定4+8+8槽的 committed frame snapshot；
bgfx 只在当前 submit 中临时覆盖持久 device fallback，不污染后续帧。World 未声明灯组件时不发布 snapshot；
已声明但全部 inactive 时发布0灯 + ambient snapshot，显式覆盖 fallback。
direct lighting 对 directional/point/spot radiance 统一使用 GGX NDF、Smith geometry、Schlick Fresnel 与
energy-conserving diffuse；point/spot 继续应用既有径向/角度衰减。`GpuEnvironmentMapId` 以一个 generation
identity 原子拥有 RGBA16F diffuse cubemap、带完整 mip 链的 RGBA16F specular cubemap 和 RG16F BRDF LUT。
`setMesh3DImageBasedLighting()` 只接受同 device live handle、非负 intensity 与 finite world-Y rotation；shader
按 roughness 选择 specular LOD，并以 split-sum 合成 diffuse/specular IBL。未绑定 IBL 时保留 frame ambient
fallback；未绑定 baseColor 用1×1白，未绑定 MR 图时 metallic=0、roughness=1，未绑定 normal 图时只用几何法线。P3N3T4UV2
mesh 由 vertex shader 输出 tangent/handedness，fragment shader 构造正交 TBN；signed model scale 会修正
handedness。StaticMesh 只有 P3N3T4UV2 一种布局，不存在旧布局运行时分支。诚实限制：当前
DirectionalLight3D/PointLight3D/SpotLight3D 均可进入 Scene snapshot；point/spot 使用 world position/influence
radius，在有效 PerspectiveCamera3D 与非0 surface 时做 sphere-frustum culling。static/skinned mesh 同样在
Scene extraction 内将 authored local sphere 按 WorldTransform 转成保守 world sphere，并在 Asset resolver、pose
provider 与 RenderScene 容量消费前剔除；无相机/0x0 surface 保留未裁剪行为。spot 额外提交 world-space
出光方向与 inner/outer cone cosine。`outerConeHalfAngleDegrees` 的公开合法域保持 `<90°`，backend 不另行
收紧完整 FOV，也不静默 clamp。一个 directional light 可携带 optional `CascadedDirectionalShadow3D`；
它以 `maximumDistanceMeters`、`depthBias` 与 `normalBiasMeters` 描述固定4级联阴影。Render snapshot
映射为 `Mesh3DCascadedDirectionalShadow`，以排序后的 `directionalLightIndex` 关联灯光。bgfx 在首次出现对应
shadow pass 时按需创建独立2×2 D16 `DirectionalShadowAtlas`（默认2048×2048、每 tile 1024×1024），并执行 camera-slice projection
与每级联3×3 PCF；级联 pass 不消费
primary-surface clear ownership。级联的横向窗口取 frustum slice 的**外接球**而非八角点紧 AABB，并把窗口中心
吸附到整数个 atlas texel（ADR 0044）：外接球半径只由 split 深度与镜头决定，相机平移旋转都不改变它，因而存在
一个固定的 texel 栅格可供吸附；深度轴不吸附也不用外接球，仍取八角点紧 AABB，因为它不做光栅化，且放宽会把
远处沿光轴的几何（如太阳 billboard）拖进 depth pass。窗口额外携带1个 texel 余量以容纳吸附偏移。最多一个 camera-affecting spot light 可携带 optional `SpotLightShadow3D`；
它以正且小于 influence radius 的 near plane、depth bias 与 normal bias 描述。Render snapshot 在 spot lights
稳定排序后映射 `spotLightIndex`，bgfx 在四个 CSM pass 后执行一个 sampled D16 depth pass（默认1024×1024），
receiver 仅对匹配的 spot slot 应用3×3 PCF。最多一个 camera-affecting point light 可携带 optional
`PointLightShadow3D`；它使用同样有界的 near/depth/normal bias，并在 point lights culling 与稳定排序后映射
`pointLightIndex`。bgfx 拥有六张相同尺寸的 sampled D16 map（默认512×512），按 `+X/-X/+Y/-Y/+Z/-Z` 提交六个
depth pass；receiver 以 dominant axis 选择面，只对匹配的 point slot 应用3×3 PCF。固定顺序为
CSM×4 → Spot×1 → Point×6 → Opaque3D → Transparent3D → Sprite2D → UI，所有 shadow pass 都不消费 primary-surface clear。第二个可见
point shadow 或非法 near/depth/normal bias 在 Scene publish 前 fail closed。Spot 与 Point 的 D16 map 同样在各自
pass 首次出现时创建；无任何 shadow pass 的启动期只保留一个1×1 sampled D16 fallback 供 shader sampler 合法绑定。

`Mesh3DAlphaMode` 只有 `Opaque` 与 `Blend`，由 Cooked Material/authoring 显式声明；Runtime 不从
base-color alpha 或纹理内容推断 pass。Scene extraction 把 material intent 复制到 static/skinned item，
RenderScene commit 将两类 item 各自分成 Opaque 前缀与 Blend 后缀，Opaque batch 只覆盖 static Opaque
前缀。所有 Blend static/skinned item 再进入一个统一 `RenderTransparent3DDraw` 排序域：按相机到
world-space bounds center 的平方距离降序，等距时按 stable entity key、draw kind 与 item index 建立全序。
`transparent3DDrawCapacity` 默认等于 static/skinned 默认容量之和，最大值同样由两类最大容量求和；
容量不足整次 build 失败，不发布部分 scene。

bgfx Transparent3D 使用 straight-alpha `SRC_ALPHA/INV_SRC_ALPHA` blend，写 RGB/A、保留
`DEPTH_TEST_LESS`，但不写 depth。透明 item 不进入 directional/spot/point shadow caster batch，因此不投
shadow；receiver 仍使用与 Opaque3D 相同的 direct lighting、CSM/Spot/Point shadow、PBR material 与 IBL。
static transparent draw 从共享 instance buffer 按单 item range 提交，skinned transparent draw 逐项提交
palette。Null/bgfx 在任何 submit 副作用前验证 alpha 前后缀、统一 back-to-front 全序、完整无重复覆盖、
material binding alpha 一致性与 resource/palette 范围；未注册 material binding 只解析为 Opaque。
当前没有 `Mask`/alpha-test、order-independent transparency 或 transparent shadow caster。

### Alpha 与水资源边界（2026-09-05）

基础透明通路已有实现：MediaCook 强制输出 RGBA8 并保留源 alpha；Sprite2D fragment 输出
premultiplied RGB/A，bgfx 使用 `ONE/INV_SRC_ALPHA`；UI ImageQuad 采样后转为 premultiplied；3D
Material 通过显式 `Mesh3DAlphaMode::Opaque`/`Blend` 选择 pass。Runtime 不从纹理 alpha 猜测 3D
pass，alpha intent 不一致时在 submit 副作用前 fail closed。Sprite2D/UI 输出 premultiplied RGB/A，
Mesh3D Blend 输出 straight RGB/A，不能共用错误的 alpha 数学约定。无 alpha 的源图也可通过 tint/material alpha
做整体半透明；Cooked mip 存储仍为 straight RGBA。

这套能力足以渲染普通半透明水贴图，但当前没有专用 Water shader 或 authoring 类型：没有波动/法线滚动、
屏幕颜色折射、深度淡化、Mask/alpha-test、transparent shadow caster 或 OIT。水资源问题应先按
`source -> Cooked Texture2D -> binding -> Sprite2D/TileMap/UI/Transparent3D` 链路复现；若基础 alpha
数据正确，后续应作为独立 Water Material/后处理切片实现，不能修改通用 Sprite2D alpha 契约来“适配”水。

颜色偏暗时先检查纹理采样和最终输出。`BgfxTexture2DUpload.cpp` 为 sRGB 纹理开启硬件 RGB 解码，
alpha 保持原值。`tina_mesh3d.sh` 直接使用解码后的 base color 和 emissive，只有直接呈现时才在末尾编码为
sRGB。内置 Sprite2D 和 UI ImageQuad 直接呈现时都没有这一步，像素图集的上传方式见
[像素图集与纯色对齐](ui.md#像素图集与纯色对齐)。

`EngineConfig::shadowMapExtents` 是 device-lifetime 不可变启动配置，并原样传播到
`RenderDeviceCreateParams`。`directionalCascadeTileExtent`、`spotLightMapExtent` 与
`pointLightFaceExtent` 必须是 `[128,4096]` 内的2次幂；directional atlas 始终为2×2 tile。
EngineHost 在创建任何 module factory 前 fail closed，Null/bgfx 直接 factory 也独立校验。bgfx 的 D16
资源创建、shadow view rect 与3×3 PCF texel size 使用同一份实际 extent；不支持热改或旧固定尺寸分支。

### Draw / compute 提交预算

`EngineConfig::renderDrawCallCapacity` 指定每帧 draw / compute 提交存储的启动预留量。合法值为 1024 至 65535
之间的 1024 整数倍，或精确的原生上限 65535。默认 65535。bgfx 通过 `Init::limits.numDrawCalls` 接收该值。
当前启用动态存储，后端可按需增长到 `Caps::Limits::maxDrawCalls`。关闭动态存储的构建以配置值为硬上限。
Tina 只在 RenderDevice 所属线程提交，使用单个 encoder。Editor 按 49152 条 UI DisplayList 和额外 1024 条
场景提交估算启动预留量，设为 50176。各 pass 共享后端的提交槽位。

`RenderBackendSample::drawCalls` 和 `computeCalls` 分别记录样本帧的绘制和计算调用次数。`peakRequestedDrawComputeCalls` 是设备
生命周期内单帧 draw 与 compute 请求的最大值，包含后端未保留的请求。`drawComputeCallLimit` 报告后端实际硬上限。
峰值超过硬上限说明至少一帧的请求量超过了提交容量。帧样本可能滞后，峰值和帧 draw 次数的差值无法计算逐帧丢弃量。

### 方块数量与容量预算

引擎没有一个统一的“最多多少方块”常量。当前需区分以下边界，不能用单个数值代表世界规模或性能：

| 层次 | 当前源码事实 | 扩大方式 |
| --- | --- | --- |
| 单个 Cooked mesh | StaticMesh v3 / SkinnedMesh v4 已是 U32 三角索引；单资源上限 1,048,576 vertices / 4,194,304 indices | 这是单资源校验预算，不是整个世界上限；大世界分 chunk，复用网格、剔除不可见面 |
| CPU scene snapshot | `mesh3DItemCapacity` 默认 16,384、最大 1,048,576；batch 默认 4,096、最大 262,144 | 创建 Host 前配置 `EngineConfig::renderSceneCapacities`；透明 draw/palette 等预算按使用面一起规划 |
| packet 资源表 | 默认 320，最大 1,048,576 个资源描述符 | `renderFrameResourceCapacity`；重复网格/材质复用描述符，不应给每个方块造独立资源 |
| 瞬态顶点预算 | Tina 默认每帧 6 MiB；3D 实例、Sprite2D、粒子和 UI 共享 | `renderTransientVertexBufferBytes` |
| 瞬态索引预算 | Tina 默认每帧 2 MiB；瞬态索引按 U32 计费，静态网格索引使用持久缓冲 | `renderTransientIndexBufferBytes` |
| backend draw submissions | 默认及 native 最大 65,535，shadow/UI pass 也消耗 submission | 用批处理/instancing/剔除减少 draw，而不是把 native 数值随意改大；同一个 draw 可以包含多个实例 |
| voxel sample 世界尺寸 | `VoxelWorld.hpp` 固定 8×4×8 个 16³ chunk，即 128×64×128 blocks；按可见面生成 chunk mesh | 这是 sample 的静态世界设计。更大连续世界需要 chunk streaming，不是只改 DrawCall 常量 |

两种 EngineHost factory 都通过 `RenderDeviceCreateParams` 传递这两项 `EngineConfig` 设置。
bgfx 路径将其用于 Tina 预检，并同时设置 `Init::limits.minTransientVbSize/minTransientIbSize`。
Null 校验公共参数，且不模拟 GPU 瞬态分配。参数范围和统计口径见 [瞬态几何预算](#瞬态几何预算)。

例如，针对复用同一个 mesh/material 的不透明实例，可在创建 Host 前显式选择：

```cpp
auto config = Tina::EngineConfig::Defaults();
config.renderSceneCapacities.mesh3DItemCapacity = 100'000;
config.renderTransientVertexBufferBytes = 32U * 1024U * 1024U;
config.renderTransientIndexBufferBytes = 8U * 1024U * 1024U;
```

当前 `BgfxOpaque3DInstanceData` 为 80 bytes。6 MiB 在完全不计其他消费者/对齐时仅能容纳约 78,643 个实例，
因此只把 CPU item capacity 提到 100,000 并不能保证 backend 接受。32 MiB 可以解除这个特定 byte budget 障碍，
但不是 100,000 个方块的 FPS 保证。池不足仍整帧 fail closed，错误 context 附 `required`/`available` bytes，
不静默截断可见内容。

下一阶段的效率工作应以同一 seed/视点/分辨率比较 active chunks、visible faces、vertices/indices、draws、
CPU meshing/upload/frame 时间和 GPU 时间。当前 voxel mesher 已剔除内部面，但仍逐可见面写 4 vertices/6 indices；
greedy meshing 需同时处理 atlas 重复 UV，不能把合并后的大面直接拉伸成一张 tile。未完成此 benchmark 前不宣称帧率提升。

### 每帧资源去重与不透明批次

`RenderFramePacket::intern()` 按完整 `(kind, u64 deviceBindingKey)` 去重。当前使用启动预分配的开放寻址索引，
槽数为 `bit_ceil(2 * resourceCapacity)`，最多半满；索引只指向 dense descriptor array，不改变按首次登记
分配的 ref index、Pin 保活或 generation 校验。哈希冲突仍比较完整 descriptor；满容量时允许查询已有项，
拒绝新项而不消费调用方 Pin。帧内不 allocate/rehash，关闭仅清理本帧占用的槽，不扫描配置容量全表。

该索引替换了每次从 descriptor 0 开始的线性扫描。此前 R 个互不相同资源初次登记总共需要
`R * (R - 1) / 2` 次 descriptor 比较；现在典型负载为平均常数次查找，但非密码学 hash 不承诺最坏常数时间。
额外预分配内存为 `4 * (bit_ceil(2 * capacity) + capacity)` bytes；capacity=320 时为 5,376 bytes，
capacity=1,048,576 时为 12 MiB，需计入大世界的 CPU 预算。
`resourceLookupProbeCount()` 记录本帧总槽访问次数，关闭后保留、下次 beginFrame 清零，可用于成本回归。

不透明 static mesh 按 material、mesh、submesh、doubleSided、shader、shaderUniforms 分组，组内再按
depth bucket、stable entity key、insertion order 确定顺序。排序必须覆盖 `sameMeshBatch()` 的全部 pipeline
字段，否则交错 A/B shader 会产生 A/B/A/B 的碎批次，明明只有少数 pipeline 却先耗尽 batch capacity。
修复只作用于不透明 static item；Sprite2D 的 paint order、Blend 的远到近顺序和 skinned 的逐项 palette 提交不变。

回归 fixture 用 4,000 个交错的 mesh item 和 4 种 shader/uniform 组合，要求只占 4 个 instance batch；
旧排序会生成 4,000 个 batch 而被容量预检拒绝。该数量是确定性工作量断言，不是实测 FPS，运行状态见交接记录。

### 图形 API 选择（`EngineConfig::rendererApi`）

`Render::RendererApi` 是 backend-neutral 的 API 选择：`Automatic`（默认）、`Vulkan`、`Direct3D11`、
`Direct3D12`、`Metal`、`OpenGL`、`OpenGLES`。非法枚举值在 `EngineConfig::validate()` 就拒绝——若放到
device 创建才报，读起来像驱动问题而不是配置错误。

显式指定 API 时，Tina 关闭 `Init::fallback`。未编入的 API 不会进入 bgfx 候选列表，
因此初始化成功后仍要核对 `bgfx::getRendererType()`，不一致即拒绝创建设备。
Null device 同理只接受 `Automatic`——它不实现任何图形 API，接受显式请求就等于假称满足了「我需要 Vulkan」。

`Automatic` **不等于**"无意见"：它先过 `Render::preferredRendererApi()`。**Android 上偏好 Vulkan**，
因为 bgfx 的 `rendererCreate()` 在 Android 分支只给 `OpenGLES` 加 20 分、
**给 Vulkan 加 0 分**。Android 的 `Automatic` 由 Tina 优先请求 Vulkan，允许 bgfx 在同一次初始化中回退至
OpenGLES。

桌面的 `Automatic` 由 bgfx 对已编入的后端评分。当前 Windows 多后端构建优先尝试 D3D12，其次是 D3D11。
主交换链沿用 `bgfx::Init` 初始化的颜色、深度和缓冲数。窗口绑定只提供原生窗口与显示句柄，平台策略再覆盖尺寸与呈现参数。
单独构造的 `bgfx::SwapChain` 默认格式为 `Count`，直接用它覆盖主链会使 D3D 在创建交换链前读取无效格式。
`TINA_BGFX_D3D11_ONLY=ON` 的发行包固定使用 D3D11。复查历史 D3D11 像素基线时应核实实际后端。

**已知限制（本机实测）：** Windows 上显式 Vulkan 可正常初始化并提交帧（124 帧、3 张贴图 upload/bind/
retire 齐全），但 `capturePrimaryFrameRgba8()` 失败、`pixelCaptureOk=false`。原因在 bgfx：
`renderer_vk.cpp:4450` 的 `isSwapChainReadable()` 要求 `m_supportsReadback`，本机 Vulkan swapchain 不满足，
`requestScreenShot` 直接返回。该设备的视觉门禁需要使用支持交换链回读的后端。

`EngineConfig::renderMsaaSamples` 同样是 device-lifetime 启动配置：`0`（默认，关闭）或 `2/4/8/16`，
其余值在 EngineConfig 校验与 bgfx factory 双双 fail closed。它映射为 backbuffer 的
`BGFX_SWAP_CHAIN_MSAA_X*` swap-chain flag，随 `bgfx::Init::swapChain` 和 resize reset 共用。samples 与所有像素证据 gate 保持 `0`
以免破坏已冻结的视觉金标；`TinaEditor` 同样使用默认 `0`，不为整个 authoring backbuffer 常驻多采样资源。

### Android Vulkan 呈现

JNI 为原生窗口请求 `RGBX_8888`，Tina 为交换链请求 `RGBA8`。Vulkan 使用 `numBackBuffers = 3`，
实际图像数量由表面能力约束。`EngineConfig::androidVulkanFrameLatency` 控制在途提交数，默认 1，允许显式选择 2。
当前 bgfx 在复用命令槽前等待对应 fence。提高上限可能增加 CPU 与 GPU 的重叠，也可能增加排队延迟。
改变此值不会改变交换链图像数。高刷新率 Adreno 设备在取得稳定的真机证据前保持默认值。
窗口重绑与尺寸变化沿用同一份交换链描述。OpenGLES 继续使用 `BGFX_RESET_FLUSH_AFTER_RENDER`。

上游 [bgfx #4068](https://github.com/bkaradzic/bgfx/pull/4068) 已处理 Android 获取和呈现图像时的
`VK_SUBOPTIMAL_KHR`。Tina 不再改写上游的 `renderer_vk.cpp`，也不覆盖 `clipped`。
升级后应在高刷新率 Adreno 真机上核对首帧、连续呈现、旋转和前后台恢复，并确认日志中的实际后端。
交叉编译只能验证接口与构建，无法确认设备上的画面和帧时间。

### 垂直同步与设备访问

垂直同步是**唯一可热改**的设备设置：`IRenderDevice::setVsyncEnabled()` / `vsyncEnabled()` 带默认实现
（默认报告开启并吸收写入），所以既有 backend 与测试替身无需改动。`EngineConfig::renderVsync`（默认
`true`）负责播种，`BGFX_RESET_VSYNC` 不再硬编码进 `kDefaultResetFlags`，而是按当前状态 OR 进
`resetFlags_`。因为 vsync 切换不改变任何几何，surface frame planner 不会请求 reset，所以 backend 用一个
dirty flag 在下一个已提交帧以当前 extent 重新 `bgfx::reset`；planner 保持纯几何职责不变。切换被推迟到
提交帧而非立即执行，是因为 `bgfx::reset` 不能在 `submitFrame` 与其 `present()` 之间运行。null device 会
记录请求状态，使 headless 工具与真实 backend 报告一致。默认保持开启，因此像素证据 gate 不受影响。

vsync 的游戏侧入口是 Frame Update 相位的 `FrameUpdateContext::displaySettings()`，它返回 phase-local
的 `DisplaySettings` 句柄，只暴露 `setVsyncEnabled()` / `vsyncEnabled()`。该句柄不得跨帧保存。它和
Action rebinding 一样是 **top-state 权限**：只有栈顶 State 拿到有效句柄，非栈顶 State 拿到空句柄
（`hasValue()` 为 `false`），`setVsyncEnabled()` **静默无效且不报错**（`EngineHost` 按
`depthFromTop == 0` 传入 device 或 `nullptr`），这样下层暂停菜单不会把设备从上层正在运行的内容脚下
改掉。同样地，`vsyncEnabled()` 报告的是**已请求**状态，backend 最迟在下一次 `present()` 应用，
不保证在请求当帧生效；无 device 时它返回 `true`。

`DisplaySettings` 不是资源 API 的入口。GPU 资源走 `IRenderDevice` 本身，游戏通过
`GameStateEnterContext::renderDevice()` / `GameStateExitContext::renderDevice()`（`IRenderDevice&`，
host-lifetime，可记下地址给非相位 helper）或 `FrameUpdateContext::renderDevice()`（`IRenderDevice*`，
仅栈顶，非栈顶为 `nullptr`）借用引擎拥有的那一个实例，不自己组合 device
（[ADR 0046](adr/0046-render-device-borrow-in-phase-contexts.md)）。

### Sprite2D 光照

Sprite2D lighting（`2D-LIGHT-N5`）只使用 frame-scoped `Sprite2DLightingDesc`：0..8个 committed world-space point
light、0..32个 world-space shadow segment、正 influence radius、0..influence radius 的 source radius、
非负 RGB 与 ambient；shadow endpoint 必须 finite，
且 segment 不得退化为同一点。`setSprite2DLighting()` 深拷贝调用方 span，重复/非法描述使 build
原子失败；未配置 snapshot 时 bgfx 使用 ambient=1 的既有 unlit 输出。配置后 fragment shader 以 world
position 计算线性径向衰减。source radius=0 时以 fragment→light 与 segment 相交测试清零被遮挡的点光贡献；
正值时把 segment 裁剪到归一化深度 `(0.001,0.999)`，投影到 finite line-source 区间并按覆盖率连续缩放
visibility，多 segment 以 multiplicative transmittance 合成；每个连续
texture batch 都重新提交完整 uniform arrays。ambient、sorting layer → depth → order → stable key → ordinal 与
premultiplied-alpha 合成保持不变。Scene extraction 在 descriptor 之前以 resolved、pixel-snapped Camera2D
执行旋转相机空间的精确 circle-vs-rectangle culling，只有 camera-affecting light 占用8个 committed 槽；
第9盏仍显式失败。没有 resolved camera 时保留未裁剪上限，shadow segment 始终不裁剪。soft shadow 保持
`8×32` 固定循环，不增加 uniform 数组或多重采样；多 segment 重叠是乘法近似，不是精确 area-light union。
每个 Sprite2D item 还可携带 optional packet-local normal Texture2D ref。Null/bgfx 在任何 submit 副作用前
对 base/normal ref 同步执行 owner/generation/kind/binding-range preflight；连续 batch identity 是
`(baseTexture, normalTexture)`，normal 不参与透明排序。bgfx slot 1 绑定 batch normal 或 device-owned flat-normal
texture，以 batch-local uniform 控制分支；fragment shader 用 world-position/UV derivatives 构造 TBN，因此
rotation、signed scale、atlas UV 与 flip 无需额外矩阵。normal 只调制 point-light contribution，ambient、shadow
visibility、attenuation 与 premultiplied alpha 保持原契约；无 normal 走原有分支，RGBA8 `(128,128,255)` 的
flat normal 相对 Lambert factor 精确为1。Render 的 HDR/tone-mapping 后处理由 Null 执行 reference
math，bgfx 执行内建与 PostProcess 自定义 GPU pass；实际视觉验收另行取证。product-2d
schema 29 继承 schema 19，并以
`authoredPointLight2DCount=3`、`pointLight2DCount=2`、`culledPointLight2DCount=1` 提供集成证据，继承双
ShadowOccluder2D 与 soft/hard 差分，并以 `normalMappedSpriteCount=1/0` 的 normal on/off 可重复像素差分关闭 N5。
Cooked `Fx2D` 不扩展 Render wire contract：Scene factory 最终仍通过 ParticleSystem/Trail 生成 Sprite2D item，
并在 extraction 时把 weak Sprite handle 解析成 packet-local `FrameResourceRef`。当前没有 GPU FX simulation、
effect graph render pass 或 mesh-ribbon trail。

## RenderScene

### 2D 坐标和几何（ADR 0059）

逻辑世界 XY/elevation 与渲染平面明确分开。`Sprite2DProjection` 从 writer 的实际 Camera2D 创建：
Scene/Particle 的 billboard 只投影锚点并保留旋转后的 pivot 偏移；Tile/Trail 的 ground 投影完整几何。
`RenderSprite2DInput/Item::quad` 是中心与两条 half-axis，不要求轴正交，四角为 `center ± axisX ± axisY`；
旧 center/rotation/width/height/scale render 字段已删除。bgfx 直接展开四角，culling 使用相同轴，不重复三角函数。

`sortingLayer -> sortDepth -> orderInLayer -> stableEntityKey -> insertionOrder` 是唯一顺序。
等距深度使用 double `-(x+y)*tileHeight/2 + elevation*elevationStep`；普通正交深度为0。
order 保留完整 i32，仅在相同空间深度决胜，不与 depth 相加或 clamp。显式 layer 仍可覆盖空间顺序。
`RenderSceneWriter::camera2D()` 只在 open build 返回已 pixel-snapped 相机值；无相机、过期 writer 或 sticky error
显式失败。Tile/FX 的非空 extraction 必须在相机之后，空 FX 不要求相机。

等距 Camera 的 width/height/elevation step/view height 为 authored basis，而非默认常量；forward projection、
inverse picking 和 World2D v9 持久化使用同一组值，见 [ADR 0059](adr/0059-isometric-2d-extraction.md)。

`RenderSceneBuilder` 事务式构建 Camera、Sprite 和 Mesh。`RenderSceneCapacity` 指定单帧上限。
Sprite、静态网格、静态批次、蒙皮网格、粒子、透明 draw、骨骼调色板的启动预留依次为 128、32、16、4、32、32、128，
各自不超过配置上限。构建时按需倍增，单次需求较大时直接增长到所需容量。超过上限返回 `RenderSceneCapacityExceeded`。
分配失败返回 `RenderSceneStorageAllocationFailed`，当前构建回滚，已经扩容的空间留给后续帧。借用视图的失效规则保持不变。
`reservedItemBytes` 和 `itemStorageGrowths` 分别记录七组数组的预留字节和该帧扩容次数，灯光与分配器开销另计。

```text
beginFrame(surface facts)
  -> phase-local writer
  -> add Camera2D/PerspectiveCamera3D/Sprite2D/Mesh3D/SkinnedMesh3D
  -> optional setSprite2DLighting (deep-copy fixed frame snapshot)
  -> optional setMesh3DLighting (deep-copy fixed frame snapshot)
  -> optional setClearColor (once per frame)
  -> validate, cull, stable sort and batch
  -> commit borrowed view
```

当前能力包括：

- Camera2D projection、viewport、pixel snap 与 world picking；
- Sprite2D 仿射 quad 视锥裁剪、layer/depth/order/stable-key/ordinal 排序、相邻 `(baseTexture, normalTexture)` batch；
- optional self-contained Sprite2D lighting snapshot、最多8个 committed point light、32个 shadow segment 与 ambient；
- PerspectiveCamera3D、point/spot/static/skinned sphere-frustum culling、Opaque3D stable batch，以及 static/skinned 统一 Transparent3D back-to-front draw 序列；
- optional self-contained Mesh3D lighting snapshot、可选 CSM/SpotLight shadow 描述、重复设置/非法描述的事务失败与统计；
- 逐帧 clear color（ADR 0042）；
- framebuffer 0x0 suspended 路径；
- 容量/非法数值/非法 resource ref 失败时不发布半份 scene。

`RenderSceneWriter::setClearColor()` 收**线性** `RenderLinearColor`，与 `baseColorFactor`、
`Mesh3DDirectionalLight::colorR` 同一标尺；sRGB 编码由后端负责，公共 API 不出现 gamma。
一帧只允许设一次，重复设置返回 `RenderErrorCode::InvalidSceneClearColor`；非有限、负、
大于 1 的分量同样拒绝。未调用时使用 `DefaultSceneClearColor`，其 sRGB 编码逐字节等于旧后端
常量 `0x102a43`，故不设色的产品与既有 gate 输出不变。后端不再持有颜色常量。
这只是清屏色，不是天空盒：没有渐变、没有大气散射，需要那些就得画东西。

自发光材质（ADR 0043）：`Mesh3DMaterialBindingDesc::emissiveFactorR/G/B` 是逐材质的线性
radiance，默认 0，故不改变任何既有材质。它在 direct 与 ambient/IBL 之后**相加**，不乘 `NdotL`、
不乘衰减、不受阴影影响，因此背对所有光源的面也能是亮的。校验取 finite 且非负但**不设上限** ——
它与 `Mesh3DDirectionalLight::colorR` 同标尺，不是 `metallicFactor` 那种 `[0,1]` 的 BRDF 参数。
静态/骨骼/透明与作者 Mesh3D fragment 共用引擎 material entry point；emissive texture 在 stage 14
以 sRGB 解码后乘 factor，缺贴图使用白色默认纹理。Material v3 与 glTF Cooker 已携带这两部分。
直接绘制到主窗口时在 shader 末尾编码为 sRGB；离屏绘制保留线性 radiance，HDR 主场景使用 RGBA16F，
Bloom 与 tone mapping 消费 HDR 值，最终输出仅编码一次。未启用后处理时不会自动生成 Bloom 光晕。

Scene/Runtime writer 不能创建 GPU resource。产品 State 在安全阶段上传并绑定资源；Sprite2D extraction
与 Mesh3D extraction 都通过 phase-local `FrameResourceSink` intern 当前 binding，RenderScene 不保存
持久 device key。

## UI DisplayList 与 Glyph

UI paint 通过 integration 转为固定容量 DisplayList。当前 command/batch 支持 SolidQuad、SolidEllipse、Glyph
与 ImageQuad；clip 仍为 axis-aligned scissor。UI authoring 的 `UIBoxPaint` 支持 Rectangle/Ellipse/Line，
Canvas 支持 `SolidRect`/`SolidEllipse`/`SolidLine`。SolidLine committed entry 保存 world-space 端点、logical
thickness 和 conservative envelope。水平线的逻辑厚度等于 `1 / scaleY`、竖线等于 `1 / scaleX` 时，
integration 直接把线身投影到单行或单列，端点保留亚像素精度。其余线段在 logical 空间构造线宽法向的四个角点，
再分别应用 framebuffer `scaleX/scaleY`，以 exact `UISolidQuadVertices` 写入 SolidQuad command。其 integer bounds
只用于 culling/clip，因此 `scaleX != scaleY` 的 anisotropic 投影保留精确四顶点，不依赖 angle 或单一像素
thickness 近似。

SolidEllipse command 以 bounds 和 pixel stroke width 表达；零 stroke 为填充，正 stroke 为向内描边。bgfx
geometry 仍生成一个 quad，统一 UI shader 的 coverage 分支根据 local UV、pixel extent 计算外椭圆 coverage，描边时
再减去内椭圆 coverage。Glyph 使用 UIContext-owned RGBA8 atlas page：Runtime 在 submit 时借用像素，bgfx 创建
或更新私有 atlas texture；ImageQuad 使用 packet-local Texture2D ref、normalized UV、tint 与 Linear/Nearest
sampling，并选择独立 RGBA shader。

已实现的路径包括：

- Text/Glyph placement → `UIDrawCommandKind::Glyph`；
- Box/Canvas Ellipse → `UIDrawCommandKind::SolidEllipse`，填充/向内描边均走 shader coverage；
- Box/Canvas Line → exact 四顶点 `UIDrawCommandKind::SolidQuad`；
- Editor grid/gizmo segment → `UIBoxPaint::Line`，rotation ring → 单个 `UIBoxPaint::Ellipse`；
- atlas UV 与 page 校验；
- solid/glyph 按 clip、kind、atlas page batching；
- Image/Icon content 与 Canvas Image/NineSlice → `UIDrawCommandKind::ImageQuad`；
- root-scoped `(root, AssetId)` resolve/pin 去重、source rect UV、image texture/clip/sampling 相邻 batching；
- NineSlice row-major 1..9 quad 原子展开及 fractional-DPI 共享边界投影；
- bgfx RGBA8 atlas create/update、R8 solid white texture 与 glyph texture binding；Glyph 的 exact vertices、RGB median/derivatives 与独立 color sampling；
- bgfx RGBA ImageQuad program、Texture2D binding preflight 与 straight-alpha-to-premultiplied sampling；
- UI → Render integration tests 与 bgfx geometry tests。

Render `SolidQuad` 已用 `UIPixelCornerRadii` 将四角像素半径贯通 DisplayList 校验/checksum、bgfx vertex 与
coverage shader；Retained UI 的 `UILogicalCornerRadii` 现从 box/Canvas `SolidRect` 经 committed paint 逐角投影，
并按目标 bounds half-extent 独立夹紧。rounded/stencil 子树 clip、复杂 material 与跨 GPU golden 仍未完成；Image/Icon/NineSlice 的产品、
失效、尺寸矩阵及性能证据已实现，不再列作缺口。

`UI-IMAGE-001` 让 Image/Icon 各发一个 Image entry，NineSlice 在 UI committed paint 中展开为
1..9个相同 entry。batch 持有 packet-local 通用 Texture2D ref 与 sampling，command 持有
bounds/UV/tint/clip；Solid/placeholder 使用 `.r` coverage，轮廓 Glyph 使用 median MSDF，color Glyph 保留原色；RGBA 图片选择独立
shader mode/program，并在采样后 premultiply。DisplayList/frame resource 容量不足在 backend 副作用前
整次 rollback；C 的产品采用、资源失效矩阵与 `Q/U/B` 性能证据见 [UI 框架设计](ui-framework.md)。

## GPU 资源

`IRenderDevice` 当前提供可选资源 API：

| API | Null | bgfx |
| --- | --- | --- |
| `create/destroyTexture2D` | 校验格式、色彩空间、sampler 与完整 mip chain；逻辑 generation storage；同步 retire | 映射 native format/sRGB/sampler flags，连续上传完整 mip blob；adapter 不支持的格式 fail closed；逻辑失效后 marker 延迟销毁 |
| `validateTexture2D` | 非消费式 owner/live/generation 校验；零突变 | owner-thread 非消费式 owner/live/generation 校验；零突变 |
| `retireTexture2D(texture, pin)` | 成功同步释放 pin | 成功消费 pin，readback marker 后释放 |
| `createTexture2DBinding` | device-instance allocator；bind 成功才消费非0 key | device-instance allocator；bind 成功才消费非0 key |
| `setTexture2DBinding` | 校验/记录 binding | device binding key → texture |
| `createStaticMesh` / `createSkinnedMesh` / `destroyGpuMesh` | 共享 `GpuMeshId` generation storage；同步 retire | 静态 tangent vertex stream 与可选 skin stream；逻辑失效后 marker 延迟销毁 |
| `retireGpuMesh(mesh, pin)` | 成功同步释放 pin | 成功消费 pin，readback marker 后释放 |
| `drainGpuRetirements` | 已完成，无操作 | owner-thread completion-only flush；有界失败返回结构化错误 |
| `createMesh3DBinding` | device-instance mesh allocator；成功才消费 key | device-instance mesh allocator；成功才消费 key |
| `setMesh3DBinding` | 校验/记录 binding | mesh key → GPU mesh |
| `createMesh3DMaterialBinding` | device-instance material allocator；成功才消费 key | device-instance material allocator；成功才消费 key |
| `set/clearMesh3DMaterialBinding` | 原子替换/整组清除三张纹理、factors 与显式 alpha mode | 原子替换/整组清除三张纹理、factors 与显式 alpha mode |
| `setMesh3DMaterialTextureBinding` | 校验/记录 binding | material key → base-color texture；Opaque3D MR submit **采样** `s_texColor`（默认 1×1 白） |
| `setMesh3DMaterialMetallicRoughnessTextureBinding` | 校验/记录 binding | material key → optional MR texture；未 bind 用默认 metallic=0/roughness=1 |
| `setMesh3DLighting` | 同步校验/复制低层 fallback | 未提供 frame-scoped Scene lighting 时使用；0..4 directional + 0..8 point + 0..8 spot lights + ambient |
| `set/createMesh3DMaterialBinding` 的 `emissiveFactorR/G/B` | 校验 finite 且非负，无上限 | 逐材质自发光 radiance，`u_emissiveFactor`；在 direct + ambient/IBL **之后相加**，不乘 `NdotL`、衰减、阴影或 ambient |
| `create/destroyShader` | 校验 kind/profile 表；逻辑 generation storage；同步 retire。Sprite2D 与 Mesh3D 均接受 | 一份 Mesh3D fragment binary 同时链接刚性与蒙皮 vertex stage；作者 uniform 上限 16；反射表 64 |
| `validateShader` | 非消费式 owner/live/generation 校验 | owner-thread 非消费式 owner/live/generation 校验 |
| `retireShader(shader, pin)` | 成功同步释放 pin，并清掉引用该 program 的 shader binding | 成功消费 pin；清掉引用该 program 的 shader binding，不碰独立的 uniform binding namespace |
| `createShaderBinding` / `setShaderBinding` | device-instance allocator；bind 成功才消费非0 key | device binding key → program；key 0 拒绝 |
| `setShaderUniformBinding` | 按名校验 finite vec4、去重、上限 16 | 独立 namespace；draw-local，每 batch 重发；未声明的名字 fail closed |
| `capturePrimaryFrameRgba8` | Unsupported | present 后异步截图路径；owner thread 有界推进最多120个 bgfx frame，并在轮询间给 render callback 1ms 调度窗口，超限返回 `FrameCaptureFailed` |

## Sprite2D 自定义 fragment

### 水面参数契约

`Tina::Gameplay::WaterWave2D/WaterSurfaceParams` 提供有限、可验证的波形参数。材质实例每帧将
`u_waterWave2DA`、`u_waterWave2DB`、`u_waterWave2DTime` 与 `u_waterSurfaceParams` 作为 vec4 uniforms 发布；fragment
可使用 UV 流动、双正弦扰动和法线重建实现 2D 水面。3D 材质使用 `u_waterWave3D` 与
`u_waterWave3DTime`，在引擎 vertex stage 的局部 XZ 上计算 Y 位移，并由 fragment 使用解析法线。
参数的时间由玩法 owner 显式推进，不引入全局水钟；所有波长必须为正且数值有限，方向为零会 fail closed。
`tina_water_wave.sh` 是 SDK 随附的公共 shader include。3D 蒙皮顶点暂不自动变形，需由调用方对
skinned mesh 预烘焙形变或继续使用 fragment-only 水面材质，避免错误宣称覆盖 palette vertex stage。
include 同时提供 `tinaWaterWaveHeight2D()`、`tinaWaterWaveHeight3D()` 与解析法线函数，供自定义
fragment/vertex 合同复用；这些函数不创建全局时间，也不改变引擎拥有的 vertex input layout。
可直接参考 `samples/2d_custom_shader/assets/fs_water_wave.sc` 与
`samples/3d_custom_shader/assets/fs_water_wave.sc`：前者演示 UV 扰动/透明度，后者演示 3D
波峰着色与解析法线。两者仍需由各自 sample 的 material binding 发布同名 uniforms。

Sprite2D item 可携带 optional packet-local `shader` 与 `shaderUniforms` ref。空 shader ref 走引擎
`fs_tina_sprite2d_fixture`；非空 ref 必须在 submit 前解析到一个 live Sprite2D program，否则
`submitFrame` 以 `ShaderNotFound` / `InvalidFrameResource` 失败，**不会**回落到引擎 fragment。
这是刻意的不兼容：静默回落会让错误的 binding 画出“看起来正常”的精灵。

作者 fragment 必须 `#include <tina_sprite2d.sh>`。该头声明引擎拥有的 sampler/uniform 集；bgfx 按名
去重 uniform，用不同的类型再声明其中任何一个会破坏所有读它的引擎 draw。`shaderc` 在有该头时把
重定义报成编译错误，而不是运行期错乱。varying 行必须是源文件第一行：`shaderc` 在预处理器之前从
原文扫描 `$input`。

作者也可以声明自己的 sampler，但**register 不是自由选择**：`SAMPLER2D(name, N)` 的 N 就是硬件 stage，
D3D11/Vulkan 把它烘进二进制，而 GL 的宏直接丢掉 N、改由引擎按 stage 绑定 texture unit。所以引擎与作者
必须写同一个数：Sprite2D 引擎集占 0..1，作者第 N 个 sampler 必须落在 `2 + N`；Mesh3D 占 0..14，起点是 15
（`GpuShaderTextureStages`，`include/tina/render/RenderDevice.hpp`，cooker 与 backend 共用这一份）。

这条规则由 cook 时的源码检查把关（`parseShaderSamplerDeclarations` + `validateAuthorSamplerRegisters`，
`tools/assetc` 在跑 shaderc **之前**调用），不能靠 cooked 二进制仲裁：三个 profile 的 `regIndex` 语义互不相同
——GLSL 全写 0，SPIR-V 写 +2 偏移的 binding，只有 DXBC 是真 stage。检查覆盖三类“编译全绿但 GPU 采错槽”的
缺陷，每一条都实测过：

- register 与 stage 不一致（错一格就让 shader 采到引擎的贴图，或采到未绑定的槽——D3D11 上读回全黑）。
- 声明顺序与 register 顺序不一致。**DXBC 的 uniform 表按 register 排序，SPIR-V 保持源码顺序**，所以乱序声明
  在 D3D11 上正确、在 Vulkan 上两张贴图互换。位置式规则同时锁死了这一点。
- 声明了但从未采样。编译器会把它整条丢掉，backend 按反射表顺序编号 stage，于是它后面每个 sampler 都下移
  一格——而源码里 register 看起来完全连续。这是唯一一类“源码自洽却仍然错”的形状，所以 cook 直接拒绝。

register 写成宏（非十进制字面量）同样拒绝：那正是 cooker 无法证明两边一致的情况，放过去等于把不一致丢回
GPU。未 bind 的作者 sampler 拿到引擎的 1×1 白色兜底，而不是继承上一次 draw 的贴图。

作者 uniform 只有 `vec4`，按**名字**匹配，因为 cooked 二进制里的 uniform 顺序是 shaderc 细节。
每 draw 由 backend 重发当前 binding 的值；调用方停更就会冻在上次发布的数。引擎 lighting
（`u_spriteLightParams` 等）仍由 Sprite2D pass 提交，但自定义 fragment 不必消费它们——
`samples/2d_custom_shader` 的 `fs_pulse.sc` 就不乘 ambient。

Cook 走 `tina_assetc --shader-source`，产出带 profile 表的 Shader payload，而不是单个 `.bin`。
SDK 包把 `tina_sprite2d.sh` / `tina_mesh3d.sh` / `tina_postprocess.sh` 及各自 varying def 装到 `Tina_SHADER_INCLUDE_DIR`，把
`bgfx_shader.sh` 装到 `Tina_BGFX_SHADER_INCLUDE_DIR`；两者都作为 `--shader-include` 根，与 in-tree
配方同形。这份清单由 `tests/sdk_consumer/VerifyInstalledTargets.cmake` 的
`tina_verify_installed_shader_include_dirs` 把关，而不是靠 in-tree 构建：`samples/2d_custom_shader` 与
`samples/3d_custom_shader` 在变量未设时会回落到 `${PROJECT_SOURCE_DIR}/src/render/bgfx/shaders`，
所以源码树里编译成功**不能**证明装出来的包够用——包一个文件都不装，in-tree 也照样全绿。Mesh3D 自定义 fragment 见下一节；后处理使用独立 PostProcess kind，不能借用 Sprite2D/Mesh3D 程序。

产品证据：`tina_sample_2d_custom_shader` 在两相 pinned `u_pulse.x` 上要求 custom 区域 RGB 均值差
`>= 8`、引擎对照区域差 `== 0`，并在对照精灵的四象限上断言 2×2 棋盘（红/绿/蓝/白）。对照精灵使用
`ambientScale=1` 的引擎 fragment，因为默认 `0.2` 会把 255 缩到 ~51，采样判据会在正确 UV 下失败。
`tina_sample_2d_shader_materials` 用同一 program、三套独立 uniform binding 证明 material 不是
“换一张图”，并额外把其中一个 material 的两个 value **倒序**发布来锁定“按名匹配”：`flatMaterialTexelDistance == 0`
要求它落在自己 UV 指向的纹素上，而按位取值会让 UV 出界钳到别的边缘色——同样平坦，所以
`flatMaterialSpread` 单独看对这类缺陷是失明的。

同一个判据也是自定义 sampler 的像素证据：`fs_tint.sc` 声明 `SAMPLER2D(s_mask, 2)`，只有那个 material 在
**同一个 binding key** 上发布一张 1×1 青色贴图（`setShaderTextureBinding`），于是它的期望色从 `(255,40,40)`
变成 `(0,40,40)`，`flatMaterialTexelDistance == 0` 仍然成立。另外两个 material 不发布贴图，拿白色兜底，
像素不变。已实测的反向对照：把 backend 的 stage 故意加一，stage 2 就没人绑，mask 采到全黑，整帧 material
区域塌成同色，`minimumMaterialSeparation` 从 43 掉到 0、`flatMaterialTexelDistance` 从 0 变成 26。
青色而非灰度：错绑时红色通道从 0 变回 255，是整条通道的差，而不是一个可能被容差吞掉的偏移。

一个 value binding 表带着“我的哪个值喂它那个 author uniform”的解析结果（`ShaderUniformBindingTable`
的 `valueIndices`），按 `ShaderSlot::authorUniformsRevision` 作废。缓存放在 binding 表侧而不是 program
侧，因为多对一的方向是 material→program：同一个 program 一帧内被多个 binding key 轮流绘制，缓存挂在
slot 上会在交错序列里每 draw 都 miss，比不缓存更慢；而一个 key 发布一次、之后被每个引用它的 draw 读取。

Scene 侧的入口是 `SpriteRenderer2D::shader`（一个 weak Shader `AssetHandle`）。extraction 要求
`shaderBindingResolver` 与 `shaderUniformBindingResolver` **成对**提供，并把同一个 handle 解析成
`FrameResourceKind::Shader` 和 `FrameResourceKind::ShaderUniforms` 两个 ref；任一缺失、解析为空或
asset 已 unload 都以 `SceneErrorCode::UnresolvedSprite` 失败，不回落引擎 fragment。uniform 值不放在组件里：
`Asset::ShaderBindingRegistry` 在注册 program 时就分配一个默认 uniform slot（键来自与 shader binding
独立的 namespace）。需要同一 program 的多套参数时，调用 `createMaterialInstance()` 获得
generation-safe `ShaderMaterialInstanceId`，再通过 `setMaterialInstanceUniformValues()` 和
`internMaterialInstanceUniformFrameResource()` 发布独立的 FrameResource。实例持有 Shader Lease，
销毁前禁止 shader retire/hot-reload，避免参数表引用悬空 program；实例句柄本身不得写入 cooked/world schema。

### 自定义 sampler（device 与 sample 已接入，Asset authoring 尚缺）

作者的 fragment 现在可以声明 `SAMPLER2D` 而不只是 `vec4`。纹理经
`IRenderDevice::setShaderTextureBinding(key, {samplerName, GpuTextureId}[])` 发布，key 与
`setShaderUniformBinding` **同一个 namespace**——一个 material 就是一个 key，数字和纹理各占一半，各自
用空表清除自己那半（清一半不动另一半，这条有单测钉住，因为它的失效是静默的：纹理被误删只会回落到默认
纹理而不报错）。

**stage 预算是硬约束。** bgfx 每 draw 只有 16 个 texture stage（`BGFX_CONFIG_MAX_TEXTURE_SAMPLERS`），
Sprite2D 引擎占 0..1，Mesh3D 引擎占 0..14（base color / MR / normal / CSM atlas / 三张 IBL /
spot shadow / 六张 point shadow face / emissive）。所以作者上限**按 kind 不同**：Sprite2D 8 个（受 binding 表
`MaximumValueCount` 而非硬件限制），Mesh3D 只有 1 个。超出在 upload 时 `InvalidShaderUpload` 拒绝——
接受它等于让多出来的 sampler 去读引擎刚绑在那个 stage 上的纹理。stage 在 upload 按反射顺序一次分配好，
不是每 draw 挑，否则会和引擎的固定分配撞车。常量由公开的 `GpuShaderTextureStages` 统一定义，
cooker 与 backend 共用。PostProcess 保留 stage 0/1 给 source/auxiliary，作者从 stage 2 开始，最多 8 张纹理。
Shader payload 当前为 schema v5，旧二进制必须重新 cook；sample cook 的文件依赖包含 cooker executable，
避免工具已升级而增量构建仍交付旧 schema payload。

绑定时校验的是"这个 id 是本设备的活资源"，不只是形状：draw 阶段没有报错渠道，只能回落默认纹理。已发布
但随后被 retire 的纹理在 draw 时回落到该路径自己的默认纹理（Sprite2D / Mesh3D 各有一张），**不是**跳过
绑定——跳过会采到上一次 draw 留在那个 stage 的纹理。

产品装配入口：
`samples/2d_shader_materials/core/main.cpp:611` 与 `:883` 直接调用 `device.setShaderTextureBinding()`，
配套 shader 在 `samples/2d_shader_materials/assets/fs_tint.sc:26` 声明 `SAMPLER2D(s_mask, 2)`，
门禁字段 `flatMaterialTexelDistance` 由 `tools/windows/RunProduct2dGate.ps1:486` 断言。

作者纹理仍经 device SPI 绑定；`ShaderBindingRegistry` 的 material instance 只管理程序与 uniform
参数，不复制 Texture Lease 逻辑。按 AssetId 管理作者 sampler 纹理仍是后续独立切片，不能把 GPU id
直接写进 Scene 或 cooked schema。

## Mesh3D 自定义 fragment

Mesh3D 与 Sprite2D 共用同一套 Shader payload / registry / extraction 接线，差别只在 vertex
stage 与引擎 uniform 集。`RenderMesh3DItem` 与 `RenderSkinnedMesh3DItem` 都携带 optional
packet-local `shader` / `shaderUniforms`。空 shader ref 走引擎 `fs_tina_opaque3d_mr`；非空
ref 必须在 `submitFrame` 前解析到 live Mesh3D program，否则以 `ShaderNotFound` /
`InvalidFrameResource` 失败，**不会**回落到引擎 fragment。蒙皮 item 不 batch，shader 挂在
item 上而不是 batch key 上。

作者 fragment 必须 `#include <tina_mesh3d.sh>`，`$input` 必须是源文件第一行，且必须与
`tina_opaque3d_mr.def.sc` / `tina_opaque3d_skinned.def.sc` 的 varying 集一致：
`v_color0, v_texcoord0, v_normal, v_worldPos, v_tangent`。两份 `.def.sc` 的 varying 相同，
bgfx 按 varying 名表的 murmur 链接，所以**一份** cooked Mesh3D fragment binary 同时链接刚性
与蒙皮 vertex stage，不需要 `GpuShaderKind::SkinnedMesh3D`。蒙皮 palette
（`u_tinaSkinPalette` 等）在 vertex stage，不进 fragment 契约头，也不从作者 uniform 表里扣。
作者只实现 `tinaMesh3DFragment(baseColor, texcoord0, normal, worldPosition, tangent, frontFaceSign)`，
返回线性 `vec4`，不再自行定义 `main()`。引擎入口负责 MASK、emissive 与输出色彩空间；上传反射检查
必需的 material uniforms，旧 Shader schema v1 不兼容。三类灯光的 static/skinned depth pass 均由引擎
负责，并使用与主绘制一致的 baseColor alpha 和 cutoff；Blend 不投射阴影。

上传时一次反射、两次 `createProgram`；刚性成功而蒙皮失败则整次 upload 拒绝，避免蒙皮 draw
静默跑引擎 fragment。`liveResources` 按一次 upload 计一份，第二个 program 销毁时不另减。
作者 uniform 同样每 draw 按名重发，未提供的名字显式写零，避免继承上一批的值。引擎 Mesh3D
lighting（最多 4 个 directional、8 个 point、8 个 spot）仍由 pass 提交；Sprite2D lighting
是另一套上限（8 个 point、32 条阴影线段），不要混用。

Scene 入口是 `MeshRenderer3D::shader` / `SkinnedMeshRenderer3D::shader`。extraction 用与
Sprite2D **同一对** `shaderBindingResolver` / `shaderUniformBindingResolver`；失败码是
`UnresolvedMesh`。World2D snapshot 不序列化 3D 组件。后处理 `CustomShader` 与替换 vertex
stage 都不在本路径。

### cooked mesh 自带默认 fragment

cooked StaticMesh / SkinnedMesh 可以自己指定默认 Mesh3D fragment stage，这样一份网格不必靠每个
组件重复填 handle。wire 侧是 payload flag 加一条 cooked dependency 两者**必须同时存在**：

- `StaticMeshWire::SchemaVersion = 3` / `SkinnedMeshWire::SchemaVersion = 4`，
  `flags` 的 `FlagHasShaderOverride` 位在 payload offset 32。
- 同一个 cooked 文件必须带一条 `{AssetKind::Shader, DependencyFlags::Required}` dependency。
- 位置**不是**契约的一部分：`parseCookedAssetView` 要求整条 dependency 流按 AssetId 严格升序，
  所以 override 的下标由它的 id 决定，任何读取方都不能按顺序取"最后一条"。
  `Asset::readMesh3DShaderOverride`（`include/tina/asset/Mesh3DShaderOverride.hpp`）按
  `AssetKind::Shader` 选取，并双向校验：只有 flag 没有 dependency，或只有 dependency 没有 flag，
  一律 `InvalidCatalogConfig`。前者会让网格索要一个没人能解析的 fragment stage，后者会让 override
  对所有 payload reader 隐形却仍然 pin 住那个 Shader。它只做解析，不持有任何 lease——
  shader 的 lease / `GpuShaderId` / binding key 仍全部归 `ShaderBindingRegistry`，
  `Mesh3DBindingRegistry` 仍只拥有 mesh/material/texture。

cook 侧入口是 `staticmesh <id> cube [shader <shader32hex>]`；三 token 的旧形式语义不变。

extraction 侧是另一对**以 mesh handle 为 key** 的 resolver：
`mesh3DDefaultShaderBindingResolver` / `mesh3DDefaultShaderUniformBindingResolver`。key 是网格而
不是 shader，因为只有网格的 cooked dependency 知道它指了哪个 Shader。优先级是
**组件覆盖 cooked**：`MeshRenderer3D::shader` 非空就用它，此时这两个 resolver 完全不被调用；
为空才回落到 cooked 默认；两者都为空才走引擎 fragment。resolver 未设置不算失败（没有 cook 默认的
调用方保持原行为），但一对 ref 只解析出一半就是缺陷，返回 `UnresolvedMesh`——program 缺 uniform
槽会在 submit 期 fail closed，那里已经没法返回错误了。刚性与蒙皮走同一个解析函数，因为一份 cooked
fragment binary 同时链接两个引擎 vertex stage。

Direct3D 11/12 上传 BC1、BC3、BC7 时，基础层的宽高必须为 4 的倍数。
后端在分配内存和调用 bgfx 创建之前返回 `InvalidTextureUpload`，防止无效原生创建进入异步渲染线程。
尾部 mip 的宽高允许小于 4。其他后端维持自身格式和尺寸能力检查，
Cooker 可表示非整块逻辑尺寸不代表所有 GPU 后端均能原样创建。小图的资源建议见 [纹理压缩](resources.md)。

Texture2D cooked wire 当前为 schema v2。格式集合固定为 `Rgba8Unorm`、BC1/BC3/BC7 与 ASTC 4x4；
色彩空间是 Linear 或 sRGB；sampler 支持 Repeat/Mirror/Clamp/Border、Point/Linear，以及必须同时用于
min/mag 的 Anisotropic。公开契约不提供逐纹理的数值 anisotropy 上限，因为 bgfx 只能兑现 sampler enable
与 device-wide maximum。单级纹理必须使用 `mipFilter=None`；多级纹理必须从 base level
连续减半到 1x1，并选择 Point 或 Linear mip filter。Asset parser 同时核对 cooked header 的 type version，
因此旧 v1 payload/type version 不走兼容分支。

这里的“支持”是 schema、typed reader、Asset→Render 映射与 Null/bgfx upload 能消费调用方提供的完整数据，
不表示生产 cooker 已会生成高级数据。

`MediaCook`、`GltfCook`、`CatalogCook` 与 `assetc` 的 RGBA8 输出路径已使用
`writeMippedTexture2DPayloadBytesRgba8` 生成 mip。生成时在线性空间按 alpha 加权，再存回 straight RGBA；
这不替代源图边缘处理、atlas gutter 或正确的 blend 合约。

recipe 侧有 referrer 派生规则：一个 `texture2d` **当且仅当没有任何 referrer 从它身上
切子矩形时**才得到完整 mip 链（`writePendingRecipeTexturePayloads()`，`src/asset/CatalogCook.cpp:708`）。
理由是无 gutter 图集自动生成 mip 会跨精灵边界混色 —— 3×1 角色图集的 1×1 级就是 idle+walk+hit 的均值。
`sprite` 只有 UV 恰为 `0 0 1 1` 才算采样整图，`tileset` 按定义切网格，**无法识别的 referrer 一律按切割
处理**（猜「整图」会给图集混色，猜「子矩形」只是少一条链，两个方向代价不对称）。
该保护属于 Catalog recipe 路径；独立 MediaCook 导入默认生成完整 mip，无法知道未来会如何切图。

**仍属剩余工作：** 像素格式只有 `Rgba8Unorm`（无压缩/transcode），以及 source sampler authoring
（wrap/filter/anisotropy 不可在 recipe 里授权）；高级格式目前只能由直接 C++ payload API 提供。
glTF 将 baseColor/emissive 按 sRGB cook，normal/metallicRoughness 按 Linear cook。

`createTexture2DBinding()` 分配的 key 单调且解绑后不复用；backend bind 失败不消费候选 key。
caller-chosen `setTexture2DBinding()` key 与 allocator-managed key 共用 device namespace，registry
管理期间不得混用。

Mesh3D mesh/material 分别使用独立的 device-instance allocator namespace。两类 key 都从2开始并分别保留
内置 mesh/material key 1。两类 key 都只在完整 backend bind 成功后消费；当前实现会在 backend 清除 binding 后复用 key，
因此裸 key 不能作为跨解绑/跨帧的稳定资产身份；持久引用仍使用 AssetHandle，帧引用仍使用 FrameResourceRef。
caller-chosen setter 与同类 allocator-managed key 不得混用。`setMesh3DMaterialBinding()` 先完整校验三张
可选纹理与 factors，再原子替换整组状态；`clearMesh3DMaterialBinding()` 幂等清除整组状态。

`GpuTextureId`/`GpuMeshId` 是 backend owner-scoped generation handle，不是 AssetHandle。wrong-owner 与销毁后
stale handle 都失败；Asset Catalog 使用 `AssetId`。2D extraction resolver 把 live Sprite/Tileset handle 映射并 intern 为
packet-local ref；3D Prefab 先映射 weak AssetHandle，Mesh3D registry 再把 live mesh/material binding intern
为 packet-local ref。backend 只在同步 submit 中解析 descriptor 内的 device key，再映射到 GPU handle。
`validateTexture2D()` 不消费候选 handle；成功只证明其 owner/index/generation 当前能在目标 device 的
Texture2D storage 中解析，失败不改变 generation storage、binding 或 retirement 状态。

`Mesh3DBindingRegistry` 是 3D resident owner：Mesh entry 持有 `AssetLease`、`GpuMeshId` 与 binding；Material
entry 持有 `AssetLease` 与 binding；Texture entry 按 `AssetId` 唯一持有共享 `AssetLease`/`GpuTextureId`，
并以 material reference count 阻止过早 retirement。geometry/material ref 的首次 intern 持有 entry borrow
pin；active packet 结束前拒绝对应 retirement。Mesh/Texture 通过 lease-consuming AssetSystem transaction
交给 backend retirement，Material 清除原子 bundle 后仅释放本 registry 的 Lease，不隐式 logical unload。调用方不再保留 registered flag、
第二份 GPU cleanup 账簿或持久 binding key。

`UploadTicketLedger` 与 `CpuSubmissionCompletionLedger` 仍分别表达 staging 与 CPU completion。GPU 资源
retirement 不复用它们：`destroy*` 是无外部 pin 的便利入口，`retire*` 成功才转移 pin；
`RenderStatistics` 分别报告 `pendingGpuRetirements/completedGpuRetirements`。因为 upload ticket 只管
staging 所有权，它没有失败状态可报（`submit()` 之后没有可失败的环节）；`UploadTicketState::Failed`
是那套被取代的 fence 设计的残留，已于 2026-08-28 删除。

bgfx retirement marker 使用 1×1 source texture 与 `BLIT_DST | READ_BACK` destination texture；在最后一个
view 提交两个完整的 `TextureRegion` 做 blit/readback，仅以 `bgfx::read()` 的 ready frame 判断完成。active/suspended/capture/drain 都会
推进同一 timeline；uint32 frame wrap 使用半区间比较。缺少 blit/readback capability 时，带外部 pin 的
请求在任何 generation/binding/native slot 变化前返回 `GpuRetirementUnsupported`，且不消费 pin；无外部
pin 的 destroy 则立即使逻辑 handle/binding 失效并把 native handle 交给 `bgfx::destroy` 的 backend-owned
deferred destruction，不进入 marker timeline。只有已经进入 marker timeline、但有界 drain 未完成的外部
pin，才以 `bgfx::shutdown()` 返回作为 hard completion fallback。

## 后处理与 offscreen（RenderPostProcess）

`RenderPostProcessChainView` 是 `RenderFrame` 上的可选 offscreen/HDR 图，与 `primaryWorldScene`
遵循同一条 submit-call-local 借用契约。它承载 HDR scene target、downsample/upsample pyramid、offscreen pass、decal、
fog、bloom、tone mapping 与自定义 step。

**核心 pass 枚举保持冻结。** `RenderPassKind`（Clear / 三种 shadow depth / Opaque3D / Transparent3D /
Sprite2D / UI）不因新增效果而改变；后处理由**另一个**枚举 `RenderPipelinePassKind` 承载，
`buildRenderPipelineSchedule()` 只规划扩展 pass。顺序固定为
offscreen scene → primary scene → decal → fog → bloom（prefilter / downsample×N / blur /
upsample×N / composite）→ Copy/CustomShader steps → tone mapping → UI composite。Bloom 两个 pyramid 的 level 0
均为 scene 半分辨率，逐级减半到至少 1；两个 target 必须有请求的完整 mip 范围。每个 logical mip
使用独立 native texture，避免 D3D11 whole-texture SRV 与 RTV 重叠。Fog/Decal/Bloom composite 通过
固定功能混合写入目标，不把目标同时绑定为 sampler。

**`enabled()` 不把 tone mapping 计入。** `ToneMappingDesc::operation` 默认是 `AcesFitted`，而每个
`RenderFrame` 都携带一个默认构造的 chain；若默认 operator 参与判定，则**任何**从未提到后处理的帧
都会被报告为「请求了后处理」，随后因为没有 scene color target 而无法通过自身校验。tone mapping 是
offscreen 渲染的一个**阶段**而不是独立开关，只有别的东西先 opt in 时才生效。同理，
`buildRenderPipelineSchedule()` 对未启用的 chain 直接返回空 schedule。

**Binding key 0 永远表示主 surface**，不可被 `setRenderTextureBinding()` 占用；这让 chain 用 0 表达
「输出到 surface」而无需额外 flag。Copy/custom step 只允许显式离屏 subresource，不能读写 key 0；
最终输出 transform 独占主 surface，`ToneMappingOperator::None` 也执行 linear → sRGB 编码。
chain 引用的每个非零 key 必须在使用它的那一帧之前完成绑定，
否则 submit 返回 `RenderTextureNotFound`。校验与绑定解析都发生在任何帧状态推进之前，因此被拒绝的
帧不消费 frame index。

**当前后端支持面：**

| 后端 | 行为 |
| --- | --- |
| Null | 创建/绑定/销毁 RenderTexture；共享 role/extent/mip/sample/alias 校验；主场景和离屏 Scene/UI 资源预检；校验 PostProcess 程序 kind/generation 与材质纹理寿命、构建 schedule。内建效果执行 reference probe，自定义 binary 不做像素模拟。统计仅在成功提交非 suspended 帧时推进 |
| bgfx | RenderTexture 格式能力检查、离屏 framebuffer、HDR scene、Decal、Fog、Bloom pyramid/composite、Copy/CustomShader、tone mapping 与最终 UI；多场景 transient budget 和动态 view 预检，retirement marker 位于最后一个 view |

深度效果要求 perspective camera 与 sampled single-sample depth；3D 离屏场景要求 depth attachment。
编译、Null reference math 与 bgfx 资源测试不替代真实 GPU HDR/Bloom、MASK 阴影与 Editor 导入画面的视觉验收。

### PostProcess 自定义 fragment 与 State 入口

`ShaderKind::PostProcess` / `GpuShaderKind::PostProcess` 使用引擎 fullscreen triangle vertex stage，
作者只替换 fragment，varying 为 `$input v_texcoord0`。包含 `tina_postprocess.sh` 后，通过
`tinaPostSample(uv)` 读取指定 source mip；helper 统一处理 RenderTexture 的 UV 原点。
输入/输出均为 scene-linear，作者不能自行添加 sRGB 编码；最终输出变换仍由引擎执行一次。
`u_postSourceInfo.xy` 是 source reciprocal extent，`.w` 是 logical mip；`u_postDestinationInfo.xy`
是输出 extent。`s_postSource`/`s_postAuxiliary` 与 `u_post*` 都由引擎保留，作者参数继续使用独立
vec4/texture material table，不复用 shader key。每次 draw 重发全部作者值，未设置项用零/白纹理，
不会继承上一材质；硬件上限内的索引缓存不在 submit 期间分配。

普通 State 在 extraction 时把 Shader registry 的当前 packet refs 放进
`PrimaryPostProcessSettings::customEffects`，设置 `customEffectCount` 后调用 `setPrimaryPostProcess()`。
Runtime 拥有 scene/depth/Bloom 与最多两张全分辨率 effect target，resize 先构建完整候选再替换，
失败保留资源供重试；两步以上重复利用 ping-pong，不为每一步分配一张纹理。停用请求会退役目标，
最小化保留上一组资源；下一帧必须重新提交 refs，不允许跨 packet 借用。

低层 `RenderFrame::postProcess.customSteps` 仍可指定显式离屏 subresource。两后端在提交前拒绝
缺失/过期/错误 kind 的 shader、过期的作者纹理和 source/destination alias；不回退内建 fragment。
Shader 上传、反射与 native program 注册使用 RAII 回滚，内存失败不会遗留孤立 fragment/program。

Shader material instance 复用 Core owner-aware `GenerationPool`，不再用可手工构造的 index/generation
二元组；跨 registry 句柄、已销毁实例与 generation 回绕都不能误指向另一个材质。实例占用期间阻止对应
shader 的直接退役和 Catalog replacement，借用 pin 归还前阻止实例销毁。两类阻断都保留 owner 供重试。

`samples/postprocess_custom` 是完整消费者：构建时 `tina_assetc --shader-kind PostProcess` cook，
运行时通过 `uploadShaderFromCooked()` 上传同一程序，以两套独立材质连续执行，再由 Runtime 输出。
`--verify --frames=24` 才启用双相像素校验，比较两次材质乘积与 CPU tone-map reference；不把
Null schedule 或单纯 exit 0 当作自定义 GPU 程序生效的证据。

## bgfx backend

当前私有 backend 已实现：

- native WindowSurface 初始化、resize/suspend、submit/present/shutdown；
- transient frame budget 与容量失败；
- Sprite2D textured quad pass + frame-scoped 0..8 point lights；
- Opaque3D/Transparent3D metallic-roughness Cook-Torrance GGX mesh pass 与 Opaque/Mask static/skinned shadow depth pass（优先消费 frame-scoped 0..4 directional + 0..8 point + 0..8 spot lights；可选 split-sum IBL；每个 scene 只编码一次 uniform arrays）；
- 确定性 `Clear -> CascadedDirectionalShadowDepth[0..3] -> SpotLightShadowDepth -> PointLightShadowDepth[0..5] -> Opaque3D -> Transparent3D -> Sprite2D -> UI` scheduler；三类 shadow resource 使用 startup-only 配置 extent，且都不取得 primary-surface clear ownership；
- UI solid/glyph pass；
- Texture2D/GPU mesh/EnvironmentMap/RenderTexture generation storage、静态与蒙皮 vertex layout 及 key binding；
- Texture2D/GPU mesh/EnvironmentMap/RenderTexture backend-proven retirement marker、suspend flush 与 shutdown hard drain；
- present 后 primary framebuffer capture；
- D3D11/OpenGL/Vulkan 对应 embedded shader 选择（按构建与平台可用性），可选加入 OpenGLES。

### Embedded shader profile 与 OpenGL ES

Shader payload 采用 `ShaderWire::SchemaVersion = 5`。OpenGL 目标要求 GLSL 330。所有自定义 Shader 都要用当前版本的
`tina_assetc` 和配套 `shaderc` 重烹并重新发布 Catalog，旧 schema 直接拒绝。`--shader-profile glsl330` 只生成桌面 GL 变体。
默认自定义 Shader 生成 glsl330、spv、essl300、mtl 和 Windows 的 dxbc。`TINA_BGFX_D3D11_ONLY` 生成的工具默认只烹 dxbc。

内建 scene、static/skinned shadow 与 fullscreen post-process shader 二进制由
`cmake/TinaBgfxEmbeddedShaders.cmake` 的 `tina_bgfx_shader_profiles()` 统一决定 profile 集合，
`src/render/bgfx/BgfxEmbeddedShader.hpp` 统一定义 profile 表。默认 `glsl`(330) + `spv`(spirv)，
Windows 额外 `dxbc`(s_5_0)。

后缀不是自选的：bgfx 自己的 `bgfxToolUtils.cmake` 在 `_bgfx_get_profile_ext()` 里给出
`330→glsl`、`300_es`→`essl`、`spirv→spv`、`s_5_0→dxbc`、`metal→mtl`，注释标明
"consistent with embedded_shader.h"。`spv` 固定用 `platform=linux`，与 bgfx
`bgfxToolUtils.cmake:650` 对 spirv 强制 LINUX 的做法一致，不要"顺手"改成目标平台。

`TINA_RENDER_BGFX_MOBILE_SHADERS=ON` **同时** cook `essl`(300_es, platform=android) **与
`mtl`(metal, platform=ios)**（`cmake/TinaBgfxEmbeddedShaders.cmake:48-59`；2026-09-05 更正：此处原
只说「额外 cook `essl`」并把 Metal 写成未来待办，已过期）。Metal 在 Windows 上即可 cook —— shaderc 经
SPIRV-Cross 走 GLSL→SPIR-V→MSL 并产出内含 MSL **源码**的 bgfx 二进制，由设备上的 Metal runtime 编译，
不需要 Apple 的 `metal` 工具链，故该分支不以 `APPLE` 为条件；注释记 2026-09-03 已验证 11 个 shader 全部
cook 通过。4 张表因此同时启用 `RendererType::OpenGLES` 与 `RendererType::Metal` 条目 —— **不要**以为
一份 ESSL 二进制能覆盖 iOS：Apple 已弃用 OpenGL ES，现代 iOS 上 bgfx 一律选 Metal，缺 Metal 条目会让
program 创建直接失败（`src/render/bgfx/BgfxOpaque3DShader.cpp:55-56`）；同一个
`if` 同时设置 option 与编译宏 `TINA_RENDER_BGFX_MOBILE_SHADERS`，因此表不可能引用 cook 步骤没产出的
header。该选项在桌面上也可开启，这是刻意的——否则 ESSL 分支只会被没人运行的工具链编译，正是已删除的
`cmake/ShaderUtils.cmake` "假装 Metal/GLES 已就绪"的成因（[ADR 0032](adr/0032-mobile-platform-contract-boundaries.md) 第 5 节）。

**未采用 bgfx 的 `bgfx_compile_shaders()`**：它按 profile 分子目录输出（我们的表按后缀平铺引用，且
`100_es`/`300_es` 会撞同一个 `essl` 目录）、按**宿主**平台选 profile（而 C5 要的正是在 Windows 上 cook
android essl）、并把 `-O` 绑定到 CMake 配置（会改动 Debug 的 shader 二进制与产品像素指纹）。只采纳其命名
权威。

这一步只证明**编译与查表**：ESSL 二进制能产出、表能命中。GLES 上的实际绘制仍需真机或模拟器。

`tina_sample_2d` 已使用 Cooked Texture2D 与产品 sprite binding；`tina_sample_3d` 已使用 Cooked
StaticMesh/Material/Prefab 的 **双 mesh** engine-provided、State-owned registry binding（3D-001 / N15），
N16.4 再统一其 Lease/GPU/binding owner 与 packet-local resource ref；Material 通过原子 bundle 提交
baseColor/MR/normal/factors；当前 Scene `DirectionalLight3D`/`PointLight3D`/`SpotLight3D` 每帧提取到
RenderScene snapshot，point/spot influence sphere 在容量检查前按 PerspectiveCamera3D frustum cull；产品
Catalog 另加载 deterministic RGBA16F/RG16F EnvironmentMap 并绑定 split-sum IBL。complete-PBR fixture 的 NORMAL+UV primitive 由 Cooker 生成
MikkTSpace tangent 并走唯一 P3N3T4UV2 upload；缺少 NORMAL 或 TEXCOORD_0 的 primitive 在 Cooker 阶段显式失败。

## Surface 与线程

RenderDevice 由创建线程拥有。WindowSurface lease 在 Platform 创建窗口后交给 Render factory，Render
成功后 Platform 才发布窗口。每帧 surface/metrics revision 必须单调一致；suspended frame 不调用
present。

同一 Visual Studio build tree 的 Debug/Release 构建串行执行；不允许两个 GPU sample 同时复用同一
固定证据目录。截图通过只证明特定 backend/尺寸的画面，不替代结构化资源账本和生命周期测试。

## 验证

```powershell
cmake --preset windows-msvc-vnext-bgfx
cmake --build --preset windows-vnext-bgfx-debug `
  --target tina_tests tina_render_scene_tests tina_render_bgfx_tests `
           tina_ui_render_integration_tests tina_sample_2d tina_sample_3d --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_render_bgfx_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_2d.exe --frames=300 --frame-delay-ms=0
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_3d.exe --frames=30 --frame-delay-ms=0
```

测试映射与 Visual 证据规则见 [测试说明](testing.md)。`RENDER-001` 已落地 Cook-Torrance GGX、
MR/normal/factors、有界4 directional + 8 point + 8 spot-light 描述、Scene component 到逐帧 RenderScene snapshot，
以及 cooked diffuse/specular/BRDF split-sum IBL，
以及 authored/MikkTSpace P3N3T4UV2 tangent 到 signed-scale-correct TBN 的完整路径；
产品 sample 的3个 directional entity，以及 PointLight3D/SpotLight3D 各自
authored/committed/culled=`3/2/1` 连续300帧稳定提交，并由首个可见 SpotLight 与 PointLight 分别提交固定
单灯 shadow。product-3d schema 16（当前 `samples/3d_product/platforms/desktop/DesktopMain.cpp:3240` 发出的值；
此处原写 schema 14，已落后两版）固化两类 authored/submitted=`1/1`，PointLight shadow 另由 on/off
中央 3D RGB ROI fingerprint 与正逐像素 L1 差分证明实际影响像素。startup-only shadow extent 配置已闭环；
通用 GPU submission fence 与跨 DPI/GPU visual gate（`UI-003`）仍后置；Texture/Mesh/EnvironmentMap
resource retirement 已不属于这些后置项。
