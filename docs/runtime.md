# Runtime 与 Frame Pipeline

`SceneStack` 的实现已移入 `src/runtime/SceneStack.cpp`。`loadStatus(key)` 区分 Loading/Ready/Active/Failed，
并附带依赖进度或错误码。Populate 返回失败或抛异常时只销毁候选，已运行场景保持；同 key 的 `commit()`
可重试 Populate。commit/unload/trim/pump/begin 拒绝重入修改，回调析构期间只暴露已移除节点后的有效 map。
Persistent 场景不被 Replace 清除。状态任务的受限 IO capability 见 [Task System](task-system.md)，
真实 GPU 上传预算与 registry 移交见 [资源](resources.md)。验证范围见 [核心扩展记录](evidence/core-runtime-extensions-windows.md)。

本文描述当前 `tina_runtime` 与 `Tina::Desktop::CreateEngine`。未完成扩展（如通用 GPU submission fence、
多 World/editor orchestration）见 [Backlog](backlog.md)；已落地 stack/packet 能力见下文「当前结论」。

## 当前结论

- `GameStateEnterContext`、`FrameUpdateContext`、`RenderSceneExtractionContext`、`UIUpdateContext` 的
  `primaryWindowMetrics()` 返回已提交 `Platform::WindowMetricsSnapshot` 的值拷贝。可保存值，不可保存 Context；
  Headless 返回空，suspend 的 framebuffer 0×0 不被逻辑尺寸替代。快照含 `safeInsets`（系统栏/刘海，逻辑单位；
  桌面为零）。主窗口 UI layout 用完整 logical extent 作为 viewport，并把 `safeInsets` 加上软键盘遮挡作为
  root content padding，不再把键盘高度从 viewport 高度里减掉。全屏 Overlay 背景要铺到屏幕边缘时设
  `overlay.anchorToBorderBox`。新 State 在首次 UI layout 前即可读取当前窗口
  metrics，渲染提取也可在下层 State 暂停更新时使用当前尺寸，见 [ADR 0056](adr/0056-resource-residency-and-window-snapshots.md)。

- `EngineHost` 是唯一非全局组合根；`run()` 只能在创建线程调用一次。外部驱动的 `start()`/`tick()` 是它的
  等价替代（同一帧函数体），二者互斥，见下文「外部驱动」。
- `EngineConfig::shadowMapExtents` 在任何 module factory 前校验，并一次性传播到 independent 或
  WindowSurface `RenderDeviceCreateParams`；设备生命周期内不可热改。`renderDrawCallCapacity` 配置后端提交存储的
  启动预留量，`renderMsaaSamples` 配置多重采样，两项均在创建时确定。`renderVsync` 设置初始值，之后由栈顶
  State 通过 `FrameUpdateContext::displaySettings()` 热改。
- `IGameApplication` 只通过 `createInitialState()` 创建首个 State，并在已提交游戏结束时接收
  `onShutdown()`。`createInitialState()` 是 Game SDK 里唯一的纯虚钩子——没有起始 State 的
  Application 无从运行；`onShutdown()` 默认空实现。
- Runtime 持有私有 `GameStateStack`（定容 8）；初始 State 经 onEnter 成功后 push。
- `FrameUpdateContext` 提供 `requestPush` / `requestPop` / `requestReplace` / `requestPolicyChange`：
  每帧最多一个 structural command，在 Frame Update 与 extract 之间唯一 commit；enter 失败只丢
  candidate（不 onExit），栈保持。pop 空栈产生 `RunExitReason::GameStateStackBecameEmpty`。
- `GameStatePolicy` 在 enter 成功后采样；`requestPolicyChange` 更新栈顶 committed policy。
  帧阶段按栈 **自顶向下** 调度（见下节 policy 语义）。structural command 仍仅栈顶可排队。
- `IGameState` 承担 `fixedUpdate()`、`updateFrame()`、`extractRenderScene()` 与 `updateUI()`。
  `IGameState` 的**每个**钩子都有默认实现（相位返回 `success()`、`onExit()` 空、`initialPolicy()`
  返回不阻断任何相位的 `{}`），所以最小可用 State 只重写它关心的那一个相位。
- Runtime 唯一 `ActionMapper` 使用 unified digital/analog binding；只有栈顶 State 可在
  `FrameUpdateContext` 中排队下一 mapping frame 生效的 rebind transaction。
