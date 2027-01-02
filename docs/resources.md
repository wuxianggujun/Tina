# 资源与生命周期

## 按预算上传与资源组隔离

`RenderUploadQueue` 借用稳定的 AssetSystem/device，在 owner thread 使用实际 `IRenderDevice` 上传
Texture2D/StaticMesh/SkinnedMesh/Shader。priority 降序、同优先级按入队顺序；count/cookedBytes 控制每次 pump
预算（0 关闭对应限制），超大对象可独占一次。它不驱动 IO；先由 AssetSystem/AssetBundles 加载 CPU payload。
Uploaded 表示 backend 创建成功，不表示 GPU fence 完成，也不修改 AssetSystem 的 NullUploadLedger 逻辑状态。

上传前获得 Lease，与 GPU owner 一同保留在队列。发布到 Sprite/Mesh/Shader registry 成功才移除 entry，
失败保留以供重试。`release/shutdown` 通过 lease-consuming retirement 移交 owner，失败保留完整 entry；
shutdown 后拒绝新任务，析构前必须成功完成退役。发布后由 registry 独占 GPU，队列不再提供该 key 的状态。

AssetBundles 的 admission/payload 错误只由对应 group 的 `progress()` 返回，不再阻断无关消费者；OOM 仍是
可重试 pump 错误。SceneStack 的候选提交与 GPU 上传是显式组合的两阶段工作：游戏先检查需要的 GPU
队列状态，再在 Populate 中注册/绑定，SceneStack 不擅自推导渲染依赖或驱动 device。

0.1.0 的所有权约定见 [ADR 0056](adr/0056-resource-residency-and-window-snapshots.md)：**GPU retirement /
registry 清除不再隐式 unload 共享逻辑 Asset**。CPU 缓存回收由 AssetSystem 的明确拥有者单独请求。
模板与 Grimwold 的静态 Catalog 改为构建期 cook；运行时不重读源图片、重写 payload 或向安装目录写资源。

当前资源主线由 `Tina::AssetFormat` 与 `Tina::Asset` 组成。Runtime 消费 `catalog.pck` 内的 versioned
Cooked object 和虚拟 `manifest.tmnft`，不解析源 glTF、recipe、图片或音频源文件；不存在 Legacy `ResourceManagerHub` 或
`Application` completion 入口。

容量政策采用 [按需增长与预算策略](memory-policy.md)。AssetStore 与 Sprite2D/Mesh3D/Shader registry 已按需增长；资源缓存以字节预算/引用状态回收，retirement 记录以活动寿命而非历史释放次数决定规模。增长不破坏 Lease、GPU pin 与 backend completion。

## 模块边界

```text
authoring source / recipe / glTF / image / audio
  -> tina_assetc 或 Asset Cooker API
  -> CatalogCookRequest
  -> atomic catalog.pck publication / fresh-stage full validation
       [virtual] manifest.tmnft
       [virtual] objects/<kind>/<prefix>/<asset-id>.tasset

Catalog package
  -> AssetFormat borrowed wire views
  -> Asset owning CatalogSnapshot / CookedAssetFile
  -> optional old/new CatalogChangePlan
  -> load plan + AssetSystem
  -> AssetStore Handle/Lease state
  -> optional Sprite2DBindingRegistry (borrow AssetSystem + RenderDevice)
     / Mesh3DBindingRegistry (borrow AssetSystem + RenderDevice)
  -> optional TileMapStream chunk residency owner
  -> optional TileMapInstance -> immutable weighted NavigationGrid2DData conversion
  -> optional Null UploadTicket coordinator
```

- `Tina::AssetFormat` 定义 wire schema、parser/writer 与 typed payload schema，只 PUBLIC 依赖 Core；
- `Tina::AssetTypes` 承载 header-only weak `AssetHandle` 与 borrowed `AssetFrameResourceResolver`，只依赖
  Core/Render；`Tina::Asset` 负责 Catalog、磁盘文件、Cooker、Lease、
  Task IO 与 upload 账本；
- xxHash 与 cgltf 都是私有实现依赖，公开头不泄漏第三方 token；
- Render backend 只接收解析后的 payload或 packet-local resource descriptor，不读取 Catalog/source tree；
- Scene、UI 与 gameplay 不直接拥有 bgfx Buffer/Texture/Pipeline handle。

## 当前实现

### 映射、校验与异步预算

文件包已使用 Windows 只读文件映射 / POSIX `mmap`，不是把整个包复制进 heap。`PackageFileView` pin 不可变
storage。同一条目的并发首读共用一次完整校验，摘要匹配和不匹配的结果都会缓存。每次读仍校验调用方的
`maxBytes`。原子替换后的新映射独立校验，不复用旧包结果；`PackageReader::statistics()` 记录校验次数/字节/cache hit，
不代表 OS 物理读盘量、working set 或签名认证。校验字节数包含取消前已经处理的块。校验次数和失败次数只计完整的摘要比较。

`CatalogPackageOpenConfig::objectValidation` 统一为 `OnDemand`（默认）/`OnOpen`。前者在打开时验证 metadata
和 manifest，首次加载时验证 object；Cooker、显式 validate 和 reload 候选仍完整校验。旧 bool 入口删除。
worker 完成包摘要、Cooked parse/hash 后把 owning pin 交给主线程；主线程仅检查 generation/Catalog 身份并发布。
`AssetAsyncBudget` 默认在途 64 MiB、单次 pump 发布 16 MiB，0 关闭对应软预算；按包中实际 extent 计费，取消或
失败 completion 同样归还预算，已完成未发布的请求仍占在途额度。单个超预算对象允许独占启动/首个发布，避免饿死。
这些是逻辑加载字节，不是 resident/heap 上限，也不作用于同步 pump；完整 streaming/按需分页仍是独立工作。

| 能力 | 现状 |
| --- | --- |
| Wire format | Cooked Asset/Manifest v1、little-endian、严格 magic/schema/enum/count/offset/alignment/padding 校验 |
| 身份与摘要 | 128-bit `AssetId` 与 `ContentHash` 强类型分离；XXH3-128 v1 校验 payload；非密码学签名 |
| Catalog | owning immutable `CatalogSnapshot`、AssetId binary search、依赖解析、完整 DAG cycle 校验；old/new snapshot 确定性 change plan |
| Package | TPCK schema 2 单文件、共享只读映射与 owning view、变长 UTF-8 path、metadata/full 校验、revision polling、依赖序批量加载 |
| Cooker | recipe、writer、fresh staging root cook + 强制完整验证；普通图片一步 cook 为单一 Texture2D，WAV/FLAC/MP3/Ogg Vorbis/Opus cook 为 AudioClip；TileMap v3 root + `TileMapChunk` v1 会校验 Tileset、deferred chunk dependency、parent/layer/coord/extent/localId；glTF Cooker 支持 multi-mesh、relative-file/bufferView baseColor/metallicRoughness/normal/emissive 贴图 cook、Material v3 factors 与 OPAQUE/BLEND/MASK、alphaCutoff、HDR emissive radiance，以及 A1 skin（JOINTS_0/WEIGHTS_0/inverseBindMatrices）和 LINEAR/STEP animation sampler；未知 alpha mode、CUBICSPLINE、非法 target/权重/形状与超限均 fail closed。 |
| Registry | 按需稳定存储的 generation `AssetHandle`、move-only `AssetLease`；owner-thread Sprite2D/Mesh3D/Shader registry 校验 live Handle/dependency，唯一拥有 resident Lease/GPU/binding，把 Material alpha intent 原子写入 binding，并把 packet-local ref 借给 extraction |
| 异步加载 | 按需 queue + metadata/在途字节/每 pump 发布字节预算；IO Task 完成包摘要与 Cooked 解析校验；Main 按 dispatch 顺序核验 Catalog 身份并 move 发布，不复制/重哈希 payload |
| GPU 生命周期 | Null `UploadTicket` 状态机；Texture/Mesh/EnvironmentMap backend retirement marker；AssetLease pin 与 retirement ledger |
| 产品路径 | Texture2D/Sprite/SpriteAnimationClip/TileMap root/TileMapChunk/NavigationGrid2D/Fx2D/Prefab2D 2D、StaticMesh/SkinnedMesh/AnimationClip3D/Material/Prefab/EnvironmentMap 3D、AudioClip 均有 Cooked typed validation；`SkinnedMeshRenderer3D`/`Animator3D` CPU pose、packet-local palette 与 bgfx GPU skinning 已于2026-08-14通过 schema 15 集中产品 gate；独立 Blend Material + 双 static witness 的 Transparent3D 已于2026-08-15通过 schema 16 集中 gate，并证明第4个 Material 在透明 on/off 下均完成 load/bind/retire |
| Editor viewport | `TinaEditor.exe --catalog-root=<UTF-8 path>` 通过真实 AssetSystem + Sprite/Tileset/Mesh registry 解析同一 World2D/TileMap/Prefab/SpriteAnimationClip 文档中的 AssetId；普通无项目启动使用零 entry session Catalog，只有 `--auto-demo` 使用明确标记的 test fixture Catalog |
| Editor Project Browser | 拥有 Catalog metadata、Source 文件名/文件夹、canonical cooked 相对路径与完整 dependency records 的 AssetId 排序索引，All/Images/Models/Scenes/Audio/Animation/Other 类型过滤并按 current schema 打开 Prefab/TileMap/SpriteAnimationClip；其他 kind 进入资源 Inspector |
| Editor source import | `--project-root` + 可重复混合 `--import-recipe`/`--import-gltf`/`--import-texture`/`--import-audio`/`--import-audio-stream` 保留完整 intended unit 集；后台共享 pipeline 生成 fully validated fresh stage + sibling state，主线程安全帧 reload 后只提交 active pointer，reopen 验证并恢复 Catalog 与 unit 集 |
| TileMap 导航派生 | `buildTileMapNavigation2DData()` 从 resident solid tile layer、exact material-cost rule 与 property-tagged visible Rectangle 原子生成 immutable `NavigationGrid2DData`；`NavigationGrid2D` v1 可作为独立 Cooked AssetKind 保存同一 flags/cost 数据 |

### 预留、事务与地址寿命

`AssetStoreConfig` / `AssetSystemConfig` 使用 `initialAssetReserve`，0 合法；`reservedAssetSlots()` 报告实际空间。
Store 的 `reserveAdditionalAssets(count)` 在发布新 generation 前准备稳定块，原 Lease、payload 指针与字节地址不搬移。
Catalog reload 根据实际 replacement/dependency 数预留新 generation 与迁移表，不再要求调用方手工配置双驻留槽位或
迁移数量上限；仍校验 staged cooked-file 字节预算。只有 CPU staging、索引/root 和全部 GPU participant prepare 成功才
发布，新旧 Lease 可并存；失败卸载候选 generation，旧 Catalog/lookup/binding 保持不变。

Sprite2D 配置 `initialTextureReserve`；Mesh3D 配置 `initialMeshReserve/initialMaterialReserve/initialTextureReserve`；
Shader 配置 `initialShaderReserve/initialMaterialInstanceReserve`，均允许 0。对应 `reserved*Slots()` 是观察值，
不是数量上限。活动 Entry 使用 PMR-owned 稳定 deque，facade move 只转移其 owner 指针；`FramePin::userData` 指向的
Entry 跨增长稳定。prepared/pending 表在 GPU 接管前准备，shader material instance 使用稳定 GenerationPool；不得将
这些 Entry 换回会搬移活动值的 vector。失败可以保留空闲预留，但不消费调用方 GPU owner。GPU key/ID 范围仍是硬边界。

请求背压独立于 Store：`queueBudgetBytes` 默认 64 MiB，`maxPendingRequests` 默认 0（关闭数量预算）；两者不得同时为 0。
这不同于 `AssetAsyncBudget` 的两个可关闭软预算，不能用初始 Store 预留隐式替代队列背压。

