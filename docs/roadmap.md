# Tina Roadmap

Roadmap 只表达优先级窗口，不保存逐提交流水。可执行任务、依赖和验收条件统一维护在
[Backlog](backlog.md)；历史切片可从 Git 与 ADR 追溯。

## 状态规则

- `Now`：当前应优先关闭，通常包含契约冲突、产品门禁或迁移残留；
- `Next`：Now 关闭后进入，不与 P0 工作抢占验证资源；
- `Later`：方向成立但未承诺排期；
- `Done`：已经满足当时验收条件，后续扩展不改变其历史完成状态。

任务状态与证据强度分开：实现完成、测试通过、产品 smoke 和视觉验证是不同结论。

## Now：契约一致与产品收口

2026-09-13 模块审查之后已实施 F1–F8 / Nav PMR 修复，以及首批普通 owner 按需增长。
源码/API/回归已迁移，运行验收仍待授权；实际编译状态见 [内存策略](memory-policy.md)。
历史触发条件见 [Backlog](backlog.md)，任务状态只在 Backlog 维护。

| Backlog | 目标 | 为什么现在做 |
| --- | --- | --- |
| MEMORY-OWNER-GROWTH-001 | 验收首批动态 owner；继续逐一迁移未完成的 UI/Scene/Render/普通 registry | 删掉数量上限不能牺牲稳定地址、snapshot 提交或背压；0.4.0 起的动态 owner ABI 须与安装消费面一起验收（现行源码 epoch 已叠 0.5.0 音频） |
| TASK-AUTO-WORKERS-001 | 验收删除任意 worker cap 后的高核心数和创建失败回滚 | 默认策略已不再与工厂 cap 冲突，OS 资源失败仍需正确处理 |
| GAMEPLAY-SIGNAL-CLEAR-001 | 验收 ring/in-flight、clear/post/异常与 facade/token 重入 | 源码已修生命周期，不用新增 Signal 功能替代边界验证 |
| GAMEPLAY2D-AUDIO-STOP-001 | Stop 拒绝/终态延期时保留 voice 与 clip Lease，允许重试 | 音频 engine 的安全终态机制不能被上层 shutdown 绕过 |
| GAMEPLAY-FACTORY-RAII-001 / GAMEPLAY-SIGNAL-ORDER-001 / MATH-INVERSE-RANGE-001 / AI-FSM-EXIT-001 / TASK-FAILURE-REPORT-001 | 集中修复分配失败、顺序、窄化、析构重入与失败可观测性 | 修边界而非重写模块；与既有 NAV-GRID-PMR-001 一起规划受影响验证 |
| PHYSICS-001 | Physics3D/Scene3DRuntime 已实现，接续当前基线的产品、installed consumer 与跨平台验收 | 不重复 rigid body/Character/contact/bridge 开发，见 [Physics3D](physics3d.md) |
| RUNTIME-GAMEPLAY-FOUNDATION-001 | 收口 State-owned scene loading、asset bundle、World entity auxiliaries、navigation/spatial/audio utilities 与 replay/prediction 的 Windows module gate，随后做真实 SDK 游戏消费闭环 | 本批已有 Debug 构建与模块结果；失败修复、UI 超时及原规划剩余能力见 [验证记录](evidence/runtime-gameplay-foundation-windows.md)，不把 foundations 视为全部路线图完成 |
| NAV-GAMEPLAY-002 | 世界坐标、地形成本感知平滑、跟随/Agent、共享 Flow field 已落地 | 39/39、Release SDK 安装与外部 consumer 通过；临时验证目录回收被执行策略拒绝，收尾状态见交接 |
| UI-002 | 收口 Windows UIA：tip 跨进程 gate 证据已固化；完成 Narrator/Inspect 人工金标后关闭 | 自动 HWND client gate + unit 已在 tip 复现；只剩操作员读屏/Inspect 清单 |
| UI-STUDIO-DESIGN | 收口 `Tina Studio Compact` 设计系统：Tonal 默认 Button、Primary/Danger/Tonal/Outlined/Text/Segmented recipes 与 Editor 旧 disabled-active 视觉移除已合并主线，单测/样例/Style visual gate 全绿 | 默认 role 翻转已进主线，视觉回归风险应尽快闭合；只剩 `RunUiStateFeedbackVisualGate.ps1` 需干净门禁机补跑 |

Now 的退出条件：可靠性项按各自触发条件修复并留下相应证据，错误/超时不提前释放 owner；
Physics3D/Gameplay3D 的已有实现不再与文档互相矛盾；没有未解释的 Accepted ADR/实现冲突。
UIA 继续要求可复现的外部 action 结果与 Narrator/Inspect 人工记录，Linux AT-SPI 单列不阻塞 Windows 收口。
视觉验收依赖可独占输入的门禁机；这些环境条件不应阻止独立源码缺陷的修复。
任何计划都不扩大用户的 compile-only、手动测试或运行授权。

## Next：产品验收、性能基线与新能力 lane