- Runtime 已组合 Clock、Platform、Task、Render 和可选 Audio；AssetSystem/World/Physics2D 仍由
  产品 State 或样例显式持有，不是 `EngineHost` 模块。
- Desktop 使用 GLFW、bgfx、有界 TaskSystem（含 ADR 0017 交互 CPU 默认）和 backend-neutral `AudioEngine`。
- Desktop 可选择跟随系统 Dark/Light；Runtime 私有 coordinator 在 owner-thread UI Update phase 消费
  `SystemColorSchemeChangedEvent`，保持当前 density 并事务切换 canonical Theme；event-stream reset 批次不应用。
- Null/测试图可以显式注入 Headless、DisabledTaskSystem、NullRender 和无 Audio 组合。

Legacy `Application`、`SceneManager` 与 `Tina.exe` 已删除；禁止恢复 Singleton、Service Locator 或
第二套主循环。

## 创建与启动事务

`EngineHost::Create()` 先校验 `EngineConfig` 的配置、预留与预算，再构造 Runtime 内部 builder/mapper。
模块创建顺序为：

```text
Diagnostics
  -> MonotonicClock
  -> Platform
  -> TaskSystem
  -> optional AudioEngine
  -> WindowSurface lease/snapshot (windowed only)
  -> RenderDevice
  -> publish primary window (windowed only)
```

任一步失败都返回 `Result` 并按对象所有权逆序回滚，不发布半初始化 Host。GLFW/native surface 与 bgfx
只存在于私有 adapter；Runtime 公共头只看到 Tina 类型。

`run()` 的启动事务为：

```text
IGameApplication::createInitialState
  -> IPlatformBackend::initialPrimaryWindowMetrics
  -> bind primary UIContext, or explicit Headless unavailable
  -> IGameState::onEnter through phase-scoped UI capability
  -> sample IGameState::initialPolicy
  -> commit startup UI layout/hit snapshot
  -> pushCommitted initial State onto GameStateStack
  -> publish the committed stack
```

`PrimaryWindowUITreeUpdater::beginBuildTransaction()` 在 `onEnter()` 与 `updateUI()` 当前 epoch 内提供固定 node
budget 的 move-only component transaction。底层事务由 Runtime capability state 持有，因此事务失败、reset、
析构或 phase abort 都会回滚完整 retained subtree；活动事务逃逸 callback 时，phase finish 先回滚，再返回
`BuildTransactionInProgress`。成功 commit 后只保留普通 retained nodes，不存在跨帧 component wrapper。

候选 State 在提交前失败时先取消并 join 其任务，再销毁；不调用其 `onExit()`，也不调用 Application `onShutdown()`。
提交后，无论正常退出还是 Runtime 失败，State `onExit()` 与 Application `onShutdown()` 各执行一次。

## Platform 生命周期订阅

`PlatformEventSubscriptionConfig::initialSubscriberReserve` 仅控制首次预留（默认 64，0 合法），不限制订阅数量。
每份 callback 由独立共享 owner 保持地址稳定；slot 表可在 callback 中增长，不搬走正在执行的 callable。
每个事件开始时准备并捕获本事件的 activation-order 列表，因此本事件内新增订阅从下一个事件开始接收，退订立即跳过。
回调异常返回结构化错误；递归 dispatch 仍拒绝。token reset、dispatcher shutdown/move replacement 在销毁旧捕获前
先发布 inactive/closed/新 owner 状态，捕获析构重入不会访问半更新状态。dispatcher SPI 的 `reservedSubscriberSlots()`
报告当前空间，不是上限；Platform 输入流/事件帧本身的背压与容量不因订阅表增长而取消。

## 外部驱动：`start()` + `tick()` + `stop()`

`run()` 拥有循环，适合桌面；但 iOS 由 `CADisplayLink` 回调交付帧，形态相反。[ADR 0032](adr/0032-mobile-platform-contract-boundaries.md)
的 D3 选择把帧驱动权交给调用方，而不是在 iOS 后端内部倒转（那需要第二个线程、每帧信号传递，以及把渲染
提交 marshal 回主线程——反而违背它要保住的「poll 线程 == 渲染线程」契约）。