`AssetHandle.hpp` 被拆为窄 `Tina::AssetTypes` 公共面。2D World 的 `SpriteRenderer2D`、standalone
`ParticleSystem2D`/`Trail2D` 与 3D `MeshRenderer3D` 复制 weak handle，并在 extraction 时显式借用产品 resolver；A2
产品 resolver 薄调用 Asset-owned API surface 的
`Sprite2DBindingRegistry`。Sprite 路径接受当前 Store 中 live imported Texture2D 直接解析，也接受 authored Sprite 的唯一
required Texture2D cooked dependency；Tileset 仍严格要求唯一 required Texture2D dependency。两者都在 live binding
验证后 intern 当前 packet ref。Scene 不因此依赖完整 AssetSystem，也不取得 Lease/payload/GPU owner。
Particle/Trail 不缓存解析结果或 resolver：空 FX 不解析，Trail 每次非空 extract 解析一次，Particle 按 live
item 解析。TileMap emit 保存 weak Tileset Handle，不缓存 key/resolver；hidden/off-camera/empty 跳过解析，
非空可见集合每次调用只解析一次，失败清空输出。3D Prefab 先把 AssetId 解析为 weak StaticMesh/SkinnedMesh/Material
handle；Scene extraction 再通过 kind-specific `AssetFrameResourceResolver` 与 `SkinnedPose3DProvider` 取得
packet-local geometry/material ref 和 palette。产品
`AssetStore` 覆盖 World/extraction 生命周期；`Mesh3DBindingRegistry` 原子注册 mesh/material GPU bundle，
其中 Material bundle 保存与 Cooked payload 对账后的显式 alpha intent；Scene item 同样携带 alpha intent，
两者不一致时 backend 在提交副作用前 fail closed。Runtime 不读取 baseColor alpha 或纹理内容来猜测 pass。
Registry fail closed 地 intern 当前 binding。N16.1 建立 `FrameResourceRef`/资源表，N16.2 迁移全部 Sprite item，
N16.3 统一 Sprite owner，N16.4 已让 Mesh/Material item 同样只携带 frame ref，并让 3D registry 唯一拥有
Mesh Lease/GPU/binding、Material Lease/binding 与按 AssetId 去重的共享 Texture Lease/GPU owner。

`Tina::EditorApp` 复用上述正式资源路径，不维护 editor-only `AssetStore` 或固定 device binding key。它从当前
canonical World2D/TileMap/Prefab/SpriteAnimationClip 收集并去重 Sprite、Tileset、StaticMesh 与 Material 根引用，`AssetSystem::load()` 后由 registry
取得依赖 Lease、上传 Texture2D/StaticMesh 并注册 binding。Scene 仅保存 weak Handle，Render item 仅保存当前 packet
的 `FrameResourceRef`。项目 Catalog 中 unresolved/wrong-kind 引用 fail closed：只过滤对应 preview component，document、
history 与持久化 AssetId 不变。普通无项目启动发布零 entry session Catalog；只有显式 `--auto-demo` 创建测试资源
fixture，退出时连同临时 package 一并释放。真实用户资源只能通过项目 Source Import 或显式项目 Catalog 进入 preview，
不能从测试 fixture 回退或混入。
Project Browser 复制 Catalog identity/kind/version/dependency count/file size/display label、Source 文件名/文件夹、由 kind+AssetId 派生的 canonical
cooked 相对路径和全部 dependency records，不借用 CatalogSnapshot entry。Project Asset 虚拟列表使用固定 32 px 行高；
Asset Inspector 按 active Inspector tab 的 AssetId 取得 owning snapshot，并用固定 36 px 行高虚拟 dependency list 显示 kind、
AssetId 与 flags，不因 browser 的临时 selection 改变已打开 Inspector 内容；
打开 authorable asset 后仍由 AssetSystem 取得并验证 Cooked bytes，每个 tab 独立保留 canonical document/history/session；
切换 active owner 后在下一帧重建当前文档集合所需的 resident bindings。Project Browser 的显式 Refresh 在下一帧
Render packet 建立前调用 `AssetSystem::reloadCatalog()`，把当前 Sprite/Mesh registry 作为 participant；只有完整 package
与全部 participant transaction 成功才重建 browser/selection/preview binding，失败继续显示并使用旧 Catalog。

`EditorProjectWorkspace` 已把 project、editable Source 与 immutable Cooked Catalog 表达为三个 owning canonical strict UTF-8
root，Source/Catalog 必须是 project 下互不重叠的隔离子目录。`CreateNewEditorProject()` 可事务式建立或采用空 project
root，并在物理/reparse containment 与目录 identity 校验后创建两个子目录；失败只回滚本事务仍保持原 identity 的目录。
Windows EditorApp Project `New` 随后将零 entry current-schema manifest 放入包，以 `publishCatalogPackage()` 原子发布，
再通过 `openCatalogPackage()` typed-validate；Project `Open` 验证物理 Source/Catalog 布局。New/Open 将 workspace 排队到
下一安全帧；脏 Catalog document 会在 commit 前阻止切换。带 Sprite/Mesh participant 的 `AssetSystem::reloadCatalog()`
成功后，Browser 只从已提交 snapshot 重建，干净的动态 Catalog tab 被失效，固定 TileMap/Animation document 从新 Catalog
重新打开，再验证 2D/3D/Animation preview。commit 前失败保留旧 Catalog；commit 后 preview 重建失败返回结构化致命错误，
不会留下伪成功状态。

