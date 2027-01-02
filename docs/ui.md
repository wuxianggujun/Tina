# Retained UI

当前产品 UI 位于 `include/tina/ui` 与 `src/ui`。旧 Legacy UI 产品图已删除，但这两个目录是 vNext
正式实现，不得作为 Legacy 残留移除。架构决策见 [ADR 0011](adr/0011-retained-ui.md)、
[ADR 0021](adr/0021-runtime-ui-startup-capability.md)和
[ADR 0022](adr/0022-ui-element-authoring-and-layout.md)和
[ADR 0028](adr/0028-ui-fixed-capacity-grid-layout.md)以及
[ADR 0029](adr/0029-ui-layout-debugger.md)。当前实现与下一阶段框架演进的分界见
[UI 框架设计](ui-framework.md)和 Accepted [ADR 0023](adr/0023-ui-extensibility-style-paint-motion.md)。

容量政策见 [ADR 0052](adr/0052-demand-driven-memory-policy.md)：下文 fixed-capacity 是现有 storage 的实现事实，不是 UI 的永久约束。目标是按需增长与安全提交，保留 owner/generation/借用寿命，不要求所有 UI 规模预先猜定。

## 当前能力

| 领域 | 已实现 |
| --- | --- |
| 所有权 | per-window `UIContext`、generation/owner-aware `UINodeId`、move-only `UIRootOwner` |
| Authoring | `UIElementDescriptor` + `make*Element` recipes、组合 Semantics、StyleRole/override reset、固定预算 build transaction；Surface/Divider/Badge/Switch 是强类型第一方 profile；IconButton/FormField/Dialog 是固定预算多节点 composition profile；25 个 Godot-style 容器、图片和方向控件 profile 复用 Flex/Grid、Image/NineSlice 与既有行为状态；旧 create-by-kind 与公开 `UIWidgetKind` 已删除 |
| Tree | Root/Panel/Modal/Label/Button/Checkbox/Slider/ProgressBar/RadioButton/TextEdit/ScrollView/Dropdown/Popup/Tooltip/Menu/MenuItem/DropdownItem/ListView/TreeView/VirtualGridView/DataGrid/SplitView/Splitter/TabView/Tab，固定容量 mutation |
| Layout/Content | Flex/Grid container 与 item 分离、Flex 子项 `NoWrap/Wrap`、固定8x8 `Px/Auto/Fr` Grid track、基于直接父 content width 的 bounded responsive rules、Flow/Overlay placement、logical pixel、可选 axis-aligned border-box descendant clip、committed content placement、Tooltip/Menu 基于上一份成功 Anchor geometry 的 flip/clamp、SplitView 与 TabView committed geometry、事务 commit、clean-subtree reuse |
| 文本布局复用 | 增量布局保留干净 Label 和 Tooltip 的换行测量结果。排列后的可用宽度改变时重新测量，文本、样式、换行和行数限制变化时失效。结构、视口、安全边距变化或上次提交失败后重新计算。 |
| Hit/route | committed hit snapshot、Capture→Target→Bubble、持久 Pointer Capture、Modal/Popup/Menu transient barrier、Tooltip Ignore/click-through、listener token、consume/prevent/claim |
| Paint | `UIBoxPaint` Rectangle/Ellipse/Line、box/text/control paint、第一类 Image/Icon content、固定容量 backend-neutral `SolidRect`/`SolidEllipse`/`SolidLine`/`Image`/`NineSlice` Canvas、axis-aligned clip、PaintCache、committed paint snapshot。NineSlice 提交时按裁剪结果发布 0 至 9 个 Image entry |
| Theme/Style（A/B/C1 + UI-STYLE-001 slice） | `UITheme` token + `UIStyleRoleId` recipe + 属性 override mask/reset；默认 Button 为 Tonal，显式提供 Primary/Danger/Outlined/Text，并以 RadioButton/Checkbox 状态机分别提供 SegmentedButton/Switch；Surface、Divider 与 Badge 复用 Box/Text chrome；强类型 StyleClass/ColorToken、node-local pseudo-state、literal/token-backed BoxFill stylesheet 与运行期 ColorToken getter/setter 已落地；token 更新经固定 reverse-dependency 链为 `O(affected links)`，**无**圆角子树 clip/毛玻璃/完整 CSS |
| Motion | direct/Style transition 仍为 fixed-capacity paint-only；typed keyframe timeline 已支持 paint 属性及 bounded `LayoutWidth`/`LayoutHeight`/`LayoutOffset` 白名单，并沿唯一 commit pipeline 原子发布；`ui_motion_v1`、`ui_motion_timeline_v1` 与 `ui_motion_layout_v1` 均已有确定性 gate，墙钟结论保持 provisional |
| Text | strict UTF-8、HarfBuzz + BiDi、显式 fallback、按需 RGB MSDF / color glyph、有界 RGBA8 atlas、精确 subpixel Glyph vertices；详见 [诊断报告](ui-text-msdf-report.md) |
| Input | Focus Scope/显式 focus、Pointer capture/cancel、Tab 与 committed 几何空间焦点、Keyboard/Gamepad activation、Menu/Dropdown/List/Tree/VirtualGrid/DataGrid/TabView navigation、TextEdit edit/selection/IME、Tooltip PointerHover/KeyboardFocus/Manual 与 monotonic delay、Splitter Pointer drag/RangeInput keyboard；UI Flow 固定 16 槽本地用户、Gamepad assignment 与 per-user 设备 revision |
| Semantics | Automatic/Publish/MergeDescendants/Exclude、显式 role/name/description/actions、Tooltip 文本作为 Anchor description/HelpText fallback、Menu/MenuItem 与 checked state、Splitter Slider range/value、TabList/Tab/TabPanel selected state，以及 List/Tree/VirtualGrid/DataGrid materialized item 的 stable row 元数据与 selected/focused state |
| Runtime | startup root builder、phase-scoped tree updater、Tooltip/Menu/SplitView/TabView facade 与 bounded component transaction（含 List/Tree/VirtualGrid/DataGrid 的 DataSource/metrics/selection/scroll，及 Tree expansion）、DisplayList/Glyph atlas handoff |
| Performance | `tina_bench` 已接入 static commit、paint-only dirty、route/capture、100k virtual collection、Image/NineSlice、完整 Component build、Style 与 direct/timeline Motion schema-v1 provisional workload；VirtualGrid/DataGrid 的 100k logical item/row 由固定 materialized pool 单测约束 |
| Product | 独立 24 控件 showcase、Godot-style public recipes、product-2d Scene Explorer TreeView、product-3d Asset ListView/Scene TreeView 与 Dark/Light Windows 视觉证据 |

## 所有权与句柄

### 手绘 bitmap font adapter

`UIBitmapTextRasterizer` 接受 owning `Text::BitmapFontAtlas`，通过同一个 `IUITextRasterizer` 输出
measure/shape/raster，不另建 UI tree。`shape()` 不产生像素、不插入 atlas；`raster()` 拷贝源字模，
不随 DPI 重采样。布局仍是逻辑单位，整数倍显示需同时选择合适字号与像素对齐。

`BitmapCoverage` 使用 PNG alpha 和文字颜色；`BitmapColor` 使用字模颜色并允许文字 tint。
两者强制 Nearest，并按采样模式隔离 atlas batch。既有 MSDF/彩色 Emoji 路径不变，Emoji 仍只受 opacity
影响；bitmap 资源不进入 `UIBakedFont` 轮廓 cache。没有 outline 字体也能运行，不依赖 FreeType feature。

当前 adapter 只做 LTR Unicode scalar layout、kerning、LF 与 fallback glyph；`Auto` 按 LTR 解释，
显式 RTL 返回 Unsupported。复杂 shaping/BiDi 继续用 outline adapter，不能把它当作完整国际化 shaping。
完整 Cooker 格式、所有权与入口见 [位图字体](bitmap-fonts.md)。产品路径先 `FontBindingRegistry::intern/internAtlas`，
再把 interned atlas 交给 rasterizer；`CreateEngineOptions::uiBitmapFont` 只用于无 Catalog 的 bootstrap。

Canvas 命令可带 `rotationRadians` 与归一化 pivot，以及 `Core::BlendMode`。SolidRect / Image / SolidLine 绕
pivot 旋转后投影为精确四顶点；圆角 Rect、Ellipse、NineSlice 遇非零旋转 fail closed。

### UI owner

`UIContext::Create(window, capacities, resource)` 在创建时固定 node/root/listener/layout/paint/text/semantics
等 storage 容量。`layoutDebuggerSnapshotCapacity` 默认为0，此时不保留诊断双缓冲，也不在 layout commit
构建诊断快照；设置为非零值后容量不得超过 node capacity。该能力始终编译进产品，不依赖 Debug 构建。
`paintSnapshotCapacity` 为0时从 node 数派生，非0时可独立提高到8,388,608，以容纳
单节点的 glyph/control/Canvas/NineSlice 多 entry 展开；Semantics entry/scratch 仍严格按 node 数分配。
`UINodeId` 同时校验语义 owner WindowId、registry owner、slot 与 generation；stale、
cross-context、cross-window ID 必须失败。

`UIRootOwner` 是 root 的唯一 RAII owner。销毁 root 会使其子树 ID 失效；listener token 不保活 Context/
root。产品 State 在退出时应先 reset listener，再 reset root。Context 只能在 owner thread mutation/commit。

### 私有实现职责边界

公开 `UIContext` 只作为每窗口唯一的组合根和生命周期边界：它负责 `Create()`、owner Window、节点归属检查、
统计，以及七个显式 capability accessor；不再直接暴露节点创建/修改、Theme、Motion、Text、提交或输入 API，
也不保留旧成员函数的 compatibility alias。调用方按职责包含对应公开头：

| Capability | 公开入口 | 职责 |
| --- | --- | --- |
| Authoring | `context.authoring()` | 只创建 `UIRootBuilder` 和 root-scoped `UITreeUpdater`；节点 mutation、组件 transaction 与控件 retained state 都由 updater 承担 |
| Style | `context.style()` | 产品 Theme、StyleClass、ColorToken 与 stylesheet registry |
| Motion | `context.motion()` | 可注入时钟、reduced-motion、direct transition 与 timeline |
| Text | `context.text()` | 字体注入、IME 状态与 composition/input/edit-command routing |
| Publication | `context.publication()` | structure/layout transaction、committed views、caret rect 与 Glyph atlas publication |
| Layout Debugger | `context.layoutDebugger()` | owner-thread layout 诊断快照及 overlay 选择/排除状态；不触发布局 mutation 或 commit |
| Input | `context.input()` | Pointer/Focus/Flow/控件命令/accessibility action routing 及窗口级输入状态 |

这些 capability 都是按值返回的 non-owning owner-thread view，不得晚于所属 `UIContext` 使用；
`UIRootBuilder` 同样只借用 Context，`UITreeUpdater` 还绑定创建时的 root identity，并在每次操作校验
root/child generation。某类 committed view 在下一次该类成功 publication 或 Context 析构时失效；失败提交继续保留
最后一份成功 snapshot，调用方仍应在后续成功提交后重新取得 view。Runtime phase facade 另有更短的 epoch 生命周期。
直接消费者应显式包含 `UIAuthoring.hpp`、`UIStyleController.hpp`、`UIMotionController.hpp`、
`UITextSystem.hpp`、`UIPublicationPipeline.hpp`、`UILayoutDebugger.hpp` 或 `UIInputRouter.hpp`；`UIContext.hpp` 只 forward declare
capability，`UI.hpp` 才是有意提供完整表面的 umbrella header。

`UILayoutDebugSnapshotView` 是下一次成功 layout publication 前有效的 owner-thread borrowed view，包含每个
committed node 的 authored/resolved style、父/当前 content basis、测量与 min/max-content 尺寸、local/world rect、
effective clip/content placement、visibility、hit policy、behavior、style role 和稳定的公共元素类型。layout commit
任一步失败时继续保留上一份成功快照。`UILayoutDebugOptions` 控制覆盖层开关、全节点边界、选中节点、排除子树和拖动时的临时位移。
启用时非空 node 必须属于同一 Context 且仍存活，禁用状态允许保留 stale handle 以便调用方先清空或重配。
启用但 Context 未配置诊断容量会返回 `CapacityExceeded`。

渲染桥校验快照时按前序编号和深度确定排除与拖动的子树范围，不依赖节点在快照中的存放顺序。
`excludedSubtreeRoot` 及其后代不绘制边界或选中高亮，即使后代超出父面板或开启了 `showAllVisibleBounds`。
拖动与排除指向同一节点时只查找一次根节点。拖动保留固定的窗口裁剪区域，切换目标无需重新提交布局。

这仍是同一套 UI ABI 和同一个固定容量事务 owner，不新增第二套 UI。大体量私有实现按 Tree、Layout、Paint、
Semantics、Input、Controls、Collections、Overlays、Style、Motion 与 Text 等职责拆到独立 translation unit；
共享 `UIContext::Impl` 保留完成原子 publication/rollback 所需的集中状态。`UITextStorage` 已独立拥有固定容量
UTF-8 arena、空闲块复用/合并、bump 回收与 used/high-water 统计；`UIImeCompositionState` 独立拥有
固定 preedit buffer、active/cursor 状态、容量契约和可复制的事务快照；
`UIButtonActionRegistry` 与 `UISliderChangeCallbackRegistry` 分别独立拥有 Button/Slider callback 的
固定容量 slot、stage/commit/rollback、generation-aware capture/invoke 与调用期间延迟回收；Button
registry 还封装 route clear barrier、registration serial 与 high-water 统计。
`UIVirtualGridViewStateStorage` 使用独立 bounded sparse pool 持有响应式网格、materialized item、selection、
layout scratch 与 committed metrics；`UIDataGridStateStorage` 对 Grid/column/materialized row/cell 使用四个独立
bounded sparse pool，二维 selection、双轴 metrics 与 layout scratch 跟随 Grid state，列数与可见行数都必须
落在创建时组件容量内。二者的 link/scratch reserve 也按对应组件池定容，不再为每种 state 分配完整 node-index
数组。`UISplitViewStateStorage` 以独立 bounded pool 持有 SplitView/Splitter relationship、requested fraction、layout
scratch 与 committed metrics；`UISplitViewLayout` 解析 orientation/minimum/clamp，`UISplitViewInput` 只提供
splitter pointer fraction/grab 计算。`UITabViewStateStorage` 固定持有 TabView/Tab/Panel relationship、active Tab、
专属 `UITabPaint` 与 committed metrics；`UITabViewLayout` 和 `UITabViewInput` 分别收口四向 regions 与命令校验。
`UIMenuStateStorage` 固定持有 Menu/Item/Anchor 双向关系、checked state、active Menu 与 committed metrics；
`UIMenuLayout` 和 `UIMenuInput` 分别收口 placement/flip/clamp 与命令校验。
`UIGridLayout` 使用局部固定数组与64-bit occupancy 完成普通 Element 子树的 intrinsic measurement、row-major
auto placement、span demand、`Px/Auto/Fr` track resolution 和 item alignment；它不持有 Context side state，
也不替代带 DataSource/materialized pool 的 VirtualGridView/DataGrid。
`UIContext::Impl` 统一执行
owner/root/kind 校验并编排 UTF-8 语义校验、测量、dirty transaction、焦点和控件行为。私有组件不得反向持有
`UIContext`，也不得绕开 committed snapshot、owner-thread 或 memory-resource/预算契约。

Runtime 私有持有主窗口 UIContext；普通游戏不取得裸 `UIContext*`：

- `GameStateEnterContext::primaryWindowUIRootBuilder()` 只在 `onEnter()` 当前 epoch 有效；
- `UIUpdateContext::primaryWindowUITreeUpdater(root)` 只在 `updateUI()` 当前 epoch 对该 root 有效；
- `PrimaryWindowUITreeUpdater` 和 `UITreeUpdater` 的 `committedLayoutRect(node)` 都按值返回本根节点下
  最近一次成功发布的 `worldRect`。节点未发布、跨根或已失效时返回 `InvalidNode`。
- `PrimaryWindowUITreeUpdater::beginBuildTransaction()` 返回的 move-only transaction 只在当前 epoch 有效；
- facade 的第一次失败成为 phase sticky error，回调结束后统一返回；
- builder/updater/transaction、span 和 committed view 不得跨 phase 保存；活动 transaction 若逃逸 callback，
  phase finish 会先回滚整棵组件，再返回 `BuildTransactionInProgress`。

**切回菜单时设置默认焦点**

`requestReplace()` 后，`onEnter()` 创建的新按钮在首次 `updateUI()` 时可能还没发布。
不要用 `committedLayoutRect(button)` 试探。即使回调处理了 `InvalidNode` 并返回成功，
`finishPhase()` 仍会返回该错误。此时直接请求焦点也可能触发 `InvalidFocusTarget`。

SDK 0.6.0 的两个 updater 都支持 `hasCommittedLayout(node)`。它按完整节点 ID 查询上次成功发布的布局，
无需扫描语义列表或猜测等待帧数。存活且属于当前根的节点尚未发布时返回成功值 `false`。
必须先检查 Result 是否成功，再读布尔值。跨根或已销毁的节点仍会导致阶段失败。
节点即使 Hidden、Collapsed 或刚修改布局也可能返回 `true`，调用方仍需确认按钮可见、已启用且在当前焦点范围内。

```cpp
#include <tina/runtime/PhaseContexts.hpp>

Tina::Core::Status focusPublishedButton(Tina::PrimaryWindowUITreeUpdater& tree,
    Tina::UI::UINodeId button, bool& pendingFocus)
{
    if (!pendingFocus) return Tina::Core::success();
    auto published = tree.hasCommittedLayout(button);
    if (!published) return Tina::Core::failure(published.error());
    if (!*published) return Tina::Core::success(); // 保留 pendingFocus，在后续 updateUI 重试。
    auto status = tree.requestFocus(button);
    if (status) pendingFocus = false;
    return status;
}
```

在 `onEnter()` 保存新按钮的完整 ID 并设置 `pendingFocus = true`。只在菜单拥有输入权、目标可聚焦且未被
模态层遮挡时从 `updateUI()` 调用该函数。用户主动选择其他控件时取消等待。

`PrimaryWindowUITreeUpdater` 通过统一 `createElement()` 创建 ListView/TreeView/VirtualGridView/DataGrid，并暴露其 DataSource、
style/paint、metrics、selection、scroll，以及 Tree expansion 操作；这些 facade 与其他 mutation 一样受 phase epoch 和
owner-thread 约束，不把 `UIContext` 或第三方类型暴露给游戏。
Runtime 在本帧 `updateUI()` 之前提取 RenderScene。要让场景跟随 UI，在 `updateUI()` 复制矩形，
从下一帧开始使用。当前回调中的布局修改要等提交成功后才能读到。

## Element authoring 与布局契约

当前已完成 ADR 0022 的 authoring/composition 主体：`UIRootBuilder`、`UITreeUpdater` 与 Runtime phase facade
统一接收 `UIElementDescriptor`，旧 `createPanel/createButton/createListView/...` 成员 API 不再保留。
`makePanelElement()`、`makeButtonElement()`、`makeListViewElement()` 等官方 recipes 负责给出内建控件的
behavior、默认内容对齐、Semantics、StyleRole 及集合容量配置；调用者可在创建前一次性补齐 layout、
text/text style、visual box/Canvas、enabled、pointer hit policy 与 focus scope。intrinsic/semantics
`string_view` 和 Canvas span 会复制进 `UIContext` 的固定容量 storage；任一 descriptor 校验、测量或容量
失败时，本次节点及全部 side storage 回滚。

布局属性按解释方拆分：

- `containerLayout=Flex` 时，`flexContainer`（direction/wrap/justifyContent/alignItems/alignContent/gap）由父节点解释，
  `flexItem`（grow/shrink/basis/alignSelf）由该父容器为当前子节点解释；
  `wrap=Wrap` 按最终主轴 content extent 分行，每行独立计算 grow/shrink/justify，cross-axis 行尺寸和 row/column
  gap 参与容器 auto-size；`alignContent` 再把完整行集合按 Start/Center/End/SpaceBetween/Stretch 分布到最终
  cross-axis content extent，`NoWrap` 不消费该属性。最终约束在 Arrange 才确定时，提交使用最多八轮 bounded
  convergence：每轮分别记录 `ResponsiveStyle`、`Visibility`、`FlexConstraint`、`TextMetrics` 反馈，并对字段级
  resolved state 生成双 `u64` 指纹；稳定时发布，no-progress、cycle 或 pass-budget-exhausted 时携带分类节点上下文
  fail closed，保留上一份 committed snapshot 与待处理 dirty state；
- `containerLayout=Grid` 时，`gridContainer` 提供每轴最多8条 `Px/Auto/Fr` track、row/column gap 和
  `justifyItems/alignItems`；`gridItem` 提供 zero-based row/column、span 与 self alignment。空 track list 按
  source-order row-major 自动放置生成隐式 `Auto` track；显式与隐式 track 共用8条容量，超限 fail closed。
  `Collapsed`/`Overlay` child 不占 cell；Arrange 前百分比 item size/min/max 以最终 grid area 为 basis 刷新；
- `placement=Flow` 参与当前父级选择的 Flex 或 Grid，`placement=Overlay` 使用 horizontal/vertical alignment、offset 与
  margin，不参与 Flow 尺寸和顺序；Popup、Tooltip 与 Menu recipe 强制 Overlay。Tooltip 使用显式 Anchor
  且永不形成 barrier；Menu 也使用独立 Anchor/placement contract，但拥有自己的 transient input barrier，
  不借用 Dropdown Popup 的 relationship 或 state；
- `clipDescendants=false` 是普通容器默认值；启用后，该节点成为 axis-aligned clip owner，普通 in-tree Flow
  与 Overlay 后代沿既有 `descendantClip` 链与 owner 的 world border-box 求交。后代 `worldRect`、布局和
  tree/semantics 顺序不变，committed `effectiveClip` 统一供 hit/paint 使用；viewport-level Popup 继续走专用
  anchor/clip policy；这不是 rounded clip，也不额外改变 owner 自身的 paint clip；
- tree 顺序同时决定 layout、paint、focus 与 semantics 顺序，没有 CSS `order` 双轨。paint 顺序在此之上
  再叠加一层 layer 提升：`Content < Modal < Popup < Tooltip`（见下）。hit、tab/方向 focus、semantics
  都从同一份 paint 顺序数组派生，因此三者始终与所见一致。
- `UILayoutLength::{MinContent,MaxContent}` 可用于 width/height、Flex basis 与 min/max constraint。文本叶子分别取
  最长不可断词宽和最长 authored line 宽；Image 取 intrinsic logical size；Flex/Grid 容器继续聚合后代、padding、
  gap、margin、显式 size 与 min/max constraint。无确定 basis 的 Percent 不参与 intrinsic contribution；wrapped
  Flex 的 min-content 按每项独占一行/列计算。Flex shrink 在没有显式 min constraint 时不会压过 min-content floor；
- `aspectRatio` 表达 width/height，仅当 width/height 中恰好一个轴为 `Auto` 时从另一轴派生，并在 min/max clamp
  之前应用；两个轴都显式或都为 Auto 时不覆盖既有尺寸意图；
- `responsiveRules` 是最多4条按顺序、互不重叠的半开区间 `[minParentWidth,maxParentWidth)`；匹配直接父节点
  最终 content width，可覆盖 Flex/Grid 容器类型、Flex direction、Grid rows/columns、visibility、当前激活容器的
  gap、节点 padding 与 min/max constraint。解析只写 layout scratch，不回写 authored style；无匹配区间继续使用
  base style。父容器最终 content width 驱动的动态切换是 bounded convergence 的核心输入，不会因周期诊断而降级成
  外部手工布局。Desktop Shell 的 Inspector/Timeline pane 与 splitter 已直接消费该契约，不再从 resize callback
  计算宽度档位或改写 fraction。