`start()` 执行上面那份启动事务并提交首个 State，随后 `tick()` 推进恰好一帧：

```text
start(app)                    -> Status，失败走回滚；超时保留 Stopping
tick(app) -> nullopt          -> 这一帧结束，run 继续
tick(app) -> RunExitReason    -> run 已结束，teardown 已在该次调用内完成
tick(app) -> failure          -> 不再推进帧；isStopping() 为 true 时仍需 stop(app)
stop(app) -> success          -> teardown 完成
stop(app) -> timeout          -> 保留 owner，稍后在同线程重试 stop(app)
```

两条路径共用同一帧函数体（`tickOnce()`），因此可观察序列完全一致，
`EngineHostTickTest.ExternallyDrivenFramesMatchRunExactly` 逐事件比对二者。

约束：`start()` 与 `run()` 互斥（任一方消耗唯一一次 run 预算，顺序无关）；`tick()` 必须在 `start()` 成功后
调用；报出 exit 或 failure 后不再推进帧。失败后先检查 `isStopping()`；为 true 时 Application 与 Host 都必须
保持存活，直到 `stop(app)` 成功。`run()` 返回的 shutdown timeout 同样可通过 `stop(app)` 重试。
全部调用和 `isStopping()` 查询必须在创建线程上。

## 当前帧顺序

与 `src/runtime/EngineHost.cpp` 一致：

```text
Platform poll
  -> validate frame id/capacity/source sequence and WindowSurface revision
  -> monotonic timing + FixedStepAccumulator plan
  -> Platform lifecycle dispatch
  -> select primary UIContext
  -> UI input routing/default action against previous committed hit snapshot
  -> ActionMapper applies queued rebind, then maps with UI consumption/claims
  -> 0..4 fixedUpdate (stack top-down; suppressed Action if blocked by above)
  -> updateFrame (stack top-down; only top may queue stack commands)
  -> commitPendingGameStateCommands  // after frame, before extract
  -> Audio completion pump
  -> RenderFramePacket begin
  -> RenderScene begin/extract/commit (stack top-down)
  -> updateUI through root-scoped capability (stack top-down)
  -> UI layout/hit/paint/semantics commit (+ optional UIA publish)
  -> UI DisplayList + optional R8 Glyph atlas view
  -> attach packet resource table/pins + RenderDevice::submitFrame
  -> present when the surface is active, then complete CPU frame pins (else completeSkipped)
  -> latch presented Camera2D for next-frame world picking
```

Tracy Profile 构建会为整帧与主要阶段发布稳定的静态 zone，包括 Platform poll/event dispatch、输入
route/mapping、State 命令提交、Audio completion、UI layout/DisplayList 构建以及 Render submit/present。
四类 State callback zone 位于真实的 top-down dispatch 内，因此每个实际执行的 State 都有独立 zone。
None 构建中这些 annotation 完全编译消失；profile capture 只用于定位阶段与 callback 热点，不替代
benchmark baseline。

Fixed simulation 默认 60 Hz，单帧最多追赶 4 步。真实 delta、接受/拒绝的真实时间、variable
`updateDelta`、丢弃的 simulation delta 与 interpolation 分开记录。Simulation Action 只在目标 fixed
tick 消费一次；0 步帧不丢 edge，多步追赶不重复消费。Frame Action 只进入 `updateFrame()`。

`requestExitAfterFrame()` 会完成当帧 extraction、UI、submit 和 present 后退出。主窗口 close 是
Platform poll 的不可取消退出分支，在任何新游戏回调前停止。

## State 栈与 `GameStatePolicy`

Runtime 私有 `GameStateStack`（定容 8）。相位 `forEachDispatch` **自顶向下**访问；某层
`policyBlocksBelow(phase)` 为真则不再调用更下层。

| Policy 字段 | 作用 | 注意 |
| --- | --- | --- |
| `blocksFixedUpdateBelow` | 截断下层 `fixedUpdate` | — |
| `blocksFrameUpdateBelow` | 截断下层 `updateFrame` | 下层即使不跑，栈命令仍只有顶层可排队 |
| `blocksRenderBelow` | 截断下层 `extractRenderScene` | 暂停层可设 `false` 以继续画底层世界 |
| `blocksUIUpdateBelow` | 截断下层 `updateUI` | **不**挡当帧 UI 指针/IME route（route 在栈 dispatch 前） |
| `blocksGameplayInputBelow` | 不截断 fixed/frame 回调 | 下层收到 `SimulationActionSnapshot::suppressed` / `FrameActionSnapshot::suppressed`（空 held/edge）；栈顶永不被此 helper 压制 |

