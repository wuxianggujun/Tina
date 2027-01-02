# Public API

## SDK 0.6.0 接口迁移

将游戏的 `find_package` 请求改为 `0.6.0 EXACT`，重新配置并重编所有使用 Tina 头文件的目标。
菜单可调用 [`hasCommittedLayout(node)`](ui.md) 判断新控件是否已发布，再设置默认焦点。
源图片导入的 `TextureImportCompression::Bc1` 生成 BC1 RGB 纹理，要求所有源像素完全不透明。
CLI 对应 `--texture-compression bc1`。`Automatic` 继续沿用 RGBA8/BC3 策略。
TextEdit 的选区和光标通过 `followsGlyphRun` 共用字形基线与吸附策略。手工构造装饰条目时，
该标记只能用于无旋转、无圆角的普通 SolidQuad，不能同时标记为边框或网格。

- DataGrid 的表头和单元格使用 `UICommittedPaintEntry::gridPart` 区分背景、右线和底线。`worldRect` 保存
  完整单元格，圆角内层填充保留内收矩形。分隔线的像素范围见 DisplayList 的 `bounds`。网格条目只允许无旋转的
  SolidQuad，只有 `Background` 允许圆角和边框标记，圆角外框和内层填充的 `gridPart` 必须一致。
  其他条目保持默认值 `None`。读取快照的程序需与 SDK 一起重编。
- 直角边框的 `UICommittedPaintEntry` 用 `borderEdge` 标识上、左、下、右边，`borderWidth` 保存逻辑边宽。
  此时 `worldRect` 记录完整外框，单条边的实际像素范围见 DisplayList 的 `bounds`。仅无旋转、无圆角的
  SolidQuad 支持该标记，外框宽高都必须大于两倍边宽。其余条目保持 `None` 和 0。读取快照的程序需与 SDK 一起重编。
  手工指定初始化字形条目时，`glyphPixelSnap` 现在紧随 `glyphImageKind`，位于 `glyphDistanceRange` 之前。
- `UICommittedPaintEntry::roundedBorderInset` 仅用于圆角边框紧随其后的内层填充，单位是逻辑像素。
  手工构造快照时，其余条目保持默认值 0。内层必须与前一条外框的节点、布局序号、裁剪和内收矩形匹配，
  配对无效会返回 `InvalidArgument`。正常使用 `UIBoxPaint` 的调用方无需改动。
