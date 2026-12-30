# Tina Editor 功能扩展计划（第一批实施中）

- 状态：`E1/E2/E3 源码与统一 build/test/smoke 已完成，待人工交互验收`
- 日期：2026-08-24
- 当前事实：[Editor 2D / 3D](editor-2d.md)、[Editor UI/UX 路线图](editor-ui-ux-roadmap.md)、源码 `editor/src` / `editor/app`
- 任务权威：[Roadmap](roadmap.md) 与 [Backlog](backlog.md)；本文条目进入实施前应先在 Backlog 建立正式任务行

本文回答一个问题：Editor 当前闭环之后，下一批**功能扩展**应该做什么、为什么、按什么顺序。它与
[Editor UI/UX 路线图](editor-ui-ux-roadmap.md) 分工明确：那份文档负责视觉与状态反馈升级（`EDITOR-UI-UX-001`），
本文负责 authoring 能力缺口。E1/E2/E3 已从提案进入首批实现；自动证据已收口，跨会话与真实交互验收仍以手动步骤为准，与代码冲突时以源码为准。

## 第一批实现收口（2026-08-24）

- **E1 Tile Palette**：Inspector TileMap 区段使用固定容量 `UIVirtualGridView`，从已加载 Tileset cooked payload
  读取 `localId/materialFlags/UV`；selection 只改变 `selectedTileId_`，Paint/viewport 使用该真实 localId。
  Tileset 缺失或没有 tile 时 Paint 保持禁用。未引入新的 Tileset schema，也未把 palette 选择写成 document revision。
- **E2 设置载体**：Editor 私有 UTF-8 文本 settings，Windows 写 `%APPDATA%/TinaEditor/settings`，Linux 依次使用
  `XDG_CONFIG_HOME`、`$HOME/.config`；schema version=2、固定 10 条 Recent capacity、原子 sibling replace，读取失败回默认值。
  当前持久化布局比例与可见性、底部面板、Layout Debugger 可见性及视口吸附开关与步长。Preferences 可配置自动保存和三类吸附步长，主题仍沿用 Dark/Compact 默认。
- **E3 Recent Projects**：成功 project Catalog switch（覆盖 New/Open/Temporary Save As 的统一提交点）记录 canonical project root，
  最近优先、同路径去重、最多 10 条；Start Center 使用固定行按钮，File 菜单提供 `Open Recent` 子菜单，失效路径会从列表移除并报告错误。

本次定向验证已完成：`tina_editor_tests` 116/116、`tina_editor_app_tests` 23/23；此前的
`tina_sample_2d --frames=300` 与 `tina_sample_3d --frames=30` `status=ok` 仅作为既有历史证据，未因本切片重跑。
剩余证据是人工交互验收，不新增自动测试。

## 1. 现状小结（2026-08-24 源码核验）

已完成的编辑闭环：World2D/World3D/TileMap/SpriteAnimation 四类 current-schema authoring document、
bounded Undo/Redo、Save/Save As/dirty-close、Hierarchy（拖放/重命名/右键菜单/过滤）、单击与 marquee 选择、
Translate/Rotate/Scale gizmo（World/Local + snap 开关）、2D/3D viewport navigation/grid、隔离 PlaySession、
Project Browser（搜索/过滤/缩略图/右键菜单/双击打开）、事务化 source import（对话框多选 + OS 文件拖放）、
Project New/Open/live Catalog switch、Timeline 动画与 event marker、Output/Snackbar 反馈、CrashHandler 故障报告。

本轮核验确认的**功能性缺口**（区别于视觉缺口）：