`blocksGameplayInputBelow` 与 `blocksFrameUpdateBelow` **正交**：可只冻输入仍跑下层动画，也可停回调仍保留真实 Action 形状（由 Host 在 dispatch 时选择 real vs suppressed snapshot）。

产品证据：`samples/2d_tilemap_bgfx` 的 `PauseOverlayState` 使用
`blocksGameplayInputBelow` + 多数相位阻断 + `blocksRenderBelow = false`。

栈命令提交点：`updateFrame` 之后、`extractRenderScene` 之前唯一 commit。enter 失败只丢 candidate、
不调用其 `onExit`，原栈保持。pop 至空栈 → `RunExitReason::GameStateStackBecameEmpty`。

## 输入、UI 与世界点击

Platform transition、UI route result 与 Gameplay Action 是三层独立数据：

1. `UIInputRouteProducer` 按原始 ordinal 路由 Pointer/Keyboard/Gamepad/Text/IME；
2. UI 发布 transition consumption 与 continuous-control claim；
3. `ActionMapper` 只处理未被 UI 接管的输入（产出完整 snapshot）；
4. Host 在 stack dispatch 时按 `gameplayInputBlockedForDepth` 决定是否换成 suppressed snapshot。

`InputActionMapConfig::bindings` 是唯一 Action 配置。Digital 和 Gamepad Axis 都映射为浮点 value；axis
依次经过 value-mode 归一化、gameplay deadzone 外重映射与 scale。多个物理 source（包括多个已连接
Gamepad generation）按 `SumClamped` 或 `StrongestMagnitude` 合成，snapshot 通过 `value()` /
`isActive()` 暴露结果。UI consume/claim 会取消对应 gameplay source，并使 digital 抑制到真实 release、
axis 抑制到 neutral/deadzone。

物理控件通过预建索引扇出到全部绑定，每条边按设备 generation 保留独立 source；Action 通过反向索引
合成自己的所有 source。配置统一调用 `InputActionMapConfig::validate()`：允许一控件多 Action，不允许
同 Action 重复 pattern，全部 8 个 pointer 槽可用。一个物理事件暂存完所有贡献后才逐 Action 发布一次；
世界拾取失败恢复本事件全部 source，容量溢出只 reset 对应 domain。单指 cancel 仅取消该指的全部边，
不取消其他手指、键盘和手柄。取消批次先批量回收所有受影响 Action 的 pending 事件，再重建各自的
取消/值变化，避免容量判断依赖遍历顺序。帧热路径复用预分配索引/事务存储，见 [ADR 0060](adr/0060-input-binding-fanout.md)。

Button、Checkbox、Slider、RadioButton、TextEdit、ScrollView、Dropdown/Popup 与虚拟 ListView/TreeView
的当前默认行为在 UI route 阶段完成，早于 Action Mapping。Tab/Shift+Tab、Enter/Space/KeypadEnter、
Gamepad South/D-pad 与集合导航已有控件路径。UI-004 已完成 committed Focus Scope、显式 focus、topmost
Modal barrier/焦点恢复与持久 Primary Pointer Capture；capture 在 Up、cancel、节点失效或 Modal scope
变化时按契约释放，并在需要时沿原 committed ancestry 合成一次 `PointerCancel`。

平台 accessibility adapter 不合成物理输入；它通过 owner-thread `UIAccessibilityAction` seam 执行
Focus/Invoke/Toggle/SetRangeValue/SetTextValue，并复用正常控件 callback 与事务失败语义。Windows UIA
已接入 Invoke/Toggle/RangeValue/Value patterns；Narrator/Inspect 人工金标由 UI-002 跟踪，Linux AT-SPI
由 UI-002-LINUX 跟踪，二者仍是开放证据。

未被 UI 消费或 claim 的任一已绑定 Pointer transition 可以形成带 `WorldPointerSample` 的 Simulation
edge。坐标使用 last-presented Camera2D 与对应 surface revision 锁存；跨 0 步帧延迟消费时不会用新
Camera 或 resize 重算。

