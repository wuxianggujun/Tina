# Core

`Tina::Core` 提供 Runtime 各模块共用的最小 C++23 基础。公共头位于 `include/tina/core`，不暴露
xxHash、EASTL、spdlog 或平台 SDK 类型。

内存与容器选择遵循 [ADR 0052](adr/0052-demand-driven-memory-policy.md) 和 [内存策略](memory-policy.md)。固定容量是特定类型当前契约，不是 Core 对所有模块的统一要求；新增或迁移 owner 可以采用按需增长、分页和预算化存储，但必须保持句柄与借用寿命。

## 当前能力

资源包 IO 见 [ADR 0063](adr/0063-package-file-system.md)：`PackageReader` 一次映射、直接二分索引，
`PackageFileView` 保活数据；`writePackageFile` 分段原子发布。严格校验 schema/range/path/hash，
不截断长路径，不以 64 MiB 窗口限制资源大小。默认 64 MiB metadata 预算可调，payload 由 OS 按需调页。

| 子域 | 已实现 |
| --- | --- |
| Base | 固定宽度类型、Platform/Compiler、SourceLocation、EnumFlags、`ScopeExit`、`MoveOnlyFunction`、`CancellationSignal`/`CancellationToken` |
| Error | C++23 `std::expected` 的 `Result<T>`/`Status`、稳定 domain/code、origin、native code、UTF-8 context chain |
| Time | `Duration`、`MonotonicTimePoint`、`IMonotonicClock`、`SteadyMonotonicClock`、`FixedStepAccumulator` |
| Diagnostics | `TINA_ASSERT`、`TINA_LOG_*` 编译期剥离宏、`LogLevel/LogRecord/LogFormat`、Engine-owned `Diagnostics` 与 console/file/platform sink，以及 opt-in `CrashHandler` 最后故障报告 |
| Trace | backend-neutral `TINA_TRACE_ZONE(nameLiteral)` 编译期 frontend；None + 可选 Tracy Profile backend |
| Memory | `MemoryTag`、`MemoryTracker`、`CountingMemoryResource`、owning `FrameArena` |
| ID | `GenerationId/GenerationPool`、`AssetId` |
| Hash | 128-bit `ContentHash` 与 PRIVATE XXH3-128 digest adapter |
| CPU/SIMD | `CpuFeatures`/`cpuFeatures()`、`Simd::backend()` 与无对齐要求的 `Simd::allFinite()`，按目标与运行时能力选择标量或向量内核 |
| Color | `ColorRgba` / `ColorTransform` 浮点 RGBA 乘加、有限性/透明性检查和插值；精灵语义见 [Rendering](rendering.md#sprite2d-浮点乘加色) |
| IO/Text | strict UTF-8 helpers、`convertUtf16ToStrictUtf8`、`parseStrictFloat`、有界 `readFile`、`createParentDirectories`、`writeFile` 与 atomic sibling replace；内置 nlohmann/json 驱动的 `JsonDocument`/`JsonValue`/`JsonWriter` |

不在当前 Core 的能力：通用线程池、Asset job、Runtime event queue、全局 allocator 替换、MetricsRegistry、
Trace session/capture 控制面、minidump/CrashContext、可移植 callstack 符号化、崩溃恢复和通用 Tina STL。

## 基础类型与公共工具的唯一入口

第一方 C++ 的定宽整数、容器尺寸、指针差值与不透明指针整数统一使用
`<tina/core/base/Types.hpp>` 中的 `i8/u8/i16/u16/i32/u32/i64/u64/isize/usize/uintptr`。
它们定义在 `Tina`，并由 `Tina::Core` 导出；模块内可沿用已解析到这些类型的短名称，外部代码使用
`Tina::Core::` 限定。`usize` 仍随平台指针宽度变化，不能替代 wire schema 中的固定宽度字段。

- 它们是标准类型的**精确别名**，不是包装类；类型统一不改变 ABI、序列化布局或分配行为，也不代表 FPS 提升。
- 标准底层拼写只留在定义点、验证类型身份的 `static_assert` 和独立的第三方 API fake 中。
- 不增加 `Tina::Vector/String/Map` 等同义封装；`std::vector/string/span/optional/unique_ptr`、算法和 PMR
  按职责继续使用。公共错误边界用 `Result/Status`，私有算法使用不同错误类型的 `std::expected` 不必强行改成模块错误。
- `MoveOnlyFunction` 是 move-only owner；有复制或 const 调用契约的 `std::function` 不作机械替换。

十进制整数解析直接包含 `<tina/core/text/ParseInteger.hpp>`，调用 `parseUnsigned(text, out)` 或
`parseSigned(text, out)`：完整消费输入、校验目标宽度、失败不修改 `out`，不复制字符串。
`bool` 不是数值解析目标；空 view、溢出、空白、内嵌 NUL 和尾随垃圾都拒绝。
`ArgScanner` 只负责 argv 切分；旧的 `parseArgUnsigned` 转发入口已删除，调用者直接使用同一整数解析器。
十六进制 wire/事件 tag 解析仍可在其格式边界使用带显式 radix 的 `std::from_chars`。

有限十进制浮点统一使用 `parseStrictFloat`，最长 `MaximumParsedFloatBytes` 字节，返回 `optional<float>`；
不接受 hex、NaN/Inf 或部分消费。Editor 设置、属性和动画偏移读取不再构造临时字符串来调用 `strtof/strtol`。
Editor 设置直接借用 `readFile` 的字节 owner，按完整键匹配并支持 LF/CRLF；持久保存的最近路径仍复制为 owning string。

`tools/validation/check_core_types.py` 检查所有第一方源码分支，跳过注释和字符串；
`tina_core_type_check` 已接入集中验证 target，见 [测试与验证](testing.md)。

## CPU 能力与 SIMD

`<tina/core/cpu/CpuFeatures.hpp>` 提供进程生命周期内只读的 `CpuFeatures`。x86_64 的 SSE2 按 ABI 基线报告，
SSE4.1、SSE4.2、AVX、AVX2 与 FMA 由 xsimd 的 CPUID/XCR0 查询决定，操作系统未启用 AVX 状态保存时不会
报告 AVX、AVX2 或 FMA。ARM64 报告 ABI 必备的 NEON。Emscripten WASM32 只有以 `__wasm_simd128__`
编译时才报告 `wasmSimd128`，其他 wasm32 工具链保留 Scalar。首次调用初始化后不再变化，不需要
`EngineHost`，也不分配内存。

`<tina/core/cpu/Simd.hpp>` 是 Tina 自己的稳定接口。`Simd::backend()` 返回当前 SDK 实际编入并选中的内核，
取值为 `Scalar`、`Sse2`、`Avx2`、`Neon` 或 `WasmSimd128`。硬件能力与内核可用性是两个事实，例如机器支持
AVX2 而构建关闭了 AVX2 时仍返回 `Sse2` 或 `Scalar`。`Simd::allFinite(std::span<const float>)` 检查全部
样本是否为 IEEE 有限值，空 span 返回 `true`，输入不要求向量对齐也不需要尾部填充，并逐位判断 NaN/无穷，
包括 signaling NaN，避免触发浮点异常。

音频 cooked payload、解码 PCM 与骨骼蒙皮矩阵共用有限性检查。Core 用 xsimd 14.2.0 查询 CPU 能力，
Core、[Math](math.md) 和 Audio 私有使用它实现向量内核。AVX2 选项只用于三个独立源文件，
后端选择器和 SDK 消费者不继承该选项。

| CMake option | 默认 | 语义 |
| --- | --- | --- |
| `TINA_ENABLE_CPU_SIMD` | `ON` | 为 Core、Math 与 Audio 编译目标可用的向量内核，关闭后仍保留 Scalar 实现与 CPU 特性查询 |
| `TINA_ENABLE_AVX2` | `ON` | 在 x86_64 且受支持的编译器上编译独立 AVX2 内核；运行时仍需同时具备 AVX 与 AVX2 |
| `TINA_WASM_SIMD128` | `OFF` | 为 Emscripten 的非 bgfx Runtime 构建启用 `-msimd128`；bgfx Web 构建自身要求 SIMD128 |

源码和测试接线已完成，跨架构构建与运行验收状态见 [Backlog](backlog.md) 的 `PLATFORM-SIMD-001`，
架构决策见 [ADR 0071](adr/0071-platform-architecture-and-simd.md)。

## JSON 文档

对象 key 在解析时必须唯一（转义后的等价名称也算重复）。`JsonValue::members()` 按源顺序线性返回
拥有名称和 node 的成员列表，文档销毁后仍可读取；结构化 DTO/多态注册位于独立
[Serialization](serialization.md) 模块，不混入 Core JSON 或 SaveStore。

`<tina/core/text/JsonDocument.hpp>` 提供通用 JSON 读取入口。`JsonDocument::parse()` 使用仓库内置的
nlohmann/json v3.11.3 解析 UTF-8 文本或字节 span，并将结果转换成不暴露第三方类型的 `JsonValue` DOM。
`JsonValue` 支持 `Null/Boolean/Number/String/Array/Object` 类型判断、对象成员和数组元素访问，以及
保留 signed/unsigned/floating 区分的数值读取。成员缺失、类型不匹配和数组越界都返回 `Core::Result` 错误。

`<tina/core/text/JsonWriter.hpp>` 是同一后端的构造入口：对象/数组、成员和元素先写入
`nlohmann::ordered_json`，顶层 scope 关闭时以紧凑 JSON 写入调用方提供的 `std::ostream`。`rawMember()` 也会先
经过 nlohmann parser，非法值会令 writer 进入 `failed()` 状态，不再输出部分 JSON；第三方类型仍不会出现在公共头。

默认限制为 16 MiB 输入、128 层嵌套和 1,000,000 个 DOM 节点；配置、网络和存档等不可信来源应传入更严格的
`JsonParseOptions`。解析只应在加载或消息边界执行，帧循环内应缓存已解析结果。nlohmann 头文件只出现在
`src/core/text/JsonDocument.cpp` 和 `src/core/text/JsonWriter.cpp`，因此安装 SDK 的消费者不需要单独提供 JSON 依赖。

## Result 与失败边界

模块边界使用 `Result<T>`/`Status`。Error 包含稳定 `ErrorDomain + ErrorCode`、UTF-8 message、源位置、
可选 native integer code 与 context chain。外部输入、IO、容量、backend 创建等可恢复失败不得用 assert
替代；programmer invariant 使用 `TINA_ASSERT`。

`ErrorDomain` 按模块 append-only。每个模块的错误码命名空间是
`Tina::<Module>::<Module>ErrorCode`（例如 `Tina::Animation3D::Animation3DErrorCode`）。
`AssetFormat` 占用 `ErrorDomain::AssetFormat = 19`，不再与 `Asset` 共用 domain：历史
value 1–12 与 17 留在 AssetFormat，Asset 从 13 起并跳过 17，避免既有数值漂移。

`ScopeExit` 只接受可 `noexcept` 调用和移动的回滚动作。初始化每成功一步立即登记逆操作，避免出现
只能靠大块 cleanup 分支恢复的半初始化状态。

## 时间

`SteadyMonotonicClock` 只提供单调时间；墙钟/日历时间不是当前公共 Core API。Runtime 持有
`IMonotonicClock`，测试注入 manual clock，不依赖真实 sleep。

`FixedStepAccumulator::advance(realDelta, gameplayTimeScale)` 明确区分：

- 原始与接受/拒绝的 real delta；
- variable `updateDelta`；
- fixed delta、step count 与 interpolation；
- 超出单帧追赶预算后丢弃的 simulation delta。

默认 60 Hz、最大接受 real delta 250 ms、每帧最多4步。失败不修改 accumulator 已提交状态。

## Memory 与 generation

`MemoryTracker` 按 `MemoryTag` 记录 current/peak/alloc/free；`CountingMemoryResource` 为 PMR 调用提供
统计，不能声称追踪任意全局 pointer。`FrameArena` 创建时取得一次 backing block，支持 alignment、
OOM/overflow、高水位、epoch/reset，不做 heap fallback。

`GenerationPool<T, Tag>` 自动分配 owner token，`Create(0)` 合法，`reserve(minimumCapacity)` 按几何增长追加
独立块，已有 Value 地址与 owner/index/generation 均不变；move 只转移块所有权，不移动 Value 或 PMR vector。
`tryEmplace()` 本身不扩容：普通 registry 先 reserve，实时 owner 仍可预分配并保留明确容量边界。
分配失败保留旧 Value、free list 与 ID；真实上限只有 u32 slot index、可表示字节数与资源不足。
扩展区按块链定位，不能当作无代价的连续数组。

slot erase 后旧 ID stale；cross-pool/cross-type ID 拒绝，generation wrap 时永久 retire slot。
PMR resource 必须长于 pool；resolved pointer 到 erase/clear/destruction 失效。Value 析构期间的任意结构重入
不由 pool 自动保护，Gameplay 等上层用取消队列/安全点回收。ID 是 Runtime identity，不能代替 `AssetId` 或
ContentHash。详见 [ADR 0065](adr/0065-demand-grown-runtime-owners.md)。

## Hash 与身份

- `AssetId`：稳定 128-bit 逻辑身份；
- `ContentHash`：版本化 128-bit 非密码学内容摘要，用于 Cook/cache/非对抗损坏检测；
- generation ID：owner + slot + generation 的运行时句柄。

`digestContentHashV1()` 在 Core 实现侧 PRIVATE 调用 XXH3-128，按固定 little-endian 布局发布16字节。
内部的 `digestContentHashStreamV1()` 通过同步回调逐块填充借用的缓冲区，使用同一份算法状态和编码规则。
分块边界不影响结果，任何一次读取失败都原样返回错误，不产生部分摘要。
公共头不出现 `xxhash.h`/`XXH*`。ContentHash 不是安全签名，类型之间不提供隐式转换。

## UTF-8 与文件

公开字符串/路径输入使用 strict UTF-8 且禁止 embedded NUL；Windows 实现进入 Win32/filesystem 边界时
显式转换，不依赖系统 ANSI code page。

当前 IO 已实现：

- `readFile(path, {maxBytes, memoryResource})` 只读普通文件，分配前检查大小，返回使用调用方内存资源的 PMR 字节数组。
  内部的 `Detail::readFileBytes(path, maxBytes, checkpoint)` 与它共用路径、大小和完整读取检查，供 Recipe 直接接管 `std::vector<std::byte>`。
  省略检查点时一次读完。传入同步检查点时一次预留容量，每次最多初始化和读取 1 MiB。检查点失败时丢弃缓冲区，返回调用方的错误。
  两个入口都按请求块调用二进制 `fread`，避免 MSVC 文件流把大块拆成大量小读。Windows 使用宽字符路径并允许其他读写者同时打开文件。
  以打开前查询的长度为准，任一块读不足即返回 `Io`，不交付部分数据。该接口不保证并发修改期间的快照一致性。
- `createParentDirectories(path)`；
- `writeFile(path, bytes, config)`：默认创建父目录，并使用同目录唯一临时文件 + OS 原子 replace；Windows
  `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)` 与其他平台 rename 均不通过“先删除目标”降级；
- 空路径、目录、非法 UTF-8、容量、permission 与 OS error 返回结构化 Error；
- `userApplicationDirectory(appName, kind)` 与 `userApplicationFilePath(appName, fileName, kind)`：解析
  per-user `Config`/`State` 目录并返回 UTF-8 路径。**只做路径拼接，不碰文件系统**——创建目录由
  `writeFile()` 的 `createParents` 负责，因此只读环境不会在 resolve 阶段失败。Windows 优先
  `%LOCALAPPDATA%` 再 `%APPDATA%`；其它平台按 XDG basedir 用 `$XDG_CONFIG_HOME`/`$XDG_STATE_HOME`，
  缺失时回退 `$HOME/.config`、`$HOME/.local/state`。环境 base 必须是**绝对**路径，相对值会解析到进程
  工作目录而不是 per-user 位置，因此显式拒绝并返回 `NotFound`。`appName`/`fileName` 各须是单个
  UTF-8 path segment：空串、`.`、`..`、含分隔符或 `:` 一律 `InvalidArgument`，因为 segment 是逐字
  拼接的，不做净化。
- `applicationDirectory()` 与 `applicationFilePath(relativePath)`（`core/io/ApplicationPaths.hpp`）：
  解析**正在运行的可执行文件所在目录**，以及相对它的路径。这是随包只读数据的锚点：装出去的游戏会被
  拷到任意位置、并从别处启动，所以编译期绝对路径（只在编译它的那台机器上对）和进程工作目录（在玩家
  启动它的地方）都找不到自己的资产，只有 exe 位置可以。Windows 读已加载模块路径，其它平台读
  `/proc/self/exe`；返回 UTF-8，不含尾部分隔符。
  - 与 `UserPaths.hpp` 是两个**不同**问题，故不合并：那边答的是「产品可以往哪写」，按 application
    name 索引；这边答的是「产品的只读数据在哪」，除 exe 位置外无输入。
  - 同样**只做路径拼接，不碰文件系统**，所以只读或空安装目录里 resolve 不会失败，资产缺失由随后失败
    的读取报告，而不是由 resolve 报告。
  - `relativePath` 允许多级目录（随包数据本来就是分层摆放的），但必须用 `/` 作分隔符，让同一逻辑路径
    只有一种写法。逐字拼接，因此凡是可能解析到 exe 目录**之外**的值一律 `InvalidArgument`：绝对路径、
    含 `\`、含 `:`、`.`、`..`、以及任何空组件（含 `//` 与尾部 `/`）。
  - 根目录会保留其分隔符：`""` 是相对路径，而 `C:` 指的是 C 盘的当前工作目录而非根目录。

路径 canonicalization、sandbox/root containment 属于具体 Cooker/Asset 输入策略，不由 Core
`writeFile()` 自动猜测。

## Diagnostics

`Diagnostics` 由 `EngineHost` 在其他模块前创建、在模块 shutdown 后最后关闭。模块只持有不可拥有的
`DiagnosticChannel`。级别短路不写 sink，sink 失败计数且不递归，shutdown 后 channel 写入为 no-op。
全部成员可从任意线程调用。

调用点用 `TINA_LOG_*`（`Log.hpp`），它按 `TINA_LOG_LEVEL_COMPILED` 在编译期剥离低于该常量的级别——
语句整体消失，参数不被求值。Debug 保留 Trace，其余配置从 Info 起；`TINA_LOG_CRITICAL` 永不剥离。
测试与持有 channel 的代码用 `TINA_LOG_TO(channel, level, ...)`。格式化是自研的 `{}` 占位符
（`LogFormat.hpp`），不用 `<format>`——见 [ADR 0039](adr/0039-logging-frontend-and-async-sinks.md)。

`DiagnosticsConfig` 默认同步；`asyncQueueCapacity` 非 0 时启一个 drain 线程与该容量的有界队列，
满时丢弃最新并累加 `droppedByCapacityCount()`。Error 及以上在 `write()` 返回前完成投递，因为仓库
有 125 处 `std::terminate()`（2026-09-01 统计口径：`grep -rn "std::terminate()" src/ include/`，
仅 `src/` 与 `include/`，不含 `tests/`、`samples/`、`tools/`、`editor/`；其中 `src/` 122、`include/` 3）。
`filePath` 非空时叠加 file sink（追加、按 `fileRotateBytes` 轮转并保留
一个 `.1` 备份、父目录自动创建、打开失败不使 `Create` 失败）。`platformDebugSink` 在 Windows 走
`OutputDebugStringA`（仅当已附加调试器）、Android 走 logcat。EngineHost 用 1024 槽异步 + 每用户
`tina.log`（8 MiB 轮转）。

异步不是无条件更快：sink 极快时队列争用反而使它变慢，收益只在 sink 本身慢时出现（实测见 ADR 0039
结果表）。仍然没有 MetricsRegistry 或 Trace session/capture 控制面。日志不得包含 token、密钥、
用户正文和不必要的绝对路径；Audio callback/异常信号路径不调用普通日志。

`<tina/core/diagnostics/CrashHandler.hpp>` 是与上述日志 owner 分离的进程级最后兜底。应用应在任何 factory、线程或
窗口创建前显式调用 `installCrashHandler()`；`EngineHost`/Desktop 不自动安装。handler 覆盖
`std::terminate()` 与 `SIGABRT`，Windows 还覆盖选定 fatal SEH、pure virtual call 和 CRT invalid parameter。
Windows 的 fatal SEH 有两个入口：`SetUnhandledExceptionFilter` 与更早触发的 vectored handler。**实际生效的
几乎总是 vectored** —— 它注册在前，而 report latch 是 first-wins，因此二者必须产生同样的 detail（access
violation 的读/写/执行分类与 faulting address）。这四类入口各自绕开 `std::terminate`，terminate hook 不能
作为它们的证据，故 `CrashHandlerTest` 用受控 death-test 子进程分别触发真实故障。
配置字符串在安装时复制到固定存储。**所有平台**在安装时都截断 report file 并写入 armed marker，因此报告
始终描述当前这次运行，且「文件只有 marker」与「文件不存在」可区分——前者表示进程死在 handler 观察不到的
地方，后者表示 handler 从未安装。Windows 额外在安装时预打开并保持 handle，故障时无需再打开文件；其他平台
在报告时以 append 模式重新打开。故障时写 application/reason/pid/tid（非 Windows 无 pid/tid）与
`{"status":"crash"...}`。

backtrace 的**符号解析目前仅 Windows 具备**（私有 DbgHelp），其他平台该段仍然出现但明确记为
`unavailable on this platform`——段落本身不会消失，否则读者无法区分「没有栈帧」与「没装 handler」。
`captureBacktrace` 的公开注释已按此说明限定，`CrashHandlerTest` 按平台分别断言两种形态。

只有第一份并发或级联故障会完整输出；`reportFatalAndTerminate()` 走同一漏斗并以非零状态结束进程。
`crashReportCount()` 是进程生命周期累计值，不在重复 install 时清零。该路径避免动态分配和 C++ iostream，
但仍依赖平台/CRT/符号服务，因此不是损坏堆栈下必然成功的 crash-safe dump 协议。当前 `TinaEditor.exe` 在最早期
安装。crash 与顶层 fatal `Core::Error` 共享本进程专用的 `tina_editor_diagnostics_*/crash.txt`，目录位于系统临时目录。
后者额外保留 domain/code、origin 与 context chain。文件日志不可用时仍保留 stderr 输出。

## Trace

`<tina/core/trace/Trace.hpp>` 提供唯一 frontend 宏 `TINA_TRACE_ZONE(nameLiteral)`。根构建的
`TINA_TRACE_BACKEND` 只接受 `none` 或 `tracy`；`Tina::Core` 只向 consumer PUBLIC 传播 backend-neutral 的
None/Enabled frontend 定义，不传播具体 profiler 名称。None backend 把宏展开为不引用参数的空语句：
参数不求值，不构造 zone 对象，不调用函数，不分配内存，也不读取或创建全局状态。

Tracy backend 要求 vcpkg manifest feature `profile-tracy`。公共头仍只含 Tina-owned inline RAII zone：
`max_align_t` 对齐的固定 64-byte opaque storage 经 `Detail::constructZone/destroyZone` 进入
`Tina::TraceTracy` adapter；第三方 header、类型和 client implementation 留在 adapter 内。宏使用
`__COUNTER__` 生成唯一局部对象，并把 string literal 的静态长度与 `SourceLocation` 传给 adapter，
zone name 不执行运行时字符串扫描或分配。adapter 当前从 `SourceLocation` 读取 file/function metadata。
首切片不提供 session/capture 控制面。

Runtime 已在 `GameStateDispatchPhase::FrameUpdate` 的逐 State dispatch 内使用
`TINA_TRACE_ZONE("Runtime.GameState.UpdateFrame")`。None 构建中它完全编译消失；Tracy Profile 构建中，
同一 annotation 由可选 adapter 发布为 zone。普通 benchmark 仍使用 None，不能把 profiler capture
当作稳定性能 baseline。

## 三个替代标准库的 Base 类型（libc++ 缺口，非风格选择）

以下三个类型都不是「自研 STL」，而是因为 **libc++ 至今没有实现对应的标准库设施**，而 Android NDK 用
libc++：任何公共头一旦命名它们，整个模块就无法为 Android 编译。ADR 0007 允许在有明确消费者时实现少量
引擎专用结构（原文举例即含 `InlineFunction`），这三个各有唯一且已存在的消费者。

| 类型 | 替代 | libc++ 缺口 | 消费者 |
| --- | --- | --- | --- |
| `Core::MoveOnlyFunction` | `std::move_only_function` | NDK 28（libc++ 19）与 NDK 29（libc++ 21）都把 `__cpp_lib_move_only_function` 在 `<version>` 里注释掉；这是库缺口不是语言缺口，Clang 接受 `-std=c++23` | 全部 backend factory、`TaskCallable`、`PlatformEventCallback` |
| `Core::parseStrictFloat` | `std::from_chars`（浮点重载） | NDK 28 的 libc++ 无 `__charconv/from_chars_floating_point.h`，只有整数与 `to_chars` 两半；NDK 29 才补上 | `CatalogCook` 的 `parseFloatToken`、`parseNumberFieldValue` |
| `Core::CancellationSignal`/`CancellationToken` | `std::stop_token` | NDK 28 把它挡在 `_LIBCPP_HAS_NO_EXPERIMENTAL_STOP_TOKEN` 后；开 `_LIBCPP_ENABLE_EXPERIMENTAL` 会一次打开全部未完成特性，代价远大于本类型 | `executeSourceImportPipeline` |

三点刻意的取舍：

- **`MoveOnlyFunction` 有堆回退，不是纯 inline。** 最初写成 inline-only，被编译器证否：`TaskGroup::add`
  把调用者的 `TaskCallable` 再包一层以附加完成记账，外层 target 因此包含一整个 `MoveOnlyFunction`，
  **按构造**必然大于它要放进的缓冲区 —— 没有任何容量值能满足（128→256 只是重演同一失败）。本仓库真正
  的不变量是**有界队列与 arena** 不静默增长（队列满返回 `CapacityExceeded`），而 type-erased callable
  不属于那类。移动只搬指针，故仍是 noexcept 且不分配。
- **`parseStrictFloat` 不是 `strtof` 的薄封装。** `strtof` 会接受 `" 1.5"`、`0x1p3`、`inf`、`nan`，而
  `from_chars` 一个都不接受；替换若不显式拒绝这些，等于悄悄放宽了 cooked 文本的格式。`strtof` 的
  locale 敏感性在此无害：Tina 从不调用 `setlocale` 也不 imbue，进程终生停在 "C" locale。
- **`CancellationToken` 比 `std::stop_token` 小得多，是有意的。** 没有 `stop_callback` 注册、没有共享
  引用计数、没有侵入式回调链 —— Tina 的调用点从来只在工作项之间问一次 `stop_requested()`。桌面侧
  Editor（`editor/app/EditorSourceImportService.cpp`，产品代码里唯一的 `std::jthread` 使用点）
  保留 `std::jthread`，在 Asset 边界用一个 `std::stop_callback` 把 token 桥成 signal
  （选 callback 而非轮询：它对「调用前已经请求过取消」也会立刻触发，不会漏掉）。

## UTF-16 → 严格 UTF-8

`convertUtf16ToStrictUtf8()` 存在的原因是**平台 IME 说 UTF-16，而 Tina 的每一条文本契约都是严格 UTF-8**。
它放在 Core 而不是某个平台适配器里，因为这个缺口是通用的：Android 的 JNI 直接给 UTF-16，Windows 的 IMM32
同样如此。

Android 上不能用看似方便的 `GetStringUTFChars`：它返回的是 **modified UTF-8**，NUL 编码成两字节，且非 BMP
字符（emoji）以 **CESU-8 代理对**到达 —— 一个 emoji 会变成两个非法的三字节序列，被严格校验器拒绝，字符静默
丢失。

三条刻意的取舍：

- **只产最短形式。** 输出 overlong 序列会让这个函数自己的产物被下游校验器拒绝。
- **未配对代理、内嵌 NUL、输出溢出都返回 `nullopt`，绝不截断。** 截断出的半个多字节字符本身就是非法 UTF-8，
  忽略返回值的调用者会污染数据流。
- **失败时输出 span 可能含部分字节**，故返回的长度是唯一权威 —— 拿到 `nullopt` 就不得读该 span。这比每条
  失败路径都清空更省，而调用者本来就必须检查结果才知道长度。

## 时间与文本

产品公共 API 使用 `MonotonicClock.hpp` 与 `FixedStepAccumulator.hpp`。Legacy `Clock`/`FrameTimer`/
`StringUtils` compatibility 已删除（CLEAN-002）；`SteadyMonotonicClock` 实现位于
`src/core/time/MonotonicClock.cpp`。

## 验证

Core 修改至少运行：

```powershell
cmake --build --preset windows-vnext-debug --target tina_tests tina_sample_null --parallel 1 -- /nr:false
out\build\windows-msvc-vnext\bin\Debug\tina_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_sample_null.exe --frames=300
```

测试覆盖 Result、ScopeExit、time、UTF-8、Read/WriteFile、hash、memory、generation、assert/diagnostics、
CrashHandler death/report-file/backtrace/idempotent install 与 header isolation。Linux sanitizer 与正式 benchmark 见 [测试说明](testing.md)和
`TEST-001`/`PERF-001`/`PERF-002`。
