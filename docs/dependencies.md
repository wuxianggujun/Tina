# 第三方依赖与版本治理

依赖版本事实来自 `vcpkg-configuration.json` 的 builtin baseline、`vcpkg.json` feature、
`.gitmodules` 与 vendored `NOTICE`。本文件只描述当前实际接入；ADR 中接受但尚未实现的依赖不会写成
可用 CMake option 或 target。

## 原则

- 第三方依赖解决 Tina 当前不应自研的问题，并隐藏在最窄 adapter/Cooker TU；
- Game API、Module API/SPI 和安装候选公开头不暴露第三方类型、宏或传递 include；
- Configure/Build 不自动更新 submodule，`TINA_AUTOUPDATE_SUBMODULE` 日常保持 OFF；
- Runtime 不下载源码、编译 shader 或解析源资产；源格式只在 Cooker/tool；
- 一次升级只改一个依赖，记录版本/许可证变化，并运行受影响的 Windows/Linux build、直接
  GoogleTest、sample smoke 和必要的性能 A/B；
- 未接入的第二 backend 或工具不能只靠文档占位，正式接入前先落实 ADR、target 与测试。

## 当前依赖矩阵

| 依赖 | 用途 | 接入方式 | 可见范围 |
| --- | --- | --- | --- |
| xsimd 14.2.0 | CPU 特性查询与向量内核，BSD-3-Clause，header-only | vcpkg root dependency | `tina_core`、`tina_math`、`tina_audio` PRIVATE。公开头和 SDK consumer 不依赖 xsimd |
| GLFW | Windows/Linux Window、键鼠、标准 Gamepad | vcpkg feature `platform-glfw` | `tina_platform_glfw` PRIVATE |
| bgfx/bx/bimg/shaderc | 唯一真实 Render backend 与离线 shader | 四个并列 Git submodule，版本与 bgfx.cmake FetchContent SHA 一致 | `tina_render_bgfx`/shader tool PRIVATE |
| FreeType | 字体/轮廓读取与支持的彩色 glyph raster；含 PNG 支持 | vcpkg feature `ui-freetype` | `tina_ui_freetype` PRIVATE |
| HarfBuzz | GSUB/GPOS 与 script shaping | 同一 `ui-freetype` feature，关闭不需要的默认依赖 | `tina_ui_freetype` PRIVATE；MIT |
| FriBidi | UAX #9 embedding levels / visual run order | 同一 `ui-freetype` feature，`FindFriBidi.cmake` | `tina_ui_freetype` PRIVATE；LGPL-2.1-or-later，Windows 动态 DLL 随工具/产品部署 |
| msdfgen-core 1.13+new-skia-api | outline→RGB MSDF，runtime miss 与 host cooker 共用 | `ui-freetype`，禁用 extensions/Skia 默认 feature | `tina_ui_freetype` PRIVATE；MIT |
| libpng | color bitmap 支持与 host atlas PNG 输出 | FreeType PNG feature / `tina_msdfgen` | 私有依赖；不增加 runtime UI PNG decoder |
| UI Automation (system) | Windows UIA 属性/fragment、Invoke/Toggle/RangeValue/Value control patterns 与 HWND client gate | OS SDK headers（无 vcpkg feature） | `tina_ui_uia` PRIVATE；`TINA_BUILD_UI_UIA` |
| miniaudio 0.11.25 | 基础 WAV/FLAC/MP3 decode + 可选声卡 | vcpkg root dependency | `tina_audio` / `tina_audio_miniaudio` PRIVATE |
| libvorbis | 基础 Ogg Vorbis decode | vcpkg root dependency；显式 custom decoder | `tina_audio` PRIVATE；始终启用 |
| libopus/opusfile | 基础 Ogg Opus decode | vcpkg root dependency；禁用 opusfile 网络 feature | `tina_audio` PRIVATE；始终启用 |
| Box2D 3.x | 2D Physics backend | vcpkg feature `physics2d` | `tina_physics2d` PRIVATE |
| mbedTLS 3.6+ | 唯一 TLS backend | vcpkg feature `network-tls` | `tina_network_tls` PRIVATE；`TINA_BUILD_NETWORK_TLS` |
| platform sockets | UDP/TCP/readiness/DNS，无第三方 | OS SDK（Winsock2 `ws2_32`、POSIX BSD sockets） | `tina_network` PRIVATE；无 feature，无条件构建 |
| CryptoAPI (system) | Windows 平台信任库读取（`CertOpenSystemStoreW`） | OS SDK（`crypt32`） | `tina_network_tls` PRIVATE |
| xxHash v0.8.3 | ContentHash/确定性校验 | vendored `thirdparty/xxhash` | `tina_core` PRIVATE，`XXH_INLINE_ALL` header-only；非安全签名 |
| MikkTSpace | glTF Cook 的切线空间生成 | vendored `thirdparty/mikktspace` | `tina_asset` PRIVATE（`src/asset/GltfCook.cpp`），`mikktspace.c` 直接编入 |
| Tracy | 可选开发定位 profiler | vcpkg feature `profile-tracy`，要求 `tracy >= 0.13.1` | `tina_trace_tracy` PRIVATE；`TINA_TRACE_BACKEND=tracy` |
| GoogleTest | 单元/集成契约测试 | 默认 vcpkg feature `tests` | tests only；直接运行，不注册 CTest |
| cgltf v1.15 | glTF/GLB parse/validate | vendored `thirdparty/cgltf` | `src/asset/GltfCook.cpp` PRIVATE |
| stb_image v2.30 | 独立图片、glTF 和位图字体贴图解码 | vendored `thirdparty/stb`，含可选取消检查 | `src/asset/TextureDecode.cpp` PRIVATE |
| nlohmann/json v3.11.3 | 通用 JSON 解析、受限 DOM 构建与诊断 JSON 序列化 | vendored `thirdparty/nlohmann` 单头文件 | `src/core/text/JsonDocument.cpp`、`JsonWriter.cpp` PRIVATE；公开 Tina JSON API 不泄漏第三方类型 |