运行时 rebind 不暴露 mapper owner。只有栈顶 `FrameUpdateContext` 返回 phase-local
`InputActionRebinding`；`begin()` 进入 `Capturing`，`commit()` 接受 `RebindOptions`，显式
`RejectConflicts` / `Share` / `Swap`，Swap 必须指定 `swapBinding`。Reject 返回全部冲突 ID 的借用 span，
到下一次 begin/commit/cancel 失效。成功进入 `Queued`，下一次 mapping frame 原子应用；未变边不取消。
`cancel()` 可取消 Capturing 或 Queued transaction；
capture 绑定的 `GamepadId` generation 在 disconnect，或 raw reset 后不再存在时，以
`DeviceDisconnected` 结束，不迁移到新 generation。

## Phase Context 与借用寿命

Context 本身都是 callback-only：

| Context | 当前能力 | 失效点 |
| --- | --- | --- |
| `GameStartupContext` | EngineConfig、Platform event subscription facade | `createInitialState()` 返回 |
| `GameStateEnterContext` | Platform subscription、primary UI root builder、`IRenderDevice&` | `onEnter()` 返回 |
| `FixedUpdateContext` | timing、Simulation Action、可选 Audio borrow | `fixedUpdate()` 返回 |
| `FrameUpdateContext` | timing、Frame Action、可选 Audio、退出请求；仅栈顶可借用 rebind facade 与 `IRenderDevice*` | `updateFrame()` 返回 |
| `RenderSceneExtractionContext` | phase-local `RenderSceneWriter` + packet-local `FrameResourceSink` | `extractRenderScene()` 返回 |
| `UIUpdateContext` | root-scoped UI updater | `updateUI()` 返回 |
| `GameStateExitContext` | stop cause、runtime failure、`IRenderDevice&` | `onExit()` 返回 |

Context、writer、resource sink、span、RenderScene view、UIDisplayList view 与 Glyph atlas view都不得跨回调保存。
Platform subscription token、UI listener token、`UIRootOwner`、AssetLease 等明确 RAII owner 可以按各自
契约保存；它们不能反向保活 Runtime Context。

`renderDevice()` 是唯一的例外，因为它借的是 **host-lifetime** 的东西而非 phase-local 的：
`EngineHost::Create` 对空 device fail-closed、`stopCommittedGame` 跑完全部 `onExit` 才
`shutdown()` 模块、native rebind 不重建 device 实例（[ADR 0034](adr/0034-native-surface-rebind.md)），
所以地址在整个 host 生命周期稳定。State 可以在 `onEnter` 记下这个指针，交给没有 phase context 的
成员函数（析构、GPU 释放 helper、`updateUI()` 里的帧捕获）使用；不能在 host 析构后使用，也不能放进
比 host 活得久的对象的析构函数里。Frame 相位返回可空指针而非引用，是因为下层 State 若拿到完整设备，
就能在上层运行时退役它正在采样的资源；该门控与 `displaySettings()` 同一个 `depthFromTop == 0` 判断。
Enter 不设门控：候选正在成为栈顶。详见 [ADR 0046](adr/0046-render-device-borrow-in-phase-contexts.md)。

## 提交与失败语义

- Platform frame、RenderScene 和 UI snapshot 都先校验/构建，再单点提交；失败不发布半份 view。
- UI routing 读取上一份 committed hit snapshot；当前帧 `updateUI()` 的结果在 Render 前提交，并从
  下一帧开始参与输入命中。
- `RenderFrame` 当前携带 submit-call-local 的 packet resource table、World Scene、UI DisplayList 与 Glyph atlas borrow；
  backend 必须在 `submitFrame()` 返回前同步消费，不能保存指针。
- packet 在 extraction 前开启；extraction/UI/submit/present 的所有失败都 abandon，suspended skip 使用
  `completeSkipped()`。cross-packet/stale/wrong-kind `FrameResourceRef` 在 table resolve 时 fail closed。若
  persistent failure 使 abandon 失败，Runtime 记录 `runtime.lifecycle` 后 fail-stop，不能继续 State teardown。