| Backlog | 目标 |
| --- | --- |
| PLATFORM-SIMD-001 | Windows x86_64 Debug 已编译 GameSDK、相关测试目标与 `tina_bench`。后续验收其余原生平台、WASM32 Scalar/SIMD128、低指令集回退、安装包架构配对与数值等价。用 `simd_pcm_v1` 和 `simd_math_v1` 做同机性能对照，目前没有运行结果 |
| SAVE-CONSUMER-001 | 一个真实游戏验证保存重进、备份恢复、显式修复、迁移和异步 Busy，而不是再扩充存储 API |
| DOC-CHECK-PATH-001 | 规范化文档检查器的显式根路径并识别 runtime target helper，避免误报掩盖真断链 |
| GAMEPLAY2D-001 | InProgress：`Scene2DRuntime` 实例化四种 authored resource 节点、固定每帧顺序，并经 `fixedUpdatePhysics()` 统一驱动 `Scene2DPhysicsBridge`（`step → applyTo → updateWorldTransforms`）；`tileMap()`/`tileLayers()` 暴露 resident 地图给 GridCollision/PhysicsSync/DirtyCache/picking，runtime 因此不可移动。ADR 0031 的 D1-D7 已全部落地。`samples/2d_authored_scene` 是 tests 之外第一个消费者：写出真实 `.tworld` → `loadWorld2DSceneFromFile` → `Scene2DRuntime` 全套，headless 无需 GPU，并以 `evidenceSchema 1` 接入 product-2d gate（29 个字段 JSON 数值比较 + fxOrigin + 落箱物理）。**证据（2026-08-27）：** `tina_physics2d_tests` 76/76（含 Scene2DRuntime 15）；authored-scene sample 300 帧 `status=ok`、exit 0、两次运行逐字节一致，60 帧亦通过。**待：** ADR 0030/0031 仍是 Proposed，待 maintainer 审阅 |
| NET-001 | 传输、HTTP/WebSocket、DNS 与可选 TLS 已实现，各连接/协议由 owner 主动 pump；DNS 用 IO worker。下一步对账当前基线 POSIX/TLS/installed consumer 与非 loopback 环境，历史结果见 [Network](network.md)，不再把 Windows 旧记录外推为“Linux 从未编译” |
| CORE-DIAG-001 | InProgress：Core/Editor 已有 opt-in first-report-only 文本故障报告；下一步关闭 Windows 非 ASCII report path、mandatory hook/file-open 返回语义、受控 fatal 矩阵与 Linux terminate/abort artifact。保持 terminal/non-recovery，不扩大为 minidump |
| ASSET-ID-001 | InProgress：versioned canonical root-relative 派生已替代 glTF exact-path legacy XOR（`3499f8ee`，`DerivedAssetId.hpp` version 2 由 glTF 与 media cooker 共用），project move、转位、`a.png`/`b.png`、长 locator 与跨 importer corpus 门禁已补齐。已记录 tag 复用隐患：`0x75`/`0x77` 各被两个 producer 共用，且实测从 hash 移除 `assetKind`/`channel` 不会让任何 asset 用例失败，故新 producer 必须选未占用 tag。**待：** 多 prim/texture/animation 的更大 corpus 与 Editor 产品级 reopen/工程根移动验收 |
| UI-MODERN-DESKTOP-001 | InProgress：TMD-00..07 已闭环；TMD-08 Desktop Shell reference 已实现单 root、五 band、三层嵌套 SplitView、正式 TabView、Menu/Dialog/Tooltip、Splitter、产品 icon atlas 与响应式档位，并通过自动工作流矩阵；真实 DPI 专用门禁已就绪，100%/150% 配对证据暂缓。TMD-09 的 2D/3D metrics 与 EditorApp Compact 迁移、TMD-10 OS scheme 接线已完成，并通过 2026-08-19 集中 build、Platform/Runtime/UI/Editor gate、产品 smoke 与 installed DesktopBootstrap consumer gate。TMD-11 已通过 `tina_bench_tests` 10/10 及 Static/Component/Style/Motion 0/64/1024 active-track 冻结 workload 确定性 gate，开发机墙钟保持 provisional，fixed-machine hard gate 由 PERF-002 跟踪；现待真实 100%/150% DPI 配对视觉与最终文档收口 |
| UI-003 | 跨 DPI/GPU 容差视觉门禁 |
| PERF-002 | 固定机 benchmark hard gate、多进程 median/MAD 与受审 baseline |
| EDITOR-E1-TILE-PALETTE | InProgress：Tileset cooked metadata 驱动固定容量 Tile Palette；统一 Editor tests/smoke 已完成，待手动多次选择/绘制验收 |
| EDITOR-E2-SETTINGS | InProgress：Editor 私有 UTF-8 settings 已持久化布局、吸附开关和最近项目；Preferences 已接入自动保存与三类吸附步长。主题切换及跨重启交互验收待完成 |
| EDITOR-E3-RECENT | InProgress：Start Center 与 File/Open Recent 已接入 Catalog switch 提交点；统一 Editor tests/smoke 已完成，待手动项目切换与失效移除验收 |
| 2D-EDITOR | 2D/3D Editor 产品闭环：四类 current-schema authoring document/file、bounded history、per-tab session、Save/Save As/dirty-close、Project Browser/New/Open + live Catalog switch、事务化 source import 与一步 PNG/JPEG/WAV 导入、Godot 式 Node registry/Hierarchy 拖放、`EditorNodePropertyOperations` 节点专属属性（含 Physics Body/Collision Shape Inspector）、TRS Inspector、viewport navigation/grid/gizmo/marquee、PlaySession、frame shortcuts 与 Line/Ellipse 视口视觉均已落地；旧 Components/Add/Remove 与空节点包装 API 已破坏式删除，实现明细与本轮证据见 [Backlog](backlog.md)。**2026-08-24 Windows 统一证据：** `tina_editor_tests` 112/112、`tina_editor_app_tests` 23/23、`tina_tests` 377/377；`TinaEditor.exe --auto-demo --frames=70` 的 2D/3D smoke 均 exit 0。**待：** 跨 DPI/GPU 视觉金标与 Linux `zenity`/`kdialog` 真实 dialog 产品门禁；完成前保持 InProgress |
| EDITOR-UI-UX-001 | InProgress：Project Assets 已接入 ASCII case-insensitive name/kind 搜索、All/2D/3D/Media 组合过滤、stable key/selection 与 Grid/List 固定 metrics（约 132x72 / 280x30）；Texture/Sprite 使用 cooked 缩略图，其他类型使用类型 icon fallback，并显示 secondary label/status slot 与 Missing 语义；Breadcrumb、Start Center、EmptyState、导入 Activity phase 文本、失败 InlineCallout、Retry/Open Output、双击按 AssetId 打开、anchored 右键菜单与稳定 AssetId 命令已接入；Source Imports 已为 `Kind | Source | Status` 三列（Source 约 190），并按稳定 AssetId 记录 `Queued/Preparing/Copying/Cooking/ReadyToCommit/Committed/Error`，只标记当前批次已知输出，Catalog commit 后补齐新输出并在项目切换时清理。GLFW 3.4 FileDrop 已经由 Platform→Runtime→Editor 有界链路覆盖 Windows、X11 与 Wayland ingress，把文件释放到 Project Assets 或活动视口都会自动导入资源，仅在可编辑 2D 视口放下单张图片且目标仍有效时会在导入提交后创建 Sprite2D；失败保留旧 Catalog。**2026-08-24 Windows 统一证据：** `tina_editor_tests` 112/112、`tina_editor_app_tests` 23/23、`tina_tests` 377/377，2D/3D 70 帧 smoke 均 exit 0。**当前限制：** 新资源在 worker 返回 validated outputs 后才获得 AssetId 级历史；标准 GLFW callback 仅提供最终 drop/release，没有 drag-enter/drag-over hover。**待：** Linux 构建/运行与真实产品拖放证据、Explorer 人工拖放，以及 Dark/Light、DPI、UIA、跨 GPU 视觉证据；完成前不得标记 Implemented |
| UI-PAINT-002-A | Done：`UIBoxPaint`/Canvas `SolidRect` 的 `UILogicalCornerRadii` 已沿 committed paint、border/inset/shadow 与 UI→Render bridge 进入已有 `UIPixelCornerRadii`；UI Showcase 以两个仅圆外侧角的相邻 Radio 和一个四角不同的 Canvas preview 固化 consumer。复用现有固定容量，失败保留旧 snapshot；2026-08-17 Windows gate：UI 672/672、Runtime UI 130/130、UI-Render 28/28、bgfx 111/111、bench 10/10，Showcase 120 帧 exit 0 |
| RENDER-LINES-001 | UI Line/Ellipse 原语与 Editor 视口 grid/gizmo/rotation ring 已落地，100%/150%/200% DPI 证据完成；剩跨 GPU 证据随 UI-003 关闭 |
| EDITOR-ANIM-EVENT-TIMELINE | Done：per-frame notify marker 显示、CRUD、tag/offset 解析、稳定排序、Undo/Redo 与 fail-closed 已落地；Editor tests 与 2D/3D 60帧 auto-demo gate 已闭环 |
| 2D-ANIM-EVENTS-PRODUCT | Done：product-2d 消费 `crossedEvents`；300帧 gate 固化 footstep/hit=`15/1`、overflow/unknown=`0/0`（字段现由 schema 29 继承） |
| TEXT-001 | InProgress：多行/grapheme/IMM32 已有历史 gate；2026-09-07 HarfBuzz/BiDi + 按需 MSDF/color + fallback、约束传递与 UIPanel 源码落地，统一 xhigh gate 见 [诊断报告](ui-text-msdf-report.md)。Linux XIM/Wayland、COLRv1/OpenType-SVG/词典断行与真机 IME 人工矩阵仍后置 |
| NAV-COOK-001 | Done：Cooked NavigationGrid2D v1、typed load、Editor bake/persistent overlay 与 product bit-exact 双路径通过统一模块/Editor/product gate |
| FX-ASSET-001 | InProgress：Fx2D v3、完整 recipe、typed dependency 与 Scene factory 已完成。`Fx2DAuthoringDocument` 的单测已补齐（2026-08-28：此前被记为「有单测」但实际零覆盖，同日新增 11 例并修掉两处 Create 缺陷 —— `historyEntryCapacity = 1` 会产出永久只读 document，以及极大容量令 `reserve()` 的 `length_error` 穿出返回 `Result` 的函数）。EditorApp 仍无可见 document tab/Inspector 消费面；GPU simulation 留 Later |
| PHYS2D-CHAIN | Done：static open/loop Chain、多 segment 生命周期/query 去重通过 Physics2D 49/49 与产品 ready gate |
| ASSET-SEC-002 | Done：glTF 之外全部 cooked payload 的资源炸弹/malformed 矩阵已补齐，`tina_asset_format_tests` 124/124、corpus 17/17、`tina_asset_tests` 312/312 |
| UI-MOTION-002 | Done：keyframe timeline、bounded `LayoutWidth`/`LayoutHeight`/`LayoutOffset` 与 atomic Layout/Hit/Paint publication；UI 28/28、Runtime facade 1/1、bench unit 10/10 及 paint/layout seed 0/1/2 通过 |
| UI-PERF-001 | Done；含 `ui_motion_v1` 在内的 UI workload 集已齐 |
| SDK-001 | Done：可安装 Tina Game SDK、版本化 CMake package 与外部 `find_package` consumer gate；ADR 0024 Accepted，pre-1.0 strict exact-version 正反 probe 已接入 |
| UI-FLOW-001 | Done；固定容量 Layer/Screen 栈、Back/Confirm/Menu Action Router、16 槽本地用户、Gamepad assignment、per-user 设备 revision 与 2D 产品已闭环 |
| UI-COMPONENT-001 | Done；标准 Behavior 独立 side store、phase-scoped bounded transaction、全池 reservation/counter 与 `ui_component_build_v1` 已落地 |
| UI-IMAGE-001 | Done；A Image/强类型 `UIIconContent`、B NineSlice 与 C 产品/失效/尺寸/`ui_image_nineslice_v1` 性能证据均已关闭；UIIcon 只在 authoring/语义层区分，复用 Image storage/资源链/atlas/GPU pipeline，不另建 Widget/Asset 系统 |
| UI-TOOLTIP-001 | Done；独立 Tooltip contract、显式 Anchor、Hover/Focus/Manual monotonic delay、Auto/flip/clamp、单 Window 独占、Ignore hit、输入/Anchor/Modal dismissal、committed metrics/失败回滚、HelpText fallback 与 Runtime facade 已闭环 |
| UI-VISUAL-COMPONENTS-001 | Done；Surface/Divider/Badge 强类型无状态视觉 profile 与 Switch 已落地；前三者复用普通 Element/Theme/paint，Switch 复用 Checkbox Toggle/input/action/capacity 并增加 track/thumb chrome、Switch semantics 与 UIA TogglePattern，无第二套 state/runtime/render pipeline |
| UI-MENU-001 | Done；独立 Menu/MenuItem recipes、固定容量 state/layout/input 模块、显式 Anchor、单 Window transient overlay 与 Popup 协调、Command/Check/Radio/Separator、四向 Auto/flip/clamp、Pointer barrier、Keyboard/Gamepad/accessibility 共享激活、Menu/MenuItem UIA、committed metrics 与 Runtime facade 已闭环 |
| UI-SPLITVIEW-001 | Done；强类型 SplitView/Splitter recipes、固定容量 state/layout/input 模块、三 direct child 同 root parts、横纵 orientation/minimum/fraction clamp、committed metrics、Pointer Capture/RangeInput keyboard、Slider semantics/UIA SetRangeValue、generation/root/capacity cleanup 与 Runtime facade 已闭环 |
| UI-TABVIEW-001 | Done；独立 TabView/Tab recipes、固定容量 state/layout/input 模块、完整 direct-child Tab/Panel pairs、四向 placement、Automatic/Manual activation、Pointer/Keyboard/Gamepad/accessibility 共享路径、TabList/Tab/TabPanel semantics、专属 `UITabPaint`、committed metrics 与 Runtime facade 已闭环 |
| UI-STYLE-001 | Done；StyleClass/ColorToken、reverse-dependency、imageTint、dirty metadata、showcase Integration、`RunUiStyleVisualGate.ps1` 已落地 |
| UI-MOTION-001 | Done；paint-only color/opacity/radius/visual-offset + reduced-motion + Style BackgroundColor reservation/activation + `ui_motion_v1` |
| METRICS-001 | Blocked：Runtime Metrics 固定容量 counter registry 首切片；[ADR 0027](adr/0027-runtime-metrics-registry.md) 为 Proposed，待 maintainer 确认关键决策（D1-D8）后开工，确认前不建立占位 API |

