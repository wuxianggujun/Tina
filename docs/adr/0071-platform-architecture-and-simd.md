# ADR 0071：x86_64、ARM64 原生目标与 Core SIMD 边界

- 状态：Accepted
- 日期：2027-01-01
- 相关：[0008](0008-bgfx-render-backend.md)、[0024](0024-sdk-abi-compatibility.md)、[0055](0055-single-runtime-archive.md)

## 背景

Tina 的运行时必须同时面对两类原生 64 位目标。x86_64 仍覆盖 Windows、Linux、macOS 与 Android 模拟器，
ARM64 覆盖 Windows on Arm、Apple Silicon、Linux ARM64、Android 真机和 iOS。两者指针同为 64 位，ABI、
指令集和最小 CPU 能力却不同，不能用指针宽度互相替代。Web 使用另一套 32 位地址空间和模块能力模型，
也不能并入原生 64 位族。

此前 Core 的 PCM 有限性检查直接写了一份 SSE2 intrinsics，其他模块又各自判断编译器宏。继续沿这条路
会增加 CPUID、XCR0、ARM64 与 WebAssembly 的多份实现，并容易把编译选项泄漏给 SDK 消费者。

## 决定

1. **x86_64 与 ARM64 都是必须保留的原生目标族。** 目标矩阵覆盖 Windows x86_64/ARM64、Linux
   x86_64/ARM64、macOS x86_64/ARM64、Android x86_64/arm64-v8a 与 iOS arm64。WASM32 是 Web 目标，
   不属于原生支柱。`arm64ec`、x86 与 arm32 继续被准确识别用于诊断，但不因枚举存在就自动成为发布承诺。
   具体平台的构建与设备证据由 [Backlog](../backlog.md) 维护，不能用本文的目标声明代替。
2. **架构取自目标切片，不取自宿主。** `cmake/TinaArchitecture.cmake` 统一解析 Emscripten、Android ABI、
   Apple 架构列表、编译器 architecture ID、compiler target 与系统处理器。`Tina_ARCHITECTURES`、构建指纹与
   `sdk-<Config>.json` schema 2 的 `architectures` 记录同一结果。`find_package(Tina)` 逐个核对消费者目标，
   因此同为 64 位的 x86_64 与 ARM64 不能再误用同一个静态归档。
3. **运行能力与已编入内核分开报告。** `Core::cpuFeatures()` 返回进程可安全使用的能力。x86_64 通过
   xsimd 的 CPUID/XCR0 结果检查 SSE4.1、SSE4.2、AVX、AVX2 与 FMA，SSE2 作为 x86_64 ABI 基线始终可用。
   ARM64 报告 NEON。Emscripten WASM32 只有模块以 `__wasm_simd128__` 编译时才报告 SIMD128。
   `Core::Simd::backend()` 报告当前 SDK 实际编入并由运行时选中的内核，不能让硬件能力冒充内核存在。
4. **xsimd 14.2.0 作为 Core、Math 和 Audio 的私有实现依赖。** Core 统一查询 CPU 能力，三个模块
   共用 `tina_simd_sources` 限定编译选项，避免逐平台维护 intrinsics 副本。
   xsimd 通过 vcpkg root dependency 接入，以 BSD-3-Clause 许可随 SDK 安装。公开头不包含 xsimd、编译器宏
   或 SIMD intrinsic 类型，安装后的消费者也不链接 xsimd。
5. **按实际数据流选择内核。** Scalar 始终可用。x86_64 支持基线 SSE2，ARM64 支持 NEON，Web 可显式
   启用 SIMD128。AVX2 选项仅用于 `FiniteAvx2.cpp`、`BatchAvx2.cpp` 和 `PcmMixAvx2.cpp`，运行时同时
   确认 AVX 与 AVX2 才分派。音频 payload 和解码共用 `allFinite()`。常驻 PCM 在单位步长、整帧游标、
   声道匹配且无淡变时批量混音。Math 的变换、插值、矩阵乘法和剔除见 [0072](0072-math-batch-kernels.md)。
6. **Web SIMD 是显式构建选择。** 未启用 SIMD128 的 WASM32 构建回退 Scalar。`TINA_WASM_SIMD128=ON`
   为不使用 bgfx 的 Emscripten 构建启用 `-msimd128`。启用 bgfx 的 Web 构建因 bx/bgfx 需要 SIMD128，
   由构建图同样显式启用。发布包不得把需要 SIMD 的浏览器门槛藏在未命名的默认开关里。
7. **bgfx 的 x86_64 最低指令集单独守卫。** bx 在 x86 上以 SSE4.2 为最低集，并要求 SSE4.1 intrinsics。
   基线翻译单元 `tina_render_bgfx_entry` 在进入带 SSE4.2 编译选项的后端实现前检查两项能力，不满足时返回
   `CoreErrorCode::Unsupported`。这项后端门槛不能反过来提升 Core 或整个 SDK 的 CPU 基线。
8. **Android 打包显式选择目标 ABI。** Gradle 接受 `-Ptina.abis=arm64-v8a`、
   `-Ptina.abis=x86_64` 或两者逗号列表，同一属性同时约束原生编译和 APK/AAB 的 `abiFilters`。默认保留
   两个 ABI，未知 ABI、空列表与重复项直接拒绝。

## 被拒绝方案

- 为简化平台矩阵而删除 x86_64，或只保留 ARM64。前者会丢失现有 Windows/Linux/macOS 与模拟器用户，
  后者会让 Tina 无法验证最常见的本地开发机。
- 把 x86_64 与 ARM64 都当作“64 位”并沿用只比较指针宽度的 SDK 检查。
- 在每个模块手写 CPUID、XCR0、ARM NEON 与 WebAssembly 条件编译。
- 用全局 `-mavx2` 或 `-march=native` 换取局部性能，让整个库继承高指令集门槛。
- 把 xsimd 类型放进 Tina 公共 API，或要求游戏在消费 SDK 时安装 xsimd。
- 让所有 WASM32 构建默认要求 WebAssembly SIMD。

## 后果与验收

本轮已经落地目标架构识别、SDK 架构元数据、xsimd 私有依赖、Core 能力查询与
`Simd::allFinite()`、音频消费者迁移、AVX2 隔离与回退、bgfx SSE4.2 入口守卫、Runtime SDK 预设、
WASM SIMD 预设和 Android ABI 过滤。公共格式与合法音频的 cooked 字节不变。

Windows x86_64 Debug 已完成 configure 和 GameSDK、相关测试目标、`tina_bench` 的编译。
Render 和 Animation3D 已接入批量内核。`simd_pcm_v1` 与 `simd_math_v1` 已编译，尚未执行，暂无性能结论。
GoogleTest、sample、安装包探针与跨平台运行仍待验收。

- Windows ARM64、Linux x86_64/ARM64、macOS x86_64/ARM64、Android arm64-v8a/x86_64 与 iOS arm64
  的受影响 target 编译。
- 关闭 SIMD、关闭 AVX2、运行时无 AVX2 与运行时无 SSE4.2 时的回退结果。
- `CpuFeaturesTests`、`SimdTests`、音频 cooked payload 回归与安装 SDK consumer 的正反架构配对。
- WASM32 Scalar 与 SIMD128 两种产物的运行结果，以及 `sdk-<Config>.json` schema 2 的架构清单校验。
- 只有固定 workload 的 A/B 证明收益后，才扩大 SIMD 使用范围或记录性能结论。