控件内部文字使用独立的 `UIContentAlignment`，不再借用父容器的 child alignment。layout 将
`contentBox/origin/intrinsicSize` 作为 `UICommittedContentPlacement` 随 snapshot 一次发布；文字绘制、
caret/selection 与 pointer-to-codepoint 读取同一份 committed 结果。

`UISemanticsDescriptor` 支持 Automatic/Publish/MergeDescendants/Exclude、显式 role/name/description/actions；
Merge 按 tree 顺序合并 eligible descendant name，Exclude 删除完整语义子树。`UIStyleRoleId` 与 behavior/
semantics 独立，属性 setter 只 detach 对应 theme binding，`clearOverride()` 从当前 role/theme 恢复；
Runtime phase facade 同样可切换/query role 和 reset override。

当前 `UISemanticsRole::Image` 已实现。`UIIconContent` 是 Icon 的强类型 authoring profile，包含
`UIImageSource`、tint、sampling 与 content alignment；`makeIconElement(UIIconContent, layout)` 固定使用
`UIImageFit::Contain`、居中默认值、`UIPointerHitPolicy::Ignore` 与 `UISemanticsMode::Exclude`。它继续消耗普通
Image content slot 并复用 ImageQuad/resolver/pin/Texture2D/DisplayList/GPU shader，不是第二套图片、Asset、atlas
或 GPU pipeline。Button/RadioButton 可直接拥有与 text 互斥的 Image intrinsic content，使 control chrome、交互状态和
图标共享同一 layout/paint 节点；这种 icon-only control 必须提供显式 semantics name，并关闭 content-as-name。
其他带行为 Element 仍拒绝 Image content。`makeImageElement()` 只为独立表达信息的
图片发布 Image role，并要求调用方显式给出 name，不能从 AssetId 或资源文件名推导可访问名称。
`UITreeUpdater::setImage()` / `clearImage()` 在节点创建后替换或释放同一份 bounded Image slot：失败保留旧
payload，相同 payload 是 no-op；首次分配消耗一个 slot。intrinsic size / fit / alignment 变化 dirty Measure，
仅 texture/source-rect/sampling/tint 变化时，`setImage()` 和 `setImageTint()` 只更新绘制，复用已发布的布局、命中和语义快照。
tint 的 alpha 为零时省略图片绘制，节点的可访问名称仍保留。同批控件状态变化仍按需更新语义。
普通节点的 intrinsic text 与图片互斥。虚拟列表、树和网格行的图由
DataSource 拥有，setter 拒绝。Runtime phase facade 提供同一组方法。

`commitLayout(viewport, safeInsets)` 把系统安全区作为 **root content padding**。root border box 仍铺满
viewport；flex/flow 子项从 inset 后的 content box 起步。零 inset 保持桌面/测试行为。

默认 Overlay 也锚定在 content box 上，所以根上的 Stretch overlay 会被安全区垫住。全屏背景、Modal
scrim 这类必须铺到物理屏幕边缘的节点要设 `overlay.anchorToBorderBox = true`：百分比尺寸和 hit
几何都相对父节点 border box 解析，不必再把 inset 从坐标里减回去。Snackbar 等需要避开键盘/安全区
的 overlay 保持默认。

### 像素图集与纯色对齐

桌面版直接呈现时，若希望 PNG 图标与同色的 `UI::rgb()` 面板一致，上传时用
`GpuTextureColorSpace::Linear` 保留通道数值，图片用白色 tint 和 `UI::UIImageSampling::Nearest`。
未启用场景后处理、光照和调色的内置 Sprite2D 可以共用这张纹理。下面的 `rgba` 是解码后的
连续 RGBA8 字节，保留原始 RGB 和直通 alpha，宽高为 `u16`。创建纹理时只上传一次。

```cpp
using namespace Tina::Render;
const Texture2DUploadLevel level{width, height, std::as_bytes(std::span{rgba})};
auto texture = device.createTexture2D({
    .format = GpuTextureFormat::Rgba8Unorm,
    .colorSpace = GpuTextureColorSpace::Linear,
    .sampler = {.wrapU = GpuTextureWrapMode::Clamp, .wrapV = GpuTextureWrapMode::Clamp,
                .minFilter = GpuTextureFilterMode::Point, .magFilter = GpuTextureFilterMode::Point,
                .mipFilter = GpuTextureMipFilterMode::None},
    .levels = std::span{&level, 1},
});
```

`Texture2DUploadDesc` 默认的 `Srgb` 会在采样时把 RGB 解码到线性空间。直接呈现的 ImageQuad 和内置
Sprite2D 没有后续的 sRGB 编码步骤，因而 `(54, 199, 188)` 会变成约 `(9, 146, 128)`。
最近邻只控制取样位置，无法撤销解码。两条路径都在着色器中预乘 alpha，传入已预乘的图像会使半透明边缘变暗。