UI 框架主线按以下顺序推进；这是 UI lane 的依赖顺序，不阻塞 Asset、Render、UIA 等其他 lane 并行：

```text
UI-RANGE-INPUT-KEYBOARD Done
  (independent capability command + exact-control Down/Up latch; no spatial-focus state reuse)

UI-STATE-FEEDBACK Done (Windows Dark/Light visual gate 22/22)
  -> ADR 0023 Accepted (capacity/failure/performance contract)
  -> UI-PERF-001 Done
       |-> UI-IMAGE-001 A Done: Image/Icon + resolver/pin + RGBA ImageQuad + semantics
       |     -> B Done: NineSlice 1..9 quad atomic expansion
       |     -> C Done: product/failure/size adoption + ui_image_nineslice_v1
       `-> UI-COMPONENT-001 Done: complete pool reservation + ui_component_build_v1
UI-IMAGE-001 Done + UI-COMPONENT-001 Done
  -> UI-STYLE-001 Done
  -> UI-MOTION-001 Done

UI-FLOW-001 Done
  -> Layer/Screen stack + 2D Pause product path implemented
  -> Pause Back/Confirm Action Router implemented
  -> per-user input-device hints + 2D Primary-user Pause prompt implemented
  -> Pause Confirm routing + focused-control precedence implemented
  -> Base/Pause Menu routing + TextEdit-first printable P implemented
  -> fixed 16-slot local users + full-generation Gamepad assignment implemented
  -> reassignment/disconnect/reset routing and latch cleanup implemented