`CGLTF_IMPLEMENTATION` 在 `src/asset/GltfCook.cpp` 定义，`STB_IMAGE_IMPLEMENTATION` 只在
`src/asset/TextureDecode.cpp` 定义。公开头只出现 Tina-owned 类型，cgltf/stb_image token 不能进入 `include/tina`。
本地 `STBI_CANCELLED` 扩展沿用解码器的错误清理路径。仅在独立图片的同步解码期间绑定当前线程的取消检查，
返回时恢复先前状态。更新上游头文件时需保留这些检查和临时缓冲区释放逻辑，运行 `MediaCookTests.TextureDecode*`。

`nlohmann/json` 只在 `src/core/text/JsonDocument.cpp` 与 `src/core/text/JsonWriter.cpp` include。公开
`JsonDocument.hpp`/`JsonWriter.hpp` 使用 Tina-owned API，SDK consumer 不需要提供 `nlohmann/json.hpp`，也不能通过
Tina target 获得第三方 include path。

bgfx.cmake、bgfx、bx、bimg 的源码 revision 由并列 submodule commit 锁定，bgfx.cmake 中的 FetchContent
在 Tina 配置时被这三个本地 gitlink 覆盖。cgltf/stb_image/xxHash/MikkTSpace 不是
submodule，版本、来源和许可证分别由 `thirdparty/cgltf/NOTICE.json`、`LICENSE`、`thirdparty/stb/NOTICE.txt`、
`thirdparty/xxhash/NOTICE.json`、`LICENSE` 与 `thirdparty/mikktspace/NOTICE.json` 记录。

bgfx 的平台配置由 `src/render/bgfx/BgfxRenderDevice.cpp` 持有。配置和编译均不对依赖源码执行 `git apply`。
升级后可用 `git status --short --ignore-submodules=none -- thirdparty` 检查四个子模块。
从旧版本升级时，若 `thirdparty/bgfx.cmake` 下还留有嵌套的 bgfx、bimg、bx，先核对各自的提交和本地差异。
当前构建仅使用同级子模块。旧目录里的独立修改需要先保存，不能靠忽略子模块状态来消除提示。