- 渲染提交返回错误时，EngineHost 结束本次运行并进入关闭流程，包括 `TransientBufferCapacityExceeded`。
  bgfx 设备在瞬态几何超限后保留原帧号，直接调用设备的集成方可以修正输入后重试。EngineHost 当前不会重试或跳帧。
- 所有 Sprite2D extraction 通过当前 Context 的 resource sink intern texture binding；同帧跨
  World/TileMap/Particle/Trail 重复资源由 packet 去重，游戏不得缓存 sink 或 ref 到下一帧。
- suspended surface 返回 `SkippedSuspendedSurface`，Runtime 不调用 `present()`。
- active surface 在 `present()` 成功返回后关闭 submission ticket 并释放 FramePin；该时点只结束 CPU
  借用，不声明 GPU 已执行完成或 Asset 已物理退役。
- 游戏回调和 factory 抛出的普通异常在边界转换为结构化 Error；owner-thread 违规和序列回退有明确错误。

## 关闭顺序

依据 [ADR 0053](adr/0053-retryable-host-shutdown.md)，先 abandon 当前 RenderFramePacket，再关闭所有 State 的任务接收。
未提交候选与整个 committed stack 的 generation 一次性失效，所有 scope 都收到取消后才开始等待。

```text
StateTaskScope join (candidate + committed states)
  -> TaskSystem worker drain/join
  -> candidate destruction (no onExit)
  -> State onExit/destruction (top-down)
  -> Application onShutdown (only after startup commit)
  -> UI owner / Platform dispatcher
  -> AudioEngine
  -> RenderDevice
  -> TaskSystem destruction
  -> Platform
  -> MonotonicClock
  -> Diagnostics
```

主窗口 UIContext 在 Render、Task、Platform 与 Clock 之前于 owner thread 销毁。Task 未 join 前不得
释放其可能访问的 owner；错误线程销毁带 native 资源的 Host 会终止进程，而不是冒险制造 UAF。

`shutdownDeadline` 必须 finite 且大于0；每次停止尝试的所有 scope join、TaskSystem join 与 Audio realtime
quiesce 共用一份剩余时间预算。用户退出回调与 Render shutdown 不计入预算，因此不声明整个 Host teardown
有硬实时上界。State/Task 超时发生在退出回调之前，不销毁 State、scope、UI 或 backend；Audio 超时发生在
退出回调和 UI teardown 之后，但保留 application identity 及 Audio/Render/Platform module owner。
两者均返回 `ShutdownDeadlineExceeded` 并保持 `Stopping`；重试不重复取消 generation 或退出回调。
调用方不能在 `isStopping()` 为 true 时销毁 Host/Application；Host 析构和尚未发布 owner 的 Create 回滚仍是
fail-stop 硬边界。不会 detach、强杀 worker 或转移到隐藏的全局 owner。

## 已落地 vs 后置

| 项 | 状态 |
| --- | --- |
| `TASK-001` Desktop 交互 CPU 默认 `max(1, hw-1)` | Done；工厂 `cpuWorkerCount=0` 仍为 IO-only |
| State 栈 / structural commands / 四相位 `blocks*Below` | Done |
| `blocksGameplayInputBelow` → 下层空 Action snapshot | Done（Host dispatch，非 ActionMapper 内） |
| `blocksUIUpdateBelow` 仅挡 `updateUI` | Done；不回改当帧 UI route |
| `2D-INPUT-ADV` unified digital/analog Action + transactional rebind | Done；本轮测试结果以最终验证记录为准 |
| `RenderFramePacket` + `FramePin` + packet-local `FrameResourceRef` table + present-return CPU ledger | Done；资源表固定容量/同帧去重，旧 ref 在 complete/skip/abandon 后 fail closed；Texture/Mesh/EnvironmentMap retirement 使用独立 backend marker |
| `RUNTIME-SHUTDOWN-DEADLINE` bounded Task shutdown + Host-enforced TaskSystem deadline | Done；Task invalid/timeout/retry 与 Host Task-shutdown deadline/death tests 已通过 |
| Runtime 拥有 AssetSystem/World | 否；仍由产品 State/样例持有 |
| 通用 Event Queue、多 World/editor orchestration、pass scheduler | 未做；需 ADR/Backlog 后开 |

验证命令与 sample 证据边界见 [测试说明](testing.md)，公开契约见 [Public API](public-api.md)。