SDK-001 (independent packaging lane; does not wait for UI-FLOW-001)
```

`UI-IMAGE-001` 与 `UI-COMPONENT-001` 两条无直接依赖的 lane 均已完成：前者关闭 Image/强类型 UIIcon/NineSlice
产品与性能证据，后者关闭完整 component reservation/counter 与 `ui_component_build_v1`。汇合后的
`UI-STYLE-001` 与 `UI-MOTION-001` 也已完成：stylesheet imageTint、属性 dirty metadata、Integration/Visual
门禁、paint-only Motion 与 `ui_motion_v1` 均已落地。
`UI-RANGE-INPUT-KEYBOARD` 已独立关闭且不依赖 ADR 0023；已完成的 Image/Component 均未复制其输入状态。
`UI-PERF-001` 已完成，Component、Image、Style 与 Motion 均已扩展同一 counter/checksum 协议。
固定机绝对时间阈值仍由 `PERF-002` 冻结；在此之前 clean-frame rebuild、容量、
分配和 checksum 等确定性不变量可以阻断，开发机墙钟只报告 `provisional`。`UI-FLOW-001` 已关闭：
Layer/Screen、Action Router、多本地用户与设备提示都复用窗口级唯一 retained tree/focus，不引入第二棵 UI 树。
`SDK-001` package/consumer gate 已收口；后续新增公共 UI 切片仍需同步扩展 consumer gate，正式 supported
ABI tuple 的 artifact/API/symbol baseline 与 previous-object probe 作为 release checklist 独立跟踪。

## Later：扩展能力

- Physics3D runtime joint/compound/mesh shape/CCD、碰撞过滤与运动学目标已有实现；后续为 Prefab/Scene bridge authoring 接入与产品、跨平台及性能验收，见 [核心扩展记录](evidence/core-runtime-extensions-windows.md)；
- `UI-PAINT-002-A` 已完成逐角 Retained box/Canvas chrome；后续另行推进 rounded/stencil 子树 clip、backdrop/blur、per-corner Motion 与更完整的视觉效果；
- Back/Confirm/Menu 之外的任意产品 action-id；
- 仅在标准 Behavior 不足时评估 startup-only 自定义 Behavior SPI；
- Linux AT-SPI adapter 与真实辅助技术验收；
- Linux Editor native dialog 定向编译与 `zenity`/`kdialog` 真实产品门禁（Windows/Linux adapter 与 Editor authoring/保存/导入闭环均已落地，明细见 Backlog `2D-EDITOR`）；
- Linux 原生 XIM/Wayland IME 与文本输入平台矩阵（`TEXT-001` Windows IMM32 自动接线之后）；
- FX GPU simulation（`FX-ASSET-001` 完成 asset/editor 化后评估）；
- 跨 GPU golden（transparent pass 有独立历史证据）。**3D post-process 不再是未实现项**：内建 GPU chain 与 Shader v5 自定义 PostProcess 已接通，当前运行/Visual 验收由 `RENDER-POST-002` 与核心重构交接跟踪，不再沿用旧的 bgfx 全部拒绝非空 chain 描述；
- layout whitelist 扩展，以及 loop/seek/pause/repeat/yoyo/completion callback、spring/inertia 等高级 Motion playback；
- per-instance static MeshRenderer3D LOD 已实现，SkinnedMeshRenderer3D LOD 与剩余 instancing 扩展（static/skinned sphere-frustum culling 已在 resolver 前完成；opaque static 当前仅对 mesh/material/submesh/doubleSided 相同的连续 item 合批并以 bgfx instanced draw 提交，transparent static 与 skinned path 仍逐 item draw）；
- AssetBundles、catalog patch、cache trim 与 LRU 源码已实现，统一 gate 待执行；network Asset 下载、验证和安装策略仍未实现；
- 玩法脚本（`SCRIPT-001`，[ADR 0045](adr/0045-script-module-boundaries.md) Proposed）。只做 Luau；脚本是 `IGameState` 的客人，不是第二套引擎。`require` 走 cooked 依赖图（与 Fx2D 同类），宿主 API 白名单默认拒绝。确认前不占位、不引入 VM。进入 Next 的条件是真实产品需要「不重编 C++ 也能改控制流」，并带上容量、失败语义和验收命令；
- 移动端（Android/iOS）平台后端（`MOBILE-001`，[ADR 0032](adr/0032-mobile-platform-contract-boundaries.md) Proposed）。后端本身只有 7 个纯虚；成本在六个桌面契约上（单 pointer、指针位置永久存在、native surface 不变、poll 线程==渲染线程、只有三个 renderer、preedit 由应用控制）。**切片 A 已完成**（2026-08-28 更正，此前写作最大单项前置工作）：pointer presence（`3569f0b4`）、多点触控路由（`4ec987a9`）与 per-pointer cancel 作用域均已在桌面落地并有单测，`UIVirtualStick` 是首个真实多点消费者，故前两个契约已不再是阻塞项。per-pointer cancel 补的是 presence 与多点之间的接缝：平台此前能报「某根手指抬起」，而 UI 只能全量取消八个 slot —— 在触摸设备上一根手指抬起会让另一根丢掉控件。剩余四个契约与后端实现仍待 ADR 0032 的 D3（`run()` 保持阻塞还是改外部驱动 `tick()`）定论，未定则 iOS 无法开工；切片 B 的三项（surface 重建事件、软键盘 show/hide 与遮挡矩形、Metal/ESSL shader profile）经核实**均为零实现**。**更正（2026-09-01）：** 上一句整句**已过期**（原文保留）。①**D3 已于 2026-08-28 定案**：maintainer 选择外部驱动，`EngineHost::start()`/`tick()` 已落地（`include/tina/runtime/EngineHost.hpp:50-51`），`run()` 变 `while` 封装故 75 处调用点零改动，ADR 0032 的 D3 行已记为「已定」；iOS 的形态阻塞因此解除。②**切片 B 三项已全部完成**：C3 surface 重建走 `nativeBindingRevision`（另立 [ADR 0034](adr/0034-native-surface-rebind.md)）、C5 ESSL/OpenGLES profile 与查表、C6 软键盘 show/hide + 宿主上报遮挡高度 + preedit 四阶段映射（`AndroidCompositionSession`）。③**Android 后端已在模拟器实机运行**（非仅编译）：`src/platform/android/` 实现全部 7 个纯虚，JNI 桥 + AGP 工程产出可安装 APK，`tina_platform_android_tests` **80/80 在 `emulator-5554`（Android 36 x86_64）实机通过**，触摸/按键/文本/preedit 四条输入链与旋转、后台前台循环下的 surface rebind 均端到端跑通。逐轮证据见 [Backlog](backlog.md) `MOBILE-001`。**2026-09-06 手柄源码更新：** Android `InputDevice` / iOS `GCController` 已接入共用的有界队列与 generation 状态机，包含按钮/摇杆/扳机、hat 去重、热插拔、挂起和溢出重同步；原生输入进入既有 UI/ActionMapper。新增测试源码已接线，尚无本批执行或真机证据，`MOBILE-001` 仍为 InProgress。**更正（2026-09-05）：** 本行此前写作「**iOS 一行未写**（仓库内无任何 iOS 平台代码，`.mm`/`CADisplayLink`/`CAMetalLayer` 仅出现在 bgfx 第三方示例里），故「移动端」目前实际只等于 Android」，**整句已过期**：`src/platform/ios/` 有 `IosPlatform`/`IosSession`/`IosInputBridge`/`IosCompositionSession` 实现并经 `src/platform/CMakeLists.txt:40` 注册；`ios/app/` 四个 `.mm` 里 `TinaViewController.mm:82` 建 `CADisplayLink`、`TinaMetalView.h:9` 是 `CAMetalLayer` 视图；`tests/platform_ios/` 四个测试文件在每个宿主上都编译。iOS 尚缺的是**真机验收**，不是代码。同期 `design-freeze.md` 的「Metal 仍未做」亦已过期：`cmake/TinaBgfxEmbeddedShaders.cmake:59` 追加 `mtl|ios|metal` profile，注释记 2026-09-03 已验证 11 个 shader 全部 cook 通过；真实设备上的 Vulkan 路径未验证（模拟器 `vulkan.ranchu.so` 驱动崩溃，只跑通 GLES）；候选窗跟随需人工验收（归 `TEXT-001`）；移动端资源打包与 CI 明确不在范围。ADR 0032 整体仍为 **Proposed**（D3 单点已定案）。

Later 项进入 Now 前必须先补清楚产品场景、容量边界、失败语义和验收命令，不能只按功能名称开工。

**2026-09-11 手柄验收校准：** 上述 `MOBILE-001` 段落中“新增测试源码已接线，尚无本批执行”是历史快照，
不再代表当前状态。手柄源码已完成；Windows `tina_platform_glfw_tests` **63/63** 与 `tina_tests` **698/698**
全通过；Android Java 编译与 API 24 arm64 最小 JNI 交叉编译已通过并成功链接 `libtina_android.so`。
完整 Android APK/native 构建因 D 盘空间不足在 HarfBuzz 阶段停止，iOS 真机仍受 Windows 无 Xcode/Apple SDK 限制；
剩余只是真机双手柄、热插拔、后台恢复和跨输入源共存证据。

## Done：已关闭工作

| 阶段/任务 | 完成结果 |
| --- | --- |
| EDITOR-SOURCE-PUBLISH-001 | 导入切换后在后台复核并保存项目指针，退出时等待保存结果。见[验证方法](testing.md#editor-导入指针后台发布) |
| EDITOR-SOURCE-CLEANUP-001 | 资源发布与文件清理分开执行，等待收尾时保留项目锁和场景预览。见[验证方法](testing.md#editor-导入发布后的后台清理) |
| EDITOR-SOURCE-READY-001 | 工作区接收导入结果时无需逐项遍历全部单元和输出。见[验证方法](testing.md#editor-导入结果后台校验) |
| EDITOR-SOURCE-RETIRE-001 | 大项目替换资源或干净复用后，工作区可将已替换的列表和请求交给后台释放。见[验证方法](testing.md#editor-导入提交后释放旧数据) |
| EDITOR-SOURCE-HISTORY-001 | 导入发布、干净复用和取消时工作区无需重新排序全部来源记录。见[验证方法](testing.md#editor-导入来源索引与批次状态) |
| EDITOR-SOURCE-BROWSER-001 | 导入候选带有 Project Assets 索引，切换重试无需重建条目。见[验证方法](testing.md#editor-后台构建导入资源列表) |
| EDITOR-SOURCE-STAGING-001 | 工作区在预检通过后发起后台事务准备，取回项目锁和校验结果后才启动复制与烘焙。见[验证方法](testing.md#editor-后台导入事务准备) |
| EDITOR-SOURCE-PREFLIGHT-001 | 工作区按帧接收后台路径检查结果，预检通过后才开始导入事务。见[验证方法](testing.md#editor-后台导入路径检查) |
| EDITOR-SOURCE-PATHS-001 | 临时项目和已有项目共用批量导入路径检查，减少工作区线程重复解析。见[验证方法](testing.md#editor-批量导入路径检查) |
| EDITOR-SOURCE-INGRESS-001 | 项目原文件和外部媒体副本共用每帧 64 项的复核预算，覆盖新导入和缓存复用。见[选中原文件的提交复核](testing.md#editor-选中原文件的提交复核) |
| EDITOR-SOURCE-WATCH-001 | 自动扫描与手动导入同时发生时，按最新清单补齐遗漏的原文件。见[扫描期间切换导入清单](testing.md#editor-扫描期间切换导入清单) |
| EDITOR-FRAME-PROFILE-001 | 编辑器性能报告保留超过模拟时间上限的长帧，可核对同一帧的导入、场景提取、UI 更新和呈现耗时。见[长帧报告验证](testing.md#editor-长帧报告验证) |
| AUDIO-IMPORT-FRAMES-001 | 修复流式 Opus 尾音截断和额外静音。已有项目重导入时保留资源 ID 与存储设置。见[帧数验证](testing.md#流式音频帧数验证) |
| AUDIO-IMPORT-CANCEL-001 | 取消长音频导入时，后台在 Opus 编码和回读校验的分块边界停止，随后回滚并释放项目锁。见 [验收记录](testing.md#流式音频导入取消实测) |
| EDITOR-CANCEL-LATENCY-001 | 点击取消后可继续查看原场景。后台完成文件清理和事务回滚后恢复导入、切换项目和 Play。退出仍需等待后台任务结束。见 [取消验收记录](testing.md#editor-导入取消实测) |
| RENDER-002-TRANSPARENT | Material/Scene/Prefab/RenderScene/Null/bgfx 的显式 `Opaque`/`Blend` 与统一 static/skinned back-to-front 全序已贯通；pass 固定 CSM×4→Spot→Point×6→Opaque3D→Transparent3D→Sprite2D→UI。2026-08-15 schema 16 集中 Windows gate 的11个 GoogleTest executable、300帧主 sample、透明 on/off RGB 差分及既有 IBL/skin-animation/point-shadow A/B 全部通过，raw capture 已回收 |
| 3D-SKIN-001 | A1-A4 已关闭：SkinnedMesh/AnimationClip3D wire/cook/typed、joint remap、`SkinnedMeshRenderer3D`/`Animator3D` CPU pose、packet-local palette 与 bgfx GPU skinning 贯通。2026-08-14 schema 15 集中 gate 的11个 GoogleTest executable 全部 exit 0；300帧固定 total/static/skinned mesh=`3/2/1`、joints=`2`、skinned Prefab instances=`3`、pose changes=`300`、packet fingerprint changes=`299`；30帧 skin on/off fingerprint 各自稳定且跨模式不同，RGB L1 达到门槛 |
| 2D-ANIM-EVENTS | SpriteAnimationClip 收敛为唯一现行 schema v2 notify events（非零 u32 tag + u16 定点帧内 normalized offset，每帧64/单 clip 16384 上限）；recipe `#tag@offset` 后缀；`SpriteAnimator2D::update()` 零分配上报 `crossedEvents`（半开区间、Once 终点闭合、PingPong 镜像反向、overflow 截断）；v1 拒绝无迁移 |
| 2D-SERIALIZATION | World2D snapshot 唯一现行 schema v5（464-byte entity record，含 SpriteRenderer2D 自定义 shader `AssetId`，固定容量 UTF-8 节点名）（32-byte header、256-byte entity，含 SpriteAnimation 绑定；4096 entity/4 MiB gameplay blob 上限）；capture 确定排序并拒绝3D有损写入，restore 全量预检、失败 subtree rollback；旧 schema 拒绝 |
| 2D-TILEMAP-PRIORITY-GEN | 同 chunk demand 聚合最高 priority 并按确定顺序消费 IO budget，不抢占已 dispatch IO；Editor 从 visible object layer 生成 bounded spawn plan，经 game-owned encoder 单次发布 World2D gameplay revision |
| 2D-NAV | 独立 `Tina::Navigation2D` 的 immutable weighted grid、generation blocker/revision、确定性四向/对角同步/分步 A*、严格/允许切角、path cost 与 TileMap exact material-cost/property Rectangle 转换已落地；`PhysicsNavigationSync2D` 将显式注册的 Physics body-local AABB 按权威 transform 保守栅格化为动态 blocker。当前 product-2d schema 29 的静态 Cooked grid 记录 solid/rectangle/blocked=`11/0/11`、weighted/max-cost=`1/5`，运行时 crate blocker 使 registered/published=`1/1`，基础/动态/严格/切角 path cells/cost=`5/40`，独立 weighted path=`7/60` 且绕开高代价 cell，并保留单步推进、取消与 revision/mutation=`10/2` |
| ASSET-002 | manifest watcher hint + revision polling、immutable Catalog/import planner、fresh-stage validation、current-only import state/provenance、mixed dirty-unit executor 与 all-clean 零改写复用已落地；`reloadCatalog()` 以双驻留 CPU generation staging 和显式 Sprite/Mesh participant prepare/commit 原子发布 Catalog/index/active GPU binding，active frame 与 prepare failure 在发布前全局回滚，旧 Lease/GPU owner 保持可重试 retirement |
| UI-RANGE-INPUT-KEYBOARD | capability-shaped Decrease/Increase command、Keyboard Arrow/Gamepad D-pad Runtime 映射与 fixed-capacity exact-control Down/Up latch 已落地；Slider 调值复用 Pointer/UIA 的量化 mutation/callback，read-only/边界值不修改、不误触发空间焦点且 Gameplay transition 保持可见 |
| UI-STATE-FEEDBACK | Slider、Checkbox/RadioButton、List/Tree 与 TextEdit 复用唯一交互/焦点状态源并完成 stale-state 清理；Windows MSVC/bgfx/FreeType Dark/Light 产品门禁22项差分检查全部通过，证据见 [UI-STATE-FEEDBACK Windows Evidence](evidence/ui-state-feedback-evidence-windows.md) |
| UI-ELEMENT-AUTHORING / ADR 0022 | authoring 统一为 descriptor/recipe `createElement()`；Flex/Overlay、committed content placement、显式 Semantics/Merge/Exclude、Theme role/override reset、固定容量 build transaction 与 bounded Canvas `SolidRect` 已落地；公开 `UIWidgetKind`/create-by-kind surface 删除；UI/Runtime UI/UI-Render/FreeType/UIA/bgfx 直接测试、Showcase Dark/Light smoke/capture、2D/3D smoke 与 UI-003 baseline gate 通过 |
| M0～M5 | C++23 构建基线、设计审计、ADR 与依赖方向建立 |
| M6 | Headless Runtime、`EngineHost`、`IGameApplication`/`IGameState` 生命周期 |
| M7 | Platform/Input、WindowSurface、Desktop/bgfx、Retained UI 核心与 UI DisplayList |
| M8 | generation Scene World、Transform 与 2D extraction |
| M9 | 3D extraction、bgfx Opaque3D/Sprite2D fixture |
| M10 | Catalog/Cooked、AssetSystem、Handle/Lease、Task、GPU upload、TileMap 与正式 2D sample |
| M11 | Physics2D、Audio/miniaudio、UI 设置/文本、StaticMesh/Material/Prefab/glTF 3D 产品路径 |
| M12 | Legacy `Tina.exe`、旧横版 2D、旧 UI 产品图与 `src/vnext` 前缀删除 |
| DOC-001 | README/架构/设计/构建/测试/任务职责重组完成，Backlog 成为未完成工作的唯一明细，一致性扫描通过 |
| 2D-TILEMAP-LAYERS / N1 | TileMap schema v2 有序 tile/object layers、非零唯一稳定 ID、visibility/UTF-8 properties、point/rectangle；recipe 单一显式 block 语法；runtime render/chunk/collision 显式 layer ID；sample 消费 layer 30 的 object 101/102；发布前验证 Tileset dependency/localId |
| 2D-PHYSICS-EXPAND / N2 | Body/Shape/Joint 独立 generation；Box/Circle/Capsule 与多 shape/body；sensor enter/exit；Distance joint；body 级联 retirement；TileMap bridge 与产品 sample 迁移；模块测试及 300 帧 sensor/joint 证据 |
| 2D-PHYSICS-CHUNK-COLLIDER | TileMap→Physics 收敛为 `TileMapPhysicsSync2D`：per-resident-chunk static collider、确定性 greedy rectangle 合并、residency/revision 增量同步、staged-then-retire 事务与失败保留旧 collider、`Create()` 后稳态零分配；逐 cell 同步 API 已删除。product-2d `physicsStaticBodies=1`（11 solid cell → 2 box shape），字段由 evidence schema 29 继承 |
| RENDER-001（全部子切片） | Opaque3D lighting/shadow/tangent/IBL 已闭环：`Mesh3DLightingDesc` 有界 0..4 directional + 0..8 point + 0..8 spot；point/spot influence sphere 在容量检查前按 active `PerspectiveCamera3D` frustum cull；固定4级联 CSM、单 SpotLight shadow、单 PointLight 六面 shadow 与 startup-only `ShadowMapExtentConfig`（`[128,4096]` 内2次幂，默认 `1024/1024/512`）；StaticMesh v1 固定 P3N3T4UV2 与 signed-scale-correct TBN；EnvironmentMap v1 + Cook-Torrance GGX split-sum IBL；product-3d resize 以实时 framebuffer extent 驱动 aspect 与 light frustum。当前字段见 product-3d schema 16；历史 schema 5/6/7/8/12/15 只在 git history |
| 2D-LIGHT N1-N5 | 0..8 committed `PointLight2D` + ambient + 0..32 `ShadowOccluder2D` segment；resolved/pixel-snapped `Camera2D` 精确 circle-vs-rectangle culling（occluder 不裁剪）；source radius 0 为硬阴影、正值为固定成本 normalized-depth 连续 penumbra；Sprite2D optional weak normal Texture2D 经独立 resolver 进入 packet-local ref，`(base, normal)` 连续 batch 与 derivative TBN 贯通。当前字段见 product-2d schema 29（继承 16..19）；**待**：跨 GPU lighting exact golden |
| 2D-INPUT-ADV / N3 | Runtime 单一 unified binding 覆盖 digital/analog value、deadzone/scale、两种合成、多手柄、UI suppression 与 next-frame transactional rebind；本轮测试执行结果以最终验证记录为准 |
| 2D-TILEMAP-STREAM | TileMap v3 stream root + 独立 deferred TileMapChunk；固定容量 Camera/layer demand、request budget、cancel/unload、lease 与 transactional capacity；resident generation 贯通 dirty cache；产品 sample 每帧推进 visual/collision residency |
| 2D-TILEMAP-LRU | retain window 作为 optional cache；按成功 demand update 时位于 load window 的 recency 自动淘汰，读取不 touch；desired 强需求超 capacity 仍 transactional |
| AUDIO-RESIDENCY-001 | AudioClip v2 MemoryPcm / EncodedStream；owner-thread EncodedPcmStreamer；v1 拒绝；SDK 0.5.0 |
| 2D-AUDIO-ADV / N7 | voice gain/pitch/pan/fade、transient one-shot retirement；Create 固定预分配的 bounded PCM stream、owner-thread atomic submit、EOF/underrun/cancel、terminal backpressure/debt、generation 与 shutdown realtime gate；产品 sample 以 owner-thread deterministic mix 验证 stream，miniaudio callback 由 adapter tests 验证 |
| 2D-FX / N8 | Scene standalone `ParticleSystem2D` / `Trail2D`：Create 唯一持久 PMR 分配、固定容量与单调不复用 stable key；固定 seed 粒子、事务式 burst/update、trail anchor/break/独立 lifetime/width age interpolation；product-2d schema 9 结构化与像素证据 |
| RUNTIME-SHUTDOWN-DEADLINE / N9 | `ITaskSystem::shutdownAndJoinFor` 有界等待、invalid 无状态变化、timeout ownership retention/retry；`EngineHost` 使用配置 deadline，失败先写 Diagnostics 再 terminate，不继续析构 owner |
| ASSET-HANDLE-SCENE | A1-A6 与 N16.1-N16.4 全部完成；Scene/Prefab/FX/TileMap 只持 weak Handle，Render item 只持 packet-local ref，Sprite2D/Mesh3D resident ownership 与 retirement 均收敛到 registry + AssetSystem |
| UI-SHOWCASE / PRODUCT-2D / PRODUCT-3D | 独立20控件 showcase、product-2d Scene Explorer TreeView 与 product-3d Asset ListView/Scene TreeView 统一使用继承式产品 Theme；Button pressed/focus/elevation 层级、Dark/Light 事务换肤、实际 Slider/Checkbox 状态联动、FreeType client capture 与结构化生命周期证据成立 |
| UI-DEEP-TREE | 50,000 层 retained tree 的 structure/layout/hit/paint publication 与 subtree destroy 使用非递归路径；popup publication 不再对每个节点重复回溯祖先链 |
| UI-002-ACTION | 平台中立 `UIAccessibilityAction` seam 完成 Focus/Invoke/Toggle/SetRangeValue/SetTextValue；owner-thread dispatch 保留正常控件 callback，并对 stale、disabled 与 kind 不兼容目标 fail closed（`7d84ae67`） |
| UI-002-CONTROL-PATTERNS | Windows UIA 完成 Invoke/Toggle/RangeValue/Value pattern、跨线程 HWND action dispatch 与 provider snapshot 生命周期门禁；对应 UI/UIA 单测落地（`e82f1aaf`） |
| UI-002-EXTERNAL-HWND-GATE | `RunUi002UiaGate.ps1` 由独立 Windows UI Automation client 连接真实 showcase HWND，自动验证属性/fragment、四类 control pattern action 与 `WM_CLOSE` 正常退出，并输出 schema 1 JSON；不声称 Narrator 合规（`e82f1aaf`） |
| TEST-003 | bgfx + FreeType 图同轮运行11个 Core/Scene/Asset/Render/UI/UIA GoogleTest executable 和300帧 product-3d；2026-08-15 schema 16 统一验证 glTF/PBR、skin witness、Animator3D CPU pose→packet palette→bgfx GPU skinning、IBL、CSM/Spot/Point shadow、surface aspect、responsive UI、lighting snapshot、资源 retirement、packet-local resolver、retained UI，以及独立 Blend Material、双 static transparent witness、统一 static/skinned back-to-front checksum 与 transparency on/off RGB L1 |