- `ShaderBinaryProfile::Glsl330` 和 `GpuShaderBinaryProfile::Glsl330` 对应 `glsl330`。Shader schema v5 要求重新烹制所有 Shader 资产。
- `AudioEngineConfig::streamSlotCapacity` 独立控制流式并发。设置为 0 只允许 clip。默认容量、槽回收与计数见 [音频](audio.md#流式内存预算)。
- `Scene::resolveWorldCamera2DInput` 读取已更新的 WorldTransform，`RenderCamera2D::fromInput` 应用像素吸附。地图需求和渲染使用相同坐标。
- `IRenderDevice::statistics()` 返回最近提交的 `lastPrimaryScene`、2D 批次与纹理切换、上传字节和可选 `RenderBackendSample`。
  `gpuFrame` 标识计时来源帧。缺失计数用空 optional，Null 设备不提供硬件样本。累计值和帧值的区分见 [面板说明](editor-2d.md#performance-面板)。
- `EngineConfig::androidVulkanFrameLatency` 经两种渲染工厂传递到 `RenderDeviceCreateParams`，仅 Android Vulkan 使用，接受 1（默认）或 2。
- `RenderStatistics::frameTiming` 记录最近一次成功呈现的帧号、提交、呈现调用和上传的 CPU 耗时以及上传次数。没有读数时为空。
  `RenderBackendSample` 单独给出后端 CPU 帧间隔、渲染线程提交耗时、GPU 时间和线程间的两个等待方向。
- `lastUIBatches`、`lastCulledUIBatches` 和 `lastUIImageResolutions` 覆盖最近成功提交的所有场景。`idleShadowReleases` 是累计回收组数。
- `RenderBackendSample::transientVertexUsedBytes` 和 `transientIndexUsedBytes` 分别报告后端采样帧的瞬态数据用量。
  两项各自可缺失，采样可能落后于预检帧。
- `RenderBackendSample::peakRequestedDrawComputeCalls` 和 `drawComputeCallLimit` 分别报告设备生命周期内的
  单帧 draw / compute 请求峰值和后端硬上限。两项各自可缺失。`drawCalls` 仍报告样本帧的 draw 次数。
- `RenderStatistics::geometryBudget` 在 bgfx 首次完成几何需求统计后提供最近预检帧的顶点与索引请求量。
  顶点请求量包含按实际分配顺序计算的对齐填充。索引请求量按 U32 累加。
  配置上限、设备生命周期内的请求峰值和两类拒绝次数也随同返回。Null 保持空 optional。
  `vertexReservationBytes` 和 `indexReservationBytes` 给出允许自动收缩的下限。
  两项配置默认分别为 6 MiB 与 2 MiB，接受非零且按 16 字节对齐的值。详见 [瞬态几何预算](rendering.md#瞬态几何预算)。

公开结构布局已变化，SDK 和应用需要一起重编。

## 接口范围

本文描述当前 `include/tina` 公共面和 CMake target。它不是未来 SDK 愿望清单；尚未存在的能力（通用
event queue、通用 GPU submission fence 等）列在末尾。State 栈、FramePin、startup-only shadow extent 配置与 present-return CPU completion
首切片**已经存在**。

## 容量语义

[ADR 0052](adr/0052-demand-driven-memory-policy.md) 已取消统一固定容量政策。本文的 fixed-capacity 描述仍表示对应当前实现，不是新接口必须遵守的规则；未迁移的 `capacity` 不会因文档更新自动变成初始预留。新接口区分 initial reserve、soft byte budget 和有依据的 hard limit，迁移时一次更新源码与消费者，见 [内存策略](memory-policy.md)。

**SDK 0.5.0 破坏式迁移：** AudioClip schema v2（MemoryPcm / EncodedStream，拒绝 v1）。
**SDK 0.4.0 破坏式迁移：** Gameplay 的 `initialTimerReserve/initialActionReserve/initialSubscriberReserve`、
AI 的 `initialSlotReserve`、Navigation 的 `initialBlockerReserve` 与 PhysicsNavigationSync2D 的
`initialRegistrationReserve` 均为可增长预留且允许 0；旧 capacity 字段/查询接口删除。
Core pool 新增稳定分块 `reserve()`，但 `tryEmplace()` 不自行增长。Action/BT/FSM 不再有任意节点数量上限。
Signal `emit/drain` 计数改为 `Result<Core::usize>`；Navigation per-cell blocker count 改为 u32；
`ITaskSystem` 新增 pure virtual `failureStats() const noexcept`，TaskGroup 新增 `failedCount()`。
World、AssetStore/AssetSystem、PlatformEventSubscriptions 与三类 GPU binding registry 同样改用 `initial*Reserve`，
0 合法且允许超预留增长；World/Store 的 `reserveAdditional*()` 为批量发布准备稳定空间，`reserved*Slots()` 不代表上限。
SaveStore 删除 slot 数量配置，Editor World2D/World3D document 删除重复 entity/node 配置，Catalog reload 删除迁移数量配置。
完整旧→新 API 表、生命周期变化和未迁移 owner 见 [内存策略](memory-policy.md) /
[ADR 0065](adr/0065-demand-grown-runtime-owners.md)。头文件与二进制须同版本重编，未重新发布的 0.3.0 安装包不能混用。

## 分层

### 虚拟资源包公开契约

`Core::PackageReader::Open/FromMemory` 持有不可变存储；`viewFile` 返回 owning
`PackageFileView`，`readFile` 才显式复制到调用方 PMR。所有读取校验摘要，0 byte budget 表示不追加限制。
`writePackageFile` 借用输入 spans，经 `writeFileParts` 原子发布 TPCK schema 2。路径不再固定 256 字节。
`openCatalogPackage(root, config)` 的 `packageRelativePath` 默认为 `catalog.pck`，Manifest 位于包内。
`loadCookedAssetFromCatalog(catalog, id, config)`、批量 plan/catalog 加载和 `validateCatalogPackage(catalog, config)`
从 Snapshot 持有的包映射读取。`CatalogSnapshot::targetPlatform()` 返回 manifest 平台，空快照和移出后的快照返回 `Invalid`。
同步加载和异步完成时，`CookedAssetFile::validateCatalogEntry(catalog, entryIndex)` 核对 ID、类型、版本、平台、内容摘要和文件长度，
再按顺序核对依赖数量和各项的 ID、expectedKind、flags。该方法不重复计算 payload 摘要，内容校验由读取方执行。
删除旧包 API、散文件 fallback、`usePackageFile`、
`writeObjects` 和 `manifestRelativePath`。revision detector 不再需要 scratch PMR；详见 [ADR 0063](adr/0063-package-file-system.md)。

| 层 | 使用者 | 入口 | 约束 |
| --- | --- | --- | --- |
| Game API | 普通游戏/样例 | `Tina::GameSDK`；桌面通过 `Desktop::CreateEngine` 组合 | 不接触具体 backend owner/native handle |
| Module API/SPI | Tina 模块与高级集成 | `include/tina/<module>`、`runtime/spi`、`integration` | 只暴露 Tina-owned 类型和窄 factory |
| Backend Private | GLFW/bgfx/FreeType/miniaudio/Box2D/cgltf/stb_image/MikkTSpace | `src/...` adapter/Cooker 实现 | 第三方类型与宏不进入公共头；实现链接留在最窄 target |

当前 SDK 通过安装前缀中的版本化 `TinaConfig.cmake` 使用，唯一公开链接目标是实体静态库：

```cmake
find_package(Tina 0.6.0 EXACT CONFIG REQUIRED)
target_link_libraries(game PRIVATE Tina::GameSDK)
```

桌面游戏可以要求包具备 Desktop 能力，但仍链接同一个库：

```cmake
find_package(Tina 0.6.0 EXACT CONFIG REQUIRED COMPONENTS Desktop)
target_link_libraries(game PRIVATE Tina::GameSDK)
```

`Tina_FEATURES` 描述 producer 实际编入的能力。`COMPONENTS` 仅校验能力，不选择独立库；完整包加载自身
全部依赖闭包，Null 包不凭空要求 GLFW/bgfx/字体包。安装面不再提供旧模块 target 或 `DesktopBootstrap`
component，不留兼容别名。第三方静态/动态依赖由 GameSDK 私有传递，第三方 C++ 头不成为公开 API。

`Core::buildInfo()` 给出实际链接 archive 的版本/build-id/编译配置；CMake 的 `Tina_BUILD_ID` 与安装的
`share/Tina/sdk-<Config>.json` 用于对账。Debug/Release archive 分目录且不默认互相回退。
清单 schema 2 新增 `architectures`，CMake package 以 `Tina_ARCHITECTURES` 暴露同一列表。
`find_package(Tina)` 会比较目标架构，而不再只比较指针宽度，因此同是 64 位的 x86_64 与 ARM64 不能误配。
构建 ID 同时覆盖目标架构、xsimd 版本、Runtime SIMD 开关、实际 AVX2 内核与 WASM SIMD128 配置。

## Runtime 引擎新增的 owner-managed 能力

- AssetBundles 按优先级 admission catalog dependency plan，pump 共用 AssetSystem IO，提供逐 bundle
  ready/byte 进度、强 lease、LRU cache trim 和 bundle 空闲时的 catalog patch。group key 由游戏在存活期间唯一分配。
- SceneStack 先 lease dependencies 并填充候选 World，只有 populate 与 transform publish 成功才提交。
  Replace 清除旧的非 persistent committed scene 和 pending load；Persistent 保留；Additive 与 Replace 是状态拥有者显式选择的加载模式。
- GameComponents<T>、EntityObserver、TransformHistory 和 PrefabPool 都要求 World owner thread。
  游戏组件与 built-in component 分开拥有；TransformHistory 由固定步后捕获；PrefabPool 只回收本次 spawn 的 entity generations。
- Scene2DRuntime 的 `fixedUpdate(world, delta)` 同时推进 FX 与已绑定的 sprite animator，并清除已销毁实体的动画绑定。
  `fixedUpdate(delta)` 只推进 FX；物理仍通过 `fixedUpdatePhysics` 或 `stepTogether` 单独调度。
- Scene3DRuntime 的 `stepTogether` 允许多个互不重叠的 Prefab 实例共享同一个 Scene World。重复 runtime
  或重复 entity generation 在推进模拟前返回 `AlreadyExists`，不增加 tick，也不隔离原本健康的实例。
  启用 Physics3D 时所有参与者必须共用同一 solver，每次调用只执行一次物理 step。
- NavigationMesh3D 使用共享 edge index 的 Y-up walkable triangle 与 portal 中点路径；NavigationAgent3D
  和 neighbor steering 是 caller-owned utility。它们不进入 World/Physics，也不创建 crowd manager。
- SpatialIndex3D 根据 World render revision 构建 static/skinned sphere BVH；mutation 后查询返回错误直到 rebuild。
  MeshLodController3D 应用每实例 mesh/material/submesh 层级并提供 hysteresis，clear 恢复 bind 时 renderer。
- spatialMix/spatialize 从 listener/emitter 计算距离衰减、pan、Doppler pitch 与 occlusion，再写入现有 voice。
  Scene2D emitter 由 Runtime 显式绑定到同一 World 的 entity，不隐式创建全局 listener。
- SimulationReplay 保存有限 tick window 的拥有型 input-action 快照。
  Prediction<State, Input> 和 ReplicatedSet<State> 是 transport-neutral 状态原语，不会自行发包或连接 Scene。

上述 API 目前保证 owner-thread/生命周期边界，不承诺跨机器浮点确定性、网络协议/序列化、自动 scene streaming
调度或 crowd pathfinding。include 隔离和行为测试由相应 tina_*_tests target 覆盖。

## 内部 CMake 编译分组

除 `Tina::GameSDK` 外，下表中的 Runtime 分组只存在于源码构建图，不作为 installed consumer 的链接目标。
它们是 OBJECT 或 header-only target，而不是各自发布的静态库。Editor 仍属于独立工具树。

| Target | 公共角色 |
| --- | --- |
| `Tina::GameSDK` | 唯一公开实体静态库，包含全部已启用 Runtime 与 Tina adapter 实现 |
| `Tina::Text` | Core-only 手绘 `BitmapFont`/`BitmapFontAtlas`、strict UTF-8 scalar layout；无 UI/FreeType/Asset 依赖 |
| `Tina::Serialization` | Core-only `Codec<T>`、有界 JSON archive、实例级 `TypeRegistry<Base>` 与候选 `ObjectTable<Base>`；不依赖 Save/Scene |
| `Tina::Core` | Result、time、memory、ID/hash、CPU 能力与 SIMD、UTF-8、IO、受限 JSON DOM（`JsonDocument`/`JsonValue`）与 nlohmann-backed `JsonWriter`、diagnostics、compile-time Trace frontend |
| `Tina::Math` | `Vec2/3/4`、`Quaternion`、列主序右手系 `Mat4`、`Aabb2/3`、`Rect`、`Sphere`、`Plane`、`Ray`、`Frustum`、几何查询与[批量运算](math.md#批量运算)，编入 GameSDK |
| `Tina::Platform` | Window/Input/PlatformFrame/backend SPI |
| `Tina::PlatformGlfw` | 可选 GLFW Platform 内部编译分组 |
| `Tina::PlatformAndroid` | Android Platform adapter（ANativeWindow 以 opaque integer 交接，不链接 libandroid/JNI）；只在 Android 工具链构建的包里存在 |
| `Tina::PlatformHtml5` | 浏览器 canvas Platform adapter；只在 Emscripten 工具链构建的包里存在，`tina_add_web_frontend()` 链接它 |
| `Tina::PlatformIos` | iOS Platform adapter（CAMetalLayer 以 opaque integer 交接，无 Apple SDK 依赖，因此每个 host 都构建）；ObjC host 在 `ios/`，不随 SDK 发布 |
| `Tina::Task` | bounded IO/CPU/Main TaskSystem |
| `Tina::Save` | 版本化存档槽 `SaveStore`（同步 + 三种 async operation）、product-owned `SaveMigrationPipeline` |
| `Tina::Gameplay` | `Scheduler`/timer、`Action`/`ActionRunner` tween 与 sequence/parallel/repeat/speed/reverse、pause/resume、28 条 `Easing`、scoped `Signal<T>`；只依赖 Core+Math，见 [Gameplay 工具层](gameplay-tooling.md) |
| `Tina::AI` | 稀疏 typed `Blackboard`、受 tick 预算控制的 memory `BehaviorTree` 与 enter/tick/exit `StateMachine`；只依赖 Core+Math，回调由玩法 owner 驱动，见 [AI](ai.md) |
| `Tina::Gameplay2D` | authored 2D 场景运行时所有者 `Scene2DRuntime` 与 `NavigationAgentComponent2D`；后者明确 Transform/ExternalVelocity authority，物理桥仅在启用 Physics2D 时进入公开面 |
| `Tina::Gameplay3D` | product-owned `Scene3DRuntime`：单 Prefab 实例、动画 Lease/palette/event 与可选 Physics3D bridge；Editor Play 使用隔离 World |
| `Tina::Animation3D` | `Skeleton3D`/`Pose3D`/`JointMask`、pose 混合、`ClipSampler3D`、`BlendTree3D`、`AnimationGraph3D`（crossfade/状态机/layer/root motion）、两骨 IK；见 [3D 动画图](animation-3d.md) |
| `Tina::Network` | 数值 IP/endpoint、UDP、TCP 连接与 listener、`IByteStream`、HTTP/1.1、WebSocket、DNS |
| `Tina::NetworkTls` | 可选 mbedTLS TLS 内部编译分组 |
| `Tina::Render` | RenderDevice、Surface/Frame/Scene/UI DisplayList、GPU IDs、`WaterWaveUniforms` 打包器 |
| `Tina::RenderBgfx` | 可选 bgfx 后端执行分组，不单独导出 |
| `Tina::Runtime` | EngineHost、Game Application/State、phase context、Action/Event facade |
| `Tina::DesktopBootstrap` | Windows/Linux Desktop 组合实现的内部编译分组；对外能力名为 Desktop |
| `Tina::Scene` | World/Entity/Transform、2D/3D components/extraction/Prefab、World2D snapshot、standalone Particle/Trail、`Fx2D` factory、`CameraFollow2D` |
| `Tina::Navigation2D` | weighted grid、dynamic blocker、分步 A*、坐标转换、路径平滑/跟随/Agent、共享 Flow field |
| `Tina::Navigation3D` | 体素 volume、净空/支撑与动态 occupancy、分步 A*；见 [3D 导航](navigation3d.md) |
| `Tina::Localization` | immutable locale 表、稳定文本 key 与缺失查询；Asset 提供 cooked table 加载桥 |
| `Tina::AssetFormat` | versioned Cooked payload/manifest types |
| `Tina::Editor` | 工具侧 validated World2D/World3D/TileMap/SpriteAnimationClip/Navigation2D/Fx2D authoring document、Project Asset index、project workspace/空目录创建、document-tab navigation、bounded revision history、文件加载/原子保存与 runtime/cook preview；**不随 SDK 包发布**，也不由 `Tina::GameSDK` 聚合链接（ADR 0041） |
| `Tina::Asset` | Catalog、AssetSystem、Handle/Lease、Cooker helpers、typed parse/upload、Sprite2D/Mesh3D binding registry |
| `Tina::AssetTypes` | header-only 子集：只发布 `AssetHandle.hpp` 与 `AssetFrameResourceResolver.hpp`，供只需要弱 handle/resolver 而不想链接整个 `Tina::Asset` 的模块使用 |
| `Tina::UI` | retained Element tree、layout/input/paint、text、semantics 与固定容量 layout diagnostics |
| `Tina::UIFreetype` | 可选 MSDF + HarfBuzz/FriBidi 字体实现，FreeType 读取轮廓/color |
| `Tina::UIUia` | 可选 Windows UIA 实现（`TINA_BUILD_UI_UIA`），启用后并入核心归档 |
| `Tina::WindowSurfaceIntegration` | Platform↔Render 的 window surface 交接契约：`NativeWindowSurfaceLease`、`WindowSurfaceId`、surface snapshot 与 `IWindowSurfacePlatformBackend`（ADR 0020/0034） |
| `Tina::UIRenderIntegration` | UI↔Render 的单向转换 `buildUIDisplayList()`：把 committed UI paint 快照转成 Render UI DisplayList（ADR 0011） |
| `Tina::Audio` | backend-neutral AudioEngine/PCM、voice gain/pitch/pan/fade |
| `Tina::AudioMiniaudio` | 可选 miniaudio device/mix 内部实现分组；五格式 source decode 属于基础 Audio 能力 |
| `Tina::Physics2D` | optional Box2D-backed Box/Circle/Capsule/ConvexPolygon/Chain 与 Distance/Revolute/Prismatic API |
| `Tina::Physics3D` | optional Jolt-backed Box/Sphere/Capsule rigid body、Character/contact、fixed step、ray/shape cast/AABB 与 double global / float local floating origin；见 [Physics3D](physics3d.md) |

平台 factory 头仅在相应实现已编入 SDK 时安装。高级组合仍可以使用这些 Tina-owned factory，但不再链接
独立 adapter target。`Tina::PlatformAndroidJni` 是 APK 自己的入口，不属于 SDK archive/export。

## Core 约定

- 第一方定宽整数与尺寸使用 `<tina/core/base/Types.hpp>` 的 `Core::i8/u8/.../i64/u64/usize/isize/uintptr`；
  原生标量的精确别名不改变 ABI。标准容器和 `std::pmr` 保留，不创建第二套 Tina STL；
- 所有可恢复模块边界使用 `Core::Result<T>`/`Core::Status`；
- `Error` 提供稳定 domain/code、UTF-8 message、origin、native code 与 context；
- 公共文本/路径是 strict UTF-8；Windows 转换留在 adapter；
- generation ID 与 `AssetId`/`ContentHash` 是不同类型，不隐式转换；
- callback-only view/span/string_view 必须注明失效点；
- `<tina/core/trace/Trace.hpp>` 只提供 `TINA_TRACE_ZONE(nameLiteral)`；None backend 不求值参数、
  不构造对象、不调用函数、不分配内存且没有全局状态；可选 Tracy Profile backend 由构建图唯一选择。

公开头不允许依赖传递 include 才能编译；每个重要头有 header-isolation translation unit。

十进制整数统一使用 `<tina/core/text/ParseInteger.hpp>` 的 `Core::parseUnsigned/parseSigned`，
输入完整消费且失败不修改输出。`ArgParser.hpp` 仅提供 `ArgScanner`，旧 `parseArgUnsigned` 转发 API 已移除；
调用方显式包含整数解析头，不依赖扫描器的传递 include。

三个公共 Base 类型替代了标准库设施，因为 **libc++（Android NDK 用它）至今未实现对应设施**，公共头一旦命名它们
整个模块就无法为 Android 编译。它们不是风格选择，取舍与消费者见 [Core](core.md)：

| 用 | 而不是 |
| --- | --- |
| `Core::MoveOnlyFunction<Sig>`（`core/base/MoveOnlyFunction.hpp`） | `std::move_only_function` —— 全部 backend factory、`Task::TaskCallable`、`PlatformEventCallback` 都是它 |
| `Core::parseStrictFloat(text)`（`core/text/ParseFloat.hpp`） | `std::from_chars` 的**浮点**重载；十进制整数经 `ParseInteger.hpp` 统一，显式进制的格式解析可用整数重载 |
| `Core::CancellationToken`（`core/base/CancellationSignal.hpp`） | `std::stop_token`，用于同步长任务的取消轮询 |

Trace frontend 是可供 Runtime/Game SDK consumer 编译的 Tina-owned 公共面，不暴露 Tracy token、类型或
include。启用 Profile backend 时，公共头只实例化具有 64-byte opaque storage 的 Tina-owned RAII zone，
第三方对象由 `Tina::TraceTracy` adapter 在该 storage 内构造和销毁；None 仍完全编译消失。zone name 必须是
string literal，宏传递静态长度与 call-site `SourceLocation`。首切片没有公共 session/capture API。

### CPU 能力与 SIMD

`<tina/core/base/Platform.hpp>` 的 `OperatingSystem` 识别 `Windows/Linux/MacOS/Android/IOS/Web`，
`Architecture` 识别 `X64/Arm64/Wasm32/Arm64EC/X86/Arm32/Unknown`。`architectureName()` 返回 SDK 元数据使用的
稳定名称，例如 `x86_64`、`arm64` 与 `wasm32`。枚举只追加值，不改变既有数值。

`<tina/core/cpu/CpuFeatures.hpp>` 的 `cpuFeatures()` 返回进程生命周期内只读的 `CpuFeatures` 引用，字段为
`architecture`、`sse2`、`sse41`、`sse42`、`avx`、`avx2`、`fma`、`neon` 与 `wasmSimd128`。x86_64 在
SSE4.1/SSE4.2/AVX/AVX2/FMA 上同时核对 CPUID 与操作系统状态，只有进程可以安全执行时才为 `true`。
Emscripten 的 `wasmSimd128` 取模块编译期 SIMD128 状态，其他 wasm32 工具链保留 Scalar。该调用不需要
`EngineHost`、不分配内存，首次初始化后可由任意线程读取。

`<tina/core/cpu/Simd.hpp>` 提供 `Simd::Backend::{Scalar,Sse2,Avx2,Neon,WasmSimd128}`、`Simd::backend()` 与
`Simd::allFinite(std::span<const float>)`。`backend()` 表示实际编入并选中的内核，不表示硬件的最大能力。
`allFinite()` 接受任意 float 对齐的借用 span，不要求尾部补齐，空 span 为有限，NaN 与无穷按位拒绝。
公开头不包含 xsimd、SIMD intrinsic 或编译器 ISA 宏，安装后的消费者也不再查询或链接 xsimd。

解码 PCM、AudioClip cooked payload 和蒙皮矩阵使用 `allFinite`。Math 批量运算与 Audio 常驻 PCM 混音
复用同一后端选择。AVX2 仅在各模块的独立源文件中启用，SDK 消费者无需添加指令集选项。

`<tina/math/Batch.hpp>` 提供 `transformPoints`、`transformDirections`、`transformVectors`、`lerpVectors`、
`multiplyMatrices`、`cullSpheres`、`cullBoxes`、`preparePerspectiveCuller` 和 `cullPerspectiveSpheres`。
各批次的输入输出视图等长，只借用到调用返回，允许同型视图完全原地操作。长度错误或部分重叠时
返回 `false` 并保留输出。调用矩阵乘法或批量运算需链接 `Tina::GameSDK`。详见 [Math](math.md)。

### 日志

`<tina/core/diagnostics/Log.hpp>` 是调用点唯一需要 include 的头。它同时是唯一按编译期常量剥离的
日志前端：

```cpp
TINA_LOG_INFO("render.device", "created {} swapchains", count);
TINA_LOG_TO(channel, Core::Diagnostics::LogLevel::Error, "runtime", "{}", error.message);
```

`TINA_LOG_LEVEL_COMPILED` 以下的级别整体消失、参数不被求值（Debug 为 0，其余配置为 2；
`TINA_LOG_CRITICAL` 永不剥离）。默认目标是 `defaultChannel()`——一个由所有者显式赋值的
`std::atomic<Diagnostics*>`，赋值前与清空后返回关闭通道，写入是 no-op；不是惰性单例。
`EngineHost` 负责赋值与清空。宏**不使用** `__VA_OPT__`，因此不要求消费者传
`/Zc:preprocessor`。

`<tina/core/diagnostics/LogFormat.hpp>` 的 `Format::format()` 是自研的 `{}` 格式化，公共头
只依赖 `<string_view>`/`<cstddef>`。`<tina/core/diagnostics/LogRecord.hpp>` 的 `LogRecord` 自持
256 字节消息缓冲（`sizeof` 实测 304 字节），必须经 `LogRecord::make()` 构造——它不是聚合类型。
`<tina/core/diagnostics/Diagnostics.hpp>` 的 `DiagnosticsConfig` 决定同步/异步、file sink 与轮转、
platform sink；`filePath` 是 `std::string_view`，`Create` 立即复制，因此临时量安全。
理由见 [ADR 0039](adr/0039-logging-frontend-and-async-sinks.md)。

### 进程级最后故障报告

`<tina/core/diagnostics/CrashHandler.hpp>` 提供 opt-in 进程策略：

```cpp
Core::Diagnostics::CrashHandlerConfig crashConfig{
    .applicationName = "MyGame",
    .reportPathUtf8 = "my_game_crash.txt",
    .captureBacktrace = true,
};
(void)Core::Diagnostics::installCrashHandler(crashConfig);
```

调用方必须在 `main()` / `wWinMain()` 最早期安装；`EngineHost` 与 `Desktop::CreateEngine()` 不会隐式修改
process-wide terminate/signal/SEH policy。重复 install 只替换固定存储中的配置；install/uninstall 不得互相或与
crash 并发。`uninstallCrashHandler()` 主要服务隔离测试，不是通用 signal/filter chaining API。
`crashReportCount()` 返回进程生命周期累计报告数；`reportFatalAndTerminate(reason)` 写同格式报告并立即以
非零状态结束进程。

当前 portable 基线覆盖 `std::terminate`/`SIGABRT`；Windows 额外覆盖选定 fatal SEH、purecall 与 CRT invalid
parameter，并以 PRIVATE DbgHelp 尽力解析符号。配置的文件路径和平台附加 hook 都是 best effort；Windows 在
install 时截断并预打开 report file，非 Windows 在报告时打开。只有首份并发/级联故障完整输出，且该 API 不提供
minidump、CrashContext、POSIX fatal-signal 栈回溯、恢复执行或损坏进程中的成功保证。

## Engine 与游戏入口

### Android installed SDK

启用 Android + RenderBgfx 的 SDK 具有 `Android` capability。产品使用
`find_package(Tina 0.6.0 EXACT CONFIG REQUIRED COMPONENTS Android UIFreetype)`，仍只链接
`Tina::GameSDK`。`<tina/android/AndroidEngine.hpp>` 的 `Android::CreateEngine(config, options)`
组合 Android 窗口、bgfx、bounded task 与可选字体，不再要求消费端包含 `src/render/bgfx` 私有头。
`EngineInstance::host` 是 owner；`platform` 是同一 backend 的借用 lifecycle facet，host 停止/销毁后不可使用。
宿主提供 opaque native-window 数值、真实 framebuffer/density、输入队列和字体字节，按创建线程
执行 `start/tick/stop`。JNI、APK assets 读取与 ANativeWindow 引用的 acquire/retire/release 仍由产品负责；
窗口销毁不销毁游戏状态，重新绑定使用 `onNativeWindowCreated`，禁止在后台丢弃 render thread 仍引用的窗口。

### 正确姿势（普通桌面游戏）

```cpp
// 1) 实现 IGameApplication：只有 createInitialState 是必须的
// 2) 实现 IGameState：只重写需要的相位，其余都有默认实现
// 3) 组合并运行（不要自建主循环）
auto host = Tina::Desktop::CreateEngine(config);
if (!host) { /* handle error */ }
return host.value()->run(application);
```

- 帧逻辑只写在 `IGameState` 相位里；Application 不做逐帧工作。
- 优先 `Desktop::CreateEngine`；手写 `EngineCompositionFactories` 是测试/Headless/特殊集成的接线税。
- 宿主不让调用方拥有主循环时（iOS 的 `CADisplayLink`、内嵌视口、外部主循环），改用
  `start()` + 逐帧 `tick()`：`tick()` 返回 `nullopt` 表示继续，返回 `RunExitReason` 表示 run 已结束且
  teardown 已完成。它与 `run()` 共用同一帧函数体，可观察行为一致；两者互斥，且都只能在创建线程调用。
  详见 [Runtime](runtime.md) 的「外部驱动」。
- 不自己组合 `IRenderDevice`；需要 GPU 资源时借 Runtime 拥有的那一个（见下方 `renderDevice()`）。
  不缓存 phase Context/writer/span 跨回调。
- AssetSystem / Scene::World / ParticleSystem2D / Trail2D / Physics2D 由游戏 State（或样例）显式持有，
  不是 Host 内置模块。

普通桌面游戏调用：

```cpp
Core::Result<std::unique_ptr<EngineHost>>
Tina::Desktop::CreateEngine(const EngineConfig& config) noexcept;

Core::Result<std::unique_ptr<EngineHost>>
Tina::Desktop::CreateEngine(const EngineConfig& config,
                            Desktop::CreateEngineOptions options) noexcept;
```

`CreateEngineOptions::wrapWindowSurfaceRenderDevice` 可在产品/门禁路径包装已创建的
`IRenderDevice`，不暴露 bgfx/GLFW，也不替代 EngineHost 组合根。它是一个 generic decorator
hook（`unique_ptr<IRenderDevice> → Result<unique_ptr<IRenderDevice>>`），**不是**给设备加公开方法。
`requestCaptureNextPresent()` 只存在于 sample 私有的 `DeviceCapture`（`samples/2d_tilemap_bgfx/core/DeviceCapture.hpp:20`、
`samples/3d_product/core/DeviceCapture.hpp`），`include/tina/` 里零命中，不是 `IRenderDevice` 的能力。
拿到设备指针走 phase context（[ADR 0046](adr/0046-render-device-borrow-in-phase-contexts.md)）。
`CreateEngineOptions::followSystemColorScheme` 默认 `false`；显式开启后，Desktop 私有 adapter 发布
Tina-owned Dark/Light preference event，Runtime 在 owner thread 的 UI Update phase 把它转换为与当前
density 相同的 canonical `UITheme`。无系统 observer、查询失败或 Headless 图都保留应用显式 Theme。

高级测试/集成可使用：

```cpp
EngineHost::Create(const EngineConfig&, EngineCompositionFactories) noexcept;
```

`EngineCompositionFactories` 提供 Clock、Task、Platform/Render tagged composition、可选 Audio 与可选
primary UIContext factory。普通游戏应优先 `Desktop::CreateEngine`，不应动态拼装 native surface
backend，也不自建 `IRenderDevice`。

`EngineHost` 在创建线程拥有全部 Runtime module，`run()` 只允许一次。跨线程 run 返回错误；错误线程
析构带 native owner 的 Host 会终止，避免在错误线程调用平台 API。

`EngineConfig::shutdownDeadline` 默认5秒，必须是 finite positive `Core::Duration`；每次停止尝试的所有
State scope、TaskSystem join 与 Audio realtime quiesce 共用剩余预算，不包含用户退出回调与 Render shutdown。
`EngineHost::audioEngine()` 是 owner-thread 借用：`createAudioEngine` 工厂为空、Host 已关闭、或调用线程
不是创建线程时返回 nullptr。Android JNI 宿主用它 attach `MiniaudioDevice`，并在 Activity pause/resume
上 stop/start 设备；Desktop 仍由产品路径显式接线。指针在 Host teardown 后失效。

`EngineHost::stop(app)` 可停止外部驱动或重试 start/run/tick 后的 pending shutdown。超时返回
`ShutdownDeadlineExceeded`，`isStopping()` 为 true，调用方必须保留 Host/Application 并在创建线程重试；
State/Task 超时不析构 State/backend、不调用退出回调；Audio 超时发生在退出回调之后，但保留 Audio/Render/
Platform owner，重试不重复退出回调。首次退出原因与 Runtime error 跨重试保留。
析构 Running/Stopping Host、错误线程析构以及 Create 回滚超时仍 fail-stop，见 ADR 0053。

`EngineConfig::renderDrawCallCapacity`（1024 的整数倍，或精确的原生上限 65535，默认 65535）指定每帧
后端提交存储的启动预留量。`RenderDeviceCreateParams::drawCallCapacity` 暴露相同契约。非法值在 EngineConfig
和 bgfx 设备工厂均被拒绝。启用动态存储时，后端可按需增长到实际硬上限。

`EngineConfig::rendererApi`（`Render::RendererApi`，默认 `Automatic`）让游戏选择图形 API：
`Vulkan`/`Direct3D11`/`Direct3D12`/`Metal`/`OpenGL`/`OpenGLES`。**显式请求不被满足即失败**，不会静默
换成别的 API——要求 Vulkan 却拿到 GL 的游戏会带着错误的性能假设发布。`Automatic` 走 Tina 的平台偏好：
**Android 偏好 Vulkan**（bgfx 自己的评分在 Android 上从不选 Vulkan，尽管它自 Android 7.0 可用且已编译
进去），桌面保持 bgfx 选择以维持已冻结的像素 baseline。device-lifetime 配置，不支持热改。
细节与已知限制（Windows 上 Vulkan 无法做 swapchain readback，故像素 gate 留在默认 renderer）见
[Rendering](rendering.md)。

`EngineConfig::renderMsaaSamples`（`0` 默认关闭，或 `2/4/8/16`）在启动时选择 backbuffer MSAA 采样数，
非法值 fail closed；它是 device-lifetime 配置，不支持热改。像素证据 gate、samples 与 Editor 保持 `0`。

`EngineConfig::renderVsync`（默认 `true`）是唯一**可以**热改的 render 设置，因为面向玩家的画面选项不应
要求重启。它只用于给设备播种；运行时通过 `FrameUpdateContext::displaySettings()` 拿到 `DisplaySettings`
句柄修改：

```cpp
Core::Status updateFrame(FrameUpdateContext& context) override {
    if (settingsMenu_.vsyncJustToggled()) {
        context.displaySettings().setVsyncEnabled(settingsMenu_.vsyncEnabled());
    }
    return Core::success();
}
```

`DisplaySettings` 是 phase-local 借用句柄，不得跨帧保存，并且和 Action rebinding 一样是 **top-state
权限** —— 非栈顶 State 拿到空句柄，`setVsyncEnabled` 静默无效，`hasValue()` 返回 `false`。它刻意只暴露
玩家可改的选项而不是 `IRenderDevice` 本身。`vsyncEnabled()` 报告的是**已请求**状态；backend 最迟在
下一次 `present()` 应用，不保证在请求当帧生效。设备重建后该值会从 `RenderDeviceCreateParams::vsync`
重新播种，不会自动保留。

GPU 资源不走 `DisplaySettings`，走 `IRenderDevice` 本身：

```cpp
Render::IRenderDevice& GameStateEnterContext::renderDevice() const noexcept;
Render::IRenderDevice& GameStateExitContext::renderDevice() const noexcept;
Render::IRenderDevice* FrameUpdateContext::renderDevice() const noexcept;  // 仅栈顶，否则 nullptr
```

这是 **host-lifetime 借用**，不是 phase-local 借用：`EngineHost::Create` 对空 device fail-closed，
`onExit` 全部跑完才关闭模块，native rebind 不重建实例，所以地址在整个 host 生命周期稳定。State 可以
在 `onEnter` 记下这个指针给没有 phase context 的成员函数（析构、GPU 释放 helper、`updateUI()` 里的
帧捕获）使用；不能在 host 析构后使用。Frame 相位刻意返回可空指针而非引用，理由与 `DisplaySettings`
的 top-state 门控相同。游戏不应调用 `shutdown()` / `submitFrame()` / `present()`——那是 Host 的职责，
接口上未做隔离。详见 [ADR 0046](adr/0046-render-device-borrow-in-phase-contexts.md)。

`EngineConfig::gameplayTimeScale` 同样只是播种值：运行时由 `FrameUpdateContext::timeScaleSettings()`
返回的 `TimeScaleSettings` 拥有。缩放施加在真实 delta 被 clamp 之后、进入 fixed-step accumulator 之前
（`FixedStepAccumulator::advance`），因此 slow motion、hitstop 与暂停都不需要各个 State 自行解释 delta。

```cpp
Core::Status updateFrame(FrameUpdateContext& context) override {
    if (pauseMenu_.visible()) {
        // 0 冻结 simulation：fixedUpdate 不再收到 step，updateFrame 继续运行，
        // 所以暂停菜单可以在静止世界之上继续动画。
        return context.timeScaleSettings().setTimeScale(0.0);
    }
    return context.timeScaleSettings().setTimeScale(1.0);
}
```

`TimeScaleSettings` 与 `DisplaySettings` 同为 phase-local 借用句柄且同为 **top-state 权限**，但它
返回 `Status` 而非静默无效：非栈顶 State 调用 `setTimeScale` 得到
`RuntimeErrorCode::PhaseCapabilityUnavailable`，非有限或负值得到
`CoreErrorCode::InvalidArgument`，两种情况都不改变当前缩放。`0.0` 是合法值，不是错误。

### 玩家设置持久化

`GameSettings`（`tina/runtime/GameSettings.hpp`）是一个**纯值类型**：Runtime 不持有设置状态，何时
load、何时 apply、何时 save 全由产品决定。它覆盖三个玩家可改面：固定三条 audio bus 的 volume/mute、
vsync，以及持久化 rebinding。

```cpp
auto path = Core::userApplicationFilePath("MyGame", "settings.txt");
if (!path) { return Core::failure(std::move(path.error())); }
auto loaded = loadGameSettingsFromFile(*path);          // 缺文件 = 首次运行，不是错误
if (!loaded) { return Core::failure(std::move(loaded.error())); }
auto bindings = mergeInputBindingSettings(startupBindings, loaded->settings.inputBindings);
if (!bindings) { return Core::failure(std::move(bindings.error())); }
config.inputActions.bindings = std::move(*bindings);    // EngineConfig 再检查产品配置的容量
```

序列化形式是行式 UTF-8 `key=value` 文本而非 cooked 二进制 payload：它天然是用户可编辑的，也不进
Catalog，不是 asset。三条规则值得注意：

- **当前 schema 为 v2，旧 schema 明确失败**，不静默重置玩家设置；由产品决定怎样提示或显式恢复默认；
- **同 schema 的未知 key 被忽略，已知 key 的非法值报错**；文本最多 256 KiB，绑定表最多 4096 条；
- **`version=2` 必须且只能声明一次，并且是第一个 key**。`input.binding0..N-1` 是连续行序号，
  每行保存 `action:binding:domain:pattern`，pointer pattern 为 `pointer:<pointerId>:<button>`。

`InputBindingSetting` **仅以显式、非零且唯一的 `InputBindingId` 为键**，Action/domain 用来校验该 ID
仍指向同一条语义边。自动 ID 在 EngineHost 创建时按 config 顺序发放，产品不得将它们当持久身份。
`mergeInputBindingSettings()` 不再回退到第一个相同 Action；已删除的 ID 被忽略，身份不匹配报错。
整个候选图合并后通过 `InputActionMapConfig::validate()` 一次性校验：共享物理控件合法，重复
Action/pattern 非法，交换两条绑定不会被临时中间态误拒绝。失败不修改调用方的 startup 表。

## `IGameApplication` 与 `IGameState`

当前 Application 接口：

```cpp
createInitialState(GameStartupContext&)   // 纯虚
onShutdown(GameShutdownContext&) noexcept // 默认空实现
```

当前 State 接口（**全部带默认实现**）：

```cpp
onEnter(GameStateEnterContext&)                          // 默认 success()
onExit(GameStateExitContext&) noexcept                   // 默认空
initialPolicy() const noexcept                           // 默认 {}，不阻断任何相位
fixedUpdate(FixedUpdateContext&)                         // 默认 success()
updateFrame(FrameUpdateContext&)                         // 默认 success()
extractRenderScene(RenderSceneExtractionContext&) const  // 默认 success()
updateUI(UIUpdateContext&)                               // 默认 success()
```

最小可用 State 只重写它关心的那一个相位。`createInitialState` 是唯一的纯虚：没有起始 State 的
Application 无从运行，因此没有可选的默认值。`tests/sdk_consumer_desktop/main.cpp` 是这一约定的
编译期断言——它只重写 `updateFrame` 与 `createInitialState`，任何钩子退回纯虚都会让它编不过。

Runtime 私有持有 `GameStateStack`（定容 8）。`FrameUpdateContext` 提供 `requestPush` /
`requestPop` / `requestReplace` / `requestPolicyChange`：每帧最多一个 structural command，在
`updateFrame` 之后、`extractRenderScene` 之前唯一 commit。各相位自顶向下调用栈上 State，直到
某层 policy 的相位阻断字段阻止继续向下。structural command 仅栈顶 context 可排队。Game SDK
不获得可变 stack 引用。

`GameStatePolicy`（`include/tina/runtime/GameState.hpp`）：

| 字段 | 行为 |
| --- | --- |
| `blocksFixedUpdateBelow` / `blocksFrameUpdateBelow` / `blocksRenderBelow` / `blocksUIUpdateBelow` | 截断该相位向下分发 |
| `blocksUIUpdateBelow` | 只挡下层 `updateUI`；**不**挡当帧 UI route |
| `blocksGameplayInputBelow` | 下层 fixed/frame 收到空 suppressed Action snapshot；不截断回调本身 |

完整帧序与输入四段式见 [Runtime](runtime.md)。

## Phase Context

| Context | 暴露 | 生命周期 |
| --- | --- | --- |
| `GameStartupContext` | EngineConfig、Platform event subscription | `createInitialState()` 回调 |
| `GameStateEnterContext` | subscription、primary UI root builder、host-lifetime `renderDevice()`、`clipboard()` 与 `shellReveal()`（后两者无该能力时为 `nullptr`） | `onEnter()` 回调 |
| `FixedUpdateContext` | frame/fixed timing、Simulation Action、可选 Audio | `fixedUpdate()` 回调 |
| `FrameUpdateContext` | timing、Frame Action、可选 Audio、exit-after-frame；仅栈顶可借用 `InputActionRebinding` | `updateFrame()` 回调 |
| `RenderSceneExtractionContext` | phase-local `RenderSceneWriter` | extraction 回调 |
| `UIUpdateContext` | root-scoped UI updater、主窗口 layout debugger snapshot/options、committed pointer-hit query 与 `imeCompositionActive()`（焦点 TextEdit 是否正在画 preedit） | `updateUI()` 回调 |
| Exit/Shutdown Context | stop cause、只借用 failure Error | 对应 callback |

这些 Context 不可复制/移动，地址、内部 view 与 writer 都不得保存。可以保存的 owner 是明确
RAII token/root/lease，而不是 Context 本身。两个例外明确标注为 host-lifetime borrow：
`GameStateEnterContext::renderDevice()`、`clipboard()` 与 `shellReveal()`。三者背后的对象由 `EngineModules` 以 `unique_ptr`
持有（地址不随 move 变化）且在所有 `onExit` 之后才销毁，因此 State 可以存到 shutdown 为止；生命周期
长于 host 的析构函数不得触碰它们。

## Platform 与 Input

`IPlatformBackend` 发布 `PlatformPollResult` 与 `PlatformFrameView`。PlatformFrame 包含 final Window/
Gamepad snapshot、ordered lifecycle/input transition、strict UTF-8 text/composition。所有 storage 创建时
固定容量；view 到下一次 poll/build 失效。

移动宿主通过 `MobileGamepadEventQueue` 将连接、断开、标准按钮/轴和 hat 事件交给 Android/iOS backend。
队列为 512 项 SPSC，生产者在请求重同步后枚举存活设备；native device ID 不是持久化 Tina ID。
`PlatformFrameBuilder::remainingInputTransitionCapacity()` / `remainingPlatformEventCapacity()` 供 owner-thread
有界接纳，reset 后该流剩余容量为 0。队首可跨帧保留，不因常规帧容量不足丢弃连接或按键 release。
平台发布 trigger `[-1, 1]`（松开为 `-1`）；移动宿主原始 trigger `[0, 1]` 由私有状态机转换。
Android installed SDK 的 `<tina/platform/android/AndroidInputBridge.hpp>` 提供
`makeAndroidGamepadConnectedEvent()`、`makeAndroidGamepadButtonEvent()` 和
`makeAndroidGamepadAxisEvent()`：宿主传原始 Android key/axis 数值，复用引擎内的 canonical mapping，
无需包含私有 `MobileGamepadState` 或复制映射表。连接事件按 vendor 推断 layout，设备名/descriptor 严格
UTF-8 截断到固定字段；未知 key/axis 或非有限 axis 值返回空 optional。宿主仍负责枚举、热插拔、将设备
MotionRange 归一化为 signed stick / `[0,1]` trigger，并在 queue resync 后重新提交存活设备；helper 本身不入队。
`IosSession::onGamepadConnected/Disconnected/Button/Axis` 与 `takeGamepadResyncRequest()` 是 Apple SDK 无关的
宿主入口，具体映射、生命周期和验证缺口见 [Platform/Input](platform-input.md#androidios-手柄)。

`TextInputCaretRect`/`TextInputPlacement` 是 backend-neutral 的 owner-window logical client geometry；
Runtime 在成功 UI paint publication 后把 `context.publication().committedTextInputCaretRect()` 交给
`IPlatformBackend::updateTextInputPlacement()`。`nullopt` 清除当前 IME hint。实现不得把 HWND/POINT/RECT、
GLFW 或 X11/Wayland 类型带过公开边界；Windows GLFW 私有 adapter 将 geometry 转为 DPI-scaled client
pixels 并驱动 IMM32 composition/candidate placement，Headless 的非空 placement 明确返回不支持错误。

`IPlatformBackend::clipboard()` 返回 `IClipboard*`，无该能力的 backend（Html5/Android/iOS，以及未配置的
Headless）返回 `nullptr`。`IPlatformBackend::shellReveal()` 返回 `IShellReveal*`，目前只有 Windows GLFW
实现；Linux/Headless/mobile/browser 返回 `nullptr`。`revealPath()` 只接受 strict UTF-8 绝对路径。`readTextUtf8(std::span<char>)` 用 `{bytesWritten, totalBytes, hasText}` 三个字段
区分「没有文本」与「持有空字符串」，空 destination 是长度查询，截断不切开 UTF-8 序列；`writeTextUtf8()`
收 LF 文本，行尾转换是平台层的事。`ProcessLocalClipboard` 是公开的进程内实现，供 Headless、测试与无桌面
宿主的 embedder 共用，内容不跨进程可见。完整契约见 [Platform/Input](platform-input.md#剪贴板)。

公开输入类型覆盖 Key、Pointer、标准 Gamepad、TextInput、TextComposition、Cancel/Reset。GLFW/native
枚举不会越过 adapter。`PlatformEventSubscription` 是 generation-safe RAII token；dispatcher owner 和
dispatch/shutdown 不暴露给游戏。`PlatformEventSubscriptionConfig::initialSubscriberReserve` 只作预留；callback 独立
拥有，订阅 slot 增长不会搬走正在执行的 callable；本事件中新增订阅从下一事件接收，退订立即生效。

Gameplay Action 只有 Runtime 一套公开模型：`InputActionMapConfig::bindings` 保存带稳定
`InputBindingId` 的 `InputActionBinding`，同一 binding variant 表达 digital control 与
`StandardGamepadAxisBinding`。axis 支持 Signed/PositiveHalf/NegativeHalf/Trigger、gameplay deadzone 与
scale；多个 keyboard/pointer/所有已连接 Gamepad generation 的贡献按每个 Action 固定的
`SumClamped` 或 `StrongestMagnitude` 合成。Simulation/Frame snapshot 公开排序后的
`InputActionState{action, value}` 和 Started/ValueChanged/Completed/Cancelled transition；调用方通过
`value()` / `isActive()` 查询，不读取 physical held state。

一条 binding 是一条边，不是对控件的独占。相同物理 Key、Pointer Button、Gamepad Button/Axis 可连接
多个不同 Action（包括分别属于 Frame、Simulation 的 Action）；同一个 Action 的 domain/composition
必须一致，不能重复相同 pattern。Pointer ID 支持 `[0, Platform::PointerCapacity)` 的全部槽。
Mapper 先暂存一个物理事件的全部贡献，再对每个 Action 合成并发布一次，轴不同 value-mode 不会产生
中间假边沿。世界拾取失败不发布半份跨域结果，域容量不足时只发布该域的 reset。

UI transition consumption 与 continuous-control claim 先于 Action mapping：digital source 抑制到真实
release，axis 抑制到 neutral/deadzone，均不会穿透 gameplay。只有栈顶 State 可从
`FrameUpdateContext::inputActionRebinding()` 借用窄 facade；`begin`/`commit` 把修改排到下一 mapping
frame 原子应用，使用 `RebindOptions`：默认 `RejectConflicts` 返回所有占用目标物理控件的
`conflictingBindings`；`Share` 明确新增共享；`Swap` 必须给出 `swapBinding`，并要求其完整 pattern
匹配 replacement。冲突 span 在下一次 begin/commit/cancel 时失效，UI 跨回调使用须复制。
`Capturing`/`Queued` 均可取消；未改动的共享边和 no-op 提交不会取消 held Action。绑定的 Gamepad
generation 断连或 raw reset 失去该 generation 时 transaction 取消，不自动迁移到重连设备。

## Task

`ITaskSystem` 提供 `scheduleIo`、`scheduleCpu`、`postMain`、`pumpMain`、`requestStop`、
`shutdownAndJoinFor`、`shutdownAndJoin`。有界关闭只接受 finite positive `Core::Duration`；非法值不触发
stop，timeout 返回 `TaskErrorCode::WaitTimeout` 并保留 stopping 对象/Worker ownership 供后续重试。
`TaskSystemCreateParams::cpuWorkerCount=0` 在直接工厂与 Desktop 中都选择交互默认；
`disableCpuWorkers=true` 才禁用 CPU domain。IO 16 / CPU 32 的任意工厂上限已删除；线程创建失败仍结构化返回，
不裁剪调用方显式值。`TaskGroup` 提供结构化 pending/wait/failedCount，不允许 detach/强杀；
idle 不是业务成功信号，`failureStats()` 按 Main/IO/CPU 域累计 callable 异常，Main 返回 `CallableFailed`。

## Save

游戏数据的结构化层见 [Serialization](serialization.md)：`encodeJson()` 输出 owning bytes，
`decodeJson<T>()` 输出 detached DTO；多态由显式稳定 ID 注册，不强制继承 Bundlable。
它与下述 SaveStore 是独立模块，不把游戏模型或类型表塞入存储 owner。

`Tina::Save`（`include/tina/save/`）是版本化存档槽的所有者，随 `Tina::GameSDK` 一起链接。它不定义存档
内容：payload 是产品自己的字节，Save 只负责槽位、envelope、双副本与迁移编排。

`SaveStore::Create(SaveStoreConfig)` 需要 `rootDirectoryUtf8` 与稳定的 `gameId`（不是显示名）。
`defaultSaveRootPath(applicationName)` 纯路径组合出 `<per-user state>/<applicationName>/saves`，不碰文件
系统。槽位文件名由 SaveStore 自己生成（`slot-NNNN.tsave` 与 `.tsave.bak`），所以调用方文本永远不会成为
路径分量。全部 `u32 SaveSlotId` 合法，数字至少四位且不截断较大 ID；无 slot 数量配置或稠密空槽。
`listSlots()` 只枚举规范 regular file，忽略目录/symlink/非规范名称，按 slot 去重并排序，缺失根目录返回空列表。
`maxPayloadBytes` 默认 16 MiB、上限 128 MiB。
`taskSystem` 是可选的，只有三个 `begin*` 需要它。

同步命令 `saveSlot`/`loadSlot`/`listSlots`/`deleteSlot`/`repairPrimaryFromBackup` 与异步
`beginSave`/`beginLoad`/`beginList` 共享同一条约束：**每个 store 同时最多一个文件系统 transaction**，
且命令必须在 owner thread 上发起，违反分别返回 `SaveErrorCode::Busy` 与 `WrongOwnerThread`。
`pathsFor()` 是纯路径组合，可从任意线程查询。异步 operation handle 是一次性的：`take()` 在未 `ready()` 时
返回 `OperationNotReady`，重复取返回 `OperationAlreadyTaken`；handle 在 `SaveStore` 析构后仍然有效，但
配置的 TaskSystem 必须活过每一次调度调用。

每个槽位有 primary 与 backup 两份。`saveSlot` 先把仍然有效且不比 backup 旧的 primary 复制成 backup，
再写新 primary，因此 `SaveWriteResult::backupUpdated` 为真表示上一代存档已被保全。`revision` 取两份副本
的较大值 +1，溢出返回 `RevisionOverflow`。Corrupt 的 primary 可以被覆盖（`replacedCorruptPrimary` 记录
这件事），但 `Incompatible`（另一个 `gameId` 或更新的 envelope schema）会让写入直接失败 —— 决定是否丢弃
它不属于这个 API。`loadSlot` 只在 primary 无效且 `SaveLoadOptions::allowBackupFallback` 为真时回落到
backup，`SaveLoadResult::source`/`health` 报告实际来源。`repairPrimaryFromBackup` 从不隐式发生在 load
路径上，且有效的 primary 会被原样保留。`deleteSlot` 幂等，先删 backup，这样 primary 删除失败时留下的是
一份可加载的副本。

`SaveMigrationPipeline` 是产品拥有的迁移图：每个 source version 只允许一条严格递增的边，因此迁移确定且
不可降级，重复边返回 `DuplicateMigrationStep`，找不到通路返回 `MigrationPathMissing`。它独立于
`SaveStore`，由产品决定何时对 `SaveLoadResult::payload` 施加。

原子文件替换不等于突然断电后的持久性保证；异步 owner、恢复与迁移的完整边界见 [Save](save.md)。

## Render

Sprite2D 只提供 `Core::ColorTransform colorTransform`：float4 multiply + float4 add，
默认分别为 1/0；RGB 允许负数与 HDR，alpha 最终 clamp 后只 premultiply 一次。
Scene、Particle2D、Trail2D、Tile 和 Render 使用同一类型，不再提供字节 tint 字段。
颜色在顶点里传递，不参与 batch key，详见 [Render](rendering.md#sprite2d-浮点乘加色)。

`EngineConfig::renderTransientVertexBufferBytes` / `renderTransientIndexBufferBytes` 通过
`RenderDeviceCreateParams::transientVertexBufferBytes` / `transientIndexBufferBytes` 设置启动时的共享瞬态
几何预算，默认 6/2 MiB，要求正的 16-byte 倍数。bgfx 还校验原生分配参数的算术范围。
上限在设备生命周期内固定，bgfx 可按需分配缓冲块。场景与资源表另有独立的 `renderSceneCapacities` 和
`renderFrameResourceCapacity`。具体数量层次与配置示例见 [Render 容量说明](rendering.md#方块数量与容量预算)。

`RenderStatistics::trackedPayloadBytes()` 合计存活和等待回收的上传纹理 mip、网格顶点、蒙皮与索引字节。
它不含内部附件、解码目标、环境贴图及驱动开销。`peakTrackedPayloadBytes` 记录设备生命周期峰值。
`backend` 中的 GPU 用量、预算与分类计数由后端报告。缺失时留空，可复用空间已经包含在总量内。
`peakGpuBytes` 只采纳有效样本。关停清零当前载荷，保留峰值和累计上传量。

`IRenderDevice` 核心方法是 `submitFrame`、`present`、`statistics`、`shutdown`。可选资源 API包括：

- RGBA8 Texture2D create/destroy、非消费式 `validateTexture2D()` live/generation 校验、通用 Texture2D 非0 key
  binding（invalid `GpuTextureId` 清除 binding），以及 device-instance
  `createTexture2DBinding()` allocator；
- 唯一 P3N3T4UV2/U32 StaticMesh `createStaticMesh`/destroy、Mesh3D key binding 与独立 device-instance
  `createMesh3DBinding()` allocator；
- 独立 device-instance `createMesh3DMaterialBinding()` allocator，以及原子
  `set/clearMesh3DMaterialBinding()` texture/factor bundle；细粒度 material setter 是低层 direct SPI；
- Opaque3D/Transparent3D Cook-Torrance GGX direct-light `Mesh3DLightingDesc`（同步消费0..4 directional + 0..8 point +
  0..8 spot lights + 非负 ambient）；`IRenderDevice::setMesh3DLighting()` 是低层 fallback/direct SPI；
- `EnvironmentMap` create/validate/destroy/retire、`Mesh3DImageBasedLightingDesc` bind 与显式 clear；
- primary framebuffer RGBA8 capture；
- render texture create/destroy/set/clear 与 `RenderFrame::postProcess`（`include/tina/render/RenderPostProcess.hpp`）。
  Null 执行共享资源校验、schedule 与 reference probe；bgfx 已接通离屏/HDR、Decal、Fog、Bloom、Copy、
  tone mapping 与 UI composite。`GpuShaderKind::PostProcess` 对应独立 fullscreen fragment ABI；
  `CustomShader` 只接受该 kind，错 kind/stale binding 在提交前失败。Null 只校验并调度自定义程序，不模拟其像素。
  GPU 视觉验收独立于编译/单元测试，见 [Render](rendering.md)。

State 使用 `RenderSceneExtractionContext::setPrimaryPostProcess()`，不要自行维护窗口大小相关的 GPU 目标：
`PrimaryPostProcessSettings::customEffects` 保存本次 `frameResourceSink()` 签发的 Shader/ShaderUniforms refs，
`customEffectCount` 指定前缀（最多 16 步）；Runtime 解析当前 packet 后建立最多两张全分辨率 RGBA16F ping-pong，
按顺序执行，再做一次 tone mapping/sRGB 输出，最后绘制未受影响的 UI。借用由原 registry 的 FramePin 保活，
refs 不得跨帧缓存。resize 使用候选目标集原子替换，失败/退役保留句柄供重试；suspend 不创建零尺寸目标。

`ShaderBindingRegistryConfig::initialShaderReserve` / `initialMaterialInstanceReserve` 只表示初始预留，0 合法；
`reservedShaderSlots()` / `reservedMaterialInstanceSlots()` 查询实际预留空间，不是数量上限。shader Entry 与 material
instance 均按需稳定增长，已有 FramePin、uniform descriptor 与实例 ID 不因增长而搬移或失效。
`ShaderBindingRegistry::createMaterialInstance()` 返回 Core `GenerationPool` 签发的
`ShaderMaterialInstanceId`：同时校验 registry owner/index/generation，无法手工构造；registry move 保留 ID，
跨 registry/stale ID 失败，generation 耗尽永久退役槽位而不回绕。实例持有 shader lease，存在任何该 shader
实例时拒绝程序退役和 Catalog replacement；实例的 FramePin 归还前拒绝销毁实例。material 参数 table
与 shader program 仍是两种身份，不持久化 device key 或 runtime ID。

`validateTexture2D()` 成功只证明该 handle 的 owner/index/generation 当前能在目标 device 的 Texture2D
storage 中解析；wrong-owner/stale/invalid 失败不消费 handle，也不修改 backend 状态。
`GpuTextureId`/`GpuMeshId`/`GpuEnvironmentMapId` 是 RenderDevice owner-scoped generation handle，不是 AssetHandle。当前
`RenderFrame` 的
Surface/resource table/Scene/UI/Glyph view 只在 `submitFrame()` 调用内有效；backend 不能保存。
`FrameResourceRef` 是 packet-local owner/generation/index token；table resolve 对 cross-packet、stale、越界与
wrong-kind ref fail closed。Runtime 使用 `RenderFramePacket`、`FramePin` 与 submission completion ledger（成功 present 返回后关闭 CPU 借用，见
`include/tina/render/FramePin.hpp`）。`SubmissionTicket` 不可复制且绑定签发 ledger，packet 取得唯一所有权
后负责 complete/abandon。它不代表 GPU execution/retirement；Texture2D/GPU mesh/EnvironmentMap 使用独立的
`retire*` + backend marker，不能把两类 completion 混用。

`RenderSceneBuilder/Writer` 提供 fixed-capacity Camera2D/PerspectiveCamera3D/Sprite2D/static Mesh3D/
SkinnedMesh3D extraction，
并可把一次 `setSprite2DLighting()` / `setMesh3DLighting()` 深拷贝为 self-contained 的 committed frame
snapshot；同类 lighting 重复设置或非法描述使当前 build 原子失败。Sprite2D snapshot 最多保存8个
world-space point light、32个 world-space shadow segment 与 ambient；Mesh3D snapshot 最多保存4个 directional、
8个 world-space point、8个 world-space spot light 与 ambient，且不改变既有 mesh batch。
commit 后返回 borrowed view。
`Sprite2DGeometry.hpp` 提供唯一渲染几何 `Sprite2DQuad`（center + 两条 half-axis）与 extraction-only
`Sprite2DTransform`/`Sprite2DProjection`。Render item 不再有旧 TRS 几何字段；billboard 与 ground 都输出同一 quad。
`RenderSceneWriter::camera2D()` 在 open build 返回已 pixel-snapped 相机值，无相机/失效 writer/sticky error 显式失败。
Scene、Tile、Particle、Trail 使用该相机 basis；`sortDepth` 为独立 finite double，排序固定为
layer/depth/完整 i32 order/stable key/insertion order，禁止把 authored order 混入量化空间 key。
`RenderSprite2DInput/Item::texture` 只接受当前 packet 签发的 required `FrameResourceRef`；
`normalTexture` 是 optional packet-local Texture2D ref，invalid 表示无 normal map；
`RenderMesh3DInput/Item/Batch::mesh/material` 同样只接受当前 packet 签发的 ref。
`RenderSkinnedMesh3DInput` 还同步复制 1..256 个 column-major `globalPose * inverseBind` 矩阵到
当前 frame 的固定容量 palette pool；committed item 只保存 palette offset/count，不借用 Animator storage，且不参与
static instance batch。backend 在同步 submit 中分别按 `Texture2D`、`Mesh3DGeometry`、
`SkinnedMesh3DGeometry`、`Mesh3DMaterial` kind 解析，并校验 palette joint count 与 bound skeleton 一致。
`UIDisplayList` 支持 SolidQuad/SolidEllipse/Glyph/ImageQuad、SolidQuad `UIPixelCornerRadii` 四角像素半径、可选 exact
`UISolidQuadVertices` 与 axis-aligned clip；SolidEllipse 支持填充和向内描边。UI Line 在 integration
边界按 logical 法向构造四角并分别应用 X/Y framebuffer scale，随后以 exact SolidQuad 发布，不公开
`rotationRadians`/rotated-quad 兼容 API。
ImageQuad 携带 normalized UV、premultiplied tint、packet-local Texture2D ref 与 Linear/Nearest sampling，
相邻兼容 command 才合并 batch。四类命令的混合模式均计入 paint-order checksum，仅切换
PremultipliedAlpha 与 Additive 也会改变校验值。四角 radius、exact vertices 与 ellipse stroke
同样计入校验，backend 验证其有限性、凸性、bounds 覆盖与最大半径/描边宽度。

使用自定义 PMR 内存池时，给 `UIDisplayListBuilder::Create()` 的裁剪索引预留空间。
令 `N = min(commandCount, clipCount, batchCount)`。当前实现中，N 小于 32 时无需额外空间，
否则裁剪存储块增加 `8 × N` 字节，主窗口默认容量下每个 builder 增加 32 KiB。
索引按帧内实际出现的不同矩形数建立，绘制时无需再次分配，裁剪 ID 始终按首次出现顺序分配。

## UI

手绘字体由 `createBitmapTextRasterizer(shared_ptr<const Text::BitmapFontAtlas>, capacity, resource)`
注入现有 `UIContext`。产品路径用 `Asset::FontBindingRegistry::internAtlas` 得到共享 atlas；Desktop 的
`CreateEngineOptions::uiBitmapFont` 只用于无 Catalog 的 bootstrap，与 outline font/cache/fallback
选项互斥。位图字保持源分辨率与 Nearest 采样，不经 FreeType；当前是 LTR scalar layout，详见
[位图字体](bitmap-fonts.md)。世界文字用 `Scene::BitmapText2D`，不依赖 UI。

2026-09-07 文本契约：`TextShaper.h` 输出视觉 glyph ID/cluster/offset 与逻辑 scalar map；`IUITextRasterizer::glyphs` 不再一字符一项，像素为 RGBA8，MSDF 和 color 的采样种类显式携带。`UITextSystem` 提供启动前 `addFallbackFont` / `primeFontGlyphCache`；`UITextStyle::pixelSnap` 只吸附共享 origin。`UILayoutConstraints` 统一内部约束传递；`UIElementVisual::panel` 组合 `UIPanel` 背景，不改变 Behavior。完整容量/寿命与替代 API 见 [ADR 0051](adr/0051-shaped-msdf-text-and-layout-constraints.md) 和 [MSDF 报告](ui-text-msdf-report.md)。

`UIContext` 是 per-window retained UI 的组合根与生命周期 owner，只直接提供创建、Window/节点归属、统计和
`authoring()/style()/motion()/text()/publication()/layoutDebugger()/input()` 七个 capability accessor。
`UITextSystem::measureText(utf8, style, UITextMeasureOptions = {})` 返回按值持有的 `UITextMetrics`，复用 retained text 的同一个
`measureWidgetText` / rasterizer、主字体、回退链和 HarfBuzz shaping。默认结果是未约束的逻辑行盒（含空格 advance），
不是逐字形 ink 包围盒；空串为零，无已加载字体时使用 `measurePlaceholderText`。测量只可在 owner thread 调用，
允许更新 shaping cache，但不会创建节点、分配文字节点存储、发布 layout/paint 或写 glyph atlas。
可显式指定内容宽度、`Words` 与 `lineClamp`，与 Label 使用同一行布局；零宽不表示无限宽。字体
`initialFaceCapacity` 只表示预留，不是最大数量；新的纯 `shape()` SPI 不生成像素，所有实现须直接迁移。
游戏通过 `PrimaryWindowUITreeUpdater::measureText(utf8, style, options)` 调用同一能力；查询遵守现有 Runtime phase epoch、
失效/跨线程校验和首错记账，不需要先创建一个 Label，也不暴露 font/rasterizer owner。

公开头按职责拆为 `UIAuthoring.hpp`、`UIStyleController.hpp`、`UIMotionController.hpp`、`UITextSystem.hpp`、
`UIPublicationPipeline.hpp`、`UILayoutDebugger.hpp` 与 `UIInputRouter.hpp`；`UIContext.hpp` 只 forward declare capability，不提供旧成员
compatibility alias。capability 是按值返回的 non-owning owner-thread view，最晚在所属 Context 析构时失效。

`context.authoring()` 只产生 `UIRootBuilder` 和 root-scoped `UITreeUpdater`；`UINodeId`、`UIRootOwner` 与这两个 view
提供 retained tree。公开 authoring 统一为
`createElement(parent, descriptor)`；`UIElementDescriptor` 一次给出 layout、behavior、text/image content、visual
StyleRole/box/Canvas、semantics、enabled、pointer/focus policy 与集合配置，`makeButtonElement()`、
`makeListViewElement()` 等是内建控件的官方 recipes。旧 `createPanel/createButton/createListView/...`
成员入口已删除，不提供 compatibility alias。当前内建行为覆盖 Root、Panel、Modal、Label、Button、
Checkbox、Slider、ProgressBar、RadioButton、TextEdit（默认单行；可选多行）、ScrollView，以及
Dropdown/Popup/Tooltip/Menu/MenuItem/DropdownItem、ListView/TreeView/VirtualGridView/DataGrid、
SplitView/Splitter、TabView/Tab。
Button 与 RadioButton descriptor 可直接使用与 text 互斥的 Image intrinsic content；此时控件必须显式发布
semantics name 并关闭 content-as-name，使图标、control chrome 与交互状态共享同一 retained node。其他带行为
Element 不接受 Image content。创建后可用 `setImage` / `clearImage` / `image` 替换或释放同一份 bounded
Image slot。虚拟列表、树和网格的私有行由数据源提供图片，可同时显示文字与图片。

`UILayoutStyle::containerLayout` 为 direct `Flow` child 选择 Flex 或固定容量 Grid。Flex 使用父级
`flexContainer` 与子项 `flexItem`，并可用 `UIFlexWrap::Wrap` 按最终主轴约束分行；
`UIAlignContent::{Start,Center,End,SpaceBetween,Stretch}` 在最终 cross-axis extent 内分布 wrapped 行集合，
不改变 `NoWrap`。Grid 使用父级 `gridContainer` 和子项 `gridItem`，每轴最多8条显式或
隐式 `Px/Auto/Fr` track，支持 gap、zero-based row/column、span、row-major auto placement 和 per-item alignment。
容量、非有限 track、非法 index/span 或自动放置溢出均 fail closed；Grid 与 `UIVirtualGridView` / `UIDataGrid`
的数据虚拟化契约彼此独立。`UILayoutStyle::responsiveRules` 固定最多4个有序、互不重叠的半开父
content-width 区间，可覆盖 `containerLayout`、Flex direction、Grid rows/columns、visibility、gap、padding 与
min/max constraint；gap 写入规则匹配后激活的 Flex 或 Grid 容器。规则针对直接
父容器最终 content width 解析到 layout scratch，不修改 authored style；宽度依赖的 Measure/Arrange 最多三轮稳定，
超限则不发布候选快照。
`UILayoutLength::{MinContent,MaxContent}` 可用于 size、Flex basis 与 min/max constraint：普通 `Words` 文本使用
最长不可断词/最长 authored line，Image 使用 intrinsic logical size，Flex/Grid 容器继续聚合后代及 spacing、
显式 size 和 constraint；无确定 basis 的 Percent 回退自然 contribution。Flex shrink 默认保留 min-content floor。
`UILayoutStyle::aspectRatio` 是有限正 width/height 比值；恰好一个 size 轴为 `Auto` 时在 min/max clamp 前派生该轴，
两个轴都显式或都为 Auto 时不改写尺寸。
`Flow/Overlay` placement 继续与容器类型正交；Overlay 使用
alignment + offset，Px offset 可为有限负值，Percent offset 范围为 `-100..100`，以表达受父级 clip 的
部分越界图元；Stretch 的边距用 margin 表达，Popup、Tooltip 与 Menu recipe 强制 Overlay。
`clipDescendants` 是默认 `false` 的显式 axis-aligned clip-owner 契约：开启后，普通 Flow/Overlay 后代的
committed `effectiveClip` 与 owner 的 world border-box 求交，但不改后代 `worldRect`，不建立 rounded clip，
也不额外改变 owner 自身的 paint clip。hit 与 paint 读取同一 committed clip；可见性、tree/semantics 顺序和
authored semantics `worldRect` 不变。ScrollView/ListView/TreeView/VirtualGridView/DataGrid viewport clip 复用同一传播机制；Popup
作为 viewport-level overlay 继续使用专用 anchor/clip policy，不受普通祖先 clip owner 限制。Tooltip 同样
强制 Overlay，但使用独立的显式 Anchor/placement contract，不复用 Popup 的 focus、input 或 barrier 状态机。
Menu 也拥有独立 Anchor/placement/state contract，仅在 Context 协调层与 Popup 共享单 Window transient overlay；
它不会把 Dropdown Popup 改造成 Menu。
控件内部文字由独立 `UIContentAlignment` 定位，layout snapshot 发布
`UICommittedContentPlacement`，paint、caret/selection 与 pointer-to-text mapping 共用该 committed origin。
`UITextOverflow::{Clip,Ellipsis}` 是独立于 `UITextStyle` 的节点 authoring intent；`Ellipsis` 只在 paint 阶段按
committed content box 和 UAX #29 grapheme 边界截断单行，intrinsic measure 与 Semantics name 始终保留完整文本。
`UITextWrapMode::{NoWrap,Words}` 控制普通 intrinsic text；Label recipe 默认 `Words`，按最终 content width 在
ASCII whitespace 边界或 UTF-8 codepoint 边界换行并重新测量高度。`Words` 与 `Ellipsis` 互斥，TextEdit 不消费
该属性，其 multiline/soft-wrap 继续由 `UITextEditMultilineConfig` 独立定义。
`UITextLineClamp::maximumLines` 只约束普通 `Words` 文本；零表示无限，正值在存在隐藏行时按 grapheme cluster
缩短最后可见行并追加 U+2026。它会重算 intrinsic height 和 paint run，但 Semantics name 保留完整 authored text；
TextEdit 与 `NoWrap` 明确拒绝非零 clamp。Runtime updater 对应提供 set/query facade。
虚拟集合通过 `UIListViewStyle::rowTextOverflow`、`UITreeViewStyle::rowTextOverflow`、`UIVirtualGridViewStyle::itemTextOverflow` 以及
`UIDataGridStyle::headerTextOverflow/cellTextOverflow` 将相同策略应用到私有 materialized 节点，不要求 DataSource
预先截断 label/header/cell text。`UITheme::typography` 是 display/title/section/body/control/caption 六级命名字号 ramp。

`UIListViewItemDescriptor::icon` 与 `UITreeViewItemDescriptor::icon` 使用可选的 `UIImageSource`。
行样式的 `iconExtent` 必须有限且为正，`iconGap` 必须有限且非负。数据源负责虚拟行图片，直接设置、清除或改色会失败。
`UITreeViewDataSource::findVisibleIndex` 和 `UIListViewDataSource::findVisibleIndex` 为可选反向查询，
用于定位主选项和多选锚点。
未提供时可扫描当前可见投影。提供后空结果代表不可见，成功定位仍须通过索引、稳定键和启用状态检查。

通用编辑控件在 `UIPropertyGrid.hpp`、`UIDockLayout.hpp`、`UITrackEditor.hpp` 和 `UIZoomCanvas.hpp`。
控制器地址在绑定期间必须稳定，输入结束后通过 sync 发布变更。PrimaryWindowUITreeUpdater 提供对应的
build、syncControl、属性写入和图节点增删接口，仍检查阶段、epoch 及未结束的构建事务。
面包屑直接返回 UIBreadcrumbParts，快捷键框由 buildShortcutField、shortcutValue 和 setShortcutValue 管理。
UIRoutedPointerEvent 的 currentRect 和 localPosition 取自当前监听节点的已提交命中快照。
UIListViewDataSource 与 UITreeViewDataSource 的 multiSelection 是可选的独占借用，绑定或清除时重置。
setListViewSelectedIndex、setTreeViewSelectedIndex 及键盘导航可传 UISelectionMode。详见 [控件说明](ui.md#属性编辑停靠与画布交互)。

`UITrackConfig::keyCapacity` 在构建时确定容量，零表示按初始键数量和 128 中的较大值预留。
`UITrackEditor::keyCapacity()` 返回实际容量，`InlineKeyCapacity` 为 128。时间轴允许最多 100,000 个键，
曲线和渐变保留 128 个键的上限。时间轴的 `setVisibleTimeRange(UITrackTimeRange{first, last})` 和
`visibleTimeRange()` 使用绝对时间闭区间。非时间轴、无效区间或拖动中设置均失败且不修改视图。
`keys()` 始终返回完整有序数据。参见[时间轴的可见区间与密集关键帧](ui.md#时间轴的可见区间与密集关键帧)。

`UIZoomCanvas.hpp` 中的 `UIZoomCanvasConfig::chunks` 可选绑定 `UICanvasChunkSource`。宿主按
`UICanvasChunkKey{column, row, level}` 返回图片描述或空值。画布缓存至多 256 个可见块，按缩放和视口选择层级。
`invalidateChunk(column, row)` 使用第 0 级坐标标记局部更新，`invalidate()` 刷新全部。普通 updater 和
Runtime 仍共用原来的构建与同步接口。参见[地图分块](ui.md#缩放画布的地图分块)。

`UIZoomCanvasConfig::graph` 使用 `UIGraphCapacity` 在构建时确定节点、连线、标题字节和可见图形命令预算。
`graphCapacity()` 返回该配置。默认 32 个节点、64 条连线，上限分别为 `MaximumNodeCapacity`（16,384）和
`MaximumLinkCapacity`（65,536）。`addNode` 复制标题，`sync` 按需创建并复用可见标题元素。
`nodes()` 和 `links()` 返回完整模型。`graphViewStatistics()` 返回最后一次成功同步的 `UIGraphViewStatistics`，
同步失败后模型编辑仍然有效。Runtime 继续通过 `addGraphNode`、`removeGraphNode` 和 `syncControl` 操作。
参见[缩放画布的节点图](ui.md#缩放画布的节点图)。

`UIDragDrop.hpp` 提供同一 UI 根内的跨控件拖放。控制器的 `bind(tree, source, config)` 借用已有节点，
用四个监听槽接收输入，支持普通和 Runtime tree updater。按下时复制 `UIDragPayload` 的非零类型与稳定键，
每次移动和松手都沿已提交的物理命中路径验证目标。宿主用 `preview()` 绘制反馈，仅在 Drop 提交业务修改。
参见[跨控件拖放](ui.md#同一棵-ui-树内的跨控件拖放)。

`UIDockLayout::saveLayout(output)` 返回实际字节数，`MaxLayoutBytes` 可容纳任意有效布局。
缓冲区过小时返回 `CapacityExceeded` 并保留输出。`restoreLayout(bytes)` 只接受完整的 TDCK schema 1
小端快照，按稳定键恢复同一组面板。`resetLayout()` 恢复本次构建的初始顺序和激活项。
三项操作均要求已挂载且未拖动。恢复失败、恢复相同布局或重复重置不会改变 revision。
宿主负责持久化和调用原有的 sync 接口，见[保存和恢复停靠布局](ui.md#保存和恢复停靠布局)。

`UITilePalette` 是 `VirtualGridView` 的图集选块组件，`Create(config)` 校验图集和切片尺寸，`dataSource()` 借用该对象，
`tileAt(column, row)` 与 `tileForKey(key)` 返回可选图块。坐标从零开始，键为图集行优先序号加一，只在该图集绑定内有效。
`UIVirtualGridViewItemPresentation::sampling` 默认 Linear，图块默认 Nearest。无标题图片可使用 `imageAccessibleName`。
没有显式名称、标题和图片名称的纯图片项使用 `Item ` 加十进制稳定键生成语义名称。
`UITilePalette::setStampAnchor(key)` 固定矩形一角，无效或禁用键返回失败且保留原锚点。
`stampForKey(primary)` 根据图集坐标返回可选的 `UITileStamp`，未固定锚点时为单块，端点不可用时为空。
`firstColumn()/firstRow()` 给出左上角，`columns()/rows()` 给出宽高。局部 `keyAt(column, row)` 对越界或禁用格返回空值，
`contains(key)` 仅匹配选区内的启用格。印章保留创建时的边界，借用图集元数据，使用期间元数据必须有效。
设置或清除锚点（`clearStampAnchor()`）后调用 `invalidateVirtualGridViewItems()` 刷新所绑定的网格。
`UIVirtualGridViewDataSource::isSelectionMember` 是可选的纯查询，根据主选中键判断其他启用项是否属于选区，
可在样式、绘制及语义解析时多次调用。焦点和激活始终只指向主选中项。`setVirtualGridViewSelectedIndex` 拒绝禁用项。

`UIVirtualGridViewDataSource` 以 stable non-zero item key 暴露 logical item；创建时固定 materialized item pool，
layout 按 `minimumItemWidth` 响应式计算等宽列，只提供纵向滚动。`UIDataGridDataSource` 分离 row/column/cell descriptor；
column count 必须落在创建时固定 column pool，列宽是精确 logical width，logical row 由固定 materialized row/cell pool
虚拟化并支持双轴滚动。两者都提供 metrics、stable selection、scroll-to-item/cell、Pointer 与 Keyboard/Gamepad 命令；
descriptor 非法、pool 超限或候选提交失败时不发布半份 bindings/layout/paint/semantics，旧 committed snapshot 保持不变。

`UIElementDescriptor::textEditMultiline` 只对带 `TextInput` behavior 的 TextEdit 生效。启用后，
`UITextEditMultilineConfig` 允许 LF、`UITextEditWrapMode::SoftWrap`、固定 `maximumBytes` 与
`maximumVisualLines`、垂直滚动和 wheel step；visual rows、caret/selection、二维 hit-test 与
Up/Down/Home/End 都由同一份 committed layout 生成。selection/caret 的公开偏移仍是 Unicode scalar
index，但所有编辑、删除、导航和替换位置都对齐无第三方依赖的 UAX #29 grapheme 子集；真实字体整形与
BiDi 由 UIFreetype 私有依赖处理，公开 map 不泄漏库类型。多行配置容量不足或 visual-row 构建失败时，authored state 可以暂存并重试；
最后一次成功提交的 layout/paint/semantics snapshot 以及 route-visible visual rows、scroll 保持不变。

使用字体的 TextEdit 将光标和选区发布为 `followsGlyphRun = true` 的 `UICommittedPaintEntry`。
该标记仅用于无旋转、无圆角的 `SolidQuad`。渲染端按同一行的 `glyphRunOrigin` 和 `glyphPixelSnap`
投影浮点顶点。普通矩形默认关闭该标记，沿用整数像素覆盖规则。

`context.text().routeTextClipboardCommand(window, platformFrame, sourceSequence, UITextClipboardCommand, IClipboard&)`
把 Copy/Cut/Paste 交给当前 committed text focus。剪贴板是必填引用而不是可选依赖：`UITextEditCommand`
每一条都是 text+selection 的纯函数，剪贴板命令额外需要剪贴板，分成两个 enum 后漏传就是编译错误。
Copy/Cut 先写后删（写入被拒时选区不动），空选区不清空剪贴板，单行目标在首个 LF 处截断并置
`truncatedToFirstLine`。Runtime 的 `UIInputRouteProducer` 认领 Ctrl+C/X/V 与 legacy
Ctrl+Insert/Shift+Insert/Shift+Delete，且识别到的组合键在无剪贴板时同样被认领 —— 放行会让 Shift+Delete
落到普通 Delete 上。详见 [UI](ui.md#剪贴板)。

游戏通过 Runtime phase facade 创建/更新主窗口 root，不获得裸 UIContext。Text 使用 strict UTF-8，
descriptor 的 `string_view` 在创建时复制到固定容量 storage，失败回滚本次节点；
`PrimaryWindowUITreeUpdater` 暴露同一组 ScrollView/Dropdown/Popup/Tooltip/Menu/ListView/TreeView/VirtualGridView/
DataGrid/SplitView/TabView phase-scoped mutation/query，包括集合 DataSource、style/paint、metrics、selection、scroll 与 Tree expansion；
`setTextWrapMode()/textWrapMode()` 与 `setTextOverflow()/textOverflow()` 也通过相同 phase facade 暴露；
`setProductTheme()` 可事务式更新既有控件仍继承的产品 chrome；单节点
paint/text setter 只将对应属性转为局部覆盖，其余属性继续跟随 Theme。Theme metric 非法、owner-thread
错误或 dirty queue 容量不足均零发布。

`PrimaryWindowUITreeUpdater::focusedTextShortcutPressed(UI::UIShortcut)` 返回 `Core::Result<bool>`。
在 `updateUI` 内，只有仍持有焦点的原 TextEdit 所属的 root 才能查到本帧未被编辑或剪贴板命令使用的
`Ctrl+字母` 和 `Ctrl+Shift+字母`。每个字母按首次有效按下时的修饰键匹配，忽略重复、Alt、Super 和输入法组合期间的按键。
查询不会消耗记录，物理按键仍由 UI 消费。窗口取消输入、输入流重置和下一帧都会清空记录，状态进入阶段查询返回 `false`。

`UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 的 `setTextEditNavigationTarget(textEdit, target)`
将单行输入框关联到同一 root 的 ListView、TreeView 或 VirtualGridView，传空 `UINodeId{}` 解除。
输入框持有焦点、没有 IME 组合且两端均在当前模态范围内可聚焦时，目标接收上下、翻页和 Activate。
左右、Home/End 仍编辑文本。输入框焦点下，网格用上下键按逻辑索引逐项浏览，网格自身聚焦时上下键仍按行移动。
布局提交时按新列数重算有效选中项的行列坐标，已生成的激活快照保留触发时的坐标。
目标销毁或失去资格后恢复普通输入路由，节点槽复用不会继承关联。

`takeListViewActivation(view)`、`takeTreeViewActivation(view)` 和 `takeVirtualGridViewActivation(view)` 消费最近一次成功 Activate
的 selection 值快照。未激活时返回成功且 `hasValue() == false` 的 selection。每个集合只保留最后一次，
读取、替换或清除数据源会清空快照。单击、程序选择和滚动不产生 Activate。导航器在激活时校验索引、
enabled 和稳定键。原地改变数据或筛选条件时，调用方应丢弃旧结果或在执行前重新核对键和当前选择。

`UITreeUpdater` 和 `PrimaryWindowUITreeUpdater` 的 `hasCommittedLayout(node)` 返回 `Core::Result<bool>`。
当前根下的存活节点尚未进入最近一次成功发布的布局时，查询成功且值为 `false`，Runtime 可正常结束本阶段。
跨根或失效节点返回 `InvalidNode`，Runtime 仍检查线程、阶段和已有错误。查询只读，不触发布局。
`true` 也涵盖 Hidden 和 Collapsed 节点，不能据此推断可聚焦或待提交的修改已经生效。

`UITreeUpdater::committedLayoutRect(node)` 与 phase-scoped
`PrimaryWindowUITreeUpdater::committedLayoutRect(node)` 复制上一轮成功 layout publication 的 `worldRect`。
查询只接受当前 updater root 内仍存活且存在于 committed snapshot 的节点；返回值不借用 snapshot，节点未提交、
跨 root、失效或 facade 过期均返回结构化错误。该窄查询用于 Render/Editor 等需要把 retained layout 数值转换为
下一帧 viewport 的组合层，不暴露裸 `UIContext` 或完整 committed view。

`UIContextCapacityConfig::layoutDebuggerSnapshotCapacity` 为零时不分配或构建诊断快照；非零时固定预留
`UILayoutDebugEntry` 双缓冲，且不得超过 node capacity。`context.layoutDebugger()` 可设置 enabled、
show-all、selected node 与 excluded subtree，并读取下一次成功 layout publication 前有效的
`UILayoutDebugSnapshotView`。entry 包含 authored/resolved style、content basis、测量/min/max-content 尺寸、
local/world/content/clip geometry、visibility、hit policy、behavior、style role 和 layout/paint ordinal。
该能力在 Debug/Release 中始终编译，options 更新不触发布局；启用但容量为零返回 `CapacityExceeded`。

游戏侧在 `UIUpdateContext` 使用 `primaryWindowUILayoutDebugOptions()`、
`setPrimaryWindowUILayoutDebugOptions()`、`committedLayoutDebugSnapshot()` 和
`queryCommittedPrimaryWindowUIPointerHit()`，继续受 owner-thread 与 phase epoch 限制。Runtime/Integration
只在当帧 DisplayList build 末尾追加 outline SolidQuad，并校验 snapshot 与 committed paint 的 viewport、
structure/layout revision；overlay 不进入 retained tree、hit、Semantics 或 committed paint。selected 节点的
world rect、content box 与 effective clip 可分别显示，`excludedSubtreeRoot` 用于排除 DevTools 自身。

`UIContextStatistics` 的 `pmrCurrentBytes/pmrPeakBytes`、allocation/deallocation/failure counters 只统计显式通过
该 Context PMR 路由的 CPU storage；创建期另发布 NodePool、控件 state storage、scratch reserve、node-index
aligned storage、snapshot buffer 与 glyph atlas 分类。它不声称覆盖普通 process heap、Render/backend、GPU 或
driver allocation。Runtime 只通过 phase-scoped `primaryWindowUIStatistics()` 返回统计值副本，不暴露裸 Context。

`UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 均提供 `registerFlowLayer()`、`registerFlowScreen()`、
`pushFlowScreen()`、`popFlowScreen()`、`replaceFlowScreen()`、`activeFlowScreen()` 和
`isFlowScreenActive()`，并以 `setFlowScreenAction()` / `clearFlowScreenAction()` 为 Screen 注册
`UIFlowAction::Back/Confirm/Menu` fixed-inline callback。Layer/Screen 复用现有 retained node 与 root ownership，不增加平行 UI ABI；非栈顶
Screen 在 publication 中视为 `Collapsed`，作者样式保持不变。`UIContextCapacityConfig` 的
`flowLayerCapacity/flowScreenCapacity` 固定注册上限，`UIContextStatistics::flow` 发布 capacity/count/high-water
与失败/action 计数；callback 注册总量同样受 `flowScreenCapacity` 限制。`context.input().routeFlowAction()` 供
Runtime 将 Escape/Gamepad East 的 Back，以及未被聚焦控件默认 Activate 消费的 Enter/Keypad Enter/Gamepad
South Confirm，以及 TextEdit 未优先消费的 P/Gamepad Start Menu，路由到 topmost committed active Screen；
处理过的 Down/Up 不再进入 gameplay。`UIFlowActionEvent::localUser` 报告实际来源用户。

`UIFlowLocalUserId` 是窗口内强类型用户身份，有效范围固定为 `1..16`，
`UIFlowPrimaryLocalUser=1`、`UIFlowLocalUserCapacity=16`。Keyboard/Pointer/Text/IME 固定属于 Primary；Gamepad
可通过 `assignFlowGamepad(gamepad, localUser)` / `clearFlowGamepadAssignment(gamepad)` 显式分配，
`flowLocalUserForGamepad(gamepad)` 对未分配身份返回 Primary。assignment 保存完整 generation `GamepadId`，
不因 Platform 槽复用继承旧用户。`context.input()`、`UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 均提供对应入口，
Runtime facade 继续受 phase epoch 限制。

`UIFlowInputDeviceState` 与 `flowInputDeviceState(localUser)` 按用户暴露 `KeyboardMouse/Gamepad` 类别、active
Gamepad、Platform frame/sequence 与仅在类别/identity 改变时递增的 revision；Runtime 通过
`observeFlowInputDevice(..., localUser, ...)` 按各用户的已验证 transition 顺序更新，release 与 axis drift 不切换。
重分配/清除只回落引用该 Gamepad 的用户状态并保留已锁存 Flow Down/Up；断连清除对应 assignment/latch，完整
stream reset 清除全部 assignment/latch。Layer/Screen 栈、focus 与 Modal 仍是窗口级唯一状态。本契约尚不包含
Back/Confirm/Menu 之外的任意 action-id。

`UIImageSource` 只保存 Texture2D `AssetId`、source pixel rect、texture pixel extent 与 intrinsic logical size；
`UIImageContent` 增加 Fill/Contain/Cover/None、alignment、tint 和 Linear/Nearest sampling。`UIIconContent` 是
强类型 authoring profile，至少包含 `UIImageSource`、tint、sampling 与 content alignment；
`makeIconElement(UIIconContent, layout)` 固定 `Contain`、居中、`UIPointerHitPolicy::Ignore` 和
`UISemanticsMode::Exclude`。`makeImageElement(image, accessibleName)` 发布 `UISemanticsRole::Image`，不再提供
要求业务直接传 `UIImageContent` 的 Icon 入口。UIIcon 仍是普通 Image content，不增加 Widget/Behavior/Asset kind。
Runtime 的 `bindImageResolver()` 返回 move-only root-scoped
registration；frame build 按 `(root, AssetId)` 去重 resolve/pin，不在 UI commit 中同步 I/O。

UI 美化 authoring 使用 `UISurfaceConfig`、`UIDividerConfig`、`UIBadgeConfig`、`UISwitchConfig` 与
`makeSurfaceElement()/makeDividerElement()/makeBadgeElement()/makeSwitchElement()`。Surface 提供
Plain/Filled/Elevated，Divider 提供 Horizontal/Vertical、Subtle/Strong/Accent 与 logical thickness，Badge 提供
Neutral/Accent/Danger。它们是普通 Panel/Label 的强类型 StyleRole/Layout/Semantics profile，不增加 retained
状态或 Render 类型；Surface/Divider 固定 Ignore hit，Divider Exclude semantics，Badge 发布只读 Label name。

`UISearchFieldConfig` 由 `requiredSearchFieldBuildBudget()` 计算节点、文本和行为预算。
`UITreeUpdater` 和 `PrimaryWindowUITreeUpdater` 的 `buildSearchField()` 事务式创建单行 TextEdit、
可选前置图标、清空按钮及关联 Tooltip。输入框名称与清空标签必须为非空 strict UTF-8，缺省清空图标显示 ×。
`UISearchFieldParts` 返回实际节点与清空按钮的初始布局。调用者通过 `setButtonAction` 注册清空请求，
在 Update 中清空文本、恢复输入焦点，并按查询是否为空切换 `clearLayout.visibility`。

`UIIconButtonConfig`、`UIFormFieldConfig`、`UIDialogConfig` 与 `UISnackbarHostConfig` 是第一方多节点 composition
profile；对应 `UIIconButtonParts`、`UIFormFieldParts`、`UIDialogParts`、`UISnackbarHostParts` 返回实际 retained node id，供调用者注册既有 Button
action 或更新 TextEdit。`requiredIconButtonBuildBudget()`、`requiredFormFieldBuildBudget()`、
`requiredDialogBuildBudget()`、`requiredSnackbarHostBuildBudget()` 在 mutation 前给出精确 node/text/Behavior reservation；
root-scoped `UITreeUpdater` 和 phase-scoped `PrimaryWindowUITreeUpdater` 均提供
`buildIconButton()/buildFormField()/buildDialog()/buildSnackbarHost()`。IconButton 的 Button 是唯一 behavior/semantics root，Icon
默认 Exclude semantics，Tooltip 保持独立 Anchor；FormField 只有一个 TextInput owner；Dialog 的既有 Modal
是唯一 barrier/Focus Scope owner。Snackbar 使用调用方持有的最大 4 条 inline queue、显式 monotonic clock、可选
action token 和 `Polite` live-region；它不请求 Focus，也不建立 Tooltip/Popup/Modal barrier。四类 recipe 复用同一
fixed-capacity transaction，失败不发布半棵组件树。

`buildDialog()` 构建成功后固定为 closed，调用方必须使用
`openDialog(dialog)/dismissDialog(dialog)/isDialogOpen(dialog)` 管理 presentation intent；不得把 Dialog 的 authored
visibility 改为 Hidden/Collapsed。intent query 在调用后立即变化，Modal barrier、Hit/Paint/Semantics、focus 进入及
dismiss 后的 focus restore 则只在下一次成功 `context.publication().commitLayout()` 一起发布。每个 Window 同时最多一个 registered
Dialog 为 open intent；冲突、非 Dialog、stale/wrong-root 均失败，dirty queue 预检失败不改变 intent 或 committed
状态，destroy/root release/generation reuse 会移除注册。三个入口同时存在于 root-scoped `UITreeUpdater` 与
phase-scoped `PrimaryWindowUITreeUpdater`；过期 Runtime facade 返回
`UIPhaseCapabilityExpired`。打开 Dialog 还会原子关闭当前 Menu 并 hard-dismiss Tooltip。

`UINumberFieldConfig` 通过 `UINumberFieldLabelPlacement::{Above,Leading}` 明确区分表单纵向标签与
Inspector 两列属性行。`Above` 不创建额外容器，`UINumberFieldParts::content` 等于 `root`；`Leading`
创建独立、可伸缩的 content column，因此无 helper/error 时精确 node budget 从 6 增加到 7，text 与
Activate/TextInput Behavior reservation 不变。`requiredNumberFieldBuildBudget()` 与
`buildNumberField()` 继续使用同一 fixed-capacity transaction；这只是现有 Element/Button/TextEdit 的组合
profile，不增加公开 Widget kind 或兼容入口。

`UICollapsibleSectionConfig` 由产品提供 `collapsedIndicator` / `expandedIndicator` 两份 `UIIconContent` 与共享
`indicatorLayout`。recipe 在同一 6-node fixed-capacity transaction 中创建两个真实 Icon node，展开状态只切换两者和
content 的 `UIVisibility`；Header 仍是唯一 Toggle/Activate owner，不再把 `>` / `v` 字符写进 Label 来模拟图标。

Switch 默认 Standard 44x24，也提供 Compact 36x20；control root 通过 `accessibleName` 发布
`UISemanticsRole::Switch`。它继续解析为 Checkbox built-in，复用 Toggle state、`setChecked()/isChecked()`、
Checkbox action/paint API、Focus/Input/容量与 UIA TogglePattern；只有 theme track/thumb chrome 和 semantics role
不同。Windows UIA 将 Switch 映射为 CheckBox ControlType。该 profile 不新增 Switch Widget、状态池、update loop
或 GPU pipeline。

Tooltip authoring 使用 `UITooltipConfig` 与 `makeTooltipElement(text, config, layout)`。配置包含
`UITooltipPlacement::{Auto,Above,Below,Left,Right}`、anchor gap/viewport margin、三种 monotonic delay 与
`UITooltipTrigger::{PointerHover,KeyboardFocus,Manual}`。`setTooltipAnchor()` 只接受同 root 的 live、非循环、
兼容 Anchor；Tooltip 自身永远 Ignore hit、不可聚焦、Exclude semantics、无 Popup/Modal barrier。它读取最后一次
成功提交的 Anchor geometry 做 Auto/flip/clamp，并以 `UITooltipMetrics` 发布 committed anchor/tooltip rect、方向和
open 状态；失败 commit 回滚 clock-driven transient state 并保留旧 snapshot/metrics。Tooltip 文本只在 Anchor
没有显式 description 时作为 accessible description/HelpText fallback。`UITreeUpdater` 和 Runtime
phase facade 均提供 `setTooltipAnchor/clearTooltipAnchor/tooltipAnchor/showTooltip/dismissTooltip/isTooltipOpen/tooltipMetrics`。

Menu authoring 使用 `UIMenuConfig`、`UIMenuItemConfig` 与
`makeMenuElement()/makeMenuItemElement()`。Menu 只接受 direct MenuItem child，Item 不能再拥有 child；
`setMenuAnchor(menu, anchor)` 要求同 root、live、非循环且 Anchor kind 稳定。一个 Window 同时最多一个 active
Menu，且 Menu 与 Dropdown Popup 共用同一个 transient overlay 槽，打开一方会原子关闭另一方。

`UIMenuConfig` 提供 `UIMenuPlacement::{Auto,Below,Above,Left,Right}`、anchor gap、viewport margin、
match-anchor-width、keyboard wrap 与 close-on-activate。`UIMenuItemKind::{Command,Check,Radio,Separator}`
分别发布命令、checked、按 `radioGroup` 互斥和非交互分隔线；同组第二个初始 checked Radio 会在 authoring
阶段失败原子地拒绝。Check/Radio 使用 Menu 专属固定容量 state，
不占用通用 Toggle storage。布局读取最后成功 committed Anchor geometry 做 Auto/flip/clamp，
`UIMenuMetrics` 发布 committed `anchorRect/menuRect/resolvedPlacement/open`，失败 commit 保留旧 snapshot/metrics。

Menu surface 固定 Ignore hit，但其 chrome/outside Pointer Down 使用 transient barrier 阻止 click-through；Item
为 Targetable。Keyboard Up/Down/Home/End/Escape 与 Gamepad D-pad Up/Down/East 通过 `UIMenuCommand`
共用一条导航/关闭路径，并优先于 Dropdown、TabView 和通用空间焦点。Menu/MenuItem 映射 Windows UIA
Menu/MenuItem；Command 发布 Invoke 且无 TogglePattern，Check/Radio 发布 Invoke、checked 与 TogglePattern。
当前契约不包含 MenuBar 或 submenu。

`UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 均提供
`setMenuAnchor/clearMenuAnchor/menuAnchor/setMenuOpen/isMenuOpen/menuMetrics/setMenuItemChecked/`
`isMenuItemChecked/routeMenuCommand`；Runtime facade 继续受 phase epoch/lifetime 约束。

SplitView authoring 使用 `UISplitViewConfig`、`UISplitterConfig` 与
`makeSplitViewElement()/makeSplitterElement()`。一个 SplitView 必须绑定同 root 的三个 direct Flow child，顺序由
`setSplitViewParts(splitView, primaryPane, splitter, secondaryPane)` 显式声明；重复、self、跨 root、stale、非 direct
child、非专用 Splitter 或非三子节点均拒绝。`setSplitViewFraction()` 与 `splitViewFraction()` 访问 pending fraction，
`splitViewMetrics()` 返回最后成功 commit 的 `primaryRect/splitterRect/secondaryRect/fraction/orientation`。
`PrimaryWindowUITreeUpdater` 同样 phase-scoped 暴露 parts、fraction、metrics 与 `isSplitterDragging()`。
Splitter 只是强类型 authoring profile：复用现有 `Focusable | RangeInput`、Pointer Capture、键盘命令、Slider
semantics 与 UIA SetRangeValue，不另建 Widget state machine、atlas、Asset 或 GPU pipeline。SplitView 默认 Ignore hit，
Splitter 默认 Targetable/Slider semantics；icon-only Button 的 accessible name 仍由 Button root 提供。

TabView authoring 使用 `UITabViewConfig`、`UITabConfig` 与 `makeTabViewElement()/makeTabElement()`。
`setTabViewItems(tabView, items, activeIndex)` 一次声明完整 Tab/Panel pairs；每端都必须是同 root、不同且恰好覆盖
TabView 所有 direct Flow child，Tab 还必须是专用 kind。追加 direct child 会解除已有 relationship，调用方需重新
提交完整 list；self、重复、stale、跨 root、非 direct child、错误 kind、不完整集合和非法 active index 均零 mutation。
Top/Bottom 使用水平 strip，Left/Right 使用垂直 strip；只有 active Panel 发布为 Visible。

`UITabActivationMode::Automatic` 让方向导航同时移动 focus 与 selection，Manual 只移动 focus 并在 Activate 时选择；
Pointer、Keyboard Arrow/Home/End、Gamepad D-pad 与 accessibility Activate 复用相同路径。`UITabViewMetrics` 发布最后
成功 commit 的 strip/active Panel geometry、active Tab/Panel/index、item count 与 placement。`UITabPaint` 是
`UIStyleRoleId::Tab` 的专属 interaction chrome，可由 `setTabPaint()/tabPaint()` 局部覆盖，不复用
`UIRadioButtonPaint`。`UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 均暴露 items、active state、
metrics、command 和 paint API；Runtime facade 继续受 phase epoch/lifetime 约束。

`UISemanticsDescriptor` 支持 Automatic/Publish/MergeDescendants/Exclude、显式 role/name/description/actions；
committed semantics 使用最近 published ancestor，显式空 name 不回退 content。`UIStyleRoleId` 与 behavior/
semantics 分离，`setStyleRole()` 切换 recipe，`clearOverride()` 从当前 product theme 恢复选定属性；Runtime
phase facade 同样暴露 role/query/reset。`UIElementBuildTransaction` 为直接 `UITreeUpdater` authoring 提供
`UIComponentBuildBudget`，在 component root 创建前统一预留 node、text byte、Canvas command 与六类标准
Behavior slot；Runtime 对应的 move-only `PrimaryWindowUIBuildTransaction` 由
`PrimaryWindowUITreeUpdater::beginBuildTransaction()` 创建。二者都在多节点创建失败/析构时回滚整棵子树并
阻止中途 snapshot commit。Runtime transaction 的每次操作校验 phase epoch，不得跨 callback 保存；活动事务
逃逸时 phase finish 强制回滚并返回 `BuildTransactionInProgress`，成功 commit 后只留下普通 retained subtree。
`UIContextStatistics::componentBuild` 提供各 reservation pool 的 requested/reserved/published/failure/outstanding
counter、活动事务数与失败事务数。

`UIColorField` 是 swatch + 可编辑 `#RRGGBBAA` summary；紧随其后的 `UIColorPicker` 是固定预算通道编辑组件，
只发布短 label、标准 RangeInput Slider 和 fixed-capacity `0..255` value label，不重复 preview 或 hex。
`SliderRed/SliderGreen/SliderBlue/SliderAlpha`
是只改变 filled-track 色相的 Theme recipe，仍复用标准 Slider behavior、semantics、geometry、paint storage 与
Dark/Light theme refresh；它们不建立新的 control kind 或 RangeInput 状态。

`UIElementVisual::canvas` 接受 borrowed、backend-neutral `SolidRect`/`SolidEllipse`/`SolidLine`/Image/
`NineSlice` command span。`SolidRect` 可设置 `UILogicalCornerRadii cornerRadii`；`SolidEllipse` 使用 bounds，
零 stroke 表示填充、正 stroke 表示向内描边；`SolidLine` 使用 Element-local 起止点与 logical thickness，
非法或退化线段 fail closed。Image/NineSlice 复用 `UIImageSource`，NineSlice 另带
source-pixel 与 destination-logical insets，首版只支持 Stretch。命令在
`createElement()` 返回前复制到 Context 固定容量 pool，destroy/transaction rollback 回收 slot。公开
`UIWidgetKind` 已删除；私有实现 kind 不属于 authoring/inspection ABI。`UIBoxPaint::primitive` 支持
Rectangle/Ellipse/Line；Ellipse 使用 Element layout rect，Line 使用 Element-local geometry。
`UIBoxPaint::cornerRadii` 使用同一强类型四角 logical 半径，只圆化 Rectangle 自身 chrome，不建立子树 clip；
UI→Render 逐角投影并夹紧到已有 `UIPixelCornerRadii`。NineSlice 在 committed paint 中按行优先顺序发布 0 至 9 个 Image
entry，小目标按两侧 destination inset 比例压缩并消除零面积 patch。paint/DisplayList 容量不足不截断。
Canvas 命令始终占用 retained 槽，绘制容量只计入通过[包围盒裁剪](ui.md#实际绘制链路)的图元或分片。
部分可见时保留完整几何、采样范围和原始顺序。预留布局诊断快照时，固定视口裁剪区下的内容可在提交后平移，
因此这类 Canvas 仍为区外图元预留绘制容量。
四角非法值在 descriptor/setter/Canvas assign 和 bridge 边界 fail-closed；rounded clip 仍是后续扩展。startup-only 强类型 StyleClass/ColorToken、node-local state、
literal/token-backed BoxFill stylesheet，以及运行期 ColorToken getter/setter 与固定 reverse-dependency
更新路径与 stylesheet imageTint 已开放；更广 opacity/其他属性面仍未开放。token update 按依赖链
`O(affected links)` 预检并发布 Paint dirty，不是
`O(affected)`。

`UITreeUpdater::setCanvasCommands(node, span)` 与同名 `PrimaryWindowUITreeUpdater` phase facade
替换节点的整个 retained Canvas payload（包括 descriptor 的 panel command，不改变独立 BoxPaint）。
span 在调用期间复制到既有 bounded pool；相同值 no-op，同长度动画复用已有 slots，缩短回收尾链，增长受
`canvasCommandCapacity` 与 outstanding build reservation 约束。非法值、wrong-root、过期 facade、容量或 dirty
queue 不足均保留旧 payload；成功仅 dirty Paint，不触发 Measure/Arrange/Hit。坐标为 Element-local，裁剪和
提交仍走已有 UI publication/renderer；Canvas 图元不是可命中的子节点。适用于频繁更新的图形/粒子批次，
不应用每个图元一个 `setLayoutStyle()` 的 retained 节点来代替。

`paintSnapshotCapacity` 为0时从 `nodeCapacity` 派生，非0时独立上限为8,388,608，因为一个节点可生成多个
glyph/control/Canvas/NineSlice entry；Semantics entry/scratch 仍严格按 node 数分配。

第三方当前可以组合现有 Element、布局、Semantics、StyleRole/局部 paint、Image/Icon/NineSlice、routed listener 与官方控件
callback，直接 `UITreeUpdater` 还可用固定预算 transaction 构建多节点业务组件。Activate/Toggle/RangeInput/TextInput/Scroll/Select
已使用独立 fixed-capacity side store，Activate action、Toggle state、Range value/range setter/default behavior、TextInput selection
setter/query 与 Scroll style/offset/metrics 按 capability 校验，Select pool 持有 Dropdown 当前选项；Slider paint/change callback/Pointer drag geometry、TextEdit paint、
ScrollView paint/thumb geometry 与 Dropdown selection API/popup/paint/input routing 仍是 kind-specific。TextInput/Scroll/Select 输入与视觉路由仍由私有
resolver 选择 TextEdit/ScrollView/Dropdown，并要求匹配现有 `BuiltinElementKind` contract；不受支持的混合组合返回
`InvalidElementDescriptor`。当前可在首个 retained node 前通过 `context.style()` 或 `GameStateEnter` 的
`PrimaryWindowUIRootBuilder` 注册 StyleClass/ColorToken 并安装 node-local literal/token-backed BoxFill rules；
`PrimaryWindowUIRootBuilder` 另提供 `productTheme()` / `setProductTheme()`，用于在 `createRoot()` 之前确立
density —— density 是 root 构建期属性，`setProductTheme()` 只在零 live root 时接受 density 变化，因此
密度切换必须重建 root，而 color scheme 仍可在 live root 上经 `PrimaryWindowUITreeUpdater` 事务切换；
`context.style()` 与 phase-scoped `PrimaryWindowUITreeUpdater` 提供 `styleColorToken()` / `setStyleColorToken()`；
setter 先预检 dirty queue，失败时保持 token/dirty/committed 不变。`context.motion()` 与 phase-scoped facade
已提供 fixed-capacity paint-only Motion、reduced-motion、stylesheet `BackgroundColor` transition，以及
`UITimelineId` + `create/replace/play/cancel/destroy/isActive` 的 typed keyframe timeline。Timeline descriptor
按 Context 固定的 definition/track/keyframe/active-index 四类容量复制，支持 paint color/scalar/offset 以及
bounded `LayoutWidth`/`LayoutHeight`/`LayoutOffset`、retarget 与跨 Context/generation fail closed。含 layout track
的 sampling 通过唯一 commit pipeline 从同一 candidate 原子发布 Layout/Hit/Paint/Semantics，失败保留旧
presentation 与 active playback。当前仍**不支持**注册 Widget subclass、新 Behavior/state machine、通用
selector、白名单外 layout animation 或 GPU paint callback。
因此“可组合业务 UI”不等于“已有开放控件插件
ABI”。目标边界见 [UI 框架设计](ui-framework.md)和 Accepted
[ADR 0023](adr/0023-ui-extensibility-style-paint-motion.md)及
[ADR 0026](adr/0026-ui-keyframe-timeline-and-layout-animation.md)。正式外部使用仍以 `SDK-001` 的安装 package 与
consumer gate 为准；这些当前公开声明不代表跨发行版正式 ABI 已冻结。

当前图片边界已按 ADR 0023 落地：`UIIconContent`/Icon 是 Image 的 atlas source/tint/default-layout 强类型
authoring profile，Image/Icon 均
落到同一 RGBA ImageQuad；NineSlice 复用同一图片源并在 DisplayList 前展开，没有专用 backend command。
普通 Image bounds 保持 cover 投影；NineSlice committed patch 使用
`UICommittedImageBoundsProjection::SharedBoundary` 并显式携带 authored half-open right/bottom cut，Integration
无需从 float width 反推端点，相邻 patch 不产生 fractional-DPI round gap/overlap。

UI-004 的 committed Focus Scope、显式 focus、Modal barrier/焦点恢复和持久 Primary Pointer Capture 已实现；
`UIFocusNavigationDirection`/`routeFocusNavigation()` 基于 committed 几何提供不 wrap 的空间焦点选择，
Keyboard Arrow 与 Gamepad D-pad 通过 Runtime 复用该路由，复合控件方向命令保持优先；
`makeSliderElement()` 声明的 `Focusable | RangeInput` 与 Focus semantics 已由 runtime trait 对齐：Slider 可由
`requestFocus()`、Tab、空间导航和 Primary drag 获得同一 committed focus，并遵守 Modal/Contain scope；
disabled、Hidden/Collapsed、destroy 与 Modal change 会清除或迁移焦点。`UISliderPaint::focusedThumbColor`
只表达该焦点的 paint feedback，dragging 仍优先。

`UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 均提供只读 `focusedNode()`：返回本 updater root 拥有的
committed keyboard focus，focus 不存在或属于其它 root 时返回 unset node。它与 `requestFocus()`、Tab、空间导航
解析到同一 target，不 dirty 任何 pass，也不新增 per-widget change callback。产品据此在焦点离开输入控件时提交
一次编辑（Editor Inspector 的隐式 commit 即用此路径），而不是要求用户点击显式 Apply。

`UIRangeInputCommand::{Decrease,Increase}` 与 `context.input().routeRangeInputCommand()` 提供独立于空间焦点的
capability-level 调值契约。Runtime 将 Keyboard Left/Down 与 D-pad Left/Down 映射为 Decrease，将
Right/Up 映射为 Increase；路由优先级位于 Menu/Dropdown/ListView/TreeView/VirtualGridView/DataGrid/TextEdit 等复合方向控件之后、
通用空间焦点之前。focused Slider 复用 Pointer/UIA 已有的 min/max/step/clamp、量化、value storage 与 callback
路径；`step == 0` 时使用 range 的 1%。`UIRangeInputCommandResult` 分开报告 `consumed`、`changed` 与
`targeted`：只有成功改变 value 的 Down 才建立 fixed-capacity exact-control latch，匹配 Up 即使焦点或
enabled 状态已变化仍成对消费；read-only 或边界值目标不修改、不 latch，也不被重新解释为空间焦点，
未消费 transition 仍可交给 Gameplay。
`UICheckboxPaint` 与 `UIRadioButtonPaint` 提供 hover/focus/pressed indicator override；零 alpha 回退到下一
状态，非零颜色按 pressed > hover > focus > normal 解析。disabled 仍统一应用 widget opacity，Checkbox
checked 前景与 RadioButton selected 前景继续读取各自既有字段。默认 Dark/Light recipe 均提供可辨识状态色。
`UIListViewPaint`/`UITreeViewPaint` 的 selected row overlay 同样提供 hover/focus/pressed override；focus
读取 collection owner，hover/press 读取当前 committed materialized row，优先级为 pressed > hover > focus >
selected。虚拟 row recycling、selection stable key、callback 与 command 路径不变。
`UITextEditPaint` 独立提供 hover/pressed/focused/disabled 背景以及 selection/caret 颜色；背景优先级为
disabled > pressed > hover > focus > normal，零 alpha 状态色回退到下一层。`UITreeUpdater` 与
`PrimaryWindowUITreeUpdater` 均提供 `setTextEditPaint()` / `textEditPaint()`；setter 只 detach
`UIStyleOverride::TextEditPaint`，BoxPaint 与 TextStyle 仍可继续继承当前 Theme。TextEdit 的 Pointer
selection、IME、Value action 和 committed focus 仍使用原路径，没有新增输入状态或 GPU callback。
UI-005 的 ScrollView、Dropdown/Popup 与固定 row pool ListView/TreeView 已实现；VirtualGridView/DataGrid 也已分别
接入固定 item pool 与固定 column/row/cell pool。集合控件支持 100k logical item/row 的虚拟化，但完整通用
dirty-range pruning 仍未完成。当前回归覆盖 50,000 节点深树的非递归
structure commit/destroy、layout、hit 与 paint publication；Popup membership 在 layout traversal 中缓存，
避免 publication 对每个节点重复回溯祖先。

可选 MSDF/HarfBuzz 字体 adapter、有界 RGBA8 Glyph atlas、semantics snapshot 与 `UIAccessibilityTree`/probe provider 均为 Tina API。
平台中立 `UIAccessibilityAction`/`UIAccessibilityActionKind` 提供同步 owner-thread Focus、Invoke、
Toggle、SetRangeValue 与 SetTextValue seam；adapter 通过它保留正常控件 callback，stale、disabled、
类型不匹配或非法 action 返回明确错误。可选 Windows UIA adapter（`TINA_BUILD_UI_UIA`，导出为
`Tina::UIUia`，只发布窄 factory 头 `ui/WindowsUiaAccessibilityProviderFactory.hpp`，不进入
`Tina::GameSDK` 聚合）映射 UIA 属性，
公开头无 COM；产品路径经 EngineHost 自动附着 HWND HostBridge，并实现 Invoke/Toggle/RangeValue/Value
patterns 的 owner-thread dispatch；Menu/MenuItem 映射对应 ControlType，只有发布 Toggle 的 Check/Radio MenuItem
暴露 TogglePattern，发布 Activate 的 Button/MenuItem 暴露 InvokePattern。`RunUi002UiaGate.ps1` 可由外部 client
进程连接真实 showcase HWND。
Narrator/Inspect 人工金标仍由 UI-002 跟踪，Linux AT-SPI adapter/真机验收由 UI-002-LINUX 跟踪；自动 gate
不等于真实 screen reader 合规金标。

## Integration

`include/tina/integration/` 是**模块之间**的两条窄契约，不是给普通游戏用的 API：它们存在的理由是让
Platform 与 Render、UI 与 Render 之间不必互相 include。两个 target 都随 SDK 导出，普通游戏不需要显式
链接它们（`Tina::GameSDK` 已聚合）。

`Tina::WindowSurfaceIntegration`（`integration/WindowSurface.hpp`，ADR 0020/0034）发布 window surface
交接契约。`NativeWindowSurfaceLease` 是 move-only、不可复制、析构 `noexcept` 的 lease，**没有 native
handle / `void*` getter** —— 它把 primary surface 的生命周期钉住整个 RenderDevice 生命周期，当前 native
binding 只由私有 platform/render 桥解码。`WindowSurfaceSnapshot` 里两个 revision 是正交的：
`surfaceRevision` 也会因普通 resize 前进，而 `nativeBindingRevision` 只在平台交出了**另一个** native window
时前进（Android 在前后台切换时会），桌面 backend 永远保持 1。`IPrimaryWindowSurfaceProvider` 的
`primaryWindowSurfaceSnapshot()` 只返回最近一次从 committed Platform metrics 推导出的值，实现不得在这个
方法里查询 native window。`IWindowSurfacePlatformBackend` 同时实现普通 `IPlatformBackend` 与该 provider，
并且必须在 surface-aware RenderDevice 完全初始化之后才 `publishPrimaryWindow()`；hidden-window 配置照常
commit 但不显示。

`Tina::UIRenderIntegration`（`integration/UIRenderDisplayList.hpp`，ADR 0011）只有一个入口
`buildUIDisplayList()`，拥有一次完整的 builder transaction：`beginFrame()` 失败时调用方已开启的
transaction 保持不变，一旦 `beginFrame()` 成功，任何校验、转换或容量失败都会把这次 build 整体回滚。
`UIRenderViewportMapping` 故意不携带 content-scale 状态 —— logical 与 framebuffer 两个 extent 本身就是
权威的缩放对。图片解析使用调用方提供的固定工作区 `UIRenderImageResolutionCacheEntry`。
没有图片或视口为空时不写工作区。有图片时，构建器只重置所用范围内的槽位状态，查询也限于该范围。工作区可跨帧复用，
其中的旧纹理引用不能作为解析结果读取。请从返回的 `displayList` 读取本帧绘制命令。
`UIRenderDisplayListBuildStatistics` 把 missing resolver、unavailable、extent mismatch 三种跳过分别计数，
所以贴图没出来时能区分是哪一种。layout debug overlay 只追加 Render command，绝不向 retained 结构、
hit testing 或 semantics 插入节点。返回的 `displayList` view 借用 builder 的固定存储并遵守它的单缓冲失效
契约：下一次 `beginFrame()` 立即使它失效（包括那次替换后来被回滚的情况），builder 被 move 或销毁同样使
它失效。

## Scene

`Scene::World` 是按需稳定增长的 generation entity owner，提供 Transform hierarchy、Marker2D/Camera2D/
SpriteRenderer2D/SpriteAnimationBinding2D/PointLight2D/ShadowOccluder2D/PhysicsBody2D/PhysicsShape2D/ResourceBinding2D/
PerspectiveCamera3D/MeshRenderer3D/SkinnedMeshRenderer3D/DirectionalLight3D/PointLight3D/SpotLight3D。
现有固定组件白名单提供只读 `get<T>()`/`has<T>()`/`view<T...>()`/`query<T...>()`；typed view 只产出同时
具备全部请求组件的 `EntityId`，`each()` 传 `const` component reference，不开放 generic mutation 或动态类型注册。
每个 entity 同时携带 fixed-inline strict UTF-8 runtime name（最多63 bytes）以及 Scene 不解释的 `u32`
tag/layer/group；metadata mutation 继续遵守 owner-thread 与 generation 校验。
`extractRenderSceneFromWorld()` 写调用方的
RenderSceneWriter；`instantiatePrefab()` 事务式创建 hierarchy，并可通过 AssetId resolver 映射 mesh/
material weak `AssetHandle`。

`WorldConfig::initialEntityReserve` 默认 4096、0 合法；`reservedEntitySlots()` 是已预留空间。
`reserveAdditionalEntities(count)` 先准备全部辅助表，再扩展 generation pool；create 与批量 restore/Prefab instantiate
会按需要准备，不因初始预留不足拒绝。扩容保留已有 ID/组件地址，但 `liveEntities()` span 与 typed view 在 reserve/create
尝试后就必须重取，包括部分辅助表已增长而后续 OOM 的失败；typed view 仍不得跨其它 mutation/move 使用。

`Marker2D` 是无 payload 的 authored 身份组件，不借用 game-defined metadata tag，也不拥有渲染或资源状态。
`setMarker2D()`/`clearMarker2D()` 显式添加/移除该标记，`marker2D()` 与 typed query 只读访问它；均遵守
World owner-thread 与 generation 校验。标记随 entity slot 销毁，复用 slot 不继承旧身份。

`SpriteRenderer2D` 只复制 required weak Sprite `AssetHandle`、optional weak normal Texture2D `AssetHandle`
和渲染语义字段，不持有 `AssetLease`/Cooked payload/GPU handle。
`ExtractRenderSceneParams::spriteBindingResolver` 是 allocation-free 的 borrowed function-pointer
view，仅在一次 extraction 调用内有效；它接收当前 `FrameResourceSink`，visible sprite 必须由它按 Store
owner/generation、Sprite kind 与 binding 状态解析并 intern 为 packet-local base texture ref。非空 normal
handle 由 `normalTextureBindingResolver` 独立按 Texture2D kind 解析；缺 resolver、stale/wrong-kind/unbound
handle 或空 ref 都在 `addSprite2D()` 前返回 `SceneErrorCode::UnresolvedSprite`，不发布半个 item。hidden
sprite 不解析任一 handle。Scene 不保存 resolver、sink、ref 或任何 Asset owner。

`MeshRenderer3D` 只复制 weak mesh/material `AssetHandle` 与渲染语义字段；`Mesh3DAlphaMode` 只接受
`Opaque`/`Blend`，Runtime 不根据 baseColor alpha 或纹理内容推断 pass。extract params 分别提供
`mesh3DBindingResolver` 和 `material3DBindingResolver`，只在本次 extraction 调用有效；visible mesh 必须
由两者按当前 Store owner/generation、预期 StaticMesh/Material kind 与 binding 状态 intern 为非空
packet-local ref。任一 resolver/handle/binding 无效返回 `UnresolvedMesh`；mesh 解析失败时不调用 material
resolver，hidden mesh 不解析。`PrefabMeshBinding` 只完成 AssetId→Handle，不保存或分配 Render key。

`SkinnedMeshRenderer3D` 同样只复制 weak SkinnedMesh/Material handle、显式 alpha mode 与渲染语义字段，并与同一 Entity 上的
`MeshRenderer3D` 互斥；成功设置任一 renderer 会清除另一种，非法 setter 保留原组件。visible skinned mesh
通过独立 `skinnedMesh3DBindingResolver` 解析 geometry，并通过 phase-local `SkinnedPose3DProvider` 按 Entity
取得 CPU palette；缺 resolver、wrong-kind/stale/unbound handle、空/非有限/非 mat4 对齐 palette 都 fail closed，
hidden component 不调用任何 resolver/provider。Scene 同步把 palette 交给 writer 后不保留 provider/span。

`Animator3D::Create(mesh, clip, resource)` 复制 borrowed SkinnedMesh/AnimationClip3D wire view，要求 joint count
精确匹配，并一次性建立 PMR storage；`update()` 在 owner thread 无分配地评估 bind pose、LINEAR/STEP tracks、
hierarchy global pose 与 `globalPose * inverseBind` skinning matrices。Once/Loop/PingPong、play/pause/restart/stop、
finite playback speed 均为显式状态；`setClip()` 事务替换同 skeleton joint count 的 clip，失败保留旧 clip/pose。

`captureWorld2DSnapshotBytes()` 将 owner-thread World 的节点名称、LocalTransform 与受支持的2D组件（含
Marker 身份、SpriteAnimation 绑定、physics 与 resource 数据）写入唯一现行 schema-v9 snapshot（512-byte named
entity record，完整相机 basis）；调用方 callback 提供稳定 entity ID，并把 Sprite/normal Texture/custom Shader weak handle 映射为
稳定 `AssetId`。shader uniform 值由 `Asset::ShaderBindingRegistry` 的 binding 拥有，不进入字节流。capture 按 hierarchy depth、stable ID 确定性排序，拒绝重复/零 ID、损坏层级和任何3D组件，
不会静默丢字段。无 payload 的实体按 `Marker2D` 标记保存为 Marker2D 或 Node2D；标记与其他 payload-bearing
组件并存时返回 `InvalidComponent`，不静默改型。`instantiateWorld2DSnapshot()` 在修改目标 World 前按批次预留存储、校验
全部组件与 AssetId→weak handle 解析，再创建实体并恢复 Marker 标记；失败销毁本次创建的完整集合并保留既有实体。
Runtime `EntityId`/generation、AssetHandle、Lease、Render
ref/key 都不持久化。gameplay blob 由 game-owned schema/version/bytes 携带，Runtime 不解释。旧 snapshot
schema 直接拒绝，不保留运行时兼容分支。详见 [World2D 序列化](world2d-serialization.md)。

`Gameplay2D::Scene2DRuntime`（始终随 `Tina::GameSDK` 提供；物理桥仅在 `TINA_BUILD_PHYSICS2D=ON` 时进入公开面）实例化 authored 的
`TileMap2D`/`FxEmitter2D`/`NavigationRegion2D`/`AudioPlayer2D` 节点，并持有它们的 lease 与每帧顺序。
`Scene::ResourceBinding2D` 因此保持纯数据、`tina_scene` 继续不链接 Asset/Audio。

四类节点、voice tracking、每图 layer 的额外数量上限已删除；build 先统计 authored 节点数并预留 side tables，
再构造嵌套 owner。`initialTileSpriteReserve` 仅是 scratch 提示；TileMapStream 驻留与底层 Physics/Audio 预算不变。

节点位置来自 authored `WorldTransform`（`build()` 前须跑 `updateWorldTransforms()`）。TileMap 节点绑定整张
地图并驱动其**全部 tile layer**——不可见层仍 stream 供碰撞/寻路查询，但只有 `visible` 层 emit sprite。
`active == false` 的节点保留 lease 但既不参与每帧也**不可达**：`navigationGrid()`/`fxInstance()` 返回
null，`playAudio()` 返回 `InvalidArgument`。状态由 `state()` 查询：Empty/Ready/Stopping。
`shutdown()` 每次至多 pump 一次，Stop 拒绝/reader 未终态时保留 voice/Lease/borrow 并返回错误或
`SceneErrorCode::RetirementPending`；Stopping 拒绝帧更新和播放。确认终态才放 lease（`AudioPcmClipView` 非拥有），
且成功 shutdown 必须早于 `AssetSystem`/`AudioEngine`/`PhysicsWorld2D` 销毁；未成功退休就析构会 fail-stop。
`trackedVoiceCount()` 是未确认完成的 tracking 数，不是配置容量。

`build()` 可选接收 `PhysicsWorld2D*`；给定时 runtime 拥有 `Scene2DPhysicsBridge`，
`fixedUpdatePhysics(world)` 在内部固定 `step → applyTo → updateWorldTransforms`（每次一个 step，
accumulator 仍归帧循环所有者），未给定时返回 `Unsupported` 而非静默空转。`tileMap()`/`tileLayers()`
暴露 resident 地图与 authored 层序，供 `TileMapGridCollision`/`TileMapPhysicsSync2D`/`TileChunkDirtyCache`
与 cell picking 借用；**`Scene2DRuntime` 因此不可移动**（move 已删除），且借用方必须在 `shutdown()` 前拆除。

详见 [physics.md](physics.md#scene-运行时所有者) 与
[ADR 0031](adr/0031-scene-2d-runtime-ownership.md)（Proposed）。

`World2DSceneIndex` 把 authored 身份关联到实例化后的 entity，这是把游戏逻辑挂到「不是代码建的场景」上的
最小充分条件。它提供 `entityForStableId()`、`entityForName()`、`stableIdForEntity()` 与 `nameForEntity()`；
名称按 authored bytes **精确**匹配，不折叠大小写也不 trim，因为 Editor 视其为不透明 UTF-8，折叠会凭空
造出冲突。Editor 允许重名，因此 `entityForName()` 返回 stable ID 最小者，`entityCountForName()` 暴露
歧义。index 仍自行拥有名称副本，以便它在不借用 World 的情况下提供稳定 authored lookup；instantiate 同时把
名称复制到 World runtime metadata，capture 则读取该 runtime name。tag/layer/group 是 runtime-only，不进入
World2D wire。

index 是**一次 instantiate 的快照**，不是 live view：它不持 `World` 引用、不观察销毁。这是安全的，因为
`EntityId` 是 generation handle，过期 id 会被 `World` 拒绝而不会别名到复用的 slot。
`loadWorld2DSceneFromFile()` 顺带构建它，所以常规路径无需自己重建映射。

`loadWorld2DSceneFromFile(world, utf8Path, assets)` 把 read + `parseWorld2DSnapshot()` +
`instantiateWorld2DSnapshot()` 组合成一次调用，是 shipped game 读取 Editor 所存 `.tworld` 的入口。它不新增
wire format，也不放宽任何 schema 校验：AssetId 仍全部经 resolver 解析，未解析即 fail closed，任何失败都保持目标
World 原样，不会半填充。返回 `World2DSceneLoadResult`（binding 表 + gameplay schema/version/bytes）；gameplay bytes
是拷贝而非借用，因为 parsed view 借的是该调用自己拥有并随即释放的缓冲区。

`DirectionalLight3D` 保存 linear color、非负 intensity 与 active 标志；Entity 的 world local `+Z` 指向
光源。extraction 按稳定 Entity identity 收集最多4个 active light，把 world direction、color×intensity 与
`ExtractRenderSceneParams::ambientLightScale` 写入当前帧 RenderScene lighting snapshot。超容量显式返回
`TooManyActiveDirectionalLights`，不做静默裁剪；Scene 不持有 device lighting 状态。

`PointLight3D` 保存 linear color、非负 intensity、正 world-space `influenceRadiusMeters`、optional
`PointLightShadow3D` 与 active 标志；
Entity world position 是光源中心，transform scale 不缩放半径。extraction 先校验全部 active component，
在有效 PerspectiveCamera3D 与非0 surface 上做 influence sphere-vs-perspective-frustum culling，再按稳定 Entity
identity 收集最多8个 camera-affecting light。第9个显式返回 `TooManyActivePointLights3D`；无相机或0x0
surface 时保留未裁剪容量契约。position、radius 与 color×intensity 深拷贝进当前帧 Mesh3D lighting snapshot。
shadow 的 `nearPlaneMeters` 必须正且小于 influence radius，depth/normal bias 必须 finite、非负且在公开
上限内；culling 与稳定排序后以 `pointLightIndex` 关联灯槽。每帧最多一个 camera-affecting point shadow，
第二个配置显式返回 `TooManyActivePointLightShadows`，不会发布部分 snapshot。

`SpotLight3D` 保存 linear color、非负 intensity、正 world-space `influenceRadiusMeters`、满足
`0 <= inner < outer < 90` 的 cone half-angle 与 active 标志；Entity world position 是光源中心，world local
`-Z` 是出光方向，transform scale 不缩放半径。extraction 先校验全部 active component，再复用 influence
sphere-vs-perspective-frustum culling，并在容量检查前剔除。每帧最多8个 camera-affecting spot light，
第9个返回 `TooManyActiveSpotLights3D`；无相机或0x0 surface 时保留未裁剪容量契约。position、radius、
normalized direction、inner/outer cosine 与 color×intensity 深拷贝进同一 Mesh3D lighting snapshot。

`PointLight2D` 保存 linear color、非负 intensity、正 world-space `radiusMeters`、finite
`sourceRadiusMeters` 与 active 标志；`0 <= sourceRadiusMeters <= radiusMeters`，默认0精确保留 point-source
硬阴影，正值只控制 penumbra。Entity 的 world position 是光源中心，transform scale 不缩放两个半径。
extraction 先校验全部 active light，再在非0 surface
上按 resolved、pixel-snapped Camera2D 做旋转相机空间的精确 circle-vs-rectangle culling，按稳定 Entity
identity 收集最多8个 camera-affecting light，把 world position、radius、color×intensity 与
`ExtractRenderSceneParams::ambientLight2DScale` 写入 Sprite2D frame snapshot。第9盏 camera-affecting light
返回 `TooManyActivePointLights2D`，不做 top-K；无 active Camera2D 或0x0 surface 时不裁剪并对全部 active
light 保留同一上限。未声明组件保留既有 unlit path，全部 inactive 则发布 ambient-only snapshot。
`ShadowOccluder2D` 保存一条非退化 local-space 线段与 active 标志。extraction 对端点应用已发布 transform
的 XY scale、rotation、position，按稳定 Entity identity 收集最多32条 world-space segment；超容量返回
`TooManyActiveShadowOccluders2D`，非法/投影退化结果返回 `InvalidComponent`。Occluder 不做 camera culling，
因为视口外 segment 仍可能遮挡边界光线。source radius 为0时，相交 segment 清零对应点光贡献；正值时
按 receiver→light 深度把 segment 投影到 finite source 区间并连续缩放可见度，多段使用固定成本乘法透射近似。
不改变 ambient、premultiplied alpha 或 Sprite 排序；没有 PointLight2D 时不单独发布 occluder snapshot。

`ParticleSystem2D` 与 `Trail2D` 是独立 Scene owners，不属于 World/ECS，也不依赖完整 AssetSystem 或
bgfx。二者复制 copyable weak Sprite `AssetHandle`，不持有 `AssetLease`、Cooked payload、GPU owner 或
resolver；在 `Create()` 中通过调用方 PMR resource 建立固定容量 storage，成功的 emit/append、update、
extract 不增长 storage。它们直接复用调用方 phase-local `RenderSceneWriter` 提交 backend-neutral Sprite2D。

`ParticleBurst2D::sprite` 在 `emitBurst()` 时复制到每个粒子，空 handle 属于 `InvalidComponent`；
`Trail2DConfig::sprite` 在 `Create()` 时校验，空 handle 同样失败。两种显式
`extract(writer, frameResources, resolver)` 只在本次调用借用共享 `AssetFrameResourceResolver` 与 sink；缺
resolver 或 handle 被解析为空 ref 统一返回
`SceneErrorCode::UnresolvedSprite`。stale/cross-store/wrong-kind/unbound 的识别由 resolver/registry 负责。
空 system 不解析也不要求相机；非空 system 要求 writer 已发布 Camera2D。Trail 每次非空 extract 解析一次，
Particle 仅对同次 extract 的连续同 handle 复用结果，跨 extract 重新解析。burst/config 的 elevation 参与投影和深度。

`ParticleSystem2DConfig::randomSeed` 对所有值（包括0）都是固定确定 seed。`emitBurst()` 的 validation、
容量与稳定 key preflight 失败不改变 RNG、next key 或 live set；成功 key 单调分配且过期/clear 后不
复用。`update()` 先检查全部 next age 和 survivor position，失败时所有粒子不变；extract 按 normalized
age 插值 size/color。

`Trail2D::appendPoint()` 的第一点建立 anchor，之后每点生成一段；`breakTrail()` 使下一点建立新 anchor。
segment 各自从创建时计算 lifetime/age，width 按 normalized age 在 start/end width 间线性插值。
非法 geometry、容量或 key exhaustion 不修改 anchor/segments/next key；update 对所有 age 先 preflight，
成功后才推进和移除过期段。稳定 segment key 单调且不复用。append 缓存单位宽度 quad，extract 只缩放宽度轴并投影。

`createFx2DFromAsset(desc, resolvedSprite, worldOrigin, resource)` 先校验完整 `Fx2DPayloadDesc`、非空 weak Sprite handle 与有限 origin，
再在同一 PMR 上创建 `ParticleSystem2D`、初始 `ParticleBurst2D` 与 `Trail2D`。任一 owner 创建失败都不返回
半份 instance；worldOrigin 的 XY 组合 payload offset，Z 传给 burst/trail elevation。
factory 不取得 AssetLease，也不自动发射 burst，调用方决定何时调用 `emitBurst()`。

`CameraFollow2D::Create()` 创建 allocation-free owner-thread controller。`fixedUpdate()` 先完整验证 target、
positive viewport half extents、可选 world bounds 与 positive fixed delta，再按 dead zone 和可选最大速度计算
next center，最后按 viewport clamp world；viewport 大于 world 时按轴居中。失败不改变 previous/current center，
`snapTo()` 原子重置两份 snapshot，`interpolatedCenter([0,1])` 只产生 presentation 值，不修改 `Camera2D`
projection component 或 `World`。

当前没有公开 SceneManager、ECS registry 或 Runtime-owned World capability。EnTT 不在公开面，也未被当前
Scene target 使用。

## Network

`IpAddress` 是数值地址，`parse()` 只接受 IPv4 dotted-quad 与 RFC 4291 IPv6 literal
（含 `::` 压缩与尾部嵌入 V4）。刻意拒绝带前导零的 octet（`010` 的八进制/十进制歧义
是真实的地址伪造手法）、方括号形式（`[::1]` 属 URI authority 语法）、主机名、带端口
后缀与带 scheme 的输入 —— 任何需要 resolver 的输入一律 fail closed。`format()` 输出
canonical 形式，IPv6 按 RFC 5952 小写并压缩最长零组段（并列取最左，单组不压缩），
缓冲区不足返回 0 而非截断。`NetworkEndpoint` 是地址 + 端口，端口在公开接口一律
host byte order。

`UdpSocket::Create()` 捕获 owner 线程，并按 `receiveQueueCapacity ×
maximumDatagramBytes` 一次性分配接收存储；`send()`/`receive()` 之后不再增长。所有
方法从非 owner 线程调用返回 `WrongOwnerThread`。socket 不持有线程也不提供回调：
`receive()` 排空内核已缓冲的 datagram 并按到达顺序返回，返回的 span 与其中 payload
借用 socket 存储，只在下一次 `receive()` 前有效。

`send()` 成功只表示已交给 OS，不表示送达；`WouldBlock` 是瞬态的（发送缓冲区满），
应在后续帧重试而非当作错误。空 payload、超过 `maximumDatagramBytes`、端口 0、
无地址、以及与 socket 绑定 family 不同的目标均 fail closed。`receive()` 在排空中途
遇到硬失败仍返回已收集的 datagram，只有一个都没收到时才返回错误。

恰好等于 `maximumDatagramBytes` 的 payload 可完整收发 —— 接收 slot 比声明上限多留
一字节，使 POSIX `recvfrom` 的静默截断可被检测；真正超限的 datagram 被丢弃并计入
`totalOversizedDatagramCount`，绝不截断后当完整数据交出。`totalDiscardedDatagramCount`
与 `totalReceivedDatagramCount` 不相交，且**队列满不计入丢弃** —— 超出容量的 datagram
留在内核缓冲区等下一次 `receive()`，是延迟而非丢失。单次 `receive()` 的 syscall 次数
另有上限，因为被丢弃的 datagram 不占 slot。

`IByteStream` 是传输中立的字节流接缝：`TcpConnection` 与 `TlsConnection` 都实现它，而
`HttpRequest`/`WebSocket` 只认这个接口。因此 `http`/`https` 与 `ws`/`wss` **不是两份
实现**，差别只是构造时递进哪个流；也因此 `Tina::Network` 不依赖可选的 TLS 适配器 ——
反向依赖会让可选模块变成必需。协议**借用**流、从不拥有，所以"用了哪个传输、有没有做
证书校验"留在调用点可见，而不是藏在 scheme 字符串后面。

`TcpConnection::send()` 只入队，字节在后续 `pump()` 离开；**部分写是 TCP 的正常行为**，
未发完的尾部保留到下次。`shutdownSend()` 会丢弃排队字节，所以 `send()` 紧接
`shutdownSend()` 读起来像"发这个然后收尾"，实际会把它丢掉。`recv` 返回 0 是有序的
end-of-stream，产出 `PeerClosed` 且已缓冲字节仍可读，不是失败。

`TcpListener::pump()` 接受 OS 已排队的连接；`connectionCapacity` 限制**已接受未领取**
的数量，超出的留在 OS backlog 等下次 pump，是延迟而非丢弃。`acceptNext()` 交出的
`TcpConnection` 与拨出去的是同一类型。

`HttpRequest` 一个对象一个请求，不是可复用 client：排队、取消与队头阻塞的策略由调用方
决定更合适。响应同时带 `Content-Length` 与 `Transfer-Encoding`、header 冒号前有空格
都直接拒绝（请求走私面）；body 短于声明长度是 `HttpIncompleteResponse` 而非"短成功"。
204/304/1xx 与任何 HEAD 响应一律视为无 body，不管 framing 头怎么说。stall 上限按 pump
次数而非毫秒计，因为这个类型不持有时钟。

`WebSocket` 客户端帧**强制掩码且每帧换掩码**：服务端遇到未掩码的客户端帧必须断开，
复用掩码会跨帧泄漏明文结构。保留位、未知 opcode、被分片的控制帧、无消息进行中的
continuation 全部 fail closed。未消费的消息**阻塞下一条**而非被覆盖。
`webSocketAcceptToken()` 是公开的，因为写服务端只需要这一个值；SHA-1 本身保持私有。

`DnsResolver` 是模块内唯一使用 worker 的部分（`getaddrinfo` 阻塞且无可移植非阻塞
版本），需要一个至少有一个 IO worker 的 `ITaskSystem`。数值 literal 也走同一路径，故
调用方可统一传名字或地址。**取消不能打断 `getaddrinfo`**，所以取消的 slot 标记为
abandoned、直到 worker 返回才回收；已解析的查询持有 slot 直到 `release()`，使答案不会
在被读取前被覆盖，generation 让 stale 句柄读到 `Cancelled` 而非别人的地址。

`TlsConnection` 留空 `trustAnchorsPem` 即用平台信任库（进程内只读一次并缓存），提供
锚点则**替换**而非追加。跳过校验需要两个独立 opt-in 且 Release 构建直接拒绝。
`tlsTrustStoreInfo()` 可在任何连接前调用。注意本实现提取扁平锚点交 mbedTLS 判定，
**不把裁决交给 OS**，故 distrust 记录/EKU/CTL/吊销未被查询 —— 与 Godot、UE5（非
Apple）、Unity 同一限制。

详见 [网络](network.md) 与 [ADR 0033](adr/0033-network-module-boundaries.md)。

## Navigation2D

`NavigationGrid2DData::Create()` 按唯一 `NavigationGrid2DContract` 校验精确 row-major cell flags/traversal costs 与正 finite
cell size；每格 multiplier 必须在 `[1,16]`，非法尺寸、数组长度、multiplier 或保留 flag 直接失败。数据深拷贝到
调用方的稳定 PMR owner，并保存全局最小 multiplier。`NavigationGrid2D::Create()` 建立可增长的
`NavigationBlockerId` generation pool 与每格 u32 引用计数；`initialBlockerReserve` 为初始提示，
`reservedBlockerSlots()` 为实际预留，`reserveAdditionalBlockers()` 支持批量预留且不推进 revision。
`addBlocker()`、`updateBlocker()`、`removeBlocker()` 对 OOM、真实范围、越界、stale 和 wrong-owner 失败保持已发布状态；重叠 blocker 不会互相误清除，真实
mutation 推进 `revision()`。

`NavigationPathfinder2D::Create(NavigationPathfinder2DConfig, memory_resource&)` 一次性分配
records/open-set/path storage；容量在 config 的 `cellCapacity` 字段（默认 0）。四向/对角 A* 的
cardinal/diagonal 进入成本为 `10/14 × destination multiplier`；Disabled 使用 Manhattan，启用对角使用
octile，两者乘 grid 最小 multiplier 保持 admissible，并按 `f`、heuristic、row-major index 确定性决胜。
对角策略可严格要求相邻正交格均畅通，或显式允许切角。`findPath()` 同步完成查询；
`begin()/advance(expansionBudget)` 提供调用方编排的分步查询，`cancel()` 产生吸收态 `Cancelled`。blocked
endpoint 或 open set 耗尽返回 `Unreachable`；Pending 期间 Grid 地址或 revision 变化返回 `Invalidated`。
越界 cell、零 budget 和未开始 query 是 `Core::Result` error。`path()` 只借用到下一次
`begin()/reset()` 或 Pathfinder 析构。

Grid/Data 的 `worldToCell(Math::Vec2)` 与 `cellCenter(cell)` 返回 optional，单位米、世界边界半开；
越界、非有限值和不能往返表示的中心不会被截断为有效坐标。Navigation2D 因此 PUBLIC 依赖 Math。
`NavigationPathSmoother2D` 提供定容、严格墙角和默认连续地形成本不增加的 string pulling；
`NavigationPathFollower2D` 用实际位置与 delta 输出限速且不越过当前 waypoint 的 velocity，容差只用于终点。
`NavigationAgent2D` 组合分步 A*、平滑和跟随，保留精确世界目标；revision 变化默认重规划，错误 Grid 地址
产生 Invalidated。不取得 Scene/Physics 所有权，不等于带半径避障/crowd。

`NavigationFlowField2D` 的 `begin/advance/build/cancel` 从目标反向 Dijkstra，一份场服务多个追逐者。
反向松弛仍按正向目标格计费，与 A* 成本一致。仅 Ready 可 `sample(grid, cell)`；返回
可达性/cost/下一 cell/中心方向，并检查地址与 revision、拒绝过期或半份场。完整状态、借用和复杂度
见 [2D 导航](navigation2d.md)。

`Asset::buildTileMapNavigation2DData()` 是 TileMap 转换桥：solid tile layer 中 `MaterialSolid` cell 进入 base
blocked flags；可选 exact full-material-flags rule 写入 traversal multiplier；可选 object layer 只栅格化
property 精确匹配的 visible Rectangle。引用的 TileMapChunk 必须
已驻留，任何 layer/chunk/object/schema 错误都不返回半份数据。

独立 `AssetKind::NavigationGrid2D` 当前 schema v1 使用32-byte little-endian header，随后保存精确 row-major
cell flags 与 traversal costs，且没有 Cooked dependency。`Asset::parseNavigationGrid2DFromCooked()` 同时校验
kind/version/dependency contract；`loadNavigationGrid2DDataFromCooked()` 再把 borrowed payload 深拷贝为调用方 PMR
上的 immutable data。产品 State 持有 Grid/Pathfinder，Scene、Runtime、Render 和 Physics2D 不隐式取得所有权。详见
[2D 导航](navigation2d.md)。

`AssetKind::Prefab2D` type version 1 的 payload 是一份 current-schema World2D snapshot：单根、空 gameplay、禁止
嵌套 `PrefabInstance2D`。World2D 场景用 `World2DNodeKind::PrefabInstance2D` 引用它；`instantiateWorld2DSnapshot`
展开为运行时子实体，capture 不写出这些子孙。详见 [ADR 0068](adr/0068-prefab2d-catalog-instances.md)。

`AssetKind::Fx2D` 当前 schema v3 是固定268-byte little-endian payload，并要求恰好一个
`Required Sprite` dependency。payload 保存 ParticleSystem capacity/seed/stable-key、initial burst 全部范围与
八通道浮点颜色变换/排序，以及 Trail capacity/lifetime/width/stable-key/UV/颜色变换/排序；reserved 字段必须为零。
`Asset::parseFx2DFromCooked()` 对账 payload Sprite AssetId 与 dependency，`Scene::createFx2DFromAsset()` 消费
已解析 desc 与调用方提供的 weak Sprite handle。

## Editor

编辑器整树位于 `editor/`（不在 `src/` 下），由 `TINA_BUILD_EDITOR` 控制，且**不安装进 SDK 包** ——
`find_package(Tina)` 之后没有 `Tina::Editor`。它需要引擎私有头（`core/io/PathUtil.hpp`），
只能在引擎源码树内构建，不能作为独立工程消费已安装的 SDK。详见 [ADR 0041](adr/0041-editor-module-boundaries.md)。

`Tina::Editor` 是不依赖 UI/Runtime/Scene/backend 的工具侧 document target；`Tina::EditorApp` 是独立桌面组合 target，
负责 2D/3D 独立 workspace session、retained UI、Runtime preview 与 GPU viewport，不把这些依赖反向带入 document 层。
每个 session 的 path、loaded flag、saved baseline 与 dirty 状态由 EditorApp 私有持有，不扩展 document 公共 ABI。

`ProjectAssetBrowserModel::Create()` 复制 Catalog-derived descriptor、按 `AssetId` 确定性排序并拒绝重复/超容量输入；
每个 owned descriptor 保存由 `AssetKind + AssetId` 派生的 canonical relative cooked path，以及完整、按 AssetId 排序的
dependency records，并校验 count、目标、kind、flags 与重复边。`inspectorSnapshot(assetId)` 因而可按 active Inspector
tab 的稳定 `AssetId` 取得 owning metadata，不依赖浏览器当前 filter/selection。All/2D/3D/Media filter 重建稳定索引，
owned descriptor view 只在 model 析构时失效。`EditorDocumentTabs::Create()`
创建固定容量 move-only tab owner，以 `(EditorDocumentKind, AssetId)` 去重 open，失败保持 tab 列表和 active selection；
pinned tab 不可关闭，dirty tab 必须显式 `discardDirty=true`。这两个公共模型只表达工具状态，不拥有 Runtime/Scene/UI。
EditorApp 已接入 Catalog browser、资源 Inspector 和 workspace tab 路由；每个 tab 独立拥有 authoring document/history、
session 与 canonical saved baseline，同 key 重新打开只激活既有状态。Save/Save As 按 active document kind 分派；
dirty-close modal 提供 Save/Save As、Discard、Cancel；Catalog Refresh 在下一帧 packet 前复用
`AssetSystem::reloadCatalog()` 的 Sprite/Mesh participant transaction。以上编排留在 `Tina::EditorApp` 私有层，
不扩大 document 公共 ABI。

`SpriteAnimationAuthoringDocument::setFrameEvents()` 以一次 revision 替换一帧的 marker 集，沿用 payload 的每帧64/
单 clip 16384上限与稳定 offset 排序。EditorApp Timeline 显示选中帧 marker，并以 Prev/Next、Add/Apply/Remove
把十六进制或标识符 tag、decimal/percent offset 转成该 API；失败保持 document/history/selection 不变。

`Navigation2DAuthoringDocument::bakeFromTileMap()` 从 resident TileMap 构建 canonical payload/Cooked bytes，并记录
source TileMap revision；`stageCatalog()` 只在已有成功 bake 时返回包含全部 baseline object 与新 Navigation asset
的 fresh stage。`Fx2DAuthoringDocument` 提供 canonical payload `replace()` 与 bounded Undo/Redo。EditorApp 从 Catalog 双击打开 Fx2D document tab，Inspector 按 emitter/particle/trail 分组编辑，提交时机为失去焦点或 Enter；2D viewport overlay 用 `createFx2DFromAsset()` 从当前 payload 重建 preview。这不是 node graph。

EditorApp 私有 `EditorFileDialog` 在 Windows 用 `IFileSaveDialog`，在 Linux 用 `zenity` 并在 helper 缺失时回退
`kdialog`；两者都为 World2D `.tworld`、World3D `.tprefab`、SpriteAnimation `.tasset` 与 Fx2D `.tasset` 选择文件，也为子树模板选择 `.tworld` / `.tprefab`，并为 TileMap/Project
选择目录。native/COM/POSIX 类型不进入公共头，Linux argv 不经过 shell 且 child 始终有界回收。Cancel 是成功的 no-op，
保留 session path、baseline、dirty、tab 与 selection。其他未支持平台返回结构化 `CoreErrorCode::Unsupported`，
EditorApp 回退到 Toolbar/dirty-close TextEdit 中的 strict UTF-8 路径。

`EditorProjectWorkspace::Create(desc, config)` 建立 owning、move-only 的 canonical project/source/Cooked Catalog root
模型。三个 root 必须是有界 strict UTF-8 absolute path；Source 与 Catalog 必须严格位于 project root 内且互不相同、
互不嵌套。该 API 只做 lexical validation，因此后续文件操作仍须验证 final physical containment。
`CreateNewEditorProject(request)` 创建或采用既有空 project root，并创建默认 `Source`/`Catalog`（或调用方给定的两个
single-component 目录）；它拒绝非物理目录和 symlink/junction/reparse point，重新验证 root identity/final containment，
失败只删除 identity 仍匹配且确由本次事务创建的目录。成功结果不暴露 `std::filesystem` 或 native 类型。
该公共 API 本身不发布 Catalog。EditorApp 的 Project `New` command 在受支持的 desktop folder picker 成功后组合该 API、
`AssetFormat::writeCookedManifestBytes()` 与 `Asset::publishCatalogPackage()`：发布零 entry current-schema manifest 后再用
`openCatalogPackage()` typed-validate。Project `Open` 私有组合验证选中 root 的物理 `Source/`/`Catalog/` 目录、reparse
边界与 final containment。New/Open 都只在命令阶段排队 workspace；下一安全帧先拒绝仍有 dirty 的 Catalog document，
再调用 `AssetSystem::reloadCatalog()` 的 Sprite/Mesh/Shader participant transaction。Browser 必须从成功 reload 后的
`AssetSystem::catalog()` snapshot 构建，不能独立重开磁盘路径形成第二份事实；成功切换还会失效干净的动态 Catalog tab、
重新打开固定 TileMap/Animation document 并重建 2D/3D/Animation preview。active root/workspace 与 project-switch 计数只在
完整 preview 成功后发布。commit 前失败继续使用旧 Catalog。已发布后可恢复的 Browser、文档与预览错误复用当前快照重试。

Editor source import 同样留在 `Tina::EditorApp` 私有组合层，不扩大 document ABI。launch option parser 消费 absolute
strict UTF-8 `--project-root`、可重复混合 `--import-recipe` / `--import-gltf` / `--import-texture` /
`--import-audio` / `--import-audio-stream` 和 `--import-on-start`，以一个有序 owning
集合表达完整 intended units。`--import-audio` 为 MemoryPcm，`--import-audio-stream` 为 EncodedStream。`EditorSourceImportService` 执行后台导入，
并以原来源快照为基准，将已保存的 Prefab2D 和 NavigationGrid2D 差异合入新候选，拒绝对象或依赖冲突。Ready stage 由 owner thread
携带 Sprite/Mesh/Shader participants 在安全帧 reload。dirty Catalog document 和 `CatalogReloadBusy` 均保留 Ready stage，live 切换前可取消。
新来源阶段的 state 只绑定来源包，独立编辑包由同一阶段内的 `authoring-catalog.path` 选择。原子替换
`source-import/active-catalog.path` 一次发布两者，已导入项目没有全局编辑指针回退。磁盘待发布时保留 Ready，Retry 只重试落盘。
外部媒体项目副本在 Ready 和落盘重试时分帧复核，候选包与状态文件按文件身份、大小和修改时间复核。
项目锁 `import.lock`、恢复日志 `pending-import`、候选归属记录 `pending-owner`、临时项目复制任务和诊断计数均属于 EditorApp 私有实现。
Project reopen 验证 pointer、stage state、Catalog revision/output binding 与 physical containment 后恢复完整 intended units。
有中断日志时还需在锁内核对两份有效指针和候选归属，依据磁盘选择保留新快照或恢复旧文件名。Editor file dialog 仍是 EditorApp 私有
adapter：Windows 调用系统 dialog，Linux 使用 `zenity` 并在缺失时回退 `kdialog`，通过 argv 直传且回收 helper 子进程。
Linux 定向编译和真实 helper 产品门禁完成前，`2D-EDITOR` 仍保持 InProgress。

`EditorSceneOperations` 暴露单一 Node authoring 契约：`world2DNodeTemplateRegistry()` /
`world3DNodeTemplateRegistry()` 是 Create Node、Hierarchy Kind 与 Inspector 的共享类型词表；`addWorld2DNode()` /
`addWorld3DNode()` 以一次 canonical revision 创建完整类型节点，duplicate/reparent/reorder/delete 只操作 Node hierarchy。
`addWorld2DNode()` 可附带 `World2DNodePlacement`，让编辑器把 Viewport drop 的世界坐标写入同一次创建 revision，避免
“先创建节点、再补一次位置”的平行历史。
`copyWorld2DNodeSubtree` / `pasteWorld2DNodeSubtree`（及 3D 对应 API）复制 parent-first 子树并在粘贴时重派生 stable ID。
`makeWorld2DPrefab2DPayload` 把该子树校验为 Prefab2D payload（单根、空 gameplay、禁止嵌套 PrefabInstance2D，根 transform 归 identity）。`replaceWorld2DSubtreeWithPrefabInstance` 用一个 PrefabInstance2D 替换该子树并保留根 stable ID/parent/name/transform。3D 子树文件模板 API 仍读写 Prefab payload。
旧的空 Entity/Node 包装方法与 Add/Remove Component API 不保留。World2D optional payload 和 Prefab mesh/material 仍是
current-schema wire 细节；`classifyWorld2DNodeTemplate()` / `classifyWorld3DNodeTemplate()` 只接受精确对应一个受支持
Node kind 的 canonical 形状，任何非规范多 payload 混合都 fail-closed，不提供旧模型兼容路径。

`EditorNodePropertyOperations` 只修改现有 Node kind 固有的 Rendering/Camera/Light/Occlusion/Animation 属性；它不改变
Node kind。optional 输入表示多选 `Mixed` 字段保持各节点原值，成功 batch 最多发布一次 `replace()`，kind mismatch、
非法值和未知 stable ID 保留 document/history，no-op 不发布 revision。

`World2DAuthoringDocument::Create(config)` 创建一个仅含 canonical 空 snapshot 的 move-only owner。配置显式限制
gameplay bytes、history entries 与 history bytes，不再设置独立 entity 数量上限；数量统一由当前 AssetFormat wire 校验。
history entry 至少为 2，因此每次成功编辑至少可撤销一步。
每条 retained revision 可附带最多 64 UTF-8 字节的 in-memory 命令标签：`setPendingHistoryLabel()` 由下一次
成功 `replace`/focused edit/`resetBaseline` 消费；`historyLabelAt(index)` 借用该标签，随下一次 history
mutation 失效。标签不是 wire 的一部分，load/save 仍只读写 canonical bytes。

`replace(desc)` 是 Inspector/gizmo/importer 的可撤销批量事务边界；`loadSnapshot()` 校验并原子建立新的 saved
baseline，成功后清空 undo/redo；`upsertEntity()`、`eraseEntitySubtree()` 与 `setGameplay()` 是同一 revision
机制上的窄操作。候选先经唯一现行
`AssetFormat::writeWorld2DSnapshotBytes()` 或 parser 完整校验，成功后才替换 current 并裁剪 redo；非法 stable ID/
parent、非有限 node payload、旧 schema、wire 数量或 gameplay/history byte 预算失败都保持 current、undo、redo 和 revision
不变。history 到达预算时淘汰最老 revision，不扩展声明容量；若 current + candidate 无法同时容纳则编辑失败。

`snapshotBytes()` 就是 cook/runtime preview，不存在 editor-only wire format；可直接交给
`AssetFormat::parseWorld2DSnapshot()`，随后由 `Scene::instantiateWorld2DSnapshot()` 消费。借用 bytes 在下一次成功
edit/undo/redo 后失效。完整场景、容量和失败契约见 [Editor 2D / 3D](editor-2d.md)。

`World3DAuthoringDocument::Create(config)` 以当前 Prefab v5 创建 move-only canonical owner；没有独立 node 数量配置，提供
`replace()`、`loadPayload()`、`upsertNode()`、`eraseNodeSubtree()` 与相同的 bounded undo/redo 原子性。
`payloadBytes()` 是唯一 3D preview/cook 输入；stable node ID、topological parent index、完整 TRS、Mesh/Material
`AssetId` 与 visibility 都由当前 Prefab writer/parser 验证。EditorApp 的 3D Inspector 编辑完整 TRS XYZ，提交时一次
从 Euler XYZ 生成 normalized quaternion，不清零未编辑的 hierarchy/asset/visibility 字段。

`TileMapAuthoringDocument::Create(desc, config)` 创建一个 move-only current-schema payload-family owner。一个 revision
原子拥有 TileMap/依赖 Tileset identity、canonical root bytes 与所有 canonical non-empty chunk bytes；root/chunk borrowed
view 在下一次成功 edit/load/undo/redo 后失效。`setCells()` / `paintCell()`、layer 增删/重命名/显隐、object upsert/erase
均复用同一 bounded history，空 chunk 自动删除；批量 brush 重复坐标、错误 layer kind、全图 stable ID、schema 或容量失败
不发布半份 root/chunk family。`loadPayloadFamily()` 只打开 root v3 + chunk v1，并强制每个 chunk 使用
`deriveTileMapChunkAssetId(map, layer, x, y)` 的现行稳定 identity；不双读旧 schema。`cookPreview()` 为当前 revision 输出
一个 TileMap artifact 和每个非空 chunk 的 TileMapChunk artifact，dependency contract 与正式 Cooked writer 相同。

`TileMapGameplaySpawnPlan::Build(tileMap, archetypes, config)` 从指定 visible object layer 生成 owning 记录，并暴露
`records()`、`sourceDocumentRevision()` 与 `objectLayerId()`。archetype name 和 game-owned non-zero `u32` ID 必须分别
唯一；hidden object 被忽略，visible object 的 archetype 缺失或未知、重复 binding、记录容量或分配失败都不返回半份
plan。`generateTileMapGameplay()` 在调用 game-owned encoder 完成全部 bytes 后，只用一次
`World2DAuthoringDocument::replace()` 发布 schema/version/blob；encoder、World2D 容量、parse 或 replace 失败保留
document revision 与 undo/redo。Editor 定义生成和事务边界，不定义游戏 ECS component 或运行时 archetype 行为。

`SpriteAnimationAuthoringDocument::Create(desc, config)` 创建一个 move-only SpriteAnimationClip v2 owner。revision
原子拥有 clip `AssetId`、播放模式、帧顺序、逐帧 Sprite `AssetId`/正有限时长/notify events、canonical payload 与排序去重的
required Sprite dependency stream。API 提供 replace、frame insert/append/set/duplicate/erase/move、duration、
Once/Loop/PingPong、bounded Undo/Redo、current-schema `loadCookedAsset()` 与 `cookPreview()`；非法帧、self dependency、
容量、history 或非 v2 Cooked asset 失败均不发布。

`AssetFormat::SpriteAnimationFrameDesc::events` 是**借用 span**，所以 authoring 侧不按值托管它：
`SpriteAnimationAuthoringDesc` 与内部 revision 各自用 `frameEvents[i]` 拥有第 i 帧的事件，并让
`frames[i].events` 只作为指向该存储的视图。新增/删除/移动帧或替换某帧事件后必须调用 `rebindFrameEvents()`
（`setFrameEvents()` 已内置），revision 的拷贝构造同样会重绑，避免 span 指向被销毁的调用方内存。

EditorApp 把该 document 接入独立 Timeline，并在 Asset/Scene 边界解析为 `SpriteAnimator2D`，document target
本身仍不依赖 Scene 或 Runtime。

`loadWorld2DAuthoringDocument(utf8Path, document)` 以当前 World2D schema 的最大 entity wire size 加配置 gameplay byte budget 为读取上限，读取成功后
复用 `loadSnapshot()` 原子建立 baseline；read/schema/gameplay/history 预算失败不改变 current 或 undo/redo。
`saveWorld2DAuthoringDocument(utf8Path, document)` 把当前 `snapshotBytes()` 写入同目录临时文件并原子替换目标，
自动创建父目录。失败返回底层 Core IO error + `saveWorld2DAuthoringDocument=replace` context，不改变 document、
revision/history 或已存在的目标文件；该 API 不引入 editor-only wire format。

`loadWorld3DAuthoringDocument()` / `saveWorld3DAuthoringDocument()` 对 Prefab v5 使用 schema 最大 node wire size 作为读取上限，
提供相同 clean baseline、atomic sibling replace 与失败不变契约，不另配 document 节点数。

`saveSpriteAnimationAuthoringDocument(utf8Path, document, platform)` 把当前 `cookPreview(platform)` 的唯一 canonical
Cooked artifact 原子替换到目标文件。`saveTileMapAuthoringDocument(utf8Root, document, platform)` 按每个
`CookedArtifactPath` 写 current-schema artifact，先发布全部 TileMapChunk、最后发布 TileMap root，并返回 artifact/byte
count。两者都创建父目录，不写 manifest，不维护 editor-only 或旧 schema 格式。

## Asset 与 Cooked

`Tina::AssetTypes` 是 header-only 的最小子集，只发布 `asset/AssetHandle.hpp` 与
`asset/AssetFrameResourceResolver.hpp`。它的存在理由是依赖方向：`Tina::Scene` 的组件只复制弱
`AssetHandle` 并在 extraction 时借用 resolver，不需要 Catalog/AssetSystem，因此链接 `Tina::AssetTypes`
而不是整个 `Tina::Asset`。需要加载、cook 或持有 `AssetLease` 的代码链接 `Tina::Asset`。

`AssetFormat` 定义 versioned manifest/cooked wire format、World2D snapshot 和 Texture2D/StaticMesh/SkinnedMesh/
AnimationClip3D/Material/Prefab/EnvironmentMap/TileMap/TileMapChunk/AudioClip 等 typed payload。Runtime 不解析源
glTF/WAV/image；cgltf/stb_image 与源文件解析只在 Cooker/tool。StaticMesh v3 与 SkinnedMesh v4 使用 P3N3T4UV2 + U32 三角索引。
仅 SkinnedMesh 带每顶点固定 4 influences（joint index/weight 为 U16）和最多 256 joints。AnimationClip3D 当前唯一
schema v2：最多 768 tracks、4096 keys/track、262144 total keys、1048576 value floats、3600 秒，只有 LINEAR/STEP；
额外携带 canonical skeleton signature 与按 `(timeSeconds, eventTag)` 严格排序的最多 4096 个 notify event。v1 直接拒绝。

Prefab 当前唯一 schema 为 v5：304-byte named node payload 包含 Mesh/Material `AssetId`、Camera/Light、可选 Physics3D
和 Animation3D 描述；Cooked dependency 是按 `AssetId` 排序去重的 required 引用集合，mesh dependency 可明确声明
`StaticMesh` 或 `SkinnedMesh`，animation 必须是 `AnimationClip3D`；typed parser 对 payload 与 dependency 完整对账，
不按 dependency 位置恢复 node identity。v4 及更早 schema 直接拒绝。

`Asset::parseSkinnedMeshFromCooked()` 与 `parseAnimationClip3DFromCooked()` 同时校验 Cooked kind、type version 和
payload wire；返回的 span/view 借用 `CookedAssetFile` bytes，caller 必须保活 file。SkinnedMesh 内嵌 skeleton/inverse bind，
但可通过显式 flag 与 required Shader dependency 引用默认 fragment；不能再宣称 mesh 没有 Catalog dependency。
AnimationClip3D 携带 jointCount 和 skeleton signature；`Animator3D::Create()`/`setClip()` 在复制 view 前要求二者与
SkinnedMesh skeleton 精确相等。`update()` 通过固定 128 项 caller-borrowed batch 报告按播放顺序 crossed event，
超出容量以 dropped count 公开，借用 span 到下次成功 update/setClip/restart 或析构失效。

`cookGltfFileToCatalogRequest(gltfUtf8Path, targetPlatform, ids)` 是 `noexcept` Cooker 边界，输入路径必须是 strict UTF-8
without NUL，目标平台必须显式给出且不能为 `Invalid`。它从已打开主文件的有界快照解析 JSON/GLB；relative external buffer/image 先 percent-decode，
拒绝 scheme、rooted path 与 `..`，再打开并以最终 handle/fd 路径验证 authoring-root containment。root 内
symlink/junction 保持可用，逃逸、读取期间身份/size/time 变化或任一 file/count/range/parser/decode/output
预算失败都返回 `Core::Error`，不返回部分 `CatalogCookRequest`。调用方随后仍须经 `cookCatalogPackage` 与
package publication；该 API 不让 Runtime 直接消费 source URI，也不暴露 cgltf/stb/native handle。

`GltfCookIds` 只固定首 mesh/material/prefab；multi-mesh、纹理与动画等其他输出使用统一的 versioned derivation。
Source Import 场景以 canonical root-relative locator 为 seed，并把 `AssetKind`、output ordinal/channel 和完整
locator 纳入派生；因此同一相对工程路径在工程根移动后保持 output ID 稳定，首字符差异、字符转位和长路径不再复现
旧 per-position XOR 构造碰撞。plain `cookGltfFileToCatalogRequest()` 没有 authoring-root 参数，只能使用
lexically-normalized locator，因此需要跨工程根稳定性时应走带 `SourceImportCaptureConfig` 的 API。

默认 AssetId 派生版本为 2。Recipe、glTF、Texture、Audio 的 importer 版本依次为 6、3、2、6。
导入器版本变化使对应 unit 进入 `Reimport`，不静默复用旧 output。role tag 只用于稳定命名空间与 Material texture dependency
排序，不提供数学上的无碰撞保证；重复 output owner 仍会使整个候选 fail closed。

`cookTextureFileToCatalogSourceResult()` 默认把一张 PNG/JPEG 转为 RGBA8 Texture2D。`TextureImportSettings` 由
`SourceImportPipelineUnit::texture` 传给 probe 和 cook，控制颜色空间、过滤、寻址、mip、压缩和网格。大于一格的网格要求
关闭 mip 并整除图片，生成一张纹理和每格一个 Sprite。主纹理身份不随设置变化。格子身份由主纹理与坐标派生。
`SourceImportPipelineRequest` 和 `SourceImportCaptureConfig` 可传入工具管理的已有目录 `derivedCacheRootUtf8`，
该视图只借用到同步调用结束，空路径关闭缓存。公共结构布局变化，工具和使用方需要一同重编。
安装版工具通过可重复的 `tina_assetc --texture <path> --source-root <root>` 暴露同一 MediaCook 路径，
可与 `--recipe`/`--gltf` 组成一批；`--source-root` 是必需项，以保证默认 AssetId 的可重现性。
紧跟单次 `--texture` 可指定 `--texture-filter point|linear|anisotropic`、`--texture-wrap clamp|repeat|mirror`（双轴）、
`--texture-mips on|off`、`--texture-color-space srgb|linear`、`--texture-compression rgba8|bc3|auto`
和 `--texture-grid <columns>x<rows>`。
`anisotropic` 同时设置缩小和放大过滤，具体各向异性级别由渲染后端和设备决定。启用 mip 时使用线性层间过滤。
各纹理单独解析选项，默认过滤为 `linear`，默认压缩设置为 `rgba8`。`auto` 复用 MediaCook 的自动压缩规则，
各向异性过滤会自动选择 RGBA8。多格网格必须显式关闭 mip。安装的
`TinaGameProject.cmake` 通过 `tina_cook_catalog(TEXTURES ... [GLTFS ...] [RECIPE ...] [SOURCE_ROOT ...]
DESTINATION ...)` 生成等价命令，typed source 存在而省略 `SOURCE_ROOT` 时使用 consumer 顶层
`CMAKE_SOURCE_DIR`，直接输入由 generated translation unit 跟踪；仅修改 authoring 输入也会重建目标并重新 cook。`Sprite2DBindingRegistry::resolveSprite()` /
`internSpriteFrameResource()` 接受该 Texture2D 直接作为 Sprite2D source，同时保留 authored Sprite→唯一 required
Texture2D dependency 路径。媒体 AssetId 使用 canonical source-root 相对 locator 派生，Editor 重命名媒体文件时保留稳定 ID。
`cookAudioFileToCatalogSourceResult()` 将 WAV/FLAC/MP3/Ogg Vorbis/Opus 生成单一 AudioClip v2。默认 `MemoryPcm`（float32，≤16 MiB）；`EncodedStream` 把源解码后转码为 48 kHz 单 stream Ogg Opus，非 Opus payload 拒绝。其他 codec fail closed。`tina_assetc --audio-stream` 与 CMake `AUDIO_STREAMS` 走同一路径。

`AssetFormat::planCookedAsset(desc)` 验证输入并计算完整对象头，包含对齐后的偏移、摘要和文件长度，不分配对象缓冲区。
`writeCookedAssetBytes(desc, &header)` 使用相同的布局计算，成功才更新可选输出，失败保留原值。
`cookCatalogPackage()` 只生成清单，按对象计算布局和摘要，无需复制所有 payload。发布和暂存时由 writer 返回最终对象头，避免为清单再次计算摘要。
`cookCatalogPackage()` 与 `cookAndPublishCatalogPackage()` 在返回或发布前解析完整 manifest，校验依赖目标、类型和环。
增量组装在合并 clean 和 dirty 后检查完整图，允许跨组依赖，禁止循环依赖。
底层 writer 拒绝未知平台、空对象 payload、超限对象、自引用以及重复或无序的依赖。图检查仍由上层 cook 执行。

`cookAndStageCatalogPackage(stagingRoot, request, config)` 先完成内存 cook，再原子取得一个调用方指定且此前
不存在的 staging root，只在该私有目录写 catalog.pck，并强制完整包/content validation。成功返回
owning immutable `CatalogSnapshot`，此后 staging root 必须保持 immutable；cook 失败不创建目录，publish 或
validation 失败可保留私有 partial stage 供诊断，但不会触碰 live root。已有目录返回 `AlreadyExists` 且不修改
其中内容。`publishCatalogPackage()` 通过单个包的原子替换发布，已有 reader/view 保留旧快照。

`cookAndStageIncrementalCatalogPackage(stagingRoot, baselineRoot, baseline, cleanAssetIds, dirtyRequest, config)`
复用对象前检查其与 baseline snapshot 的绑定以及内容摘要，并在此前不存在且解析后位于 baseline 外部的 staging root 组装候选包。clean object 保留 baseline
映射 pin，并直接作为分段写入 span 生成新包，不创建对象 heap 副本或使用 hardlink；dirty asset 使用唯一现行格式 cook。API 在创建 stage 前拒绝重复/冲突 AssetId、平台
不一致、缺失或错误 kind 依赖、cycle 与无效 TileMap 跨 unit 引用，随后重建 manifest、写入并强制 full content
validation。成功返回 immutable `CatalogSnapshot`；API 不移动或修改 live root。

`captureCatalogSnapshotRevision(snapshot)` 从已挂载的包映射读取 manifest。路径发生原子替换后，旧快照仍返回原 revision。
只有 manifest、未挂载包的快照返回 `InvalidCatalogConfig`。路径探测和快照取值分别服务变更检测与已验证状态提交。
`captureCatalogPackageRevision(root, config)` 对包内完整 manifest bytes 计算固定大小 `ContentHash` revision；
`pollCatalogPackageChange(root, baseline, config)` 返回 `Unchanged|Changed` 与 candidate revision。检测器只观察
原子发布包内的 manifest，不扫描 object/source，不启动线程，也不会自动推进 baseline。调用方只有在 candidate
对应 package 通过完整 validation/reload 后才接受它；失败时继续使用旧 baseline，下一次 poll 会重复报告变化。
读取使用映射 pin，由 `maxManifestBytes` 和 package metadata byte budget 限制，不需要 scratch PMR；输出不持有 manifest buffer。

`CatalogPackageWatcher::Create(root, config)` 是 move-only opaque OS hint owner，公开头不暴露 native handle。
Create 在返回前 arm Windows overlapped `ReadDirectoryChangesW` 或 Linux non-blocking inotify；调用方随后再捕获
revision baseline，避免 watcher/baseline 之间留下事件缺口。`poll()` 只消费已就绪事件并返回
`Quiet|Changed|RescanRequired` 与匹配事件数：只匹配 package 直接父目录中的目标文件名，write/rename/delete/replace
产生 `Changed`，queue overflow、事件截断或目录失效产生 `RescanRequired`。hint 不读取 package、不启动线程、不推进
baseline，也不替代上面的 revision poll/full validation/reload；目录失效后调用方重建 watcher。Windows/Linux 之外返回
结构化 `Unsupported`，不保留 polling fallback。

`SourceImportMetadataFormat` 是仅供 Cooker/tool cache 使用的独立 `TINAIMPT` schema `1.1`，不进入 Runtime
`manifest.tmnft`，也不会随产品 Catalog 分发 source path。它保存 stable `SourceImportUnitId`、target/importer
version/settings hash、root-relative strict UTF-8 source path + content fingerprint/read extent、unit input/primary edge、唯一
owned output AssetId/kind，并以 Catalog manifest digest + byte size 绑定产生它的已验证 package。parser/writer 只
接受当前 schema，旧 schema、非 canonical layout/path、reserved、overflow、重复 unit/source/output owner 或缺失
primary 都直接失败；项目开发期不提供旧 import-state 兼容分支。

`validateSourceImportCatalogBinding(metadata, revision)` 在复用任何旧 cooked object 前确认 import state 与当前
Catalog manifest 一致；`validateSourceImportCatalogOutputs(metadata, catalog)` 进一步要求目标平台相同、每个 output `(AssetId, kind)`
与 Catalog entry 一一对应且不存在未归属 entry；任一不一致均禁止复用。`planSourceImports(baseline, candidate, config)` 纯比较两个已验证
metadata view，按 stable UnitId 输出 `Added`/`Removed`/`Reimport`。target、importer kind/version、settings、source
membership/path/content/byte size/read extent、primary edge 或 output AssetId/kind 任一变化都会使匹配 unit 整体 `Reimport`；
同一 source 可被多个 unit 引用，其 fingerprint 变化会标记所有消费者。结果使用调用方 PMR/`maxChanges`，失败
不返回部分 plan，也不推进 baseline。

`captureSourceImportBytes()` 对 caller 已读取并实际消费的 bytes 建立 root-relative source fingerprint，并强制 caller
声明唯一现行 `WholeFile`/`Prefix` read extent，不自行读取文件；`loadCatalogCookRecipeSourceFile()`、显式接收 target
platform 的 `cookGltfFileToCatalogSourceResult()`、`cookTextureFileToCatalogSourceResult()` 与
`cookAudioFileToCatalogSourceResult()` 在唯一现行 importer 路径分别收集 recipe/audio/generic payload、
glTF/GLB/external buffer/image、独立 PNG/JPEG 与五种独立音频格式 provenance。一个 authoring document 当前
对应一个 stable unit，outputs 覆盖本次 request 的全部资产。`commitSourceImportCandidate()` 生成唯一当前 schema
并 atomic replace；`tina_assetc` 只在对应 package 完整验证并取得 manifest revision 后调用它。
`SourceImportMetadataView::findUnit(id)` 在严格升序的 UnitId 表上二分查找索引。空表或查无此 ID 时返回 `std::nullopt`。
`probeSourceImportUnits()` 对完整预期 UnitId 集合协调 per-unit probe，分别保留 clean unit 并统计 removed unit；
`probeCatalogRecipeSourceImportState()` / `probeGltfSourceImportState()` 是单描述 wrapper，走同一 batch 逻辑。
`composeSourceImportCandidate()` 把 baseline clean unit 与本次 recooked candidate 合成唯一 current-schema graph，拒绝
source fingerprint 冲突、重复 UnitId/output owner 与 target platform 不一致。`tina_assetc` 从 recipe 推导批次 target，
纯 glTF/Texture 批次使用 host target，再据此只运行 dirty/added
importer，再通过 incremental stage API 复制 clean object、移除 removed output 并完整验证 fresh stage。Cooker API 不启动 watcher，
也不物理替换仍在使用的 live root；Runtime/tool host 可显式组合独立 `CatalogPackageWatcher`。

`executeSourceImportPipeline(request, cancellation)` 是 recipe/glTF/Texture/Audio host 共用的同步高层工具 API。取消参数是
`Core::CancellationToken` 而非 `std::stop_token`（libc++ 至 NDK 28 仍把 stop_token 挡在实验开关后，见
[Core](core.md)），默认构造的空 token 永不取消；拥有线程的 host 在桌面上仍可用 `std::jthread`，把它的 token 桥成一个
`Core::CancellationSignal`。request 必须给出完整 intended
unit span、有效目标平台、源码根目录和 baseline 包及其状态文件的路径。已有包需要重建时，必须同时提供独立的 stage 和 state 路径。
先打开不可变快照并比对 metadata，再探测源文件。复用前始终核对所有对象的内容、平台和依赖。全部 clean 时按配置校验 typed payload 后直接复用。
需要重建时，旧包的过期 typed 数据可被替换。新 stage 按配置统一校验保留和新生成的对象，成功后才用其快照 revision 提交 state。
`tina_assetc` 对包含 Recipe 的混合批次也启用 typed 校验。通用 `asset Shader` 输入必须先编译为当前格式，不接受旧版二进制。
结果明确报告 `CleanReuse|FullRecook|IncrementalRecook`、unit/object 统计、本次 recook 的
`cookedPayloadBytes` 及 stage/state ownership，并拥有本次已经完整验证的精确 `CatalogSnapshot`；该 snapshot 的
memory resource 必须覆盖 worker 到 owner-thread handoff。该 API 不调用 AssetSystem、不替换 live root，也不取得
UI/Render owner；host 可在后台调用，随后在 owner thread 安全点决定是否接受 stage。stop、IO、容量、validation 或
allocation 失败不返回部分 candidate。

`planCatalogChanges(oldCatalog, newCatalog, config)` 比较两个已验证、immutable `CatalogSnapshot`，返回按
`AssetId` 排序且每 ID 唯一的 `Added`/`Removed`/`Modified`/`Affected` 行。`Modified` 覆盖目标平台、entry metadata
和完整 dependency contract；`Affected` 是新 Catalog 中对 Added/Modified 的 reverse-dependency 传递闭包，
直接变化优先。调用方显式提供 PMR 与 `maxChanges`，该 PMR 必须覆盖结果生命周期；容量或分配失败不返回
部分 plan。planner 不绑定 Catalog、不使 Handle 失效，也不取得 AssetSystem/Lease/GPU owner。

`AssetSystem::reloadCatalog(root, config)` 是同步、owner-thread-only 的 resident CPU generation + active GPU owner
transaction。它强制完整打开并验证新的 Catalog package（reload 路径不会接受关闭 on-disk/content validation），使用
`config.changePlan` 生成变化，再为当前 resident 的 Modified/Affected asset 及其新增依赖预加载 replacement generation。
`config.bindings.sprite2D/mesh3D/shader` 是仅在本次调用借用的 registry pointer spans；每个 participant 必须非空、唯一、属于
当前 AssetSystem 并共享 owner thread。按 Sprite→Mesh→Shader prepare，失败逆序 abort。
所有 candidate 读取、Store replacement generation 预留、实际迁移表及新 index/root/result 分配与 participant
prepare 成功后，才无分配地原子切换 root、immutable Catalog、AssetId lookup 与 registry binding。返回
`CatalogReloadResult`，其中 change plan 与按 AssetId 排序的 resident migration 将旧 weak Handle 映射到
`Replaced|Removed|LoadedDependency` 的新 generation；旧 `AssetLease` 继续读取旧 payload，释放最后一个 lease 后旧
generation 才物理回收。任一步失败都会卸掉 staged generation、abort replacement GPU owner，并保留旧
root/Catalog/index/Handle/registry Entry。

`AssetSystemConfig::requireTypedPayloads` 控制所有支持类型的验证，覆盖首次挂载、直接绑定和热重载。
`validateCatalogPackage(CatalogSnapshot&, config)` 需要独占快照，遍历整个包成功后才更新校验级别。
只检查文件存在性与大小不会提升级别。校验失败也不会覆盖已经完成的验证。快照移动时一并转移校验结果。

`bindCatalog(root, std::move(snapshot))` 只接受挂载了包的快照，失败时调用者仍持有快照。
`reloadPreparedCatalog(root, std::move(snapshot), config)` 至少要求已完整校验内容。可在 `OnOpen` 时完成，
也可由工作线程对 `OnDemand` 打开的同一映射调用 `validateCatalogPackage`。系统或 reload 配置要求 typed 校验时，
只校验过内容的包会返回 `InvalidCatalogConfig`。修改调用参数不会提升快照的校验级别。
`reloadCatalog(root)` 自行打开并验证候选包。两种重载都先准备 generation、索引、上传队列空间和 registry，
成功提交时才消费快照。`CatalogReloadBusy` 和其他提交前失败允许重试。

已挂载对象从不可变包映射读取。Catalog 索引和活动租约使用的 PMR 必须覆盖对应对象的生命周期。
reload 允许活动 Handle 和 Lease。等待队列、在途 IO、自动或手动 GPU 上传和活动退役记录必须清空。
非 owner thread 返回 `WrongOwnerThread`，非 quiescent 工作状态返回 `CatalogReloadBusy`。Store 按实际 replacement/dependency
规模自动准备双驻留 generation，保留 cooked-file 字节预算与真实内存/索引范围检查，不再要求独立槽位 headroom 配置。已有 Catalog 时，低层
`bindCatalog()` 仍受完整 idle 门禁约束，不能绕过 migration API。active frame borrow 会在 publish 前拒绝整个事务。
commit 后 replacement 立即成为唯一 active binding，旧 GPU owner 进入预先按事务规模准备的 pending retirement；
best-effort drain 被 backend 拒绝时不回滚已经发布的 Catalog，而由 `pendingRetirementCount()` 与
`drainPendingRetirements()` 保留可重试 owner。AssetSystem 不自动发现 registry，调用方必须显式传入所有需跨 reload
继续服务的 active participant。

TileMap 的唯一当前 root wire contract 是 schema v3。`TileMapPayloadView` 按 authoring 顺序通过
`layerAt()/findLayer(TileMapLayerId)` 暴露 tile/object layer；稳定 layer/object ID 都是 map-wide 非零唯一
`u32`。layer 与 object 都有独立 visibility；name/properties 是 strict UTF-8 borrowed views；object kind
当前只有 Point 和 axis-aligned Rectangle。tile layer 保存按坐标排序的非空 chunk ref，缺失坐标是已知
空块；cell 位于独立 `TileMapChunk` v1 payload。旧 schema v1/v2 均不兼容，也没有默认单层 API。
`deriveTileMapChunkAssetId()` 是 AssetFormat 的公开 current-schema identity helper；Cooker 与 Editor 共用它，输入 map/layer/
coordinate 非法时返回结构化错误，不维护第二份 editor-only 派生算法。

`TileMapInstance` 拷贝验证后的 root metadata/tileset 定义，只为当前 resident chunk 持有可变 cells、
content revision 与 residency generation。`layer(id)` 返回借用到 instance-owned payload 的 metadata/object
view；`tileIdAt()`、`tileInfoAt()`、`setTile()`、`chunkRevision()`、`querySolidAabb()`、chunk extraction/
dirty cache/sprite emit 与 `TileMapGridCollision` 都要求显式 `TileMapLayerId`。引用存在但尚未驻留时返回
`TileMapChunkNotResident`；误选 object layer 与不存在 layer 分别返回
`TileMapLayerTypeMismatch`/`TileMapLayerNotFound`。grid SPI 的 `materialFlagsAt()` 仍按约定把无效、空或
未驻留 cell 表现为0。visibility=false 会跳过可见 chunk/sprite emit，但不禁止显式用作 collision。

`TileChunkSpriteEmitParams` 保存 copyable weak Tileset `AssetHandle` 与 borrowed
`AssetFrameResourceResolver`，不保存 render key/ref，也不取得 Lease/payload/GPU owner。resolver、sink 与
user data 只在当前 emit 调用内有效。单 chunk
有实际 tile 时解析一次；`emitVisibleTileMapSprites()` 对完整非空可见集合只解析一次。hidden、off-camera、
empty 不调用 resolver；空 handle 返回 `InvalidHandle`，missing/zero binding 返回 `SpriteBindingNotFound`，
任一失败都清空调用方输出。

`emitTileChunkSprites(map, chunk, params, projection, sink, out)` 显式接收 `Sprite2DProjection`；
`emitVisibleTileMapSprites(map, layer, camera, params, sink, scratch)` 显式接收已解析 `RenderCamera2D`，
`TileMapSpriteScratch` 由调用方持有，返回 sprites 借用至下次复用 scratch，容量跨帧保留。
`makeTileChunkCameraQuery(camera, mapOrigin)` 逆投影视口到 map elevation 后减 origin，输出保守 map-local AABB。
Tile params 的 origin/elevation、完整 ground half-axis 和独立 depth 使用同一 basis。
`makeSpriteRenderInput(asset, textureAsset, textureRef, projection, params)` 的 params 使用 `positionX/Y` 表示 pivot
位置，显式 elevation；payload pivot 在 billboard 投影后应用旋转偏移，无旧 center 命名或 key fallback。

`TileMapStream::Create()` 消费 root/tileset `AssetLease` 并拥有 resident `TileMapInstance`。调用顺序必须是
`updateDemand() -> AssetSystem::pump() -> commitReady()`。load window 中的 desired chunk 单独超过
resident capacity 时 failure 是 transactional，旧 active set 保持不变；retain window 只是 optional
cache，overflow 时按最近一次成功 demand update 的 recency 自动淘汰，读取 API 不 touch recency。同一 chunk 的 demand
取最高 `TileMapChunkDemand::priority`；新请求按 `priority desc -> layerId -> chunkY -> chunkX` 稳定 dispatch，只消费本轮
request budget，不重排或抢占已经 Requested/Resident 的 slot。
`map()` 是借用视图：先把 stream 放到最终地址再创建 `TileMapGridCollision` 或
`TileMapPhysicsSync2D`，stream 不得在 borrower 存活时移动，并必须早于它所引用的 `AssetSystem` 析构。

`Physics2D::createStaticBodyForSolidRectangles(world, rectangles, cellSizeMeters, material)` 是 Physics2D
侧唯一的 grid collider 入口：一次调用创建**一个 static body**，并为每个 `PhysicsGridSolidRect2D` 挂一个
box shape。空 span 是成功的 no-op 且返回空 body id；非法矩形（零宽/零高、cell 越界、非有限中心/extent）
返回 `InvalidShapeDescription`，非法 `cellSizeMeters` 或 material 返回 `InvalidConfiguration`，两者都在
创建任何 body 之前拒绝。任一 shape 创建失败会销毁该 body 与本次已创建的全部 shape。Physics2D 不 include
TileMap，也不感知 chunk。

`Asset::TileMapPhysicsSync2D` 是唯一现行 TileMap→Physics 桥；逐 cell 的
`collectSolidCellsForPhysics()`、`collectAllSolidCellsForPhysics()` 与
`syncTileMapSolidsToStaticBodies()` 已删除，不提供兼容别名。`Create(map, config)` 绑定一个 tile layer 并
在此处完成全部持久分配（chunk record、rectangle scratch、occupancy、staged/retired 列表）；
`rectangleCapacityPerChunk=0` 表示取源 chunk 的精确 cell 数，超过一个 chunk 的值、`layerId=0`、
非 tile layer、超出 chunk capacity 上限与非法 material 都在发布前失败。`synchronize(map, world)` 是
owner-thread 调用，只遍历 resident chunk，按 `residencyGeneration` + `contentRevision` 判定
unchanged/added/rebuilt/removed；unchanged chunk 保留原 body，不销毁重建。变化 chunk 经确定性 greedy
rectangle 合并后整体 staged，全部成功才退休旧 body；bake/create/capacity 失败保留上一次成功发布的
collider 并且不推进 `stats()`，容量不足返回 `AssetErrorCode::TileMapPhysicsCapacityExceeded`。
`Create()` 之后稳态零分配。绑定契约（tile map/tileset AssetId、尺寸、chunk size、cell size）不匹配的
map 会被拒绝，world 关闭时返回 `WorldClosed`。必须在 world 关闭或 `TileMapInstance` 消失之前调用
`shutdown(world)`；它 owner-thread 幂等，成功后对象仍可重新 `synchronize()`。该类型不持有
`AssetLease`、GPU resource 或 Scene 状态，只保存 generation-aware 的 runtime body handle。

`AssetSystem` 提供 request/load/pump、generation slot 与 typed state。`AssetHandle` 是弱 lookup；
`AssetLease` 强保活 CPU payload。逻辑 invalidation 不等于物理释放。产品 helper 可把 Cooked Texture2D/
StaticMesh/SkinnedMesh 上传到 RenderDevice，并建立 backend key binding；`AssetSystem::retireTexture2D` /
`retireGpuMesh` 把 lease 移入 `FramePin`，只退役该 GPU 实例；弱 lookup 与 CPU 驻留保持有效。
显式 `unload` 才使所有弱消费者失效；payload 等待最后一份强 Lease 释放。
Texture2D 与 GPU mesh 的 `AssetLease&` + 对应 GPU generation handle ref overload 仅在 backend 接受后
消费两者；失败完整恢复供重试。`drainGpuRetirements()` 用于 owner-thread teardown。
`AssetRetirementLedger` 的 `markRetiring/markReleased/cancel/contains` 接收精确 `AssetRetirementRecord`，
按 weak Handle、kind 和 ticket/GPU generation 区分同一 CPU Asset 的多个 GPU owner。`records()` 只含活动记录，
`markReleased()` 无分配地移除记录；所有 mutation 均可能使借用引用与顺序失效。`stats().releasedTotal` 是饱和
累计计数，`recordCapacity` 是按峰值活动量摊销预留的槽位。只保证活动请求 enqueue 幂等，不保留无界历史身份。
`releasedCount(kind)` 以每种资源一个饱和计数提供产品 telemetry，不需要保留已完成资源 ID。
纯 CPU Material unload 不产生 GPU 记录。GPU ledger 预留先于 backend 接受；退役一个 GPU 实例不取消
独立 staging。同步 completion 延后释放本次 Lease，直到本地 owner 交接完成，不附带 logical unload。
`AssetStoreConfig` / `AssetSystemConfig::initialAssetReserve` 均为初始预留 hint，0 合法；Store 的
`reservedAssetSlots()` 返回当前空间，`reserveAdditionalAssets(count)` 可在批次发布前准备空槽。增长保持已有 Handle、
Lease、CookedAssetFile 与 payload 地址稳定。Catalog reload 按实际 replacement/dependency 准备双驻留，不设置迁移数量上限。
`AssetSystemConfig::queueBudgetBytes`（默认 64 MiB metadata）与 `maxPendingRequests` 是独立的请求背压；单项 0 表示关闭，
但两项不可同时为 0，也不从初始 Store 预留派生。payload/in-flight 字节预算与队列 metadata 分账。
`AssetStore::residentCookedFileBytes()` 和 `peakResidentCookedFileBytes()` 可在 owner 线程常数时间读取。
计数从 publish 或 complete 开始，物理回收时扣除。仍保留 CPU 数据的 Failed、UnloadPending 以及热重载临时
双驻留都计数。即使后续回滚，已经发生过的峰值仍保留。`uploadQueuedCount()` 同时覆盖手动和自动上传。

`residencyStats()` 扫描已预留槽位，可传 `AssetFormat::AssetKind` 限定类型。`AssetResidencyStats` 分别报告
resident、leased 和 pendingUnload 的文件数与逻辑字节数。每一代只计一次，后两类可以重叠。
Store 析构时释放无租约的文件。存活租约仍可读取各自的文件，最后一个相关租约释放时回收该代。

`Render::UploadTicketId` 使用 `Core::GenerationId<UploadTicketTag>`。只有对应 ledger 的当前代可用。
`NullUploadLedger` 移动后身份随目标对象转移。退役、外部 ledger 的票据和空票据统一报告 `Invalid`。
`UploadLedgerConfig::stagingBudgetBytes` 默认为 0，关闭字节限制。槽位必须足够，单次超预算提交只可独占空账本。
`stagingBytes()` 统计 Pending 和 Ready 票据复制的字节。`peakStagingBytes()` 保留峰值。
`AssetGpuUploadCoordinator` 不可复制或移动。Store 和外部 ledger 必须先构造并且更晚析构，借用期间地址保持固定。

`Sprite2DBindingRegistry::Create(assets, device, config)` 必须在借用 `AssetSystem` 与 RenderDevice 的共享
owner thread 调用；该线程成为 registry 的 owner，所有后续操作也必须在同一线程执行。
`initialTextureReserve` 只作预留，0 合法，`reservedTextureSlots()` 报告实际空间；活动 Entry 在 PMR-owned deque 中
地址稳定，增长与 facade move 不搬走 FramePin 引用的 Entry。prepared/pending 表在 GPU 接管前按需要准备。
AssetSystem 与 device 均为借用且必须保持最终地址，覆盖 registry 以及已经 handoff 的 GPU retirement
pin 生命周期；非空自定义 `memoryResource` 只需覆盖 registry storage 生命周期。
`registerTextureBinding(textureHandle, gpuTexture&)` 校验 live Texture2D Handle，取得一份 `AssetLease`，
再通过借用 device 的 `createTexture2DBinding()` 事务映射为非0 `u32` key。只有完整成功才把
Lease/GPU owner 发布到稳定 Entry 并清空调用方 GPU handle；handle/kind/state、duplicate handle/AssetId/
GPU owner conflict、storage allocation、lease acquire 或 backend bind 任一失败都保留调用方 GPU，且不留下
Lease/Entry。拥有语义下 exact duplicate 也是 conflict；已有 key 通过 `bindingKey()` 查询。key 在该 RenderDevice 实例 namespace
内唯一、单调且 retirement 后不复用。
`retireTextureBinding()` 在没有 active frame borrow 时把 Entry 的 Lease/GPU 直接交给
`AssetSystem::retireTexture2D()`。Render retirement 成功会原子失效 texture generation 并清除所有引用
binding；失败零突变，Entry 可重试。`retireAllTextureBindings()` 先全表检查 frame borrow，再逐 Entry
handoff；它允许已成功前缀提交，失败项与后续项保留供重试。Registry 析构要求 Entry 已空，否则 fail-fast。
作为 Catalog reload participant 时，registry 在 publish 前为 Replaced Texture 上传并创建 replacement binding，
Removed entry 仅做 staged removal；active frame borrow、upload/binding 或后续 participant 失败都保持旧 Entry。
commit 后旧 Lease/GPU owner 转入已准备的 pending retirement，backend reject 保留 owner 供显式 drain 重试。
`resolveSprite()` 与 `resolveTileset()` 分别沿 Cooked Sprite/Tileset 的唯一 required Texture2D dependency
fail closed 返回当前低层 key；产品 extraction 使用 `internSpriteFrameResource()` /
`internTilesetFrameResource()` 将 binding 登记到当前 sink。同帧重复 descriptor 返回同一 ref，首次 pin
阻止 retirement，直到 packet complete/skip/abandon。registry 是 Sprite2D resident Lease/GPU/binding
的唯一 owner，但不是 Scene owner；通用 `AssetFrameResourceResolver` 位于窄 `AssetTypes` target，A1 的
Scene 语义 alias 已删除；2D Sprite 与3D mesh/material resolver 都直接使用同一个通用 frame-resource
seam。

`GpuTextureId`/`GpuMeshId`/`GpuEnvironmentMapId` 携带非零 RenderDevice owner + index + generation；Null/bgfx 的 bind、validate、
destroy/retire 都校验 owner，因此即使两个 live device 恰好具有相同 index/generation，cross-device handle
也会 fail closed。handle 仍可复制，registry 的唯一 GPU owner 与 handoff 契约继续禁止 alias cleanup。

`setTexture2DBinding(callerKey, texture)` 提供 direct binding/clear SPI，但 caller-chosen key 与上述
allocator 使用同一个 device namespace。allocator-managed registry 管理期间不得混用 direct caller key；
device 不会为 direct setter 自动保留或跳过该 key。

`Mesh3DBindingRegistry::Create(assets, device, config)` 是按需稳定增长的 owner-thread owner，借用
`AssetSystem`、`IRenderDevice` 与可选 PMR。`initialMeshReserve/initialMaterialReserve/initialTextureReserve` 均允许 0，
对应 `reserved*Slots()` 报告实际空间。三个活动表采用稳定 Entry 地址，prepared/pending 在上传前准备；新增 Material
dependency 可以增长 Texture 表。mesh/material 使用独立 device-instance key namespace，两类 key
都从2开始并分别保留内置 key 1；成功绑定后才消费，backend 清除 binding 后可以复用；不能持久化裸 key。共享同一 device 的多个 registry
仍获得 distinct key。`registerMeshBinding(mesh, gpuMesh&)` 成功后独占 StaticMesh Lease/GPU/binding；
`registerSkinnedMeshBinding(mesh, gpuMesh&)` 使用同一 mesh key namespace，但只接受 SkinnedMesh handle 与
`createSkinnedMesh()` 生成的 GPU owner，并发布 distinct `SkinnedMesh3DGeometry` frame-resource kind；
`registerMaterialTexture(texture, gpuTexture&)` 按 AssetId 唯一取得共享 Texture Lease/GPU owner，并在 owner
转移前通过 `validateTexture2D()` 拒绝 wrong-owner/invalid/stale 候选；
`registerMaterialBinding(material)` 从 Cooked payload 解析 roles/factors，只引用已注册 live Texture owner，并
通过单次 `Mesh3DMaterialBindingDesc` 原子发布 bundle。多个 Material 可共享同一 Texture owner；同一
Material 内的四路 role dependency 由 Material v3 严格顺序与唯一性约束。

`internMeshFrameResource()` / `internSkinnedMeshFrameResource()` / `internMaterialFrameResource()` 每次按当前
Store state fail closed，并把 binding 登记为 packet-local `Mesh3DGeometry` / `SkinnedMesh3DGeometry` /
`Mesh3DMaterial` ref。首次 intern 的 Entry borrow pin 阻止
active frame retirement。Material retirement 清除 bundle 并减少 Texture 引用；有 live Material 引用时
Texture retirement 失败。Mesh/Texture retirement 通过 AssetSystem 的 lease-consuming transaction 提交，
失败保留 Entry；Catalog reload participant 联合 prepare Mesh、Material 与共享 Texture，并可为 replacement Material
取得新 `LoadedDependency` Texture owner、复用 removed/free slot。全局 commit 后旧 owner 按
Material→Texture→Mesh 顺序进入可重试 retirement；`retireAllBindings()` 使用相同关闭顺序，Registry 析构要求 active
与 pending storage 全空。调用方不再持有第二份 GPU owner、registered flag 或持久 device key。

multi-mesh / multi-primitive glTF Cooker：每个 TRIANGLES prim 生成 distinct StaticMesh/Material AssetId；
单 prim 节点直接引用，多 prim mesh 在 Prefab 中展开为 transform 父 + 子 draw 节点。Material v3 含
metallic/roughness factors、显式 `Opaque`/`Blend`/`Mask`、alphaCutoff、HDR emissive factor 与可选
baseColor/MR/normal/emissive Texture2D deps；未知 alpha mode fail closed，旧 Material schema v1/v2 拒绝。
Registry 将同一 alpha intent 原子写入 `Mesh3DMaterialBindingDesc`，Scene renderer、
packet item 与 device binding 必须一致。Runtime Opaque3D/Transparent3D 共用 Cook-Torrance GGX；
engine-provided、State-owned registry 使用原子 `setMesh3DMaterialBinding` 提交四路纹理、factors、alpha mode 与 cutoff，
direct 细粒度 setter 仍属于低层 SPI；lighting 使用有界0..4 directional + 0..8 point + 0..8 spot lights，
World directional/point/spot component 每帧提取到 RenderScene，point/spot influence sphere 在容量检查前
按相机裁剪。Opaque static item 保持相邻实例 batch；Blend static/skinned item 进入同一个固定容量
back-to-front 全序，等距时以 stable Entity identity、kind、item index 决定，容量不足使本次 build 事务失败。
StaticMesh v3 固定为 P3N3T4UV2：glTF authored `TANGENT` 优先，否则
NORMAL+TEXCOORD_0 primitive 由 Cooker 使用 MikkTSpace 生成；缺少 NORMAL/UV 显式失败。Opaque3D
只使用 vertex tangent TBN。`EnvironmentMap` cooked v1 固定封装 RGBA16F diffuse irradiance cubemap、带完整
mip 链的 RGBA16F prefiltered specular cubemap 与 RG16F BRDF LUT；`uploadEnvironmentMapFromCooked()` 只把
typed view 交给 `createEnvironmentMap()`。三张 native texture 共享一个 `GpuEnvironmentMapId`，create/validate/
destroy/retire 与 failure rollback 均为一个事务。`Mesh3DImageBasedLightingDesc` 绑定 live handle、非负 intensity
与 world-Y rotation，`clearMesh3DImageBasedLighting()` 显式恢复无 IBL 状态。一个 directional light 可投射固定4级联
2×2 D16 atlas 阴影（默认2048×2048、每 tile 1024×1024）；optional `CascadedDirectionalShadow3D` 的 `maximumDistanceMeters`、`depthBias`
与 `normalBiasMeters` 随帧 snapshot 深拷贝，Render 侧以排序后的 `directionalLightIndex` 关联灯光。
`SpotLight3D::shadow` 可携带 `SpotLightShadow3D`；`nearPlaneMeters` 必须正且小于该灯 influence radius，
depth/normal bias 必须有限且有界。每帧最多一个 camera-affecting spot shadow，Scene 在 culling 与稳定排序后
把它深拷贝为 `Mesh3DSpotLightShadow`，以 `spotLightIndex` 关联 Render 灯槽。`PointLight3D::shadow` 同样
携带 near/depth/normal bias；每帧最多一个 camera-affecting point shadow，Scene 深拷贝为
`Mesh3DPointLightShadow` 并以 `pointLightIndex` 关联灯槽。Render scheduler 固定按 CSM×4 → Spot×1 →
Point×6 → Opaque3D → Transparent3D → Sprite2D → UI 排序；Transparent3D 使用 straight-alpha blend、
depth test less 且不写 depth。透明 static/skinned 不进入 shadow caster pass，但仍接收 lighting、shadow、
PBR 与 IBL。bgfx 为 point shadow 私有持有按 `+X/-X/+Y/-Y/+Z/-Z` 排列的六张
sampled D16 map（默认512×512），receiver 以 dominant axis 选面并执行3×3 PCF。
`ShadowMapExtentConfig` 以 `[128,4096]` 内2次幂分别配置 directional cascade tile、spot map 与 point face；
默认值为 `1024/1024/512`，directional atlas 固定为2×2 tile。`EngineConfig::shadowMapExtents` 只在创建
device 时传播到 `RenderDeviceCreateParams`，EngineHost 与 Null/bgfx direct factory 都对非法值 fail closed。

## Audio 与 Physics

`AudioEngine` 提供 generation voice、bus、bounded command/completion、non-owning clip PCM、Tina-owned
bounded stream ring 与 realtime mix。
`shutdownFor(deadline)` 在 owner thread 关闭 realtime admission 并有界等待当前 callback；超时保持
`Stopping` 与 voice/PCM/stream owner，普通 producer 返回 `EngineClosed`，callback 退出后可重试。
无界 `shutdown()` 仅用于已停止/detach device 后的硬 teardown；完整契约见 ADR 0057。
voice 控制入口为 `setVoiceGain()`、`setVoicePitch()`、`setVoicePan()`、
`startVoiceFade(AudioVoiceFadeDesc)`、`cancelVoiceFade()` 与 `voicePlaybackState()`；gain、pitch、pan 的公开
范围分别为 `[0,1]`、`[0.25,4]`、`[-1,1]`。所有 setter 只接受 live owner voice 和有限值，失败不发布
半份 realtime 状态。

pitch 使用 `sourceSampleRate / outputSampleRate * pitch` 的 source step 与线性插值。stereo pan 使用兼容
既有 center 响度的 linear balance，hard-left/right 只衰减对侧；mono 输出忽略 pan。fade 由 target gain、
正的 `Core::Duration` 与 `KeepPlaying/StopVoice` end action 构成，并在 realtime callback block 边界
start/cancel；cancel 保留 callback 已推进到的 current gain。

clip PCM 调用方必须保活到底层 voice 的 terminal completion 被 pump；产品 2D 用 `AssetLease` 持有 Cooked
AudioClip。普通 `createVoice()` 由调用方显式销毁，但**只能在 voice 既不 playing、也没有未 pump 的
completion 时**：`destroyVoice()` 对正在播放或 terminal 仍待发布的 clip voice 返回
`InvalidConfiguration` 且不改变状态，因为擦除 record 会毁掉调用方唯一的"PCM 已不再被读取"通知——与
streaming voice 必须走 EOF/cancel/Stop 是同一条理由。同理，`bindVoiceClip()`/`clearVoiceClip()` 在
terminal 仍待发布时也失败：此时 `playing` 已是 false，但 mixer 可能仍在读旧 frames，返回成功等于给出错误的
释放许可。三者都要求先 pump completion 再重试，延迟以一个 realtime callback block 为界。
`playOneShotPcm()` 的 transient voice 在 Stop、fade-to-stop 或 natural end 被 pump 后自动 retire，
completion 携带的 one-shot ID 随后允许 stale。miniaudio device 留在可选 adapter。

`AudioDecode.hpp` 常驻基础 SDK；`AudioDecoder` 做增量读/seek，`decodeAudioMemory` 仍整段排空为
move-only `DecodedPcmBuffer`。EncodedStream 播放走 `EncodedPcmStreamer`（专用解码线程，owner `pump()`
只 submit PCM）。默认输入/输出上限 64/256 MiB，MemoryPcm cook 另受 16 MiB 限制。默认保留 mono/stereo
与采样率、多声道下混 stereo。
实际格式按内容识别，Ogg 校验完整单 logical stream；损坏、未知格式、超预算分别显式失败。
只在离线/worker/owner thread 使用，不在实时 callback 内分配或解码；详见 [Audio](audio.md)。

bounded stream 公开入口为 `playPcmStream()`、`submitPcmStreamFrames()`、`signalPcmStreamEof()`、
`cancelPcmStream()` 与 `pcmStreamState()`。Create 一次性预分配每 voice 的双声道最大 ring；descriptor 的
逻辑容量至少为2且不得超过配置。`AudioPcmStreamChunkView` 只是调用期 borrow，successful submit 返回前已
整块复制，容量不足不发布半块。owner thread 是唯一 producer；Task worker 必须 marshal，`Tina::Audio`
不依赖 `Tina::Task`，miniaudio 也没有 producer API。`mixRealtime()` 只允许一个 non-overlapping realtime
consumer。EOF 排空后单次 Stopped、cancel 单次 Cancelled，terminal completion 受 ring/reader backpressure
时延迟但不丢，成功 pump 后 transient stream voice 自动 retire。

`PhysicsWorld2D` 提供 Box2D-backed fixed-step world，以及相互独立的 body/shape/joint generation ID。
唯一创建模型是 `createBody()` + `createShape()`；backend-neutral `PhysicsShape2DDesc` 支持
Box/Circle/Capsule/ConvexPolygon 与 sensor，一个 body 可拥有多个 shape。ConvexPolygon 接受3..8个严格凸、
顺/逆时针边界顶点及有限 local transform。sensor enter/exit 通过 contact view 的 `isSensor` 表达；joint 支持
Distance/Revolute/Prismatic，`jointState()` 返回适用于当前 kind 的 spring/limit/motor backend snapshot，
并有 create/query/destroy 与关联 body 级联 retirement。公共面还
包含 query、deferred command 与 Tile grid static body helper。Box2D 类型不出现在 public header。

`Physics3D::PhysicsWorld3D` 独立提供 single-owner、fixed-step Jolt 5.5.0 world；每 body 一个不可变
Box/Sphere/Capsule、Character controller、owner-aware generation ID、局部 ray/shape-cast/AABB 查询、固定容量
Enter/Stay/Exit contact event，以及 `shiftOrigin()` 的全体刚体预检查/原点 revision 发布。`PhysicsGlobalPosition3D`
用 double，局部位姿用 Math::Vec3 float；必须先在 double 中减原点，再交给物理/Scene/Render。Jolt 类型只在私有实现；
Scene/Render/Navigation 同步不隐式发生。`Gameplay3D::Scene3DRuntime` 是一个显式产品侧 bridge owner，而不是
PhysicsWorld3D 的隐藏依赖。生命周期、容量和未覆盖范围见 [Physics3D](physics3d.md)。

核心扩展同时提供 `setKinematicTarget`、双向 `PhysicsCollisionFilter3D`、query categoryMask、Dynamic 线性 CCD，
以及 generation-safe Fixed/Point/Distance/Hinge joint。复杂几何 span 仅创建时借用。
`ITaskScheduler` 只授予 IO/CPU；Asset/Save/DNS 可借用 `StateTaskScope::scheduler()` 共用状态 join barrier。
已接受 module work 在取消后仍执行至模块终态，新请求被拒绝。`SceneStack::loadStatus` 暴露加载/激活/失败阶段，
Populate 失败可原 key 重试。`RenderUploadQueue` 使用真实 device API，按 count/cookedBytes/priority 上传，
持有 Lease/GPU owner，成功发布或退役才消费，失败保留重试；Uploaded 不证明 GPU fence。
详见 [Task](task-system.md)、[资源](resources.md) 和 [本批验证](evidence/core-runtime-extensions-windows.md)。

`Gameplay3D::Scene3DRuntime::build(world, prefab, entities, assets, config, physics)` 只接受当前 Prefab v5 实例：
它先验证 stable-node/entity 对应、已驻留 mesh/material/clip、skeleton signature、fixed delta 和可选 Physics3D world，
再持有 `AssetLease`、`Animator3D`/bind palette、World3D index 与 bridge。`fixedUpdate(world)` 委托单参与者
`stepTogether`：先推进动画与 graph root motion，再组合玩家输入、同步 kinematic、推进物理并回写 dynamic/Character。
返回的 animation event span 到对应 runtime 的下一次 fixed step 或 shutdown 失效；contact span 借用首个参与者，
到该参与者的下一次 fixed step 或 shutdown 失效。多个参与者共用 solver 时必须在同一次 `stepTogether` 中调度。
模拟开始后的失败隔离全部参与者，调用者必须销毁并重建
隔离实例；它不写 Editor document、不拥有 RenderDevice 或 EngineHost。

## Handle 与借用速查

| 类型 | 所有权 | 典型失效点 |
| --- | --- | --- |
| `EntityId/UINodeId/PhysicsBodyId/PhysicsShapeId/PhysicsJointId/...` | registry owner | erase/owner destroy/generation reuse |
| `AssetHandle` | 弱 | slot invalidation/reuse |
| `AssetLease` | 强 CPU payload owner | lease reset/destroy |
| `AudioVoiceId` | `AudioEngine` generation owner | 显式 destroy、engine shutdown/generation reuse；one-shot/stream terminal completion pump 后自动 retire |
| `TileMapStream::map()` | `TileMapStream` 借用 | stream move/shutdown/destroy；borrower 必须先销毁 |
| `NavigationBlockerId` | `NavigationGrid2D` generation owner | remove/grid destroy/generation reuse；跨 Grid 无效 |
| `NavigationPathfinder2D::path()` | Pathfinder 借用 | 下一次 begin/reset 或 Pathfinder 析构 |
| `GpuTextureId/GpuMeshId/GpuEnvironmentMapId` | RenderDevice | retire/destroy 时逻辑失效；有外部 pin 时由 completion marker（或 shutdown hard drain）证明完成，无 pin fallback 交给 backend deferred destroy |
| PlatformFrame view | Platform | 下一次 poll/build |
| Phase context/writer | Runtime callback | callback 返回 |
| committed UI view | `UIPublicationPipeline` / `UIContext` | 下一次对应成功 publication 或 Context destroy |
| RenderFrame view | Runtime builder | `submitFrame()` 返回 |
| `SaveWriteOperation/SaveLoadOperation/SaveListOperation` | 共享异步结果 owner，独立于 `SaveStore` | `take()` 一次即耗尽；配置的 TaskSystem 必须活过调度调用 |
| `NativeWindowSurfaceLease` | move-only surface 生命周期 pin | 移动/析构；释放前必须停止新提交并完成在途 submission |
| `AudioPcmClipView` | non-owning | 调用方 payload 释放；必须晚于 voice completion |
| `AudioPcmStreamChunkView` | 调用期 non-owning | `submitPcmStreamFrames()` 返回；成功数据已复制到 Tina-owned ring，失败零发布 |
| `TileMapLayerPayloadView` / object/property view | `TileMapPayloadView` 或 `TileMapInstance` 借用 | backing payload 释放；instance view 还会在 instance move/destroy 时失效 |

不要手工构造 generation ID、跨 owner 混用、持久化 Runtime handle，或把 non-owning view 包装成“看似
拥有”的裸 pointer成员。

## 尚不存在或仅部分落地的公共能力

**已存在（勿再文档成“没有”）：** `GameStateStack` 与 structural commands；相位 `blocks*Below` 与
`blocksGameplayInputBelow` 空 snapshot；`RenderFramePacket` / `FramePin` / present-return CPU
submission ledger；Focus Scope/Modal/持久 Pointer Capture；ScrollView/Dropdown/Popup/虚拟
ListView/TreeView/VirtualGridView/DataGrid；Tooltip、Menu/MenuItem、SplitView/Splitter、TabView/Tab；`UIFlowLayerId`/`UIFlowScreenId`、固定容量 Screen stack、16 槽 `UIFlowLocalUserId` 与 Gamepad assignment；`Gameplay3D::Scene3DRuntime` 的 Prefab v5 animation/physics owner；accessibility action seam 与 Windows UIA provider + HWND HostBridge +
Invoke/Toggle/RangeValue/Value patterns；immutable weighted Navigation2D grid、动态 blocker、四向/对角同步与
分步 A*；allocation-free `CameraFollow2D`；Physics2D ConvexPolygon 与 Revolute/Prismatic joint。

**仍不存在或未完成：**

- 多 World / editor orchestration；
- 内建/自定义 GPU 后处理的跨 GPU 视觉验收（见上方 Render 节）；
- 通用 Runtime owning event queue；
- 通用 GPU submission fence（现有 readback marker 服务 Texture/Mesh/EnvironmentMap/RenderTexture retirement）；
- TileMap 更高层 editor orchestration；
- COLRv1/OpenType-SVG、词典断行、Linux 原生 XIM/Wayland preedit/candidate placement，以及 Windows 真机 IME 候选窗人工金标；整形/MSDF 当前范围见 ADR 0051；
- generic TextInput/Scroll/Select 输入路由；
- stylesheet 更广 opacity 等属性面、layout property 白名单扩展与高级 Motion playback；imageTint、paint-only
  transition、typed paint/bounded-layout timeline 与 ColorToken reverse-dependency 更新已落地；
- Back/Confirm/Menu 之外的任意产品 action-id；
- Narrator/Inspect 合规金标、Linux AT-SPI；
- Physics3D 新 runtime shape/joint/CCD 等在 Prefab/Scene bridge authoring 的接入、跨 CPU 确定性与性能门禁；
- 安装 SDK 的正式 supported ABI tuple baseline/previous-object probe；ADR 0024 的版本策略和 pre-1.0
  strict exact-version（含相邻版本/tweak/range 反例）probe 已落地，Windows/Linux moved-prefix 及 Ubuntu producer → Debian consumer 的
  artifact transfer gate 已覆盖当前源码契约，但不替代旧对象兼容证据。

任务状态见 [Backlog](backlog.md)。修改公开头后必须构建 header-isolation/consumer、扫描第三方 token，
并按 [测试说明](testing.md) 运行受影响 executable 与 sample。
