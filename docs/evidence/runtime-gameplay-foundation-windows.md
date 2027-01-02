# Runtime / Gameplay foundation Windows 集成验证

日期：2027-01-02。范围为 `RUNTIME-GAMEPLAY-FOUNDATION-001` 与此次变更直接涉及的
Core / Math / Asset / Scene / Audio / Animation3D / Gameplay / Navigation / Network / Render / UI 模块。

## 源码与配置

- 基础能力提交：`2c744ad332c0c17bea88c590e6f2a63c92abed94`。
- 本轮修复：2D sprite cursor 删除、遗漏的 World-aware fixed update 声明、SpatialIndex3D 的 ADL 歧义，
  以及 Scene3DRuntime 对同一 World 中独立 Prefab 实例的联合调度。
- 复用常驻树 `out/build/windows-msvc-vnext-bgfx-product-2d`，Debug / x64-windows / MSVC 14.50。
- Physics2D、bgfx、FreeType、UIA 已启用；Physics3D 未启用。
- 直接执行 GoogleTest，不使用 CTest；不启动 Editor、sample、smoke 或视觉/产品 gate。

## 集中修复

首次构建暴露了未限定 Math 同名函数的 ADL 歧义、Scene2DRuntime 实现缺声明，
以及 UI ProgressBar geometry helper 的命名空间遗漏。第二轮补充暴露 vector erase
要求 SpriteAnimator2D move-assign 的问题。第三轮推进到测试链接时发现 header-isolation
文件错误定义 `main()`：同一 executable 中会重定义入口，也可能绕过 GoogleTest 入口。
已统一移除九个隔离编译文件中的入口，使用项目公共测试 main，集中修复后重新构建。
Network 测试随后暴露缺少 `<array>` include，补齐后只继续构建失败与尚未完成的五个目标。
ProgressBar 的一行修正已由并行 UI 提交 `a49b09c6` 收录，不在引擎修复中重复提交。

2D sprite cursors 改用 list，移除失效 generation 不移动其余 animator。
3D 联合推进在模拟前拒绝重复 runtime 和重叠 entity generations，允许独立实例共享 World。
新增回归覆盖十万次生成/回收、Prefab 外部 child 保留、共享 Box2D solver 的单次 step，
以及删除动画绑定与实体槽复用后的 generation 隔离。

构建期间并行 UI 提交 `3ff36889` 更新了三个头文件。两个可能在更新前读取头文件的
UI 翻译单元已通过刷新源码时间戳要求增量重编；源码文本未改变。最终以稳定源码指纹
与完成后的 executable hash 限定测试结果。

最终 Gameplay3D 夹具修正后的单目标构建曾中断，没有编译错误或成功退出记录；
确认无残留进程后重试。重试时并行 UI 会话正在修改布局和控制 recipes，触发 CMake
重新生成与 UI 依赖增量编译。这些 UI 修改不属于本次引擎提交，早前 UI 结果也不覆盖新修改。
随后 UI 修改再次触发生成，为避免追赶持续变化的源码，主动终止本轮 PID 22036 及其子进程。
该次 CMake/vcpkg 中断日志不算新的源码编译失败，也不算成功构建。

本轮引擎源码在成功构建 `j-02a5mc` 后没有再修改，仅调整 Gameplay3D 测试断言。
最终通过已有 `tina_gameplay3d_tests.vcxproj`、Debug/x64、`BuildProjectReferences=false`
只编译/链接测试，复用该成功构建的 `Tina.lib`，不重新生成或编译并行 UI。
复用前后的 SDK archive hash 另存本地证据；这一结果只覆盖本轮引擎，不覆盖正在修改的 UI。

## 结果

15 个相关测试目标已完成 Debug 编译与链接。首轮 `debug-01` 中，12 个目标通过，
Asset 与 Gameplay3D 各有一项失败；UI 在 300 秒墙钟限制后超时，没有完整 GoogleTest JSON，
因此该轮总状态为失败，不能记为全绿。

AssetBundles 排队时没有给 dependency plan 提供必需的 PMR，导致有效 Catalog 请求被拒绝；
修复为显式提供仅用于本次排队规划的 scratch resource，Group 仍拥有复制后的 ID 与大小。
Gameplay3D 的 LOD 测试夹具没有给 AssetStore 提供必需的 PMR，已补齐寿命覆盖 store 的 resource。
集中修复后仅重建 Asset、Gameplay3D 和直接消费 AssetBundles 的 Runtime/Core 测试目标。
第二轮 Asset 全部通过后，Gameplay3D 才继续到此前被夹具失败挡住的 LOD 断言：
默认 1 米 hysteresis 在距离恰好 `10 + 1` 米时保持原等级，原测试错误地期待降级。
测试已覆盖 11 米保持、12 米降级、9 米保持及 8 米升级，保留实现的双向滞回契约。

UI 首轮日志有 216 项 OK，仍在逐项推进至 UIDialogTest，未取得完整结果；1109 项的全量 UI 回归
仍待独立诊断执行耗时并完成。当前没有据此认定 UI 死锁，也没有放宽超时后宣称通过。
本轮引擎收尾不重复启动长时间 UI 全量回归；UI 保持未验收。