“M12 Done”只表示产品删除完成，不自动证明后续 Linux、PBR、accessibility 或 benchmark 门禁；
其中 Linux tip 已由 TEST-001 另行关闭，其他剩余工作继续由 Backlog 跟踪，不再扩写 M12 历史清单。

## 产品门禁视图

| 门禁 | 当前结论 | 下一关闭点 |
| --- | --- | --- |
| 2D product | TEST-002 保留 schema 23 的历史同轮证据；当前 sample/gate 已升级到 schema 29。TileMap v3 每帧 demand/pump/commit visual=10 与 hidden collision=20，gameplay objects=30 留在 root；Navigation2D 从 collision/gameplay layer 派生静态 immutable weighted grid，solid/rectangle/blocked=`11/0/11`、weighted/max-cost=`1/5`，`PhysicsNavigationSync2D` 每次 Physics step 后把 crate 的权威 transform 同步为动态 blocker，sync/add/update/remove=`301/1/5/0`、registered/published=`1/1`；基础/动态/严格/切角 path cells/cost=`5/40`，weighted path=`7/60` 且绕开高代价 cell，并保留单步 expanded=`1`、revision/mutation=`10/2` 与取消终态；World2D snapshot 以唯一现行 schema v5 保存节点名称、stable hierarchy、五类2D组件（含 SpriteAnimation binding）、稳定 AssetId（含 SpriteRenderer2D 自定义 shader）与 game-owned blob，464-byte named entity record，旧 schema 拒绝且 restore 失败全量 rollback；CameraFollow2D 负责 dead zone/限速/world clamp 与 presentation interpolation；retain-window LRU、Advanced input、World/Particle/Trail weak Sprite Handle、TileMap weak Tileset Handle 已完成；Physics2D 已覆盖 Box/Circle/Capsule/ConvexPolygon/Chain 与 Distance/Revolute/Prismatic，产品断言 sensor enter/exit、Chain 和三类新增 shape/joint ready 字段；TileMap→Physics 已收敛为 per-resident-chunk static collider + greedy rectangle 合并 + residency/revision 增量同步，产品 `physicsStaticBodies=1`（11 solid cell → 2 box shape）并在 State 退出时证明 collider 全量退休；Sprite2D base/optional-normal 都使用 packet-local `FrameResourceRef`，fixed-capacity registry 唯一拥有 resident Lease/GPU/binding；schema 29 继承 schema 19 的 normal-map、双灯双遮挡、authored/committed/culled=`3/2/1` 与 soft/hard 差分，并保留 UI Flow base/pause Screen push/pop、Back/Confirm/Menu、Primary 用户设备 revision、Dark→Light→Dark、Scene Explorer TreeView、`texturesUploaded=3`、3份 owner/retirement handoff、ledger Released 与四类 resolver hits，以及 notify 消费计数、Cooked/live Navigation bit-exact、Catalog Fx2D `0/10/10` 与 Chain ready 证据 | 跨 GPU lighting exact golden、FX GPU simulation与高级约束 |
| Linux tip | Docker GCC13 + Clang22（含 sanitizer）已复验（TEST-001） | 可选 Wayland |
| UI product | 20控件独立 showcase、Dark/Light 实时换肤、Button hover/pressed/focus/disabled 反馈、product-2d Scene Explorer TreeView 与 product-3d Asset ListView/Scene TreeView 均有结构化与 Windows FreeType 视觉证据；authoring 已统一为 descriptor/recipe `createElement()`，Showcase 普通页面使用 Flow/Flex；Semantics/Theme role/reset、bounded build transaction、Canvas `SolidRect` 与统一 RoundedRect 已关闭；Image/Icon 的 root-scoped resolve/pin/RGBA ImageQuad 链路与 Canvas NineSlice 原子展开已完成；Showcase 已接入 icon-only/图文 Button、Inventory thumbnail、NineSlice panel、Dark/Light atlas/sampling 视觉和逐帧结构化证据，以 lifecycle mode 覆盖 atlas invalidation、unavailable 与 missing resolver 连续 skip，并以 6-case size matrix 覆盖 Dark/Light × 1x/1.25x/1.5x client footprint；`ui_image_nineslice_v1` 关闭 `Q=5096/U=64/B=1000`、resolve/pin/dedupe/high-water/allocation/checksum；Component 完成全池 reservation/counter 与 `ui_component_build_v1`；Style/Motion 完成 imageTint、Visual gate、persistent BackgroundColor reservation/activation、`ui_motion_v1`，以及 typed paint/bounded-layout timeline 与统一确定性 gate；`Tina Studio Compact` 按钮层级（默认 Tonal、Primary/Danger/Tonal/Outlined/Text 与 Segmented=RadioButton role）及 Editor 旧 disabled-active 视觉移除已合并主线（UI-STUDIO-DESIGN，state-feedback 视觉门禁待干净门禁机补跑） | OS 级 DPI 与跨 GPU 金标由 `UI-003` 跟踪 |
| UI accessibility | 平台中立 action seam、Windows UIA Invoke/Toggle/RangeValue/Value patterns 与真实 showcase HWND 跨进程自动 gate 已落地；gate 可输出属性/fragment、action 结果和正常关闭的 schema 1 JSON | 固化当前 tip 的带日期 gate 结果并完成 Windows Narrator/Inspect 人工金标；Linux AT-SPI 由 `UI-002-LINUX` 独立跟踪 |
| 3D product | 双静态 mesh + authored/MikkTSpace tangent + 唯一 P3N3T4UV2 + Resources-owned AssetSystem + Prefab/Scene weak mesh/material Handle + engine-provided、State-owned Mesh3D registry + packet-local geometry/material resolver、Mesh/Material/共享 Texture 统一 owner、原子 material bundle、baseColor/MR/normal 贴图采样、material factors、Cook-Torrance GGX + cooked EnvironmentMap split-sum IBL、World DirectionalLight3D/PointLight3D/SpotLight3D→逐帧 RenderScene snapshot、point/spot influence-sphere culling、固定4级联 CSM、固定单 SpotLight shadow、固定单 PointLight 六面全向 shadow、startup-only shadow extent 与 deterministic pass scheduler 已有证据；schema 15 的 SkinnedMesh/AnimationClip3D、Animator3D CPU pose、packet palette、GPU skinning、固定2-joint/3-instance witness 与 skin-animation on/off RGB 差分已于2026-08-14集中 gate 闭环；schema 16 的显式 Opaque/Blend、统一 static/skinned back-to-front 排序、Transparent3D straight-alpha/depth-less-no-write、不投 shadow但接收 lighting/shadow/PBR/IBL、双 static witness 与 transparency on/off RGB 差分已于2026-08-15闭环，并继承实时 surface/camera aspect、responsive UI、lighting、IBL/shadow、3 Mesh/4 Material/3 Texture handoff、weak handle 失效、ledger Released、Asset ListView/Scene TreeView 与 Dark→Light→Dark | post 与跨 GPU golden 后置 |
| Runtime stack/packet | stack/commands/policy、FramePin present-return CPU completion、Texture/Mesh AssetLease-backed retirement 与 EnvironmentMap GPU-owner readback retirement，以及 Task timeout/retry + Host-enforced TaskSystem worker-exit/join deadline 已落地 | 产品 sample 暂停演示；通用 GPU submission fence 非当前 Runtime 契约 |
| Asset/Cooker | multi-mesh 产品 E2E、baseColor/MR/normal Texture2D cook、外部 URI 安全；TileMap v3 root/TileMapChunk v1 + eager Tileset/deferred chunk dependency/localId 发布前验证及 retain-window LRU；chunk demand priority 聚合与 Editor spawn plan 生成；resident TileMap 到 Navigation2D immutable weighted 数据的 exact material-cost 原子派生；独立 NavigationGrid2D v1 cook/typed load/Editor bake overlay；SpriteAnimationClip v2 notify events cook（`#tag@offset` recipe）；Fx2D cook/typed dependency/Scene factory（历史证据为 v2，当前 schema 为 v3）；ASSET-002 watcher/revision、增量 Cooker 与 CPU/GPU resident reload transaction 已完成 | 五项 2D 任务统一 gate、更完整资源炸弹矩阵、Asset cache/LRU、Bundle/Patch 与 network Asset |
| Audio | `2D-AUDIO-ADV / N7` 已完成；Windows product-2d 以 owner-thread deterministic mix 验证 bounded stream，miniaudio callback/mixer 与 lifecycle 由 adapter tests 验证 | Linux、真实设备质量/延迟/切换与 callback benchmark |
| Legacy retirement | 产品源码/target 删除完成；vcpkg legacy feature、EASTL/compatibility 与剩余迁移 shim 扫尾完成 | 仅保留 `TINA_BUILD_LEGACY=ON` FATAL 拒绝开关 |
