# ADR 0073 — Owner-managed Gameplay Runtime 能力

- 状态：Proposed
- 日期：2027-01-01
- 相关决定见 [0048](0048-navigation3d-voxel-volume-boundaries.md)、[0054](0054-gameplay3d-scene-runtime.md)、[0058](0058-asset-system-stable-borrow.md) 与 [0065](0065-demand-grown-runtime-owners.md)

## 背景

Runtime 已有 World、AssetSystem、AudioEngine、Navigation 和输入/固定步边界。缺失的玩法能力集中在生命周期协作处。
在每个游戏里重复实现会导致 scene candidate 被过早发布、pool 删除外部 child、同步播放用错误的 World 或缓存失效不透明。
自动创建全局 Scene、Audio 或 Network service 则会绕开 EngineHost 与 IGameState 的组合边界。

## 决定

1. Runtime::SceneStack 由 IGameState 持有。依赖通过 AssetBundles 排队并取得 lease，再在隐藏的候选 World
   中 Populate、publish transforms，完整成功后提交。Replace 清除非 persistent 的 committed scenes 和 pending loads，
   Additive 保留当前场景，Persistent 在 Replace 期间继续存在。Unload 未提交的 entry 只取消该 consumer。
2. AssetBundles 是 AssetSystem 的 owner-thread facade。它排队 catalog dependency plan，按 priority 和插入顺序
   admission，单次 pump 只驱动共享 IO 一次，并明确持有 ready payload 的 AssetLease。LRU 只考虑由该 manager
   首次请求、当前无 lease 且没有 group 引用的 handle。Catalog patch 要求无 live group。
3. GameComponents<T> 是 World 外、由游戏 owner 持有的 typed 数据表。EntityObserver 在显式 poll 点合并结构变化；
   TransformHistory 在模拟 owner 的固定步后捕获；PrefabPool 仅登记本次 instantiate 的 generation ID，despawn
   用确定列表删除，让外部子实体按 World 的 destroy contract 存活。这些类型不为 World 注册第二套组件后端。
4. Navigation3D 保留不依赖几何 mesh 的 voxel volume，也增加独立的 indexed-triangle NavigationMesh3D utility。
   两类数据不自动互转；triangle path、caller-owned follower 与 neighbor steering 不创建世界级 crowd、Scene 或 Physics state。
   Gameplay3D::SpatialIndex3D 由调用方 rebuild，会发布 pending transforms 并按 World render revision 失效；
   MeshLodController3D 只替换 renderer 里的 weak handles 与 submesh，不 pin 资产。
5. Spatial audio 只将 caller 提供的 listener/emitter 转为 attenuation、pan、Doppler pitch 和 occlusion gain，
   并写入 caller-owned AudioEngine voice。Scene2D runtime 明确验证 emitter 和 World 属于同一 owner，不保留全局 listener。
6. Replay、prediction 与 replication 是 transport-neutral 的 owning value containers。Reconcile 从 authoritative state
   重放未确认输入；完整 replicated snapshot 以 monotonic sequence 替换集合。它们不序列化数据、不发送包，且不承诺
   跨编译器或 CPU 的浮点模拟确定性。

## 结果

游戏从 IGameState 明确持有场景、资产、导航、音频和网络状态。异步资源没有越过 SceneStack 的候选提交边界，
索引与 generation storage 有可观察的失效和清理契约。调用方仍负责加载策略、World/manager shutdown 顺序、输入采样、
导航与物理协调、网络 wire schema 和固定步分派。新增接口由 GameSDK 导出，header isolation 与各模块 GoogleTest 覆盖。

本 ADR 尚待 maintainer 审阅。已落地能力与当前统一 gate 结果见 [RUNTIME-GAMEPLAY-FOUNDATION-001](../backlog.md)。

## 被拒绝方案

- 新增全局 SceneManager、AudioListener 或 NetworkClient 会破坏显式 owner 和多实例测试。
- 直接向 World 引入第二套游戏组件 registry 会让结构生命周期在两个存储处产生歧义。
- 把 render cache、LOD 或 navigation agent 绑定进 authored wire schema 会改变场景格式并把产品策略固定在 AssetFormat。
- 由网络容器隐式选择 transport、序列化、rollback policy 或物理确定性会扩大本次 owner-side primitives 的责任。