开启主场景后处理后，最终输出即使使用 `ToneMappingOperator::None` 也会执行线性到 sRGB 的转换。
这时场景的 sRGB 彩图应使用 `Srgb`，主窗口 UI 在转换后合成，仍按上面的方式上传。
同一份 PNG 如需两种采样语义，要分别创建纹理绑定。当前没有同时切换两条路径的全局选项。
Windows 下可用[图集颜色读回测试](testing.md#图集颜色读回测试)核对直接呈现结果。
正式安装版的 Retained UI 与 Sprite2D 公共 API 已有 D3D11／D3D12
[像素对照记录](evidence/direct-color-sdk-windows.md)，不透明 Linear 样本与同色面板完全一致。

### 视觉组件 authoring profile

`UISurface.hpp`、`UIDivider.hpp` 与 `UIBadge.hpp` 提供无行为的强类型视觉 profile：
`makeSurfaceElement()` 选择 Plain/Filled/Elevated surface，`makeDividerElement()` 提供 Horizontal/Vertical、
Subtle/Strong/Accent 与有限非负 logical thickness，`makeBadgeElement()` 提供 Neutral/Accent/Danger 的只读紧凑
label。三者继续创建普通 Panel/Label Element，只复用 `UIStyleRoleId`、`UIBoxPaint`、`UITextStyle`、固定节点/text
storage 与现有 committed paint；不增加 Widget kind、side state、atlas 或 Render pipeline。Surface/Divider 默认
Ignore hit，Divider 排除 semantics；Badge 发布只读 Label semantics，并以其完整文本作为 accessible name。

`UISwitch.hpp` 的 `UISwitchConfig` 提供 Standard/Compact 尺寸与由 control root 发布的
`accessibleName`；`makeSwitchElement()` 默认创建 44x24 logical px 的 Standard switch。它解析为既有
Checkbox built-in，复用同一个 Toggle value、Activate callback、Focus、Pointer/Keyboard/Gamepad、capacity、
dirty transaction 与 UIA TogglePattern，只通过 `UIStyleRoleId::Switch`、
`UIToggleIndicatorPresentation::Switch` 和 committed track/thumb geometry 区分外观。Semantics 使用
`UISemanticsRole::Switch`，Windows UIA 映射为 CheckBox ControlType；没有第二套 Switch 状态机。

### Godot-style 容器和控件 recipes

`UIControlRecipes.hpp` 添加 25 个可直接使用的类型化入口，覆盖 `HBoxContainer`、`VBoxContainer`、
`HFlowContainer`、`VFlowContainer`、`CenterContainer`、`MarginContainer`、`AspectRatioContainer`、
`GridContainer`、`PanelContainer`、`ScrollContainer`、`ColorRect`、`TextureRect`、`NinePatchRect`、
`TextureButton`、`HSlider`、`VSlider`、`HScrollBar`、`VScrollBar`、水平/垂直 Separator、`LineEdit`、
多行 `TextEdit`、垂直 `ProgressBar`、`CheckButton` 与 `OptionButton`。它们是 Tina public authoring recipe，不增加第二种 node
storage：Box 容器写入现有 Flex/Grid style；图片和九宫格进入既有 Image/Canvas pipeline；LineEdit 与多行
TextEdit 共用 Unicode 编辑及 IME 行为；H/VSlider 共享 RangeInput、键盘、语义和绘制路径，只改变主轴。

`VSlider` 最小值位于底部，最大值位于顶部。`VProgressBar` 从底部向上填充。`VScrollBar` 的偏移从顶部向下增长，
`HScrollBar` 从左向右增长。独立滚动条通过 `UIScrollBarConfig` 启用页面比例滑块、最小滑块长度、轨道单次翻页、
保留抓取位置的拖动和滚轮。它继续复用 RangeInput 的数值、回调、焦点、捕获与 committed snapshot。

滚动条的 `setSliderRange(min, max, step)` 接受偏移端点，`pageSize` 是可见区域长度。内容长 1200、可见区长 300 时，
范围为 `[0, 900]`，页面长为 300。滑块比例为 `pageSize / (max - min + pageSize)`，受最小滑块长度约束。
`max == min` 合法，此时滑块占满轨道。普通 Slider 仍要求 `max > min`。设置页面长不会自动改变偏移范围。
创建使用 `makeHScrollBarElement(config, layout)` / `makeVScrollBarElement(config, layout)`，运行时通过
`setScrollBarConfig()` / `scrollBarConfig()` 更新或查询配置。主题和 `setSliderPaint()` 只改变外观，页面和方向独立保留。
轨道按下只翻一页，移动和松手不再翻页。当前未提供按住轨道自动重复、两端箭头按钮或与 ScrollView 的自动绑定。

RangeInput 新增 PageUp/PageDown 和 Home/End 命令。滚动条按页面长翻页，普通 Slider 按范围的 10% 翻页。
Home/End 到达精确端点。滚动条 Up/D-pad Up 减小偏移，Down/D-pad Down 增大偏移。没有值变化时仍保留既有
输入透传规则，发生变化后通过相同物理按键的 release latch 消费匹配的 Up。语义发布 `ScrollBar` 角色和真实偏移范围，
Windows UIA 映射 ScrollBar ControlType 与 RangeValuePattern。

这些入口中包含已有行为的 authoring 预设，不能按入口数量推断与 Godot 的控件能力等量。CenterContainer 使用 Flex 居中，
AspectRatioContainer 约束自身宽高比，均不保证与 Godot 对多个子项的布局行为一致。RichText BBCode、视频
播放和完整 GraphNode 控件仍需独立实现。现有 `buildNumberField()` 可承担 SpinBox 数值
编辑，`buildColorPicker()` 提供颜色通道编辑，`UIZoomCanvas` 提供节点图画布和连接编辑能力。
能力差异与下一步范围见 [控件覆盖对照](ui-control-coverage.md)。本次滚动条增量尚未编译或运行测试。

### 桌面多节点 composition profile

`buildSearchField(parent, config)` 接受 `UISearchFieldConfig`，使用同一构建事务创建搜索框。
单行输入框保留主题的焦点样式，前置图标在窄容器收起。清空按钮支持图标或 × 字符，名称同时用于 Tooltip。
`requiredSearchFieldBuildBudget` 预留 4 个节点，有前置图标时为 5 个，另需 1 个 TextInput 和 1 个 Activate。
按钮初始显隐取决于初值。调用方保存 `UISearchFieldParts`，按需绑定结果、清空按钮与过滤逻辑。
例如在按钮回调中排队，Update 中执行 `setText(parts.textEdit, {})` 和 `requestFocus(parts.textEdit)`，
再根据文本切换 `parts.clearLayout.visibility` 并调用 `setLayoutStyle(parts.clearButton, parts.clearLayout)`。

`UIIconButtonConfig`、`UIFormFieldConfig`、`UIDialogConfig`、`UISnackbarHostConfig` 及对应 `Parts` 返回值提供第一方桌面组合入口。
`requiredIconButtonBuildBudget()/requiredFormFieldBuildBudget()/requiredDialogBuildBudget()/requiredSnackbarHostBuildBudget()` 在 mutation 前计算精确
node/text/Behavior 预算，root-scoped `UITreeUpdater` 与 `PrimaryWindowUITreeUpdater` 均提供
`buildIconButton()/buildFormField()/buildDialog()/buildSnackbarHost()`。IconButton 复用 Button + Icon + 独立 Tooltip；FormField 复用
Label/TextEdit/Button/Tooltip；Dialog 复用 Modal/Panel/Label/Button；Snackbar 复用 Panel/Label/Button 与
`FloatingSurface` elevation。Snackbar 状态使用调用方 fixed-capacity inline queue 和显式 monotonic sample，消息发布
`Polite` live-region 且永不自动改变 Focus。它们不新增 Behavior store、Modal/Focus owner、
update loop、Semantics pipeline 或 Render pipeline，失败时由同一 build transaction 回滚完整组合树。

### Dialog presentation 契约

`buildDialog()` 只负责原子构建并注册 Dialog，返回时 presentation intent 固定为 closed；Dialog authored
`UILayoutStyle::visibility` 必须保持 `Visible`，`UIDialogStateStorage` 在 layout candidate 中把 closed intent 解析为
effective `Collapsed`。调用方使用 `openDialog()/dismissDialog()/isDialogOpen()` 管理 retained intent，不再通过
`setLayoutStyle()` 维护第二份显隐状态。open/dismiss 均幂等，query 立即返回 intent；真正的 Modal barrier、Hit、
Paint、Semantics、Focus 进入与 dismiss 后的 focus restore 只在下一次成功 `commitLayout()` 时一起发布。

`UIDialogStyle::viewportMargin` 默认在弹窗四边各留 24 个逻辑像素，遮罩仍覆盖整个窗口。可用范围取遮罩内容区与视口的交集。
`surfaceLayout.overlay.anchorToBorderBox = true` 时改用遮罩边框区，忽略遮罩 padding。
`surfaceLayout.margin` 任一边非零时，整组值替代默认留白。百分比尺寸先按上述交集计算，再将弹窗的尺寸和偏移限制在留白以内。
即使主题最小宽度或显式尺寸过大，留白仍优先。两侧留白之和超过可用长度时，该轴在中心收为零。

例如，1366×768 窗口在 200% 缩放下的逻辑高度为 384。遮罩无 padding、`viewportMargin = 16` 时，弹窗最高为 352，
上下各留至少 32 个物理像素。将 `style.contentOverflow` 设为 `UIDialogContentOverflow::Scroll` 并把长内容挂到
`parts.content`，标题和操作行就能保持固定。若已用遮罩 padding 预留相同空间，设 `viewportMargin = 0` 避免叠加。

一个 Window 同时最多有一个 registered Dialog 的 open intent。打开 Dialog 会在同一预检事务中关闭 Menu 并
hard-dismiss Tooltip；第二个 Dialog 冲突、非 Dialog、stale generation 与 root-scoped updater 的跨 root 访问均明确
失败。dirty queue 容量预检失败时，Dialog intent、active Modal、focus 与全部 committed snapshot 保持不变；
destroy、root release 和 generation slot reuse 会清理注册状态。root-scoped `UITreeUpdater` 与 phase-scoped
`PrimaryWindowUITreeUpdater` 都提供这三个 presentation API；Runtime facade 在 phase epoch 结束后统一
返回 `UIPhaseCapabilityExpired`。

### Tooltip 契约

`makeTooltipElement(text, config, layout)` 创建独立 `Tooltip` 内建契约；它不是把 Dropdown Popup 改名或复用
Popup 的 focus/input barrier。`UITooltipConfig` 提供 `Auto/Above/Below/Left/Right`、`anchorGap`、
`viewportMargin`、`initialDelay/reshowDelay/dismissDelay` 与
`PointerHover/KeyboardFocus/Manual` trigger flags。`setTooltipAnchor(tooltip, anchor)` 建立同 root 的显式双向关系；
自身锚定、祖先/后代循环、跨 root、stale generation、Tooltip/Popup/Modal/虚拟 row 等不稳定 Anchor 均拒绝。
一个 Anchor 至多关联一个 Tooltip，一个 Window 同时最多发布一个 Tooltip。
上下文按 `tooltipCapacity` 预分配锚点索引，每个槽位保存两个节点 ID。悬停、焦点和无障碍描述按锚点
二分查找 Tooltip，换绑时先释放原索引，满容量也能换绑。销毁按完整节点 ID 解绑，旧代节点的延迟释放
不会清空复用槽位上的悬停、等待显示或手动显示状态。

延迟由 `Core::IMonotonicClock`/`MonotonicTimePoint` 推进并复用 `context.motion().setMotionClock()` 的可注入时钟；
没有第二条 update loop，现有 `commitLayout()` 帧阶段只推进 fixed-capacity 状态。Tooltip 读取**最后一次成功
提交**的 Anchor `worldRect`：Auto 按可用空间选方向，显式方向空间不足时 flip，最终在 `viewportMargin` 内
clamp。`UITooltipMetrics` 只报告最后成功 publication 的 `anchorRect/tooltipRect/resolvedPlacement/open`；
Layout/Hit/Paint/Semantics 或容量失败会回滚本次时钟状态推进并保留旧 snapshot/metrics，后续按绝对时钟重试。
窗口只记录一份当前显示和手动请求的 ID。帧开始时备份计时与显示状态，以及等待触发条件复位的 Tooltip ID。
这份列表和它的回滚副本各按 `tooltipCapacity` 预分配，复位检查只访问列表中的控件。列表为空时，
无需扫描或复制 Tooltip 状态表，仍会推进显示和关闭计时。提交失败时恢复原有列表，失败帧中的鼠标移出
不会让已关闭的提示框在重试时提前重开。
所有有限非负 delay 均合法，超过 native steady-clock 可表示范围时 deadline 饱和到最大时间点而不溢出。

Tooltip 固定 Ignore hit、Exclude semantics、不可聚焦、不捕获 Pointer，也不建立 Modal/Popup barrier；Pointer Down、
wheel、文本输入、Anchor disable/Hidden/Collapsed/destroy、Modal scope 改变会关闭，hover/focus 离开应用
`dismissDelay`，快速切换 Anchor 再应用 `reshowDelay`。Tooltip 文本只作为 Anchor 缺少显式 description 时的
accessible description/Windows HelpText fallback；不会覆盖作者 description，也不发布 Activate/Focus 等 action。
root-scoped `UITreeUpdater` 与 phase-scoped `PrimaryWindowUITreeUpdater` 都提供
`setTooltipAnchor/clearTooltipAnchor/tooltipAnchor/showTooltip/dismissTooltip/isTooltipOpen/tooltipMetrics`。

### Menu / MenuItem 契约

`makeMenuElement(config, layout)` 与 `makeMenuItemElement(text, config, layout)` 创建菜单和菜单项。Menu 是
独立 `BuiltinElementKind::Menu`，不是 Dropdown Popup 的别名；两者只在 `UIContext` 协调层共享同一 Window
最多一个 transient overlay 的规则，打开 Menu 会关闭 active Popup，打开 Popup 也会关闭 active Menu。
`setMenuAnchor(menu, anchor)` 建立同 root 的显式双向关系，并拒绝 self、祖先/后代循环、跨 root、stale、
 Popup/Tooltip/Menu/MenuItem/DropdownItem/Modal 与虚拟 row 等不稳定 Anchor。一个 Anchor 至多关联一个 Menu。
绑定时检查锚点归属，换绑时先解除旧关系。按菜单查询普通锚点时，按完整菜单 ID 在有序状态表中查找一次，
再校验节点存活和所属根。右键调用时，每个候选锚点按完整节点 ID 在有序反向索引中二分查找，
无需扫描菜单表。索引按 `menuCapacity` 预留，每项保存锚点和菜单两个 ID。换绑先释放旧索引项，
满容量时仍可换绑。销毁任一端都会解除双向关系，过期 ID 不会清除同槽位的新关系。

Menu 强制 Overlay、Ignore hit、Contain focus scope，只接受直接子节点 `MenuItem`。菜单项是叶节点，
`UIMenuItemKind::{Command,Check,Radio,Separator,Submenu}` 分别表示普通命令、可切换项、按 `radioGroup`
互斥的选项、非交互分隔线和子菜单入口。用 `setMenuItemSubmenu(item, submenu)` 关联同一根下独立创建的菜单。
子菜单只允许一个父菜单项，不能同时绑定普通 Anchor，关联时会拒绝环。
Check/Radio checked state 只存在于 `UIMenuStateStorage`，不占用通用 Toggle slot。

每个菜单的打开标记表示它是否位于当前活动叶菜单到根菜单的路径上。切换分支或解除父子关系时，先沿旧路径
关闭受影响的菜单，再断开连接。`isMenuOpen()` 按完整节点 ID 校验后读取标记，无需逐级查找父菜单。
标记在操作成功后立即生效，`menuMetrics().open` 仍反映上一次成功发布的布局。

打开、关闭或重新关联菜单时，布局脏队列预检与输入路由预留按同一顺序枚举分支。对打开的菜单，从活动叶菜单向上
查到指定菜单为止，把路径倒序填入按 `menuCapacity` 预分配的缓冲区，再从指定菜单到叶菜单依次登记菜单
和原锚点。已关闭的菜单只登记自身和原锚点，无需遍历活动链。显式变更节点排在分支之前，重复节点和公共祖先由
同一批布局更新按节点索引合并。容量不足时保留原菜单关系、开关状态和焦点，队列腾出空间后可重试。

换绑或解除锚点、子菜单关系时，预检通过后复用旧分支关闭菜单，在断开旧关系前恢复分支内的焦点。
子菜单焦点回到父菜单项，根菜单优先恢复打开前的有效焦点，否则回到原锚点。新接入的子菜单此前没有
普通锚点或父菜单项，不能处于打开状态，只需登记新菜单节点。

显式关闭或切换菜单、打开下拉弹窗或对话框时，焦点检查和状态写入都复用布局预检记录的待关闭分支。
切换同级子菜单时只回溯到保留的父菜单，重新定位根菜单时只收起它的下级，切换根菜单时关闭旧路径上的
全部菜单。预检通过后按记录从叶向上清除打开标记和临时定位信息，无需再次查找父链。即使子菜单在控件树中
与父菜单并列，也能通过菜单项所属的菜单判断焦点归属。关闭子菜单时，分支内的焦点回到父菜单入口，
分支外的焦点保持原位。切换菜单或下拉弹窗时，若焦点位于即将关闭的菜单或弹窗内，新菜单或弹窗会将
焦点移到自己的入口，并在关闭时恢复到该入口，避免焦点回到已隐藏的菜单项或下拉选项。若焦点原本在
外部，仍保留原来的恢复目标。打开对话框时，先恢复菜单打开前的有效焦点，再由 Modal 接管。

显式将节点设为 Hidden、Collapsed 或禁用时，UI 从活动叶菜单回溯一次，再从根向下检查菜单及其锚点
是否位于该节点的子树中。子菜单以父菜单项为锚点。命中首个受影响的菜单后，脏队列预留、布局标记和
焦点恢复共用从该菜单到叶菜单的路径。容量预检通过后只关闭这段路径，保留上层菜单。隐藏或折叠节点时，
节点和菜单分支在同一批次标记布局变化。禁用节点时，在触发指针取消回调前完成分支关闭，避免回调重用
路径缓冲区。修改 Modal 布局仍会关闭整条活动菜单链。

右键按下时，UI 从未被菜单遮挡的实际命中节点开始，沿已发布的父链查找最近的可用菜单锚点。
菜单键和 Shift+F10 从当前焦点开始查找。若布局提交失败导致候选索引指向其他节点，键盘路径会校验完整
节点 ID，回到已发布的命中表查找焦点，避免打开相邻控件的菜单。

指针路由从活动叶菜单向根菜单走一遍，按已提交的矩形和裁剪范围确定指针下最上层的菜单。
`queryPointerHit()` 和 `pointQuery` 保留原始命中。子菜单空白区覆盖父菜单项时，移动指针不会触发下层的
悬停、子菜单切换或 Tooltip，右键也不会调用被遮挡控件的上下文菜单。菜单空白区和菜单外的主键按下由
transient barrier 消费，同时拦截配对的松开。已有 Pointer Capture 仍可接收事件，在遮挡处松开不会激活下层按钮。
Item 仍是 Targetable，disabled Item 与 Separator 不可激活，Menu 不捕获 Pointer。wheel、文本输入、
Anchor/Menu disable、Hidden/Collapsed、destroy 与 Modal scope 改变都会关闭 Menu 并恢复进入 overlay 前的合法焦点。

`UIMenuConfig` 提供 `Auto/Above/Below/Left/Right` placement、`anchorGap`、`viewportMargin`、
`matchAnchorWidth`、keyboard wrap 与 `closeOnActivate`。布局读取最后成功提交的 Anchor geometry，按可用空间
Auto/flip 并在 viewport 内 clamp；`UIMenuMetrics` 只在 Layout/Hit/Paint/Semantics 同一提交成功后更新
`anchorRect/menuRect/resolvedPlacement/open`，失败提交保留旧 snapshot 与 metrics。

发布成功后，UI 从活动叶菜单向上回溯一次，复用分支缓冲区按根到叶的顺序检查新快照。若多级锚点同时
失效，直接按缓冲区记录从叶菜单向上关闭到首个失效菜单，保留其上层菜单，无需再次查找父链。
锚点矩形变化时，下一次布局使用新位置。
由右键打开的菜单以调用点为准。发布失败时跳过这次检查，重试成功后再处理。

Keyboard Up/Down/Home/End/Escape 与 Gamepad D-pad Up/Down/East 通过同一 `UIMenuCommand` 路径导航或关闭，
handled Down 的匹配 Up 由固定容量 latch 消费；Menu 命令先于 Dropdown、TabView 和通用空间焦点。
Pointer、Keyboard/Gamepad Accept 与 accessibility Invoke/Toggle 共用 MenuItem 默认激活路径。Menu/MenuItem
发布对应 semantics role；Command 无 TogglePattern，Check/Radio 发布 checked state 与 TogglePattern，
Separator 排除 semantics。当前不提供 MenuBar。

root-scoped `UITreeUpdater` 与 Runtime facade 均提供
`setMenuAnchor/clearMenuAnchor/menuAnchor/setMenuOpen/isMenuOpen/menuMetrics/setMenuItemChecked/`
`isMenuItemChecked/routeMenuCommand` 和 `setMenuItemSubmenu/clearMenuItemSubmenu/menuItemSubmenu/menuParentItem`。

### SplitView / Splitter 契约

`makeSplitViewElement(config, layout)` 与 `makeSplitterElement(config, layout)` 是第一方 recipes。SplitView 只解释
三个 direct Flow child：primary pane、专用 Splitter、secondary pane；`setSplitViewParts()` 对 self、重复、跨 root、
非 direct child、错误 kind、已有关系和非三子节点配置 fail closed。`UISplitViewConfig` 提供
`Horizontal/Vertical`、initial fraction、两侧最小尺寸与 splitter extent；空间不足时按最小尺寸比例退让。

```cpp
enum class UISplitViewOrientation : u8 { Horizontal, Vertical };
struct UISplitViewConfig final;
struct UISplitterConfig final; // keyboardStep
struct UISplitViewParts final;
struct UISplitViewMetrics final;
```

`UISplitViewMetrics` 只发布最后一次成功 layout commit 的三个 rect、resolved fraction 与 orientation。
`setSplitViewFraction()` 修改 pending fraction，失败 commit 不覆盖旧 metrics；成功 commit 后三个子节点的 layout、hit、
paint 和 semantics 一起可见。Splitter 复用现有 `Focusable | RangeInput`、Pointer Capture、键盘 RangeInput 和
accessibility SetRangeValue 路由，不拥有独立 update loop、capture store、Widget 状态机或 GPU pipeline。
拖动期间若新 Modal 因 paint 或 semantics 容量不足而提交失败，各指针保留原捕获，Splitter 仍按按下时的抓取偏移计算位置。
Modal 成功发布后，失去捕获的各指针才沿原命中路径分别收到一次 `PointerCancel`。
SplitView 默认 Ignore hit；Splitter 为 Targetable、Slider semantics、Focus/SetRangeValue actions。destroy、root release、
generation reuse 与 capacity failure 都由 Context owner-thread fixed-capacity storage 原子清理关系。

### TabView / Tab 契约

`makeTabViewElement(config, layout)` 与 `makeTabElement(text, config, layout)` 创建独立正式控件。TabView 默认
Ignore hit 并发布 TabList semantics；Tab 是 `Focusable | Activate` 的 Targetable header，发布 Tab semantics，
内容 Panel 在关联后由现有节点提升为 TabPanel semantics。`UITabViewConfig` 提供 Top/Bottom/Left/Right placement、
Automatic/Manual activation、tab/content gap 与键盘导航是否循环。

`setTabViewItems(tabView, items, activeIndex)` 必须一次提交完整关系：每个 Tab/Panel 都是同一 TabView 的不同
direct Flow child，全部 pair 必须恰好覆盖 TabView 的所有 direct child，且 Tab 必须由 `makeTabElement()` 创建。
self、重复、跨 root、stale generation、非 direct child、错误 kind、非法 active index 或不完整 child 集合均 fail
closed。已关联 TabView 一旦追加 direct child，会先原子解除旧关系，调用者必须重新提交新的完整 pair list，避免
旧 active Panel 与新树拓扑混用。

Top/Bottom 使用水平 Tab strip，Left/Right 使用垂直 strip；只将 active Panel 发布为 Visible，其余关联 Panel
以 Collapsed 进入同一 Layout/Hit/Paint/Semantics transaction。`UITabViewMetrics` 只保存最后成功 commit 的
`tabStripRect/activePanelRect/activeTab/activePanel/activeIndex/itemCount/placement`，失败 commit、容量不足、
destroy、root release 与 generation reuse 不泄漏半份关系或 metrics。

Pointer、Activate accessibility action、Keyboard Arrow/Home/End 与 Gamepad D-pad 复用同一 selection/focus 路径。
Automatic 模式随方向焦点同步选择，Manual 模式只移动焦点，Activate 才选择；方向输入只在 placement 对应轴上
优先于通用空间焦点。一个 handled Down 使用既有 fixed-capacity latch 消费匹配 Up。`UITabPaint` 是 Tab 专属
selected/hover/focus/pressed/disabled chrome，由 `UIStyleRoleId::Tab`、`makeTabChrome()`、Theme transition 与
属性级 `TabPaint` override 管理，不复用 RadioButton paint。root-scoped `UITreeUpdater` 与 Runtime phase facade
提供 items、active Tab/Panel、metrics、command 以及 `setTabPaint()/tabPaint()`。

多节点业务组件可通过 `UIElementBuildTransaction` 或 Runtime 的 `PrimaryWindowUIBuildTransaction` 声明完整
`UIComponentBuildBudget`；node、UTF-8 byte、Canvas command、Activate/Toggle/Range/TextInput/Scroll/Select slot
会在创建 component root 前统一预留，集合内部 row pool 也计入预算。创建失败、reset 或析构会回滚整棵组件，
active transaction 期间 structure/layout commit 返回 `BuildTransactionInProgress`。Runtime facade 由 capability
state 持有底层事务并逐操作校验 epoch/phase；成功 commit 后只留下普通 retained subtree，不保留 component
wrapper。公开 `UIWidgetKind` 已删除；私有 `BuiltinElementKind` 只服务成熟控件 storage/行为分派。
`UIBoxPaint::primitive` 明确区分 Rectangle/Ellipse/Line：Rectangle 保留 fill/border/shadow/`cornerRadii`
box chrome；Ellipse 以 Element layout rect 为边界，`ellipseStrokeWidth=0` 表示填充，正值表示向内描边；
Line 使用 Element-local 起止点与 logical thickness。Canvas 命令复制到固定容量 storage：`SolidRect`
支持 `UILogicalCornerRadii cornerRadii`，`SolidEllipse`/`SolidLine` 与上述几何语义一致，`Image` 复用 `UIImageSource`，
`NineSlice` 使用 source-pixel/destination-logical insets 且首版仅 Stretch。Render `SolidQuad` 已接入四角
`UIPixelCornerRadii`；Retained box/Canvas `SolidRect` 现已逐角投影，不再保留并行 scalar authoring 字段。
`UI-PAINT-002-A` 已把两条 authoring 路径收敛为 canonical 四角 logical radii。圆角子树 clip、
backdrop/blur 与 BoxFill 之外的属性面仍属后续扩展。

用 `setCanvasCommands(node, commands)` 整批替换元素的绘图命令，传空列表可清空。内容相同则跳过更新。
单独替换命令只更新绘制，复用布局、命中和无障碍语义快照。同帧修改勾选状态等操作仍会更新语义。

`context.style().styleColorToken()` / `setStyleColorToken()` 以及 phase-scoped
`PrimaryWindowUITreeUpdater` 对应入口提供运行期 ColorToken 读取和更新。相同值 no-op 的四个
`lastStyleTokenUpdate*` counter 均为0；非 no-op 只遍历 reverse-dependency 链上的节点并预检 dirty queue，
成功后再沿同一依赖链发布 Paint dirty。inspected/resolved/affected 均按依赖节点计，reverse path 上
`candidate=0`（不再做全树 resolve）。容量失败仍保留这组检查统计，但 token 值、dirty state 与 committed
snapshot 均不改变。这些公开接口也不代表正式发布 ABI 已冻结。

### 第三方扩展边界

当前第三方可以使用 Tina 的公开 Element authoring 组合业务 UI，但“组合业务组件”和“注册全新控件原语”
不是同一能力：

| 扩展方式 | 当前状态 | 边界 |
| --- | --- | --- |
| 组合 Panel/Label/Button/List 等 retained 子树 | 可用 | 通过统一 `createElement()` 与官方 `make*Element()` recipe |
| 自定义布局、Semantics、命中策略、局部 box/text paint | 可用 | 仍受 fixed-capacity、owner-thread 与 phase 生命周期约束 |
| 多节点业务组件 | 直接与 Runtime phase facade 均可用 | `UIElementBuildTransaction` / `PrimaryWindowUIBuildTransaction` 统一预留 node/text/canvas/Behavior 完整预算、失败整棵回滚；Runtime transaction 不得跨 callback 保存 |
| 自定义 Canvas | 可用首版 | backend-neutral `SolidRect`、`SolidEllipse`、`SolidLine`、`Image`、Stretch-only `NineSlice`；只保存几何、颜色与 AssetId/图片元数据，不能提交 shader、GPU handle 或任意 paint callback |
| 自定义 Theme/外观 | 部分可用 | 可替换 `UITheme`、选择封闭 `UIStyleRoleId`、做属性级 override，在首个 retained node 前注册强类型 StyleClass/ColorToken、安装 node-local pseudo-state + literal/token-backed BoxFill rule，并在 owner thread/有效 Runtime phase 更新 ColorToken（reverse-dependency `O(affected)`）；尚无通用 selector / descendant 匹配 |
| 自定义交互 | 部分可用 | 可组合标准 Activate/Toggle/RangeInput capability、挂 routed listener 和使用现有控件 callback；不能注册全新的 Behavior/state machine |
| 安装后作为外部 SDK 使用 | 主要切片可用 | backend-neutral `Tina::GameSDK`、PlatformGlfw、DesktopBootstrap/RenderBgfx、UIFreetype 与 AudioMiniaudio 已有安装 consumer；Windows/Linux moved-prefix 及 Ubuntu producer → Debian consumer gate 已通过；待正式 ABI 策略 |

`UIElementBehavior` 在公开头中表现为正交 flags。Activate/Toggle/RangeInput/TextInput/Scroll/Select 已迁移到私有固定容量 side store：
创建时按 capability 对六个 pool 原子预检并发布 slot，destroy/事务回滚会释放并复用 slot；Activate action、
Toggle state、Range value/range setter/default behavior、TextInput selection setter/query 与 Scroll style/offset/metrics 按 capability 校验，
Select pool 持有 Dropdown 当前选项。`UIContextStatistics` 同时公开六个 pool 的 capacity、active 与 high-water。Slider paint/change callback/
Pointer drag geometry、TextEdit paint、ScrollView paint/thumb geometry，以及 Dropdown selection API、popup 关系、paint 与输入路由仍是对应 private kind 的具体能力；
TextInput/Scroll/Select resolver 当前仍选择 TextEdit/ScrollView/Dropdown，以复用既有输入与视觉路径，不受支持的混合组合继续返回
`InvalidElementDescriptor`。因此当前任意组合面仍是 Activate/Toggle/RangeInput；TextInput、Scroll 与 Select 只完成状态所有权迁移，
不能仅靠新增 flags 得到任意输入路由、滚动条视觉、Dropdown popup、Knob、自定义 drag state machine 或新的 Behavior SPI；更高阶
SPI 继续后置，不能绕过 committed snapshot 或 Render 边界。

### 案例：屏幕摇杆（product-side composition）

`include/tina/ui/UIVirtualStick.hpp` 与 `samples/virtual_stick` 是上表「自定义交互」那一行的具体样板：
**没有新 widget kind，没有新 Behavior，没有新 pointer 管道**。摇杆 = 两个 Element（base ring 用
`makeEllipseOutline`，knob 用 `makeSolidEllipse`）+ base 上四个 routed pointer listener
（ButtonDown / Move / ButtonUp / PointerCancel）+ 产品自己持有的 drag state。

三个必须知道的接线点：

- **base 必须显式 `setPointerHitPolicy(Targetable)`**。裸 Panel 默认 `Ignore`，只有携带标准 Behavior
  时才被自动提升，而自定义 drag 控件不携带。
- **knob 必须显式 `Ignore`**。它整段手势都在指针下方，若可命中就会从 base 抢走 press。
- **knob 和 base 是兄弟节点**。样例通过 `overlay.offset` 移动独立的 knob，避免受 base 的布局框约束。
  如果只需在固定区域内重画摇杆，也可以用 `setCanvasCommands()` 更新局部绘图坐标，保留元素的命中区域。

`capturePointer()` 是关键：它让指针移出 ring 之后 Move 仍然到达同一个 listener。摇杆逻辑本身在
`UIVirtualStick.hpp` 里是纯函数（无 `UIContext` 依赖、可单测）。几何与失败语义：travel 半径是
`baseRadius - knobRadius`（knob 不越出 base）、命中是圆形而非 Element 矩形、超出 travel 时 knob 夹到环上
并保持满偏（**不是**冻结）、deadzone 径向且外侧重标定（与 gamepad 后端同一形状，因此手指与实体摇杆手感
一致）、对角线归一化（W+D 不比 D 快 `sqrt(2)` 倍）、单一 pointer 拥有摇杆（第二根手指被忽略）、
release/cancel 一律回中。每一条都对应 cocos2d-x 圆形控件上的一个真实缺陷，详见头文件注释与
[平台输入](platform-input.md) 的 cocos2d-x 参考节。

## Tree 与事务提交

树、布局、命中、绘制和语义快照都有固定容量。提交失败时，上一份成功发布的快照仍可读。
输入路由使用上次提交的命中快照。`updateUI()` 的修改在渲染前提交，本帧可见，下一帧参与命中。

### 布局查询与提交成本

| 操作 | 成本与边界 |
| --- | --- |
| 按节点 ID 定位已发布的布局条目 | O(1)，包括 Hidden 和 Collapsed 节点。Menu、Tooltip、`hasCommittedLayout()` 和 `committedLayoutRect()` 共用该索引。 |
| 无变化的 `commitLayout()` | 先采样动画并推进 Tooltip 计时。若没有产生新变化且视口和安全边距不变，跳过快照重建。 |
| 仅绘制变化 | 每 32 个布局条目一组检查容量。分散的局部更新可分别写回，跳过中间位置和内容均未变化的绘制记录。 |
| 布局变化 | 干净子树可复用测量与排列结果。完整布局快照仍写入所有存活节点。 |

布局索引在创建 Context 时预分配，数据区占 `4 × nodeCapacity` 字节。Layout、Hit、Paint 和 Semantics
候选全部成功后，按布局快照的绘制顺序遍历一次，同时写入每个节点的 `paintOrdinal`、控件几何、
滚动偏移和虚拟行绑定。VirtualGridView 和 DataGrid 各自发布已实例化的条目。查询时核对完整节点 ID，
复用槽位的新节点无法读到上一代的矩形。提交失败或仅更新绘制时保留原索引和控件布局状态。

### 结构与增量布局

`UIElementBuildTransaction` 开始后其子树是 live retained state，但任何 committed view 都不能中途观察它；
成功 `commit()` 只结束 build guard，下一次正常 `commitLayout()` 才一次发布。预算耗尽、子节点 descriptor
失败、显式 reset 或析构都销毁 component root，从而统一回收子树、UTF-8、Canvas 与 Behavior slot；
`UIContextStatistics::componentBuild` 同时发布各池 requested/reserved/published/failure/outstanding counter。

Layout 使用窗口 logical extent，不直接读取 framebuffer pixel。content scale/resize 更新 layout size，但同一
WindowId 不重建 Context。clean-subtree measure/arrange reuse 已实现；ListView/TreeView 通过固定 row pool、
VirtualGridView 通过固定 item pool、DataGrid 通过固定 column/row/cell pool 支持 100k logical item/row 虚拟化。
DataSource descriptor、文本或容量失败时，候选 bindings/layout/paint/semantics 不发布，旧 committed snapshot 保持可读；
完整通用 dirty-range pruning 仍未实现。

Tree structure publication、subtree destroy 以及 layout/hit/paint snapshot 构建不依赖 C++ 调用栈递归；
专项 stress gate 使用 50,000 层 retained tree 覆盖这些路径。绘制顺序所需的 `paintLayer` 在 layout
preorder 中一次传播，publication 不再为每个节点重复回溯祖先链。

批量登记布局与绘制变化时，每个节点槽位预留 2 字节暂存本批次的脏标记。按首次访问顺序收集节点，
布局请求遇到本批次已访问的祖先就停止上溯。后续直接修改该祖先或请求绘制时，标记会合并到原位置。
收集成本随请求数与触及的不同节点数线性增长。容量不足时还会压缩一次已有队列，重新计入路由预留的槽位。
预检通过后每个节点只入队或合并一次。预检失败只清除本批次的临时标记，已有的有效更新仍可提交。

布局与批量登记共用一份预分配的前序索引。结构变更时从本次候选结构读取前序，单独提交过结构时使用最新的
已发布结构。布局快照按绘制层排序，不能用它恢复前序。批量登记从数组开头借用槽位，记录上次布局以来
覆盖的最长前缀，包括预检被拒绝的批次。增量布局只从结构快照恢复这段前缀，未借用时跳过恢复。全量布局
和失败后的全量重试重新读取整份结构。两种路径都无需沿父子和兄弟链再遍历一次树。

节点完成子项排列和虚拟行绑定后，就地清零自己的工作字节。绘制预检使用独立的分组记录，
增量布局无需额外清零。布局失败时，重试会覆盖所有存活节点的工作字节。

队列中节点 ID 的总字节数小于布局前序索引的总字节数时，只检查排队的节点，核实窗口、节点池与代际后
读取脏标记。队列密集时直接按前序索引读取。
两条路径均保留待提交的更新和路由预留。工作字节单独记录节点自身的 Style 或 Measure 标记，换行文本据此
判断能否复用测量结果，无需再逐节点查询脏标记。由祖先变化触发的测量仍可复用文本，排列后再检查最终宽度。

直接样式修改、父约束变化和继承的可见性变化共用一次向上排列标记。现有工作字节中的
独立一位记录当前节点到根的路径是否已标记，遇到已标记的路径就停止。每轮准备中，每个触及的节点最多
读取一次父索引来向上传播排列请求。子树的测量和排列仍独立检查。

向下登记布局工作时，只有整棵子树已覆盖本次请求才会跳过其后代，并继续检查兄弟节点。仅登记排列的子树
在收到测量请求时仍会补齐测量。深层 Flow 叶节点改变尺寸后，各层 Auto 容器在逆前序测量中依次改变尺寸，
同一轮内每条边至多为测量和排列各向下遍历一次。全量布局直接为所有存活节点登记两项工作及其子树完成位，
包括提交失败后的全量重试和响应式布局的后续全量轮次。完成位只表示工作已登记，仍需执行测量和排列。

### 绘制层与快照顺序

绘制层级依次为 `Content < Modal < Popup < Tooltip`。节点的 `UIPaintLayer` 取 `max(parentLayer, ownLayer)`，
只有 Modal、Popup、Menu（与 Popup 同层）和 Tooltip 会提升自己及其子树。

构建布局快照时只扫描一次结构前序。普通内容直接写入快照，其他层借用每个节点已有的布局暂存字段，
按前序串起同层节点。每次构建单独记录各层首尾，走到本次末项即停止，避免沿用上次提交的链接。
空层无需扫描，折叠节点仍保留布局条目。只有普通内容的页面每个节点只检查一次绘制层。

命中和语义快照依靠已写入的祖先条目建立父子关系，要求父节点先于子节点写入。
当前按子树提升绘制层，不提供单节点 z-index。Modal 层把遮罩绘制在普通内容之上，使显示顺序与模态输入范围一致。

活动菜单和所属菜单项单独排序。普通弹层写入后，先写父菜单及其菜单项，再写子菜单及其菜单项，最后写入
Tooltip 层。即使先创建了子菜单，父菜单仍排在它前面。布局快照排序从活动叶菜单向上走一次，每级只查询
一次父菜单。活动菜单借用已完成排列的工作字节作标记，用同层链接指向下一级。菜单项直接读取结构父节点
的标记。写入各级菜单时立即清掉标记，后续命中或绘制提交失败也不会影响重试。

`layoutOrdinal` 记录树的前序位置，Layout Debugger 据此识别连续的子树区间。`paintOrdinal` 记录布局条目在
绘制顺序中的位置。弹层可以改变两者的相对顺序，查询矩形时使用后者。

### 绘制缓存与容量预检

可通过 `lastLayoutPassCount`、`lastHitRebuildCount` 和 `lastPaintSnapshotRebuildCount` 检查各阶段是否执行。
绘制缓存直接从 dirty queue 查找变化节点，先校验节点代际，再读取槽位上的脏标记。
虚拟集合还会检查自身的行池，已单独标记 Paint 的行只刷新一次。焦点、悬停和按下状态仍检查上次与本次的交互节点。
缓存刷新不遍历整份布局，也不改变绘制顺序。节点的非空脏标记同时表示当前代已入队，重复写入合并到同一槽位。
提交失败会保留队列供重试。提交成功后，空队列无需清理，稀疏队列只清零队内条目对应的标记。
当队内节点 ID 的总字节数达到标记表大小时，改为连续清空标记表。两种路径都保留输入路由预留的槽位。
绘制快照按绘制顺序每 32 个布局条目一组。每组记录可绘制节点位图、容量上界和上次实际输出数。
普通根、面板、标签和按钮按脏队列及前后两次交互目标标记受影响的组。含其他可见控件的组每次重算，
覆盖光标几何和跨控件依赖。布局变化或动画采样时全量重算。

预检扫描各组的容量上界，只对需要重算的组逐项计数。重算组上次实际输出的条目合计少于快照一半时，
在备用缓冲中分段组装。例如同时更新顶部生命条和底部快捷栏，中间位置未变的背包图标无需复制。
某组因裁剪等原因改变实际输出数时，后续组即使内容未变也要按新位置修正绘制序号，直到新旧位置再次对齐。
若总长度改变，连续更新会补齐首尾并交换完整快照。分散更新只额外暂存位置改变的尾部，
所有阶段成功后才在预留容量内调整已发布缓冲的长度并写回各段。两条路径都只调用一次各待绘制节点的组装逻辑，
避免重复更新输入框光标和滚动状态。
预检失败时不改候选缓冲。绘制或后续语义提交失败时保留旧快照，重试全量预检。
每次成功发布绘制快照后，即使地址未变，也应重新获取视图。

预检和组装每次访问节点时，各合并一次直接过渡、样式过渡与时间轴的当前值。背景、边框、圆角、位移和文字使用
本次合并结果，背景与文字共用同一份量化透明度。结果只在本次访问内有效，失败重试时重新读取候选值。
没有活动时间轴时跳过属性索引查询。直接过渡和样式过渡共用按节点建立的轨道索引。每个节点槽位预留一个
32 位表头，轨道槽位在空闲时链接下一个空闲槽，占用时链接同一节点的下一条属性轨道。读取时校验完整节点 ID，
每个节点最多检查六种绘制属性，采样仍只遍历活动链表。尚未激活的样式预留只在有候选激活时参与绘制，
即使当前活动轨道数为零也会生效。回滚隐藏候选值，重试时按新的采样时间重新计算。
预检和组装都先读取节点实际显示的文本。没有显示文本且未获得文本输入焦点时，跳过文字绘制状态准备和字形处理，
背景、图像与控件图元照常绘制。空 TextEdit 获得焦点后仍发布光标和输入法预编辑文本。Dropdown 没有占位文字时，
选中项仍使用 Dropdown 自身的文字样式与禁用透明度。只有带图像的节点才复制布局项来分配图文区域。
组装文字时，每个字形最多生成一条绘制记录。剩余容量能容纳整批字形时直接写入，否则先排除零尺寸和
着色后透明的字形。若仍放不下，在写入这批字形的图集数据前返回容量错误。
栅格化文字只在同一行需要续画或调用方需要最终位置时累加字符进宽。省略号在从左到右的行末续画，
从右到左的行先画省略号再接正文。软换行的下一行直接使用内容起点，聚焦输入框的插入光标仍由选区和整形结果定位。
聚焦的单行 TextEdit 将完整文本（含输入法预编辑）按原有方向设置交给整形器，省去单独判断段落方向的整形。
多行换行后，各行沿用所属段落的方向。高亮只计算选区覆盖文字的行，换行符和空行不产生高亮。
预检和绘制按文本逻辑顺序扫描字素，处理完选区内最后一个完整字素就停止计算高亮。双向文字仍按整行的视觉位置绘制。
预检和绘制各自按行处理。需要栅格化的行直接用当次字形批次的字符位置、行宽和基线计算高亮、光标与滚动，
不再为选区或光标重复整形。正文透明时只栅格化含可见预编辑文字的行，按字形簇计入容量。
没有可见文字但需要定位选区或光标时，仅请求整形数据，空行也保留字体基线。
Style/Motion/Image 扩展必须沿用现有 counter/high-water，并由 `UI-PERF-001` 分别测量
clean commit、局部 dirty、active Motion 与 DisplayList 构建；口径见[性能与内存](performance-memory.md)和
[UI 框架设计](ui-framework.md#性能模型与合入门槛)。

`UILayoutStyle::padding` 同时参与 measure/auto-size 与 committed content box。所有 intrinsic-text
element（Label、Button、TextEdit、RadioButton、Dropdown/DropdownItem 及虚拟 List/Tree row）的文字
origin 都由 `UIContentAlignment` 在该 content box 内计算；多行文字回到同一 committed origin，
TextEdit pointer-to-caret、selection 与 caret 也使用该 origin。四边 padding 均参与固有尺寸和 content
box，不再由 paint/input 各自从 `worldRect + padding` 重算平行结果。空 TextEdit 没有 glyph metrics 时仍以当前
text style 的 line height 作为零宽 intrinsic content，因此默认 caret 保持在 padded content box 内垂直居中。

## 输入与默认行为

Pointer route 顺序为 Capture → Target → Bubble。listener 可以分别：

- stop propagation；
- prevent default action；
- consume 当前 transition，阻止 Gameplay Action；
- claim held continuous control，直到真实 release/reset；
- `capturePointer()` / `releasePointerCapture()` 改变后续 transition 的 routed target，同时保留物理
  `pointQuery.target` 供 drag/drop、hover 与边界判断使用。

这些语义互不隐式替代。Primary Up 是 capture release barrier。capture target 被禁用、销毁、Hidden/
Collapsed，或因新 Modal 离开 committed scope 时，UI 沿原 committed ancestry 合成一次
`PointerCancel` 再释放；该 kind 只允许 listener 注册，外部 `routePointerInput()` 不能伪造。输入流
cancel/reset 按指针槽向显式调用 `capturePointer()` 的监听器派发一次取消，再清理按压、焦点与编辑状态。

指针移入、切换或移出控件时，若只有悬停外观变化，下一次提交只更新绘制，复用已发布的布局、命中和
无障碍语义快照，`semanticsRevision()` 保持不变。同一帧的焦点、勾选或布局变化仍会触发语义更新。
窗口级取消时内置控件的自动捕获随按压状态静默释放。单指取消只影响指定指针。取消沿原命中路径取
局部坐标，不伪造普通 Up，也不允许同帧失败后重放已经发生的 callback 副作用。同一指针的主键按下会先
取消尚未完成的显式拖动，再对新位置做命中检测。例如中键平移时按下左键，画布先恢复原位置。

指针路由按节点索引定位捕获目标和活动 Popup。没有对应节点时直接跳过查找。布局提交失败时，
索引可能指向候选布局中的位置。路由会核对已发布快照中的完整节点 ID，错位时在该快照内重新查找。
这些查找不计入物理命中查询的 `visitedEntryCount`。

当前默认行为：

- 通用空间焦点：已有普通控件焦点时，Keyboard Arrow 与 Gamepad D-pad 复用
  `UIFocusNavigationDirection`，按 committed `worldRect` 在 Left/Right/Up/Down 半平面内选择候选；优先
  同轴 beam，再比较主轴间距、次轴间距和稳定 paint ordinal。无焦点、无方向候选或边缘不 wrap 时不消费
  Gameplay input；成功移动后以固定容量 latch 消费匹配 release；
- Button：primary pointer pressed/action，Enter/Space/KeypadEnter/Gamepad South activation；
- Checkbox：Pointer/Keyboard/Gamepad toggle；
- Slider：Pointer drag、range/value clamp；`requestFocus()`、Tab、空间焦点与 Primary drag 都收敛到同一
  committed keyboard focus；focused Slider 将 Left/Down Arrow 与 D-pad 映射为 Decrease，将 Right/Up
  映射为 Increase，复用 Pointer/UIA 的 min/max/step/clamp、量化、value storage 与 callback 路径；
- RadioButton：同一直接父节点互斥，Pointer/Keyboard/Gamepad selection；
- ScrollView：wheel、thumb drag、轴向 clamp 与持久 pointer capture；`Auto` scrollbar 只有在对应轴
  `contentExtent > viewportExtent` 时才绘制并参与命中；
- Dropdown/Popup：Pointer/Keyboard/Gamepad 开关与选择，Up/Down/D-pad 导航，Escape/Gamepad East dismiss，
  Tab/Shift+Tab 关闭并退出 Popup scope，外部点击关闭且阻止 click-through；
- Menu/MenuItem：Up/Down/Home/End、D-pad Up/Down 导航，Escape/Gamepad East dismiss；Command/Check/Radio
  复用默认 Activate，Separator 跳过，inside chrome/outside Down barrier 阻止 click-through；
- Tooltip：Pointer hover、键盘 focus 或显式 Manual show；initial/reshow/dismiss delay 由可注入 monotonic clock
  推进；Pointer Down/wheel/text input 与 Anchor/Modal 失效关闭，始终 click-through 且不改变 focus/capture；
- ListView：Up/Down、PageUp/PageDown、Home/End、Keyboard/Gamepad activate 与 stable-key selection；
- TreeView：沿用集合导航，并以 Left/Right 折叠、展开或移动到父/子项；
- VirtualGridView：响应式等宽列、纵向滚动；Left/Right 移动到前/后相邻 item（可跨 logical row），Up/Down/Page 保持 logical column
  跨行移动，Home/End 到首尾可用 item，disabled item 会沿命令方向继续搜索；
- DataGrid：固定 authored 列宽、虚拟 logical row 与双轴滚动；Left/Right 切换 column，Up/Down/Page 保持 column
  跨行移动，Home/End 到首尾可用 cell，disabled row 跳过；Pointer 选择完整 row/column cell，Activate 只对当前
  committed 且 enabled 的 cell 成功；
- ListView/TreeView 的 `rowHeight` 是精确行高，必须容纳当前 `CollectionItem` 单行文本；内部 row 仅保留
  横向 padding，纵向内容盒使用完整行高并居中放置文本。字体 raster batch 显式发布 line-top baseline，
  glyph paint 与 clip 必须完整落在所属 row 内，不能依赖下一行覆盖或静默裁掉 descender；
- TextEdit：Pointer focus/selection，Tab traversal，Left/Right/Home/End、Backspace/Delete、Shift selection、
  Ctrl+A、剪贴板 Ctrl+C/X/V（含 legacy Ctrl+Insert/Shift+Insert/Shift+Delete）、committed text 与 IME；
- ProgressBar：非交互 determinate range/value，hit policy 为 Ignore。

搜索结果可以用 `setTextEditNavigationTarget(input, results)` 关联单行 TextEdit 与同一 root 的
ListView / TreeView / VirtualGridView。输入时用 ↑↓ 逐项浏览（多列网格从左到右逐行遍历），PageUp/PageDown 翻页，Enter 或小键盘 Enter 确认，
输入焦点和光标留在原位。手柄也沿用相应的集合命令。左右和 Home/End 保留给输入框。
IME 组合期间、目标未提交、被模态层阻挡或失效时暂停转发。解除关联用空节点 ID。
在 Update 中用 `takeListViewActivation`、`takeTreeViewActivation` 或 `takeVirtualGridViewActivation` 取走最后一次激活快照。
TreeView 激活时重新定位选中键，返回当前可见行的索引和层级。空格仍可输入到搜索框，焦点移到树上后才用于展开或折叠。
查询和确认落在同一帧时先消费旧快照，再重建结果，避免按旧索引执行新的条目。

RangeInput 调值在 Dropdown/ListView/TreeView/TextEdit 等复合方向控件之后、通用空间焦点之前路由。
只有成功改变 value 的 Down 才用 fixed-capacity exact-control latch 消费匹配 Up；焦点或 enabled 状态在
Down/Up 之间变化不会泄漏半个 transition。read-only 或边界值目标不修改、不 latch、不误触发空间焦点，
未消费 transition 继续对 Gameplay 可见。

`UIFocusScopeMode::Contain` 将 Tab/Shift+Tab 限制在已提交的焦点范围内。按键沿已发布的命中顺序
向前或向后查找，到边界后循环，找到可用控件即停止。范围内仅有当前控件时仍消费按键，焦点不移动。
`activeFocusScope()` 返回当前焦点最近的已发布范围。没有有效焦点或范围时返回活动 Modal，若无 Modal 则返回空节点。
显式调用 `requestFocus()` 时，未提交、隐藏、禁用、不可命中、不可聚焦或处于活动模态框外的节点会被拒绝。
最后绘制的 committed visible Modal 是 active Modal，屏蔽下层 hit/Tab 并消费 backdrop 输入；嵌套 Modal
逐层保存和恢复焦点，跨 root Modal 释放后也恢复原 root 的有效焦点。提交时用同一条已校验的命中记录
确定键盘焦点和文本输入目标。打开 Modal 时若原焦点不可用，按命中顺序选取范围内首个可聚焦控件。
关闭内层 Modal 后，外层原先聚焦的 TextEdit 若仍可用，会恢复焦点和可见区域内的插入光标。
即使打开外层 Modal 前没有焦点，这条规则也适用。同一次提交打开多层嵌套 Modal 时，可以整棵销毁或分层关闭。
只要外层仍在，焦点就留在弹窗内。最后一层关闭并成功提交后，焦点回到打开前仍可聚焦的控件。
Modal、焦点和指针捕获的变化与绘制和语义快照一起发布。
提交失败时不发送 `PointerCancel`，也不释放旧捕获。空间方向导航
沿用已发布的 Modal 和 Contain 范围，优先选择与当前控件沿移动方向对齐的目标，几何评分相同时按绘制顺序选择。
只有评分可能胜出的目标才检查焦点范围和实时状态。禁用、不可命中及 Dropdown/List/Tree 的内部项不会成为
通用候选。Dropdown、ListView、TreeView 与 TextEdit 始终优先执行各自的方向命令。

Dropdown 展开后，若焦点尚未落在可用选项上，上下键优先定位已选项。已选项不可用时，下键从首项、
上键从末项开始查找。焦点进入选项后，沿已发布顺序找到该方向的第一个可用选项即停止，跳过刚被禁用的项。
到达边界仍消费按键，焦点不回绕。移动焦点不会更改选中值。
Tab / Shift+Tab 关闭弹层，以 Dropdown 本身为起点，在其已发布的焦点范围内向前或向后循环查找，
跳过弹层内的节点和已禁用的控件。找到首个可用控件即停止，若没有其他目标，焦点回到 Dropdown。

### 状态反馈与 Motion

Button 已有真实点击反馈。默认 Theme/control paint 仍是**即时状态切换**；当 Context 显式配置
stylesheet `BackgroundColor` transition，匹配 stateful BoxFill rule 的节点会使用 paint-only 动画：

- hover/focus/pressed/disabled 选择各自背景色，pressed 优先于 hover/focus；
- pressed 时交换亮/暗边框并把 shadow offset 收为零，形成按下深度；
- Pointer、Keyboard、Gamepad 与 UIA 最终复用默认 action/callback，不等待视觉效果结束；
- 未配置 stylesheet transition 时，状态改变只使后续 paint snapshot 采用新值；配置后使用 monotonic clock、
  duration/delay/easing，并在再次变化时从当前 presentation value retarget。

ADR 0026 的 typed keyframe timeline 已加入同一个 `UIContext` 时钟：generation-safe `UITimelineId` 引用
Context-owned definition，track 使用 typed color/scalar/offset keyframe；create/replace/play 先预检
definition/track/keyframe/active-index 容量和 owner conflict，再原子发布。再次 play 从当前 presentation
retarget；active cancel/destroy 与 reduced-motion play 落 final target，inactive cancel 为 no-op，inactive
destroy 只释放 definition。不同 Context、stale generation、direct/Style transition owner 冲突均 fail closed。

创建和替换时间轴时，先校验节点所属窗口、Context 和代际，再用每个节点槽预留的 2 字节属性掩码检查重复绑定。
掩码独立于播放中的属性占用表，成功或失败都只清理本次已检查的轨道对应的槽。定义校验的开销与轨道数和
关键帧数之和成正比。替换时只校验一次新定义，随后为仍在播放的旧定义登记脏节点。若登记失败，原动画继续
播放。成功时旧动画落到最终值，新定义沿用原 ID，等待下一次 play。

每条轨道从上次成功采样的区间开始查找。连续向前播放时，同一区间只检查一次，跨过的区间按需向前遍历。
`lastSampledKeyframeSegmentCount` 统计本次实际检查的区间总数，直接读取末帧时为零。时间回退到当前区间
起点或更早时从头定位，内部关键帧仍归入以它结束的区间。重新播放时从首段开始，retarget 先按旧时间轴
采出新的起始值。区间位置与插值一起提交或丢弃，布局提交失败时重试仍以最后成功的位置和当前绝对时间为准。

销毁子树时，每个节点通过已有的 9 个属性槽查找活动时间轴，并校验窗口和节点代际。没有活动时间轴时跳过查询。
一条时间轴即使绑定该节点的多个属性或子树中的多个节点，也只取消一次。取消时清除整条时间轴的属性占用，
存活节点落到各自的最终值，无关时间轴继续播放。查找无需遍历其他时间轴，也不增加索引内存。时间轴定义保留，
含失效节点的定义必须先替换绑定才能重播。

Direct API 即使走 `duration=0` 或 `reduced-motion` snap，也会先完整校验 property、duration、delay 与
easing；非法调用不写 retained target、不取消既有 direct owner，也不产生 Paint dirty。`CornerRadius`
direct/playback 只接受 Rectangle box paint；timeline definition 可在 Ellipse/Line 状态下 create/replace，
因为 primitive 是可变 retained capability，但每次 play/retarget 都会重新预检，切回 Rectangle 后才能播放。
非对称 authored 四角仍可通过显式 scalar keyframe-0 timeline 启动并收敛到 uniform target。

`setBoxPaint()` 对 active direct BackgroundColor/BorderColor/CornerRadius 采用 setter-wins：dirty 预检成功后
一次取消这些 owner；dirty 容量失败则保留全部 owner 和旧 paint。任一对应 active timeline owner 存在时，
setter 原子拒绝，调用方必须先显式 cancel；Opacity/VisualOffset timeline 不阻止 box-paint setter。

direct transition 与 Style `BackgroundColor` transition 仍只覆盖 paint 属性。Timeline 在相同 paint 属性之外，
还允许 `LayoutWidth`、`LayoutHeight` 与仅由 Overlay placement 消费的 `LayoutOffset`。含 layout track 的 sample
会同时暂存同 timeline 的 paint track 与同帧 direct transition，再从同一 interpolated geometry 构建 Layout、
Hit、Paint、Semantics candidate；全部 builder 成功后才提交 presentation、completion target、active owner 与
snapshot。任一阶段失败保留最后成功 snapshot/presentation 和 active playback，下一次按绝对 monotonic time
重试。`reduced-motion` 立即清空 active index 并写 final target，最终几何由下一次普通 `commitLayout()` 一次
发布。Motion 不延迟 callback、改变 generation owner 或建立第二套 update loop。

现有控件的状态视觉还没有统一成通用 VisualState，各控件仍由既有输入状态直接解析 paint。Checkbox 的
外 indicator 与 RadioButton indicator 已使用同一 hover tracking，采用 pressed > hover > focus > normal
优先级；disabled 继续使用共享 widget opacity，checked/selected 前景不建立第二份状态。Slider 已对齐
`Focusable` 契约：私有 trait、显式/Tab/空间焦点与 Primary drag 使用同一 committed focus，semantics
发布真实 focus；其 thumb 的状态优先级为 drag > focus > normal，产品主题用 `focusRing` 提供 focus 色。
ListView/TreeView 的 selected overlay 也复用既有 row hover/press 与 collection focus，采用 pressed > hover >
focus > selected；虚拟 row 不保存第二份状态。TextEdit 通过独立 `UITextEditPaint` 复用唯一
`hoveredPrimaryControl`、`armedTextEdit` 与 committed text focus，背景按 disabled > pressed > hover > focus >
normal 解析；selection/caret 颜色也由同一 paint 提供。Primary Up/cancel、disable、Hidden/Collapsed、destroy
与 Modal scope change 均沿既有状态清理和原子 commit 路径移除 stale focus/pressed feedback。

当前 direct/Style Motion 保持 fixed-capacity 且只覆盖 paint-only 属性：背景/边框/文字颜色、opacity、统一圆角和
visual offset；typed timeline 额外开放上述三项 bounded layout 白名单。声明 transition 的匹配节点在 Style 绑定/候选阶段持久预留 BackgroundColor track；启用时
对已有节点先做全量容量预检，容量不足保留旧 spec，输入状态变化只激活已预留槽。reserved 与 active
分别统计 count/high-water；reduced-motion 直接落到 target，不进入 active list。建议 Button hover
80-120ms、press 40-60ms、release 80-120ms；
direct paint animation 不得改变真实 hit rect；layout timeline 必须让可见 rect 与 committed hit rect 同时发布。
两类动画均不得延迟 callback、隐式延期 `destroy()` 或建立第二套游戏 update loop。spring/inertia、
loop/seek/pause/repeat/yoyo/completion callback 与白名单外 layout property 仍未开放。

## Text、UTF-8 与 IME

所有 UI 文本是 strict UTF-8，无 embedded NUL；MSVC target 使用 `/utf-8`。TextEdit 默认保持单行；启用
`UITextEditMultilineConfig` 后接受 LF、支持 fixed-capacity visual-line records、soft wrap、二维 caret/selection/
hit-test、Up/Down/Home/End、垂直滚动与边界 wheel 透传。CR 仍拒绝，selection/caret 仍按 Unicode scalar index
维护，不把 UTF-8 byte offset 暴露给游戏；编辑、删除、导航和替换位置会对齐无第三方依赖的 UAX #29
grapheme 子集。真实字体路径现用 HarfBuzz/FriBidi，字形与 scalar caret map 分离；能力与验证边界见 [MSDF 报告](ui-text-msdf-report.md)。

多行 TextEdit 的上下键按已提交的视觉行定位。首次移动至多对当前行和目标行调用 `shape()`，
连续移动时保留开始移动时的光标水平位置，只需计算目标行。空行和直接收起选区无需整形。
导航不复制全文的字形定位数据，也不受单次绘制的字形图像数量上限约束。
开启垂直滚动时，输入、移动光标和扩选会让光标所在的视觉行保持可见。
软换行边界按光标所在的一侧定位。输入法预编辑产生的额外滚动只用于组合文本显示，取消后恢复原文视图。
手动滚轮浏览时，普通重绘不会把视图拉回光标。失焦后保留自动换行和垂直滚动位置，隐藏选区和光标。
未聚焦时也可以用滚轮浏览，原文绘制和点击定位共用已发布的视觉行和垂直偏移。

多行 TextEdit 在计算绘制容量和生成绘制条目时，先按内容框确定滚动位置，再用内容框与祖先裁剪区的交集
查找需要绘制的视觉行。部分可见的行也会参与绘制。使用字体时，上下各预留一个字号和一个设备像素，
以容纳越过行框的笔画和基线吸附偏移。范围外的行不栅格化，也不占用绘制条目或写入字形图集。
父容器完全遮住输入框时仍保留光标跟随产生的滚动位置。

多行原文的视觉行随 Layout 一起生成和发布。仅更新命中策略、光标、滚动或焦点时，若布局未变，
绘制容量计算和绘制条目生成直接读取已发布的行，跳过原文的全文整形与换行。
排版时记录每行的 UTF-8 起止字节偏移，范围不含换行符。滚动到文末时，两个绘制阶段都能直接截取
可见行，无需从文首扫描。点击和拖选时，若输入框无需重新测量，也直接按字节范围截取命中行。
文本已修改但布局尚未成功提交时，仍按已发布的行高和滚动位置选行，再沿当前文本的字素边界
一次解析行首和行尾。落在组合字符内部的端点移到该字素之后，越过文末的端点收回到文末。
布局有效时，键盘导航和 `setTextSelection()` 按码点二分查找视觉行，从所在行开始校验选区端点。
折叠选区只校验一次。首次发布前、正文改动待重新布局或提交失败时，选区校验沿当前正文查找字素边界。
键盘导航从所在行开始查找相邻字素，上下键直接截取所需行。
文本修改后到下一次布局提交前，Home、End 和上下键按当前文本的换行符和
文末定位，仅保留仍位于两个非换行字素之间的已发布软换行点。这样同一帧内连续输入和扩选时，
新增的行立即可达，删除的行不会留下越界光标。按宽度重新计算软换行仍在布局阶段完成。
光标跟随产生的垂直偏移随 Paint 成功提交，提交失败时点击定位沿用先前的偏移。
启用垂直滚动的多行 TextEdit 在按住主键拖选且指针越过内容框上下边缘时，会随帧更新滚动。
即使指针停在原处，每隔至少 50 毫秒也会滚动一个视觉行，并从原锚点扩选到新视口边缘。
回到框内、释放主键、取消捕获或到达滚动边界后停止。绘制提交失败时保留先前的选区和滚动位置，
下一次提交可重试同一步。

输入法预编辑期间，同一个聚焦输入框在容量计算、绘制和后续重绘之间复用组合文本和视觉行。
仅移动组合光标时，只比较预编辑片段的 UTF-8 字节，跳过全文拼接、整形和换行。每次仍按当前光标
重新定位可见行、滚动视口和输入法矩形。字体后端返回的临时数据只在当前行使用，不跨行或跨阶段保留。
布局重建（包括正文、字体或样式变更）、替换选区、预编辑文字、内容宽度或
栅格缩放变化会重新排版。组合结束、取消、提交回滚或其他节点覆盖临时行时丢弃复用记录。

单行 TextEdit 聚焦时会在内容框内水平滚动，使当前光标保持可见，包括输入法组合期间的光标。
居中或右对齐时，输入法预编辑先按替换选区后的整行宽度对齐，再计算滚动量。
预编辑期间保留正文的水平偏移，取消时恢复原来的视口。
若内容框不变且预编辑光标位于组合文本末尾，确认相同文字时，字形和光标都会留在原位。
字形、选区和光标使用同一水平偏移。偏移随 Paint 快照一起发布，鼠标点击和拖选使用已发布的偏移。
按住主键拖出单行输入框的左右边缘时，先按内容框边缘定位，框外距离不会让选区跳到文首或文末。
指针停在框外时，每隔至少 50 毫秒从原锚点继续扩选一个字素。字体提供视觉坐标时按拖动方向
寻找相邻的插入点，宽于内容框的字素也可以越过。反向拖动会重新计时，回到框内、松键、
取消捕获或到达边界时停止。绘制失败不会推进选区、视口或计时，下一帧可立即重试。
失焦后恢复原有的文本对齐及裁剪或省略规则。

多行 TextEdit 的插入点靠近或恰好落在内容框右边界时，光标向框内收齐，绘制和输入法定位使用
同一个矩形，文字和选区保持原位。聚焦的 `NoWrap` 输入框在插入点越过左右边界时水平滚动，
所有可见行和选区共用同一偏移。滚轮浏览其他行时保留该偏移，失焦后回到原始水平位置。
点击和拖选按上次成功提交的水平偏移定位。输入法预编辑可临时移动视口，取消时恢复正文的位置。
`SoftWrap` 仍按原位置裁剪超宽字素。祖先裁剪不会改变输入框的滚动范围或把光标吸附到裁剪边缘。

使用字体绘制的 TextEdit 按视觉行共享字形、光标和选区的基线原点，包括输入法组合文本。
渲染时，`Baseline` 只吸附基线，`RunOrigin` 同时吸附行起点的横坐标，`None` 保留原始小数坐标。
光标和选区边缘保留浮点精度，整数包围盒仅用于裁剪和剔除。点击命中和输入法定位仍使用逻辑坐标。

### 独立文本测量

`context.text().measureText(utf8, style, options = {})` 在绘制前返回按值持有的 `UITextMetrics`，复用节点文本的
`measureWidgetText`、当前字体/fallback chain 和 HarfBuzz shaping；没有已打开的字体时使用 placeholder
估算。返回未约束的逻辑行盒（含空格 advance，不是 ink-only 包围盒），不会创建临时 Label、写入文字节点
存储、标记 dirty、发布布局/绘制或上传字形。空串尺寸为零，非法 UTF-8/字号及后端错误正常返回失败。
此查询仍是 owner-thread API，允许更新内部 shaping cache。普通游戏用
`PrimaryWindowUITreeUpdater::measureText()`，保持原有 phase epoch、跨线程检查与首错记账。

`UITextMeasureOptions` 的 `maximumWidth` 是扣除 padding 后的内容宽度；默认 infinity、不软换行，0 是真实
零宽约束。`Words` 与 `lineClamp` 走与 retained Label 绘制相同的 `UITextLineLayout`，不拆 grapheme/HarfBuzz
cluster，最终行按实际方向重新 shaping。`codepointCount` 包括全文 LF，clamp 不改变原文计数。
普通 Label/Button 可用 `layout.size` 的 `Auto` 加 padding 自动适配；固定 width + Auto height 会按内容宽度重测。
Flex 的 Stretch/grow/shrink、min/max、aspect ratio 仍可能覆盖 intrinsic 大小，不应把 Auto 当成忽略父约束。

```cpp
const Tina::UI::UITextStyle style{.logicalSize = 15.0F};
auto measured = context.text().measureText("HP 10 COINS 20", style);
if (!measured) { return Tina::Core::failure(measured.error()); }
const float boxWidth = measured->measuredSize.width + 20.0F;
const float boxHeight = measured->measuredSize.height + 12.0F;
```

`IUITextRasterizer::shape()` 只生成逻辑几何，不生成 MSDF/像素或写 atlas；换行、TextEdit hit/caret/selection
统一使用它。文本字节预算与每次 raster 的 glyph/像素预算分开。行布局和 IME 绘制临时存储由 UI owner 的 PMR
按需增长并复用，删除内部 4096 行/64 KiB 栈限制；字体的 `initialFaceCapacity` 只预留，fallback 同样按需增长。
这不等于整个 UI 已动态化：node/snapshot/text arena、Grid track、虚拟集合 materialized pool 和 atlas 仍有明确预算，
更换这些 owner 必须同时保持 generation 与失败提交原子性。见 [ADR 0064](adr/0064-measurement-and-publication-costs.md)。

### 剪贴板

`UITextSystem::routeTextClipboardCommand(window, platformFrame, sourceSequence, UITextClipboardCommand, IClipboard&)`
把 Copy/Cut/Paste 路由给当前 committed text focus。剪贴板是必填参数而非可选依赖：`UITextEditCommand`
的每一条都是 text+selection 的纯函数，剪贴板命令额外需要一个 `IClipboard`，两者分成独立 enum 后
「忘记传剪贴板」就是编译错误而不是静默失效。

契约要点：

- Copy/Cut 在写入成功之后才删除。写入被拒（Win32 上另一个进程持有全局锁是常态）时选区保持原样，
  否则用户会同时失去选区和剪贴板内容；
- 空选区上的 Copy/Cut 返回 `consumed=true, applied=false` 且**不清空**剪贴板；
- Paste 先用空 span 探测长度、按精确大小分配、只读一次，然后按实际 `bytesWritten` 收缩 —— 两次调用之间
  剪贴板可能被别的进程改写；
- 单行 TextEdit 在第一个 `'\n'` 处截断并置 `truncatedToFirstLine=true`。整条拒绝会丢掉用户明确要求的
  数据，拼接行会伪造剪贴板上不存在的文本；
- 插入复用 `routeTextInput`，因此选区替换、字节上限、caret 落点与 change 事件与手动输入完全一致。

Runtime 侧由 `UIInputRouteProducer` 认领 Ctrl+C/X/V 与 legacy Ctrl+Insert（Copy）、Shift+Insert（Paste）、
Shift+Delete（Cut）。识别到的组合键**无论平台有没有剪贴板都被认领**：放行会让 Shift+Delete 落到普通
Delete 上，选区被删掉而什么都没复制。平台无剪贴板时 `IPlatformBackend::clipboard()` 返回 `nullptr`，
`GameStateEnterContext::clipboard()` 转发同一个值，生命周期规则与 `renderDevice()` 相同。

普通 intrinsic text 通过 `UITextWrapMode::{NoWrap,Words}` 表达换行；`makeLabelElement()` 默认 `Words`，按最终
committed content width 优先在 ASCII 空格/Tab 边界断行，长词和 CJK 按 grapheme/shaping cluster 硬折行，显式 LF 保留。
Measure 与 Paint 共享同一 line cursor，并在 Flex grow/shrink、Grid area、ScrollView viewport 或 responsive rule
改变最终宽度后重新测量高度。`UITextWrapMode` 不控制 TextEdit；TextEdit 仍只通过
`UITextEditMultilineConfig`/`UITextEditWrapMode` 管理编辑 visual rows。Runtime facade 对应暴露
`setTextWrapMode()/textWrapMode()`。

`UITextLineClamp::maximumLines` 为普通 `Words` 文本提供有界 visual-line 数；零表示不限制，正值在仍有隐藏文本时
把最后一条可见行按 grapheme/shaping cluster 缩短并追加 U+2026。Measure 与 Paint 共享 clamp cursor，所以 layout 高度、
固定 paint 容量预留与最终 glyph run 一致；Semantics/UIA 始终发布完整 authored text。它不复用单行
`UITextOverflow::Ellipsis`，也不允许用于 TextEdit 或 `NoWrap` 文本；Runtime facade 暴露
`setTextLineClamp()/textLineClamp()`。

### 单行溢出与 typography

`setTextOverflow(node, UITextOverflow)` 控制单行文本超出 content box 时的行为。默认 `Clip` 保留全部
glyph 并依赖 content-box 裁剪；`Ellipsis` 丢弃放不下的尾部 grapheme cluster 并追加 `UITextEllipsisUtf8`
（U+2026），因此不会把 cluster 切成两半。三条边界：只作用于未聚焦的单行文本（聚焦 TextEdit 需要完整
run 定位 caret/selection，多行 box 换行而不省略）；含显式 `\n` 的文本退回 `Clip`；content box 宽度非正
时不截断。截断在 paint 阶段按已提交 content placement 解析，所以属性只标 Paint dirty，intrinsic measure
与 accessibility name 继续发布完整文本；布局提交必然重建 paint snapshot，宽度变化会自动重算截断点。
若字体缺少 U+2026 的可见字形，省略号不产生 paint entry，退化为无标记硬截断。
`Words` 与单行 `Ellipsis` 是显式互斥契约；需要省略的 Label 必须先选择 `NoWrap`，setter 不隐式更改另一项作者意图。
Runtime 产品通过 `PrimaryWindowUITreeUpdater::setTextOverflow()/textOverflow()` 使用相同契约与 phase
capability 校验。

ListView 和 TreeView 的行由框架管理。两者都支持将 `rowTextOverflow` 设为 `UITextOverflow::Ellipsis`，
绘制时省略超长标题，Semantics/UIA 保留完整名称。行描述符的 `icon` 只在有图时占用一个图片槽和行首空间。
默认图标边长 16、间距 6 逻辑像素。树图标位于缩进和展开箭头之后，单击图标选中该行，箭头独立控制展开。
修改 `indentation` 或 `disclosureExtent` 后，箭头的命中区域随布局一起更新。提交前或提交失败时，仍可点击原位置的箭头。
大树可提供 `findVisibleIndex`，选中项移动后直接按稳定键查询。返回空值表示当前不可见，返回了错误的键或越界索引时命令失败。

在 ListView、TreeView、VirtualGridView、DataGrid 中按住条目时，如果滚动或刷新使同一节点改绑其他键、解绑或禁用，
布局发布成功后会沿原捕获路径发送 `PointerCancel`，松开不会选中新条目或切换新树行的展开状态。
DataGrid 同时核对行键和列键。仅更新同键条目的文字或图标会保留按压，提交失败也不会取消原捕获。

四种集合按槽比较自有文字字节，内容相同就复用度量，仍更新键、禁用、图标和语义。
`UIContextStatistics` 的 `lastLayoutCollectionTextMeasureCount` 与 `lastLayoutCollectionTextReuseCount`
统计最近一次成功提交中各轮布局绑定的非空文本，空内容不计。图片池到第一次实际写入时才备份以供回滚。
图片槽满时，ListView、TreeView 和 VirtualGridView 可接手后续将重新绑定的行所占的槽。
仍然复用的集合和独立图片保留原槽，候选布局失败时恢复上次提交的图片归属。
仅兄弟节点变化时，复用的集合保留树行缩进、纯图片留白和未绑定行的折叠状态。
VirtualGridView 按已提交窗口计算目标槽位，从节点池较近的一端查找，并复核该槽位的已提交逻辑索引。
DataGrid 在校验固定节点池时，将表头、行和单元格顺序写入已有的预留数组。每轮布局只累加一次列宽，
同列单元格共用表头的横坐标和宽度，横向滚动和小数列宽也遵循这一规则。

**地图图块选择**。用 `UITilePalette::Create` 指定图集源矩形、单块像素宽高、四边留白、横纵间距。
余量必须恰好容纳整数块。将 `palette.dataSource()` 绑定到 `makeVirtualGridViewElement()` 创建的网格，
使用 `UITilePalette::gridStyle(32.0F)` 设定最小列宽与行高。面板列数依视口变化，图集列数固定。
选中或激活后把 `selection.key` 交给 `palette.tileForKey()`，得到图集行列和像素矩形。
例如三列图集的键 3 始终指向第 0 行第 2 列，即使面板已变成两列。图集中的块按需计算，
每个已物化图块占用一个图片槽，默认最近邻采样。可选的逐块元数据提供无障碍名称及启用状态，
未命名的纯图片项使用稳定键生成名称，例如 `Item 3`。
数据源借用 palette、元数据和名称，替换或解绑数据源之前须保持其地址和寿命稳定。重新绑定图集后丢弃旧键。

**矩形图块印章**。将第一次选择的键传给 `palette.setStampAnchor(key)`，成功后调用
`updater.invalidateVirtualGridViewItems(grid)`。随后点击另一块或用方向键移动主选中项，
网格按图集行列高亮两个端点之间的矩形。只有主选中项获得焦点并响应激活。
调用 `palette.stampForKey(selection.key)` 取得 `UITileStamp`，按局部列和行读取 `keyAt(column, row)`，
禁用块保留空位。四列图集中，从键 11 反向选到键 2，三行依次为 2 和 3、6 和 7、10 和 11。
键 6 禁用时第二行第一格为空，缩窄面板也不会改变各格位置。印章只记录边界、图集列数和借用的元数据，
创建和单格查询均为常数时间。调用 `clearStampAnchor()` 并使网格数据失效即可恢复单选。

`UITheme::typography` 是唯一命名字号 ramp（`display`/`title`/`section`/`body`/`control`/`caption`，
logical px），由 `validateProductTheme` 要求每级有限且为正。控件 chrome 与
`makeDisplay/Title/Section/Body/Secondary/Caption/AccentTextStyle` 都从该 ramp 取值，产品换字号只需替换
整个 ramp。`makeCompactTypographyScale()` 是 Tina Studio Compact 的紧凑桌面 ramp（20/16/15/14/14），
Editor 使用它。

文本路径：

```text
Intrinsic element text (Label/Button/TextEdit/Radio/Dropdown/List/Tree row)
  -> HarfBuzz / BiDi / cluster fallback / logical caret map
  -> glyph-index cache / outline MSDF or color bitmap
  -> UI-owned bounded RGBA8 atlas
  -> committed paint
  -> Render UIDisplayList Glyph command
  -> exact glyph vertices + private bgfx median/derivative or color shader
```

FreeType 在首次绘制字形时，把字体单位下的标称水平进距和每 em 的单位数存入对应的字形图片缓存项。
同一字体代次、字形索引和栅格尺寸命中后，滚动重绘只需按当前逻辑字号换算 `nominalAdvance`。
实际排版仍使用整形结果 `advance`，保留字偶距、组合标记和制表符间距。
每个缓存项增加 8 字节，默认 4096 项共增加 32 KiB。预烘焙字形也在首次使用时查询，不改变 `.tmsdf` 格式。

预检和绘制仍分别校验文字。FreeType 在原有单次字形缓冲区内保留最近组装的多段字形，按整形缓存的代次和槽位复用。
整段都是 MSDF 时可跨 DPI 复用。含彩色位图的行还要求横纵缩放比例一致。命中后仍从当前整形结果取得光标映射，
并返回当前有效的像素范围。
缓冲区空间不足时清空这些记录再组装，单段上限仍为 `maxGlyphsPerRaster`。整形缓存重置、字体链变化或
新增预烘焙字形会使旧记录失效。失败的批次不能复用。调用方仍须在下一次字体操作前用完借用的视图。

FreeType 是可选 adapter 中的字体/轮廓/color reader，普通轮廓由 msdfgen 生成距离场，HarfBuzz/FriBidi 负责整形/双向顺序。字体 fixture 优先由 `TINA_UI_FONT_PATH` 注入；未加载字体时 placeholder
路径不能冒充 CJK 视觉通过。Windows GLFW adapter 已提供 IMM32 preedit/commit/cancel，以及由 committed
caret geometry 驱动的 DPI-scaled composition/candidate placement；poll-local 有界队列保留 composition 顺序、
合并连续 progress，并支持无 preedit 的 direct result commit；队列项在 FIFO/optional move 后会把 borrowed view
重绑到目标对象自己的 UTF-8 storage，短字符串 SSO 也不会留下悬空 view。失焦不会在 Cancel 后补发旧 progress。
placement 清除会恢复 IMM32 默认策略。
Linux 当前只保证 committed text，原生 XIM/Wayland preedit/candidate placement 仍后置；Windows 真机候选窗
跟随/提交/取消/失焦人工证据见 `TEXT-001`。

## Semantics 与 accessibility

`committedSemantics()` 按每个 Element 的 `UISemanticsDescriptor` 发布，而非按公开 widget kind 推导。
官方 recipes 覆盖 Modal、Label、Button、Checkbox、Slider、ProgressBar、RadioButton、TextEdit、
ScrollView、Dropdown、Popup、DropdownItem、List/ListItem 与 Tree/TreeItem：

- role/name/description/actions；
- checked/selected；
- min/max/value；
- TextEdit valueText；
- collection virtual item key/index、Tree level 与 expanded；
- 有限 focused state；
- Modal 的 Dialog role。

Automatic 省略自身但保留 eligible descendants；MergeDescendants 发布自身并按 tree 顺序折叠后代 name；
Exclude 删除自身和完整语义子树。entry parent 始终是最近 published ancestor。显式空 name 与“未指定”不同，
不会回退 intrinsic content。UIA/Accessibility action 必须先由当前 committed entry 的 actions 发布，再复用
对应 control behavior；live behavior 本身不能绕过语义授权。

这是后端无关 semantics snapshot，不等同于平台辅助技术。

`UIAccessibilityTree` / `IUIAccessibilityProvider` / `UIAccessibilityProbeProvider`（UI-002-SPI）
从 `committedSemantics()` 构建可查询的无障碍节点表（role/name/state/range/value）。
`UIUpdateContext::committedSemantics()` 与 `PrimaryWindowUICapabilityState::committedSemantics`
暴露同一快照；`tina_sample_2d` 每帧 `updateUI` 经 probe 发布并输出 `accessibility*` JSON 证据。
Probe 可验证 stale node 拒绝。

平台无关 action seam 使用 `UIAccessibilityAction` 表达 Focus、Invoke、Toggle、SetRangeValue 与
SetTextValue；`context.input().performAccessibilityAction()` 在 owner thread 验证 generation、控件 kind、
enabled/read-only/range 与 UTF-8，再复用控件默认行为。平台 adapter 只负责线程 marshal 和平台协议映射，
不能直接修改 retained storage。

动作通过节点槽位直接查找已发布的语义条目，并核对完整节点 ID 和动作位。索引每个节点槽位占 4 字节，
在语义提交成功时才更新。提交失败后，动作仍按上一次成功发布的语义条目校验。

**Windows UIA 私有 adapter（UI-002，可选）：** `TINA_BUILD_UI_UIA=ON`（Windows-only）时构建
`tina_ui_uia` 并让 `tina_runtime` 在 WindowSurface 产品路径上自动接线：

1. 属性映射：`UIAccessibilityTree` → UIA ControlType/Name/Enabled/Focus/Selection/Range/Toggle/Value；
2. **HWND 桥**：`WindowsUiaHostBridge`（`SetWindowSubclass` + `WM_GETOBJECT` +
   `IRawElementProviderSimple` 根/子 fragment）；公开工厂头仍零 COM；
3. **产品自动 attach**：`EngineHost` 从主窗口 lease 解码 Win32 HWND，startup layout 与每帧
   `commitForFrame` 后 `rebuildFrom(committedSemantics)` 并 `publish`；shutdown 时 detach；
4. **Control patterns 与 action**：Button/Checkbox/RadioButton/Slider/TextEdit 分别发布并执行适用的
   `IInvokeProvider`、`IToggleProvider`、`IRangeValueProvider`、`IValueProvider`；跨线程 COM 调用通过
   HWND registered message 同步 marshal 回 UI owner thread。

`tina_ui_uia_tests` 覆盖映射、provider、control patterns 与 HostBridge attach/navigate；
`RunUi002UiaGate.ps1` 从外部进程连接真实 showcase HWND，验证 Tina Framework、唯一 RuntimeId/AutomationId、
fragment 父链、动态属性 republish 以及 Invoke/Toggle/RangeValue/Value/Focus action。**Narrator/Inspect 人工金标仍是 Windows UI-002 的开放验收；
Linux AT-SPI 已拆为独立后置项**。自动 gate 不等于真实 screen reader 合规金标。

## Render 边界

UI 不调用 bgfx。`tina_ui_render_integration` 把 committed paint 转为固定容量 `UIDisplayList`，Runtime
在 `RenderFrame` 中只借用 DisplayList 和可选 RGBA8 atlas page。backend 必须在 `submitFrame()` 内同步
消费。

当前支持 SolidQuad/SolidEllipse/Glyph/ImageQuad；Element `UIBoxPaint` 可选择 Rectangle/Ellipse/Line，
Canvas 可提交 `SolidRect`/`SolidEllipse`/`SolidLine`/Image/NineSlice，clip 仍为 axis-aligned scissor。
UI 投影时，正好一个物理像素宽的水平、垂直线沿法向吸附到像素中心。投影先按逻辑厚度和视口比例识别线宽，
再写入浮点顶点，避免小数坐标舍入让细线分散到两行或两列。bgfx 对 `SolidLine` 的两侧和端点按物理像素计算覆盖率，
整数边界直接绘制。其他线段保留亚像素位置，使用原来的四个顶点和六个索引，无需打开场景 MSAA。
线段端点为平头，极端非等比缩放使两轴近乎平行时退回普通四边形。此处理不改变字体、图片和普通矩形的采样。

选择分隔线厚度时，随界面缩放的线条可传 `1.0F`。150% 缩放时它覆盖 1.5 个物理像素，边缘会有灰阶。
如果分隔线需要固定为一个物理像素，用当前逻辑视口高度除以帧缓冲视口高度作为水平线的逻辑厚度，
竖线用两者的宽度之比。视口改变时更新厚度，端点仍使用逻辑坐标。验证方法见[细线读回测试](testing.md#ui-细线读回测试)。

DisplayList 构建时只读已发布的绘制记录，按图元类型变换所需的几何字段。临时位移同步移动旋转中心、
字形串的像素对齐原点和 NineSlice 共享边界，窗口裁剪保持固定。相邻绘制项在位移后的裁剪矩形完全相同时只投影一次。
每项仍按自身像素边界判断是否需要裁剪，下一次构建按新的视口重新投影。
Render 按首次出现顺序给裁剪矩形编号。表内超过两个矩形时，先与上一批次的像素裁剪矩形比较，
相同就复用编号，未命中再顺序查表。图元类型或采样方式不同的命令即使共用编号也会分批。
文字按位移后的行原点计算像素对齐偏移。默认的 `Baseline` 只对齐 Y 轴，`RunOrigin` 对齐两轴，
`None` 跳过对齐。同一行的字形保留相对间距和亚像素边缘，整数包围盒仅用于裁剪和剔除。
Line 在 integration 中降为携带 exact 四顶点的 SolidQuad，而不是增加 backend command kind。Runtime `RenderFramePacket`/FramePin 的 present-return CPU
completion 已落地（Null 同步 complete）。每次构建 DisplayList 时按 `(root scope, AssetId)` 去重并 pin Texture2D。
连续使用同一键的图片（如 NineSlice 各片）直接复用上次查找结果，包括资源暂不可用的状态。每片仍独立校验纹理尺寸、计算 UV，
下次构建重新解析资源。
Render `SolidQuad` 的四角像素半径已贯通 DisplayList 与 bgfx coverage shader；`UI-PAINT-002-A` 又将 Retained
box/Canvas `SolidRect` 逐角 authoring 贯通到同一链路。rounded/stencil 子树 clip 与跨 GPU/DPI golden（UI-003）不在
该切片内。

### Retained 逐角圆角首切片（UI-PAINT-002-A）

产品场景固定为 Tina Studio Compact / UI Showcase 的相邻 Segmented/header surface：第一个/最后一个 item
只圆外侧角，共享边保持方角；同一页面的 Canvas preview 以四个不同 logical radius 证明不是 uniform 值的
显示别名。Dark/Light 换肤、resize 与普通 `--auto-demo` 继续走现有唯一 retained tree 和 DisplayList 路径。

本切片实现并冻结以下边界：

- `UIBoxPaint` Rectangle 与 Canvas `SolidRect` 使用同一组固定四角 logical radii；uniform helper 只是生成
  四个相同值，committed paint 不并存第二份 scalar radius；
- shadow 继承外层四角。圆角边框的内层填充在逻辑坐标中逐角减去边宽并夹到 0，
  在像素坐标中从投影后的外框和半径计算，继续使用 `UIPixelCornerRadii`。
- 四个值必须 finite 且非负。descriptor、setter、Canvas assign 或 paint candidate 的非法输入不替换旧
  retained/committed 状态；dirty queue、paint snapshot 或 DisplayList 容量失败均在 backend
  副作用前原子失败并保留最后一次成功 snapshot；
- 四角值 inline 存储，不增加 pool 或 startup capacity。一个 Canvas `SolidRect` 占一个 canvas slot，最多占一个
  paint entry，box shadow/fill/border 的 entry 数与现有 uniform rounded chrome 相同。
- 现有 `UIAnimatableProperty::CornerRadius` 继续是 uniform scalar，采样值写入四个相同角。direct transition 在没有
  scalar presentation owner 且 authored 四角不相同时返回 `InvalidStyle`；timeline 的显式 keyframe0 仍可从该状态
  启动并发布 uniform presentation。per-corner track、rounded/stencil descendant clip、backdrop/blur、跨 GPU/DPI
  golden 均明确后置。

## 实际绘制链路

UI 是 Retained UI：游戏代码先创建节点并修改属性，Runtime 在一帧内提交一次布局；绘制和命中都读取
同一份已提交快照，不在 `updateUI()` 回调里直接调用 bgfx。当前主窗口的顺序是：

```text
IGameState::onEnter / updateUI
  -> UIRootOwner + UITreeUpdater 修改节点树
  -> context.publication().commitLayout(logical extent)
  -> Measure / Arrange
  -> committed layout + hit + paint + semantics snapshots
  -> UICommittedPaintView
  -> tina_ui_render_integration::buildUIDisplayList
  -> logical pixels 映射到 framebuffer pixels、裁剪、相邻 batch 合并
  -> UIDisplayList SolidQuad / SolidEllipse / Glyph / ImageQuad commands
  -> bgfx transient vertex/index buffer
  -> UI textured shader + scissor + premultiplied alpha
  -> RenderDevice::submitFrame 后显示
```

`UIPublicationPipeline::commitLayout()` 的私有 paint 阶段按 paint order 遍历可见节点。`UIBoxPaint::Rectangle` 生成矩形 entry；圆角且
同时有 fill/border 时以外层统一 border + inset fill 两条 entry 表达，shadow 继承外层半径。
`UIBoxPaint::Ellipse` 生成一个 SolidEllipse entry，`UIBoxPaint::Line` 将 Element-local 端点提交为 world-space
端点，并保存覆盖线宽的 conservative envelope。Canvas `SolidRect`/`SolidEllipse`/`SolidLine`/`Image` 从
Element local 坐标转换到 world，并在 box chrome 后按 descriptor 命令顺序追加；NineSlice 先精确计算有效
source/destination patch，再按行优先顺序发布 0 至 9 个 Image entry。
文字生成 Glyph entry；ProgressBar 追加按 value 缩短的 foreground，RadioButton 追加 indicator 和
选中内块，TextEdit 在焦点状态下追加 selection highlight、IME preedit 和 caret。Integration 再把
逻辑坐标投影为像素矩形，并丢弃空/透明/完全在 clip 外的 entry。

单独调用 `setBoxPaint()` 更新背景、边框、圆角或清空外观，调用 `setButtonPaint()` 更新按钮状态色和焦点边框，
或调用 `setCheckboxPaint()` 更新复选框和开关的颜色、指示块内缩量或表现形式时，只更新绘制，
复用已发布的布局、命中和无障碍语义快照。清空外观不会隐藏节点，切换指示块表现形式也不会改变语义角色。
`setRadioButtonPaint()` 只改颜色或选中圆点内缩量时也复用这些快照。改变指示器尺寸、显隐或标签间距会重新布局。
首次显式设置与主题相同的按钮、复选框、开关或单选按钮外观仍会解除该属性的主题绑定，并在提交时覆盖样式表背景。
之后重复写入同值不会触发重绘。同帧调整尺寸、更改焦点、启用状态或勾选状态，或切换单选项时，提交仍会更新相应的语义信息。

单独调用 `setProgressBarPaint()` 改变进度条填充色或透明度，或调用 `setSliderPaint()` 调整滑块颜色、轨道内缩量、
轨道厚度和滑块尺寸时，只更新绘制，复用布局、命中和无障碍语义快照。滑块仍以整个节点为命中区域，
指针取值与绘制使用相同的轨道起止位置。同帧更改数值或范围时，无论调用顺序如何，提交都会按最终值更新绘制和语义信息。

单独调用 `setScrollViewPaint()` 改变轨道、滑块或拖动时的滑块颜色（含透明度）只更新绘制，
复用布局、命中和无障碍语义快照。改变滚动条厚度或滑块最小长度仍会重新布局。
同帧发生滚动或开始、结束拖动时，提交仍会更新语义中的滚动位置和焦点状态。

Canvas 的容量预检和绘制发布共用同一套逻辑坐标裁剪。裁剪区取元素边框与有效裁剪区的交集。
空裁剪区直接跳过命令链。其余情况按原顺序检查包围盒，仅接触边界的图元不占绘制槽。
线段计入线宽，旋转图元按旋转后的范围判断。NineSlice 逐片使用原始共享端点，部分可见的图元保留
完整几何和采样范围。包围盒相交仍可能没有可见像素，最终像素裁剪由渲染端完成。

裁剪不会释放 `canvasCommandCapacity` 中的命令。改变视口后若新出现的图元超过 `paintSnapshotCapacity`，
提交失败并保留上一份快照。启用布局诊断快照时，和根视口共享固定裁剪区的 Canvas 会保留区外图元，
供调试器在两次提交间平移子树。随子树移动的局部裁剪区仍可提前剔除图元。

Solid、SolidEllipse 和 Glyph 共用一套带 UV 的 UI coverage shader。SolidQuad/SolidEllipse 绑定 1×1
白色 R8 纹理，Glyph 绑定 UIContext 持有的 RGBA8 atlas，并显式选择 MSDF/coverage/color 解释。
圆角 SolidQuad 直接用顶点颜色乘像素覆盖率，跳过白纹理采样。计算基于投影后的整数像素边界和逐角浮点半径，
不改变布局或裁剪。圆角区域之外的面板内部直接返回全覆盖。半径不超过一个物理像素时按四分之一圆面积计算，
其余圆弧用两点 Gauss 积分估算每个像素被切去的面积。奇数宽高的胶囊在中央列或中央行可能同时有两段圆弧，
需要合计两侧面积。直角边框和带填充的圆角边框先投影外框，再按每个轴的缩放将逻辑边宽四舍五入到整数像素，
同轴两侧等量内收。1 个逻辑像素的边框在 125% 下为 1 像素，在 150% 下为 2 像素。
每轴尽量保留至少 1 个内部像素，外框该轴不足 3 像素时不内收。内圆角从外圆角减去两轴较小的
实际内收量，限制在 0 到内框短边的一半之间。直角边框复用同一外框和边宽的投影，先画上、左两条亮边，
再画下、右两条暗边，透明的一组跳过。裁剪在各边定位后生效，窗口边缘不会产生额外描边。
独立矩形和裁剪区仍向外取整。轴对齐面板与自身裁剪区共用的右边或底边按布局端点投影，
避免等分按钮时浮点误差让末端少画一列或一行。200% 缩放下，1 个逻辑像素的边框占 2 个物理像素，
无需额外设置小数边距。父级裁剪区实际截断控件时，仍只显示边框的可见部分。
DataGrid 表头和单元格的背景、分隔线及其裁剪区采用就近取整，固定表头和滚动区域共用交界像素边界。
与单元格等大的主题背景和直角或圆角边框共用这组边界，悬停和按下时不会遮住相邻分隔线。
带偏移的阴影和主动移位的背景仍独立投影。
布局用双精度计算目标边界，再把上一格实际的右边或底边作为下一格的起点，避免小数列宽、行高和滚动偏移
让同一条分隔线在半像素处取整到两个位置。布局调试时临时平移子树，单元格和局部裁剪区都分别平移
已提交的起点和终点，窗口裁剪区保持固定。
右线和底线各占 1 个逻辑像素，按各轴缩放后取整，100%、125%、150%、200% 下分别占 1、1、2、2 个物理像素。
线宽不超过单元格的像素尺寸，交点只由底线绘制一次，半透明线不会在交点叠色。
SolidEllipse 跳过白纹理采样。投影后宽高相等时，按圆与物理像素相交的面积估算覆盖率，
向内描边扣除内圆面积。外半径或非零内孔半径小于 2 个物理像素时，直接对圆弧积分，
跨过圆心的像素按对称区域折算，直径 1 像素的实心圆覆盖率为 π/4。其余圆弧按切线覆盖率加曲率补偿计算。
投影后宽高不等时，将实心椭圆及物理像素按两条半轴归一化，仅对跨越单位圆弧的像素积分。
即使椭圆只有一行或一列像素，两端也会逐渐变淡。描边宽度达到短半轴时按实心绘制，
仍有内孔时按物理线宽沿外轮廓法线向内偏移，以外轮廓覆盖率减去内孔覆盖率。
当描边比长轴端点的曲率半径更宽时，内孔在两侧偏移曲线相交处截止。
顶点着色器预先计算内孔的两个轴向端点、积分换轴位置和保守内接椭圆的缩放系数平方，
通过椭圆闲置的圆角参数传给片元着色器。完全落入内接椭圆的像素跳过求解，
其余候选像素用三次牛顿迭代定位切点，对切线做曲率补偿后估算面积。
该路径无需新增顶点属性、绘制批次或多重采样。
Line 则在 logical 空间构造线宽法向的四个角点，
逐点应用 framebuffer `scaleX/scaleY` 后作为 exact `UISolidQuadVertices` 提交；integer bounds 只作
conservative AABB，因此 anisotropic 投影也不会退化为 angle + 单一缩放的近似。上述路径保持相邻 batch
无 per-command uniform。片元颜色是顶点 premultiplied 颜色乘 coverage，
backend 对每个 clip batch 设置 bgfx scissor，并使用 `ONE, INV_SRC_ALPHA` 混合。UI 模块本身不依赖
bgfx；这条依赖只存在于 `tina_ui_render_integration` 和私有 bgfx backend。
MSDF 用 UV 导数估计距离场在屏幕上的范围。范围不超过 2 个物理像素时，片元着色器在像素内取四个样本，
分别还原覆盖率后再平均。默认 48 texels/em、距离范围 4 texels 时，24 物理像素/em 的一个像素仍覆盖 2×2 个纹素，
先解码各象限可以减少笔画交汇处的细节损失。范围在 2 到 2.5 像素之间时增加一个中心样本并平滑混合，
达到 2.5 像素后只取中心样本。等比投影下两个切换点对应 24 和 30 物理像素/em。
两个端点向混合区内各留 0.0005 物理像素的距离范围容差，避免 UV 导数舍入让同一字形的部分片元额外采样。
采样位置限制在字形首尾 texel 中心之间，复用圆角顶点通道传递边界。此路径不增加批次或开启全屏 MSAA，
小字号会增加纹理读取。位图字体仍使用 Nearest，彩色 Emoji 仍按原路径绘制。
同一帧内每个 ImageQuad 批次仍验证资源包身份及代次，再按索引复用纹理。主窗口、延后合成和离屏目标按各自实际范围裁剪。
整批不可见时跳过几何预算、写入和绘制。部分可见时保留原批次内顺序和精确顶点，由 scissor 完成像素裁剪。
字形页范围、图片 UV 和批次一致性在提交前检查，即使该批次最终不可见。

RGBA Image/Icon 使用独立 `ImageQuad` shader
mode/program。相邻 image batch key 包含 packet-local Texture2D ref、clip、sampling 和 shader mode；sampled
straight-alpha RGBA 在 shader 中 premultiply 后再应用 committed tint，继续遵守 `ONE, INV_SRC_ALPHA`
混合。NineSlice 在 DisplayList 前展开为同一种 ImageQuad，不建立专用 backend primitive；committed patch
显式保存共享 logical right/bottom cut，fractional-DPI 投影不从 float width 反推端点，避免相邻 quad 出现
缝隙或重叠。
图集中的 Image、Icon 和 NineSlice 每片保留源矩形的原始 UV 插值。采样时将坐标限制在该片首尾纹素中心之间，
避免 Linear 放大时混入邻格颜色。子区域的 Linear 和 Nearest 都只采样第 0 级，防止缩小时读到跨格混色的 mip。
整张纹理仍按缩放比例选择 mip。需要大幅缩小的独立图片可使用带 mip 的整图纹理。

## 属性编辑、停靠与画布交互

以下控件属于 Tina::UI，可以在游戏工具界面或独立窗口里使用。调用方保管控制器，放在地址稳定的成员中，
在 UI 所属线程构建并销毁。构建时复制短期描述符和标题，回调的 state 及数据源借用到解绑为止。
指针监听只改控制器状态，拖动期间由根节点捕获原指针。每帧处理输入后、发布布局前调用一次
`sync(tree)`，Runtime 对应 `updater.syncControl(control)`。销毁控制器会解除它的监听，移除节点使用
`tree.destroy(control.root())`。对象销毁前应先结束拖动。控制器持有监听 token，不保存逐帧 updater。

| 使用场景 | 构建方式 | 读取与编辑 |
| --- | --- | --- |
| 标量与 Vector2/3/4 | UIPropertyGrid 的 buildDragNumberField 或 buildVectorField | 单行键为 1，轴从 0 开始。拖动标签或 X/Y/Z/W，Shift 精调、Ctrl 加速。直接输入复用 TextEdit，失焦恢复规范文本。 |
| 混合属性表 | UIPropertyGrid::build，最多 64 行，键非零且唯一 | value、setValue、commitText 操作数字。find(key) 返回行与编辑器节点，Text 和 Toggle 分别通过 text、isChecked 读取。 |
| 面板停靠 | UIDockLayout::build，最多 16 个面板 | 向 panel(key)->content 挂载内容。拖动标题到边缘拆分，中心合并，拖动分隔条改变比例。activate 和 dock 可程序控制，重排不重建内容。 |
| 渐变 | UITrackEditor 与 UITrackKind::Gradient | 点击新增色标，拖动调时间，右键删除。以 selectedKey 查色标并用 update 改 RGBA。sample 以直通道插值，预览使用 96 条色带。 |
| 曲线 | UITrackKind::Curve | 横轴为时间，纵轴为 0 到 1。支持线性、保持、平滑插值，拖动可越过相邻点并重新排序。 |
| 时间轴 | UITrackKind::Timeline | 顶部标尺拖动播放头，轨道间拖放关键帧，滚轮缩放，中键平移。最多 16 轨，共 10 万个键，同轨同一时间只能有一个键。 |
| 缩放画布 | UIZoomCanvas::build | 滚轮锚定光标，拖动背景或中键平移，takePick 消费点击的世界坐标。draw 接收 visibleWorld 和最多 256 条命令，外部地图变化后调用 invalidate。 |
| 节点和连线 | UIZoomCanvas::addNode | 默认 32 个节点、64 条连线，可在[构建时配置容量](#缩放画布的节点图)。每节点最多各 4 个输入与输出。输出拖到输入即连接，重连覆盖原输入，右击输入断开。删除节点同步移除关联边。业务层决定端口类型和环路约束。 |
| 快捷键 | UITreeUpdater::buildShortcutField | 聚焦后输入组合键，Escape 取消，Tab 导航，单按 Delete 或 Backspace 清空。shortcutValue 返回键和修饰键，按键松开仍由 UI 消费。 |
| 面包屑 | buildBreadcrumb | 最多 32 段，祖先为可聚焦按钮，回调传回稳定键。当前段只读。 |

ListView 和 TreeView 的数据源可绑定独占的 `UIMultiSelection`，最多保存 1024 个稳定键。
Ctrl 或 Super 切换，Shift 扩展，二者组合追加连续范围。范围忽略禁用行，解析失败或容量不足保留原选区。
程序设置超限时返回 `CapacityExceeded`，指针和键盘操作超限时消费该次输入并保留原选区与滚动位置。
仅主项获得焦点和激活。取消主项时，优先选取剩余键中可见、启用且键值最大的一项。
折叠或临时过滤不丢失键，永久删除时由应用清空或重新设置选区。
单项切换用二分查找定位稳定键，仅移动插入或删除位置之后的键。
追加范围只暂存并排序新增键，校验通过后原地合并。范围完全重叠时仍可移动主项，已选键不重复占用容量。
大集合建议提供 `findVisibleIndex`，
这样取消主项时可按剩余键从大到小查找可用行，重排后也能按键找回范围锚点，避免扫描整个可见数据源。
没有绑定多选对象时保持单选。

属性表按文本编辑事件的版本号识别同帧内多次切换焦点和 Enter 提交，保留调用方的 TextEdit 回调。
编辑中允许不完整的数字，提交或失焦时规范化文本，无效输入恢复到最近的有效数值。没有文本变更、焦点
变化和待同步拖动时跳过逐行检查。拖动期间只在同步时格式化数字。Runtime 对每次按键或指针事件使用
当时的修饰键状态，同帧松开 Ctrl 或 Shift 不会改变此前操作。

单个 UIControlBinding 消耗 4 个监听槽，缩放画布和时间轴各另用 1 个滚轮槽。节点连线用控制点包围盒排除视口外的
整段曲线，保留两端节点在屏外但穿过视口的连线。绘图命令按实际数量占用
canvasCommandCapacity 和 paintSnapshotCapacity，多个密集画布共用一个上下文时要为总量预留空间。
控件本身不持有地图、场景或动画文档，宿主通过稳定键同步数据和撤销历史。

### 时间轴的可见区间与密集关键帧

`UITrackConfig::keys` 在构建时复制，输入顺序不限。每个键的 ID 必须非零且在控件内唯一，不同轨道可以在同一时间放键。
`keyCapacity` 为零时取 128 和初始键数量中的较大值。需要后续插入时可显式预留容量，构建后不再扩容。
曲线与渐变最多 128 个键。只有时间轴超过 128 槽时才分配额外的键数组与稳定 ID 索引。

```cpp
// track 是宿主持有的 UITrackEditor 成员，绑定期间地址保持不变。
UITrackConfig config{.kind = UITrackKind::Timeline, .size = {640, 240},
                     .duration = 600, .snap = 0.25F, .lanes = 8,
                     .keys = keys, .keyCapacity = 50'000};
if (auto status = track.build(tree, parent, config); !status) return status;
if (auto status = track.setVisibleTimeRange({120, 150}); !status) return status;
return track.sync(tree);
```

初始显示整个时长。`visibleTimeRange()` 返回包含两端的绝对时间区间。设置时必须满足
`0 <= first < last <= duration`。滚轮以光标处的时间为中心缩放，中键拖动平移，取消时恢复拖动前的区间。
拖动期间拒绝程序切换区间。指针编辑从时间零点按 `snap` 吸附，再限制到可见区间。播放头或选中键移到屏外时
只隐藏标记，`seek` 和 `sample` 仍覆盖整个时长。Runtime 通过 `buildTrackEditor` 与 `syncControl` 使用同一套逻辑。

构建时按轨道与时间排序。绘制时逐轨二分定位可见键，最多使用 192 条标记命令。超过预算时，稀疏轨道优先保留
独立标记，密集轨道按时间分段，用短条表示段内首尾键的跨度。可见的选中键始终单独绘制。点击在每轨比较光标
左右的真实键，只有 9 逻辑像素内的键参与命中。含网格、轨道分隔线和播放头，单个时间轴最多占 227 条画布命令。
平移不移动键数组。插入、删除或跨越其他键的拖动仍需移动受影响的连续区间，最坏为线性成本。

### 缩放画布的节点图

`UIZoomCanvasConfig::graph` 分别限制整张图的节点数、连线数、UTF-8 标题总字节数和一次同步的图形命令数。
默认值依次为 32、64、64 KiB 和 1,024。节点数可设为 1 至 16,384，连线数为 0 至 65,536，标题总量为
1 字节至 16 MiB，命令数为 2 至 `UIZoomCanvas::MaximumGraphCommands`。只用地图或自定义绘制的画布无需分配图存储。

```cpp
UIZoomCanvasConfig config{.size = {640, 360}, .grid = 0,
    .graph = {.nodes = 4096, .links = 8192, .titleBytes = 256 * 1024, .commands = 512}};
if (auto status = canvas.build(tree, parent, config); !status) return status;
if (auto status = canvas.addNode(tree, {1, {20, 40, 100, 40}}, "Input"); !status) return status;
if (auto status = canvas.addNode(tree, {2, {240, 40, 100, 40}}, "Output"); !status) return status;
if (auto status = canvas.connect({1, 2}); !status) return status;
return canvas.sync(tree);
```

首次添加节点时一次预留模型、索引、绘制缓冲和 `titleBytes` 字节的标题池。已显示的文字由 UIContext 持有。
`addNode` 复制非空 UTF-8 标题，拒绝 NUL 和回车符。节点键非零且唯一，重连已有输入
无需额外连线槽。`nodes()` 和 `links()` 借用完整模型，编辑后重新获取视图，跨帧引用节点请保存键。

节点按添加顺序绘制，命中按相反顺序查找。按世界坐标建立的包围盒树可以跳过整组屏外节点和连线，
拖动只更新当前节点和它的关联边。空间上相邻的节点按顺序加入时更容易跳过整组。节点大量重叠或连续
插入的节点相距很远时，查询最坏仍会遍历整棵树。删除会压缩标题和节点数组，并重建键与连线索引。

每个可见节点占两条命令，每个端口再占一条，每条通过裁剪的连线最多占八条。拖线预览另留八条命令。
分块、网格和自定义绘制另计，所有图层仍共用 UIContext 的命令池。`sync` 只为投影宽度至少 36、高度至少
20 逻辑像素的可见节点生成标题。标题元素按同时显示数量的峰值复用，离屏时折叠多余元素并释放它们的文本。
单行标题需要省略时，前 64 个字形簇的截断边界使用栈上空间，更长的标题会按需扩展并复用上下文缓冲。
上下文需为标题元素和当前文字留出节点、文本及绘制空间。等长标题原地替换，变长时可复用旧文本空间。
每条新标题需要一段连续空间。若分配或脏队列检查失败，控件保留上一轮图形、标题及其位置，解除容量限制后
可直接重试 `sync`。`graphViewStatistics()` 记录上次成功同步时通过包围盒初筛的节点和连线数、实际提交的
节点和连线数及显示的标题数。候选数只统计叶子，连线按控制点包围盒筛选，最终像素裁剪由绘制阶段完成。

### 缩放画布的地图分块

给 `UIZoomCanvasConfig::chunks` 提供 `image` 回调即可启用分块图层。画布依次绘制分块、网格、`draw`
自定义内容和节点连线。分块不占用 `draw` 的 256 条命令额度，也不创建子节点。每个有图的可见块
占一个上下文 Canvas 命令槽和一个图片绘制条目。相邻图片使用共享边界投影。无需网格时将 `grid` 设为零。

例如，宿主的 `mapImages` 保存已生成的图集切片，按 `UICanvasChunkKey` 查找并返回
`std::optional<UIImageSource>`。下面的配置将每个基础块的边长设为 128 个世界单位。

```cpp
UIZoomCanvasConfig config{.size = {640, 360}, .grid = 0};
config.chunks = {
    .chunkSize = 128,
    .state = &mapImages,
    .image = [](const void* data, UICanvasChunkKey key) noexcept {
        return static_cast<const MapImages*>(data)->lookup(key);
    },
};
```

- 世界原点是第 0 列、第 0 行的左上角。列向右、行向下，允许负数。各块包含左边和上边，不含右边和下边。
  `chunkSize` 是第 0 级的世界边长，范围为 1 到 10 亿。第 L 级的每一块覆盖 `2^L × 2^L` 个基础块。
  例如第 2 级的列 -1 覆盖基础列 -4 到 -1。回调收到的列、行属于请求的层级。
- 画布按视口大小和缩放选择满足预算的最细层级，每个方向为跨边界平移多留一块，最多查询 256 个可见块。
  平移不改变层级。宿主提供各级概览图片，缺图时返回 `std::nullopt`。回调在 UI 线程执行，应只查询现有数据，
  加载、生成概览和纹理管理由宿主负责。默认使用最近邻采样。
- 只有启用分块的画布会在构建时分配两页定长缓存，保留上一轮成功同步的图片描述和空块，用另一页暂存本次结果。
  同级视口重叠的部分复用缓存。图片就绪或地图变化时，在 UI 线程调用 `invalidateChunk(column, row)`，传入
  **第 0 级**坐标。当前可见的上级块会一同失效，重复通知会合并，视口外的块下次进入时读取。
  调用 `invalidate()` 可刷新全部可见块。图片描述无效或命令容量不足时，修正后直接再次调用 `sync(tree)`。

### 同一棵 UI 树内的跨控件拖放

用 `UIDragDrop::bind(tree, source, config)` 绑定已有的按钮、列表或自定义拖动手柄。
普通 UITreeUpdater 和 Runtime 的 PrimaryWindowUITreeUpdater 共用这个入口。每个控制器占用四个监听槽，
跟踪一个指针。注册失败时已申请的槽位会退回，源节点及其子树保留。控制器和回调状态要保持地址稳定，
并存活到手势完成。拖动结束后销毁控制器会解除监听。

- 主键按下时 `pick` 可从 event.targetNode() 解析具体行。返回非零的类型和稳定键，控制器复制这两个值，
  后续不依赖行节点是否复用。返回空载荷会放行原有输入。可在列表容器上绑定一次，避免给每行注册监听。
- 按下时捕获指针，移动距离达到 threshold（默认 4 个逻辑像素）才发出 Start。未达阈值时保留原有点击。
  已开始拖动后，即使指针回到原按钮再松开也不会额外触发点击。源控件应为点击控件或专用手柄，
  对自身处理平移、选区或调值的区域，在 pick 中返回空载荷。
- 移动和松手都复用本次路由的物理命中。在同一根节点和模态范围内，从命中节点向上查找，
  只对位置落在边框和有效裁剪内的候选调用 `accept`。第一个接受的节点成为目标，失效或禁用的节点阻断查找。
  目标变化先 Leave 后 Enter，继续在同一目标上移动发出 Over。没有目标时 preview() 仍可读到指针位置。
- 松手时重新校验，成功只发一次 Drop。目标拒绝且没有其他接收方、移出范围或收到 PointerCancel 时，
  先离开原目标再发 Cancel。没有开始的手势不会发出拖放通知。只在 Drop 提交业务变更，取消时丢弃预览即可。

预览数据由控制器提供，宿主负责外观。以背包物品拖到装备槽为例，可以在输入后按如下方式刷新界面。
预览图层和装饰子节点应使用 `UIPointerHitPolicy::Ignore`，让指针仍能命中下面的槽位。

```cpp
struct InventoryDrag {
    Tina::UI::UIDragDrop drag;
    Tina::UI::UINodeId slot{};
    Tina::u64 itemKey = 0;
    Tina::u64 equipped = 0;

    Tina::Core::Status bind(Tina::UI::UITreeUpdater& tree, Tina::UI::UINodeId icon)
    {
        using namespace Tina::UI;
        return drag.bind(tree, icon, {
            .state = this,
            .pick = [](const void* state, const UIRoutedPointerEvent&) noexcept {
                return UIDragPayload{1, static_cast<const InventoryDrag*>(state)->itemKey};
            },
            .accept = [](const void* state, const UIDragPreview& item) noexcept {
                return item.payload.type == 1 && item.target == static_cast<const InventoryDrag*>(state)->slot;
            },
            .notify = [](void* state, UIDragPhase phase, const UIDragPreview& item) noexcept {
                if (phase == UIDragPhase::Drop) static_cast<InventoryDrag*>(state)->equipped = item.payload.key;
            }});
    }
};
```

回调内仅读取候选、记录结果或更新宿主数据。树修改放在输入分发之后。此时读取 `drag.preview()`，
非空时用 position 放置图标、用 targetRect 高亮已接受的目标，空时隐藏预览。不要跨事件保存该指针。

### 保存和恢复停靠布局

`UIDockLayout` 按面板的非零稳定键保存分组、分隔方向和比例、标签顺序及各组的当前标签。
`build` 后即可恢复。面板标题、注册顺序和窗口大小可以变化，键集合必须相同。恢复按当前尺寸重新布局，
已有的 tab、content 和子节点保持原来的 ID，未提交的文本也会保留。快照不包含控件内容或业务数据。

宿主决定何时落盘以及不同工作区各用哪个文件。下面的保存函数只写入实际编码的字节。

```cpp
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/io/WriteFile.hpp>
#include <tina/ui/UIDockLayout.hpp>
#include <memory_resource>

Tina::Core::Status saveWorkspace(const Tina::UI::UIDockLayout& dock, std::string_view path)
{
    std::array<std::byte, Tina::UI::UIDockLayout::MaxLayoutBytes> bytes{};
    auto size = dock.saveLayout(bytes);
    if (!size) return Tina::Core::failure(size.error());
    return Tina::Core::writeFile(path, std::span{bytes}.first(*size));
}

Tina::Core::Status loadWorkspace(Tina::UI::UIDockLayout& dock, std::string_view path)
{
    auto bytes = Tina::Core::readFile(path, {
        .maxBytes = Tina::UI::UIDockLayout::MaxLayoutBytes,
        .memoryResource = std::pmr::get_default_resource()});
    if (!bytes) return Tina::Core::failure(bytes.error());
    return dock.restoreLayout(*bytes);
}
```

在 UI 所属线程、拖动结束后调用。文件 I/O 可以由宿主单独安排，控件只读写调用方提供的字节。
版本不匹配、键缺失或重复、比例越界、截断或多余字节都会让恢复失败，原布局和 revision 保持不变。
`resetLayout()` 将所有标签按本次 build 的顺序合到一个组，激活首项。要回到应用自定义的多栏默认布局，
可保存初始化后的快照再恢复。恢复或重置后调用 `dock.sync(tree)` 或 `updater.syncControl(dock)` 发布。

## 控件绘制矩阵

| 控件 | 语义/交互 | 当前实际绘制 |
| --- | --- | --- |
| `Root` | 树和所有权边界 | 默认不绘制；设置 `UIBoxPaint` 后也可作为背景 SolidQuad |
| `Panel` | 容器和布局 | `UIBoxPaint` 的 SolidQuad；默认允许后代越过自身 border-box，`clipDescendants` 可选择 axis-aligned 后代裁剪 |
| `Modal` | committed Focus/Input scope、下层输入 barrier、Dialog semantics | Theme surface chrome；布局/内容由 retained 子树组合 |
| `Label` | 只读 UTF-8 文本 | Glyph quads；没有可用字体时为确定性的 placeholder SolidQuad |
| `Button` | Pointer、Tab、Enter/Space/KeypadEnter、Gamepad South | 默认 Tonal；Primary/Danger 为强调填充，Outlined 保留边界，Text 仅在交互态显示 state layer，disabled 仍保持透明背景并仅降低内容 alpha；统一使用 `UIButtonPaint` 状态色 + 文本/图标 tint |
| `Checkbox` | checked 切换，复用 Button action/焦点路径 | 背景 SolidQuad + `UICheckboxPaint` 勾选指示块；标签由相邻 Label 组合 |
| `Slider` | Pointer 横向拖动、Tab/空间导航/显式焦点，min/max/value/step | 背景 track + `UISliderPaint` filled track/thumb；状态优先级为 drag > focus > normal |
| `TextEdit` | 默认单行；可选 LF/soft-wrap 多行、选择、grapheme 对齐光标、IME | `UIBoxPaint` 背景 + `UITextEditPaint` hover/press/focus/disabled、selection highlight 与 caret + 按 visual row 的文本 Glyph/placeholder |
| `ProgressBar` | 非交互 determinate range/value | track SolidQuad + 按比例缩短的 foreground SolidQuad |
| `RadioButton` | 同直接父节点互斥选择 | 标准 role 绘制 indicator + 选中内块；SegmentedButton role 隐藏 indicator，以 selected/hover/focus/pressed/disabled 背景和焦点边界表达状态，仍复用同一互斥选择、键盘、Gamepad 与 accessibility 路径 |
| `ScrollView` | wheel/thumb drag 与 viewport clip | 内容沿 offset 平移并裁剪，追加 track/thumb SolidQuad |
| `Dropdown` | ComboBox value、Pointer/Keyboard/Gamepad 开关 | Button chrome + 文本 + 下拉指示块 |
| `Popup` | 独立 List/focus scope、anchor flip/clamp、输入 barrier | 顶层 overlay surface chrome，始终晚于普通树绘制 |
| `Tooltip` | Anchor help；PointerHover/KeyboardFocus/Manual，不可聚焦、Ignore hit、无 barrier | 独立顶层 overlay surface；基于最后成功 Anchor geometry 做 Auto/flip/clamp，最后成功 metrics 与整套 snapshot 原子发布 |
| `Menu` | 显式 Anchor、单 Window transient overlay、键盘/Gamepad navigation 与焦点恢复 | `MenuSurface` 复用 Popup surface chrome；四向 Auto/flip/clamp，surface Ignore hit、chrome/outside barrier 不 click-through |
| `MenuItem` | Command/Check/Radio/Separator；Activate、checked/radio group 与 UIA Invoke/Toggle | `MenuItem` 复用 DropdownItem state chrome，Check/Radio 追加 theme metric 驱动的 indicator，Separator 绘制细线 |
| `SplitView` | 两个 direct pane + 一个专用 Splitter；fraction/minimum/orientation | 不绘制自身 chrome；一次 arrange 三个 pane/splitter rect，metrics 与 Layout/Hit/Paint/Semantics 同一成功 commit 发布 |
| `Splitter` | Pointer drag、键盘 RangeInput、Slider semantics | 复用现有 RangeInput/Focus 路径的 targetable splitter surface；不新增 GPU 或 Widget pipeline |
| `TabView` | 完整 direct-child Tab/Panel pairs、Top/Bottom/Left/Right、Automatic/Manual activation | 不绘制自身 chrome；Tab strip、active Panel visibility 与 committed metrics 在同一成功 transaction 发布 |
| `Tab` | Pointer、Keyboard/Gamepad navigation、Activate、Tab selected state | `UITabPaint` 独立解析 selected/hover/focus/pressed/disabled surface 与 focused border，文本沿现有 Glyph pipeline 绘制 |
| `DropdownItem` | ListItem selection 与焦点 | Button chrome + 选中背景 + 文本 |
| `ListView` | 虚拟化 List/ListItem、键盘/手柄选择与滚动 | 固定 row pool + 选中/hover chrome + scrollbar |
| `TreeView` | 虚拟化 Tree/TreeItem、层级展开/折叠 | 固定 row pool + disclosure/indent + 选中 chrome + scrollbar |
| `VirtualGridView` | 响应式等宽列、虚拟 item、二维键盘/手柄选择与纵向滚动 | 固定 item pool + 选中/hover chrome + vertical scrollbar；卡片高度（大于 list 阈值）把 caption 水平居中在缩略图下方，list 行仍是图标旁左对齐 |
| `UITilePalette` | 地图图集选块、矩形印章、禁用项、按稳定键定位 | 复用 VirtualGridView，按图集坐标高亮选区，默认最近邻采样 |
| `DataGrid` | 固定列宽/header、虚拟 row/cell、二维选择与双轴滚动 | 固定 column/row/cell pool + header/grid line/selected-row chrome + horizontal/vertical scrollbar |

控件创建入口集中为 `UIRootBuilder`/`UITreeUpdater::createElement(descriptor)`；属性 setter 只修改
retained 状态并标记必要的 dirty 类别。

**产品 Theme（默认皮肤 + 全局换肤 + 局部覆盖）：**

- `UIContext` 持有产品 Theme 状态，通过 `context.style().productTheme()` 读取，默认
  `makeModernDesktopTheme()`（`src/ui/detail/UIContextImpl.hpp:53`；**2026-09-05 更正：** 原写
  `makeDefaultProductTheme()`，该函数全仓零命中、从不存在）；
- `createElement(..., make*Element(...))` 按 descriptor 的 `UIStyleRoleId` 创建 Button/Checkbox/Slider/TextEdit/ProgressBar/RadioButton/
  ScrollView/Dropdown/Popup/Menu/MenuItem/DropdownItem/ListView/TreeView/VirtualGridView/DataGrid/Tab 与 Label 文本样式在创建时 **自动 apply** 对应
  `make*Chrome` / text style；Root/Panel 默认无底色（容器），需背景时用
  `makePanelBoxPaint` / `makeSettingsPanelChrome`；
- `setProductTheme(theme)` 会校验 metric，并事务式重绑所有仍继承产品 Theme 的既有控件属性；容量、
  文本测量或线程校验失败时，Theme 与控件属性均保持不变；之后新建的节点继承最新 Theme；
- 局部覆盖按属性分离：`setBoxPaint` / `set*Paint` / `setTextStyle` 只让对应属性脱离后续全局换肤，
  同一控件上未覆盖的其他属性仍会跟随 Theme；即使 setter 写入当前相同值，也视为显式局部覆盖；
  `clearOverride(mask)` 从当前 StyleRole 和当前 Theme 恢复选定属性；
- `makeButtonElement()` 默认绑定 `ButtonTonal`；Primary/Danger/Outlined/Text 必须由业务按命令层级显式选择，
  不再保留“所有按钮默认 Primary”的旧视觉行为；
- `setStyleRole()` 原子切换 recipe，保留显式 local override；ButtonPrimary/ButtonDanger/ButtonTonal/
  ButtonOutlined/ButtonText/SegmentedButton、四级 Text、
  Panel/Modal/Popup/Tooltip/Menu surface、MenuItem、Tab 与全部现有控件 role 均有 recipe；
- Runtime 游戏通过 phase-scoped `PrimaryWindowUITreeUpdater::productTheme()` / `setProductTheme()` 换肤，
  不取得裸 `UIContext`；
- 默认 panel/button 分别使用 6px/4px 统一圆角；普通 PanelSurface、Primary 与 Tonal 使用平面填充，
  Outlined、Segmented、Modal/Popup 和框定工具才保留单色 1px 边界；默认主题不再使用 light/dark
  假浮雕或偏移阴影，focus 使用独立边界，因此 hover / pressed / focused / selected / disabled 仍可辨识；
- 默认 Dark/Light palette 均使用中性 surface、蓝色 accent、明确 on-accent 前景；Light 皮肤经
  `makeModernDesktopTheme(UIColorScheme::Light)` 取得（**2026-09-05 更正：** 原写
  `makeLightProductTheme()`，该函数从不存在；`makeModernDesktopTheme` 是**唯一** theme 工厂，
  scheme 与 density 都是它的参数）。另提供完整 chrome 工厂（`makeButtonChrome`、`makeTonalButtonChrome`、
  `makeOutlinedButtonChrome`、`makeTextButtonChrome`、`makeSegmentedButtonChrome`）。
  `makeButtonChrome()` 的 label 使用 `onAccent`，因此 Dropdown 与 CollectionItem 这类复用填充按钮
  chrome 但坐在中性 surface 上的 role，必须把 `label.color` 显式复位为 `textPrimary`；
  校验“控件是否继承 Theme”的产品代码要对齐节点实际 role，默认 `makeButtonElement()` 对应
  `makeTonalButtonChrome()` 而不再是 `makeButtonChrome()`。

`UIBoxPaint` 仍是 escape hatch；Rectangle 可携带 borderLight/borderDark/borderWidth、shadow（假 elevation）
与 `UILogicalCornerRadii cornerRadii`，Ellipse/Line 则使用各自封闭的几何字段。Image/Icon/NineSlice 基础绘制、产品采用、
失效/尺寸矩阵与性能 workload 已关闭。
Render 四角像素半径与 Retained 逐角 authoring 已由 `UI-PAINT-002-A` 贯通；圆角子树 clip、毛玻璃与
完整 CSS 仍未实现；
ColorToken startup registry/value 与运行期 reverse-dependency update、literal/token-backed BoxFill rule、node-local state
和 Runtime 入口已经可用。

## 产品接入与证据

`tina_sample_ui_showcase` 是可调整窗口的 Modern Desktop workbench，默认 `1280x800`，最小
`960x640`。它使用一棵 retained root 和五个 Desktop band：Command Bar、Explorer、可滚动 Component Canvas、
Token/State Inspector 与 Status Bar，并展示 24 个控件和三个第一方 composition profile：

- Primary、Danger、disabled Outlined 与 Text reset Button；
- Checkbox、Slider→ProgressBar 联动、UTF-8 TextEdit；
- Performance/Balanced/Quality、Dark/Light 与 Compact/Comfortable 三组 RadioButton；
- Dropdown、虚拟化 ListView/TreeView 与 ScrollView；
- `UIIconButton`、`UIFormField`、`UIDialog`，以及 Panel elevation、圆角/边框/阴影和主题色板；相邻
  segmented Radio 只圆外侧角，首个 palette swatch 通过 Canvas 发布四个不同 radius，合计
  `asymmetricCornerProducts=3`。

Showcase 的普通页面树使用 Flow/Flex：`Root -> Background -> CommandBar/Main/StatusBar`，
`Main -> Explorer/ComponentScrollView/Inspector`，中央 Component Canvas 下的 section 是全宽纵向 Flow 子项，
不再使用双列卡片墙或嵌套卡片。只有 Dropdown Popup、Tooltip 与 Dialog Modal 使用 Overlay。

它使用默认 product chrome 呈现 hover/pressed/focused/disabled 层次，并通过
`setProductTheme()` 在既有 retained tree 上事务切换 Dark/Light。Density 不在 live root 上热改：
`ShowcaseApplication` 持有 `ShowcaseUIState`，保存 FormField 文本、值控件、选择/展开、两个 ScrollView offset 与
Dialog 状态；切换 Compact/Comfortable 时通过 `GameState::requestReplace()` 释放并重建唯一 root，业务状态连续保留。
Context 为失败原子的 State replacement handoff 预留两个 root slot，稳定帧仍只有一个 active root；Window 级
StyleClass/ColorToken/StyleSheet 只注册一次并由 replacement root 复用。
`--auto-demo` 会执行 scheme 往返、两次 density replacement、Slider/ProgressBar、Dropdown/List/Tree、两个滚动区和
Dialog，并在退出 JSON 中验证 `controls=24`、`componentProfiles=3`、`workbenchBands=5`、
`densityRebuilds=2`、`uiRootsCreated=3`、`componentScrollOffset=240` 与最终 Dialog closed。完整文字视觉验收必须使用
bgfx + FreeType preset；普通 bgfx preset 的 placeholder text 只用于确定性降级和生命周期 smoke。旧 1280x980
capture 仅作为 TMD-07 前的卡片墙基线，不再代表当前布局。

2026-07-31 的 `RunUiStateFeedbackVisualGate.ps1` 通过 Windows MSVC/bgfx/FreeType 产品路径驱动真实
Win32 pointer route，对 Dark/Light 的 normal、hover、focus、pressed/drag、selected 与 disabled 状态执行
22项差分检查并全部通过。可复现环境、可执行文件与截图哈希记录在
[UI-STATE-FEEDBACK Windows Evidence](evidence/ui-state-feedback-evidence-windows.md)；生成截图已按约定回收。

`tina_sample_2d` 当前 UI 包含：

- HUD Label/Theme Button；
- Master/Music/SFX Checkbox/Slider；
- profile-name 单行 TextEdit；
- 65% ProgressBar；
- Windowed/Fullscreen RadioButton 组；
- Scene Explorer TreeView：13个 logical item、12个 materialized row slot、stable-key selection。

标准控件保留 create-time Theme 绑定；Theme Button callback 只记录 pending intent，`updateUI()` 再事务调用
`setProductTheme()`。Panel 与标题文字是有意的局部层级覆盖，每次换肤集中重算。`--ui-theme-demo`
在300帧产品门禁中执行 Dark→Light→Dark；`--ui-tree-demo` 同时选择 gameplay 与最终
`crate_spawn #102`。schema 14 验证 `uiTreeViewsCreated=1`、13/12 logical/materialized、两次 selection、
最终 stable key `402`/index `12`、滚动、Theme paint 及 Tree/TreeItem selected semantics。
2026-07-28 的完整门禁报告 `artifacts/reports/product-2d-treeview-gate.json` 记录全部步骤与
300帧 sample exit 0。动态 glyph atlas 修复后的 Dark/Light FreeType client capture 分别位于
`artifacts/screenshots/2d-scene-explorer-freetype-dark-fixed/20260729-001845/frame-03.png` 和
`artifacts/screenshots/2d-scene-explorer-freetype-light-fixed/20260729-002407/frame-03.png`；对应 report
均为 `ok=true`、exit 0。Scene Explorer、选中行、设置控件与 playfield 无明显裁剪或重叠，
`gameplay #30` 与 `Switch to dark/light` 的运行时新增字符完整可见。2026-07-29 的 UI-003 compare
矩阵报告 `artifacts/screenshots/ui-003-size-matrix/20260729-004341/matrix-report.json` 另证明五个逻辑尺寸
全部 `ok=true` 且 `baselineCompare.matched=true`。

作为 TreeView 接入前的历史 UI-001 证据，2026-07-23 的
`artifacts/screenshots/sample-2d-product/20260723-013100/report.json` 记录 `ok=true`、exit 0、schema 3，
3次 960x540 client capture 中2帧稳定非空；首次 `PrintWindow` 白帧由 `blankLike=true` 排除。
人工复核 `frame-02.png` / `frame-03.png` 中 TextEdit、ProgressBar 与 RadioButton 可见、中文正常且
无裁剪或重叠；两帧 65% fill
均为 x=700..842（143 px），选中色只出现在 Windowed RadioButton，client capture 未混入标题栏。

`tina_sample_3d` 的 `Product3DUI` 使用同一产品 Theme 契约提供 Theme Button、Auto Rotate Checkbox、
Rotation Speed Slider、Frame ProgressBar、Asset ListView、Scene TreeView 与标题/Inspector/状态层级。
Checkbox 与 Slider 控制实际模型旋转；callback 只提交 intent，`updateUI()` 统一处理控件状态、ProgressBar
与 `setProductTheme()`。Product3D 的 1280×720 仅是 reference layout：right rail 使用 End 对齐，
collection/list/tree 与 footer 使用 Stretch/End 保持边距并扩展；字体和控件仍以 logical pixel authoring，
不会随 client 尺寸做全局 zoom。当前 product-3d schema 14 的自动门禁要求 Dark→Light→Dark、2次 collection step、7 Panel、
13 Label、ListView/TreeView 各1个、Tree expansion changes `2`、最终 stable keys `2003/4`、进度100%
与 root 释放，并继续在同一300帧产品门禁中验证3D Scene lighting。动态 glyph atlas 修复后的 FreeType 暗/亮截图分别在
`artifacts/screenshots/3d-product-ui-freetype-dark-fixed/20260729-003922/frame-02.png` 和
`artifacts/screenshots/3d-product-ui-freetype-light-fixed/20260729-004012/frame-01.png`；实际双 mesh、
集合控件、主题层级及动态 `10%`/`1%` 进度均清晰可见，没有裁剪或重叠。

`TinaEditor` 的 Modern Desktop 源码迁移使用 Dark/Compact `UITheme`，并在 `createRoot()` 前绑定 density。
根节点按 Command Bar、按需出现的外部 Document Tabs、Workspace、Status Bar 排列；Command Bar 同行放置菜单、居中的
2D/3D selector、history/save 与 play controls，active Viewport 只保留一条 context toolbar 与画布，不再发布 footer；Workspace 由三层
`SplitView` 表达 Left Dock、Viewport、Inspector 与可折叠底部面板，不引入 Dock Runtime 或第二棵 UI tree。底部面板
默认 `Collapsed` 且 vertical SplitView fraction 为 `1`，Status Bar 可在 Animation 与 Output 间切换或再次点击当前项
收起；Output 复用最新 authoring feedback。Left Dock/Inspector Header 提供向外收起按钮，`View` 菜单提供 Check
入口恢复；三类 pane 隐藏时 pane、splitter 与 fraction 同步更新，恢复时还原用户最后拖拽尺寸。
Editor 的 Button/TextEdit/Tab、List/Tree row、Splitter、Status Bar 与 spacing/padding 读取 Theme metrics；Editor 专属
Splitter 将 10 logical px 的可见线宽与命中宽度统一，不再绘制 1 px 中线并浪费两侧热区；
旧的 Editor 局部 surface ColorToken、StyleClass 和自动换色路径已删除。Render viewport 仍只消费成功提交的
retained layout rect，Scene/Asset/Render owner 与数据流未改变。2026-08-20 按 Editor 大功能规则完成统一增量
build；`tina_ui_tests` 771/771、`tina_editor_tests` 114/114、`tina_editor_app_tests` 13/13。TinaEditor
workspace、Color Picker 与 Delete Dialog 的产品取证均通过
`IRenderDevice::capturePrimaryFrameRgba8()` 写出 2560x1600 RGBA8（16,384,000 bytes）；Color Picker capture
还会验证 Color Field swatch/text-edit 与 R/G/B slider/value 的 committed rect 全部位于 Inspector viewport 内，避免只凭
内部展开状态误报视觉通过。2D/3D `--auto-demo --frames=68` 均完成 stage 57 与最终 selection commit。

`UIColorField` 统一承担 swatch 与规范化 `#RRGGBBAA` summary；展开的 `UIColorPicker` 不再重复同一颜色信息，
每个通道行固定为 `R/G/B/A + Slider + 0..255`。通道数值由 fixed-capacity ASCII snapshot 生成，Slider 分别绑定
`SliderRed/SliderGreen/SliderBlue/SliderAlpha` Theme role，因此 Dark/Light 切换会重算完整 slider chrome，
不依赖会 detach Theme binding 的局部 paint override。Editor 在 selection publication 与 Slider callback 的下一次
retained update 中同步 Color Field hex/swatch、全部 channel value 和 slider value。

Editor Inspector 的 Transform 使用三行固定父级 Grid：每行以52 logical px label track 加一个 `Fr` value track
表达 Position、Rotation、Scale，value track 再按当前 workspace 发布一至三个等权 `Fr` axis cell。每个 axis cell
使用12 logical px 居中轴标签加 `Fr` TextEdit，整体限制在52..96 logical px；拖动 Inspector 只改变 Grid 分配，
不切换方向、不重建节点，也不使用宽度阈值。World2D entity 的 Position/Scale 发布 X/Y，
Rotation 只发布 Z；World3D entity 发布完整九轴。Asset Inspector、TileMap document 或无 entity selection 时，
Header、字段与 Apply 一并 `Collapsed`。旧的九行 `UINumberField`、逐轴 step Button 与延迟 step 状态不再属于
Editor 产品布局。Apply action 位于 Transform Header 右侧。节点专属属性与 Parent ID 等其他 Inspector PropertyRow
使用68 logical px label + `Fr` value Grid，单值 TextEdit 最大宽度统一为132 logical px；Sprite Size/Pivot 与
ShadowOccluder Start/End 分别把 X/Y 合并在同一属性行。通用表单仍可独立使用 `UINumberField` 的
`Above`/`Leading` placement。Command Bar 使用等宽 grow region 保持 workspace selector 居中，并保护
mode/play/history/save 命令；document path 由 session 与平台 Save As dialog 持有，不再显示为 toolbar 输入框。
六个固定 Tab 槽中空槽为 `Collapsed`，刷新时从统一 layout recipe 恢复
`Visible`；普通信息文字使用 Theme primary，只有 warning/error feedback 使用对应 tone。Inspector 的 Transform、
Sprite、Camera、PointLight、ShadowOccluder 与 SpriteAnimation 浮点显示统一经过 fixed-capacity、locale-independent
`to_chars` snapshot，以 6 位有效数字去除无意义尾零；该 presentation 不改变输入解析、canonical document 或事务精度。
节点属性折叠 Header 的收起/展开提示分别使用产品 atlas 提供的 ChevronRight/ChevronDown `UIIconContent`，两个 Icon node
随同一 retained state 切换 visibility，不再用文本字符模拟图标。Timeline 六个帧槽保持固定 `44 logical px` 宽度，只显示帧号；
选中帧 summary 承载 Sprite、时长和事件数，并在空间不足时以 ellipsis 绘制。当前帧使用 `ButtonPrimary` chrome，
其余与空槽使用 `ButtonOutlined`，不再在标签前拼接 `>`。

Inspector 节点专属属性按 selection/workspace 和严格 Node kind 发布：同类型多选只显示该类型固有的 property section，
`AnimatedSprite2D` 显示 Rendering + Animation，其他 Node 只显示对应区段。不存在 Components Header、Add/Remove
Component 或兼容菜单；Asset Inspector、TileMap document、无 Node selection 或多选类型不一致时折叠全部专属 root。
Hierarchy 的 Header、Parent ID 行与 Apply Parent wrapper 仅在 entity context 发布，TileMap 的 Header、状态摘要与
四个 action row 仅在 TileMap document 发布。Asset Inspector 只保留 Identity 与 asset metadata/dependencies，
Scene node 保留 Identity、Transform、节点专属属性与 Hierarchy，TileMap document 保留 Identity 与 TileMap；
Scene 无 entity selection 时只保留 Identity。切换只更新构建时保存的完整 Grid/root layout 的 `visibility`，
不会把 PropertyRow 恢复成旧 Flex、破坏 IconButton wrapper 的居中布局或丢失 section state。

Project Assets 的 compact virtual grid 使用 120 logical px 最小格宽和固定 compact 行高；格子显示类型优先的
`AssetKind #abcd` 短标签。完整 canonical AssetId 由网格下固定 22 logical px 的 selected summary 与 Inspector 保留，
summary 在窄 Dock 中只做单行 ellipsis，不改变 retained 文本、格子尺寸或下游布局。New/Open Project 只保留在
`File` 菜单；左侧 Dock 不再重复项目生命周期命令。打开当前 Asset 使用 divider 后的 ArrowRight。

EditorApp 私有 `EditorPanelHeader` 以无圆角、无描边的扁平 surface band 统一 Dock、Inspector 与 Timeline 顶栏，
actions 区占据剩余宽度并末端对齐；`EditorSectionHeader` 以固定 3 节点组合标题与可伸缩 subtle Divider，统一 Inspector
的 Identity、Transform、节点专属属性、Hierarchy 与 TileMap authoring 段，并按 context 仅发布有效段。
Hierarchy、Project Assets、Source Imports
计数使用 Neutral Badge，Inspector selection 使用 Accent Badge。原 `Authoring` 提示段、`Move X +1` 调试按钮及重复的
静态说明已从可见树删除，短时编辑结果由现有 `UISnackbarHost` 发布，用户主动打开的 Output 底部面板镜像最新反馈。
Status document/runtime 按 0.8/1.2 分配剩余
宽度，二者与 Snackbar message 都使用 ellipsis，完整 retained/semantics 文本不变；command、document transaction
与 auto-demo 路径不变。

bgfx glyph atlas 必须保持可变：向 `createTexture2D` 传入 initial memory 会创建 immutable texture，
导致运行时新 glyph 的 `updateTexture2D` 被拒绝。当前实现以 `nullptr` 创建 RGBA8 atlas，并让首次和后续上传
统一走 update 路径；首次上传失败会立即销毁 texture。`tina_render_bgfx_tests` 中的生产源码合同测试覆盖
同一 handle 的首次/后续更新、immutable reject 为零及失败回收。

当前完整门禁直接运行 `tina_ui_tests`、`tina_runtime_ui_tests`、`tina_ui_uia_tests`、
`tina_ui_render_integration_tests` 与 product-2d 图的 `tina_ui_freetype_tests`；具体数量以本轮
GoogleTest 输出为准。UI 容量回归
覆盖 Checkbox/Slider mutation、TextEdit pointer selection 和需要同时重绘旧/新节点的 focus step；
dirty queue 容量不足时状态与 callback 原子不变，同文本替换 selection 仍发布新 paint；文本 padding
回归覆盖 auto-size、多行回行和可变 glyph advance 的 TextEdit pointer selection。数字是当前工作树
证据，不是架构永久基线。

## 验证

```powershell
cmake --build --preset windows-vnext-bgfx-debug `
  --target tina_ui_tests tina_runtime_ui_tests tina_ui_render_integration_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_ui_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_runtime_ui_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_ui_render_integration_tests.exe --gtest_color=yes
```

完整 showcase：

`tina_sample_ui_showcase` 的多列控件布局直接展示该能力：Pointer 或 Tab 建立焦点后，Arrow/D-pad 可在
Button、Checkbox、RadioButton、Dropdown、ListView 与 TreeView 等控件本体之间按屏幕几何移动，焦点
边框继续使用当前 Dark/Light Theme；进入复合控件后由控件自身接管方向命令。

```powershell
cmake --preset windows-msvc-vnext-bgfx-ui-freetype
cmake --build --preset windows-vnext-bgfx-ui-freetype-debug `
  --target tina_sample_ui_showcase tina_ui_tests tina_runtime_ui_tests `
           tina_ui_render_integration_tests tina_ui_freetype_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_sample_ui_showcase.exe `
  --frames=150 --frame-delay-ms=0 --theme=dark --auto-demo
```

完整 product-3d UI/资源同轮门禁：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunProduct3dGate.ps1 `
  -OutJson artifacts\gates\product-3d.json
```

FreeType、bgfx 和 product-2d 需要对应 feature 图；完整命令见 [构建说明](building.md)与
[测试说明](testing.md)。

## UI Flow

`UI-FLOW-001` 复用唯一 retained tree。`UIFlowLayerId` 与 `UIFlowScreenId` 只是现有 `UINodeId` 的强类型
身份：Layer 必须是 updater root 的直接子节点，Screen 必须是 Layer 的直接子节点。Screen 注册后默认
inactive；`pushFlowScreen()`、`popFlowScreen()`、`replaceFlowScreen()` 只让每个 Layer 的栈顶 Screen 参与
layout/hit/paint/semantics publication，其余 Screen 视为 `Collapsed`，但不改写作者的 `UILayoutStyle`。

Layer/Screen 容量由 `UIContextCapacityConfig::flowLayerCapacity/flowScreenCapacity` 在 Context 创建时固定；
运行期切换先预检 dirty queue，失败时栈和 committed snapshot 均不变。节点销毁会解链并回收注册容量，
失活 Screen 内的 committed focus 会在 layout commit 时清理。Runtime 的
`PrimaryWindowUITreeUpdater` 暴露相同 phase-scoped API。

Pause Action Router 冻结 `UIFlowAction::Back/Confirm/Menu` 三个产品 action：每个注册项拥有一个 48-byte
fixed-inline callback，注册总量受 `flowScreenCapacity` 限制，无 heap fallback。Runtime 先让打开的 Dropdown
处理 Back dismiss；Escape / Gamepad East 路由 Back。Enter / Keypad Enter / Gamepad South 先交给已聚焦控件的
默认 Activate，未被消费时再将 Confirm 路由给 committed layout 中最上层 active Screen。TextEdit 聚焦时可打印
P Down 优先进入文本，其他 P / Gamepad Start 路由 Menu。callback 只记录
intent。被处理 Down 的精确 control 会锁存，匹配 Up 在 Screen pop/destroy 后仍消费，避免同一数字 transition
穿透 gameplay；重复 Down 不重复 callback。无 active Screen 或未注册 callback 时不消费。路由稳态无分配，
每次 action 最多反向扫描一次 bounded committed layout。

多本地用户继续复用同一窗口 UI 树，而不是建立 per-user Screen 栈或 focus。`UIFlowLocalUserId` 的有效值固定为
`1..16`，`UIFlowPrimaryLocalUser=1`；Keyboard、Pointer、Text/IME 设备观察固定属于 Primary。Gamepad 使用完整
generation `GamepadId` 作为 assignment identity，可由 `context.input()`、`UITreeUpdater` 或 Runtime phase facade 的
`assignFlowGamepad()` / `clearFlowGamepadAssignment()` 管理；未分配 Gamepad 由
`flowLocalUserForGamepad()` 解析为 Primary。`UIFlowActionEvent::localUser` 报告实际路由用户。

`flowInputDeviceState(localUser)` 按用户发布 `KeyboardMouse/Gamepad`、active Gamepad、Platform frame/sequence 与
revision。Gamepad button Down 只更新其当前用户，release 和 axis drift 不切换。重分配/清除会让引用该 Gamepad
的旧用户提示回落键鼠并递增 revision，但不会清除 Flow physical-control latch，因此匹配 Up 在 assignment 改变后
仍成对消费；断连会清除该 Gamepad assignment/default-action/Flow latch，完整 stream reset 清除全部 assignment
与 latch，并回落所有 Gamepad 状态。普通查询、观察和 assignment 为 O(1)，reset 最多扫描固定 16 个用户槽，
稳态无分配。

首个产品 consumer 是 2D Pause State：基础页面与暂停 Modal 分属两个 Screen，当前读取 Primary 用户提示，标签在
`ESC / ENTER / P TO RESUME` / `B / A / START TO RESUME` 间按 revision 更新；Base Menu intent 在合法
State phase push Pause，Pause Back/Confirm/Menu intent 在 `updateUI` pop Screen，下一帧再 pop GameState。
Back/Confirm/Menu 之外的任意 action-id 仍属于独立后续扩展。

## 相关后续任务（状态以 Backlog 为准）

| ID | 范围 |
| --- | --- |
| `UI-MODERN-DESKTOP-001` | InProgress：TMD-00..07 已完成并通过集中 UI/Runtime/UI-Render/UIA 门禁；TMD-08 Desktop Shell reference 已完成结构、嵌套 SplitView、正式 TabView、Menu/Dialog/Tooltip、Splitter、产品 icon atlas，并已迁移到父容器宽度驱动的 bounded responsive rules，删除 resize callback 的手工宽度档位。TMD-09 Editor/2D/3D 迁移与 TMD-10 OS scheme 已通过 2026-08-19 集中 build、定向测试、产品 smoke 和 installed DesktopBootstrap consumer gate。TMD-11 已通过 `tina_bench_tests` 10/10 与 Static/Component/Style/Motion 冻结 workload 确定性 gate，开发机墙钟仍为 provisional，固定机 hard gate 继续由 PERF-002 跟踪。当前宿主固定 200%，仍待 Desktop Shell 100%/150% 配对视觉报告及最终文档收口；完整规范见 [Tina Modern Desktop UI](ui-modern-desktop.md) |
| `UI-002` | Windows UIA：tip 跨进程 gate 证据已固化（2026-08-03）；待 Narrator/Inspect 人工金标 |
| `UI-003` | 跨 DPI/GPU 容差视觉门禁（映射单测 + 单机 ROI/baseline + content-scale-like 逻辑尺寸矩阵 + sample contentScale JSON + 字体 identity fingerprint 已有；2026-08-10 当前 Windows 宿主 100%/150%/200% raster baseline 已分别通过独立复跑；多显示器混合 DPI 与跨 GPU 像素金标后置） |
| `TEXT-001` | InProgress：T1/T2/T3 已有历史自动 gate；2026-09-07 HarfBuzz/BiDi/MSDF/fallback 源码落地，统一验证见 [报告](ui-text-msdf-report.md)；Linux 原生 XIM/Wayland 与 Windows 真机 IME 人工证据仍待补 |
| `UI-PERF-001` | Done；clean 4096-node、单节点 paint dirty、route、100k 虚拟集合、`ui_image_nineslice_v1`、完整 `ui_component_build_v1`、`ui_style_state_v1` 与 `ui_motion_v1` 已落地；固定机前时间结论只报 provisional |
| `UI-COMPONENT-001` | Done；Runtime phase-scoped bounded transaction、六类 fixed-capacity Behavior side store、node/text/canvas/各 Behavior pool 统一 reservation/counter 与 `ui_component_build_v1` 已落地 |
| `UI-DIALOG-001` | Done：generation-safe `UIDialogStateStorage`、build 后默认 closed、`openDialog/dismissDialog/isDialogOpen` Context/Updater/Runtime facade、commit-bound Modal/Focus publication、单 Window 单 open intent、Menu/Tooltip 协调、容量失败原子性与 Editor/Showcase/Desktop Shell consumer 迁移已落地 |
| `UI-STYLE-001` | Done；强类型 StyleClass/ColorToken、startup registry/value、运行期 reverse-dependency token getter/setter、node-local pseudo-state selector、literal/token-backed BoxFill/imageTint rule、预编译 stylesheet、Runtime facade、固定 workload 与 Integration/Visual 门禁已落地；不做完整 CSS |
| `UI-MOTION-001` | Done；fixed-capacity paint-only transition、monotonic clock、retarget、reduced-motion、Style BackgroundColor persistent reservation/activation 与 `ui_motion_v1` |
| `UI-MOTION-002` | Done；bounded layout whitelist、跨 direct/timeline candidate transaction 与两个 timeline workload 已落地；2026-08-16 定向 gate 为 UI 28/28、Runtime facade 1/1、bench unit 10/10，paint/layout seed 0/1/2 均通过且 allocation delta=0；固定机 hard gate 仍由 `PERF-002` 跟踪 |
| `UI-PAINT-002-A` | Done；`UILogicalCornerRadii` 已贯通 Retained box/Canvas `SolidRect`、committed paint、border/inset/shadow、UI→Render 投影、checksum 与 Showcase consumer；2026-08-17 Windows gate 为 UI 672/672、Runtime UI 130/130、UI-Render 28/28、bgfx 111/111、bench 10/10，Showcase 120 帧 exit 0。rounded/stencil 子树 clip、backdrop/blur、per-corner Motion 与跨 GPU/DPI golden 仍由 `UI-PAINT-002`/`UI-003` 后置跟踪 |
| `UI-FLOW-001` | Done：固定容量 Activatable Screen/Layer Stack、Back/Confirm/Menu Action Router、16 槽本地用户、完整 generation Gamepad assignment、per-user 设备 revision、断连/reset 清理与 2D 产品接入已落地 |
| `UI-TOOLTIP-001` | Done：独立 Tooltip contract、同 root Anchor 关系、Hover/Focus/Manual + monotonic delay、Auto/flip/clamp、单 Window 独占、Ignore hit、输入/可见性/Modal dismissal、committed metrics、失败回滚、accessible description/HelpText fallback 与 Runtime phase facade 已落地 |
| `UI-MENU-001` | Done：独立 Menu/MenuItem recipes、显式同 root Anchor、单 Window transient overlay 与 Popup 协调、Command/Check/Radio/Separator、四向 Auto/flip/clamp、Pointer barrier、Keyboard/Gamepad/accessibility 共享激活、Menu/MenuItem UIA、committed metrics/失败原子性、固定容量 state/layout/input 模块与 Runtime facade 已落地 |
| `UI-TABVIEW-001` | Done：独立 TabView/Tab recipes、完整 direct-child pair 关系、四向 placement、Automatic/Manual activation、Pointer/Keyboard/Gamepad/UIA 共享路径、TabList/Tab/TabPanel semantics、专属 `UITabPaint`、committed metrics、失败原子性与 Runtime phase facade 已落地 |
| `UI-GRID-COLLECTIONS` | Done：VirtualGridView/DataGrid 的固定容量 layout、双轴/单轴滚动、Pointer/Keyboard/Gamepad、selection、paint、semantics 与 Runtime phase facade 已实现；Editor Project Assets/Source Imports 已分别成为首批 VirtualGrid/DataGrid consumer。2026-08-21 集中 gate：定向 UI 10/10、Runtime facade 3/3、UI 782/782、Runtime UI 148/148、UI-Render 28/28、EditorApp 20/20，Editor 2D/3D 各 68 帧 exit 0 |
| `UI-BEHAVIOR-SPI-001` | Deferred：只有标准 Behavior + routed listener 存在有证据的表达缺口时才评估 startup-only 高级 SPI |
| `UI-002-LINUX` | Linux AT-SPI adapter 与真实辅助技术验收（Deferred，不阻塞 Windows UI-002） |
| `SDK-001` | package/consumer gate 已落地；ADR 0024 已 Accepted，pre-1.0 strict exact-version 正反 probe（含 tweak/range 拒绝）已纳入 Windows gate。正式 supported ABI tuple baseline/object probe 仍是 release checklist |

ProgressBar/RadioButton 的产品接入 `UI-001` 已完成，不应重新列为 Planned。
Theme A/B（token、panel 边、Low 假影、sample 改 token）已在产品 sample 路径落地；UI-002-SPI 与
可选 `tina_ui_uia` 属性、fragment、control pattern 与 action 切片已落地；UI-004 的 Focus Scope/Modal/Pointer Capture 与 UI-005 的
ScrollView、Dropdown/Popup、虚拟 ListView/TreeView 已完成。外部 Narrator 真机门禁与 UI-003
跨 GPU/DPI 金标仍不能标成 Done。ADR 0022 的 Element composition 主体已完成；Image/Icon、
Component/Behavior、StyleClass/pseudo-state、ColorToken 运行期更新、stylesheet imageTint、产品视觉门禁与
paint-only transition 与 paint/bounded-layout keyframe timeline 已汇合。spring/inertia、高级 playback、layout
property 白名单扩展与更广 Style 属性面仍是独立后续项。不再重复列已删除的
`UIWidgetKind` 迁移，也不把尚未实现的目标 API 写成当前能力。