| 测试目标 | 项数 | 本轮结果来源 |
| --- | ---: | --- |
| tina_animation3d_tests | 43 | debug-01 通过 |
| tina_asset_format_tests | 165 | debug-01 通过 |
| tina_asset_tests | 550 | debug-02 通过 |
| tina_audio_tests | 100 | debug-01 通过 |
| tina_gameplay2d_tests | 1 | debug-01 通过；2D runtime 行为另在 Physics2D 目标覆盖 |
| tina_gameplay3d_tests | 5 | debug-03 通过 |
| tina_math_tests | 120 | debug-01 通过 |
| tina_navigation3d_tests | 44 | debug-01 通过 |
| tina_network_tests | 169 | debug-01 通过 |
| tina_physics2d_tests | 85 | debug-01 通过 |
| tina_render_bgfx_tests | 159 | debug-01 通过 |
| tina_render_scene_tests | 114 | debug-01 通过 |
| tina_scene_tests | 224 | debug-01 通过 |
| tina_tests | 786 | debug-02 通过 |
| tina_ui_tests | 1109 已列举 | debug-01 超时，无完整报告 |

非 UI 的 14 个目标共 2565 项，分轮全部通过。表中通过项均为本次直接运行得到，退出 0，且无 skip、disabled、
failure 或 error；不是一份覆盖最终所有并行修改的全仓全量通过声明。原始结果保留 executable
SHA-256、开始时间、PID 和源码指纹。

最终 test-only build 退出 0，0 warnings、0 errors；`debug-03` 退出 0、5/5。
复用 SDK 的 SHA-256 前后一致：`92b8c7d9d04263b0bb04a66af26d07a4f769a4c34d7c36c122cede002851c98a`。

## 与上一会话规划的对照

上一会话给出的是从动态游戏世界到 1.0 稳定发行的建议路线图，并非本批功能的完成清单。
本批实现的是 owner-managed foundations，不能据此宣布全部路线图完成：

| 方向 | 本批已落地的范围 | 仍需推进的范围 |
| --- | --- | --- |
| 动态世界 | GameComponents、EntityObserver、PrefabPool、共享物理世界联合调度、generation 回归 | 真实游戏中动态生成、动画、物理、音频与资产回收的组合验收 |
| 场景与资源 | SceneStack 候选提交、Additive/Persistent/Replace、AssetBundles 优先级与缓存回收 | 真实换关、GPU 上传与失败恢复的消费闭环；纹理 mip/mesh 流式管理 |
| 物理与角色 | 现有 2D/3D runtime、动画图/root motion 接线与 TransformHistory | Jolt 启用配置的当前基线验收；Mesh/Convex/Compound、CCD、Joint 等后续能力 |
| 场景规模 | 调用方重建的 SpatialIndex3D BVH 与 Mesh LOD 工具 | 多相机、遮挡剔除、HLOD、世界分区与固定负载性能证据 |
| 导航与音频 | indexed-triangle NavMesh、follower/steering、空间音频参数计算 | 自动导航烘焙、完整 crowd、HRTF/DSP 与真实设备声音验收 |
| 网络与回放 | 拥有数据的 Replay/Prediction/ReplicatedSet 容器 | wire schema、发送、完整游戏同步与 rollback 集成；不保证跨 CPU 浮点确定性 |
| 脚本与发行 | 脚本仍为 Proposed；本批有 Windows Debug 模块证据 | Luau 正式运行时、installed SDK consumer、Release、跨平台与性能验收 |

下一阶段优先完成一个真实 Game SDK 消费闭环：加载关卡、动态生成/回收、切换关卡、保存重进，
把已有 API 串起来并记录资源基线；随后按真实阻塞推进 Physics3D 与大场景能力。
这不把新的产品运行或跨平台 gate 视为已授权执行。

## 证据与限制

本地原始证据目录为 `artifacts/validation/runtime-gameplay-20270102/`，
包含源码指纹与每个测试 executable 的新鲜 JSON、日志、hash 和退出码。大日志不提交。

本轮不验收 Jolt Physics3D、跨平台、Release、SDK 安装消费、实际设备音频、
真实窗口/读屏、性能与跨 CPU 浮点确定性。ADR 0073 保持 Proposed。

## 资源收尾

- `buildTree`：未创建临时树。常驻 `out/build/windows-msvc-vnext-bgfx-product-2d` 保留，
  构建中首次测量 12214483985 bytes，最终 12300584749 bytes（8061 files）；不执行全量清理，
  保留原因是后续核心增量构建。回收删除字节数为 0。
- `process`：主动终止重复生成的本轮构建树；测试全部退出。确认只剩闲置且父进程已退出的
  PDB helper 30024 后停止它。最终查询 cmake/MSBuild/cl/link/vcpkg/mspdbsrv 与 tina_*tests 均为 0。
- `container/volume/image/agent`：本轮没有创建，未执行跨平台容器门禁，也未派生 agent。
  不据此声明机器上其他会话的容器、镜像或 agent 全部释放。
- `cache`：未创建本轮专用一次性 cache；保留现有 vcpkg/编译基础设施。共享 cache 全局占用未盘点，
  不声明已清空或释放。
- 原始证据保留在上述 artifacts 目录，末次测量 3999221 bytes（53 files，后续提交检查可能增加少量记录）。
  源码指纹确认本轮引擎源码未漂移；并行 UI 的修改及新文件保留在工作区，不进入本轮引擎提交。