| 缺口 | 源码证据 |
| --- | --- |
| TileMap 画刷没有 tile 选择：`selectedTileId_` 按 `localId % 4 + 1` 循环，无 tileset 调色板 | `EditorWorkspaceTileMap.cpp` |
| 场景节点无 Copy/Paste，只有 Duplicate；跨文档/跨会话复制不可用 | `EditorWorkspaceCommands.cpp` |
| Locate Source 因“无平台 shell reveal adapter”显式禁用（clipboard 已落地，两条 Copy 命令已接通） | `EditorWorkspaceCommands.cpp` |
| Recent Projects 已接入 versioned settings、统一 Catalog switch 提交点和 Start Center/File 菜单；仍待跨重启人工验收 | `EditorWorkspaceState.hpp` / `EditorWorkspaceUiBuild.cpp` |
| Editor settings 已持久化布局、面板可见性、snap 开关与步长和 Recent Projects。Preferences 可配置自动保存与 snap 步长，主题仍待接入 | `EditorWorkspaceState.hpp` / `EditorWorkspaceUiBuild.cpp` |
| Node registry 已覆盖渲染/相机/灯光/遮挡、Physics、Audio、FX 类节点；Text authoring 入口仍缺失 | `world2DNodeTemplateRegistry()`；`EditorNodePropertyOperations` 已接入 Physics body/shape Inspector |
| `Fx2DAuthoringDocument` 公共 API 已存在；EditorApp FX 面板源码已接线，待编译与人工交互验收 | [editor-2d.md](editor-2d.md) |
| 2D 无 Prefab 工作流：不能从选择创建 Prefab，也不能在 World2D 内实例化 Prefab | Node registry / scene operations |
| viewport 右键菜单源码已接线；Camera 预览为 look-through 而非 GPU PiP | `EditorWorkspaceViewport.cpp` / View 菜单 `Camera Preview` |
| Undo History 面板源码已接线；点击行等价连续 Undo/Redo | 底部面板 `History` / `AuthoringHistory.hpp` |
| 自动保存和崩溃后恢复已接入支持的文档，备份写入与删除失败路径仍待人工验收 | [E9 自动保存与恢复](#e9-自动保存与恢复p2) |

## 2. 优先级总览

优先级依据：P0 = 阻塞真实 authoring 工作流（用户现在就会撞上）；P1 = 显著提升生产力或补齐引擎已有
runtime 能力的 authoring 面；P2 = 成熟编辑器的体验补强，可在 P0/P1 后再排。

| 优先级 | 提案 | 一句话价值 | 依赖 |
| --- | --- | --- | --- |
| P0 | E1 TileMap Tile Palette | 没有调色板，TileMap 编辑实际不可用于真实关卡 | 现有 Tileset cooked 缩略图链路 |
| P0 | E2 编辑器设置与持久化 | 主题/snap/布局/最近项目全部不可配置、不可记忆 | 无（新增 Editor 私有 settings 文件） |
| P0 | E3 Recent Projects | Start Center 已留位，开箱体验最直接的补强 | E2 的持久化载体 |
| P1 | E4 平台 clipboard/shell adapter | 解锁三个已存在但禁用的命令 + 节点 Copy/Paste | Platform 窄能力 SPI |
| P1 | E5 场景节点 Copy/Paste | 补齐 Duplicate 之外的基本编辑动作 | E4（跨进程可选，进程内可先行） |
| P1 | E6 Physics2D authoring 节点 | 首个 Physics Body/Collision Shape Inspector 属性组已落地；继续补齐完整物理 authoring | World2D current schema 与 `EditorNodePropertyOperations` |
| P1 | E7 FX2D 面板 | 公共 document API 已就绪；EditorApp tab/Inspector/preview 源码已接线 | `Fx2DAuthoringDocument` |
| P1 | E8 2D Prefab 工作流 | Prefab2D Catalog 资产 + PrefabInstance2D 展开已接线；待 compile-only / 人工交互 | E5 子树序列化 / ADR 0068 |
| P2 | E9 自动保存与恢复 | 基础场景、TileMap、Fx2D 和 SpriteAnimation 已接入自动备份与恢复 | E2 settings 键 |
| P2 | E10 Audio 预览与 AudioSource 节点 | AudioPlayer2D 已可绑定 clip 并授权 Loop；仍缺 Inspector 内试听 | Runtime AudioEngine 借用 |
| P2 | E11 viewport 右键菜单 + Camera 预览 | 对齐 Hierarchy 已有的对象操作语言 | 现有 stable ID 拾取 |
| P2 | E12 Undo History 面板 | 32 步 history 可视化、可跳转 | 现有 document revision |
| P2 | E13 命令面板（Ctrl+P） | 命令可发现性；快捷键教学 | 现有 frame action mapping |

依赖关系上 E2 是多数 P0/P2 项的载体（settings/recent/autosave 共用同一持久化机制），建议最先冻结契约。

## 3. 提案明细

### E1 TileMap Tile Palette（P0）

**问题**：当前 `Tile Paint` 只能画出按 `% 4 + 1` 循环的 localId，用户无法选择要画哪块 tile；
真实 tileset（几十至几百块）无法工作。

**提案范围**：

- TileMap context 激活时，在 Inspector TileMap 区段（或 Left Dock 下方）提供 Tile Palette 面板：
  按当前 Tileset 的 atlas UV 网格展示全部 tile，复用 Project Assets 已有的 cooked Texture 缩略图
  resolve/pin 链路，一个 tile 一个固定尺寸 cell（建议 36 logical px，复用 `UIVirtualGridView`）。
- 单击选中 active brush tile（存入现有 `selectedTileId_`），选中态复用 SegmentedButton/selection chrome；
  画布 hover 时可显示当前 brush tile 的小型预览。
- 后续切片（不在首切片）：矩形填充、按住拖动连续绘制多 cell 合并为一个 revision、吸管（Alt+点击取 tile）。

**边界**：不新增 Tileset schema；palette 只读 cooked Tileset atlas metadata。每次绘制仍是一个完整
root/chunk revision，失败语义不变。

**验收提示**：选中 tile 后 Paint 产出对应 localId；palette 滚动/选择不产生 document revision；
Tileset 缺失时 palette 显示 EmptyState 且 Paint 禁用。

### E2 编辑器设置与持久化（P0）

**剩余功能**：主题目前固定为 `Dark/Compact`，Dark/Light 切换待接入。

**提案范围**：

- 新增 Editor 私有 settings 文件（建议 `%APPDATA%/TinaEditor/settings`，Linux 用 XDG；strict UTF-8、
  固定容量、版本化 schema、原子 sibling replace 写入，损坏或旧版本时静默回到默认值并重写）。
- 首批设置项：color scheme（Dark/Light，复用 `makeModernDesktopTheme()` 两档）、snap 三类步长
  （translation/rotation/scale）、Left Dock/Inspector/Bottom Panel 的 fraction 与可见性、
  Recent Projects 列表（E3）、自动保存开关与间隔（E9）。
- `Edit > Preferences...` 已打开 `UIDialog` 设置面板，当前覆盖自动保存和三类吸附步长。后续接入主题时复用 TMD-07 的
  UI root 重建路径。
- 2D 和 3D 视口共用一组步长。初次使用时，移动为 1 世界单位，旋转为 15 度，缩放为 0.1 的倍率增量。
  移动和缩放接收严格的正数，旋转还须不超过 360 度。已有设置文件缺少步长时，各项使用原默认值，其余设置照常读取。
- Apply 校验并原子保存全部更改，然后更新当前视口。保存失败时仍可在对话框里重试。视口 Snap 按钮控制是否吸附，修改步长不改变按钮状态。

**边界**：settings 属于 Editor 私有，不进公共 `Tina::Editor` 头；不保存任何 document 内容；
读取失败不得阻塞启动。

**吸附验收**：将移动、旋转、缩放分别设置为 0.25、30、0.125。在 2D 和 3D 里分别开启 Snap，拖动对应 Gizmo 确认按新步长变化。关闭 Snap 后确认可以自由拖动，重新启用后仍使用新步长。重启后检查数值和吸附行为。分别尝试空值、0、负数、非数值、溢出与旋转 361 度，确认 Apply 会提示并将焦点移到错误字段。在隔离的不可写设置目录中重复 Apply，确认旧值和正在编辑的文档保持不变。用现有缺少步长键的 settings 启动时，检查原有布局、自动保存和最近项目仍被读取。

### E3 Recent Projects（P0）

**问题**：Start Center 已经渲染 “Recent Projects” 标题，但内容永远是占位文本。

**提案范围**：

- Project New/Open/临时项目 Save As 成功后，把 project root 写入 settings（建议上限 10 条，
  按最近使用排序，同路径去重）。
- Start Center 列出可点击的最近项目行（名称 + ellipsis 路径 + Tooltip 完整路径）；点击走既有
  Project Open 校验与 live Catalog switch 流程，校验失败（目录被删/结构非法）时提示并提供
  “从列表移除”。
- `File` 菜单增加 `Open Recent` 子菜单，复用同一数据。

**边界**：路径校验完全复用 `EditorProjectWorkspace` 既有 containment/reparse 规则；列表损坏时
整体丢弃不阻塞启动。

### E4 平台 clipboard / shell adapter（P1）

**状态**：clipboard 已落地；Windows file-reveal 已接线，Linux/mobile/browser 仍返回 `nullptr`。

**已落地范围**：

- Platform 层的 `IClipboard`（`IPlatformBackend::clipboard()`，无该能力返回 `nullptr`）提供
  strict UTF-8 + LF 的读写；GLFW backend 实现，Headless 用公开的 `ProcessLocalClipboard`。
  公共头不出现 `HWND`/GLFW 类型。契约见 [Platform/Input](platform-input.md#剪贴板)。
- `Copy AssetId` 与 `Copy Source Path` 已接通并删除禁用文案。两者的启用条件是真实能力：
  前者要求剪贴板存在且有 context asset，后者额外要求该 asset 有非空 source path —— 生成资产
  没有 source-import owner，提供「复制空字符串」会静默清掉用户剪贴板里的内容。
- 写入失败（Windows 上另一个进程持有全局剪贴板锁是常态）走 `authoringFeedback_` 文案，
  不把整条命令 dispatch 判失败。

**本轮已落地**：

- Platform `IShellReveal`（`IPlatformBackend::shellReveal()`，无该能力返回 `nullptr`）。Windows GLFW
  用 `SHOpenFolderAndSelectItems` 打开资源管理器并选中文件；公共头不出现 `HWND`/`PIDLIST`。
- Editor `Locate Source` 在有 source path 且 backend 提供 reveal 时启用；失败只写 `authoringFeedback_`，
  不把命令 dispatch 判失败。Linux 仍显式禁用。

**剩余范围**：Linux/xdg 文件管理器 reveal；跨进程自定义格式剪贴板。

**边界**：只做剪贴板文本，不做剪贴板监听、富文本或文件粘贴；reveal 只接受 strict UTF-8 绝对路径。

### E5 场景节点 Copy/Paste（P1）

**状态**：进程内 Copy/Paste 已落地。跨 Editor 实例的 OS clipboard 自定义格式仍后置。

**问题（已解）**：此前只有 `Ctrl+D` Duplicate（同文档、原位置旁）。

**已落地范围**：

- `copyWorld2DNodeSubtree` / `pasteWorld2DNodeSubtree` 与 3D 对应 API：Copy 抽出 parent-first 子树，
  Paste 在目标 parent 下重建并重派生全部 stable ID，一次 Paste 一条 revision。
- `Ctrl+C` / `Ctrl+V`、Edit 菜单、Hierarchy 右键 Copy/Paste。跨 2D/3D 工作区粘贴拒绝并提示。
- `CollisionShape2D` 作为粘贴根时要求 physics body parent，与创建规则相同。

**剩余范围**：把 canonical subtree bytes 放入 OS clipboard（自定义格式）以实现跨 Editor 实例粘贴。

**边界**：粘贴遵守 current-schema wire 数量范围、gameplay/history byte budget，失败整体保留 document；不增加独立 document 节点数上限。

### E6 Physics2D authoring 节点（P1）

**状态**：首个 Inspector 属性切片已落地；完整物理 authoring（关节、Polygon/Chain 形状、viewport outline 与 gizmo 尺寸联动）仍是后续工作。

**已落地范围**：

- World2D current schema 已包含 Physics body/shape payload，Node registry 提供 `StaticBody2D`、`RigidBody2D`、`CharacterBody2D`、`Area2D` 与 `CollisionShape2D`。
- Inspector 按 Node kind 发布 Physics Body 与 Collision Shape 分组，可编辑速度、阻尼、重力倍率、Enabled，以及 Box/Circle/Capsule 的尺寸、local center/angle、密度、摩擦、恢复系数和 `Sensor` / `Sensor Events` / `Contact Events` / `Hit Events` 开关；多选显示 `Mixed`，一次 Apply 最多发布一条 `replace()` revision。
- `EditorNodePropertyOperations` 对类型不匹配、非法/非有限值和不适用的形状参数 fail-closed；Undo/dirty 继续复用现有 document revision 流程。Runtime Physics2D 仍由 game-owned instantiate 路径消费，Editor 不直接持有 `PhysicsWorld2D`。

**后续范围**：不做关节 authoring、不做物理模拟预览（PlaySession 仍是渲染 preview）；Polygon/Chain 与 viewport outline/gizmo 尺寸联动待独立切片，并在对应 schema/runtime/测试闭环后更新证据。

### E7 FX2D 面板（P1）

**状态**：EditorApp 消费面源码已接线，待 compile-only / 人工交互验收；不新增测试，不把 FX 做成 pinned tab，也不扩展 Catalog recipe。

**问题（已解）**：此前 `Fx2DAuthoringDocument`（bounded replace/Undo/Redo、schema v3 268-byte payload）已有公共 API 与测试，但 EditorApp 没有可见消费面。

**已落地范围**：

- Project Assets 双击 `AssetKind::Fx2D` 打开未固定的 catalog document tab（复用固定容量 tab/session；隐藏 `{Fx2D, empty AssetId}` owner 作为 last-tab close / project switch 的占位）。
- Inspector 分组 PropertyRow：emitter / particle / trail。提交时机与现有 Inspector 相同——**失去焦点或 Enter**，一次 `replace()` 一条 revision；非法值 fail-closed，no-op 不占 history。不做显式 Apply 按钮。
- 2D viewport 用既有 `ParticleSystem2D`/`Trail2D` 从 canonical payload 以固定 seed 重建 preview；Play/Pause 与 Restart 只驱动 overlay，不另持第二份 authoring 状态。
- Sprite 绑定复用 Project Assets picker / Assign selected；颜色通道编辑后置。

**边界**：明确不做 node graph；effect graph 留待未来独立提案。不增加第 5 个 pinned tab，auto-demo 不自动打开 FX。

### E8 2D Prefab 工作流（P1）

**状态**：方案 A 源码已接线（ADR 0068），待 compile-only / 人工交互验收；nested override / variant 不做。

**问题（已解）**：3D 侧 Prefab 是既有资产，World3D authoring 直接编辑 Prefab wire；
2D 侧需要 Catalog 身份的可复用子树，而不是 explode-and-forget 文件模板。

**已落地范围（方案 A）**：

- `AssetKind::Prefab2D` cooked payload = current-schema World2D snapshot（单根、空 gameplay、禁止嵌套 PrefabInstance2D）。
- `World2DNodeKind::PrefabInstance2D` 使用 PayloadResource；World2D schema 仍为 v9。
- `instantiateWorld2DSnapshot` 展开实例，Editor preview 与 Play 共用；capture 跳过展开子孙。
- `Save as Prefab2D` 把选中子树发布进 Catalog 并用 PrefabInstance2D 替换该子树。
- Project Assets 打开 Prefab2D 为 catalog-backed World2D tab；拖放 / Place 创建实例。
- 2D `.tworld` 文件模板不再是产品路径。不做 nested override / variant。

### E9 自动保存与恢复（P2）

**状态**：基础场景去重（`26a0da12`）和 Catalog 场景自动保存（`e6f3f1d2`）已完成 Windows Debug 编译。
恢复流程后续修复（`bfed67c9`）也已在 2026-12-30 完成 Windows Debug 增量编译，目标为
`tina_editor_desktop`，退出码为 0；产物 `TinaEditor.exe` 生成于 11:51:41（UTC+8），SHA-256 为
`daf5238d4ade5d6c6ffd3adc13172799c707bc24ee854a0a78e70b66e0c97315`。构建输出含 CMake CMP0207 路径规范化警告，目标编译和链接成功。
同一构建树中的 `tina_editor_tests` 和 `tina_editor_app_tests` 已按本次源码增量构建并直接运行，分别 **146/146** 和 **44/44** 通过；前者覆盖 Editor authoring 文档与场景操作，后者覆盖资源导入。现有自动测试没有直接覆盖恢复提示交互。下面的真实交互仍待验收。

**已落地范围**：

- Settings 增加 `autosave`（默认开）与 `autosaveMinutes`（默认 5，范围 1–60）；缺省键用默认值，不 bump settings schema。
- 已打开项目时，编辑器在空闲帧把已修改的 World2D、World3D、Fx2D 和 SpriteAnimation 原子备份到 `<project>/.tina/cache/autosave/<stem>`。切到后台的文档仍使用自身快照和保存基线。上次备份时间随文档会话保留，关闭会话时自动释放。只有到达备份间隔且文档有修改时才检查备份目录。动画复用现有 Cooked 文件结构，在缓存中保存帧数据和 Sprite 依赖表。失败会记录到 Output，编辑可继续。`--auto-demo` 与 Play 期间不写。
- 成功保存或在关闭时放弃修改会删除对应备份。撤销或通过 History 回到保存基线时，各文档立即清理本次会话写入或恢复的备份，不等待下次自动保存。恢复结果与保存基线相同时也会清理备份。保存或关闭 Catalog 场景不会清理基础场景的备份。
- Catalog 的 2D Prefab 和 3D 场景分别使用 `world2d-<AssetId>` 和 `world3d-<AssetId>`。缓存包保存一份原始编辑快照，按文档键校验包内条目，拒绝误放到另一标签的备份。备份不发布 Catalog，也不改变 Save 或 Save As 的行为。
- Fx2D 使用同样的单条目缓存包，包内记录 `fx2d-<AssetId>`，恢复时先校验归属，再解析效果内容。先前仅包含裸效果数据的 Fx2D 备份无法验证归属，新版会拒绝恢复并保留备份文件。手动保存的效果资源不受影响。
- 打开项目时检查两个基础场景和固定动画标签的备份。首次打开 Catalog 场景、Fx2D 或 SpriteAnimation 标签时按 AssetId 检查该会话的备份。目标文档有保存路径时，仅提示比目标文件新的备份。等待确认时暂停自动写入。Restore 按文档键恢复目标标签，有差异的内容保持未保存状态。动画先验证备份中的 clip ID 和文件内容，再替换快照。Discard 删除备份。切换已打开的标签不会再次检查磁盘或提示本次会话生成的备份。
- 固定 TileMap 和 Catalog TileMap 各按 AssetId 写入一份 `tilemap-<AssetId>` 缓存包，包含地图根、Tileset 引用和所有非空区块。正常保存仍按目录输出。打开项目或首次打开 Catalog 地图时检查备份。有保存路径时，以目录中的地图根文件判断备份是否更新。恢复会校验包、地图身份和完整的区块集合，失败时保留原文档。画刷笔划提交后才纳入备份，未变更的修订不会反复打包。手动保存、明确放弃或撤销回保存基线会清理对应备份。

- `Edit > Preferences...` 可配置开关和 1–60 分钟间隔。Apply 原子写入现有设置文件，成功后当前会话立即使用新值。Cancel 或 Escape 放弃草稿。非法输入和写入失败会保留对话框与原设置。关闭自动保存停止新备份，已有备份仍可恢复。

- World2D、World3D、TileMap、SpriteAnimation 和 Fx2D 按文档会话记录修订。已经备份或成功恢复的修订不会重复烘焙和写盘，确认与保存基线相同的修订也无需重复比较。编辑、撤销或重做产生新修订后继续按间隔检查。
- 备份写入或动画烘焙失败时，按文档记录失败时间，隔一个自动保存间隔再重试。失败不会改写最近成功时间或已处理的修订，上一次成功的备份仍可恢复。
- 写入与恢复共用 16 MiB 的单文件上限。所有文档都在替换旧备份前检查大小。Catalog 场景、Fx2D 和 TileMap 的缓存包会计入包结构开销。超限只会导致本次备份失败，不影响手动保存。
- 写入、恢复和清理统一检查项目下的 `.tina/cache/autosave`。缓存目录重定向到其他位置时会拒绝操作，即使目标仍在项目内。单份备份须为普通文件，首次写入时允许该文件不存在。用户确认 Restore 时会重新检查目录和备份文件。
- 删除失败时保留对应的备份记录。恢复窗口允许重试 Discard，也可用 Keep Backup 关闭窗口。关闭未保存标签时放弃失败会保留该标签和修改。
  手动保存成功后，清理失败只提示备份可能残留。回到保存基线、恢复相同内容或保存后的清理失败，会在该文档保持打开且干净时按间隔重试，
  即使已关闭自动保存。若再次编辑，新备份成功写入前保留旧备份。

Preferences 验收时，确认默认开启且间隔为 5 分钟。输入空值、0、61 或小数后点 Apply，面板应提示错误，原设置保持不变。输入 1 分钟并应用，确认设置立即生效且重启后仍生效。修改后取消并重开，检查草稿已丢弃。在设置目录不可写的环境重复 Apply，确认提示失败且编辑器仍可使用。关闭自动保存后，确认不再产生新备份，并能在重开项目后恢复已有备份。

在隔离项目中将间隔设为 1 分钟，先生成一次备份，再让备份目录不可写并修改文档。等待失败后恢复写入权限。用文件 I/O 观察，修复权限后应等到该文档的下一次到期才再次写入。确认旧备份在失败期间仍可读取，下次成功后内容更新。
用调试器在隔离项目中模拟一个标签处理备份路径时抛出内存分配异常。确认编辑器继续运行，旧备份保持原样，其他已到期的标签仍可备份，失败标签按间隔重试。分别在首次恢复扫描时模拟路径或分配异常，再打开另一个文档触发扫描，确认前一次失败的检查仍可重试，同一会话写入的备份不会成为恢复候选。

**人工验收**：修改基础 World2D 或 World3D，切到同类 Catalog 场景并等到自动保存。保存 Catalog 场景后，基础场景的备份仍应存在。重新打开项目并恢复该备份后，检查基础场景含有自己的修改，恢复的标签保持未保存状态，Catalog 场景内容不变。
同时修改基础 World2D 和 World3D，在隔离项目中各生成一份备份。再等一个间隔，两份备份的修改时间应保持不变。只修改一个基础场景并等到期，确认只更新对应备份。恢复任一场景的备份后，无编辑等待一个间隔，确认该备份没有被重写。
分别用两份 2D Prefab 和两份 3D 场景验收。修改两份同类场景后切回基础场景，等待各自的备份文件生成，
并检查无新修改时不会重写。重开项目后恢复其中一个资源，确认该标签仍标为未保存。把第一份备份的副本放到
第二份备份的路径，再打开第二个资源并尝试恢复，确认被拒绝且第二个文档原样保留。手动保存第一份，确认仅清理
目标备份。另行验证同一会话中生成备份后撤销回保存基线时，也只清理对应备份。

在已保存到磁盘的项目中恢复一份 2D Prefab 的备份，工具栏与 File 菜单应启用 Save，状态应为 Modified。
验证菜单、命令面板和 Ctrl+Shift+S 均不会为该标签打开文件 Save As。关闭恢复出的标签时，确认默认焦点在 Save，选择 Save 后直接发布到 Catalog 并关闭标签。
重新打开同一资产，确认状态为 Saved，恢复内容已保存，其他文档的备份仍在。分别模拟保存基线分配失败和 Catalog 发布失败，确认标签仍打开且保留未保存修改和备份。

在已启用 Source 自动导入的隔离项目中打开有备份的 Catalog 文档。恢复提示打开时，从外部向 Source 添加一张 PNG。
确认等待期间不会启动监听导入，目标标签保持打开。选择 Keep Backup 后确认 PNG 自动导入且备份仍存在。
再让一项较慢的导入先开始，在它烘焙完成前打开有备份的 Catalog 文档。保持提示打开直到导入就绪，确认新 Catalog 尚未提交。
选择 Restore 并确认只恢复目标文档。若恢复结果标记为未保存，导入继续遵守原有的未保存检查。

用调试器在隔离项目中让恢复提示保持排队，模拟它等待另一个对话框关闭。分别安排手动刷新 Catalog 和切换项目，
确认帧更新保留请求与目标标签。让提示显示后选择 Keep Backup，确认操作可继续且备份仍在。
再选择 Restore 重试，确认恢复出的 Catalog 修改仍会触发原有的未保存检查。
分别在资源重命名、新建资源文件夹、About 和命令面板仍打开时安排一次恢复扫描。确认已有对话框仍可操作，
编辑器继续更新，关闭已有对话框后才显示恢复提示。
分别在恢复提示排队后和显示后，用调试器对目标文档提交一处新修改。关闭挡住提示的对话框或选择 Restore 后，
确认新修改仍在、原备份仍可读，且编辑器继续检查其他干净标签。分别以目标标签处于前台和后台的情况重复验证。
打开一份有较新备份的文件型文档，在恢复提示显示后更新保存文件，使其修改时间与备份相同或更晚。选择 Restore，
确认编辑器不载入备份，打开的文档、磁盘文件和备份均保留。对 TileMap 使用保存目录中的地图根文件重复此步骤。
另行验证保存文件缺失时仍可恢复，无法读取保存文件的修改时间时会保留备份，并继续检查其他标签。

分别为基础场景、Fx2D 和 SpriteAnimation 生成备份，再用 Undo 或 History 回到上次保存的内容。确认标签不再标记未保存，只有当前文档的备份被立即清理，重开后也不再提示恢复。恢复备份后再次编辑并回到保存基线，或在回到基线前先关闭自动保存，应有相同结果。用内容与保存基线相同的备份执行 Restore 时，确认标签保持干净且备份被清理。

在隔离项目中让备份可读但无法删除。在恢复窗口选择 Discard，确认窗口显示失败且仍可重试，Keep Backup 和 Escape 可以保留文件并关闭提示。
打开可关闭的修改标签，验证关闭时选择放弃若删除失败，标签和修改保持原样。手动保存或撤销回基线时，确认标签保持干净且 Output 提示清理失败。
恢复删除权限后，等待下一次空闲清理，确认只删除目标备份，再重开核对提示。如在等待期间继续编辑，确认替换成功前保留旧备份。

在隔离项目中分别把自动保存目录重定向到项目内的另一目录和项目外的目录，确认空闲备份不会在目标目录写入，重开文档也不会读到目标目录的备份。另在 Restore 对话框出现后将备份文件换成符号链接，确认 Restore 拒绝，原文档和链接目标保持不变。移除重定向后重开文档，确认原目录中的正常备份仍可恢复和清理。

Fx2D 验收时，打开测试项目并修改效果 A，在其首次备份前切到效果 B 并修改 B。保持在 B，等待达到自动保存间隔，
确认两个 AssetId 各有一份备份。再等待一个间隔，确认两份文件的修改时间保持不变。只编辑 B 后再等到期，确认只更新 B 的备份。
模拟中断后重开项目，逐个打开对应的 Fx2D 标签。对 A 选择 Restore，确认只恢复 A 的修改且标签显示未保存。
恢复后保持 A 无编辑，等待一个间隔，确认其备份没有重写。对 B 选择 Discard，确认保留 Catalog 初始值并删除 B 的备份。
来回切换已打开的标签，确认不再次弹窗。另一次验收在应用 Restore 或 Discard 前先保留两份备份的副本，再把 A 的备份复制到 B 的路径。重开 B 并尝试恢复，确认拒绝恢复，B 的当前内容和备份文件均不变。也可用旧版生成的裸 Fx2D 备份重复该步骤，确认同样拒绝恢复。

SpriteAnimation 验收覆盖固定标签和 Catalog 标签。修改两条 clip 的帧时长、播放模式或事件，留在第二个标签等待自动保存，检查两个 `anim-<AssetId>` 备份。模拟中断并重开项目后，固定标签在项目打开时提示，Catalog 标签在首次打开时提示。恢复后检查对应时间线、Sprite 绑定和未保存状态，手动保存后检查对应备份已清理。交换两份备份的文件名应拒绝恢复，保留原动画内容。只修改帧的 Sprite 引用，即使依赖索引相同，也应标记未保存并生成备份。
两份动画备份写入后，保持两个标签都未保存，再等待一个完整间隔，确认两份备份的修改时间均不变。只修改其中一条动画，再等到期，确认只更新该标签对应的备份。恢复一份动画备份后也等待一个完整间隔，确认没有新编辑时文件保持不变。

TileMap 验收时，在测试项目修改一张地图的至少两个区块，并改一个图层属性。切到另一张地图并修改，等到产生两份备份。下一次达到间隔时，如果没有新修改，两份包的时间戳应保持不变。模拟中断并重新打开项目，确认可以单独恢复固定地图和首次打开的 Catalog 地图，且恢复的区块、图层、预览和未保存状态都正确。截断备份或将备份复制到另一张地图的缓存名，恢复应失败并保留原文档。保存其中一张地图后，确认只清理该地图备份。对另一张地图验证 Discard，或撤销后回到保存基线时清理对应备份。

### E10 Audio 预览与 AudioSource 节点（P2）

**状态**：试听源码已接线，待 compile-only / 人工交互验收；不新增测试、不 bump World2D schema。

**问题（部分已解）**：AudioPlayer2D 可绑定 clip 并授权 Loop，但 Inspector 不能试听。

**已落地范围**：

- Inspector 在选中 Project Assets 的 `AudioClip` 或场景里的 `AudioPlayer2D` 时发布 Play/Stop。
- 借用 Host `FrameUpdateContext::audioEngine()` 的 `playPcm` / `enqueueStop`，不另建第二套 AudioEngine。
- AudioPlayer2D 跟随节点 Loop；Asset 试听为 one-shot。PCM 继续借用 Catalog 已加载的 cooked payload。
- `TINA_BUILD_AUDIO_MINIAUDIO` 打开时把 miniaudio device attach 到同一台 Host engine（交互用 OS 后端，
  `--auto-demo` / `--frames` 用 null backend）。没有 device 的构建仍可排队播放，但听不到声。
- Play 期间禁用试听。Catalog/project switch 先 Stop。

**剩余范围**：不新增 `AudioSource2D` 节点，不 bump schema。空间化/3D 衰减不在本切片。

### E11 viewport 右键菜单 + Camera 预览（P2）

**状态**：源码已接线，待 compile-only / 人工交互验收；不新增测试。

**问题（部分已解）**：viewport 画布此前没有右键菜单（Hierarchy 已有）；选中 `Camera2D` 也看不到它实际
覆盖的画面。Runtime `ExtractRenderSceneFromWorld` / `RenderSceneWriter::setCamera2D` 每帧只允许一台
active Camera2D，因此无法在同一 GPU 帧里做真正的 picture-in-picture。

**已落地范围**：

- 2D/3D viewport 右键：位移小于 5 logical px 视为 click，打开与 Hierarchy 对齐的上下文菜单。命中
  stable ID 时提供 Rename / Duplicate / Delete / Focus / Move to Root / Create Node Here；空白处
  提供 Create Node / Paste / Frame All。3D 右键拖动仍是 orbit；2D 右键不平移（中键仍 pan）。
- 空白处 Paste 允许 parent 0（场景根）。`CollisionShape2D` 粘到根仍由既有 paste 规则 fail-closed。
- View 菜单 Check `Camera Preview`（默认开，仅 World2D）。选中 `Camera2D` 时 editor 相机跳到该节点的
  位置与 view height（look-through），画布角落 badge 显示 `Looking through Camera2D`；取消选择或关闭
  开关后恢复进入前的 pan/zoom。不是第二路 GPU 视口。

**剩余范围**：真 PiP 需要 Runtime 允许多 Camera2D 同帧 extract，不在本切片改 Runtime。

### E12 Undo History 面板（P2）

**状态**：源码已接线，待 compile-only / 人工交互验收；不新增测试。

**问题（已解）**：history 深度 32 但不可视，用户只能盲 Undo/Redo。

**已落地范围**：

- 五类 authoring document 为每条 retained revision 保存最多 64 UTF-8 字节的 in-memory 标签
  （`setPendingHistoryLabel` / `historyLabelAt`）。标签不进 snapshot/cooked wire，不 bump schema。
  下一次成功 commit 消费 pending 标签；no-op 与失败会清掉，避免串到无关编辑。
- 底部面板新增 `History` 页（与 Animation/Output 并列）。列出 active document 最多 32 条 revision
  （序号 + 命令名，最新在上），当前 cursor 为选中行。点击一行等价连续 Undo/Redo 到该 cursor，
  不另持第二份状态。Play 期间列表禁用。
- Settings `bottomPanel=history` 为加性键，不 bump schema。

**剩余范围**：不为每条 revision 存完整 diff；命令标签覆盖常见 authoring 命令，未点名的 mutation 显示 `Edit`。

### E13 命令面板（P2）

**状态**：源码已接线，待 compile-only / 人工交互验收；不新增测试。

**问题（已解）**：命令与快捷键分散在菜单/工具栏，F6/F7/F8、Ctrl+0/1/2 依赖记忆。

**已落地范围**：

- `Ctrl+P`（`Ctrl+Shift+P` 相同）打开 Command Palette Dialog。Help 菜单也有入口。
- 列出用户可调用命令（菜单、快捷键、工具栏），不含 Dialog 内部 Confirm/Cancel 或 Inspector
  字段提交。每行是名称 + 快捷键；不可用命令仍可见，并附原因。
- 输入做 ASCII 大小写不敏感的子串/子序列过滤。Enter 或 Run 执行选中且可用的命令；Escape 关闭。
  上/下方向键移动选择。执行前先关面板，因此 Add Node 等可以接着打开自己的 Dialog。
- Play 期间仍可打开当速查表；authoring 命令显示为不可用。

**剩余范围**：不做模糊拼音/正则；不把 Inspector 逐字段 command 放进面板。

## 4. UI 优化补充清单

视觉与状态反馈的主计划在 [Editor UI/UX 路线图](editor-ui-ux-roadmap.md)（EmptyState、AssetTile、
DropOverlay、Hierarchy/Inspector/Viewport/Timeline/Output 对象语言等，多数已 InProgress）。
以下是本轮源码走读发现、且该文档尚未覆盖或值得提级的 UI 项：

1. **Light 主题可选**（归属 E2）：`makeModernDesktopTheme()` 本身支持 Light，Editor 却写死 Dark；
   设置面板接通后即可提供，Dark/Light 视觉矩阵证据也是 `EDITOR-UI-UX-001` 待办的一部分。
2. **Play 模式的全局视觉状态**：PlaySession active 时大量控件被锁定，但除按钮态外缺少一眼可见的
   “正在 Play” 信号；建议 viewport 边框 tint（teal 1-2px）+ Status Bar Playing badge，复用现有
   Theme token，不新增状态机。
3. **Snap 状态可读性**：移动、旋转和缩放工具下，Snap 按钮的 Tooltip 显示开关状态及三项步长。
   交互验收时检查重启、切换开关和 Apply 成功后显示正确，保存失败时仍显示原值。
4. **TileMap 模式的画布光标反馈**（归属 E1）：Paint/Erase 激活时 hover cell 高亮 + brush tile 预览，
   与 palette 选中态共用 selection 色。
5. **多选摘要的动作入口**：多选时 Status Bar 已显示 `N selected | Group pivot`，但对齐/分布类批量
   操作缺失；可先只加 `Align X/Y`（对齐到 group pivot），作为 gizmo 群体事务的低成本延伸。
6. **Inspector 数值输入手感**。Transform 轴标签已支持左右拖动改值。释放时一次提交，Esc 取消，
   键盘输入用 Enter 或失焦提交。其他属性继续使用原有控件。
7. **Output 面板入口状态**：有新 Error/Warning 而面板收起时，Status Bar 的 `Output` 按钮应带计数
   Badge（复用 `UIBadge`），否则失败反馈依赖用户主动打开面板。
8. **文档 Tab 的 dirty 标识一致性**：pinned session 折叠后，dirty 状态只能从 Save 按钮 enabled 态
   推断；建议 Command Bar 的 Save 按钮 Tooltip 带上 active document 名称与 dirty 状态文本。

## 5. 建议推进顺序

```text
第一批（开箱可用性）：E2 settings 契约冻结 -> E1 Tile Palette -> E3 Recent Projects
第二批（编辑动作补齐）：E4 clipboard/shell -> E5 Copy/Paste -> E7 FX 面板
第三批（schema 扩展，单独 ADR）：E6 Physics2D 节点（可与 E10 AudioSource 合并一次 bump）
第四批（体验补强）：E8 Prefab（先方案 B）-> E9 自动保存 -> E11/E12/E13
```

每批仍遵循 Editor 现行“大功能闭环后统一验证”节奏；进入实施前在 [Backlog](backlog.md) 建立
带验收条件与证据类型的正式任务行，本文不替代任务状态源。

## 6. 明确不在本计划范围

- 不做 effect/shader node graph、可视化脚本或蓝图系统。
- 不做多窗口/可拆卸 Dock、自由 docking 框架；现有三层 SplitView 结构不变。
- 不做通用资产数据库、网络协作、版本控制集成。
- 不为 Editor 引入第二套 UI 树、第二份业务状态或 editor-only wire 格式。
- 不承诺 Linux 平台能力先行；Windows 首发、Linux 按现有 `Unsupported` 显式禁用模式跟进。
