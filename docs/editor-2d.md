# Editor 2D / 3D

## 工作区布局

顶栏左侧放菜单、撤销、重做和保存，中间切换 2D / 3D，右侧控制播放。左栏的 Hierarchy 标题旁可添加节点，搜索框旁可复制、删除和定位。Assets 标题显示目录来源、数量和导入入口，搜索框旁可打开资源和刷新目录。尚未打开项目时，Projects 替代资源标题和筛选工具，可直接新建、打开、导入或滚动浏览最近项目。没有最近项目时，空余高度留给 Hierarchy。

场景选择时显示 Replace、Add、Toggle，变换时换为坐标系与吸附。TileMap 的瓦片层显示笔刷与橡皮，在选择时可复制、粘贴和清除区域。对象层收起瓦片工具。缩放、网格、吸附和操作提示在画布下方，右上角留给坐标轴。

中央工具栏按视口实际宽度排布。宽度不足 464 个逻辑像素时收紧组间距，低于 438 时才将选项移到第二行。切换选择、变换或瓦片工具时画布位置保持不变，右端始终保留 Frame All。

底部状态栏右端固定放置 Animation、Output、History、Performance 和 Layout。导入资源或保存项目时，状态栏优先显示任务进度，导入失败时用红色文字提示。没有任务时，空出的宽度还给文档和选区信息。缩窄窗口时依次收起资源目录状态、选区摘要、帧率和预览状态。面板入口始终保留在同一行。

拖动分隔线可调整侧栏宽度和底部面板高度。退出时保存分隔比例和面板开关。可在 View 菜单重新打开隐藏的侧栏。使用 **View → Reset Layout** 恢复两侧面板的默认比例，收起底部面板和布局调试器。此操作保留当前文档、选区和吸附偏好。

## Performance 面板

单击底部 `Performance` 展开，再次单击或使用折叠按钮收起。工作区保存选中的面板。FPS 按 `realDelta` 的采样区间计算，
首个有效帧后每约 250 ms 更新。只有展开时才读取和刷新诊断明细。窗口较小时可上下滚动。

最近 240 个有效帧保存在固定容量历史中。面板显示平均帧时间、最近秩 P95/P99、最大值及超过 16.67 ms 的帧数。
图表从左到右显示由旧到新的数据，最多 60 根柱子，每根取对应区间的最大帧时间。横线标记 60 FPS 对应的帧时间。
纵轴上限取 33.33 ms 与 P99 中较高者，超出量程的尖峰仍可在最大值中读到。