Editor source import 已在同一 Project/Catalog owner 上闭环。launch parser 强制 absolute strict UTF-8
`--project-root`，可重复混合的 `--import-recipe` / `--import-gltf` / `--import-texture` / `--import-audio` / `--import-audio-stream` 按 caller order 保留完整 intended unit 集，
`--import-on-start` 只负责排队安全帧启动；人工 `Import Files...` 支持 `.recipe`、`.gltf`、`.glb`、`.png`、`.jpg`、`.jpeg`、
`.wav`、`.flac`、`.mp3`、`.ogg`、`.oga`、`.opus` 并复用该集合（扩展名大小写不敏感）。
无项目时，人工导入先创建 Editor 独占的系统临时 Project 并直接 cook，不要求用户提前选择永久目录；用户点击
`Save` / `Save As` 后才选择空目录。后台复制项目文件、Source 相对依赖、元数据、自动保存记录、当前有效的来源包、状态和编辑包，
按新根重写绝对指针，保持媒体 ID 和音频模式，无需重新 cook。目标项目按正常 Open 路径恢复，切换成功且两边指针仍匹配时才清理原临时项目。
复制期间目标的 `.tina/pending-save` 记录原项目路径并阻止打开未完成的副本。已开始另存但未完成时保留临时项目，正常退出报告 `recoveryProject`。
未开始另存的临时项目按原生命周期清理。
项目 `Source/` 内文件直接进入 intended set；外部 PNG/JPEG 与 WAV/FLAC/MP3/Ogg Vorbis/Opus 会在整批预检后复制到
`Source/Imported/Images/` 或 `Source/Imported/Audio/`。ingress 不覆盖既有文件：同名同内容复用，同名异内容追加
`_2`、`_3` 后缀，批内重复物理文件只复制一次。外部副本分块写入候选阶段内的 `ingress.part`，完整比对后无覆盖地移入 Source。
正常回滚只尝试回收本批新建且身份、大小和修改时间仍匹配的文件以及本批创建的空目录。
外部 glTF/GLB 只需选主文件。编辑器在整批预检时解析相对 URI，将模型及其外部 buffer 和图片按原相对路径复制到
`Source/Imported/Models/<原文件名>/`，例如 `Models/scene.gltf/scene.gltf`。依赖须位于主文件所在目录内，缺失则拒绝整批。
模型包按一个导入项计数，整组内容相同才复用，否则给包目录加后缀。Source 扫描跳过 `Source/Imported/Models/` 的目录遍历，
直接检查已登记的模型和依赖文件及其所在路径，包内未登记的文件不会被扫描或自动加入导入集合。
外部 recipe 仍须先把完整依赖集置于 `Source/`。Catalog 由编辑器后台自动烘焙，导入时无需手动生成。
普通媒体一步导入：Texture importer 把一张图片 cook 成一个 path-derived Texture2D；Sprite2D 节点可直接引用该
Texture2D，不再额外生成全幅默认 Sprite wrapper。显式 recipe authoring 的 Sprite 资产及其 required Texture2D dependency
继续支持。Audio importer 将 WAV/FLAC/MP3/Ogg Vorbis/Opus 转为 AudioClip v2。编辑器首次普通导入音频时，对预计超过 16 MiB PCM 或长度未知的文件选择流式 Opus。底层工具默认 MemoryPcm，`--import-audio-stream` /
recipe `stream` / CMake `AUDIO_STREAMS` 为 EncodedStream（发行格式为 48 kHz Ogg Opus）。media 输出 AssetId 默认由 canonical source-root 相对路径经两轮
FNV-1a 派生，Editor 对 Texture2D/AudioClip 的真实文件重命名会把原 AssetId 作为 stable override 写入
import settings，避免 rename 造成引用断裂。改名前写入项目日志及候选归属记录，按磁盘来源指针确定提交或恢复，原名被占用时不覆盖。
重开时按媒体导入设置哈希还原显式 ID 和音频存储模式，即使改回原名后显式 ID 和路径推导值相同也保留原设置。
切片纹理的 Sprite 按主纹理身份和格坐标派生，改名后保持稳定。recipe、glTF 与切片子资源不开放 Source rename。
导入参数由已验证的纹理和 Sprite 数据结合设置摘要恢复。单层 1 × 1 图片也保留 mip 选择，Auto 与显式压缩模式分别参与摘要。
Editor 的压缩选择支持 Auto、RGBA8、BC1 和 BC3。显式 BC1 在项目重开后保持原设置，Inspector 的实际格式摘要也显示 BC1。
独立图片和音频的派生载荷写入 `.tina/cache/source-import/derived-media`。键覆盖源内容、设置、导入器版本和目标平台。
命中时校验包摘要和载荷后复用，跳过图像解码、mip 构建或音频转码。损坏条目按未命中处理。发布新修订仍须组装完整的不可变包。
操作方法见 [编辑器资源流程](editor-2d.md#自动导入切片和发布)。Catalog/output ownership 仍负责检测任何重复 ID 并原子拒绝候选。后台
`EditorSourceImportService` 接收 dialog-owned path batch，在同一 `jthread` 中完成物理路径预检、外部文件复制与分块内容校验、
intended-set merge，再调用共享 `executeSourceImportPipeline()`。主线程负责事务记录、发布前复核和指针切换。worker 不触碰
UI/Render/AssetSystem。服务公开 `Preparing` / `Copying` / `Cooking` / `ReadyToCommit` / `Cancelling` / `Failed` 批级 phase。单批最多
4096 unit，在文件循环、每个 64 KiB 比较块和 Asset pipeline 阶段之间检查取消。首次与增量导入流式音频时，独立文件和 recipe 中的
`audioclip … file … stream` 共用同一个取消信号。编码每次读取最多 960 帧，回读校验每次读取最多 4096 帧，读取前检查取消。
取消返回 `SourceImportCancelled`，丢弃未完成的码流，不能将取消当作 EOF 或把部分结果写入派生缓存。dirty/added unit
生成此前不存在且 fully validated 的 fresh stage，clean unit 复用 baseline，removed unit 不进入候选；pipeline 同时返回
与该来源阶段精确对应的 owning、完整验证 `CatalogSnapshot`。后台按 AssetId 将 Prefab2D 和 NavigationGrid2D 的已保存改动
合入新编辑快照。新来源与编辑对象相同则复用来源条目，同一 ID 的不同修改或删除、编辑依赖失效均拒绝更新。
`CleanReuse` 沿用当前快照。所有 Ready 批次均按每帧最多 64 项复核外部媒体项目副本。切换快照前先检查是否有未保存的 Catalog 文档，
再复核候选包与状态文件身份，携带 Sprite/Mesh/Shader participant 调用 `reloadPreparedCatalog()`，无需重新解码包。`CatalogReloadBusy` 保留同一
snapshot/Ready stage 在后续安全帧重试。其他提交前错误进入失败恢复或上报。fresh stage 已拥有同级 `import-state.tmeta`。
来源状态只绑定来源包。私有来源阶段先写好可选的编辑指针，切换 live 快照后原子替换 `.tina/cache/source-import/active-catalog.path`，
一次发布两者。确认 ingress、重命名及 intended set 后才回收旧阶段。
指针写入失败时保留 Ready 的回滚事务，自动或手动重试复核媒体副本和候选后重新保存。可恢复的文档和预览重建错误独立处理。
来源导入、编辑发布、临时项目另存和中断恢复共用来源项目的 `source-import/import.lock`。重开时核对 `pending-import`、候选 `pending-owner`
及有效来源和编辑指针。归属冲突时停止恢复。进程中断时已完成的媒体副本保留，临时文件随未发布阶段的已知产物一起回收。
无来源阶段时，Prefab 和导航发布使用 `.tina/cache/authoring/active-catalog.path`。有来源阶段时只使用当前来源阶段内的
`authoring-catalog.path`，无全局编辑指针回退。两种编辑路径共用 4096 个条目、16384 条依赖、每资产 4096 条依赖的上限。Project reopen 通过 pointer
定位 immutable stage，并同时验证 stage state、Catalog revision/output binding 与 physical containment 后恢复完整 intended unit 集。
post-commit preview rebuild 退休旧 Sprite/Mesh registry 时，首次失败会 drain Render/Asset GPU retirement 后重试一次；仍未
释放的 registry 保持 engaged，后续 prepare 以 `CatalogReloadBusy` 失败，不覆盖仍拥有 live binding 的对象。
Windows 使用原生系统 dialog；Linux 私有 adapter 通过 `zenity`、缺失时回退 `kdialog`，覆盖 open/save/folder。`2D-EDITOR`
转 Done 前仍需补 Linux 定向编译和真实 helper 产品门禁。

历史 M10/M11 子编号不再在这里维护。完成能力以源码、target、测试和本表为准；未完成工作统一进入
[Backlog](backlog.md)。

## Catalog 变更规划

`planCatalogChanges(oldCatalog, newCatalog, config)` 是 `ASSET-002` 的纯规划边界，不修改两个 immutable
snapshot，也不替换 live `AssetSystem`。输出 `CatalogChangePlan` 每个 `AssetId` 最多一行，并按
`AssetId` 全局升序稳定排列：旧 Catalog 独有为 `Removed`，新 Catalog 独有为 `Added`；同一 ID 的
`ContentHash`、Asset kind、type version、cooked file bytes 或依赖 ID/kind/flags 任一变化为 `Modified`。

planner 在新 Catalog 上建立反向依赖图，从 `Added`/`Modified` 做传递闭包；自身没有直接变化、但依赖
任一变化节点的条目标为 `Affected`。直接分类优先，因此同一条目不会同时是 `Modified` 和 `Affected`；
仅 `Removed` 不会在已经验证的新 Catalog 中产生悬空影响边。调用方必须显式提供 PMR 与 `maxChanges`，
结果和 scratch storage 都使用该 PMR；容量或分配失败只返回 `Core::Error`，不发布部分 plan。结果 PMR
必须覆盖 `CatalogChangePlan` 生命周期。

这一步只回答“两个已验证 Catalog 有什么变化、哪些新条目需要后续处理”，planner 本身不提交状态。
`AssetSystem::reloadCatalog()` 在其上增加 resident CPU generation 与 active GPU owner 的联合事务：强制完整打开/验证
候选 package，生成 change plan，对当前 resident 的 Modified/Affected asset 与新增依赖预加载新 generation，再 prepare
调用方通过 `CatalogReloadConfig::bindings` 显式提供的 Sprite/Mesh registry。所有 participant 成功后，才在 owner thread
且 queue、IO、GPU upload 与 retirement quiescent 时无分配地替换 root/Catalog/AssetId index 并 commit registry；后一个
participant 失败会逆序 abort 已 prepare participant、退休临时 GPU owner，并卸掉 staged CPU generation。旧 weak Handle
由返回的 resident migration 映射到新 generation；旧 `AssetLease` 继续保活旧 payload 直到释放。被替换的 GPU owner 在
commit 后进入 fixed-capacity pending retirement，backend 暂时拒绝时由 `drainPendingRetirements()` 显式重试。fresh staging
package 的完整生成/验证、manifest revision caller-driven polling、tool-side source provenance capture、验证后 state commit、
多 unit clean/dirty fresh-stage executor、all-clean 零改写复用与 package OS watcher hint 均已具备。

预加载工作线程可以对同一包映射执行 `validateCatalogPackage`，在校验成功后把快照移交给 owner。
`reloadPreparedCatalog()` 检查快照保存的校验结果，省去再次打开和读取包。要求完整内容校验的入口拒绝仅加载过
清单或只核过大小的快照。启用 `requireTypedPayloads` 后所有受支持类型都要通过解析与依赖检查。
手动 `beginGpuUploadForOwner()` 也阻止迁移和移动。完成上传后可用同一快照重试。提交前按变化条目预留上传空间，
按 AssetId 排序合并迁移记录和旧索引，保留上传计划原有的依赖先行顺序。

`captureCatalogPackageRevision()` 对原子发布包内的完整 manifest 计算 `ContentHash`；
`pollCatalogPackageChange()` 将当前 candidate 与调用方已接受的 baseline 比较。poll 不自动接受 candidate，
因此后续 full validation/reload 失败不会吞掉重试。该检测只回答 package manifest 是否变化；object 完整性仍由
full package validation 负责；source dependency detection 必须基于独立 tool-side import state，当前已建立 wire/planner。

`CatalogPackageWatcher::Create()` 在返回前使用 Windows `ReadDirectoryChangesW` overlapped I/O 或 Linux
non-blocking inotify arm package 直接父目录，只匹配配置的 package 文件名。`poll()` 不阻塞、不启动线程；write、
rename、delete、replace 返回 `Changed`，无关 sibling 事件保持 `Quiet`，native queue overflow、事件截断或目录失效返回
`RescanRequired`。watcher 只是提示层：调用方必须先创建并 arm watcher，再捕获 accepted baseline；收到 hint 后仍调用
`pollCatalogPackageChange()`，并且只有 candidate 对应 package 通过完整 validation/reload 后才推进 baseline。
`RescanRequired` 要求重新读取 revision；目录已经失效时还必须重建 watcher。其他平台结构化返回 `Unsupported`，不静默
退化为定时 polling。

## Source import state 与变更规划

Cooker/tool 现在有独立的 `TINAIMPT` schema `1.1` import-state wire；它不扩展 Runtime Catalog manifest，避免
把 source path 或 importer 状态带进发布包。metadata 以 stable `SourceImportUnitId` 表示一次 import owner，记录
target/importer version/settings hash、按规范化 root-relative UTF-8 path 排序的 source fingerprint/read extent、恰好一个
primary input、以及该 unit 唯一拥有且按 AssetId 排序的 outputs。header 保存完整 Catalog manifest digest 与 byte
size；`validateSourceImportCatalogBinding()` 不匹配即拒绝旧 object 复用并要求 current-schema full recook。旧 schema
不解析、不迁移，直接作为 cache miss 重新生成唯一现行 state。

`planSourceImports()` 纯比较两个已验证 metadata view。UnitId 只在一侧出现分别为 `Added`/`Removed`；同一 unit 的
target、importer、settings、source membership/path/hash/byte size/read extent、primary edge 或 output contract 任一变化为
`Reimport`。同一 source 可被多个 unit 引用，hash 变化会让全部消费者重新导入。输出按 UnitId 稳定排序，使用
调用方 PMR 与 `maxChanges`；容量或分配失败不返回部分 plan，也不修改 baseline。

`SourceImportCapture` 只对 importer 已经读取且实际消费的 bytes 计算 `ContentHash`，不为 provenance 二次打开
源文件。provenance-aware recipe 入口在同一 parser 的 recipe、generic payload 与 WAV/FLAC/MP3/Ogg Vorbis/Opus 读取点收集 source；
glTF 入口收集主 glTF/GLB、external buffer 的声明消费前缀与 external image 完整 encoded bytes，并分别标记
`WholeFile`/`Prefix` read extent；GLB BIN、base64
buffer 与 bufferView image 不制造伪外部 source。每个 authoring document 当前形成一个 unit，显式 authoring root
产生 canonical root-relative path；request-only 产品入口只是同一内部实现的薄投影，不保留第二套旧读取链。

Windows 的 `tina_assetc` 与 `tina_catalog_validate` 从宽字符入口接收命令行，将全部参数严格转换为 UTF-8 后再调用资源解析器。
中文、空格与 emoji 路径不依赖系统 ANSI 代码页，也无需修改系统语言设置。空参数与引号、尾部反斜杠的分词沿用 CRT 规则。
含孤立 UTF-16 surrogate 的参数会在资源读写之前返回 `2`，stderr 记录参数下标，不用替换字符猜测原路径。
其他平台继续直接使用原生 UTF-8 参数。该边界不更改 recipe 文件内部的分词语法。

`tina_assetc` 与 `tina_catalog_validate` 的资源操作返回 `0` 前，必须完成 JSON 报告序列化、写入换行和 stdout 刷新。
报告生成或输出失败返回 `1`，并尽力向 stderr 写出 `could not write a complete JSON report to stdout`。
参数错误仍返回 `2`。报告是在资源操作之后写出，输出失败不会撤销已经发布的 Catalog 或导入状态。
调用方遇到这类失败应先检查实际发布状态，再决定是否重新执行，不能把缺少报告当作干净复用成功。

`tina_assetc --source-root <root> --import-state <state>` 为完整 Source Import batch 启用该链路；`--recipe`、
`--gltf` 与 `--texture` 可重复并混合。独立 PNG/JPEG 通过 `--texture` 进入 MediaCook，默认生成带完整
sRGB mip chain 的单一 RGBA8 Texture2D，使用 Linear 过滤和双轴 Clamp。每张纹理的可选参数紧跟各自的 `--texture <path>`。
像素图集可用 `--texture hero.png --texture-filter point --texture-wrap clamp --texture-mips off --texture-grid 4x2`，
并为整批指定 `--source-root <root>`。网格必须整除源图且最多 1024 格，每格生成一个依赖该 Texture2D 的 Sprite。
消费时通过 `SpritePayload.hpp` 的公开解码入口读取 UV，将对应 Sprite 资产绑定到 `SpriteRenderer2D`。
`--texture-color-space linear` 适用于已经采用线性编码的数据，不转换源像素。
`--texture-compression rgba8|bc1|bc3|auto` 选择输出格式。BC1 和 BC3 为有损块压缩，像素图集建议使用默认 RGBA8。
BC1 仅接受 alpha 全部为 255 的图片，每个 4×4 块占 8 字节，是 BC3 块数据的一半。
Direct3D 11/12 的 BC1、BC3、BC7 基础层宽高还必须为 4 的倍数。后端在分配上传内存之前检查，
不符合时返回 `InvalidTextureUpload`。合法基础层的 2×2、1×1 尾部 mip 仍可使用。
1×1 小图或 5×3 等非整块基础尺寸应选 RGBA8，或先在创作资源中补齐到 4 的倍数并相应调整 Sprite 子区域。
Cooked 格式的边缘填充只补块内存储，不会改变逻辑宽高，不能代替原生 API 的基础尺寸要求。
例如不透明地表可用 `--texture terrain.png --texture-filter anisotropic --texture-wrap repeat --texture-compression bc1`。
包含透明或半透明像素的 BC1 输入会明确失败，可改用 BC3 或 RGBA8。该检查发生在发布载荷和写入派生缓存之前。
`auto` 仅在目标为 Windows/Linux x64、纹理非多格图集且使用 Linear 过滤与 sRGB 色彩空间、宽高均至少为 64 像素、
总像素数至少为 256×256 时选择 BC3，其他符合导入约束的输入使用 RGBA8。需要压缩各向异性的地表纹理可显式指定 `bc3`。
改变压缩等导入设置会使相应单元重新导入，主纹理 AssetId 保持不变。
省略 `--import-state` 时仍可 stateless full cook，但 `--texture` 继续要求显式 `--source-root`，使默认 AssetId 只由
canonical root-relative locator 派生，不受 checkout 绝对路径影响。执行 Cooker 前，工具先核对现有 manifest revision、完整 output ownership，以及每个预期
import unit 的 current importer contract、primary locator 与所有已记录 source fingerprint：
`WholeFile` 要求完整 size/hash 一致，`Prefix` 只重读先前实际消费的 byte 数。全部 clean 时返回 `cookMode=clean-reuse`，
不重新执行 importer，也不改写 manifest、object 或 state。复用前仍要读取对象，核对内容摘要、平台和有序依赖，CLI 还校验 typed payload。
metadata 缺失、schema 不符、revision 或 output 集合失配时，须在新目录全量重建。能够绑定 baseline 的批次只重做 dirty/added unit。clean unit 的 cooked bytes
从已核对内容与依赖的 baseline 逐字节复制，removed unit 不进入候选包。mixed 结果只能写入调用方指定且此前不存在的
`--stage-out`，重建完整 manifest 并 full validate 后，才把与该 stage revision 绑定的 state 写到
`--stage-import-state`；stage root 必须位于 live root 外部，candidate state 必须此前不存在且位于 live/stage root 外部。
该过程不修改 `--out` live root 或旧 state，也不把 fresh stage 物理替换成固定 live 目录；Runtime
通过 `reloadCatalog(stageRoot)` 接受 immutable stage。state 必须位于 tool cache，不能放进部署 Catalog root。
reload 要求 Store 为 replacement generation 保留双驻留 headroom；任何读取、容量、结果分配或索引 staging 失败都会
卸掉 candidate generation 并保持旧 root/Catalog/index/Handle。`AssetSystem` 不全局登记 registry；调用方必须把所有仍需
跨 reload 继续服务的 active Sprite/Mesh registry 放入 `config.bindings`。遗漏 participant 不会被隐式发现；watcher hint、
revision baseline 接受与 reload 调度也仍由 host 显式编排。

若现有 Catalog 含旧外层版本的 Shader，非空导入批次会在新 stage 全量重建，即使导入状态仍记录当前 importer 版本。
旧包仍须通过内容和依赖完整性检查。开启 typed validation 时，Shader 的外层版本和内部 payload 均会校验。

`executeSourceImportPipeline(request, cancellation)` 把 recipe/glTF/Texture/Audio 的上述 probe/cook/compose/stage 流程收敛为 Asset 公共工具边界：输入必须是
完整 intended unit span 和显式 target platform，输出区分 `CleanReuse` / `FullRecook` / `IncrementalRecook`，并报告 unit/object 统计、stage/state
ownership，同时拥有精确的 fully validated `CatalogSnapshot`。它同步执行且不替换 live Catalog、不接触 UI/AssetSystem；
取消、验证、容量或 IO 失败不发布部分结果。EditorApp worker 只适配该 API，owner thread 通过
`reloadPreparedCatalog()` 移交同一 snapshot，并独立决定何时提交 tool-cache baseline。

已有基线时，管线为每个请求构造探测描述，在这一步检查来源根目录和主文件路径，生成规范的根相对路径并派生导入契约。
本批探测直接使用刚生成的描述。公开的 `probeSourceImportUnits()` 接受可修改的描述，仍会逐项重新规范化主文件路径并核对是否一致。
两种入口都会在读取来源前拒绝重复的 `UnitId`。每次读取仍会核对已打开文件的实际路径、读取范围和内容。

探测主文件和外部依赖时，每次只读最多 1 MiB。超过一块的来源在同一文件句柄上顺序读取，连续计算一份 XXH3-128 v1 摘要。
整文件要求长度相等，前缀只比较烘焙时消耗的字节。长度变化时仍检查读取错误，Windows 和 Linux 在返回结果前复核文件身份和时间。
探测后只保留后续检查所需的路径，不保留主文件的字节。实际烘焙仍读取解码所需的完整快照。

管线在逐项构造描述、收集标识、核对移除项、探测各单元时检查取消。每块读取前、成功读取后以及文件校验结束后也检查取消。
观察到取消就返回 `SourceImportCancelled`，丢弃部分摘要，不再读取后续来源，也不创建候选包或写入导入状态。
已经开始的同步读取或单块摘要计算需要等到完成，块大小不保证固定的响应时间。独立调用探测 API 不继承管线的取消信号。

管线在校验已有 Catalog 时，每个对象开始前、内容校验成功后进入类型解析前，以及每张位图字体贴图加载前都会检查取消。
最后一个对象完成后和空包也会在记录校验级别前检查。观察到取消时返回带有 `executeSourceImportPipeline/validateBaseline`
上下文的 `SourceImportCancelled`，保留原有校验级别，不再扫描剩余对象或写入新阶段。

校验已有包、增量组装时加载复用对象、回读新包时，管线会在每个包条目摘要块（`packageHash`）和 cooked 载荷摘要块（`cookedHash`）
开始前检查取消。每块最多 1 MiB，位图字体的贴图遵循同一规则。中断包条目摘要会丢弃部分结果，唤醒其他读取者重新校验。
等待其他线程完成首读的导入也可以单独取消（`packageWait`），不影响正在校验的线程。若只中断载荷摘要，重试仍可复用已经完成的包条目校验。

已有包和新候选包启用类型校验时，MemoryPcm 样本（`pcm`）、StaticMesh 和 SkinnedMesh 的几何数据在每块开始前检查取消，每块最多 1 MiB。
两种网格先检查所有顶点分量是否有限（`meshVertices`），再检查切线长度和方向符号（`meshTangents`），每块最多 21,845 个完整顶点。
SkinnedMesh 接着检查每个顶点的关节编号和权重（`meshInfluences`）。这一步还要逐对检查关节是否重复，因此每块最多处理 4,096 个顶点，
两张表按相同的顶点范围读取，每个顶点的四组数据一同校验。两种网格最后检查索引范围（`meshIndices`），每块最多 262,144 个 U32 索引。

AnimationClip3D 先按每块最多 1,024 个事件检查时间和标签顺序（`animationEvents`），再逐轨检查目标、分区、时间、数值和旋转四元数
（`animationTrack`）。每个事件块和每条轨道开始前检查取消。每轨最多 4,096 个关键帧，时间和数值合计最多 80 KiB。

取消后不提升快照的校验级别。同一映射重试可复用已完成的包条目摘要，仍须重新校验载荷摘要并从头检查样本、几何或动画数据。
当前块、映射缺页和其他类型的解析仍须等待返回。直接调用 `validateCatalogPackage()` 和普通运行时读取继续整段计算摘要和扫描数据。

首次导入和增量烘焙在创建候选目录前、整理包条目时、计算摘要和写入临时文件期间检查取消。每次最多处理 1 MiB 的对象或索引数据，
按原顺序计算同一份摘要。临时文件关闭后、原子替换前再检查一次。在替换前观察到取消时，写入方只清除自己创建的临时文件，
返回带有 `publishCatalogPackage` 阶段信息的 `SourceImportCancelled`，不提交导入状态。已开始的排序、单块计算、同步 IO 或原子替换仍需等待返回。

全量和增量写包共用同一套校验与清单生成逻辑。新对象只分配对象头、依赖表和对齐填充，载荷直接借用烘焙请求。
包条目按这两个片段的连接顺序计算一份摘要和一个长度，片段之间不插入额外填充。保留对象从基线映射原样写入。
合并后的依赖图在创建候选目录前校验。公开的 `writeCookedAssetBytes()` 仍返回独立持有的完整对象。

写包成功后，导入管线先释放自己持有的烘焙请求载荷和临时视图，再检查取消并打开新包。公开烘焙接口只借用调用方的请求，
返回后请求和基线快照继续有效。打开新包时从只读映射强制校验对象内容，沿用上述逐对象和字体贴图的取消检查。若取消请求与原子替换同时发生或在校验时到达，
管线不交付快照，也不提交候选导入状态。完整的 `catalog.pck` 和候选目录由持有目录所有权的调用方回收。编辑器沿用导入事务回滚。
直接调用 `publishCatalogPackage()` 和 `writePackageFile()` 仍使用原有的整段摘要和写入方式。

Recipe 主文件和它引用的音频、位图字体、本地化表、Prefab2D 及通用载荷按文件大小分配 `std::vector<std::byte>`。
主文件上限为 16 MiB，依赖文件沿用各自的大小限制。读取目标平台和完整解析时，解析器按实际字节数借用原始文本和行内容。
记录来源时先对完整文件计算摘要。通用载荷随后直接移交给烘焙请求，位图字体 JSON 和 PNG 的读取回调也直接交出缓冲区，
省去跨分配器的整份复制。其他输入在解析或解码结束后释放。返回的烘焙请求独立持有载荷。

导入管线首次烘焙或重烘焙 Recipe 时，在预留缓冲区前后、每块初始化和读取前以及最后一块读取后检查取消。
来源摘要按原顺序扫描刚读取的字节，在每块开始前和整份摘要完成后检查取消。读取和摘要每块最多 1 MiB。
任一检查发现取消即返回带有 `recipeSource` 阶段信息的 `SourceImportCancelled`，丢弃未完成的来源，不写候选包或导入状态。
已开始的分配、同步读取和单块摘要计算仍须等待返回。单独探测目标平台和无需记录来源的加载继续一次读完。

首次导入或重新烘焙 glTF、GLB 时，导入器为主文件一次预留完整容量，在同一个文件句柄上按最多 1 MiB 逐块填入数据并更新摘要。
预留前、每块初始化前、读取前、更新摘要前、最后一块处理后及进入解析器前都检查取消。文件身份复核成功后才记录来源。
主文件的 `WholeFile` 摘要包含 GLB 的内嵌缓冲区、图片和填充字节。解析器借用的主文件快照保留到文档释放之后。
独立调用 `cookGltfFileToCatalogRequest()` 时无需记录来源，仍一次读完主文件并跳过摘要。

每个外部二进制缓冲区只分配一次。导入器核对已打开文件的最终路径、文件大小和声明长度，
按整个文件大小扣减外部缓冲区预算，再直接读入由 cgltf 文档持有的内存。只读取 `byteLength` 声明的前缀，每块最多 1 MiB，
按读取顺序计算来源摘要。文件尾部未消费的字节仍计入大小限制，改动这些字节不影响来源摘要。分配前、每块读取前、摘要更新前及最后一块处理后
均检查取消。读取成功后仍须通过文件身份复核，才能记录来源。取消或读取失败时，释放当前文档持有的全部缓冲区。

通过相对 URI 引用的外部图片与主文件共用分块读取和摘要计算。导入器在预留内存前按已打开文件的大小检查单文件和剩余图片预算，
每块最多 1 MiB。解析路径前、预留前、每块初始化、读取及更新摘要前、全部处理后和探测图片头前都检查取消。
文件身份复核成功后，来源记录复用整份图片的 `WholeFile` 摘要，包含解码器跳过的附加数据。解码器读取同一份完整快照。
独立调用 `cookGltfFileToCatalogRequest()` 仍一次读完外部图片并跳过来源摘要。

glTF 外部图片与 glTF/GLB 的 bufferView 图片共用下文的 PNG/JPEG 解码取消检查。验证图片头与像素预算后，
每张图片只解码一次。缓存直接持有解码器分配的像素，外部文件快照在解码返回后释放，内嵌图片仍借用文档缓冲区。
每个材质通道按最多 1 MiB 追加基础层。底色保留透明度，金属度与粗糙度、法线、自发光在各自的输出块中将 alpha 设为 255，
避免修改共享像素或复制整张临时图片。预留载荷前、每次追加和处理 alpha 前、基础层写完后、生成每个 mip 输出行前及整条链完成后检查取消。
取消时丢弃未发布的载荷。如果在解码期间取消，错误同时保留 `decodeTextureRgba8` 的具体阶段和 `gltfSource/imageDecode` 上下文。

网格转换按图元检查取消。读取顶点属性和索引、生成连续索引、处理切线、组装顶点及计算包围球时，
每块最多处理 4,096 个顶点、索引或三角形角点。蒙皮权重的合并、排序和量化每块最多处理 1,024 个顶点，每个顶点的四组影响一起处理。
写入网格载荷前，沿用上文的分块几何校验。写入器一次预留完整容量，初始化头和表，再按最多 1 MiB 追加顶点、关节编号、权重和索引。
发现取消就返回带有 `gltfSource` 阶段信息的 `SourceImportCancelled`，丢弃本次烘焙结果，不创建候选包或提交导入状态。
MikkTSpace 只在调用前后检查取消。已开始的同步读取、单块摘要计算、
内存分配、glTF 文档解析和 MikkTSpace 调用仍须等待返回。

glTF 和 GLB 动画在每个片段和通道开始时检查取消，每次最多转换 1,024 个关键帧。按关节和通道排序后，
写入器逐轨检查时间、数值和旋转四元数，每轨最多 4,096 个关键帧。预留完整载荷前、追加每轨时间和数值前、
片段写完后也检查取消。写入器只预先初始化头和轨道表，再依次追加所有时间、所有数值和可选事件。
小端平台直接复制校验过的浮点数据，每轨的时间和数值分别最多 16 KiB 和 64 KiB。
取消会丢弃本次转换的所有片段，返回带有具体阶段的 `gltfSource` 错误上下文，不提交包或导入状态。

首次导入或重新烘焙独立图片、音频时，导入器在同一文件句柄上按最多 1 MiB 分块读取。一次预留解码缓冲区，
逐块填入原始字节并更新同一份 XXH3-128 v1 摘要。完成文件复核后，来源记录直接使用该摘要，解码器使用完整缓冲区。
在打开文件前、预留内存前、每块读取前后和完成文件复核后检查取消。此时取消会丢弃整份快照和部分摘要，
跳过解码、派生缓存和候选包写入。已经开始的内存分配、单块同步读取和单块摘要计算需要等待返回。

独立 PNG/JPEG 在派生缓存未命中时以及 glTF/GLB 贴图在解码时，都把当前导入的取消信号传到解码器。PNG 在处理数据块、每个 DEFLATE 块及
块内每 1,024 个 Huffman 码元、逐行滤波还原和去交错时检查取消。普通和渐进式 JPEG 在每个扫描块行、渐进式逆变换块行
和重采样输出行检查。取消时解码器释放中间缓冲区，导入器返回带有 `decodeTextureRgba8` 阶段信息的
`SourceImportCancelled`，跳过后续编码、缓存和候选目录写入。文件头探测、已开始的内存分配、单块复制或当前行处理仍须等待返回。
位图字体贴图不绑定此取消信号。

独立图片解码成功后立即释放内存中的源文件字节。纹理写入器先校验完整布局并预留最终容量，只初始化头和层级表。
导入 RGBA8 时按最多 1 MiB 追加基础层，每块前后检查取消。生成 mip 时从已写入的基础层读取像素，缩小后的各层直接写入最终载荷，
省去单独的缩小层缓冲区和复制。1×1 图片或关闭 mip 时只写基础层。取消时丢弃整份未发布的载荷，已开始的分配和单块复制仍须等到返回。
BC1 和 BC3 路径借用输入像素，临时保存缩小后的 RGBA8 层，压缩完成后释放临时数据，再把压缩块按层追加到最终载荷。
需要独立持有 mip 链的调用方使用 `buildTexture2DMipChainRgba8()`，返回值包含基础层副本，移动后仍可按偏移取得各层。

RGBA8 载荷和 BC3 压缩前的 RGBA8 临时数据都先预留整条 mip 链所需的输出容量。每个目标行开始前检查取消，
通过后只扩展并写入该行。首行前不再一次性清零所有缩小层。上一层像素在追加期间保持有效，整层写完才供下一层读取。
预留容量时分配器本身的耗时仍需等待。BC3 压缩时每个 4×4 块行开始前检查一次取消。自动选择 BC3 与显式指定 BC3 走同一条路径。
在这两步观察到取消会返回 `SourceImportCancelled`，丢弃当前纹理的临时数据，跳过派生缓存写入和候选包组装。

BC1 和 BC3 编码器按行读取每个 4×4 块，右边和底边不足四个像素时重复最后一列或一行。
BC1 逐行检查源 alpha，并对非相同的 RGB565 端点按值降序排列以使用四颜色模式。
相同端点仅使用不透明的选择器 0。BC3 的全透明块直接写入 16 个零字节。
其余块分别处理透明度和颜色。透明度相同或颜色端点量化到相同的 RGB565 值时，对应的选择器全部为零，省去逐像素匹配。
透明像素不参与颜色端点拟合，但在有多种候选颜色的块里仍按原始 RGB 选择颜色。距离相等时取序号最小的颜色。
这些规则保持压缩字节和派生缓存键不变。

独立音频和 recipe 中的 `audioclip … file … memory` 每次解码最多 4096 帧，逐块检查样本是否有限，
直接追加到预留头部的 AudioClip v2 载荷。已知帧数时一次预留空间，未知时按需增长，PCM 总量不超过 16 MiB。
每块追加前及解码结束时检查取消。中途取消返回 `SourceImportCancelled`，丢弃已追加的样本，跳过当前文件的缓存和候选包写入。
已开始的解码器初始化、单块读取和内存分配仍需等待返回。公开 PCM 写入接口和缓存回读仍独立检查所有样本。

写入和解析 MemoryPcm 载荷时，按 IEEE 754 单精度样本的指数位识别 NaN 和正负无穷，保留所有有限值的原始位模式。
启用 SSE2 的目标每组检查 4 个样本，只读取完整组。剩余样本和其他目标逐个检查。缓存回读的分块边界保持不变，
新包的类型校验仍从只读映射检查样本，不复用写入时的结果。

独立图片和音频共用派生缓存。命中时，校验包条目摘要、检查内存音频的 PCM 样本以及复制载荷时，每处理最多 1 MiB 就检查一次取消。
缓存缺失或损坏时重新烘焙，写入缓存前计算摘要和写临时文件也按最多 1 MiB 分块，关闭临时文件后在原子替换前再检查一次。
缓存目录不可写不影响正常导入。观察到取消时返回带有 `mediaPayloadCache` 阶段信息的 `SourceImportCancelled`，中断的读取不会触发重烘焙。
替换前中断只清理本次临时文件，先前的条目保持不变。取消请求与替换同时到达时可能保留已写完的缓存条目，管线不会因此发布候选。
已开始的内存分配、映射缺页、单块 IO 和原子替换仍须等待返回。

生成 RGBA8 的 sRGB mip 链时，首次降采样按标准 sRGB 曲线计算全部 256 个通道值对应的线性值。
后续各级和其他图片共享这张只读表。RGB 在转换到线性空间后按透明度加权，结果仍用原曲线重新编码。
Alpha 和线性纹理直接按线性值处理。此优化不改变纹理格式、导入设置或派生缓存键。

`unitOutputs` 保留请求顺序和原始路径。合并候选时，保留项可能排在重烘焙项之前，输出按 `UnitId` 匹配。
已有基线并完成探测的批次直接使用本次探测的标识，首次导入或基线失效时从请求计算标识。探测结果不跨批复用。

## 身份、视图与所有权

`AssetId` 是 Catalog 内的逻辑身份，不等于文件路径或 `ContentHash`。recipe 使用显式 canonical ID；media importer
与 glTF importer 都从 canonical source-root-relative locator 派生默认 ID，Editor rename 可为媒体保留既有 ID。
glTF Cooker 只允许显式指定首 mesh/material/prefab ID，其他输出及空 ID 使用统一的 versioned derivation，输入包含
`AssetKind`、output ordinal/channel 和完整 locator。Importer provenance/state 的 stable `ImportUnitId` 同样使用
canonical root-relative path。glTF、recipe 和多输出 unit 当前没有 rename map：重命名表现为旧 unit Removed + 新 unit
Added；使用 Source Import root 时移动工程根不会改变默认 output ID。

默认 output identity 的派生版本为 2。Recipe、glTF、Texture、Audio 的 importer 版本依次为 6、3、2、6。
Recipe 和 Audio v6 修正流式 Opus 尾部的时长，保留 AudioClip v2 格式。版本按导入器类型记录，
升级后首次重导入会重建所有旧版 Recipe 和 Audio 单元，包括不含流式音频的 Recipe 和 MemoryPcm 音频。
重建保留原有 AssetId 和导入设置。role tag 只用于稳定命名空间和 Material texture
dependency 排序，不代表数学上的无碰撞保证；重复 output owner 仍由 Catalog/source-import transaction fail closed。

`ContentHash` 用于确定性产物校验与非对抗性损坏检测。Hash 匹配后仍必须执行 wire bounds、schema、
kind/type 与 Catalog entry 对齐检查；它不替代包签名或信任策略。

生命周期类型：

- `CookedAssetView` / `CookedManifestView` 借用 caller-owned bytes；bytes 被释放、移动或修改后立即失效；
- `CatalogSnapshot` 与 `CookedAssetFile` 是 owning、move-only 对象；
- `AssetHandle` 是弱 generation lookup，不延长 CPU payload 生命周期；
- `AssetLease` 是 move-only 强引用，Lease 存在时逻辑 unload 进入 `UnloadPending`；
- `AssetSystem` facade 只允许 owner thread move，move 会保留稳定 `AssetStore`/异步请求状态；active `AssetLease` 与 detached async IO 可跨 facade move 继续工作。长期保存 `AssetSystem*` 的 Sprite/Mesh/Shader registry、`TileMapStream` 与 `Scene2DRuntime` 必须持有 `AssetSystemBorrow`，borrow 存在时 `canMove()` fail-closed，borrow 与 facade 必须在同一 owner thread 释放；错线程 Lease release 在访问 Store 前终止，见 [ADR 0058](adr/0058-asset-system-stable-borrow.md)。
- `Sprite2DBindingRegistry` 是按需稳定增长的 owner-thread owner；只借用 AssetSystem/device/可选 PMR，
  每个 Entry 唯一拥有 Texture2D `AssetLease`、`GpuTextureId` 与 binding。它为 packet-local Sprite ref
  维护 entry borrow count，active frame pin 清零前拒绝 retirement；成功 handoff 后 Entry 才清空；
- `Mesh3DBindingRegistry` 是按需稳定增长的 owner-thread owner；借用 AssetSystem/device/可选 PMR。Mesh entry
  唯一拥有 StaticMesh/SkinnedMesh `AssetLease`/`GpuMeshId`/binding，Material entry 拥有 Material `AssetLease`/binding，
  Texture entry 按 AssetId 去重拥有共享 Texture2D `AssetLease`/`GpuTextureId`；Material v3 writer 要求同一
  Material 内的 required Texture2D dependency 按 baseColor/MR/normal/emissive role 顺序严格递增且唯一，并要求
  alpha mode 明确为 `Opaque`、`Blend` 或 `Mask`；
- `GpuEnvironmentMapId` 是 RenderDevice-owned 聚合 GPU owner；一次拥有 diffuse/specular cubemap 与 BRDF LUT，
  三张 native texture 事务创建并以同一 generation validate/clear/retire。产品3D Resources 持有 Catalog 加载后的
  owning `CookedAssetFile`，State 上传并绑定唯一 GPU owner，失败回滚和 `onExit` 都显式 retirement；
- `TileMapStream` 持有 root/tileset lease 与 demanded chunk handle/lease；必须先把 `AssetSystem` 和 stream
  放到最终地址，再创建借用 `stream.map()` 的 collision adapter，且 stream 必须先于 AssetSystem 析构；
- `UploadTicketId` 标识持有 CPU 暂存副本的 ledger、槽位与代次。`submit()` 成功后进入 Pending，
  Null 路径的 `poll()` 转到 Ready，`retire()` 释放副本并让旧票据失效。真实 GPU 完成由 bgfx readback marker 证明。
  若上传尚未完成时票据被外部提前退役，下一次轮询把该资源置为 Failed，保留 CPU 数据供 `retryGpuUpload()` 使用。
  已完成资源的票据失效只清理跟踪记录。
- `AssetRetirementLedger` 只按 UploadStaging/GpuTexture2D/GpuMesh/GpuShader 记录
  `DestroyQueued`、`Retiring` 两种活动状态；完成后移除记录，纯 CPU logical unload 只由 AssetStore 记录。
  retirement 身份包含 weak Handle、kind 和精确 ticket/GPU generation；同一 CPU Asset 可有多个独立 GPU owner。
  `markRetiring/markReleased/cancel/contains` 接收精确 `AssetRetirementRecord`，不提供 handle/kind 模糊更新入口。
  `releasedTotal` 单独累计已完成次数，不保存无界历史身份；活动请求 enqueue 幂等，重复 completion/cancel 无副作用。
  `records()` 借用在任何 mutation 后均可能失效/重排；预留按峰值活动量摊销增长，不再逐次 `reserve(size+1)`。
  GPU 销毁仍由 RenderDevice 执行，回收诊断槽位不提前释放 Lease/pin。

Handle 不能持久化、不能手工构造，也不能跨 Store 混用。需要跨 Task、Audio callback 或未来 Render
submission 保留 CPU payload 时必须持有 Lease，而不是缓存 `tryGet()` 返回的裸指针。

### Sprite2D binding registry

`Sprite2DBindingRegistry::Create()` 必须在借用 `AssetSystem` 与 RenderDevice 的共享 owner thread 调用，并
验证容量（1..4096），使用调用方 PMR 一次性建立 entry storage。AssetSystem 与 RenderDevice 必须保持
最终地址并覆盖 registry 及已 handoff retirement pin 的生命周期；registry PMR 至少覆盖 registry。
该共享 owner thread 同时成为 registry owner；后续 register/retire/resolve 不增长 storage，全部在同一
线程调用。注册输入是当前 Store 的 Texture2D `AssetHandle` 与同一借用 RenderDevice 的
`GpuTextureId&`：registry 完成 handle/capacity preflight、取得 resident `AssetLease`，再调用
`createTexture2DBinding()`。任一 preflight/acquire/device failure 都保留调用方 GPU owner，临时 Lease
自动回滚且不发布 Entry；完整成功才把 Lease/GPU/binding 发布到 Entry 并清空调用方 handle。成功 key 在
该 device 实例 namespace 内从1起单调增长，retirement 后不复用；多个 registry 共享 device 时仍获得
distinct key。exact duplicate、同 AssetId 的另一 handle，以及同一 registry 已持有的 GPU texture 都是
ownership conflict；`GpuTextureId` 的 RenderDevice owner token 让 backend 确定性拒绝 cross-device handle，
可复制 handle 的跨 registry alias cleanup 仍由调用方唯一 owner 契约禁止。普通 `bindingKey()`
对 stale/unloaded Texture2D fail closed 返回0。

direct `setTexture2DBinding()` 的 caller-chosen key 与 allocator-managed key 共用 namespace；device
allocator 不追踪 direct key。registry 管理期间不得混用两种写入方式，否则 direct binding 可能被后续
allocator candidate 覆盖。

Sprite/Tileset resolve 不缓存 Cooked payload 指针：Sprite 输入若自身是 live Texture2D，直接查对应 Entry；若是
authored Sprite，则读取恰好一个 expected kind 为 Texture2D、flags 为 `Required` 的 cooked dependency。
`parseSpriteFromCooked` 同样检查这一条件。给 `makeSpriteRenderInput` 传入尺寸参考纹理时必须与该依赖的 AssetId 一致。Tileset 只走
后一条严格 dependency 路径。随后统一验证 registry 中对应 Texture handle/payload/binding。低层 `resolve*()` 返回 key/0；产品 extraction 使用 `intern*FrameResource()` 把同一
binding intern 到当前 packet，首次登记保留 entry borrow pin，同帧重复登记去重并释放重复 pin。
`retireTextureBinding()` 使用原 exact handle，因此 Store weak handle 已 stale 时仍能把 Entry 的 Lease/GPU
交给 `AssetSystem::retireTexture2D()`；active borrow、PMR/ledger 或 backend failure 都保留完整 Entry 供重试。
backend 接受后会先原子失效 GPU generation 并清除所有引用 binding，再由 completion pin 延长 Lease；
`retireAllTextureBindings()` 先全表 borrow preflight，再允许成功前缀提交。registry 析构要求所有 Entry
已经显式 retirement，否则 fail-fast。产品 State 只通过 registry retirement 关闭两张纹理，不再保留
第二份裸 GPU owner 或执行 direct unbind/destroy。Catalog reload participant 会先检查 active frame borrow，再为
Replaced Texture 上传并创建 replacement binding；Removed entry 只在全局 commit 后移除。prepare/其他 participant
失败保持旧 Entry，commit 后旧 owner 进入可重试 pending retirement。

### Mesh3D binding registry

`Mesh3DBindingRegistry::Create(assets, device, config)` 在共享 owner thread 上一次性建立 mesh/material/texture
三组固定容量 storage。`registerMeshBinding(handle, gpuMesh&)` 只有在 handle、容量、Lease acquisition 与
ownership conflict 校验通过，并由 `createMesh3DBinding()` 成功校验 GPU owner/live generation、创建 backend
binding 后才消费调用方 GPU owner。`registerMaterialTexture(handle, gpuTexture&)` 还会通过 backend
`validateTexture2D()` 做非消费 owner/live/generation 校验。任一路径失败都释放临时 Lease，并保留 GPU owner 与
backend 状态。Texture 按 `AssetId` 唯一注册，因此多个 Material 可引用同一 Texture owner。
`registerMaterialBinding(handle)` 从 Cooked Material
派生 factors 和 texture roles，要求每个 required dependency 都已有 live Texture owner，然后以单个 backend
bundle 原子发布并增加对应 texture reference count。材质四路共享同一套 owner/reference-count/reload/retirement
机制；emissive 缺少 resident GPU owner 时整份 material binding 失败，不降级为无贴图。默认 Texture owner
容量按每个 Material 四路计算，显式较小容量仍可用于确定不会使用全部通道的产品。

`internMeshFrameResource()` / `internMaterialFrameResource()` 分别登记 `Mesh3DGeometry` 与
`Mesh3DMaterial` descriptor。首次 intern 持有对应 Entry 的 frame borrow pin，同帧去重释放重复 pin；active
borrow 阻止 Mesh/Material retirement。Material retirement 先清除 backend bundle、释放本 registry 的 Material
Lease，再减少本 registry 的共享 Texture 引用；不卸载全局 Asset。有 live Material 引用的 Texture 不能退休。Mesh/Texture retirement 直接
调用 AssetSystem 的 lease-consuming transaction，backend/ledger failure 保留完整 Entry 供重试。
`retireAllBindings()` 先对全部 Mesh/Material borrow 做无突变 preflight，再按 Material→Texture→Mesh 顺序
提交；已成功前缀不会回滚，失败项及后续 owner 留待重试。Catalog reload participant 联合 prepare Mesh、Material
与共享 Texture；Material 新增的 resident Texture dependency 可占用 free/removed slot，所有 replacement bundle 成功后
才随 Catalog commit 发布。旧 Material→Texture→Mesh owner 按该顺序进入可重试 retirement。Registry 析构要求三组
Entry 与 pending retirement 全空。

## AssetSystem 状态流

```text
Queued -> Loading -> ReadyCpu -> UploadQueued -> ReadyGpu
                     |              |
                     +-----------> Failed

ReadyCpu / UploadQueued / ReadyGpu -- unload with live lease --> UnloadPending
UnloadPending -- last lease released --> generation erased / stale Handle
```

`AssetSystem::request()` 先按 Catalog DAG 生成 dependencies-first 计划并去重。配置 Task System 时，
IO worker 从当前包映射读取并校验，`pump()` 在 owner 线程按派发顺序提交已完成的结果。
任务队列已满时保留请求并累计 `ioBackpressure`。提交之前先为自动上传准备空间，分配失败时保留尚未消费的结果。
未配置 Task System 时走同步 IO。当前没有独立 CPU decode worker stage，不能把 `scheduleCpu()` 写成现状。

同步 `load()`、异步 `request()/pump()`、状态转换、Store publish/unload 都是 owner-thread API。协作取消会
丢弃迟到结果，但不能强制终止已经进入系统调用的文件线程。

可选 `AssetGpuUploadCoordinator` 在提交票据前准备跟踪空间。ReadyCpu 和 Pending 队列按顺序出队时使用游标并分批压缩。
小轮询预算会轮流访问票据，保留 Ready 副本时后续 Pending 票据也能推进。协调器析构会退役自己持有的票据，
将尚未完成的逻辑上传回滚为 ReadyCpu。它不负责释放同一个 ledger 上的其他提交。

Null 路径复制整份 cooked 文件，含头、依赖和 payload。`retireOnGpuReady=false` 时 Ready 仍占用槽位和暂存预算，
需取消或退役后才归还。`UploadLedgerFull` 表示暂时背压，队首资源回到 ReadyCpu，下次 pump 再试。
`stagingBudgetBytes=0` 关闭字节预算，超大文件只允许在空 ledger 中单独提交，以免一直无法上传。
实际的 bgfx 纹理和网格上传使用 `RenderDevice` typed upload 和 key binding；handle-based `AssetSystem::retireTexture2D` /
`retireGpuMesh` 会先 acquire `AssetLease`，把 lease 转入 render completion pin；保留 CPU 驻留与
AssetId lookup。Texture2D 与 GPU mesh 均提供 `AssetLease&` + 对应 GPU generation handle ref overload：
只有 backend 接受 retirement 后才消费两个 owner；owner-thread、kind/store/state、PMR payload allocation、
ledger 或 backend 失败都保留输入供重试。仅 GPU 退役时 Store 仍保持原 CPU 驻留状态；若调用方另外执行
`unload`，才进入 `UnloadPending` 并在最后一个 lease 释放后进入 `Unloaded`。
GPU 账本内存预留在 backend 调用前完成；GPU 实例退役不取消独立的 Null staging。同步 backend 可以在
retirement 调用内完成 completion，pin payload 的 Lease 延迟到本次 owner 交接完成后释放。

RenderDevice 必须覆盖有 live GPU pin 的 AssetSystem 生命周期。`AssetSystem::drainGpuRetirements()` 与析构
执行有界 drain；若 backend 已在普通 present/shutdown 中 exactly-once 释放 pin，AssetSystem 只根据 ledger
清除非 owning device 指针，不再调用 stopped device。失败的 render retirement 不消费 pin、取消 ledger
记录，AssetHandle 仍可用。

## 当前 Typed Cooked Payload

| 领域 | 已有 schema/parser/writer |
| --- | --- |
| 2D | `Texture2D`、`Font` v1、`Sprite`、`SpriteAnimationClip`、`Tileset`、`TileMap` v3 root、`TileMapChunk` v1、`NavigationGrid2D` v1、`Fx2D` v3、`Prefab2D` v1 |
| 3D | `StaticMesh`、`SkinnedMesh`、`AnimationClip3D`、`Material`、`Prefab`、`EnvironmentMap` |
| Audio | `AudioClip` v2 MemoryPcm float32 或 EncodedStream Ogg Opus |

SpriteAnimationClip 唯一当前格式为 schema v2：32-byte header、12-byte frame（sprite dependency index、
正有限 duration、event 区间）与 8-byte notify event（非零 u32 tag、u16 定点 normalized offset）。offset 是
**帧内**归一化位置，因此改帧长会带着事件一起移动；上限为每帧64个、单 clip 16384个事件。v1 payload 直接
以 `UnsupportedSchema` 拒绝，不做双读或迁移。

recipe 语法为 `spriteanim <id> <mode> <frame>...`，其中
`frame := <sprite-id>:<duration>[#<event>...]`、`event := <tag>@<offset>`。tag 可写 `0xDEADBEEF` 或标识符
（按 FNV-1a 32 哈希成非零 u32），offset 可写 `0.75` 或 `25%`。同帧事件按 offset 升序存储，等值时保留
authoring 顺序，所以 cook 结果确定。typed view 会同时校验 payload 与 Cooked dependency contract，产品
sample 再在 Asset/Scene 边界把 Sprite 解析成 Animator 所需的 `SpriteRenderer2D` 帧。

TileMap 当前唯一 root typed payload 为 schema v3：按 authoring 顺序保存 tile/object layers；layer/object ID
必须 map-wide 非零唯一；layer 与 object 都有 visibility，name/properties 使用 strict UTF-8。tile layer 只保存
按 `{chunkY, chunkX}` 严格排序的非空 chunk ref，缺失坐标表示已知空块；object layer 仍保存
point/rectangle。`layerAt()/findLayer()`、`chunkRefAt()/findChunkRef()`、`objectAt()/findObject()` 和 property
lookup 返回 borrowed view。旧 schema v1/v2 均不兼容。

工具侧 `TileMapAuthoringDocument` 让 root v3 与全部非空 chunk v1 作为一个 bounded、可撤销 revision 发布；
`deriveTileMapChunkAssetId()` 由 AssetFormat 提供唯一稳定派生实现并同时被 Cooker/Editor 使用。Cook preview 直接包装
canonical root/chunk payload 为正式 Cooked artifacts，不生成 editor-only wire format，也不增加旧 schema 兼容路径。

`TileMapGameplaySpawnPlan::Build()` 从指定的 visible object layer 生成 owning、bounded 的游戏出生记录。调用方提供
archetype name 到 game-owned `u32` ID 的唯一映射；hidden object 被跳过，visible object 必须具有可解析的 archetype
property，结果按 stable object ID 排序并记录 source document revision/layer ID。未知 archetype、重复 name/ID、记录容量
或分配失败都不返回半份 plan。`generateTileMapGameplay()` 先完成 plan 与 game-owned encoder，再以一次
`World2DAuthoringDocument::replace()` 发布 gameplay schema/version/bytes；任何前置失败保留 current revision 和 undo/redo。

工具侧 `SpriteAnimationAuthoringDocument` 同样只持有当前 SpriteAnimationClip v2 canonical payload 和 required Sprite
dependency stream。Timeline 的帧 CRUD/重排/时长/模式各发布一个 bounded revision；Cook Preview 直接包装为正式
SpriteAnimationClip Cooked artifact。EditorApp 只在 Asset/Scene integration 边界把 Sprite `AssetId` 解析为 weak handle
并交给 `SpriteAnimator2D`，3D workspace 不创建第二套动画资源 owner。

每个非空块是独立 `AssetKind::TileMapChunk` schema v1，保存 parent TileMap `AssetId`、layer ID、chunk
坐标、边缘实际尺寸、非空计数和 row-major cells。parent ID 内嵌在 payload，而不建立 chunk→parent
dependency，避免 parent→deferred chunk 图形成环。TileMap root 对每个 chunk 使用
`Required|Deferred` dependency；普通 root load 只 eager 加载 Tileset 链，chunk 只在被明确 request 时进入
Store。

recipe 必须使用 `tilelayer/objectlayer/property/row/point/rectangle/objectproperty/endlayer/endtilemap`
组成显式 block；历史 `tilemap` 后直接跟裸 `row` 的格式会失败。Cooker 当前用固定16×16切分，只为
非空块生成确定性 chunk asset/ref；recipe name/key/value 当前是不含空白的单 UTF-8 token。package
validation 要求恰好一个 eager `Required` Tileset dependency，所有 root chunk ref 与
`Required|Deferred TileMapChunk` dependency 一一对应，并检查 chunk parent/layer/coord/extent、非空计数
及每个非零 tile localId；任一步失败都不会发布 `catalog.pck`。

`TileMapStream` 是固定容量 owner。调用方每帧按
`updateDemand -> AssetSystem::pump -> commitReady` 推进；load/retain margin、request budget 和 resident
capacity 都在 config 中有界。需求移出 retain window 时可取消 Queued/Loading 请求或 detach/unload
Resident chunk。desired load window 单独超过 capacity 时 failure 不改变旧 active set；retain window 只是
optional cache，overflow 时按最近一次成功 demand update 的 recency 自动淘汰，读取 API 不 touch。同一 chunk 的多份
demand 聚合最高 priority；本轮尚未 dispatch 的新请求按 `priority desc -> layerId -> chunkY -> chunkX` 消费 request
budget。priority 不重排、取消或抢占已有 Requested/Resident slot，因此不会伪造底层 IO preemption。
`TileMapInstance` 对引用但未驻留的访问返回
`TileMapChunkNotResident`，重新 attach 会分配新的 residency generation，dirty cache 因而不会把旧
resident 数据误当成 cache hit。

`buildTileMapNavigation2DData(map, config, resource)` 位于 Asset 模块，但返回 Tina::Navigation2D-owned
的唯一当前 immutable grid 数据。solid tile layer 只把 Tileset
`MaterialSolid` cell 设为 blocked；可选 exact full-material-flags rule 把 tile 映射为 `[1,16]` traversal
multiplier；可选 object layer 只匹配 visible Rectangle 的精确
property key/value，并按实际相交 cell 栅格化。引用 chunk 未驻留、layer kind/rule 错误、标记对象不是合法
Rectangle 或分配失败时不返回半份结果。该转换不修改 TileMapInstance，也不把
Navigation 数据写回 TileMap。独立 `NavigationGrid2D` v1 使用32-byte header + row-major flags/cost tables；
recipe `navigation2d`、typed parser 与 package validation 已接入，产品可用
`loadNavigationGrid2DDataFromCooked()` 直接建立 immutable data。Editor `Navigation2DAuthoringDocument` 从当前
TileMap revision bake bit-exact payload，以 fresh authoring overlay 发布 Catalog；Source Import baseline 保持独立，
TileMap 后续修改会显式把 bake 标为 dirty。产品 State 决定 Grid/Pathfinder 容量与重建时机。详见
[2D 导航](navigation2d.md)。

`LocalizationTable` v1 一个 cooked asset 承载**一个 locale**，故运行时切语言是换 asset 而非改写表。
recipe 动词是 `localization <id> <localeTag> <stringsFile>`，字符串放在**外部 `key=value` 文件**里而不是
inline —— recipe 分词器 `splitWs()` 按空白切分，而本地化文本几乎必然含空格；给分词器加引号会改掉其余
每个动词的词法，而且译者内容本就该在译者能编辑的文件里。文件语法：`#` 注释、空行忽略、`\n`/`\t`/`\\`/`\=`
转义、值内可含未转义 `=`（只认第一个作分隔符，故 URL 与格式串可直接写）；**key 侧 trim 而值侧不 trim**，
因为结尾空格可能是有意的（如 `label=生命值: `）。按 key hash 排序由 cooker 承担而非作者：wire 要求严格
升序，而 hash 序与字母序无关，让作者排就是让他排一个看不见的数。重复 key 与 64-bit hash 碰撞都在 cook
期拒绝，而不是让其中一条在运行时静默遮住另一条。runtime 侧经 `Asset::loadLocalizationCatalogFromPayload()`
（`include/tina/asset/LocalizationTableLoad.hpp`）建立 `Localization::LocalizationCatalog`；容量默认按本表
精确取值，显式给的更小值 fail closed 而不被放大。cooker 与 runtime **共用 `Core::stringKeyHash`**，两份
实现会让表结构完好而每次查询静默 miss。**一处已知不一致：** runtime 的 `AbsentTextOffset`（「key 在表里
但本 locale 无翻译」）**不可能来自 cooked payload**，因为 wire 校验拒绝 `textOffset > textBytes`；想留空的
locale 应授权空值，它会成功解析为空串而非 `MissingText`。

`Prefab2D` v1 的 payload 是 current-schema World2D snapshot（单根、空 gameplay、禁止嵌套 PrefabInstance2D）。
recipe 动词 `prefab2d <id> <snapshotPath>` 校验并收集依赖。World2D 用 `PrefabInstance2D` 引用它，
`instantiateWorld2DSnapshot` 展开实例。详见 [ADR 0068](adr/0068-prefab2d-catalog-instances.md)。

`Fx2D` v3 固定 268 bytes，要求恰好一个 required Sprite dependency。recipe `fx2d` 的39个 authored values
完整描述 Particle capacity/count/seed/stable-key、位置/速度/寿命/尺寸/颜色/旋转/排序，以及 Trail
capacity/lifetime/width/stable-key/UV/颜色/排序；parser 校验 finite range、capacity、reserved 字段与 dependency
对账。`Fx2DAuthoringDocument` 保存 canonical payload并提供 bounded replace/Undo/Redo；Scene factory 将解析结果
创建 ParticleSystem、initial burst 与 Trail，不取得 Sprite Lease。三份颜色分别是 start/end/trail 的
`ColorTransform`，每份32 bytes；recipe 对应三个 token 都是 `mR,mG,mB,mA,aR,aG,aB,aA` 八个逗号分隔
float（无空格），不接受旧 packed integer。旧版本文件直接拒绝，源 recipe 必须使用当前颜色格式。

`AssetKind::Shader` 已有公开 typed payload（`include/tina/asset_format/ShaderPayload.hpp` schema v5）、
`tina_assetc --shader-source` cooker，以及 Sprite2D 产品消费闭环：`Asset::uploadShaderFromCooked` 把
cooked 词汇映射到 `IRenderDevice::createShader`，`Scene::SpriteRenderer2D::shader` 经成对的
shader/uniform resolver 被 extraction intern 成 `FrameResourceKind::Shader` / `ShaderUniforms`
（当前 World2D snapshot schema v9 持久化该 `AssetId`，uniform 值属 registry binding 不落盘），bgfx 在 submit 前 fail closed（缺 program / 缺 uniform binding / 未声明的 author
uniform 一律 `InvalidFrameResource` 或 `ShaderNotFound`，不再静默回落到引擎 fragment）。作者
uniform 上限 16；反射表仍是 64，因为引擎 `tina_mesh3d.sh` 自己声明了 32 个。可交付消费者是
`samples/2d_custom_shader`（两相 `u_pulse` 像素差 + 引擎对照精灵的 2×2 象限采样）与
`samples/2d_shader_materials`（同一 program、三套独立 uniform binding）。`ShaderKind::Mesh3D`
同样是完整通路：共享 `validateShaderUploadDesc` 接受它，`MeshRenderer3D::shader` 与
`SkinnedMeshRenderer3D::shader` 经**同一对** shader/uniform resolver intern 成 packet-local ref，
`RenderMesh3DItem`/`RenderMesh3DBatch`/`RenderSkinnedMesh3DItem` 都携带该 ref 对（蒙皮 item 不
batch，故 ref 挂在 item 上）。一份 cooked Mesh3D fragment binary 同时链接刚性与蒙皮 vertex
stage，因此没有独立的 SkinnedMesh3D kind，作者也只 cook 一次。绘制契约见 [Render](rendering.md)
的「Mesh3D 自定义 fragment」。Sprite varying 的第二个 float4 保存加色通道。OpenGL 目标使用 GLSL 330。旧 Shader 必须从源重新编译，通用 `asset Shader` 只接收当前格式且不超过 16 MiB 的 payload。

`AssetKind::Font` 现在是手绘 bitmap font 的 typed schema v1：`BitmapFontPayload.hpp` 保存 glyph/kerning/page metrics，
page 顺序与 required Texture2D dependency 的 AssetId 升序一致。`bitmapfont <id> <source.json>` 一次 cook
Font 与所有 PNG 页；Cooker 对 source 页重排并重映射 glyph.page。纹理必须 single-level sRGBA8、Point/Clamp。
`parseBitmapFontFromCooked` 返回 owning metrics/IDs，`loadBitmapFontAtlasFromCooked` 校验所有页并复制 CPU 像素；
Catalog stage/full validation 也核验依赖、尺寸、格式与总64 MiB像素预算。`FontBindingRegistry` intern 同一份
metrics/atlas，UI 与 `BitmapText2D` 共用。Scene 与 UI 的消费及 JSON 例子见
[位图字体](bitmap-fonts.md)。FreeType/MSDF 仍是另一种来源的现有 UI adapter，不解析手绘字模。

glTF 和 GLB 的单个 `TRIANGLES` 图元可以超过 65,535 个顶点，无需为 16 位索引手动拆分模型。导入器在读取外部缓冲区前
逐图元累加顶点数和索引数，每份文档的预算分别为 1,048,576 和 4,194,304。无索引图元按顶点数计入索引预算。
每个图元的索引数须为 3 的正整数倍，每个索引须小于该图元的顶点数。
MikkTSpace 拆分顶点后也要满足单个网格的顶点上限。

StaticMesh v3 固定为 P3N3T4UV2 + UInt32 三角索引，不携带运行时 layout 分支；SkinnedMesh v4
复用该布局并额外携带最多 256 joints、inverse bind、每顶点固定 4 influences（joint index/weight 均为 U16），以及每 joint 64B
UTF-8 name 块（无条件存在，不由 header flag 选择）。两种 mesh 的 header 前 36 字节布局一致，
包括 `flags`/`reserved0` 和显式 shader override 标记；各自校验自己的 SchemaVersion，skin 字段从 offset 36 开始。
AnimationClip3D 当前唯一 schema v2 只接受 joint target 的 LINEAR/STEP track，并写入与 SkinnedMesh bind
layout 完全对应的 canonical skeleton signature；可选 notify event 按 `(timeSeconds, eventTag)` 严格排序，最多4096项，
旧 v1 直接拒绝。glTF authored `TANGENT`
优先，具备 NORMAL+UV 但缺 tangent 时由 PRIVATE MikkTSpace 生成，缺 NORMAL/UV 的 primitive 显式失败。
Material v3（48B）保留 `UnlitBaseColor` model 身份，携带 `baseColor` RGBA、`metallicFactor`/`roughnessFactor`、
`doubleSided`、显式 `Opaque`/`Blend`/`Mask` alpha mode、`alphaCutoff` 与线性 `emissiveFactorR/G/B`，以及可选
Texture2D dependency 标志（baseColor / metallicRoughness / normal / emissive，AssetId 在 Cooked deps 中按 flag 顺序）。
`parseMaterialFromCooked()` 同时要求外层 asset type version 与 payload schema 为 3，required Texture2D 依赖
数量必须与四个 role flags 精确对应；旧 v1/v2、额外或缺失依赖、错误 kind 与 optional 依赖全部拒绝，不保留兼容读取。

- `alphaCutoff` 默认 0.5，finite 且非负；glTF 允许大于 1，因此不能擅自 clamp 到 `[0,1]`。Mask 的裁剪条件为
  合成 alpha `< alphaCutoff`，不走 Blend 排序；主绘制与阴影须使用同一裁剪条件。
- glTF `emissiveFactor` 每个分量须在 `[0,1]`，可选 `KHR_materials_emissive_strength` 为非负有限值，cook 时
  相乘写入不设 1 上限的线性 radiance。缺少 factor 时保持黑色，即使存在 emissive texture 也不擅自改为白色。
- baseColor/emissive 纹理 RGB 以 sRGB cook，MR/normal 以 Linear cook，GPU 只做一次对应解码。MR/normal/emissive
  不使用源图 alpha，因此在各自 role-local pixels 中将 alpha 置 1 再生成 mip；不修改共用的 decode cache，避免
  污染 baseColor/MASK coverage。相同 image+role 跨 Material 复用输出身份，同一图片用于不同 role 时保留独立身份。
- 当前支持 `TEXCOORD_0` 与 identity UV transform；未实现的非零 UV set 或非 identity `KHR_texture_transform`
  明确失败，不用错误的 UV 静默导入。AO、normal scale 与完整 UV transform 仍属后续语义切片。

上述 wire、glTF、typed validation、registry、主绘制、三类灯光 static/skinned 阴影，以及 Editor/独立产品
的 alpha/四路依赖消费已接通。MASK recipe 支持 `[alpha] [alphaCutoff] [textureId]`，cutoff 仅用于 Mask，
末尾 canonical texture ID 先于数字识别。当前 Shader schema v5 的引擎 Mesh3D 入口负责 MASK/emissive/输出变换，
旧二进制需重新 cook。编译/测试证据与真实 GPU 或 Editor 导入视觉验收分别记录，不互相替代。

Prefab v5 在每个 node payload 中直接保存 Mesh/Material `AssetId`、Camera/Light、可选 Physics3D 和 Animation3D
描述，Cooked dependency 保存按 `AssetId` 排序去重的完整 mesh/material/clip 引用集合，不再通过 dependency
位置推断 node identity。animation dependency 必须是 AnimationClip3D，旧 v4 直接拒绝。alpha mode 是唯一 pass intent；baseColor alpha 与纹理 alpha
参与着色/混合或显式 Mask 裁剪，不通过内容猜测 pass。当前既有 Opaque3D/Transparent3D 已采样 baseColor/MR/normal/emissive、
应用 material factors，并从 World DirectionalLight3D/PointLight3D/SpotLight3D 发布逐帧有界
4+8+8灯 snapshot；point/spot influence sphere 在容量检查前按 PerspectiveCamera3D frustum cull；
static/skinned transparent draw 与 opaque draw 都使用 vertex tangent TBN 和 Cook-Torrance GGX；transparent
不进入 shadow caster，但继续作为 receiver 消费 direct light、shadow 与 IBL。EnvironmentMap v1 使用32B
little-endian header，diffuse/specular 为 RGBA16F cubemap、specular 要求完整 mip 链，BRDF LUT 为 RG16F；Runtime
不做 convolution，只上传 cooked bytes 并以 intensity/world-Y rotation 绑定 split-sum IBL。固定4级联 directional CSM、
单 SpotLight/PointLight shadow、startup-only shadow extent，以及
Opaque3D→Transparent3D→Sprite2D→UI 的确定性 pass scheduler 已完成。glTF importer 的实际限制见
[3D 产品架构](game-3d.md)。

## 文件与安全边界

- Catalog root、manifest relative path 和派生 object path 必须是有效 UTF-8，拒绝 NUL、绝对 manifest
  path 与 `..` 逃逸；
- 所有 size/count/offset multiplication 在分配和访问前检查 hard limit 与溢出；
- Manifest entry 按 AssetId 严格升序，依赖范围必须完整、无 gap/overlap，依赖 kind 必须匹配；
- full package validation 每次最多持有一个 Cooked file，并强制 parse、ContentHash 与 Catalog 对齐；
- `cookAndStageCatalogPackage()` 只在此前不存在的私有 root 写入，并在返回前强制完整验证；验证成功后通过
  AssetSystem root 切换发布。`publishCatalogPackage()` 原子替换单个包，旧 reader/view 保留旧映射；
- `cookAndStageIncrementalCatalogPackage()` 把 baseline clean object 逐字节复制到 fresh stage，并只 cook dirty
  request；clean/dirty ID、平台、依赖图、TileMap 跨 unit 引用与完整 package validation 任一步失败都不触碰 live root；
- glTF/GLB 主路径与 percent-decoded 外部 URI 必须是 strict UTF-8 且不含 NUL；外部 URI 拒绝 scheme、
  绝对/rooted path 与 `..`；
- 主文件、外部 buffer/image 均只从一次打开的 handle/fd 读取内存快照。外部文件以打开后的最终路径
  校验必须严格位于主文件最终 authoring root 下；root 内 symlink/junction 可用，逃逸链接失败；读取前后
  还校验文件 identity、size 与 write/change time，Windows 打开期间不共享 write/delete；
- glTF 当前 hard limits 包括主文件和每个外部文件 64MiB、外部 buffer 总量 256MiB、外部 image 文件
  总量 256MiB、cgltf live memory 384MiB、accessor logical bytes 256MiB、单图/全部 decoded RGBA8
  64MiB/256MiB，以及 buffer/view/accessor/mesh/primitive/material/image/texture/scene/node 上限；所有
  range、count、乘加与 Prefab/Texture 输出扩展在分配或访问前检查，失败不生成可发布的半份 request；
- Runtime 仍不得直接打开任意源 URI，只消费验证并原子发布的 Cooked Catalog。

## 当前限制与下一步

- owning `RenderFramePacket` 的 present-return CPU completion 不承担 GPU retirement；Texture2D/GPU mesh/EnvironmentMap
  已改走独立 readback marker。通用 GPU submission fence 仍未提供；
- `ASSET-002` 已完成 manifest OS watcher hint、revision polling、immutable Catalog change planner、fresh staging
  package 生成/验证、resident CPU Handle/Lease migration、Sprite/Mesh active GPU owner participant transaction，以及
  current-only source import metadata/planner、真实 importer provenance capture、validated state commit、多 unit mixed
  fresh-stage executor 与 all-clean 零改写复用。watcher/revision/reload/baseline acceptance 仍由 host 显式编排；通用
  Asset cache/LRU、Bundle/Patch 与 network Asset 是独立后续项；
- glTF/Texture/Audio 默认 output ID 已统一为 versioned canonical root-relative locator 派生；旧 importer
  metadata 会因 contract version mismatch 进入 full recook，不能静默复用旧 output。request-only glTF API
  因没有 authoring root 仍使用 lexically-normalized locator；`ASSET-ID-001` 的 Editor Product 证据尚待补齐；
- UI Image/Icon/NineSlice 已接入资源链：retained tree 只保存 AssetId/图片元数据，Runtime 使用
  move-only root-scoped resolver registration，在当前 frame packet 中按 `(root, AssetId)` 去重
  resolve/pin，并复用 Sprite/UI 共用 `Texture2D` kind/binding；Canvas NineSlice 展开后的1..9个 quad
  继续命中同一 resolve/pin cache，不新增 `UITexture`、IconAsset 或第二套 atlas owner。产品资源失效、
  视觉/尺寸矩阵与 `ui_image_nineslice_v1` benchmark 证据均已关闭，见 [UI 框架设计](ui-framework.md)与
  Accepted [ADR 0023](adr/0023-ui-extensibility-style-paint-motion.md)；
- TileMap streaming 已提供固定容量 Camera/layer priority demand、稳定的新请求排序、取消/卸载与 retain-window
  demand-recency LRU；Editor root/chunk authoring、bounded undo/redo、viewport brush、cook preview 与 game-owned
  gameplay spawn generation 已完成。开发期不规划旧 TileMap schema migration；
- Editor project workspace/空目录创建基础 API 已完成 strict UTF-8 root 隔离、物理/reparse 校验与 identity-safe rollback；
  Project `New` 已完成空 current-schema Catalog 包原子 publish + reopen/typed validation；Project `Open`、下一安全帧
  live Catalog/project switch，以及 Editor source-import fresh-stage/reload/单一 pointer commit/reopen 产品流程均已完成；
  Windows 使用系统 dialog，Linux 私有 adapter 使用 `zenity` 并在缺失时回退 `kdialog`。Linux 定向编译与真实 helper
  产品门禁完成前，项目产品流程仍为 InProgress；
- Navigation2D 的 runtime-derived/Cooked immutable weighted grid、动态 blocker、确定性四向/对角 A*、Editor bake
  与 fresh authoring overlay 已闭环；`Asset::PhysicsNavigationSync2D` 提供显式 Physics2D→Navigation2D 动态 blocker
  同步，Cooked 数据只包含静态 Tile solid，Navigation 不反向生成 Physics collider；
- 密码学包签名和通用跨平台 Cooker 的扩展仍需独立设计与验收。Font typed v1 与 Shader v5 的源码消费面
  见上节；位图字的实际像素/交互效果仍应独立验证，不以 CPU 契约或编译成功冒充视觉证据；
- Linux 当前 tip GCC13/Clang22（含 sanitizer）复验已由 `TEST-001` 关闭；可选 Wayland/真显示器是独立扩展。

构建与直接 GoogleTest 命令见[构建说明](building.md)和[测试说明](testing.md)；公开契约与第三方隔离见
[公开 API](public-api.md)。