xxHash 与 MikkTSpace 是 vendored 而非 vcpkg package，理由和 cgltf/stb_image 相同，但代价更直接：它们以
`PRIVATE` 链接到静态库上，即使 consumer 代码从不提及，也会作为 `$<LINK_ONLY:xxHash::xxhash>` /
`$<LINK_ONLY:mikktspace::mikktspace>` 出现在安装后的 `TinaTargets.cmake` 里。于是 `find_package(Tina)` 会在
`find_dependency` 那一行失败，报的是 **xxHash 找不到**——看起来是 Tina 装坏了，其实是 Tina 的私有依赖没被打包。
vendored 之后 consumer 不需要提供 xxHash/MikkTSpace package；基础音频仍需要 Vorbis/Opus 链接闭包。xxHash 走 `XXH_INLINE_ALL`
header-only，摘要已实测与链接 0.8.3 库逐字节一致，所以已 cook 的 ContentHash 不受影响。

**vendored 与 submodule 源码一律位于 `thirdparty/`。** 仓库根还有一个 `dependencies/` 目录，但它当前
**为空且不被 Git 跟踪**（`git ls-files dependencies/` 无输出），不承载任何依赖；它只作为搜索排除项出现在
`AGENTS.md`。不要往那里找依赖，也不要据它推断存在第二套依赖树。

## Manifest 与 CMake

`thirdparty/miniaudio_decoders` 固定 upstream 0.11.25 revision，许可为 MIT-0 OR Unlicense；唯一头文件适配是
改用 vcpkg 的 `<miniaudio.h>`。`NOTICE.json` 与 LICENSE 随 SDK 安装；升级必须同时核对主库与 custom backend ABI。
Windows `InstallFullSdk.ps1` 可把 producer 的 Debug/Release 依赖前缀一起发布，不分发构建缓存或要求游戏重新编库。

`vcpkg.json` 的 `default-features` 只有 `tests`；root dependencies 为 xsimd、miniaudio、libvorbis、
opusfile（传递引入 libogg/libopus）。xsimd 只在 Core、Math 与 Audio 内部使用，不进入公开 include 或安装 target 的链接
接口。`TinaGameSdkPackage.cmake` 从 vcpkg config 同目录的 `copyright` 安装 xsimd 的 BSD-3-Clause 文本到
`share/licenses/Tina/xsimd/LICENSE`。`mikktspace` 与 `xxhash` 已 vendored。可选 feature 为：

```text
profile-tracy
physics2d
physics3d
network-tls
platform-glfw
ui-freetype
wayland
```

feature 数量与版本约束以当前 manifest 为准；`ui-freetype` 额外要求 msdfgen 的 1.13 API，且不启用重量级 Skia 几何预处理。`wayland` 额外声明 `"supports": "linux"`。

vcpkg `legacy` feature 已删除（CLEAN-001）。EnTT、GLM、spdlog、utfcpp 不得再作为当前 Runtime 依赖声明；
若未来 Scene 使用 EnTT，只能经 ADR 0013 作为 Scene 私有存储并单独 feature 接入。

与第三方接入直接相关的现有 CMake option：

```text
TINA_BUILD_PLATFORM_GLFW=OFF|ON
TINA_BUILD_RENDER_BGFX=OFF|ON
TINA_BUILD_UI_FREETYPE=OFF|ON
TINA_BUILD_UI_UIA=OFF|ON
TINA_BUILD_PHYSICS2D=OFF|ON
TINA_BUILD_AUDIO_MINIAUDIO=OFF|ON
TINA_BUILD_PHYSICS3D=OFF|ON
TINA_BUILD_NETWORK_TLS=OFF|ON
TINA_BUILD_SHADERS=OFF|ON
TINA_BUILD_WAYLAND=OFF|ON
TINA_ENABLE_CPU_SIMD=ON|OFF
TINA_ENABLE_AVX2=ON|OFF
TINA_WASM_SIMD128=OFF|ON
TINA_BUILD_TESTING=OFF|ON
TINA_BUILD_EDITOR=OFF|ON
TINA_BUILD_LEGACY=OFF only
```

`TINA_BUILD_EDITOR` 定义于根 `CMakeLists.txt:57-59`，默认值是 `PROJECT_IS_TOP_LEVEL`（把 Tina 作为
subdirectory 引入的 consumer 默认 OFF），并在根 `CMakeLists.txt:345-347` gate 整棵 `editor/` 树。它 OFF 时
`tina_editor`、`tina_editor_desktop`、`tina_editor_tests`、`tina_editor_app_tests` 都不存在。编辑器不随
Game SDK 发布：`cmake/TinaGameSdkPackage.cmake` 已不含 `tina_editor`、`Editor` component 与
`include/tina/editor`（见 ADR 0041）。

