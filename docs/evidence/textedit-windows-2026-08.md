# TextEdit Windows 验证记录（2026 年 8 月）

以下结果只适用于当时的工作树。当前的验证方法见[测试与验证](../testing.md#text-001-多行--grapheme--windows-ime-矩阵)。

### 2026-08-16 原 Windows 工作树定向复验

在 `codex/tina-vnext-runtime` 的常驻 `windows-msvc-vnext-bgfx` Debug build tree 上，对未提交的
`TEXT-001`、`UI-MOTION-002`、`ASSET-SEC-002` 与 SDK package 相关改动执行了增量构建。`tina_tests`、
`tina_ui_tests`、`tina_runtime_ui_tests`、`tina_platform_glfw_tests`、`tina_asset_format_tests`、
`tina_asset_tests`、`tina_bench_tests`、`tina_sample_ui_showcase`、`tina_sample_2d` 与
`tina_sample_3d` 全部 build exit 0。随后直接运行的定向 GoogleTest 结果为：

- TextEdit/grapheme/IME/Motion：95/95；
- Runtime TextInput/TextEdit/timeline：7/7；
- GLFW TextInputPlacement/IMM32：8/8；
- typed malformed corpus/EnvironmentMap：23/23，其中 `TypedPayloadMalformedCorpusTests.*` 为 17/17；
- Asset/Catalog/typed EnvironmentMap：124/124；
- Motion/timeline benchmark assertions：6/6。

同轮 `tina_sample_ui_showcase --auto-demo --frames=120 --frame-delay-ms=0`、
`tina_sample_2d --frames=300 --frame-delay-ms=0` 与
`tina_sample_3d --frames=30 --frame-delay-ms=0` 都输出 `status=ok`。这些结果只重新确认当时工作树的
编译、自动行为和产品生命周期接线；不替代 TEXT-001 的 Windows 真机 IME 人工矩阵、Linux 原生 XIM/Wayland
，也不替代跨 GPU/DPI 视觉门禁或 `PERF-002` 固定机 hard gate。

### 2026-08-17 TextEdit horizontal soft-wrap 复验

在上述常驻 Debug build tree 上，针对 soft-wrap 共享 scalar 边界的水平导航补充增量构建并直接运行受影响
executable。`tina_ui_tests` 为 667/667，`tina_runtime_ui_tests` 为 130/130，`tina_ui_uia_tests` 为
12/12，`tina_platform_glfw_tests` 为 39/39；`tina_tests` 的定向 Headless gate 为 1/1。新增
`SoftWrapHorizontalNavigationVisitsBothBoundarySides` 与
`SoftWrapHorizontalNavigationPublishesBothBoundarySides` 均通过，确认 Left/Right 会访问共享 scalar
边界的上下游 visual caret affinity，而不会跳过其中一侧。`tina_sample_ui_showcase --auto-demo --frames=120
--frame-delay-ms=0` 返回 `status=ok`、`exit=GameRequestedExitAfterCurrentFrame`。