主场景提供可见、剔除和仅投影物体数。2D 批次与主纹理切换包含离屏 pass。CPU submit 只覆盖渲染线程提交，GPU 计时可能滞后。
CPU frame 显示后端帧间隔。Submit 与 Present 分别是主线程提交命令和调用呈现的耗时。Upload 是上传调用的 CPU 耗时。
Wait render 表示提交线程等渲染线程，Wait submit 则是渲染线程等下一次提交。读数可能重叠，详见[性能统计](performance-memory.md)。
工作集和 Private 来自 Windows 进程统计。显存分类可能为估算值，网格数据和可复用空间与这些分类可能重叠，不能相加推算总量。
Uploads 是累计 Texture2D 上传量，Scene 是七类提交数组的预留量，括号内为当帧扩容次数。音频 Miss 为累计欠载帧数。缺失的设备读数显示 `n/a`。
几何预算显示最近一次预检的帧号、顶点与索引需求和上限、设备生命周期内的峰值，以及来自 Tina 上限和后端容量的累计拒绝次数。
VB/IB 分别表示顶点和索引缓冲。`req` 显示 Tina 预检需求和配置上限，`used` 显示 bgfx 样本的已分配数据字节数。
样本可能落后于预检帧。详见 [瞬态几何预算](rendering.md#瞬态几何预算)。
`Draw+compute peak` 显示设备启动以来的单帧请求峰值，`Submit limit` 显示后端实际硬上限。
曾观察到峰值高于硬上限时，后者附加 `(exceeded)`。此标记不提供当帧的丢弃数量。
退出时的 JSON 报告也记录提交和几何预算，采集不依赖打开面板。字段见 [性能与内存](performance-memory.md#editor-ui-内存诊断)。

面板把 GPU 后端读数和引擎资源计数分开显示。

- `GPU`、`Budget`、`GPU peak` 分别是后端最近的用量、可用预算和设备生命周期内已采到的最高用量。`Reusable` 已计入后端总量。
- `Live` 和 `Retiring` 分别跟踪仍有效、已失效且等待 GPU 完成的纹理与网格载荷。`Payload` 合计两者。回收计数在没有 Catalog 时也可见。
- `Cooked` 取 AssetStore 的常驻文件字节数和峰值，包含仍被引用的旧版本。它与进程内存、GPU 用量分别统计。
- `Requested peak` 包括 draw 和 compute 的请求，超过 `Limit` 时应检查提交是否被后端丢弃。

## 产品场景

Editor 快捷键与 Play 输入使用独立 Action：`S` 显式绑定 `Save` / `PlayerBackward`，`D` 显式绑定
`Duplicate` / `PlayerRight`。UI consume/claim 同时拦截全部绑定；保存/复制仍由 Ctrl 与 Editor 状态判定，
角色移动仍由 Play 状态判定。不再把两种业务含义塞进一个 Action，见 [ADR 0060](adr/0060-input-binding-fanout.md)。

Editor 的当前闭环同时覆盖 schema-v9 World2D snapshot (512-byte named entity records)、schema-v5 Prefab (304-byte named node records)、TileMap schema-v3 root +
TileMapChunk schema-v1 payload family，以及 SpriteAnimationClip schema-v2（含 per-frame notify events 和
Timeline event marker authoring）。Hierarchy/Inspector/Timeline 把一次
用户意图提交为一个 authoring revision，Undo/Redo 切换已经验证的 revision，Preview 直接把当前 canonical bytes
交给对应 Runtime parser 与 Scene instantiate。工具不能绕过 `AssetFormat` 写半合法数据，也不维护 editor-only 或旧
schema 兼容格式。

### 2D 投影一致性

等距预览保留 authored Camera2D 的 tile width、tile height、elevation step，只由 viewport zoom 控制预览 view height；
非等距 authored camera 使用正交预览，不被强行改成默认等距相机。Camera Inspector 可编辑并保存全部等距参数。
相机导航 center 在渲染平面存储，写回 World 时逆投影；网格、落点、gizmo、Tile brush 都使用同一 basis。
Tile 笔刷显示四角投影后的精确边线，矩形拖刷也是逻辑矩形的投影，不以屏幕 AABB 代替菱形。
Sprite 单击拾取复用渲染 quad（含旋转 pivot 与 size override），按实际 layer/depth/order/stable key 选择最后绘制者；
框选使用该 quad 的保守屏幕 bounds。Collision overlay 直接读取 preview 组件，遵守 body-local 物理形状语义；
Box 是投影边线，Circle 是解析 ellipse，Capsule 是包含端点及半径的保守 bounds，不冒充精确轮廓。
具体契约见 [ADR 0059](adr/0059-isometric-2d-extraction.md)。

独立 `Tina::Editor` target 提供 `World2DAuthoringDocument/File`、`World3DAuthoringDocument/File`、
`TileMapAuthoringDocument/File`、`SpriteAnimationAuthoringDocument/File`、`Navigation2DAuthoringDocument`、
`Fx2DAuthoringDocument`，以及项目根模型与空项目目录创建 API；独立
`Tina::EditorApp` 负责桌面组合，正式产品 target `tina_editor_desktop` 输出 `TinaEditor.exe`，其 `main()` 只负责
调用应用模块。2D Inspector 编辑 Position X/Y、Rotation Z（度）与 Scale X/Y；3D Inspector 编辑完整
Position/Rotation/Scale XYZ。viewport 多选时各字段独立显示 `Mixed`，提交只解析用户给出具体数值的字段，
`Mixed` 字段按 `std::nullopt` 保留每个对象自己的 canonical 值。一次多对象提交只调用一次 active document
`replace()`，no-op 不发布 revision、command counter 或 dirty 状态。

Inspector 的单行字段在**失去焦点或按 Enter（含小键盘）**时提交。编辑器通过
`PrimaryWindowUITreeUpdater::focusedNode()` 检测失焦，通过字段自身的 `UITextSubmitEvent` 接收回车。
同组字段一起校验，一次 `replace()` 最多发布一条 revision。回车成功后保留焦点与光标，后续失焦不会重复提交。
提交前先同步活动文档和选择。若已切换项目、标签、文档修订或选中对象，旧输入不会写到新目标。
Fx2D 字段属于效果文档，与场景中的选中对象无关。

已有保存位置的文档在首次修改字段时即可点保存，改回原值会重新计算保存入口的可用状态。
文档的 Modified 标记只反映已发布的内容。同一帧收到 Save 或 Save As 时先提交属性，再保存。
可编辑的 Inspector 字段持有焦点时，直接按 `Ctrl+S` 保存，按 `Ctrl+Shift+S` 另存为，
无需先按回车或切换焦点。两项操作与工具栏共用可用条件，按下 S 时的 Shift 状态决定保存方式。
长按重复、AltGr、输入法组词、模态窗口和 Play 期间均不会触发字段保存。
回车或直接保存时若校验失败，编辑器保留输入供修正，并取消本次保存。普通失焦时无效输入恢复为文档值。
按 `Esc` 可放弃当前单行属性的未提交修改并退出输入框。先前按回车提交的值会保留，取消操作不会增加撤销记录、
改变文档的修改标记或在下次失焦时重新提交。输入法正在组词或本帧刚结束预编辑时，Esc 留给输入法。
父节点输入框与“应用父节点”按钮共用提交逻辑。不存在的父节点、循环父子关系和不允许的父节点类型
都会显示拒绝原因，保留原层级与撤销历史。
Transform Header 只保留 Reset：它是独立的 authoring 意图（写入 identity TRS），不是提交入口。Inspector Header 的
Modified Badge 读取真实 document dirty，校验错误在下一行绑定当前 stable ID，切换对象后清除。字段提交、`Move X +1`、
viewport transform gizmo、Undo、Redo 都接到 active document，每次成功 canonical command 后从同一份 bytes 实例化新的
`Scene::World`。
2D Camera/Sprite 与 3D PerspectiveCamera/Mesh preview 都由同一个
World/binding 驱动，不维护平行的 UI 模拟状态，也不把默认 proxy 冒充已解析的 Catalog 产品资源。

Editor 只暴露单一 Node authoring 模型。`world2DNodeTemplateRegistry()` 注册全部 16 种 World2D node kind：
`Node2D`、`Marker2D`、`Sprite2D`、`AnimatedSprite2D`、`TileMap2D`、`FxEmitter2D`、`Camera2D`、
`PointLight2D`、`ShadowOccluder2D`、`StaticBody2D`、`RigidBody2D`、`CharacterBody2D`、`Area2D`、
`CollisionShape2D`、`NavigationRegion2D`、`AudioPlayer2D`、`PrefabInstance2D`；3D registry 注册 `Node3D` 与 `Mesh3D`；
Hierarchy 创建器、Hierarchy Kind 和 Inspector 都读取同一词表。AssetFormat 的 `World2DEntityDesc` optional payload
与 Prefab 的 mesh/material 字段只是 current-schema wire 表示，不暴露为可挂载、可移除的组件 API。分类必须精确映射到
一个受支持 Node kind；旧式多 payload 混合直接 fail-closed，不用“最具体组件优先”掩盖数据形状。
`EditorNodePropertyOperations` 只编辑节点类型本来拥有的属性，不改变节点类型：`Sprite2D`/`AnimatedSprite2D` 发布
Rendering，`Camera2D` 发布 Camera，`PointLight2D` 发布 Light，`ShadowOccluder2D` 发布 Occlusion，
`AnimatedSprite2D` 额外发布 Animation，Physics body 节点发布 Physics Body，`CollisionShape2D` 发布 Collision Shape，
`Mesh3D` 发布 Rendering；World3D 的 `Physics3D`、`Animation3D` 与 `Camera3D` 仍是节点固有属性，由同一 Inspector
直接编辑，不存在 Add/Remove Component 双轨。每个可见区段只包含属性行与
`visible/active/autoPlay` Compact switch，不存在 Apply 按钮、Components Header、Add Component、Remove Component 或兼容菜单。
Rendering 把合成相关控件放在 Texture 旁：`Blend`（Premultiplied / Additive）紧挨 `Flip X`/`Flip Y`，再才是 Size/UV/颜色通道，避免为 Additive 滚过八个 float。Collision Shape 额外提供
local `Center X/Y`、`Angle deg`（度输入，radians 存储）以及 `Sensor`、`Sensor Events`、`Contact Events`、`Hit Events`
switch。`UV Min/Max` 授权 `World2DSpriteOverrideFlags::UvRect`：
填写任一分量即置位该 override，并要求 `0 <= u0 < u1 <= 1`、`0 <= v0 < v1 <= 1`，非法值保持 document 字节不变。
可用此方式单独调整节点的 UV。要让多个节点、动画或场景复用同一格，请在原图的资源检查器中切片。

`TileMap2D`、`FxEmitter2D`、`NavigationRegion2D`、`AudioPlayer2D` 与 `PrefabInstance2D` 发布 Resource 区段（resource slot + `Active`
switch），经 `applyWorld2DResourceNodeProperties` 重新绑定各自 template 声明的 `requiredResourceAssetKind`。
`AudioPlayer2D` 额外发布 `Loop`；打开后写入 `audioLoopMode=1`，其它 resource kind 保持该行折叠，强行写入则 fail closed。
选中 `AudioClip` 资产或 `AudioPlayer2D` 节点时 Inspector 提供 Play/Stop 试听：MemoryPcm 走
`AudioEngine::playPcm`，EncodedStream 走 `EncodedPcmStreamer`（专用解码线程 + owner pump），
不另建第二套音频栈。Inspector 注记显示 Memory PCM / Stream Opus。AudioPlayer2D 跟随 Loop；资产试听为一次播放。
试听在点击时记录 AssetId 和 Loop。切换选择后，正在播放的声音仍可通过 Stop 结束。自然结束、启动失败和停止完成都会刷新 Inspector。
试听通过 `loadCookedAssetFromCatalog` 直接取得单个文件的只读视图，不改变场景依赖的驻留状态。
Inspector 按文档修订号和实体 ID 缓存试听目标，按 AssetId 和内容摘要缓存采样率与存储方式。切换项目时清空缓存。
试听和场景共用 miniaudio 设备。请求试听或场景有声音时才打开设备，连续空闲两秒后关闭。
未启用 miniaudio 时禁用试听。设备启动失败后可再次点击 Play 重试，仍有声音等待的场景每两秒重试一次。

项目切换、手动刷新和导入提交先检查未保存的 Catalog 文档及帧借用，再停止旧试听。停止请求只入队一次，
队列满时先处理完成事件，在后续帧重试。旧 voice 确认失效后才释放解码器和文件视图，随后允许发布新 Catalog。
等待期间取消尚未启动的试听，保留项目切换请求或导入 Ready stage。停止失败的其他错误交给调用方处理。
项目切换在等待预览帧、GPU 资源回收和旧试听停止时保留请求，等资源释放后才准备文档标签并解析目标 Catalog。
手动刷新 Catalog 会先检查未保存的资源文档。等待预览帧、GPU 资源回收或旧试听停止期间保留刷新请求，避免每帧重建文档标签。
导入提交在复核本批文件并确认试听停止后，才准备要保留的文档标签。若标签准备失败，原 Catalog 和标签保持不变，试听仍处于停止状态。
场景 Play、Prefab 发布和导航烘焙是同步命令，若试听仍在停止，本次操作会提示失败，待停止后可重新执行。
Prefab 发布失败会保留原场景子树和文档保存基线。
auto-demo 2D 场景覆盖全部 16 种 World2D node kind（17 个实体：根 Node2D 外另有一个容器 Node2D）。
其中 `AudioPlayer2D` 打开 Loop，`CollisionShape2D` 挂在 `StaticBody2D` 下；Resource 节点使用 fixture 内已有或占位 AssetId，不必先从 Add Node 创建就能点 Inspector。
Fx2D 的 `BlendMode` 在 cooked Fx2D payload 上，由 E7 FX 面板以 `0`（Premultiplied）/`1`（Additive）编辑；场景里的 `FxEmitter2D` 节点仍只绑定 Resource AssetId。
此前这些 node kind 完全没有 Inspector，资源只能在创建时选定、之后无法更换。
同类型多选时属性按一致性显示 `Mixed`，未明确填写的字段保留每个节点自己的 canonical 值；一次提交最多发布一条
revision，非法值、未知 stable ID 或类型不匹配保持 document/history 字节不变，no-op 不发布 revision。
Rendering 区的 `Texture` resource slot 显示当前 Sprite AssetId 对应的 Project Asset 名称或缺失状态。该 slot 本身是
一个按钮：点击打开 `Select Sprite or Texture2D` picker（复用 Project Assets 的 `ProjectAssetBrowserModel`，只过滤出
`Sprite`/`Texture2D`，带搜索、Enter 确认与 Escape 取消），确认后经 `applyWorld2DSpriteNodeProperties` 发布一条 revision。
因此绑定资源不再依赖用户先发现拖拽手势。slot 内的 `Assign selected Project Asset` 图标仍然把 Project Assets 的当前
选择通过 `NodeAssignSprite` 赋给节点；Project Assets 中的 Sprite/Texture2D 也仍可直接拖到该 resource slot、拖到
Hierarchy 中的目标 Sprite 节点或拖到 viewport；拖放期间 slot 使用 primary container 高亮，释放后保持节点 Inspector 上下文。
选中场景节点后，单击 Project Assets 保留节点 Inspector。右键菜单的 `Select in Inspector` 只切换检查对象，保留当前文档。
Sprite 资源是节点的必需 payload，因此不提供伪造的 Clear 操作。Play active 时全部节点属性控件
与其它 authoring 控件一同锁定；成功编辑后 runtime preview 从新的 canonical bytes 重建。

**Inspector 操作**

- 在 Transform 中左右拖动 X、Y、Z 轴标签，预览位置、旋转角度或缩放数值。2D 只显示适用的轴。
  多选时相同值可一起拖动，`Mixed` 轴保留键盘输入。松开只提交当前轴，键盘输入仍以 Enter 或失焦提交。
- 单选有可用纹理的 Sprite 节点，在 Rendering 的原图上框选区域。边界吸附到像素，`Full image` 恢复整图。
  点击 `Edit pivot` 后在选区内点按或拖动锚点，`Center pivot` 居中，`Edit region` 返回框选。
  预览显示原图方向，已考虑节点翻转以及 UV 和 Pivot 的纵轴差异。编辑仅写入所选节点的 UV 或 Pivot。
  两类拖动均可用 Esc 取消，切换选择或文档也会取消。松开后有变化才记一条可撤销编辑。
- 资源 Inspector 显示已载入纹理的尺寸、色彩空间和 mip 层数。有源文件映射的资源可用 `Reimport` 重新导入。
  独立音频源可切换内存 PCM 和流式 Opus，按钮触发后台重新导入，提交成功后更新当前设置。
- `Dependencies` 显示直接依赖，`Used by` 检查整个 Catalog 的直接引用和当前层级所属场景的节点引用。
  选择结果后用 `Locate selected` 或 Enter 定位。目标被筛选隐藏时会清除相应筛选并展开必要的父节点。
  未打开的场景文件不参与节点扫描，缺失的依赖不能跳转。

World3D 的 `Physics 3D` Inspector 选择 Static/Kinematic/Dynamic/Character 与 Box/Sphere/Capsule，编辑形状、
材质、Character slope/step/floor-snap 和可选 Player Input；`Animation 3D` 只为 SkinnedMesh3D 选择当前
Project Asset 的 AnimationClip3D 并编辑 speed/auto-play；`Camera 3D` 编辑 active、vertical FOV、near/far。
每个操作经单次 canonical `replace()` 发布，未知 asset、非有限/非法值、不是目标节点类型或多余 player Character
均 fail-closed。Play 时使用隔离 `Scene3DRuntime`，它保留 authored active Camera3D，不允许 Editor orbit/navigation
覆盖游戏视图；固定步先执行 Character/rigid body，再推进 animation。Stop 释放隔离 World、PhysicsWorld3D、Animator
和 AssetLease，不修改 authoring bytes。

创建节点时必需资源必须真实存在于当前 Catalog：Create Node 先解析 Project Assets 选择，再回退到内置 preview 资源，
且只在该资源确实存在时才使用。都不可用时对应 node kind 的 `Create` 保持 disabled 并在描述里说明缺什么，而不是用一个
悬空 AssetId 建出节点——那样的节点会被 preview 降级成 `Node2D`，viewport 上什么都不画。

viewport 为每个 enabled `CollisionShape2D` 绘制轮廓：Box 用矩形边框，Circle/Capsule 用 ellipse ring，位置取
world transform 加 local center，尺寸随 transform scale 缩放，sensor 与实体形状用不同颜色，选中项加粗。shape payload
不是 transform，gizmo 无法表达它；没有轮廓时用户改 half extent/radius 得不到任何反馈，会误以为拖动节点就能改形状。
capsule 的长度存在 local points 中、暂无 Inspector 行，因此其 ring 只表达当前可编辑的 radius。

Editor 默认进入无帧数上限的交互模式，由主窗口关闭结束生命周期；自动演示不再默认执行。只有同时显式传入
`--auto-demo` 与 `--frames=<N>` 且 `N >= 70` 才运行自动 authoring 流程，重复 `--auto-demo`、缺少 `--frames`
或帧预算不足都拒绝启动。正式短 smoke 统一使用 70 帧（Create Node picker 的打开与 Confirm 各占一帧）；新增阶段会选择内置 PointLight2D、展开 RGB Color Picker，
等待 Inspector 自动滚动和目标控件几何 committed 后保留完整绘制帧，最后一帧继续确认最终 Hierarchy selection 已提交。
单独传 `--frames=<N>` 只运行有限帧普通模式，其退出门禁只检查生命周期、UI、viewport、preview、document 与有限值等
通用不变量。普通模式下，`--frames=1` 可检查启动、视口布局、网格和退出。首帧场景提取早于首次
`updateUI()`，报告用 `gpuViewportLayoutSkips` 记录因尚未取得视口布局而跳过的提取次数。若要检查实际的
世界画面，至少运行两帧。自动编辑目标与选择都从当前 hierarchy 的 stable ID 动态解析。

## 文档规模与预览存储

World2D/World3D authoring document 只拥有 canonical revision bytes，已删除重复的 entity/node 数量配置，
也不留下同义的 reserve 字段；数量是否合法由唯一 AssetFormat writer/parser 决定。World2D gameplay byte budget
和两类 document 的 undo history 预算继续保留。应用不再覆盖成演示级的 128 nodes、8 history / 64 KiB / 1024 gameplay
bytes；history 使用默认 32 entries / 16 MiB，World2D gameplay 默认遵守现行 wire 预算。

Hierarchy 根据当前实际 entity/node 数构造候选行，先为全部候选行准备 collapse-state 空间，再 prune 并发布 projection，
noexcept 展开/折叠回调复用该空间。2D/3D preview World 按实际 authored 数量 + 一台编辑器相机预留，不再受 128 数量限制。
文档读取预算从 current wire record/count 范围推导，不能再由运行时的预留 hint 误拒绝合法文件。
这些迁移不改变 World2D/Prefab schema，也不放宽 UI、Render、Physics、Play side stores 或其它尚未迁移 owner 的限制；
不据此宣称任意规模文档已完成端到端性能/交互验收。验证状态见 [内存策略](memory-policy.md)。

## 开发与验证节奏

Editor 采用完整大功能闭环后统一验证的节奏。大功能内部的小功能、小细节和连续源码切片只做源码/API 阅读、
定向静态搜索、`git status` 与 `git diff --check`；不得新增或修改 Editor 测试，也不执行 configure、build、
GoogleTest、sample、smoke、Visual 或平台 gate。大功能的交互、状态、错误处理和文档全部收口后，才复用核心
常驻 build tree 集中执行一次受影响 Editor target 的增量 build、仓库已有定向 executable 和必要的最短 2D/3D
smoke。统一 gate 的失败集中修复后只重跑失败或直接受影响项，不按每个小修复重复整套验证。详细命令与证据边界
见[测试与验证](testing.md#editor-开发与验证节奏)。

### TileMap 图层管理

切到 2D 的 TileMap 文档，在 Inspector 的 **TileMap Layers** 列表里选择图层。列表从上到下对应从前到后的叠放顺序，显示类型、稳定编号、名称以及隐藏和锁定状态。滚动可查看其余图层。重名时按编号区分。

- **+ Tile Layer** 和 **+ Object Layer** 在顶部新增并选中图层。达到文档图层上限后两个入口一起禁用。对象层可管理名称、顺序和显隐，不能在上面绘制瓦片。
- 在 **Name** 输入单行名称，按 Enter 或离开输入框提交，按 Esc 取消草稿。直接点击另一行时，改名仍提交给原图层。空名称、纯空格、ASCII 控制字符或超过 1024 个 UTF-8 字节的名称会被拒绝。
- **Up / Down** 逐层调整顺序，区块、对象和属性跟随图层移动，稳定编号保持不变。**Hide / Show** 控制可见性。隐藏的瓦片层不参与预览和视口编辑，画笔不会自动改画其他图层。新增、改名、显隐、调序都可逐步撤销和重做，随地图保存。
- **Lock / Unlock** 控制当前层的编辑权限。锁定后禁止对该层改名、调序、切换显隐或改写瓦片。可见的锁定瓦片层仍可框选和复制。切换图层时取消未完成的笔画、选区和粘贴预览，保留当前地图的剪贴板，可在另一可写瓦片层粘贴。

选中项和锁定状态跟随打开的地图文档，切换标签后可恢复。两者不写入地图，也不增加撤销记录。撤销新增后，如果选中的图层已不存在，将选择首个瓦片层，没有瓦片层时选择首个对象层。重新使用已移除的编号不会继承旧锁。

### TileMap 对象层编辑

选中对象层后，Inspector 会在调色板的位置显示当前层的对象列表。视口只叠加该层的可见对象。圆环表示点，边框表示矩形，蓝色表示选中项。单击空白处清除选择，重叠对象可以按稳定编号从列表选中。状态栏显示对象的世界坐标和矩形尺寸，单位为米。

- 点击 **+ Point** 后单击地图，在格子中心创建点。点击 **+ Rectangle** 后拖出包含起点和终点的矩形，单击创建一格矩形。每次放置一个对象，按 Esc 或点击 **Cancel** 可退出放置。整张地图最多 128 个对象，编号在所有层之间唯一。
- 拖动对象可移动它。拖动选中矩形的方形手柄可调整尺寸，左下角保持不动。默认按整格调整位移，保留已有对象相对格子的偏移。按住 Shift 可连续微调。越界或尺寸无效时放开鼠标不会写入，按 Esc 或丢失捕获也会取消本次拖动。
- 在 **Object** 中修改名称，在 **Archetype** 中修改原型。Enter 或失焦提交，Esc 放弃草稿。对象的 **Hide / Show** 只影响该对象，隐藏后仍能从列表找回。锁定图层可查看对象，锁定或隐藏图层后禁止修改。Delete 键、Edit 菜单和 Inspector 的 **Delete** 删除选中对象。每次有效编辑只增加一条地图撤销记录。
- 选择可见对象层后点击 **Generate Gameplay**，把该层可见对象的出生数据写入 World2D，切回场景可撤销生成。选中瓦片层时，只有一个可见对象层才会自动采用它。点和矩形的初始原型分别为 `player` 和 `crate`。当前生成器只注册这两个原型，其他原型可随地图保存，生成时会提示错误并保留原场景数据。

### 用原图绘制空白 TileMap

1. 用 **File > Import Files...** 导入图片。已打开项目时也可以把图片拖到 Project Assets。打开 **TileMap**，选中 **Ground** 或其他瓦片层，再在 Project Assets 单击导入的 **Texture2D**。双击会打开资源检查器。也可以先打开固定的 **TileMap** 标签再导入图片，导入完成后仍停留在地图上。
2. 在地图检查器的 **Tile size (px)** 填每块瓦片的宽和高，默认 16 × 16。点击 **Slice & Bind**。例如 96 × 64 的图按 16 × 16 切分后得到 6 列、4 行，共 24 块。已有 **Tileset** 时可以直接选中它并点击 **Bind Tileset**。命令面板的 **Bind Tileset from Selected Texture or Tileset** 使用相同的选择和尺寸。
3. 在调色板按缩略图选瓦片，用视口画笔或 **Paint cell** 绘制。按原有地图保存流程保存。编辑器自动处理图片和 Tileset，用户无需准备 Catalog 文件。

切分适用于无间距、无边距的规则图集。宽高必须为正整数并能整除图片尺寸，最多 4096 块。从左上角逐行编号，自 1 开始，0 留给空格。生成的瓦片默认不阻挡通行。地图所有层共用同一套编号，已有非空格时禁止更换 Tileset，避免改变已绘制格子的含义。对象和图层属性不受绑定影响。

绑定可以单步撤销、重做。撤销后生成的 Tileset 仍保存在项目中，可供重做和其他地图使用。相同纹理、图像尺寸和瓦片尺寸复用同一份资源。换用原图不会覆盖已有的其他切法。项目中的源图片保持原样。

在 **Project Assets** 中，生成的瓦片集按单块宽高和原图文件名显示，例如 `16x16 · atlas.png`。搜索 `16x16` 可以找出对应尺寸，搜索 `atlas.png` 可以比较同一张图的不同切法。缩略图显示整张图集，单块效果在地图调色板中查看。单击候选项后，**Bind Tileset** 旁显示待绑定的名称，地图检查器顶部显示当前绑定的瓦片数和名称。已有自定义名称的资源沿用原名。

切分后仍可导入其他文件，也可在项目的 `Source` 中修改原图后重新导入。保持图片宽高不变时，所有切法沿用原来的 Tileset ID、瓦片编号和 UV，已绘制的格子会显示更新后的图像。请保持每一格的内容顺序，编辑器不会按图案重新匹配编号。

如果原图宽高发生变化，导入提示会给出文件名、新尺寸和需要恢复的尺寸。先恢复原尺寸再重试。需要新的布局时，将新图另存为独立文件导入，在空地图上重新切分。移除切分所依赖的纹理也会被拒绝。失败时整批保留上一份可用的 Catalog，编辑器不会改回你在磁盘上修改的源图。

清理不用的切分时，在 **Project Assets** 右键点选由 **Slice & Bind** 生成的 Tileset，选择 **Remove from Project...**。也可以选中卡片后在命令面板执行 **Remove Selected Asset**。核对尺寸和图名后点 **Remove**。确认框默认选中 **Cancel**，按 Esc 可以退出。移除只更新编辑快照，保留原图、导入记录和其他切法。再次按同样尺寸切分同一纹理会生成相同的 ID。

先关闭该 Tileset 的独立检查标签。其他项目资源、打开的地图及其保存基线、撤销或重做记录、项目内的地图自动备份仍引用它时，编辑器会拒绝移除。改绑后请保存新绑定，处理相关备份。如果只有历史记录仍需这套切分，保存工作后重新打开项目即可清空历史。**另存为** 导出的独立地图目录没有集中索引，移除前请确认这些副本也不再使用该切分。

### 在 Tileset 中设置阻挡瓦片

选择瓦片层，在调色板下点击 **Edit solids...**，或在命令面板执行 **Edit Solid Tiles in Bound Tileset**。它编辑当前地图绑定的那套切分。请先用 **Slice & Bind** 创建网格，来源 Catalog 自带的 Tileset 保持只读。

1. 弹窗从当前画刷的位置打开。单击瓦片后用 **Mark solid** 标记阻挡，**Clear solid** 恢复通行。也可按方向键移动，按 Enter 切换。缩略图下的 `Solid 3` 表示编号 3 已标记阻挡。
2. 可连续修改多块。底部显示当前编号、通行状态、实际改动数量和切分名称。再切换一次会撤回该块的改动。按 Esc 或点 **Cancel** 放弃全部草稿。
3. **Apply** 一次保存所有改动。使用该 Tileset 的所有地图都会读取同一份标记，其他切分和原图保持不变。要恢复原设置，重新打开弹窗改回并应用。地图的撤销和重做只处理地图本身。
4. 对使用这套切分的地图重新执行 **Bake Navigation**。只要上一次烘焙用到了这套切分，原先的 **Nav Current** 就会变成 **Nav Dirty**。需要只挡住地图中的某一处时，使用下方的矩形障碍。

重开项目、按相同尺寸重新切分、等尺寸更新原图都会保留标记。移除整套切分时会一起移除其阻挡设置。

### TileMap 导航烘焙

打开或绑定 Tileset 后，在 Inspector 的图层列表选择瓦片层。**Bake Navigation** 上方的 **Solids** 显示瓦片层编号，只有带 `MaterialSolid` 的格子会阻挡通行。没有可见对象层时，**No blockers** 表示仅使用瓦片。

- 要增加矩形障碍，选中可见对象层中的矩形，点击 **Mark as blocker**。**Clear blocker** 清除标记。修改以 `navigation=blocked` 随地图保存，可撤销、重做。原型和其他属性保留。自定义的 `navigation` 值受保护，点对象只能清除误加的阻挡标记。
- **Blockers** 显示参与烘焙的对象层编号，只有该层中可见且标记过的矩形生效。每个标签分别记住最近选中的可见瓦片层和对象层。某一类只剩一个可见层时自动采用该层。如果有多个候选且未选定，按提示点选图层。隐藏层不参与烘焙，锁定层仍可读取。
- 核对两个来源后点击 **Bake Navigation**。各地图共用一个发布位置。只有最近发布的地图标签、修订号和来源组合都匹配时才显示 **Nav Current**。切换来源不会修改地图，切回原组合可恢复当前状态。修改地图或重新加载项目资源后需要重新烘焙。

### TileMap 区域编辑

在 2D 视口切到 TileMap，使用 Select 在当前瓦片层拖出矩形。蓝框表示选区，状态栏显示图层、尺寸和起点。
从框内拖动可以移动整块，按住 Shift 起拖可以在框内重新选取。拖动时保留抓取点与选区起点的偏移。

| 工具栏 | 快捷键 | 操作 |
| --- | --- | --- |
| Copy | Ctrl+C | 复制选区快照。完全空白的选区不会替换上一次复制的内容。 |
| Paste | Ctrl+V | 先预览，在目标格单击或拖到目标格再松开。该格对应选区的最小 X、Y 坐标。 |
| Clear | Delete | 清空选区中的瓦片，保留选区。 |

Edit 菜单中的 Copy、Paste 和 Delete 也会作用于瓦片选区。粘贴提示只在当前视口预览期间显示。

绿色轮廓表示移动或粘贴的目标。**目标矩形会被完整替换，包括选区内部的空格。** 移动时只清空没有被目标覆盖的源格，
完全空白的区域不能移动。选区最多 4096 格，超限或放置越界会显示橙色提示，松开时整次拒绝。粘贴越界后可重新定位。
按 Esc 取消当前拖动或粘贴预览，再按一次解除选区。切换工具或图层、撤销和重做会解除选区。
剪贴板只在当前地图内使用，切换文档、恢复备份或重新加载不同的 Tileset 时清空，不影响系统剪贴板。

框选、复制和预览不写入地图。移动、粘贴和清空各自最多产生一条撤销记录。跨区块移动按最终非空区块数校验容量，
超限时保留原图。撤销新增图层后，若当前图层已不存在，画刷和框选会回到地图中的第一个瓦片层。

### Tile Palette、设置与最近项目

在 2D 视口切换到 TileMap 后，可从 Inspector 的 Tile Palette 选择画刷。使用绘制或擦除工具时，按住 Alt 单击
当前图层的非空单元格即可取样。调色板会选中对应瓦片并将它滚入视野。取样保留当前工具，擦除工具下需切回绘制
才能使用新画刷。空单元格或调色板中找不到的瓦片会保留原画刷。选择和取样均不修改地图，也不占用撤销记录。

Tile Palette 在 Inspector 中显示三行，按面板宽度排布，最多十列。滚轮每次移动一行。
调色板从已加载的 Tileset 读取瓦片，按 localId 匹配画刷。更换 Tileset 时，如果新集合缺少原编号，
画刷会切换到第一块可用瓦片。未加载 Tileset 时，Inspector 的 Paint cell 按钮和视口画笔同时禁用。

在地图上按住左键拖动即可连续绘制或擦除。快速划过多格时，画刷会在相邻采样点之间补出一格宽的线。
指针移出地图再回来时，自由笔迹从重新进入的位置继续，两个落点之间留空。按住 Shift 可以预览从落笔处到
当前格的矩形。先松开 Shift 可以回到这次拖动的自由笔迹，按住 Shift 松开鼠标则填充或擦除整个矩形。

每笔在松开鼠标时提交一次。按 Esc、取消指针捕获、切换工具或更换当前图层会丢弃未提交的笔迹。
拖动期间暂停视口平移、滚轮缩放和右键菜单。单笔最多覆盖 4096 个不同的格子，重复经过同一格只算一次。
超限时轮廓变为橙色，可以在松开鼠标前缩小矩形。若最终仍超限，或地图块、撤销历史的容量不足，
编辑器会提示并保留原地图。取消、失败或内容未变化的笔迹不占用撤销记录。
视口的精灵数组按需增长，沿用 Runtime 默认的每帧 16,384 个精灵上限，场景精灵和可见瓦片共用这部分容量。

Editor 私有 settings carrier 已接入启动读取和退出原子写入，保存
SplitView 布局比例、面板可见性、Layout Debugger 和视口吸附设置。
`Edit > Preferences...` 可设置 2D 和 3D 视口共用的移动、旋转、缩放吸附步长。Apply 成功后立即生效，重启后保留。
使用视口的 Snap 按钮启用或关闭吸附。在移动、旋转或缩放工具下，悬停该按钮可查看开关状态和三项步长。
Preferences 也可开启或关闭自动保存，并设置 1–60 分钟间隔。
备份失败后，该文档会等待一个自动保存间隔再尝试。失败会在 Output 提示，已有备份仍可恢复。
关闭自动保存只停止新备份。主题切换尚未接入。Recent Projects
在统一 Catalog switch 提交点记录最近 10 个 project root，并在 Start Center 以固定按钮行呈现；无效路径从列表移除。
跨重启设置恢复、TileMap 多次选择与绘制、最近项目失效移除及重复打开文件对话框的人工验收见
[Editor 产品验收](testing.md#editor-项目持久化与异常恢复验收)和 [Backlog](backlog.md)。

当前 Editor application 的 retained UI 布局已完整铺开：带 `File/Edit/View/Help` 的 Command Bar、按需出现的 Document Tab strip、
Hierarchy/Project Assets Left Dock、active Viewport、可滚动 Inspector
（Identity/Transform/节点专属属性/Hierarchy/TileMap）、可折叠底部面板和 Status Bar。
Command Bar 中央的 `2D/3D` 是 workspace selector，`View > Workspace` 提供同一命令的菜单入口；Document Tab strip
只呈现从 Project Assets 实际打开的 scene/Catalog document，Undo/Redo/Save 已并入 Command Bar。内建 World2D/World3D/TileMap/Animation
session 都是 workspace/context 的内部状态，不再重复显示成顶层文档标签；没有可关闭的项目文档时关闭按钮也折叠。
2D Viewport Header 以 `Scene/TileMap` 切换当前 authoring context。底部面板默认收起，Status Bar 的
`Animation` / `Output` / `History` / `Performance` 按钮用于打开或切换底部面板，再次点击当前按钮会收起。Animation authoring 位于
Animation 面板，Output 以有界三列 DataGrid 显示 `Level | Context | Message` 历史；Layout Debugger 使用 committed
layout snapshot 提供节点树、authored/resolved 布局参数、几何与 basis 详情、界面拾取和非侵入式 bounds overlay，
并在所有构建配置中可用。Layout Debugger 使用 Root 级悬浮面板，不再占用底部面板空间。可通过
`View -> Layout Debugger` 或 Status Bar 的 `Layout` 打开；`All Bounds`
在全部可见节点与当前选择之间切换，`Pick` 从真实 committed hit 结果选中、展开并滚动到布局树节点。
UI paint 顺序是 layer 升序 + layer 内 tree preorder，没有 per-node z-index。该面板属于 `Content` layer，
所以在 root 子节点中**最后**创建，任何后续 chrome 都不会覆盖它；`Modal`/`Popup`/`Menu`/`Tooltip` 是更高
layer，仍绘制在它之上，因此对话框打开时面板无需再自行隐藏。overlay 边框会绕开面板矩形，
因此 `All Bounds` 不会把全视口节点的边框画穿面板。
`%APPDATA%\\TinaEditor\\settings` 中的 `layoutDebugger=1` 会在下次启动恢复悬浮面板。Hierarchy 与 Inspector Header 分别提供向外收起按钮，
`View` 菜单中的 `Left Dock` / `Inspector` Check 项用于恢复或再次隐藏；收起前保存用户最后拖拽比例。
Project Assets 中的 `Sprite` 或 `Texture2D` 可直接拖入 2D Viewport；释放后会在指针对应的世界坐标创建一个
`Sprite2D` canonical node，自动选中并切换到 Translate gizmo。拖入 Hierarchy 的已有 `Sprite2D`/
`AnimatedSprite2D` 或 Inspector 的 Sprite resource slot 则执行资源赋值；单击资源只改变检查选择，不修改场景。
根使用四个连续 band；Workspace 由三个嵌套 `SplitView` 组成：`Left Dock | Main`、`Center | Inspector`、
`Viewport | Bottom Panel Host`。三个 splitter 都使用第一方 Pointer Capture/RangeInput 状态机，可直接拖动调整 Left Dock、
Inspector 与已打开的底部面板。Layout Debugger 为独立 Root Overlay。左右栏的建议最小宽度分别为 272 和 348 个逻辑像素，
窗口足够宽时左侧网格可并排显示两张资源卡。任一 pane 收起时，其 splitter 同步 `Collapsed`，SplitView fraction 同步落到 `0` 或 `1`，中央 Viewport
立即获得全部释放空间；重新打开时恢复先前 fraction，pane 最小尺寸仍由 SplitView
约束。Button、TextEdit、Tab、
List/Tree row、Status Bar 和 spacing/padding 读取 `UITheme` metrics，不再由 Editor 局部颜色 token 和固定控件高度
定义产品外观。`updateUI()` 从上一轮成功提交的 viewport/root `worldRect` 计算
`RenderNormalizedViewport`，因此窗口变大时 viewport 与中间工作区共同增长，Dock/Timeline 由 SplitView 调整，
world pass 下一帧跟随新的布局；首帧在 committed rect 可用前不提交 world，避免用 `1280×800` 写死区域或全屏闪烁。
Windows GLFW 将原生 window/Pointer 坐标按 `contentScale` 归一为 logical pixel；Editor 字体层级固定为
13–18 logical px，因此 200% DPI 最大化时布局、文字与命中使用同一缩放。Viewport 的工具栏位于画布上方，
下方 24 个逻辑像素显示当前视图状态或操作提示。即使首次打开空场景，编辑器也会初始化工具选中态、文档和预览状态。
网格可见性按实际绘制结果更新。
2026-08-20 Tina Studio Compact 集中门禁通过：`tina_ui_tests` 771/771、`tina_ui_uia_tests` 14/14、
`tina_runtime_ui_tests` 145/145、`tina_editor_tests` 114/114、`tina_editor_app_tests` 13/13；2D/3D workspace
`--auto-demo --frames=70` 均 exit 0、`automaticAuthoringStage=57`、`selectionVerified=true`，且各自通过
`capturePrimaryFrameRgba8()` 写出完整 `2560x1600x4` top-left RGBA8 帧并完成像素内容核验。Color Picker
capture 还确认 Color Field 的单一 swatch/hex summary、R/G/B 通道色和 `0..255` 数值标签均完整可见且无裁剪或重叠。
Inspector 浮点字段使用 6 位有效数字的 fixed-capacity、locale-independent presentation，不再显示
`1.000000` 一类无意义尾零；解析、Apply transaction 与 canonical document 数值不受该显示格式影响。

Editor 视觉系统为 `Tina Studio Compact`：它从
`makeModernDesktopTheme(UIColorScheme::Dark, UIDensity::Compact)` 派生 Editor 专属 product theme，并在
`createRoot()` 前绑定，按桌面 authoring 工作台维持高密度控件，不照搬移动端 Material 组件尺寸。Theme 使用
深灰蓝底色、蓝色选择和焦点、珊瑚色危险操作与低对比度分隔线。分隔线宽 1，拖动区域宽 8，单位为逻辑像素。
顶栏的历史操作和保存采用简洁的图标按钮，Play 使用 Primary。2D/3D workspace、Scene/TileMap context、Select/Move/Rotate/Scale/Tile、
marquee、Project filter 与 document tab 都使用 `SegmentedButton` role，并通过真实 `setRadioButtonSelected()` 表达 active selection；enabled 只表示
命令是否可执行，不再兼作选中视觉。Segmented 仍复用 RadioButton 的互斥、Focus、Keyboard/Gamepad、UIA 和
`Selected` pseudo-state，不建立 Editor 私有状态机或 backend paint 分支。
Command Bar、Document Tab strip、Dock、Inspector、Timeline 与 Status Bar 的有色容器通过
`UISurface` 的 Filled/Elevated profile authoring，纯布局容器仍保持普通 Panel；Command Bar 与 Viewport toolbar
使用竖向 `UIDivider` 分隔菜单和编辑命令、视口模式和当前工具。
EditorApp 另以私有固定预算 recipe 实现 `EditorToolbarGroup`、`EditorPanelHeader`、`EditorSectionHeader`、
`EditorPropertyRow`、`EditorBreadcrumb` 与 `EditorEmptyState`。`EditorPanelHeader` 使用透明布局容器，并把 badge、
状态和命令统一末端对齐；`EditorSectionHeader` 以 3 个节点组合标题和可伸缩的 subtle horizontal divider，明确区分
Inspector 的内容段而不再制造嵌套 card。Undo/Redo、Save/Save As、Play/Pause/Step/Stop、transform、scene、viewport、timeline 等熟悉命令
使用 Lucide 1.33.0 SVG 离线 cook 的单色私有 atlas 与 IconButton/Tooltip：cooker 以 4x coverage 栅格化后 Lanczos
缩至每格 36 px，并保留 2 px 内部 gutter 与透明边界，运行时按逻辑 18 px 线性过滤；SVG、manifest、license、生成的 atlas alpha 与 UV metadata 一并提交，
普通 configure/build 不运行 Python、SVG parser 或 runtime vector renderer。IconButton/Toggle 把 image content 直接放在
唯一 Button/RadioButton 节点上；Text Button 的 disabled background 保持与 normal 一样透明，只有图标/文字按
`disabledContentAlpha` 降灰，不再绘制整块灰色矩形。hover/pressed/selected tint 与背景共享同一 retained state，因此图标始终居中于
对应 chrome；选中工具继续由 RadioButton 状态表达，视觉统一采用无 indicator 的 SegmentedButton chrome。Header、68 px property label
column 和 Search icon/TextEdit 统一密集工作台的对齐；SearchField 内层 TextEdit 使用明确的水平 content inset，
空值 caret 也按当前文字行高在输入区域内垂直居中。Hierarchy filter 按 ASCII 大小写不敏感匹配 label，发布匹配项
及其祖先，搜索期间不受 collapsed 分支遮挡，并按 stable ID 保留可见选择。
选中单个场景节点时，Inspector 的 Identity 说明行显示 `Scene / … / 父节点 / 当前节点`。
点击 Scene 或父节点会选中并滚动到对应的 Hierarchy 行。一级节点只显示 Scene 与当前节点。
切换文档、重设父节点或改变选择后，旧路径操作会失效。多选、资源和其他文档沿用普通说明行。
Inspector 节点属性折叠 Header 使用同一私有 atlas 中的 ChevronRight/ChevronDown Icon node，并按 retained expanded state
切换 visibility。标题使用箭头右侧的剩余宽度，Flip X 和 Flip Y 均分开关之间的可用空间。标签单行显示，过长时省略。
Transform 的 Position、Rotation、Scale 三行与其他属性共用 68 个逻辑像素的标签列。右侧分成一至三个等宽单元格。
每格宽 52 到 132 个逻辑像素，包含 16 个逻辑像素宽的居中轴标签和留有内边距的数值输入框。拖动 Inspector 只改变 track 分配，不切换
方向、不重建节点，也不使用宽度阈值。World2D entity 的 Position/Scale 发布 X/Y，Rotation 只发布 Z；
World3D entity 发布完整九轴。Asset Inspector、TileMap document 或无 entity selection 时，Header、向量字段容器与
Reset action 一并 `Collapsed`。旧的九行 `UINumberField`、逐轴减号/加号回调与延迟 step 状态已删除，数值由字段的
focus-loss/Enter 提交路径统一解析并发布。节点专属属性与 Parent ID 等其他 Inspector PropertyRow 使用
68 logical px label + `Fr` value Grid，单值 TextEdit 最大宽度统一为132 logical px。Sprite Size/Pivot 与
ShadowOccluder Start/End 分别把 X/Y 合并在同一属性行，轴 label 的 horizontal/vertical content alignment 均居中。
节点专属属性按当前 selection/workspace 发布：只有同类型 Node 多选才显示该类型固有的 property section；
`AnimatedSprite2D` 同时显示 Rendering 与 Animation，其余 Node 只显示对应区段。Asset Inspector、TileMap document、
无 Node selection 或多选类型不一致时全部专属 root 收口；workspace/context 切换只改 root visibility，不覆盖用户
保留的内部 expanded state，也不提供改变 Node kind 的 Inspector 入口。
Hierarchy 的 Header、Parent ID 行和 Apply Parent wrapper 只在同一 entity context 发布；TileMap 的 Header、状态摘要与
四个 action row 只在 TileMap document 激活时发布。最终 Asset Inspector 只呈现 Identity 与 asset metadata/dependencies，
Scene node 呈现 Identity、Transform、节点专属属性与 Hierarchy，TileMap document 呈现 Identity 与 TileMap；
Scene 无 entity selection 时只保留 Identity。所有上下文切换都从构建时保存的完整 Grid/root layout 修改
`visibility`，恢复后不会把 PropertyRow 重置为旧 Flex，也不会丢失 IconButton wrapper 的居中布局。
Inspector ScrollView 的内容高度由这些实际可见 section 的 Flow intrinsic height 决定，不再使用固定 1980 px canvas；
`Auto` scrollbar 只在 content extent 真正超过 viewport 时绘制并参与命中。
维护图标映射后使用工作区 Python 执行 `tools/editor_icons/cook_editor_icons.py`，提交
`EditorIconAtlas.generated.hpp/.inc`；CI 或本地审计可追加 `--check` 验证生成物未漂移。cooker 对 SVG element、attribute、
path command 与资源根目录执行 allowlist 校验，避免静默接受脚本、外部引用或未支持的 vector 特性。
Viewport 的 World/Local orientation 与 Snap 状态使用 `World`/`Snap` icon toggle 和 tooltip，不再运行时改写文字按钮；
Inspector 顶部用 44 个逻辑像素高的摘要显示类型图标、名称和类型，名称及类型各占一行并独立省略。图标复用
Hierarchy 与 Assets 的图集，路径导航在摘要下单独占一行。Transform 的重置按钮与标题同高，拖动提示独立于标题。
X、Y、Z 拖动区依次为红、绿、蓝，输入框按可用列宽分配，2D 旋转占满数值区。Sprite 的 Multiply 和 Add
每个数值前单独标明 R、G、B、A 通道。3D 碰撞体的半尺寸按 X、Y、Z 同行排列。向量各轴等分可用空间，输入负号或更多数字时不改变相邻字段的位置。
Scene selection 折叠 Asset 专属 metadata/dependency 区域，Asset Inspector 激活时再显式展开，避免空区域挤压字段。
可见 Node 属性中的布尔状态使用 Compact `UISwitch`，继续复用既有 Toggle storage、`setChecked()`、
`setCheckboxAction()` 以及 Focus/Keyboard/Gamepad/UIA action。状态栏各段使用单行省略，选区摘要随可用宽度显示在文档信息旁。
Create Node picker、dirty-close、Scene Delete 和 About Tina 均持有
`UIDialogParts`，统一通过 `openDialog()/dismissDialog()` 驱动 retained intent，并在后续 UI commit 发布或恢复
Modal focus；不再保存私有 Modal layout/visibility 状态。dirty-close 保留 Save/Discard/Cancel 状态流，其路径编辑区域改由第一方 `UIFormField` 原子构建；Editor 只持有
返回的 TextEdit node，并继续通过既有 text/enabled/focus API 驱动唯一 TextInput 状态，不复制表单行为。
Scene Delete `UIDialog` 使用显式 `560` logical px surface、两行正文与 `Cancel | Delete` action 顺序；scrim 保留
背景上下文但不再压成近黑，默认焦点仍落在 destructive action，避免排版调整改变键盘确认语义。
`Help > About Tina Editor` 使用同一 bounded `UIDialog` profile 显示应用信息；Modal 阻止输入穿透，默认焦点落在
`Close`，关闭提交后恢复到 Help 菜单锚点，不再把 About 内容写入 Status Bar。
编辑反馈通过 `UISnackbarHost` 显示，同时写入 Output。场景、动画、瓦片和特效编辑提交新修订后，提示中的
`Undo` 只撤销这次编辑。仅改变选择不影响撤销。切换项目或文档、进入 Play、产生下一次修订后，旧按钮失效。
点击和执行之间若 Inspector 因失焦提交了修改，旧请求会被丢弃。连续编辑即使提示文字相同，也只保留最新一次撤销机会。
保存、复制、撤销、重做、跳转历史和未改动内容的操作不会给自己的提示附加撤销按钮。工具栏与快捷键仍操作当前文档的历史。
警告和错误用不同颜色的提示条区分。入退场只用 opacity 与 8 px visual offset，不请求 Focus。Snackbar 在普通 workspace
之后、Modal/Dialog 之前创建，确保 modal z-order 与 barrier 仍优先；message 在固定 surface 内使用 ellipsis，完整
UTF-8 文本仍保留在 polite live-region semantics。Inspector 不再保留 `Authoring` 提示段或
`Move X +1` 调试按钮。Output 保留最近 64 条消息，支持 All/Info/Warning/Error 筛选、计数、Clear 和 Details。
消息列把换行显示为空格，超过 160 个 UTF-8 字节时在完整字符后加省略号。Details 使用原文，筛选与定位沿用原消息的序号及目标。
仅带有 AssetId、DocumentKey 或场景稳定 ID 的消息可用 Locate 或双击定位。
Output 和 History 的行池分别覆盖全部消息和五类文档中最大的历史容量。拉高面板时可以显示所有保留记录，
缩小时仅绑定可见行及上下各最多两行预加载内容。
Panel/Toolbar/Header/Search/Floating/Dialog 使用
6 px 以内圆角和 Raised/Floating/Modal 无模糊 shadow；rounded/stencil descendant clip 与 backdrop/blur 仍不在本轮范围。
`--world2d-path=<UTF-8 path>` 与 `--world3d-path=<UTF-8 path>` 分别配置两个内部 workspace session；已有文件按各自
schema 原子加载为 clean baseline，不存在的路径保留为该 workspace 的新文档 Save target。每个 pinned/Catalog tab
都有固定容量 session，独立持有 document key、strict UTF-8 path、target platform、loaded flag 与完整 canonical
baseline。主 Command Bar 不显示可编辑路径：Command Bar 与 File menu 的 Save 只在 active document 已有路径且 dirty 时启用；Save As 对四类可写
document 启用，Asset Inspector 保持只读。Windows 使用系统 native dialog；Linux 私有 adapter 使用 `zenity` 并在缺失时
回退 `kdialog`。World2D 选择 `.tworld`、World3D 选择 `.tprefab`、SpriteAnimation 选择 `.tasset` 文件，TileMap 选择 package
输出目录。取消 dialog 不修改 path、baseline、dirty、tab 或 selection；其他未支持平台返回 `Unsupported`，EditorApp
显示明确失败反馈，不再把主工具栏输入框当作平台 fallback。Command Bar 使用等宽 grow 的左右 region，保持中央
workspace selector 稳定居中，左右分别为编辑命令和播放控制。Document Tab 仅负责用户从项目实际打开的 scene/Catalog document；
内建 pinned World2D/World3D/TileMap/Animation tab 保留 session、dirty 与自动门禁所有权，但 UI 固定折叠。World2D/World3D
由 Command Bar workspace selector 进入，TileMap 由 2D Viewport context 进入，Animation 由 Timeline 承载；没有外部
document tab 时整个 strip 为 `Collapsed`，不会保留空白横栏。
从场景操作 Timeline 时，成功修改帧、事件或播放模式后会激活被编辑的 Animation 文档。保存、撤销和重做随之作用于这份动画。
播放、浏览帧和选择事件保留原活动文档。
每个可见槽使用 170 px preferred、112 px minimum 和 shrink，未占用及 context-only 槽为 `Collapsed`；每次 refresh
都重新应用完整 slot layout，因此重新打开 Catalog document 可恢复 `Visible`，不会保留旧折叠状态。
两个打开的 document 不得拥有相同文本路径。
2D 的五个字段和 3D 的九个字段都在提交时合并为一次 document revision；严格拒绝 trailing text、NaN 和 Infinity，
拒绝时恢复 canonical 字段并保持 document/history/preview 不变。多选 batch 对每个 optional 缺失字段保留原值，并要求
全部 selected stable ID 都存在后才原子发布。2D Rotation Z 总是发布 X/Y 为零的平面 Z quaternion；3D Euler XYZ
合并当前未编辑分量后发布完整规范化 quaternion，并保留 hierarchy、Mesh/Material 与 visibility。GPU preview 同步读取完整 canonical TRS。
World2D Play 在 `updateFrame` 设置预览相机、发布 TileMap 需求、调用 `AssetSystem::pump()` 并 `commitReady()`。
每次 pump 使用资源系统配置的预算，默认 8 项。提取阶段只消费已提交的地图。相机中心、等距投影和像素吸附与渲染共用计算。
未提供 TaskSystem 时 pump 仍执行同步 I/O。暂停表面跳过地图调度与提取。3D 编辑器采用 Runtime 的提交上限，数组按需增长。

`EditorTransformGizmo` 在 preview layer 使用 routed pointer capture，并以固定容量 snapshot 提供 Translate、Rotate、Scale，
支持 World/Local orientation、translation/rotation/scale snapping，以及 2D/3D axis、plane、rotation ring 与 uniform scale
handle。EditorApp 的 group transaction 只捕获 selected transformable roots；同时选中 parent/child 时过滤 child，group pivot
取这些 root 的平均 world position。Move 事件把绝对 delta 应用到临时 `Scene::World` 的 world transform，再按当前 parent
反算 local transform；零 scale、非法 TRS 或会产生 shear 的组合 fail closed。ButtonUp 才以一次 `replace()` 提交全部目标。
PointerCancel、pointer/selection/workspace/document revision 冲突、no-op 或非法 scale 均丢弃临时状态并恢复 canonical
preview，document/history 不变。Status bar 在多选时显示 `N selected | Group pivot`，Inspector 标题显示
`Mixed values`，gizmo 开始、预览、提交与取消都有明确状态反馈。

Hierarchy 每次在 World2D/World3D document 变化后都从 canonical wire item 及其 parent stable ID 重建动态树；
document root 使用非持久化的 UI key，实际场景 Node 直接以 stable ID 作为 key。Header 下只常驻 `Add`、`Duplicate`、
`Delete` 与 `Focus`。拖放到目标行中间 50% 会把源 Node 设为目标子节点，拖到上/下 25% 会在同级执行 before/after
排序；拖到 document root 会回到场景根。跨父级边缘排序、拖入自身 subtree 与无效目标均 fail-closed，no-op 不发布
revision；成功操作只发布一个 canonical revision，并按 stable ID 恢复选择、重建 preview 和 Inspector。
主列表支持双击节点进入 inline rename；名称始终按 UTF-8 codepoint 计数，空名、非法 UTF-8、过长文本和 document
revision 冲突都会 fail-closed，不会销毁当前事件路径。对任意节点右键会打开 Hierarchy context menu，提供 Rename、
Move Up、Move Down、Move to Root、Copy、Paste、Save as Prefab2D、Place Prefab2D Instance 和 Delete；菜单操作直接绑定 stable ID，右键目标不依赖 Inspector 当前选择。
viewport 画布右键使用同一套对象操作：位移小于 5 logical px 打开菜单，超过则视为拖动（3D orbit；2D 右键不平移）。命中节点时菜单为 Rename / Duplicate / Delete / Focus / Move to Root / Create Node Here；点在空白处则为 Create Node / Paste / Frame All。空白处 Paste 把子树放到场景根（parent 0）。
`Ctrl+C` / `Ctrl+V` 复制/粘贴当前选择的子树（进程内 clipboard，stable ID 全部重派生，一次 Paste 一条 revision）；跨 2D/3D 工作区粘贴会拒绝。`Save as Prefab2D...` 把该子树写成 Catalog `Prefab2D` 资产（单根、空 gameplay、根 transform 归 identity），并用 `PrefabInstance2D` 替换原树；改资产后下一次 preview rebuild 更新全部实例。`Place Prefab2D Instance...` 把 Project Assets 当前选中的 Prefab2D 放到选择/右键目标下。Prefab2D 文档内禁止再放 PrefabInstance2D。CollisionShape2D 不能作 Prefab 根。Project Assets 的 `Locate Source` 在 Windows 上打开资源管理器并选中源文件。

打开项目后，修改过的 World2D、World3D、TileMap、Fx2D 和 SpriteAnimation 标签会按设置间隔（默认 5 分钟）原子备份到 `<project>/.tina/cache/autosave/`。后台标签也会备份。Catalog 的 2D Prefab 和 3D 场景按 AssetId 分开保存原始编辑快照。动画备份包含帧的 Sprite 引用、时长、播放模式和事件。TileMap 缓存包同时保存地图根、Tileset 引用和全部非空区块，发布一次即可替换整张地图的备份。打开项目时检查基础场景、固定地图和固定动画。首次打开 Catalog 场景、TileMap、Fx2D 或 SpriteAnimation 标签时按 AssetId 检查备份。发现可恢复的备份时提示 Restore、Discard 或 Keep Backup。恢复后可继续编辑并手动保存，成功保存会清理对应备份。

Catalog 2D Prefab 使用 Save 发布到项目 Catalog。关闭有未保存修改的 Prefab 时，确认窗口的 Save 执行同一发布流程，无需选择文件路径。
普通项目中的 Prefab 标签不提供文件 Save As。临时项目的整体保存仍可选择项目目录。

Fx2D 备份在缓存包内记录效果的 AssetId。恢复时会拒绝归属不符的备份以及缺少归属信息的旧版备份，保留当前文档和备份文件。手动保存的效果资源不受影响。

恢复提示从排队起就会暂缓手动刷新 Catalog、切换项目和提交新的导入 Catalog，Source 目录监听也会暂停轮询。
如果窗口已有对话框，编辑器会保留目标标签并等待该对话框关闭，再显示恢复提示。用户选择 Restore、Discard 或 Keep Backup 后，
待处理的 Catalog 操作仍会执行原有的未保存检查。
显示恢复提示和执行 Restore 前都会重新检查目标标签。如果文档已有未保存修改，编辑器会跳过这次恢复，保留修改和备份，再检查其他标签。
对已有保存路径的文档，扫描和执行 Restore 时都会比较备份与保存文件的修改时间。TileMap 使用保存目录中的地图根文件。
如果保存文件已经与备份同样新或更新，或者时间无法比较，编辑器会保留原文档和备份。保存文件不存在时仍可恢复。

World2D、World3D、TileMap、SpriteAnimation 和 Fx2D 已备份或恢复的修订会复用现有备份。等待期间没有新修改时，编辑器不会再次烘焙或写盘。
自动备份遇到内存分配异常或路径异常时，只推迟失败标签的写入，保留已有备份，并继续检查其他标签。恢复扫描遇到这些异常时保留备份，且不会把失败的检查记为完成。
撤销或通过 History 回到保存基线时，编辑器会立即清理该文档在本次会话写入或恢复的备份，即使自动保存已关闭。恢复出的内容若与保存基线相同，标签保持干净，并清理这份重复备份。

如果备份无法删除，恢复窗口的 Discard 会显示错误并保持打开。修复文件访问后可重试，也可用 Keep Backup 或 Escape
关闭窗口并保留备份。关闭标签时选择放弃修改，若备份无法删除，标签会继续打开并保留修改。保存成功后若备份清理失败，
文档仍按已保存处理，Output 会提示。只要文档保持打开且干净，编辑器就会按自动保存间隔在空闲时重试清理。
关闭自动保存仍允许重试清理。文档再次被修改后，先保留旧备份，直至新的备份成功写入或文档回到保存基线。

Editor 不再设置独立的 128 个 entity/node 上限；document 数量由当前 AssetFormat schema 校验，Hierarchy 状态按实际
行数准备。Hierarchy 为已发布的先序行维护按 stable ID 排序的索引和单独的可见行索引。TreeView 读取行数与按位置取行均为常数时间。
Hierarchy 按节点模板显示图标。图标位于展开按钮与名称之间，点击图标可选中节点。长名称在行尾显示省略号，按 `F2` 可选中并编辑完整名称。改名和搜索框使用与聚焦行一致的深蓝色选区。展开按钮和滚动条不会开始改名或拖动节点。
搜索可按名称或节点类型匹配，例如把相机改名为“主视角”后仍能搜索 `Camera2D`。搜索保留命中节点及其祖先，同一节点只计一次。清空搜索恢复此前的折叠状态，切换项目后清除原项目的折叠状态。
视口框选和 TreeView 按键反查共用 stable ID 索引，折叠或筛掉的节点没有可见行号。
64 项 materialized window 只是可滚动的 UI 呈现窗口，不限制文档节点数。schema、history 预算或分配失败
只拒绝当前创建事务并保留已发布的 document/hierarchy。
`Add` 打开 Create Node 对话框，从当前工作区的注册表读取 17 种 World2D 或 8 种 World3D 模板。
`EditorSearchPicker` 按名称、分类和描述筛选模板，使用最多三列的虚拟网格。没有匹配项时显示搜索提示并禁用 Create。
缺少必需资源、CollisionShape2D 的父节点不合适或 Prefab2D 中嵌套实例时，说明区提示原因，回车也无法创建。
选中 template 后 Confirm 以一次 canonical revision 直接创建完整类型节点，因此选择节点类型只消耗一次 Undo，也不存在
先建空节点再追加组件的转换路径。新 Node 默认成为打开 picker 时当前选中 Node 的子节点；选择 document root 时创建在
场景根。picker 固定 active document key、workspace、parent stable ID 与 document
revision，Confirm 前任一项变化即取消。Cancel/Escape 保留文档和选择，关闭后恢复打开前仍有效的焦点。
`Sprite2D` / `AnimatedSprite2D` / `Mesh3D` 所需 AssetId 优先读取 Project Assets 当前对应 kind 的选择，
否则尝试使用内建 preview asset。node template registry 同时是 Hierarchy 标签与 Inspector Kind 的
唯一词表，创建为 `AnimatedSprite2D` 的节点在两处也读回 `AnimatedSprite2D`。`Delete` 先打开第一方 `UIDialog`，并固定 active document key、workspace、stable ID 与 document
revision；只有 Confirm 执行原有 subtree 删除，Cancel/Escape/关闭不修改 canonical document 或 selection。Confirm 前目标、
document/session 或 revision 已变化时事务安全取消，重复 Delete/Confirm 不会建立第二条删除流程。Dialog 关闭后由模态焦点机制恢复焦点。
Auto-demo 可通过 `--rgba-output=<path>` 与
`--rgba-stage=workspace|color-picker|delete-dialog` 调用
`IRenderDevice::capturePrimaryFrameRgba8()` 写出指定产品阶段的完整 top-left RGBA8 帧；`delete-dialog` 用于确认
scrim、surface、文案与 action，`color-picker` 用于确认 Inspector 的真实 Color Field、preview 和 RGB sliders，
`workspace` 用于确认稳定工作台。结构化结果统一报告 stage、capture 尺寸、字节数和写入状态。Prefab v5 删除最后一个完整 subtree 会在打开确认前拒绝。Select tool 的 marquee 从当前 preview 投影收集候选，
以固定 512 项容量发布按 stable ID 排序的 Replace/Add/Toggle 多选及 added/removed diff，primary stable ID 同步回 Hierarchy；
空结果把 Hierarchy 明确切回 document root，不会用伪造 stable ID 恢复旧 viewport selection。只有 selection 实际变化才推进
selection revision，活动 gizmo 通过该 revision 检测并安全取消。

`EditorPlaySession` 已接入 Toolbar 的 Play/Pause/Step/Stop。Timeline 不再重复提供专用 Undo/Redo，动画文档统一走
Command Bar 或 Edit menu 的 active-document Undo/Redo。按下 Play 时才复制当前 2D snapshot 或 3D Prefab canonical bytes，
`canonicalByteCapacity` 只限制合法快照大小，不在 Editor 空启动时预留整块容量；复制成功后才原子进入 Playing，
以有界 fixed-step clock 驱动隔离 preview，authoring document 不被 simulation 修改。play session 活跃期间锁定 authoring command
与 document tab 切换，仍允许 viewport Focus；Stop 后释放隔离 snapshot 容量并从 canonical authoring document 重建 preview。

该 clock 现在真的被消费：Play 为隔离 world 中每个带 `SpriteAnimation2D` binding 的 entity 建立一个
`Scene::SpriteAnimator2D`（clip 从 cooked 依赖解析，`autoPlay` 决定初始是否播放，`playbackSpeed` 直接传入），
并用 `advance()` 返回的 step 数按 `fixedStepSeconds` 推进它们，帧切换时只改写该 entity 的 sprite handle，
节点自身的 size/pivot/tint/flip/sorting 全部保留。clip 解析失败或某帧 sprite 未解析只让该节点退化为静态 sprite，
不使整个 play session 失败。animator 在 preview 重建时同步重建（world 换了，旧 entity 句柄即失效），编辑态不持有 animator。
2D Play 在隔离 world 上建立 `Scene2DRuntime`，展开的 Prefab 子节点也参与动画、特效和物理更新。
启用 Physics2D 且场景有刚体时，按 Play 的固定步长创建独立物理世界。暂停期间保留资源，单步只推进一次。
瓦片流按视口相机更新需求、推进加载并提交，Stop 或更换预览时先释放运行时，再释放 world 和资源。
AudioPlayer2D 沿用显式播放约定。

普通工作区信息、路径与状态摘要统一使用 Theme primary text；warning/error 只用于真实可恢复异常或失败反馈，
不再把常规信息染成 warning 黄色。

Editor 快捷键使用 frame action mapping：`Ctrl+S` Save、`Ctrl+Shift+S` Save As、`Ctrl+Z` Undo、`Ctrl+Y` Redo、
`Ctrl+D` Duplicate、`Delete` Delete、`Ctrl+1` / `Ctrl+2` 切换 2D/3D、`Ctrl+0` Frame All、`Ctrl+F` Focus Selection、
`Ctrl+P` 打开 Command Palette、`F6` Play/Resume、`F7` Step、`F8` Stop。`Escape` 优先关闭 Command Palette 或
Create Node picker，其次关闭 scene Delete confirmation，再关闭 dirty-close Dialog，之后才取消 gizmo、marquee、
navigation 或停止 Play。Command Palette 列出用户可调用命令的名称、快捷键和可用态；不可用命令附原因，
Enter 执行选中项。查询变化才重排命令，移动选择只更新摘要与 Run 状态，可用性原因变化才刷新行内容。
命令打开新对话框时由模态焦点机制交接，关闭后恢复先前仍有效的焦点。

Hierarchy 标题旁的数字为场景节点总数，不含场景根。搜索时显示“直接匹配数/总数”，保留的父级路径不计入匹配数。树中每级缩进 16 个逻辑像素，普通行共用面板底色，悬停时浅色高亮，蓝色表示选中。悬停高亮只覆盖行的可见部分，移到其他面板时清除。拖入图片资源时，仅高亮可接收资源的精灵节点。

Hierarchy、Project Assets、Create Node、资源选择器与 Command Palette 共用 `UISearchField`。
非空时显示清空按钮，清空后回到输入框。窄侧栏中，打开和刷新紧跟搜索框，类型和 Grid/List 排在下方。
空项目提供 Import Files，筛选无结果提供 Reset filters，同时恢复 All 和空查询。
五个搜索框都支持 ↑↓ 逐项移动、PageUp/PageDown 翻页。左右、Home/End 仍移动光标，Tab 进入网格后上下按行、左右按项移动。
IME 组合期间暂停转发。Hierarchy 中 Enter 定位并聚焦当前树节点，筛选后仍选中场景根时定位到首个直接匹配项。
Project Assets 中 Enter 按稳定 AssetId 打开选中资源。三个搜索对话框中 Enter 确认当前结果，重新打开时清空查询。
资源选择器优先定位当前绑定。筛选隐藏它后需重新选择。确认前复核文档键、修订、目标节点以及 Catalog 中的资源 ID 和类型。

双击 Hierarchy 中的场景节点，或在层级树有焦点时按 `F2`，可行内重命名。层级树和视口的右键菜单也提供 `Rename`。
从视口右键定位隐藏节点时会展开所在分支，只有当前搜索挡住该节点时才清空搜索。改名时会先将整行滚入视野并选中名称。
按 Enter 或小键盘 Enter 确认，按 Esc 放弃，随后焦点回到层级树。输入法预编辑及结束预编辑的按键不会提交或取消改名。
按 Tab 移开焦点、点击输入框外、切换文档或修订变化时，未确认的输入会取消。
滚动后只要目标行有一部分离开可视区，草稿就会取消。即使紧接着按回车，也不会写入场景。
名称占 1 至 63 个 UTF-8 字节。校验失败时保留输入和光标，并提示字节数。原名确认直接退出，包括没有指定名称的节点，
不会把自动显示的类型和编号写入场景。改名成功后同步刷新属性、撤销历史和保存状态。

`S` / `D` 各自只注册一个共享 frame action：编辑态按 Ctrl 分派 Save / Duplicate，3D Playing 态分别作为
后退 / 右移；按住 Ctrl / Alt、输入取消或非 Playing 状态时清空玩家输入。绑定表使用编译期唯一性检查，
不放宽 EngineConfig 的同一 physical control 只能绑定一次的校验。
不绑定裸 `Q/W/E/R`，避免 Inspector TextEdit 输入期间误触 viewport tool。

2D workspace 通过 Viewport Header 的 `TileMap` context 激活内建 TileMap session 后，开放 viewport `Select` / `Tile Paint` / `Tile Erase`
和 Inspector 的 Paint、Erase、Toggle Layer、
Add Tile Layer、Add Object Layer、Cook Preview、Generate Gameplay 与 Bake Navigation。Pointer 坐标通过 committed viewport rect 和 Camera2D 投影换算到
真实 cell。每次有效修改只发布一个完整 root/chunk revision，空 chunk 自动删除。TileMap Undo/Redo 与 World2D document
history 相互独立；切到 3D 或离开 TileMap document 会关闭 tile tools。新增 Tile layer 会立即成为 active brush layer，
preview 按 root authoring order 提取全部可见 Tile layer，而不是只渲染第一层。Bake Navigation 从当前 resident TileMap
派生 `NavigationGrid2D` v1 canonical payload 和 Cooked artifact；TileMap revision 变化会把 bake 标为 dirty，成功发布通过
fresh authoring overlay 更新项目 active Catalog pointer，不会覆写 Source Import baseline。

SpriteAnimationClip Timeline 在选中帧内显示 event marker，并提供 Prev/Next、Add/Apply/Remove。Timeline 同时发布时间刻度、playhead、只命中 committed frame button 的 hover time 和固定槽 event marker row；切换 panel/workspace 会清理 hover。tag 接受 `0x`
十六进制或标识符，offset 接受 `[0,1]` 小数或百分比；提交统一调用 `setFrameEvents()`，按 offset 稳定排序并作为
一次 canonical revision 参与 Undo/Redo/Cook Preview。tag=0、非有限/越界 offset、每帧64上限或 stale selection
均 fail closed。6 个可见帧槽保持固定 `44 logical px` 宽度，只显示稳定帧号；选中帧的 Sprite、毫秒时长和事件数集中放在
selected-frame summary，长文案以 ellipsis 保持编辑命令不被挤动。选中帧通过 `ButtonPrimary` chrome 表达，其余与空槽
使用 `ButtonOutlined`，不再把 `>` 拼入业务标签。`Fx2DAuthoringDocument` 只持有已验证的 canonical schema v3（268-byte）payload，提供 bounded replace/Undo/Redo。EditorApp 从 Project Assets 双击 Fx2D 打开未固定 catalog tab；Inspector 发布 emitter / particle / trail 三组 PropertyRow，提交时机与其它 Inspector 字段相同（失去焦点或 Enter，一次 revision）。2D viewport 用 `ParticleSystem2D`/`Trail2D` 按 payload 固定 seed 重建 overlay preview，Play/Pause 与 Restart 不另持第二份状态。这不是 node graph，也不能把公共 document API 写成图形化 FX 编辑器。

`--catalog-root=<UTF-8 path>` 配置项目 Cooked Catalog；Editor 启动时通过真实 `AssetSystem` 完整打开并校验 package。
普通启动未配置项目时只发布零 entry 的临时 session Catalog，Project Browser 与 2D/3D 资源 preview 都保持为空；
只有显式 `--auto-demo` 才创建并标记 test fixture Catalog，提供自动 smoke 所需的测试 Texture/Sprite/Tileset、
Cube Mesh、Material，以及 World2D 资源节点引用的 AudioClip / TileMap / Fx2D / NavigationGrid2D，不把它们伪装为项目内容。Editor 从 canonical
World2D/Prefab/TileMap/SpriteAnimationClip 的 `AssetId` 收集并去重 preview 根资源：2D 由
`Sprite2DBindingRegistry` 持有 Sprite 或
Tileset 的 Texture2D
Lease/GPU/binding，3D 由 `Mesh3DBindingRegistry` 持有 StaticMesh、Material 与共享 Texture2D 的
Lease/GPU/binding；Scene extraction 只取得 packet-local `FrameResourceRef`。项目 Catalog 中缺失或 kind 不匹配的引用
只从本次 preview 过滤，authoring document 与 history 保持不变，不回退到固定 binding key 或彩色 proxy。

普通启动时，内建空 TileMap 和单帧动画按格式要求保留非零 ID。编辑器单独记录这两份文档的资源尚未指定，
跳过对应的 Tileset 和 Sprite 预览请求，时间轴显示 `Sprite unassigned`。即使 Catalog 中恰好存在同 ID 的图片，
空动画也不会替换场景里的 Sprite。该状态随文档切换。打开项目和刷新 Catalog 时，匹配固定标签键和类型的真实
TileMap、动画会接管对应文档。它们、其他资源标签、场景引用和自动演示都按实际 ID 和类型解析。
`catalogUnresolvedReferences` 统计本次预览绑定重建时去重后缺失或类型不匹配的根引用，范围包含两个工作区。

Project Browser 直接拥有 Catalog descriptor 的确定性 AssetId 排序索引，并提供 ASCII case-insensitive name/kind 搜索、
All/Images/Models/Scenes/Audio/Animation/Other 类型过滤、stable item key、按 AssetId 恢复的稳定选择，以及 Grid/List 两种固定 metrics 的
`UIVirtualGridView` presentation。Grid 按可用宽度分列，单格最小宽度 92、高度 84、间距 6，单位均为逻辑像素。扣除滚动条后有 190 像素就能放两列，最多 12 列。末行与上方各列对齐。List 始终单列，行高 48，行距 4。滚轮一步移动一行，视口最高 1080。切换视图保留资源顺序、稳定键和选择，新布局提交后将选中项滚到可见区。
完全同名的资源按整个目录中的 AssetId 顺序显示为 `01 · Sprite`、`02 · Sprite` 等。可搜索带编号的名称，筛选时编号保持不变。目录变化或重命名时重新计算编号，保存时仍使用原名。引用和拖放始终使用 AssetId。
创建网格时按两档中较大的需求预留节点。每档用最大列数乘以最大可见行数，另为局部可见行和上下预加载各留一行。
当前 Grid 最多占用 180 个节点，List 最多占用 24 个。编辑器按节点数为完整 UTF-8 文件名和编号预留文本空间，资源总数增加时不会扩建节点池。
两种视图都按输入发生时已显示的卡片判定目标。行列间隙、末行空位和滚动条不能启动资源拖放或打开资源右键菜单，点击这些区域会中断双击。
指针按下时记录卡片节点和时间，UI 更新时用同一份已提交布局核对节点与矩形。双击的两次松开都必须落在同一资源上，拖放则始终使用按下时的 AssetId。键盘菜单沿用当前选中项。
每个 materialized item 现在同时发布 primary label、kind secondary label、status label/status，以及 preview/icon metadata；Texture/Sprite 使用
真实 cooked 缩略图，Grid 把 48 logical px 预览放在名称上方，List 把 40 logical px 预览放在名称左侧；选中背景先于
图片绘制，不会再遮住预览。没有缩略图时使用类型图标，在 Grid 和 List 中分别占 24 和 20 个逻辑像素。工具栏、场景树和资源区共用一张纹理，资源图标取带透明留白的区域。缩略图 resolve 失败只把本项标为
`Missing`，不改变 Catalog 或 authoring bytes；Importing/Ready/Error 状态现在按稳定 AssetId 保留导入历史：已知 source mapping 的资源逐项显示
`Preparing`、`Copying`、`Cooking`、`Ready` 或 `Error`。参与本批的资源共享一个阶段状态，其余已导入资源保持 Ready。等待切换时仍按旧来源查找，取消后直接恢复已提交状态。
宽高都小于 40 像素的缩略图使用最近邻采样，其他预览沿用线性采样。网格下方左侧显示选中项名称和类型，名称与类型相同时只显示一次。右侧保留处理后的文件大小，完整 AssetId 见 Inspector。打开项目使用 FolderOpen，打开资源使用 ArrowRight。Project Assets 同时提供 Breadcrumb、Start Center、
无资源 EmptyState、导入 Activity 文本、失败 InlineCallout、Retry/Open Output；Project Assets anchored 右键菜单和按 AssetId 双击打开均已接线，Locate/Copy 类平台能力在当前平台层缺失时显式禁用。
每个 owned descriptor 还保存由 `AssetKind + AssetId` 重新派生的 canonical cooked 相对路径与
完整、按 AssetId 排序的 dependency records，不借用 Catalog snapshot。只读 Asset Inspector 按 active Inspector tab 的
`AssetId` 取得对应 snapshot，以固定 36 px 行高虚拟化显示 dependency kind、AssetId 与 flags，而不是继续跟随 Project
Browser 的临时 selection。Prefab、TileMap、SpriteAnimationClip 与 Fx2D 只按当前 schema 打开到对应 authoring surface；其他
kind 打开只读 Asset Inspector。Fx2D 没有 pinned tab：首次打开把隐藏占位 owner 换成 catalog key，关闭最后一个 FX tab 或 Project switch 再回到该占位。固定容量 document tab model 以 `(document kind, AssetId)` 去重，支持 pinned/dirty close
保护和 2D/3D workspace 路由。EditorApp 的固定 slot 对每个 Catalog authoring tab 独立拥有 document/history/session；
切换时只 swap 同 kind active owner，重复打开既有 key 只激活而不 reload。dirty 的非 pinned tab 仍可点击 Close，随后
Modal 提供 Save/Save As、Discard、Cancel；Cancel 不改变 tab、document 或 selection，保存失败保留 Modal 与 dirty 状态。
Project Browser 的 Refresh 在下一帧 Render packet 建立前调用 `AssetSystem::reloadCatalog()`，并传入当前 Sprite、Mesh 和
Shader 绑定表。事务失败时继续使用旧 Catalog。成功后重建资源列表和预览，保留仍需要的 Sprite 纹理绑定。未变更的纹理沿用原绑定，
已由事务迁移的纹理直接使用新绑定，缺失的纹理才会上传。不再需要的纹理会在 GPU 安全后回收。Mesh 与 Shader 仍重建绑定。
所有路径只写当前 schema。

长文本显示统一使用框架级单行 `Ellipsis`：document tab、状态栏文档路径与 Project Browser selected summary
直接设置节点 overflow，Project Browser grid 通过 `UIVirtualGridViewStyle::itemTextOverflow` 配置私有 materialized item；
data source 与 Semantics/UIA 始终保留各节点提交的完整文本，不在 Editor 业务层切断 UTF-8 code point。
`EditorPanelHeader`、`EditorSectionHeader` 与 `EditorPropertyRow` 的 label descriptor 在创建时显式设置
`NoWrap`，再设置 `Ellipsis`；不能沿用 `makeLabelElement()` 的默认 `Words` 换行，否则会触发 UI
`InvalidText` 并使初始 workspace 的 `onEnter` 回滚。UI 的换行/单行省略互斥校验保持不变。

`EditorProjectWorkspace::Create()` 已提供 owning、move-only 的 project/source/Cooked Catalog root 模型：三个 root 必须是
bounded strict UTF-8 absolute path，Source 与 Catalog 都严格位于 project root 下且彼此不重叠；这里只做 lexical
normalization。`CreateNewEditorProject()` 进一步创建或采用一个既有空 project root，建立默认 `Source/` 与 `Catalog/`
目录，拒绝 symlink/junction/reparse root，核验最终物理 containment，并只按捕获的目录 identity 回滚本次事务创建的目录。
EditorApp 的 Project `New` action 在 Windows 先选择空目录，再调用该 API，写零 entry 的 current-schema manifest，通过
`publishCatalogPackage()` manifest-last 发布，并以 typed validation 重新打开磁盘 package。Project `Open` 要求所选目录下有物理 `Source/` 目录。
首次打开时可自动创建 `Catalog/`。已存在的项目目录必须通过物理路径检查，拒绝符号链接、junction 和其他重解析点。New/Open 成功后只排队
workspace。编辑器恢复来源映射并选定活动编辑快照、导入快照或基础 Catalog，对选中的快照进行完整内容和类型校验。
启动时直接绑定这份快照，运行中在 Render packet 建立前通过 `AssetSystem::reloadPreparedCatalog()` 的 Sprite/Mesh/Shader
participant transaction 发布，无需重新打开同一个包。commit 前脏 Catalog document 会阻止切换，其他动态 Catalog tab 在成功切换后失效；Browser
只从 AssetSystem 已提交 snapshot 重建，固定 TileMap/Animation document 也从新 Catalog 重新打开。owning workspace、
Browser/selection、2D/3D binding 与 animation preview 全部验证成功后才增加 project-switch 计数；commit 前失败保留旧
Catalog，提交后 Browser、文档或预览的可恢复错误会保留已发布的 Catalog，并在后续帧重试重建。
项目切换保留本次发布对应的路径与来源映射，手动刷新与导入提交后的文档重试也直接使用当前快照，避免重复发布。
导入或手动刷新只清理已关闭标签的保存会话。固定 TileMap 和 Animation 在同项目内保留另存后的内容、目标路径和历史，
尚未另存的文档跟随 Catalog。内容和平台未变时保留撤销历史，资源移除或类型不符时恢复空白文档。
切换到不同项目时，即使资源 ID 相同，也会按目标项目重建两份文档及其保存基线，清除旧路径和历史。缺少对应资源时使用
没有绑定图集的空地图或没有绑定 Sprite 的单帧动画。两份文档都准备成功后才一起替换，加载失败时保留原文档和会话供重试。

Editor source import 已完成产品接线。自动化入口使用 strict UTF-8 absolute `--project-root=<path>`，以可重复且可混合的
`--import-recipe=<path>` / `--import-gltf=<path>` / `--import-texture=<path>` / `--import-audio=<path>` / `--import-audio-stream=<path>` 表达完整 intended unit 集；`--import-audio` 为 MemoryPcm，`--import-audio-stream` 为 EncodedStream。`--import-on-start` 在安全帧启动导入，
`--project-root` 与 `--catalog-root` 互斥。Project Assets 标题栏的小 `+`（与 `File > Import Files...` 同一命令）可在 Windows
原生对话框中一次批量选择 `.recipe` / `.gltf` / `.glb` / `.png` / `.jpg` / `.jpeg` /
`.wav` / `.flac` / `.mp3` / `.ogg` / `.oga` / `.opus` 并加入同一批次。扩展名不区分大小写，新音频自动选择存储方式。
`File > Import Stream Audio...` 与命令面板同名命令只导入音频并 cook 为 EncodedStream。
每条选择记录按文件顺序携带音频模式。临时项目另存、Retry、指定资产 Reimport 和命令行启动都保留该选择。
重开项目时，Editor 用项目中记录的主路径、资源身份和当前音频导入契约核对 settingsHash，恢复 PCM 或流式模式。
无法识别的设置会阻止项目加载。目标项目切换失败时撤销该目标的待导入文件，避免误写当前项目。
无项目启动时选择文件后，Editor 自动在系统临时目录创建并持有唯一临时 Project，完成 live Catalog switch 后直接继续导入，
不会紧接着弹出目录选择器。`Save` / `Save As` 选择临时项目之外的空目录。后台任务复制项目文件、Source 相对依赖、资源元数据、
自动保存记录和当前有效的来源及编辑快照。只迁移两个阶段目录中正在使用的版本，按新根改写绝对指针，保留稳定 ID 和音频模式，无需重新 cook。
复制期间仍由原项目提供预览，Cancel 在文件之间生效。后台在写指针前复核来源目录和两侧文件，取消或失败时只尝试回收文件身份、大小和修改时间仍匹配的目标文件及空目录。
复制前先在目标项目的 `.tina/pending-save` 写入原项目路径，写完两份适用的指针后才移除。标记存在时 Editor 拒绝打开目标，
强制结束后可查看其中的 UTF-8 路径找回原临时项目。Editor 不会自动跟随该路径。目标项目按正常 Open 路径解析，核对阶段相对路径和导入单元数。
成功切换后再次核对两边的指针，匹配才清理原临时目录。复制取消或失败后可从原项目再次另存。退出时若迁移未完成，
保留原目录并通过 `recoveryProject` 报告恢复路径。未开始另存的临时项目仍按原生命周期清理。
项目 `Source/` 内文件直接使用；
外部 PNG/JPEG 与 WAV/FLAC/MP3/Ogg Vorbis/Opus 在整批预检成功后分别安全复制到 `Source/Imported/Images/` 与 `Source/Imported/Audio/`。左侧 `Source Imports`
使用三列 DataGrid 显示完整 intended set：`Kind` 固定 88 logical px，显示 Catalog/glTF/Texture/Audio/Audio stream；`Source`
当前约 190 logical px，显示完整 UTF-8 source path。`Status` 区分排队、导入、等待、提交、未保存和失败，已提交的来源行显示 `Imported`。
DataGrid 固定 3 列，高度为 128 个逻辑像素，支持双轴滚动。创建时按无横向滚动条时的最大表体高度和主题行高计算行池容量，
向上取整后再为首尾同时露出部分内容多留 1 行，并加上两端的预加载行。当前紧凑主题最多显示 5 行，上下各预加载 1 行，
共预留 7 行，容量与导入记录总数无关。首次展开时没有选中项。
导入进度更新保留当前单元格。替换清单时，编辑器按类型和完整源路径找回原记录及选中列，编辑器内改名会跟随新路径。
移除当前记录或切换项目后清空选择。同一帧换行或替换清单会取消旧的移除请求。非空集合只常驻显示带数量 Badge 的标题栏，记录表默认
`Collapsed`，用户通过 ChevronRight/ChevronDown 手动展开或收起，收起时 `Remove` 禁用，切换项目后恢复默认收起；百分比高度
不再向 Auto 父节点传播，避免展开后 DataGrid viewport 超出 materialized row pool 而触发 UI fatal；
空集合时整段 `Collapsed`，Import 入口仍保留在 Project Assets
标题栏的小 `+`。选中一行后点击 `Remove`，与 Project Assets 共用移除确认框。确认时复核行标识和完整源路径，
再把排除该记录的候选清单直接移交后台预检。取消不会发起导入。移除过程无需打开目标文件，源文件已经丢失或记录
尚无 Catalog 输出时仍可移除。移除最后一个 unit 会从有效 baseline 增量发布零 entry
Catalog 和零 unit import state；没有有效 baseline 的首次 full cook 仍拒绝空集合。Import/Remove、项目切换和 Catalog
refresh 互斥，隔离 PlaySession active 时列表与 authoring command 同步锁定。Editor 以 4096 unit 为产品上限。
创建临时项目前和每次启动导入前，Editor 在后台检查原文件与编辑器设置、截图和报告输出的路径冲突。
文件选择器、拖放和自动扫描生成的文件列表直接移交给导入请求，避免主线程为预检再复制一份。
从临时项目的待导入队列启动或点击 Retry 时仍保留一份请求，以便启动出错时保留原数据。
预检任务独占本批请求，工作区按帧轮询，在取回结果前保持 `Preparing` 状态。此时项目切换、自动扫描、下一批拖入和 Play 等待，已有 Catalog 仍可预览。
只有通过预检，工作区才可创建临时项目，或为已有项目发起后台事务准备。取回预检结果前取消不会创建候选目录、获取项目锁或改名。
每次检查中，各输出只解析一次，已有和新选的每条输入记录只解析一次，比较目录项与链接目标，检查两侧的包含关系。
同一批中设置和诊断输出分别记录冲突，保留首个错误，阻止后续写入覆盖被选文件。
检查期间不锁定路径，重试和临时项目激活后重新解析。检查结果返回前暂缓写设置和截图，临时项目两次检查之间也不写。
预检期间 Cancel 即刻阻止本批进入下一阶段，后台继续查完输出冲突，随后解除忙碌状态。退出时在路径间响应停止请求，收回任务后再决定是否写设置和报告。
输入编码无效、无法解析或退出时检查未完成，本次会话停止写入设置和已配置的诊断输出。单次文件系统调用仍可能延迟退出。
已有项目在事务准备期间仍显示 `Preparing`。后台核对来源和编辑指针、预留阶段、复制批次和编辑资源元数据并生成导入状态索引，
取得项目锁后再次核对指针，写入归属记录和日志，再处理改名、派生缓存和请求校验。项目描述、已提交的来源映射与重试请求在此期间保持只读。
工作区按帧取回结果，只有正式启动导入线程才更新索引并增加 `sourceImportStarts`。准备失败时保留完整重试请求。
准备中取消会跳过后续复制和烘焙。若已经开始事务，工作区接管锁和改名记录，按正常取消流程在后台回滚。退出也会先收回准备任务，再释放项目。
随后由 `EditorSourceImportService` 在后台临时候选中完成整批
扩展名识别、物理路径规范化、containment 与去重校验，任一文件非法、越界或分配失败时都不修改既有 intended set；
外部媒体也在任何复制前完成整批预检。后台按 64 KiB 分块写入候选阶段的 `ingress.part`，校对内容和文件身份后才无覆盖地移入项目。
合并或 cook 失败、发布前取消或正常退出时，只尝试删除本批创建且身份、大小、修改时间未变的副本和本批创建的空目录。复用或被替换的文件保留。
目标同名且内容相同时复用项目文件，内容不同时使用 `_2`、`_3` 等后缀，绝不覆盖；批内同一物理文件只复制一次。
Project Assets 的 Source-backed Texture/Audio 资源显示真实文件名，而不是 metadata 中的 `#id` 或可漂移别名；右键
`Rename Source File` 对独立导入的纹理和音频主资源开放，文件名须为 UTF-8，保持原目录和扩展名。
右键菜单直接作用于点击的资源，无需先左键选择。菜单键、`Shift+F10` 和命令面板使用当前在列表中选中的资源。
打开、检查、改名、复制 ID 或路径、定位来源、重新导入和移除都随命令记录 `AssetId`。筛选隐藏的历史选择不能用来执行命令。
筛选、切换网格与列表或刷新 Catalog 后，旧菜单和已排队的资源操作失效。没有源文件、导入记录或相应平台能力时，
对应操作禁用。命令面板会给出原因。
对有来源映射的资源，`Remove from Project...` 和 `Remove Selected Asset` 会在确认框显示所属源文件。确认后移除该导入项生成的所有资源，
保留磁盘上的源文件。取消不会启动导入。编辑器本地切分的 Tileset 使用单独的切分确认提示，原图仍保留在项目中。
`Rename Source File` 和命令面板的 `Rename Selected Asset` 打开时选中最后一个扩展名前的
文件名，直接输入即可保留扩展名。原名确认只关闭弹窗，不触发导入。若同目录已有同名导入项，弹窗保留输入并提示换名。
通过名称检查后仅复制一次导入单元列表，修改目标单元后交给后台预检。磁盘上的冲突仍由后台事务检查，禁止覆盖。
冲突详情含较长的源路径和目标路径时，短通知按 UTF-8 字符边界截短，完整记录保留在 Output 中。
`New Folder` 在项目 `Source/` 下新建一级文件夹，已有同名文件或目录时保留原内容并提示换名。
两个命名弹窗内，输入框按 Enter 或小键盘 Enter 确认，Esc 取消，Tab 可切换到按钮。输入法预编辑期间和结束该次预编辑的
按键不会确认或关闭弹窗。名称校验失败时弹窗内显示原因，输入框保留文本与光标，继续输入后恢复提示。
弹窗打开期间暂停工作区快捷键和自动扫描，确认时重新核对来源路径，避免改动已切换的目标。
Editor 在项目日志和候选归属记录写入后改名，以原 AssetId 重建完整 intended set。磁盘指针发布后确认改名。
失败、取消或退出时，先验证项目指针和候选归属再恢复原名。原名被其他文件占用时保留双方，每秒重试回滚。
回滚完成后 Retry 可按原 AssetId 和目标文件名重新发起改名。recipe、glTF 和切片子资源不能单独改名。
每张图都有一个可直接用于 Sprite2D 的 Texture2D。切片在同一导入单元中额外生成可复用的 Sprite。
选择外部 `.gltf` / `.glb` 主文件即可导入。编辑器将模型和相对依赖一起复制到 `Source/Imported/Models/` 的独立目录，
再后台烘焙。自动扫描和手动 Rescan 均跳过模型包目录遍历，直接检查已登记的模型和依赖文件及其所在路径。
已登记依赖的修改会触发重导入，包内未登记的文件不会被扫描或加入导入集合。
外部 `.recipe` 仍要求先把完整依赖集置于 `Source/`。已存在或本批重复选择的 unit 只保留一份，但仍会触发完整 intended set 的 reimport；Windows 大小写、
分隔符或 `..` 形成的同文件别名按同一物理路径处理。后台 `EditorSourceImportService` 在单个有界 batch 中执行 ingress、merge 和共享 Asset pipeline，
按 `Preparing` / `Copying` / `Cooking` 发布批级状态，probe 完整 unit 集并生成 fully validated fresh stage；文件比较每 64 KiB
检查协作取消，不为几十张图片派生无界 per-file 线程，也不接触 UI、Render 或 `AssetSystem`；pipeline 把精确的 fully
validated owning `CatalogSnapshot` 交给合并阶段。增量烘焙直接将未变化单元的元数据合并到新候选中，共享来源路径只登记一次，
并校验内容摘要、字节数和读取范围一致。烘焙临时内存释放后，同一导入线程根据最终快照构建 Project Assets 索引，
包括来源文件名、相对文件夹、切片标签、编辑资源元数据和依赖关系。它在处理来源和条目之间检查取消请求。已开始的单次文件操作和最终模型排序仍需返回。
导入线程还根据最终输出生成按 AssetId 排序的来源索引。Ready 同时持有输出与索引，工作区在切换时一起接管。
导入线程在交付前核对烘焙模式、单元统计、逐项来源路径、输出 ID 和类型，以及选中文件与副本的归属。
校验通过后从本次请求取出配套的 Catalog 根和状态文件路径，重新烘焙使用新阶段，干净复用使用原基线。
校验失败时，导入线程先释放无效结果并回滚本批副本，再通知工作区。工作区轮询只接收已校验的候选或错误，取消仍优先于接收结果。
`CleanReuse` 沿用现有资源列表，但来源单元顺序可能改变，因此仍在后台生成匹配的来源索引，复核成功后一起接管。
owner thread 在下一安全帧携带当前 Sprite/Mesh/Shader participant 调用
`reloadPreparedCatalog()`。主线程核对新来源包、可选编辑包和状态文件的身份、大小和修改时间，避免重复解码包内容。
对本批直接选中的 Source 原文件（含自动扫描新增项），编辑器在预检时记录文件身份、大小和修改时间。后台处理结束和 Ready 提交前，
原文件与本批新建或复用的外部媒体项目副本一起复核。发现文件被删除、替换或修改时放弃本批候选，保留已有 Catalog 和用户文件。
同一规范路径只占一项，Ready 每帧合计最多复核 64 项，`CleanReuse` 也需完成复核。等待期间上次完整复核超过一秒会再检查。
`CleanReuse` 复核期间维持现有 Catalog 的场景预览和缩略图更新。需要切换 Catalog 时，Ready 阶段仍暂停相关预览，等待旧帧释放资源。
如果 AssetSystem 仍有待释放的 GPU 资源，本帧跳过切换准备。资源释放后，再复核本批文件、准备最新的文档标签并检查候选包。
范围限于本批选择的文件，未重新选中的既有单元及其间接依赖仍由导入管线和 Source 监看处理。分帧复核不锁定文件。
有未保存的 Catalog 文档时，保留待切换的候选并提示用户取消导入后保存，或放弃修改继续。每次尝试切换时，工作区在候选索引上应用最新的搜索、类型筛选和 AssetId 选择。
恢复 Catalog 视图、在 Project Assets 中定位被筛选隐藏的资源或重置筛选时，类型筛选和搜索合并更新，可见索引最多重建一次。
搜索和筛选均未变化时沿用当前可见索引。
`CatalogReloadBusy` 重试复用同一索引，即使用户改变筛选或选择，也无需重新解析来源路径或构造条目。筛选隐藏选中项时保留逻辑选择，所选资源已被移除时优先选择首个可见项。
按 AssetId 定位或恢复选择时，在按 AssetId 排序的可见索引中二分查找。恢复被筛选隐藏的资源时，再查完整索引确认资源仍在 Catalog 中。
其他提交前错误走失败恢复或向上传递。新来源阶段在 Ready 前已包含同级
`import-state.tmeta`，其 revision 和输出只绑定来源包。导入启动、切换 live Catalog 前和发布前均核对既有来源与编辑指针。
需要保留编辑差异时，在私有新来源阶段写入 `authoring-catalog.path`。live Catalog 切换成功后，后台任务在项目锁内复核两份旧指针、事务归属和候选文件，再原子替换
`.tina/cache/source-import/active-catalog.path`，一次选择新来源及其可选编辑快照，再确认重命名、ingress 和完整 intended set。
保存期间显示 `Saving`。工作区逐帧轮询，保持场景预览，禁止取消和重复提交。若后台任务启动时距上次完整复核已有一秒，先重新检查外部媒体的项目副本。
任务无法启动时同步执行同一次保存。干净复用无须写入指针。
文档或预览的可恢复错误独立重试。Browser 按 Catalog 条目索引关联来源和编辑元数据，每个有输出的来源单元最多解析一次物理路径。
切换后，工作区把旧资源列表和来源映射移出当前项目，发布成功后再移出旧单元和重试请求。
任一旧列表达到 128 项时，工作区尝试在后台统一释放这批独立数据。每个工作区最多有一个回收任务，任务仍忙或启动失败时就地释放。
干净复用保留现有资源列表。提交时的进程内存采样可能包含待释放数据，退出会等待回收完成。

指针发布成功或干净复用通过复核后，工作区先确认项目副本并接管来源单元，再将仍持锁的文件事务交给一个后台任务。
此时显示 `Finishing`，场景可继续预览，发布后的取消请求已无效。再次导入、保存资源和切换项目需等工作区收回事务并释放项目锁，完成计数也在此时增加。
后台核对归属、清理日志和凭据。只有新阶段已发布且事务收尾成功，才复查新指针和旧编辑指针，尝试删除旧阶段的已知产物。
指针不符、目录归属不明或旧阶段仍有归属记录时保留原文件。固定 Cooked 目录始终保留。干净复用只回收本批未使用的候选。
任务启动失败时同步收尾。退出会等待已有任务，退出补写成功后直接同步收尾。事务收尾失败时提示重开恢复，保留已发布的资源和改名结果。

磁盘提交失败时 Project Assets 显示 `Unsaved`，状态栏显示 `Catalog: live, unsaved`。Ready 保留本批文件和回滚事务，
自动重试间隔为一秒。Retry 可立即发起重试，Open Output 可查错误。重试在后台完整复查副本、旧指针和候选，复用 live Catalog，无需重新复制、cook 或 reload。
切换 live Catalog 后再修改项目原文件属于下一次导入，不会阻塞本次落盘。兼作外部媒体复用目标的文件仍按副本复查。
退出时先等待正在进行的保存。成功时直接收尾，落盘失败时完整复查副本并再尝试一次。若仍失败，保留旧阶段，释放 live 快照后尝试回收未发布阶段，退出报告失败。
有限帧运行达到帧数且已累计两次发布失败时，若仍在等待落盘，直接进入上述退出流程，避免一直等待 Ready 结束。

导入运行中点击 Cancel 后，当前帧发出停止请求并显示 `Cancelling`。主线程在后续帧检查后台任务是否结束，期间可以继续查看原场景。
导入独立 PNG/JPEG 时，后台可在解压、逐行解码和像素转换期间停止。生成 mip 时在每个像素行前检查取消。
BC3 预留最终产物空间，用最多 16 KiB 的临时块逐批写入，在每批前和编码完成时检查取消。已经开始的内存分配或当前批次仍需完成，取消后丢弃未发布的结果。
自动切片会在生成每个 Sprite 及登记导入输出前检查取消。取消后不会发布部分切片，已完整生成的纹理派生缓存可供重试复用。
长音频自动选择流式存储、显式导入流式音频和 recipe 引用的流式文件，均可在 Opus 转码和回读校验期间分块停止。已经开始的文件操作、解码器打开和单次编解码调用仍需返回。
等待时保留项目锁、候选阶段和文件改名，禁用再次取消、导入、项目切换与 Play。
后台结束后丢弃本批结果，包括请求取消前刚完成但还未取走的结果。等待提交的 Ready 候选也可取消。两条路径都在后台先清理副本，再回滚事务，期间仍显示 Cancelling。
如果系统无法启动清理任务，后续轮询会在导入线程结束后同步完成回滚。取消不计作导入失败。回滚遇到文件冲突时保留日志和锁，每秒重试一次。
一旦切换 live Catalog，后续只允许重试落盘。退出时等待导入和清理任务结束，再释放事务持有的文件和锁。

Prefab2D、导航烘焙和原图切分生成的 Tileset 写入 `.tina/cache/authoring/stages/<stage>/catalog`。固定 Catalog 的编辑指针是
`.tina/cache/authoring/active-catalog.path`。已有来源阶段时只读取该阶段 `catalog` 同级的 `authoring-catalog.path`，
该布局没有全局编辑指针回退。指针内容为最多 4096 字节的绝对 UTF-8 路径。
重导入按 AssetId 比较上一份来源、上一份编辑快照与新来源。后台保留新增或实际替换的 Prefab2D、NavigationGrid2D，以及编辑器新增的、仅依赖一张必需纹理的 Tileset。
切分不会覆盖来源自带的 Tileset。只有依赖的纹理发生变化时才额外核对新旧纹理的像素尺寸，同一批中共用这张纹理的多份切分只核对一次。
新来源已经产出相同对象时直接使用来源版本。两边对同一 ID 产生不同结果、来源删除已编辑对象或破坏其依赖时，导入失败并保留原快照。
`CleanReuse` 沿用当前来源和编辑快照。直接发布编辑资源时，编辑指针先写入再切换 live 快照，切换失败时仅在指针仍指向本次阶段时回滚。
无法确认回滚时保留阶段供重开核查。

来源导入、直接发布 Prefab2D、导航或 Tileset、临时项目另存和恢复共用来源项目的 `.tina/cache/source-import/import.lock`。
进程退出后系统释放锁，锁文件可保留。启动或打开项目时，先校验两份指针、目录归属、来源状态、Catalog revision 和输出绑定。
发现 `pending-import` 后，在锁内重新核对有效指针以及来源和可选编辑候选中的 `pending-owner`。记录不一致或归属缺失时停止恢复，保留现场。
指针仍选中旧阶段时，恢复改名并清理候选的已知产物。指针已选中新阶段时保留新快照。先移除项目日志，再释放阶段归属记录，
让恢复过程可在再次中断后重入。强制结束后，已完整移入 Source 的副本保留，后续导入可按内容复用。该流程针对进程中断，未提供断电持久性保证。
`sourceImportRecoveries` 统计成功恢复，`sourceImportCleanupFailures` 统计完成导入后事务收尾失败。退出时用 `sourceImportRollbackFailed` 和
`sourceRenameRollbackFailed` 标记未完成的回滚及其是否涉及改名。有限帧自动导入保留 parser/path/cooker 的首错。

### 自动导入、切片和发布

首次打开项目时，可以直接选择含有 `Source/` 的父目录。没有 `.tina/` 记录且 `Catalog/` 缺失或为空时，编辑器自动初始化本机平台的基础包。
打开项目、最近项目和 `--project-root` 共用这条流程。已有文件不会被初始化流程覆盖。存在编辑记录的项目沿用原有快照与恢复检查。
常见的默认纹理设置由已绑定清单的导入元数据直接恢复，只有自定义采样设置与切片等情况需要额外读取纹理内容。

交互模式下 File → Auto Import Source 默认勾选。把原文件放入项目的 Source，编辑器在后台按约 1.1 秒间隔检查文件身份、大小与修改时间。
连续两次观察稳定后合并为一批导入。自动发现和手动补扫都跳过点号开头的文件和目录，已登记的原文件和间接依赖仍会按路径检查。
发现未登记文件时，扫描只用原生路径的扩展名判断格式。不支持的文件直接跳过，无需转换完整路径或构造导入错误。
检查时跳过符号链接、Windows 重解析点及其下的文件。Play、未保存的资源文档和项目操作会推迟处理。
等待后台扫描或下次检查期间，编辑器不会为扫描反复比较文档的保存快照。扫描需要推进时仍会先检查未保存的资源文档。
如果文件在枚举后、读取状态或 Windows 文件属性时被移走，后台丢弃本次不完整的观察，并按原扫描间隔重试。
待导入列表和当前资源不变。扫描遇到权限等读取错误时，反馈会显示可取得的文件或目录路径和系统错误码。
如果系统未指出具体条目，目录扫描错误会显示 Source 根路径。重复报错按完整反馈去重。
扫描报错后，连续两次稳定观察会确认恢复，即使文件没有变化。状态栏仍在显示该扫描警告时会提示恢复，原警告保留在 Output 历史中。
如果手动导入在扫描期间提交，编辑器会按新导入清单重新扫描。已经登记的图片不再列为新增，其余新文件仍会自动导入。
只有工作区收到与当前清单匹配的结果，才会更新目录快照。暂停自动导入时发起的手动补扫也会等到当前清单完成扫描。
手动补扫会接管尚未交付的自动扫描，保留待处理文件，并以两次新的稳定检查合并为一批。已经开始的导入照常完成。
手动补扫进行中重复点击会合并到同一次补扫，并保留两次检查之间的等待间隔。收到扫描报错后，可再次点击立即重试。
手动重试会显示本次遇到的扫描错误，即使与上次相同。随后后台重复遇到相同错误时仍会去重。
暂停自动导入时，界面无需等待后台扫描结束。尚未交付的自动扫描结果会被跳过，已发现的待导入文件会保留。
恢复后需重新通过两次稳定检查，暂停期间仍可手动补扫。
丢失输入时保留现有资源和引用，提示缺失文件相对于 Source 的完整路径，包括模型包内的依赖。
目录快照未变化时，后台只继续观察，不重复生成缺失结果。手动补扫仍会重新报告。恢复文件或移除所属导入项后继续。
等待恢复期间发现的新文件会留待下一批。编辑器关闭期间放入的旧时间戳文件可用 File → Scan Source Folder 主动补扫，
此操作也会发现此前只从导入列表移除、仍留在 Source 中的文件。有限帧自动化按启动参数选择输入。
自动批次失败后保持当前资源，修复源文件时会重试同批未入库的文件。移走出错的新文件后会重新检查其余变更。手动导入失败时暂停监看，保留原有重试请求。
普通导入的新音频按声道数和帧数选择存储。解码后超过 16 MiB 或长度未知时转成流式 Opus，短音效保留 PCM。
重新选择已有音频保留原存储设置。命令行的 --import-audio 和 --import-audio-stream 仍明确指定各自的存储模式。

选中原图后在 Inspector 中调整过滤、寻址、颜色空间、压缩和 mip。新图片使用 Auto，桌面项目中两边至少 64 像素且总面积至少 65536 像素的
sRGB 线性过滤单图采用 BC3，其他图保持 RGBA8。压缩按钮按 Auto → RGBA8 → BC1 → BC3 → Auto 循环。
BC1 和 BC3 都是有损压缩，像素图集建议选择 RGBA8。BC1 要求原图全部像素的 alpha 为 255，每个 4 × 4 块为 8 字节。
透明或半透明原图应用 BC1 时会报错，旧 Catalog 和原文件保持不变，可改用 BC3 或 RGBA8 后重新应用。
Inspector 同时显示已导入的实际格式和待应用的压缩设置。项目重开会恢复 BC1、自定义采样和切片设置，Auto 的选择策略保持不变。
输入列数和行数，点击 Apply / Slice 一次应用整组设置。网格必须整除图像，最多 1024 格。多格自动关闭 mip，像素画建议 Point。
每格在 Project Assets 中按 [行,列] 标识，从 1 起算，可拖入 World2D 或用于动画。1 × 1 取消切片。Revert 放弃未应用的调整。
Catalog 提交时先加载场景依赖，包括 Prefab2D 子节点、动画帧与 Tileset 使用的纹理。Project Assets 按 Catalog 顺序先选纹理与图集，再选依赖它们的 Sprite。
每次刷新给可选缩略图分配 128 MiB 的 cooked 文件预算。图集只计一次，场景必需资源免计，CPU 中已加载的可选项仍计入预算。可复用的 GPU 绑定直接保留。
从预览重建后的下一帧起，每帧至多开始一批，最多 16 项、合计 4 MiB。单项超过 4 MiB 时单独处理。某批读取失败后，从后续帧起逐项重试，图集失败时跳过依赖它的 Sprite。
可选缩略图的批量读取与逐项绑定共用每帧 2 毫秒软预算。读取后及各项绑定之间检查耗时，达到预算时将剩余绑定留给下一帧。
续帧先处理已读批次中至少一个仍排队的条目，整批结束后才允许下一次读取。单次批量读取或单张纹理上传无法中途暂停，可能单独超过预算。
等待处理或超出预算的资源显示类型图标，仍可编辑和拖入场景。场景、动画或特效刚引用的资源会立即加载并绑定，队列随后跳过已完成项。
切换 Catalog 时作废旧队列，移除缩略图不会让其他消费者的 CPU 资源句柄失效。
会话报告中的 `previewTextureUploads` 和 `previewTextureMigrationUploads` 分别记录 Sprite 纹理的总上传次数与其中由 Catalog 事务完成的次数，
`previewTextureBindingHits` 记录绑定复用次数，`previewOptionalCookedBytes` 记录最近一次选择占用的预算。
`sourceImportCatalogCommitFrame` 记录最近一次成功导入的 Catalog 提交帧，`sourceImportCatalogCommitTiming` 只统计成功切换快照的调用耗时。
`previewThumbnails` 记录最近一轮队列的入队、就绪、失败及提前按需绑定数（`promoted` 是 `ready` 的子集），以及处理帧数和最大批量。
`budgetMilliseconds` 是每帧软预算。`yieldsBeforeBind` 与 `yieldsDuringBind` 分别统计首项绑定前和同批绑定途中因达到预算而暂停的次数。
`frameTiming` 仅统计每帧推进缩略图队列的耗时。`loadTiming` 按批统计读取，`bindTiming` 按发生绑定的帧统计绑定总耗时，
`bindItemTiming` 按单项统计绑定（含纹理上传），`slowestBindBytes` 为绑定最慢项的 cooked 文件字节数。
各阶段用单调时钟统计 CPU 侧耗时，单位为毫秒。有限帧运行结束时队列可能尚未完成，可比较 `ready + failed` 与 `queued`。
在显卡驱动或交换链初始化失败的机器上，可给编辑器进程设置环境变量 TINA_EDITOR_RENDERER，支持 auto、d3d11、d3d12、opengl、vulkan。
实际可用后端取决于驱动和构建选项。未设置时保持引擎默认选择。MSVC 只对 Workspace 和应用入口预编译私有工作区头。

File → Publish Saved Catalog 校验已保存的资源和编辑快照，在后台原子写入项目 Publish/WindowsX64/catalog.pck 或 Publish/LinuxX64/catalog.pck。
发布使用当前项目的目标平台，内容仅含运行时清单和资源对象。独立场景文件、可执行程序、Source 与编辑器状态均不在这个包内。
发布与导入、资源保存共用项目锁。发布取得锁后核对已保存的版本，直到写入完成才释放锁。项目忙时请在当前操作完成后重试。
如果其他编辑器已切换快照，重新打开项目确认版本后再发布。版本不一致、校验失败或写入失败时，已有发布包保持原样。

GLFW 文件释放时按已提交布局确定落点。拖入 Project Assets、3D 视口或一次拖入多个文件时只导入资源。
在可编辑的 World2D 视口放下一张图片，会记下放下时的世界坐标。后台导入提交后，若该源只产生一个 Texture2D，
且项目、文档和场景修订仍匹配，编辑器会在原位置创建并选中 Sprite2D。导入期间平移、缩放视口不影响该位置。
撤销创建节点会保留已导入资源。导入失败、取消或目标已变化时不会创建节点。重试只完成资源导入，Catalog 写入失败后的自动重试也不会创建节点。
队列最多 32 批，每批最多 4096 条路径，每条最多 4096 字节，排队路径的 UTF-8 文本累计最多 4 MiB。超限时拒绝整批。
Play、模态窗口或另一批导入期间保留队列。未打开项目或切换中拒绝新拖放，成功切换后取消旧项目的待处理批次。
GLFW 3.4 已通过统一的 `glfwSetDropCallback` ingress 覆盖 Windows
HDROP、X11 XDND 与 Wayland `wl_data_device`；标准 callback 只有最终 release/drop，不提供 drag-enter/drag-over，因此当前不宣称真正
的系统拖动 hover 高亮。Editor 私有 DropOverlay 仅在 release 后显示 accepted/processing/committed/rejected/failed 状态，并自动复用
Source Import phase 与 Catalog commit 结果。失败 Retry 保存完整 intended units 和原始外部 path batch。Running Cancel 由工作区发出停止请求，后续帧轮询完成状态。
Ready 且尚未切换 live Catalog 时也可取消。两种取消均清理候选阶段、drop intent、retry snapshot 和未提交资源历史，保留旧 Catalog/selection。
Linux X11/Wayland 构建、运行和产品拖放证据，以及 Explorer 人工拖放证据，尚未完成。
Catalog commit 后重建 preview binding 时，Editor 先退休旧 Sprite/Mesh registry；首次释放失败会 drain
`IRenderDevice` 与 `AssetSystem` 的 GPU retirement 并重试一次。若 registry 仍处于 engaged 状态，下一次 prepare 返回
`CatalogReloadBusy`，不会用 `optional::emplace` 覆盖仍持有 live binding 的 registry 而触发析构期 `std::terminate`。
Windows 使用系统原生 dialog；Linux 私有 adapter 以 `zenity` 为首选、`kdialog` 为缺失回退，覆盖 open/save/folder 且不经过
shell。Windows COM guard 只在 `CoInitializeEx()` 返回 `S_OK` 时调用一次
`CoUninitialize()`。`EditorProjectWorkspace` 的 canonical generic UTF-8 路径在进入 Windows Shell 前通过
`std::filesystem::path::make_preferred()` 转为原生分隔符，避免第二次 Import Files 将 `C:/.../Source` 交给
`SHCreateItemFromParsingName()` 后得到 `E_INVALIDARG`。连续两次真实系统 dialog 仍属于人工产品证据。Linux 定向编译和真实 helper 产品门禁仍是平台证据，但不是 Editor 完成度的唯一剩余项；视口导航、gizmo、
场景操作与可视化门禁必须分别按当前源码状态记录。

## Editor application layout

```text
Command bar (File/Edit/View/Help; project lifecycle only under File; centered 2D-3D workspace/undo-redo-save-save-as/play-pause-step-stop)
Conditional document tab strip (external scene/Catalog tabs/close; hidden when empty)
Workspace
  Left dock
    Hierarchy (filter/add/duplicate/delete/focus/virtual dynamic TreeView)
    Project Assets (Search + All/2D/3D/Media/compact Grid-List/import/refresh/collapsed-empty imports)
    Source Imports (default-collapsed Kind | Source | Status virtual DataGrid/remove; toggle in header)
  Active 2D/3D viewport (one Scene-TileMap/transform/snap/marquee/tile/frame/view toolbar + preview canvas)
  Inspector dock (scrollable identity/transform/node properties/hierarchy/TileMap/document/36px dependency list)
Collapsible bottom panel (Animation timeline, structured Output, or Undo History; closed by default)
Status bar (schema/entities/revision/preview/selection)
Dirty-close modal (save/save-as/discard/cancel)
Snackbar host (feedback/optional undo/polite live region)
Root floating Layout Debugger overlay (authored last so no chrome paints over it; hidden by default)
```

这层属于 `Tina::EditorApp` 组合根，`Tina::Editor` 公共头仍不依赖 UI、Runtime、Scene 或 backend。布局与 GPU smoke 的
结构化输出报告 `editorLayoutRegions=9`、`viewportLayoutReady=true`、`inspectorScrollConfigured=true`、
`renderExtractions`、2D `gpuViewportSprites=14`（2 World Sprite + 12 Tile sprites）或 3D
`gpuViewportMeshes=3`、`gpuViewportReady=true`，以及 committed logical rect 和 normalized viewport。正式视口不再使用
`600x360` preview 上限或在画布中放置 Scene/Entity/Cook 测试说明；中央 GPU 区域随 workspace 剩余空间伸展。
实际运行两帧及以上时，`gpuViewportDocumentRevision` 还必须与最终 canonical document revision 一致。
字段事务由 `inspectorTransactions`、
`inspectorRejectedTransactions` 和当前动态 stable ID 对应的有限、正 scale 完整 TRS 取证；gizmo 由
begin/preview/commit/cancel/reject counter 与有限且非 identity 的最终 delta 取证。Hierarchy 自动目标只记录运行时解析出的
stable ID，并要求最终 key 与该 stable ID 一致、logical index 位于动态 item count 内。
文件保存另由 active document 字段与 `world2D/3DDocumentPathConfigured`、`world2D/3DDocumentLoaded`、
`world2D/3DDocumentDirty`、`world2D/3DSavedSnapshotBytes` 和落盘 bytes 取证。
Catalog 接线由 `catalogReady`、`projectCatalogConfigured` / `testFixtureCatalog`、entry/load/GPU/binding/unresolved
计数以及 `catalogResolved2DSprites` / `catalogResolved3DMeshes` 取证。TileMap 另报告 document revision、layer/chunk/
non-empty cell、root+chunk cook artifact/bytes、emitted sprite、edit/undo/redo，以及
`tileMapGameplayGenerations/SpawnRecords/Bytes/SourceRevision`，Navigation bake 另报告 bake/source revision、payload bytes、
ready/dirty/published 与 Catalog reload；Animation 另报告 document revision、frame/cook bytes、preview frame、
edit/undo/redo、event marker 增删改与 playback transition。Project Browser/tabs 另报告
`projectAssetBrowserReady`、`projectAssetVisibleItems`、`projectAssetOpenCount`、`documentTabsReady`、`documentTabCount` 与
`documentTabSwitches`；自动 smoke 从 4 个 pinned tab 打开一个额外 current-schema Animation asset，再恢复 pinned
Animation 与初始 workspace，最终 tab/open/load/swap/binding-refresh 固定为 `5/1/1/2/2`。门禁不绑定内部 command/action
枚举的固定数量；
source-import 自动化另报告 project root、intended unit count、start/complete/failure/busy-retry、unit/object 统计、Running/Ready
与 state-committed 状态。

## 2D/3D viewport navigation, grid and zoom

`Tina::Editor::EditorViewportNavigation` 同时拥有独立的 2D center/zoom 与 3D target/yaw/pitch/distance 状态，并提供
`set2DView()`、`set3DView()` 与 3D Perspective/Top/Bottom/Front/Back/Left/Right preset 的原子直接发布。
最多 64 条输入组成一次原子 batch：任一输入非法时两套 camera state 与 revision 都不变，有实际变化的 batch 只推进一次
revision。EditorApp 已把中键拖动接到 2D/3D pan、3D 右键拖动接到 orbit、滚轮接到 2D pointer-anchored zoom 或 3D
dolly；Focus 与 Frame All 根据当前动态选择或全部 preview 内容重建 navigation state。2D 与 3D workspace 分别持有 camera
session，切换 workspace 或重建 preview 后恢复各自最近视角；Frame All reference 与用户 session 分离，不会在 preview rebuild
时覆盖已初始化 session。View 菜单 `Camera Preview`（默认开）在 World2D 选中 `Camera2D` 时把 editor 相机对准该节点的
位置与 view height，角落 badge 标明 `Looking through Camera2D`；这不是第二路 GPU 视口——Runtime 每帧仍只有一台
active Camera2D。离开该选择或关闭开关后恢复进入前的 pan/zoom。3D view selector 按 Perspective → Top → Front → Right → Back → Left → Bottom 循环，orbit 后清除
preset 并显示 `View: Custom`。状态再统一驱动 Camera、projection、grid、TileMap picking/culling、marquee candidate projection
与 transform gizmo，不存在只移动装饰网格的旁路。3D 相机的 vertical FOV 只有一处定义
（`ViewportPerspectiveFovDegrees`），因为拾取射线必须与画面同源——第二份副本一旦漂移，拾取会稳定偏一点点
而外观完全正常。

**单击拾取与框选是两种语义，各用各的候选集。** 单击在 3D 走世界空间 ray（最近命中优先），因此重叠物体命中
的是**更靠前**的那个；框选保持屏幕矩形，因为用户拖一个矩形时期望框住"看起来在框里"的东西。2D 单击继续用
屏幕包围盒——正交投影下屏幕包围盒是世界包围盒的线性映射，没有深度歧义可解。preselection 高亮框仍由屏幕
矩形候选驱动：拾取决定**选谁**，高亮框决定**画在哪**。

`Tina::Editor::EditorViewportGrid` 是 backend-neutral、固定 `160` segment 容量的正式 Editor 模块。输入只包含 projection、
committed logical extent、25%-400% zoom、相机中心和 world spacing；成功 publication 输出归一化且限制在 `[0,1]` 的
projected segment、revision 与 minor/major/axis 计数。配置未变化时不发布新 revision，也不产生 retained layout
mutation；非法配置或容量失败保留上一份 publication。公共头不依赖 UI、Scene、Render 或 backend。

- 2D 使用 Camera2D 中心、视口 aspect 与 `FixedWorldHeight2D` 生成 1 m orthographic grid；低像素密度时按
  `1/2/5 x 10^n` 自适应隐藏过密 minor line，X/Y axis 独立着色。
- 3D 使用真实 camera yaw/pitch/distance/FOV 投影并裁剪 XZ perspective ground grid；2D/3D grid 的每个
  projected segment 都直接发布为一个 `UIBoxPaint::Line`，X/Y/Z axis 独立着色。Line committed paint 保留
  logical 端点和线宽，Render bridge 对线宽法向四角分别应用 framebuffer X/Y scale，以 exact 四顶点支持
  anisotropic 投影；integer envelope 只用于裁剪和剔除。
- transform gizmo 的轴线和平面边界使用同一 Line 原语；rotation ring 使用单个向内描边的
  `UIBoxPaint::Ellipse`，不再拆成弦段。Ellipse 的填充/向内描边由 coverage shader 完成。
- 原有 axis-aligned 多段近似及其 12K node、32K paint、16K DisplayList 预算代码已经删除。固定160个 grid
  segment 与256个 gizmo overlay 槽均使用单节点 Line/Ellipse，Editor 保持默认的 4096 个 UI 节点。
  编辑器为绘制快照单独预留 16128 项，覆盖工作区和最多 64 行 Output 文字及行背景。
  overlay 继续使用 `PointerHitPolicy::Ignore`，effective clip 仍是 axis-aligned scissor，几何命中继续由
  gizmo backend 负责。Editor 不再为整个 backbuffer 打开 8× MSAA，跨 GPU UI-003 golden 仍由 backlog
  `RENDER-LINES-001` 跟踪。
- Layout Debugger 把 Editor 的 UI DisplayList 上限设为 49152。每条 overlay 边框可能被面板排除区切成两段，
  因此该上限覆盖 `4096 节点 × 4 边框 × 2` 加选择态 overlay 与文本余量。加上估计的 1024 条场景提交，
  `EngineConfig::renderDrawCallCapacity` 的启动预留量为 50176。UI 与场景使用同一份后端提交容量。
- grid、transform gizmo 与 marquee overlay node 在 root 创建期一次性预分配，未使用槽为 `Collapsed`，并保持
  `UIPointerHitPolicy::Ignore`；它们的命中仍由 `viewportPreviewLayer_` 统一路由给 navigation、transform gizmo、
  marquee 与 TileMap brush。
- viewport 右上角使用 Tina orientation control：2D 是无底盘的 58 logical px 紧凑 X/Y 罗盘，按引擎世界坐标
  显示 `+X` 向右、`+Y` 向上并隐藏 Z；3D 是 82 logical px 的分层球形 View Gizmo，以内层球面、高光、经纬线和
  外轮廓建立空间感，并将世界 X/Y/Z 轴按真实 Camera3D rotation 正交投影。红/绿/蓝轴色保持不变，背向相机的轴
  降低不透明度。整个控件建立独立 Pointer barrier，空白区域不会穿透到 viewport；3D 的正 X/Y/Z
  端点复用标准 Button 激活路径，分别切换 `Right` / `Top` / `Front` 视图，回调只排队 intent 并在合法
  `updateUI()` 阶段应用 preset。2D 坐标盘保持方向反馈，点击端点不改变固定 Orthographic 视角。
- 画布滚轮直接进入 2D pointer-anchored zoom 或 3D dolly。场景视图在画布下方显示 `viewportZoomPercent`。
  2D projection、TileMap visibility query、pointer-to-cell、gizmo delta
  和 grid 使用同一 world extent；3D 同步调整 perspective FOV，避免只缩放网格而场景内容不变。

产品结果必须报告 `viewportGridRevision/Segments/MinorLines/MajorLines/AxisLines`、`viewportZoomPercent`、
`viewportGridReady` 与 `viewportGrid2DObserved/viewportGrid3DObserved`。自动 smoke 必须实际发布过两种 projection；
默认交互模式或未带 `--auto-demo` 的有限帧运行只要求当前 workspace 对应的 projection。

## 文件加载与原子保存

`loadWorld2DAuthoringDocument(utf8Path, document)` 先以当前 schema 最大 entity wire size 加配置 gameplay byte budget 为上限完整读取文件，再调用
`loadSnapshot()`；成功 canonicalize 并清空旧 history，read/旧 schema/截断/wire 数量或 gameplay/history byte budget
失败均保留原 document 与 history。Shell 不把“文件存在但加载失败”当作新文件继续运行，避免退出时覆盖坏文件或
更高版本资产。

`saveWorld2DAuthoringDocument(utf8Path, document)` 只读取 document 已发布的 `snapshotBytes()`，通过 Core
`writeFile()` 在目标同目录写完整临时文件，再用 OS 原子 replace 发布；缺失父目录会创建。Windows 使用
`MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`，其他平台使用同目录 rename。replace 失败时删除临时
文件但不先删除旧目标，document、revision 与 undo/redo 也完全不变。

`loadWorld3DAuthoringDocument()` / `saveWorld3DAuthoringDocument()` 对 Prefab v5 提供相同契约：读取上限由
当前 schema 的 `PrefabWire::MaxNodes` 和 wire record size 计算，成功加载建立 clean baseline，保存只发布 `payloadBytes()`，不生成
Editor 私有格式。2D 与 3D 文件失败都不会改写 active document 或既有目标。

`saveSpriteAnimationAuthoringDocument(path, document, platform)` 直接写 `cookPreview(platform)` 的唯一 current-schema
Cooked artifact，并以 sibling atomic replace 发布。`saveTileMapAuthoringDocument(root, document, platform)` 使用每个
artifact 的 canonical relative path，先逐个原子发布全部 TileMapChunk，再最后发布 TileMap root 作为 commit marker；
返回 artifact/byte count。二者都自动创建父目录，不生成 manifest、source metadata 或 Editor 私有格式。

Shell 在真正写入前先准备 saved baseline 与目标 path，避免“文件已保存但 UI 因随后分配失败仍报成功”的半状态。
World/Animation baseline 比较 identity + primary payload；TileMap baseline 还比较 root identity、全部 chunk identity 与
payload。保存成功后以 canonical bytes 与 saved baseline 的完整相等比较判断 dirty；因此保存后编辑再 Undo 回 saved bytes 会恢复 `Saved`，
而不是仅按单调 revision 误报 `Modified`。Save 是 Editor command，不是 authoring revision，也不触发多余的
`Scene::World` preview instantiate。

2D/3D session 在启动时独立 open；任一路径 NotFound 只让对应 document 保持默认内容和空 baseline，另一 session
不受影响。模式切换只改变 active view，目标 session 的 path、loaded、baseline、dirty 与 history 均保持原值；自动
smoke 在编辑和可选 Save 后执行一次 2D↔3D round-trip，并回到初始 workspace。

## 模块边界与数据流

```text
Inspector / gizmo / tile brush / animation timeline / importer intent
  -> World2DAuthoringDocument / World3DAuthoringDocument / TileMapAuthoringDocument
     / SpriteAnimationAuthoringDocument candidate
  -> AssetFormat current-schema validate + canonical write
  -> bounded revision publication
  -> World2D/Prefab bytes, TileMap root + non-empty chunk bytes, or SpriteAnimationClip payload/dependencies
  -> AssetId + validated Catalog / AssetSystem
  -> Sprite2D/Tileset / Mesh3D binding registry
  -> World2D instantiate / TileMapInstance / SpriteAnimator2D / Prefab-to-World3D preview
  -> packet-local FrameResourceRef extraction
  -> active document save -> Core atomic sibling replace
```

TileMap gameplay 路径不把游戏组件引入 Editor：

```text
TileMap visible object layer
  -> bounded owning TileMapGameplaySpawnPlan
  -> game-owned archetype table + encoder
  -> one World2DAuthoringDocument::replace(schema/version/gameplay bytes)
```

- `Editor` 依赖 `Core` 与 `AssetFormat`，不依赖 UI、Runtime、Scene 或 backend；
- `Editor` 是工具侧已安装 target，但不由 `Tina::GameSDK` 聚合链接；
- 持久化身份仍只有 stable entity/parent ID 与 `AssetId`，没有 Runtime `EntityId`、generation、Handle、Lease 或 GPU
  identity；
- `snapshotBytes()` / `payloadBytes()` 是唯一 preview/cook 输入，不生成第二份语义相近的 editor wire payload。

## 容量边界

项目 Catalog 在导入、切换、重新打开、刷新和 Prefab2D/TileMap 保存时使用同一组校验上限。每个包允许 4096 个条目和 16384 条依赖，单个条目最多 4096 条依赖。
快照按实际数量分配。下表的 Project Asset 描述符上限独立于项目 Catalog 预算。单独使用 `--catalog` 时沿用该入口自己的预算。
状态栏从当前文档对应的 wire 常量读取版本号，TileMap 同时显示 root 和 chunk 版本。

| 预算 | 默认 | hard limit / 规则 |
| --- | ---: | --- |
| entity wire 数量 | 4096 | `World2DSnapshotWire::MaximumEntities`；无独立 document 数量配置 |
| prefab node wire 数量 | 4096 | `PrefabWire::MaxNodes`；无独立 document 数量配置 |
| gameplay bytes | 4 MiB | `World2DSnapshotWire::MaximumGameplayBytes` |
| TileMap layer / object / chunk | 16 / 128 / 128 | 当前 Editor document 显式配置；schema hard limit 更高 |
| TileMap gameplay spawn record | 128 | 当前 Editor 使用 object capacity；公开 hard limit 为 `TileMapWire::MaxObjectsPerMap` |
| SpriteAnimationClip frame | 256 | 当前 Editor document 显式配置；schema hard limit 为 4096 |
| Project Asset descriptor / dependencies total / per asset | 4096 / 4,000,000 / 4096 | 创建时复制 canonical path 与完整 dependency records 并按 AssetId 排序；超限、重复或图不一致原子失败 |
| Project root UTF-8 path | 4096 bytes | project/source/Catalog 各自上限；Source 与 Catalog 必须是 project 的隔离子目录 |
| EditorApp document tab | 6 | 固定 UI 槽；公共 model 默认 16、hard limit 64 |
| history entries（含 current） | 32 | 2..256 |
| history canonical bytes（含 current） | 16 MiB | 64 bytes..1 GiB |

history vector 在 Create 时一次 reserve 到配置 entry 上限。发布新 revision 前先裁剪 redo，并按 entry/byte budget
淘汰最老 revision；不会通过隐式扩容突破配置。为了让每个成功编辑至少有一步 Undo，current 与 candidate 必须能
同时放入 history byte budget，否则本次编辑失败。
每条 retained revision 可带最多 64 UTF-8 字节的 in-memory 命令标签（`setPendingHistoryLabel` /
`historyLabelAt`），不写入 snapshot/cooked bytes。EditorApp 底部 `History` 页只读列出 active document
的这些条目（序号 + 标签，最新在上）；点击一行只做连续 Undo/Redo 跳到该 cursor。

## 编辑与状态流

- `replace(desc)`：完整 batch transaction，适合多字段 Inspector commit、gizmo drag end 或 importer；
- `loadSnapshot(bytes)`：只接受完整通过当前 parser 的 snapshot，再按当前 writer 规范化并原子建立新 baseline；
  成功清空 undo/redo，旧 schema 或容量失败保留原 document/history；
- `upsertEntity(entity)`：按 stable ID 替换或追加一个 entity，parent 仍必须指向此前 entity；
- `eraseEntitySubtree(id)`：按 topological authoring order 删除目标及全部后代，避免悬空 parent；
- `setGameplay(schema, version, bytes)`：游戏自有 blob 仍要求“空 blob ↔ 零 schema/version、非空 blob ↔ 非零”；
- `World3DAuthoringDocument::replace/loadPayload/upsertNode/eraseNodeSubtree`：在 Prefab v5 上提供相同的
  canonical publication、subtree 删除、容量与失败原子性；
- `EditorSceneOperations`：在两种 scene document 上提供 add、duplicate subtree、delete subtree 与 reparent；新 stable ID
  从当前 document 动态派生，成功状态变更只发布一个 canonical revision，no-op reparent 不发布；
- `TileMapAuthoringDocument::setCells/paintCell`：批量 cell 作为一个 root/chunk revision；重复坐标、越界、错误
  layer kind 或容量失败都不发布；
- `addTileLayer/addObjectLayer/eraseLayer/renameLayer/setLayerVisibility` 与 `upsertObject/eraseObject`：只写当前
  TileMap schema，稳定 layer/object ID 由 writer 全图校验；
- `loadPayloadFamily()`：只接受完整 current-schema root + stable-ID chunk family，并建立 clean baseline；
- `cookPreview()`：输出一个 TileMap cooked artifact 和每个非空 chunk 的 TileMapChunk artifact；
- `TileMapGameplaySpawnPlan::Build()`：从指定 visible object layer 生成按 stable object ID 排序的 owning records；hidden
  object 跳过，unknown/duplicate/capacity failure 不发布；
- `generateTileMapGameplay()`：game-owned encoder 成功后只发布一个 World2D revision，因此整次生成只增加一个 undo entry；
- `EditorViewportNavigation`：2D pan/anchored zoom 与 3D orbit/pan/dolly 共用有界原子输入 batch，direct view/preset 走同一
  revision；EditorApp 为 2D/3D 分别保存 session，并把 Frame All reference 与 session 分账；
- Inspector batch apply：`Mixed` 解析为缺失 optional，遍历完整多选 stable ID 后只调用一次 `replace()`；2D 只写
  Position XY/Rotation Z/Scale XY 且 Rotation Z 强制平面 quaternion，3D 合并未编辑 Euler 分量；no-op 不生成 history entry；
- `EditorTransformGizmo`：Down 固定 workspace/document/selection revision、handle、orientation、selected transformable roots
  与 projected axes，过滤 selected parent 的 child 并建立平均 world pivot；Move 发布 Translate/Rotate/Scale absolute-delta
  Scene preview，并把 world 结果安全反算为 local transform；Up 锁定终态且只调用一次 document `replace()`；Cancel、no-op、
  shear/零 scale 或 baseline 冲突恢复 canonical preview，不生成 history entry；
- `EditorMarqueeSelection::Evaluate()`：以固定容量 stable-ID candidate/current selection 计算 Replace/Add/Toggle 结果与
  added/removed diff；非法 rect、重复/零 stable ID 或 union 超限时原子失败；空结果同步 Hierarchy document root；
- `editorViewportPickRay()` / `pickNearestViewportCandidate()`：**3D 单击拾取**。前者把视口局部逻辑像素转为
  世界 `Math::Ray`（相机看向自身 -Z；Y 轴翻转，因为逻辑 UI 向下增长而相机 up 向上）；后者对固定 64 容量的
  世界包围球候选做 `Math::raycast` 取**最近命中**，距离相等按 stable ID 升序以保证与候选顺序无关。退化相机
  基、零面积视口、越界 FOV 或非有限输入返回 `nullopt` 而不是任意射线；「未命中」用 `optional` 而非 `Result`，
  因为每次点击都可能落空，那不是错误。候选携带包围球**中心**：authored `localBounds` 偏离原点的 mesh
  （glTF 导入的常态）必须在它实际出现的位置可拾取，而不是在 transform 原点；
- `EditorPlaySession`：Play 时按实际 payload 事务复制 current-schema canonical bytes，提供 Playing/Paused、bounded
  fixed-step advance、single-step 与 Stop；空 session 不按容量上限预留，Stop 释放快照，session 不持有或修改
  authoring document；
- `undo()` / `redo()`：只移动已发布 revision cursor，不重新解析、不分配。

相同 canonical bytes 是 no-op，不增加 revision 或裁剪 redo。成功 edit/undo/redo 单调推进 document revision；达到
`u64` 最大值后饱和，不回绕。

## 失败语义

候选在任何 live mutation 前完成 current schema 数量/内容校验、gameplay byte budget、canonical serialization 与
history 可撤销性检查。以下失败均保留 current bytes、revision、undo depth 与 redo depth：

- stable ID 为零/重复、parent 自引用/前向引用/缺失；
- transform/node property payload 非有限、枚举/flag/AssetId/Gameplay identity 非法；
- 输入为旧 schema、非 canonical wire bytes、截断 payload，或 chunk 不属于 root/稳定派生 ID 不匹配；
- entity/node 超出当前 wire 数量范围，或 gameplay 超出配置字节预算；
- current + candidate 超出 history byte budget；
- 分配失败。

Undo/Redo 无对应 revision 时分别返回 `UndoUnavailable` / `RedoUnavailable`，不改变 cursor。

进程级不可恢复故障与普通 document transaction failure 分账。`TinaEditor.exe` 在任何 Editor/Runtime 创建前安装
Core CrashHandler。每个进程先在系统临时目录独占创建 `tina_editor_diagnostics_*` 子目录，再打开其中的
`crash.txt` 并写入 armed marker。并行启动各用自己的文件，进程退出后保留日志供排查。
Windows 在拆分原生命令行前即初始化日志。进入 application 时复用已安装的处理器，避免重新打开并截断日志。
拆分或 UTF-8 转换失败使用 `phase=decode-command-line` 并返回 `2`。转换失败会记录从零开始的参数下标，
Win32 提供错误码时记录 `nativeCode`。诊断不记录参数原文。C++ 参数缓存分配失败返回 `1`。
Editor 使用原生路径追加错误，CrashHandler 接收同一路径的 UTF-8 表示。文件日志初始化失败时，
Editor 在 stderr 输出 `status=warning`，有候选路径时一并输出。`std::terminate`、abort 或 Windows
fatal exception 写 `status=crash`、reason 与 best-effort backtrace（符号解析仅 Windows）；穿过顶层 application boundary 的可表示
`Core::Error` 写 `status=fatal`、domain/code、origin 与完整 context chain。该文件用于回答“窗口为何消失”，不代表
Editor 能从损坏进程恢复；导入/保存等可恢复错误仍应留在 UI feedback/Output 并保持旧 Catalog/document。
Windows 无参数交互启动在命令行处理或 application 返回失败时显示错误弹窗，并显示本进程日志路径或提示无法显示路径。
带参数运行保持非模态。成功和错误 JSON 会通过 `diagnosticLog` 提供预留的日志路径，空字符串表示没有路径。
文件与 stderr 的 Editor 错误 JSON 都包含 `severity`、`domain`、`code`、`message`、结构化 `origin` 和有序的
`context`，有原生错误码时也包含 `nativeCode`。致命错误在文件中为 `status=fatal`，在 stderr 为 `status=error`，
两处均为 `severity=fatal`。Play 动画推进失败后走停止和预览恢复流程，初始错误单独记为
`status=warning`、`severity=recoverable`。若恢复流程也失败，顶层另行记录致命错误。两种输出各自尽力写入。
`phase` 标记错误发生时正在执行的步骤。启动路径依次为 `parse-options`、`resolve-rgba-output`、
`resolve-report-output`、`prepare-catalog`、`load-ui-font`、`create-engine`。正常退出时依次执行 `run-engine`、`destroy-engine`、
`verify-lifecycle` 和 `write-report`。工作区退出和 Play 动画错误分别使用
`workspace-exit`、`play-animation`。顶层捕获到异常时会记录异常发生时的阶段。
JSON 序列化失败且目标仍可写时，尽力保留纯文本的阶段、错误码、消息和来源。
顶层捕获到 C++ 异常时，记录当前阶段并返回 `1`。`std::bad_alloc` 使用 `OutOfMemory`，Windows 参数缓存分配失败
沿用 `decode-command-line`，并与应用异常共享文件和 stderr 的输出路径。标准异常的 `what()` 在可用时写入
`exceptionDetail`。异常处理入口借用消息文本，进入记录流程前不构造拥有字符串或上下文的 `Core::Error`。
日志写入仍取决于进程状态和输出目标是否可用。
进程直接崩溃时不会执行退出弹窗。

## 验收

Editor application 切片使用正式 `tina_editor_desktop` target；只有明确授权自动验收 gate 时才运行
`TinaEditor.exe` 的 2D/3D 产品短 smoke。`tina_sample_2d` / `tina_sample_3d` 不是 Editor 验收入口。纯 `Tina::Editor` document 改动才运行
`tina_editor_tests` 的精确 filter，修改 Runtime UI committed-layout 契约时才补对应 `tina_runtime_ui_tests` filter。

上述 smoke 只属于明确授权的自动验收 gate。用户要求“编译”“给我编译版本”或说明“我手动测试”时，必须只增量
构建 `tina_editor_desktop` 并交付 `TinaEditor.exe`；不得运行 Editor test executable、不得启动 Editor、不得追加
2D/3D smoke。编译、运行和测试是三个独立阶段，不能用“大功能闭环”作为扩大用户授权的理由。

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_editor_tests --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_editor_tests.exe `
  --gtest_filter=EditorPlaySessionTests.*:EditorSceneOperationsTests.*:EditorViewportNavigationTests.*:EditorViewportGridTests.*:EditorTransformGizmoTests.*:EditorMarqueeSelectionTests.*:TileMapGameplaySpawnPlanTests.*:SpriteAnimationAuthoringFileTests.*:TileMapAuthoringFileTests.*:ProjectAssetBrowserTests.*:EditorProjectWorkspaceTests.*:EditorProjectCreationTests.*
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_editor_desktop --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\TinaEditor.exe `
  --frames=70 --frame-delay-ms=0 --workspace=2d --auto-demo
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\TinaEditor.exe `
  --frames=70 --frame-delay-ms=0 --workspace=3d --auto-demo
```

Core 另保留 `WriteFileTests.FailedAtomicReplacePreservesExistingTargetDirectory` 回归。由于它目前位于 monolithic
`tina_tests`，小型 Editor 保存切片不为单个 filter 重编整个 Runtime 测试 executable；下一次大功能统一 Core gate
再执行。当前 Editor file overwrite 用例会真实经过 Windows `MoveFileExW` 覆盖路径。

人工操作直接启动 `TinaEditor.exe`，不传 `--frames` 与 `--auto-demo`，由窗口关闭结束；需要有限帧观察时只传较长的
`--frames=<N>`。两种方式都不会运行自动 authoring 流程，也不会把用户产生的 revision 数量误判为自动 smoke 失败。
要保留成功退出时的完整 JSON，可传 `--report-output=<path>`，例如 `TinaEditor.exe "--report-output=out/Editor reports/session.json"`。
路径支持 UTF-8，缺少的父目录会自动创建。请为报告使用专用文件名，写入成功会原子替换指定文件。
成功 JSON 的 `reportOutput` 和 `rgbaOutput` 字段记录实际使用的绝对路径，未配置的字段为空字符串。
启动时分别检查 `--report-output` 和 `--rgba-output`。两者都必须指向文件，且不能彼此重叠，也不能与崩溃日志、
Editor 设置、命令行指定的场景文件、导入输入或 `--catalog-root` 重叠。使用 `--project-root` 时还保护该项目的
`Source`、`Catalog` 和 `.tina` 目录，以及两个平台的发布包路径。首次发布前也会检查这些路径，发布包旁仍可放置报告等其他文件。
通过界面打开项目、打开最近项目、新建项目或将临时项目另存为时，也会检查本次会话的输出路径。
文档保存、另存为和 Scene Subtree Template 导出也会检查诊断输出、Editor Settings、项目 `Catalog`、`.tina` 与发布包路径，
冲突时不会写入内容。发生项目路径冲突时，操作会停止并在界面显示原因，当前工作区保持原样。
运行时项目检查会分别记录设置和诊断输出的冲突。设置文件冲突只停用本次会话的设置写盘，最近项目仍可在内存中打开、去重和排序。
诊断目标冲突会阻止本次会话发布诊断输出，避免正常退出时覆盖已拒绝项目中的文件。
项目目录检查覆盖 `Source`/`Catalog` 下的导入与资源发布，以及 `.tina` 下的自动保存和 Catalog pointer。
输出路径解析同时比较最终目录项和符号链接解析目标，避免通过链接别名绕过重叠检查。
运行中从文件对话框选入的外部导入输入和 Scene Subtree Template 输入也会逐项检查。发生冲突时操作在事务或读取前拒绝，
且本次进程跳过诊断输出发布，避免退出报告覆盖后来选中的输入文件。
可以把两种输出都放到项目下单独的 `Diagnostics` 目录，各自使用独立文件。
省略该参数时，有可用 stdout 的进程仍输出同样的 JSON。Windows 无 stdout 的普通图形启动正常退出时不生成成功报告。
参数无效返回 `2`。报告序列化、写入或刷新失败返回 `1`，错误沿用 stderr 和上述诊断日志。
成功报告在引擎销毁和生命周期检查完成后发布。自动化应先检查本次退出码，再读取报告，以免把上次保留的文件当成本次结果。
需要分析空 Editor 的 UI 内存时追加 `--profile-ui --frames=<N>`；末尾 JSON 会同时输出 UIContext PMR
创建分类与首末帧增量、dirty/rebuild counters，以及 Catalog/Engine/首帧/末帧/销毁阶段的 Windows Working Set /
Private Bytes。该诊断不修改产品容量；应先根据阶段 delta 定位 owner，再根据 UI PMR 分类决定是否重构稠密
state storage，不能只看单一容量字段判断泄漏。`afterEngineDestroy` 仍只在 `--profile-ui` 模式采样，此时 Editor 自己持有的 Catalog 资源仍在作用域内。
需要隔离 Layout Debugger 拖动热点时使用 `--profile-ui-layout-drag --frames=155 --frame-delay-ms=0`。
该模式固定执行 30 帧 warm-up、120 帧 panel overlay mutation 和 5 帧 cooldown，并在 JSON 的顶层
`frameTiming.layoutDebuggerDrag` / `layoutDebugger` 输出拖动帧耗时、mutation 与实际 commit 后的
Measure/Arrange/Hit/Paint 工作量。它是 CPU workload 诊断入口，不替代真实鼠标交互、Tracy capture 或
GPU/present 测量。

开启 `--profile-ui` 后，`frameTiming.overall`、`frameTiming.layoutDebuggerDrag` 和
`sourceImportProfile.frameTiming` 下的 overall/before/during/after 都按 Runtime 的真实帧间隔计算平均值、峰值和 FPS。
`clampedFrames` 统计模拟时钟截掉部分真实时间的帧数。暂停或调整游戏时间倍率不会改变这些读数的计算方式。
`worstFrame` 给出最长间隔所对应的上一帧编号和工作区各回调的耗时。导入、源文件监视和主动延时均包含在
`updateFrameMilliseconds` 中。`updateUiMilliseconds` 只计编辑器回调，UI 提交及平台事件处理等仍占用帧间隔。
`render` 只列同帧的提交、呈现、上传调用记录，时间可能重叠。跳过呈现或设备无读数时该字段为 null。
首次采样或跨帧断档没有对应的工作区记录时，保留间隔，`worstFrame` 为 null。退出后不补算最后一次更新的间隔。

`--profile-ui` 也会记录交互式 source import 的 before/worker/commit/peak 内存快照、cooked payload、临时 pool
峰值和释放后字节、AssetStore resident CPU payload，以及导入前/中/后的 FPS/帧耗时。图片只导入到 Project Assets
而尚未被场景引用时，完整 Texture2D payload 不属于 resident 数据；worker 和 Catalog validation 的完整文件缓冲
必须在对应阶段结束时释放。
普通无项目启动不会提供任何测试资源；真实资源验收可直接点击 Project Assets 标题栏的小 `+` 选择项目外
PNG/JPEG 与 WAV/FLAC/MP3/Ogg Vorbis/Opus（可一次选择几十张），确认 dialog 关闭后 Editor 仍可响应，状态依次显示 Preparing/Copying/Cooking/Committing，
文件自动进入临时 Project 的 `Source/Imported`，每张图片默认产生 Texture2D。把该 Texture2D AssetId 直接用于
Sprite2D Node 后可进入 2D 预览。关闭后再次打开 `Import Files...`，确认第二次系统 dialog 仍能解析初始目录。
随后点击 `Save` 或 `Save As`，选择空目录并确认资源迁移、重新 cook 和临时目录清理。
已有永久项目也可通过同一 `+` 直接导入。glTF/GLB 的完整
主文件与相对依赖仍先放入项目 `Source/` 再选择，导入后应产生 Mesh/Material/Prefab
并用于 3D 预览；任一路径都不得回退到 auto-demo fixture。

document 与 EditorApp 接线切片关闭需要：canonical preview 与 AssetFormat writer bytes 完全一致；GPU viewport 的 Camera、
resolved transforms 与 revision 来自同一 preview World/binding，committed UI rect 正确归一化且不保存 snapshot borrow；非法 edit 原子失败；
subtree 删除；bounded undo/redo、branch replacement 与 history byte failure；旧 schema 拒绝；Editor 2D/3D 公共头
isolation 编译通过；已有文件加载为 clean baseline、加载失败不改变 current/history；文件保存 exact canonical bytes、
覆盖失败不删除旧目标；TinaEditor 在显式 `--auto-demo` 下自动完成 Move → Apply Transform → 当前 workspace navigation
→ Translate Gizmo → Marquee Replace/Add → 多目标 Rotate/Scale Gizmo → Marquee Toggle → Undo/Redo
→ Add/Duplicate/To Root/Reparent/Delete/Delete → Play/Pause/Step/Resume/Stop → Generate Gameplay（2D）→ Save
→ other workspace navigation → Animation Next/Mode/Undo/Redo/Cook → Open Selected Asset → World2D PointLight2D
Color Picker 可见帧 → initial workspace 最终选择。
自动目标、marquee probe、gizmo handle 与 Reparent parent 都从当前 preview/hierarchy 动态解析 stable ID 和投影几何，
不依赖固定行号或最终坐标；Add/Duplicate 产生的对象在 scene operation 链末尾删除，实体数恢复为初始值。

三类 Gizmo 必须各自 begin/preview/commit 一次且 cancel/reject 为零；Rotate 与 Scale 还必须分别证明实际捕获至少两个
祖先过滤后的 transform target，不能用 parent/child 表面多选冒充 group transform。Translate delta、rotation degrees 与
scale factors 都必须有限且 non-identity。Marquee Replace/Add/Toggle 各 commit 一次、selection 都实际变化，并同时观察
added/removed 与最大多选数。Scene command 固定为 Add/Duplicate/To Root/Reparent/Delete=`1/1/1/1/2`；Play
固定为 Start/Pause/Step/Resume/Stop=`1/1/1/1/1`，paused Step 必须实际推进 simulation tick。
最终选择按 stable ID 重新解析并验证 logical index 位于动态 item count 内；最终 TRS 有限且 scale 为正，document/GPU
revision 相等，Undo/Redo 都实际完成且 redo depth 为零。round-trip 至少执行两次 workspace switch、消费 2D pan/zoom
与 3D orbit/pan/dolly、验证两种 workspace preview ready，并证明 inactive session 的 path/loaded/baseline/dirty 未变化；
不再固化最终坐标、scene revision、undo depth 或 preview instantiate 次数。
2D gameplay generation/records/bytes=`1/2/64`
且 source revision 非零；3D 的四项 gameplay generation 字段保持零。auto-demo test fixture Catalog smoke 还必须固定报告 entry/load=`14/12`、
Texture/Mesh upload=`1/1`、Sprite/Mesh/Material binding=`1/1/1`、unresolved=`0` 与 resolved 2D/3D=`2/3`。

TileMap root+chunk authoring/cook/save、SpriteAnimationClip timeline authoring/cook/save、Catalog-resolved viewport、
Project Browser、分类过滤、资源 Inspector、Catalog current-schema open/refresh、固定容量 document tabs/session、
Save/Save As、Windows native dialog、Linux `zenity`/`kdialog` dialog 与四类 retained `UIDialog` 已完成。项目 workspace 与空目录创建的基础 API 已完成，
Windows Project `New` 也能创建 Source/Catalog、manifest-last 发布空 current-schema package 并 reopen/typed-validate；
Project `Open` 与 New/Open 的下一安全帧 live project/Catalog switch 也已完成。Editor source import 的后台 ingress/分块校验/intended-set merge、完整 intended unit
probe、fresh-stage cook、主线程 Catalog reload/busy retry、dirty-document commit gate、stage sibling state + 单一 active pointer
commit 与 reopen 恢复，以及 intended-set 三列 `Kind | Source | Status` DataGrid、选择、stale unit 删除和最终空 Catalog 发布也已完成；新增
viewport/hierarchy/play 功能的专项测试、Windows 产品交互和 2D/3D 70 帧 smoke 已在本轮统一门禁收口：`tina_editor_tests` 112/112、`tina_editor_app_tests` 23/23、`tina_tests` 377/377，三类 executable 均 exit 0。跨 DPI/GPU 视觉证据，以及 Linux helper 门禁仍待收口。
Timeline 提供 6 槽可滚动窗口、Play/Pause、Prev/Next、Add/Duplicate/Delete、Sprite 切换、重排、逐帧时长、
Once/Loop/PingPong、独立 Undo/Redo 和正式 Cook Preview；2D 中当前可渲染实体直接预览已解析 Sprite frame，3D workspace
保留该 dock 但禁用 2D 编辑。2D smoke 固定验证 TileMap layers/chunks/cells/artifacts/emitted sprites=`2/2/12/3/12`、
动画 frame/cook=`4/256 B`、test fixture Catalog entry/load=`14/12` 和 GPU sprites=`14`。继续只保留现行 schema，
不增加旧资产兼容分支。`EditorSceneOperations` / `EditorPlaySession` 的专门 unit 与 header-isolation 已接线。
`2D-EDITOR` 仍保持 InProgress 的真实剩余项是：完成跨 GPU 视觉金标；完成 Linux Editor target 定向编译及
`zenity`/`kdialog` open/save/folder/cancel 产品门禁。其他未支持平台继续结构化返回 `Unsupported`，document Save 路径保留
TextEdit 回退。