`TINA_BUILD_LEGACY=ON` 必须在 configure 阶段 FATAL。全部 preset 与输出路径见[构建说明](building.md)，
这里不复制 preset 清单。

`TINA_TRACE_BACKEND` 是唯一 backend 选择，支持默认 `none` 与开发定位用 `tracy`。Tracy 图要求
`profile-tracy` manifest feature，解析 Tracy 0.13.1，并只在私有 `tina_trace_tracy` / `Tina::TraceTracy`
adapter implementation TU 中包含 Tracy header 和链接 client。Tracy 图的 Core/Game SDK 公共面只传播
backend-neutral `TINA_TRACE_BACKEND_ENABLED=1`，不暴露 Tracy token 或类型。None 下
`TINA_TRACE_ZONE(nameLiteral)` 不求值参数、
不构造对象、不调用函数、不分配内存且不使用全局状态。

当前没有 Tina-owned Tracy session/capture control API；capture 由 Tracy 工具连接开发构建完成。Metrics
仍只有设计。`tina_bench` schema v1 已存在，target 在
`TINA_BUILD_BENCHMARKS=ON` 或 examples 图中存在；固定机 hard gate 与多进程 MAD 由
`PERF-002` 跟踪，不得把共享机 provisional 结果写成发布门禁。

Jolt 5.5.0 已作为可选 `physics3d` manifest feature 接入 `tina_physics3d`，只在
`TINA_BUILD_PHYSICS3D=ON` 时解析 `Jolt::Jolt`，PRIVATE 链接不暴露类型。当前 port 无 ConfigVersion 文件，
版本由 pinned baseline、适配层编译断言与运行时 Jolt ABI feature 检查约束。见 [Physics3D](physics3d.md)。

## 可见性门禁

- GLFW/native window 类型只在 Platform adapter；WindowSurface SPI 只传播 Tina-owned opaque binding；
- bgfx/bx/bimg/shaderc 只在 Render backend/tool；Scene、Asset、UI、Runtime 不直接 include/link；
- FreeType 只在 UI adapter；miniaudio/codec 只在 Audio 私有 decoder/device；Box2D 只在 Physics2D 实现；
- cgltf/stb_image 只处理离线/启动前 Cooker 输入；Runtime frame path 不解析 source glTF/image；
- xxHash header/type 不进入 Core public header，公共 API 只暴露版本化 `ContentHash`；
- Null preset 不启用 GLFW、FreeType、声卡或 Box2D，也不 add bgfx backend；基础音频 codec 依赖仍会解析；
- optional adapter 的 public factory/header isolation 必须在第三方 include path 不可见时独立编译；
- `rg` forbidden-token 命中后人工判断，不能用“第三方 target 是 PRIVATE”替代公开头隔离测试。

## 当前残留

CLEAN-001～003 已关闭：vcpkg `legacy` feature、无消费者 EASTL `StringUtils`、Clock/FrameTimer
compatibility 与 miniaudio/Legacy 误导文案已删除或改写。`TINA_BUILD_LEGACY=ON` 仍 FATAL。

后续若出现新的死依赖/兼容层，按「先证明消费者 → 替代接口 → 独立可回滚删除」处理，不恢复
EnTT/GLM/spdlog/utfcpp/EASTL 产品依赖。

## 许可证与升级

1. 确认 upstream version/commit、license、CVE 与商用分发约束；
2. 更新 manifest baseline、submodule commit 或 vendored NOTICE，不在 configure 时在线漂移；
3. 检查 public header、generated package 和 compile definitions 无第三方泄漏；
4. 运行受影响的 Windows MSVC 与 Linux GCC/Clang 直接测试；
5. 运行对应 2D/UI/3D/Audio/Cooker smoke，并记录退出、资源归零与视觉/音频边界；
6. 若 Cooked schema、shader ABI 或 deterministic output 变化，提供迁移/失效策略；
7. 更新 Third-Party Notices，工具依赖不进入游戏发布包；
8. 单独提交，保证可回滚，不夹带功能重构。

Backlog 与当前验收见[可执行 Backlog](backlog.md)和[测试说明](testing.md)。
