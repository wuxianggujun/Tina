# 核心 Runtime 扩展：Windows 验证记录

本批接续 Runtime/Game SDK foundations，只处理核心。UI、Editor、Prefab wire schema 和 Luau 均未修改。
原 0.7～1.0 全路线尚未完成，不能用本批结果替代产品、跨平台与发行验收。

## 实现范围

- TaskScheduler 窄 capability；TaskGroup IO/CPU 共用 barrier；StateTaskScope 向 Asset/Save/DNS 提供受限调度。
- SceneStack 拆出实现、加载阶段、Populate 失败重试与重入保护；AssetBundles 按 group 隔离失败。
- RenderUploadQueue 的优先级/count/bytes 预算、实际 render upload、Lease/GPU owner 与 registry/retirement 事务。
- Physics3D hull/triangle mesh/compound、双向碰撞过滤、query category、线性 CCD、运动学目标、
  Fixed/Point/Distance/Hinge joints；形状与关节构造拆到私有文件。
- 集成回归覆盖 scoped IO→Catalog→Scene→PrefabPool/components→Save 与取消，
  缺失资源组隔离、GPU 失败重试及真实 solver 约束。

## 验证状态

Windows x64 Debug 使用专用 Null/Jolt tree `out/build/windows-msvc-vnext-physics3d`，configure 与六个目标
的增量 build（`tina_tests`、`tina_asset_tests`、`tina_physics3d_tests`、`tina_gameplay3d_tests`、
`tina_save_tests`、`tina_network_tests`）均退出 0。未构建或运行 UI/Editor/sample/视觉 gate，SDK 本身仍包含
UI 静态库，因为 Runtime/GameSDK target graph 依赖它。

统一测试 runner 结果保存在 `artifacts/core-runtime-extensions-20270102/attempt-2-unified/summary.json`。
Asset 556/556、Gameplay3D 5/5、Network 169/169、Physics3D 25/25、Save 47/47 通过，均为 0 skip。
`tina_tests` 共 791 项，其中 786 通过，5 项失败。失败来自五个 `EngineHostRunTest`，均在初始化 UI 菜单时
返回 `UI Menu configuration or contract is invalid`，或因 UI 初始化过早失败而产生的错误码/帧调用次级断言。
这些是另一个会话中的 UI 合同变更影响，当前会话未修改 UI。排除这五项后直接运行同一 executable，786/786
通过，JSON 为 `artifacts/core-runtime-extensions-20270102/core-excluding-ui-cases.json`。
新增 scoped scheduler/SceneStack 定向回归 12/12 通过，已包含在以上 786 项内；Asset 集合确认 2 项
CoreGameplayIntegration 与 4 项 RenderUploadQueue 用例全部执行并通过。

Core 类型检查扫描 2062 个源文件，0 violations。`git diff --check` 通过。DOC-002 扫描 160 个文档、
38 个 configure preset、42 个 build preset 与 170 个 target，0 errors，另有 3 条既有 UI coverage probe 警告。
完整测试 JSON、日志、源码 hash 与每个进程状态留在上述 artifacts 目录。

## 明确剩余

复杂形状、关节、过滤与 CCD 尚未进入 Prefab/Scene bridge 的 authoring schema；这需要独立数据格式迁移，
不能将 Runtime API 的可用性理解为 Editor 已可编辑。GPU Uploaded 不是 GPU completion fence。
多摄像机/RTT 完整产品编排、Occlusion/HLOD、自动导航烘焙/crowd、HRTF/DSP、Luau、
完整网络同步与跨平台发行仍须按原路线分批实现或验收。跨 CPU 确定性、性能、installed consumer、
产品运行和真实交互不在本次无窗口模块回归结果中。历史 Accepted ADR 理由未重写，Proposed 状态未擅自提升。
