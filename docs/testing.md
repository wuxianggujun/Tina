# 测试与验证

Runtime / Gameplay foundations 的 Windows Debug 集中构建、失败修复、模块复验与未覆盖范围，
见 [2027-01-02 验证记录](evidence/runtime-gameplay-foundation-windows.md)。
该记录明确区分模块结果、UI 超时、未启用的 Jolt 配置与未执行的产品/SDK 消费验收。

## 单库重构的集中验证

功能源码、调用点、测试源码和文档集中完成后，复用常驻构建树，一次构建 `tina_validation_artifacts`。
该 target 从当前配置的 tests/Editor test 图收集已有 executable，并构建 SDK 与相关产品；**不会启动产品或运行 GoogleTest**。
它还包含 `tina_core_type_check` 的静态源码策略检查。测试构建图需要 Python 3.10+；SDK consumer 和
`TINA_BUILD_TESTING=OFF` 不因此增加 Python 依赖。
随后 `tools/validation/run_unified_tests.py --manifest <build>/tina-validation-Release.json --output <new-evidence>`
只运行已编译 GoogleTest，记录每个 executable 的 hash、结果、墙钟超时与日志，不隐式配置/构建/安装。
失败修复集中完成后，用 `--target` 只重跑直接受影响项；新的输出目录保留前次失败证据。

### 非交互测试与真实结果

所有 GoogleTest target 使用同一个私有 `tina_test_main`，Windows CRT assert/abort 与系统错误诊断输出到
stderr，而不是弹交互对话框；runner 隐藏 console、关闭 stdin，不启动游戏/Editor。这只作用于测试进程，
不修改 UAC、SmartScreen、防火墙或开发工具授权策略；不自动点击系统确认。

同一轮已经明确授权的无窗口相关测试不重复请求确认；未授权或用户未确认则记录未运行，不能报告通过。
`run_unified_tests.py` 的 summary schema 2 只在 executable 真正启动、退出 0、无超时、hash 未变，且**本次新生成**的
GoogleTest JSON 的 suite/case/count 全部一致、至少一项完成、没有 skip/disabled/failure/error 时标记 `passed`。
`launch_error`、`timeout`、`failed`、`invalid_report`、`no_tests`、`incomplete`、`cleanup_error` 均不算通过；
中断留下 `interrupted/running`，不把已有旧报告当成功。每个结果保留命令、PID、时间、退出码、hash 与日志路径。
继承的 `GTEST_*` filter/shard/repeat 环境被清除；重复目标或已有证据目录拒绝覆盖。

runner 自身的无窗口回归（仅授权 test gate 时运行）：

```powershell
py -3 -B -m unittest discover -s tools/validation -p test_run_unified_tests.py
```

本轮 UI/资源专项应覆盖：测量与绘制行布局一致、HarfBuzz cluster/回退/零宽、长行数与 scratch 复用、OOM
保留已提交快照；package 并发首读只校验一次、失败缓存与替换隔离；async 字节回压/超大对象/取消归还预算；
Render view 零复制与 CPU 动态列表、GPU 槽位独立拒绝。无窗口结果不代替真实字体画面或 Editor 交互证据。

### Core 类型统一门禁

```powershell
py -3 -B tools/validation/check_core_types.py
py -3 -B -m unittest discover -s tools/validation -p test_check_core_types.py
```

第一条只读检查第一方 C/C++/Objective-C++ 与 C++ 模板，屏蔽注释、普通/原始字符串、字符字面量，
检查所有预处理分支，并排除生成物、依赖与独立第三方 API fake。定义点和 `TypesTests` 中真正对应的
类型身份断言是窄豁免；不能用整目录豁免掩盖新增混用。`--json <path>` 可保存审计结果。
第二条是检查器自身的无窗口单测，只在授权测试时运行。

`tina_tests` 的 `TypesTest`/`ParseIntegerTest` 覆盖所有别名的标准类型身份、32/64-bit 尺寸关系、
signed/unsigned 全宽边界、空 view、非 NUL 终止片段、UTF-8/内嵌 NUL 拒绝与失败输出原子性；
`GameSettingsTest` 验证设置解析消费者，`EditorSettingsTextTest` 验证无分配的 borrowed key 查找、LF/CRLF、
UTF-8 与统一数值解析；这些不替代真实 Editor 交互测试。类型迁移本身不产生性能提升结论。

安装门禁应另外验证 `Tina::GameSDK` 的 STATIC 类型、仅一个第一方 export、旧 target 不存在，以及极小
`tina_sdk_archive_probe` 的 build-id/体积。`tools/windows/RunSdkConsumerGate.ps1 -SkipEngineBuild` 仅用于
调用方已确认同一源指纹的集中构建成功后，避免重复编译引擎。

Tina 使用 GoogleTest 1.17.0。CMake 生成多个独立 executable，构建后逐个直接运行；项目不注册
CTest 测试。测试进程任一返回非0即失败。

### Editor BC1 导入设置

完成 Inspector 与重开恢复的代码和文档后，集中增量构建 Editor 和 Editor App 的现有测试程序。
专项通过实际 PNG、导入状态和 Catalog 检查 BC1 默认采样、自定义 Point/Clamp/无 mip、规则图集及 1 × 1 图片，
重开后压缩设置、mip 意图、AssetId 与网格必须保持。再次导入应报告干净复用。
Inspector 压缩按钮必须按 Auto → RGBA8 → BC1 → BC3 → Auto 循环，实际格式摘要应显示 BC1。
未应用的设置可 Revert，格式切换保持纹理 AssetId。透明源图应用 BC1 时应报错并保留旧包和导入状态，
改用 BC3 或 RGBA8 后可重试。无窗口交互只证明输入和状态链路，真实 GPU 画面与人工键鼠验收另行记录。

2027-01-01 的集中验证已完成 192 项 Editor 回归、112 项 BC1 专项检查，以及候选和正式路径的 2D/3D 短运行。
本机仅更新 Release Editor，具体身份、首次失败与清理记录见 [Editor BC1 验收](evidence/editor-bc1-import-windows.md)。

### 安装 SDK 的场景加载失败回滚

先完成消费者代码和文档，再统一构建、运行。外部 target
`tina_sdk_scene_load_rollback_probe` 默认不构建，只链接安装的 `Tina::GameSDK`，
通过公开 `loadWorld2DSceneFromFile()` 覆盖文件读取、解析、实例化、索引和 gameplay 字节复制。
该可执行文件独立替换分配器，并将文件和 World 的 PMR 接入同一计数器，不影响 SDK 或其他进程。

```powershell
cmake -S tests/sdk_consumer -B D:/Tina-scene-rollback-check -G "Visual Studio 18 2026" -A x64 '-DCMAKE_CONFIGURATION_TYPES=Debug;Release' -DCMAKE_PREFIX_PATH=D:/ProgramData/Tina
cmake --build D:/Tina-scene-rollback-check --config Debug --target tina_sdk_scene_load_rollback_probe --parallel 2 -- /nr:false
cmake --build D:/Tina-scene-rollback-check --config Release --target tina_sdk_scene_load_rollback_probe --parallel 2 -- /nr:false
D:/Tina-scene-rollback-check/Debug/tina_sdk_scene_load_rollback_probe.exe <new-debug-evidence-directory>
D:/Tina-scene-rollback-check/Release/tina_sdk_scene_load_rollback_probe.exe <new-release-evidence-directory>
```

证据目录必须不存在，其父目录须已存在。每个配置分别在普通场景和带三级 Prefab 的场景上，
使用初始预留 0 和 128。先运行成功基线取得可注入分配次数，再逐个位置注入一次 `std::bad_alloc`。
每次失败检查原有三个实体的 ID、组件地址、层级、metadata、transform、Marker、Camera
和序列化字节，随后在同一 World 立即重试，检查索引、重名查询、全部 gameplay 字节和 Prefab 后代。
失败场景发布过的 ID 在重试后仍须无效。每个 World 析构后，所跟踪的存活分配块与字节都须为 0。
`summary.json` 和逐项 `trials.jsonl` 分开记录索引返回失败与 gameplay 复制抛出异常。

MSVC Debug 的迭代器跟踪对象会在 STL 的 `noexcept` 构造中分配。为避免将该诊断机制的
终止行为误报为引擎回滚失败，Debug 不向与 `std::_Container_proxy` 等大的分配注入错误，
此排除也包括同尺寸的普通数据分配。报告用 `excludedAllocationSize` 和各 case 的
`excludedAllocations` 公开该限制，这些分配仍参与泄漏统计。Release 不做此豁免。
gameplay 固定为 3,071 字节，低于 MSVC 大块分配对齐阈值，以独立辨认复制阶段。

此项只证明受测路径的一次性 C++／PMR 分配失败。失败后的错误构造和回滚可以继续分配，
不代表持续内存耗尽、C allocator、任意用户回调异常、OS 文件错误或完整 Editor 操作均已验收。
World 可保留预留空间，已销毁新实体的 generation 和 revision 无须恢复原数值。
本机两配置的实测身份、结果和首次失败见[场景加载回滚记录](evidence/scene-load-rollback-sdk-windows.md)。

### BC1 / BC3 安装 SDK 的 GPU 像素专项

先完成消费者和检查脚本，再统一构建并运行。外部工程入口为 `tests/sdk_consumer`，
`tina_sdk_bc_texture_gpu_probe` 仅在安装包含 Desktop 和 RenderBgfx 时提供，默认不随消费者构建。
只链接安装后的 `Tina::GameSDK`，不借用源码树或其他 worktree 的构建目录。

```powershell
cmake -S tests/sdk_consumer -B <consumer-build> -A x64 -DCMAKE_PREFIX_PATH=D:/ProgramData/Tina '-DCMAKE_CONFIGURATION_TYPES=Debug;Release'
cmake --build <consumer-build> --config Release --target tina_sdk_bc_texture_gpu_probe --parallel 1 -- /nr:false
py -3 -B -m unittest discover -s tools/validation -p test_check_bc_texture_gpu.py
py -3 -B tools/validation/check_bc_texture_gpu.py --api d3d12 --compression bc3 --assetc D:/ProgramData/Tina/bin/tina_assetc.exe --probe <consumer-build>/Release/tina_sdk_bc_texture_gpu_probe.exe --output <new-evidence> --temporary-root <existing-temporary-parent>
```

用 `--compression bc1` 选择不透明 BC1 矩阵，用 `bc3` 选择含透明、半透明和不透明像素的 BC3 矩阵。
只运行当前需要验证的格式。`--api d3d11` 或 `--api d3d12` 为必填项，读取所选后端的真实 backbuffer。
探针对照安装包的版本和 Build ID 校验实际链接归档，报告配置。检查器拒绝后端或 SDK 身份不一致的报告。
显式请求会禁用后端回退，Tina 初始化还会拒绝与请求不同的实际后端。
8×8、12×8、5×3、1×1 PNG 分别以 RGBA8 和所选 BC 格式、mip 开/关导入。
前两组 BC 和全部 RGBA8 应显示正常，5×3、1×1 BC 必须以 `InvalidTextureUpload` 安全拒绝，
负向场景检查错误原因、正常退出和未生成画面，单独标为 rejection，不计作像素通过。
独立解码器检查 RGB565 端点、selector、行顺序及非整块裁剪。BC3 额外检查两种 alpha 调色板
及 48 位 alpha selector，RGB 块始终使用四颜色模式。已知块测试独立于 Tina 与压缩依赖。
探针显式清为不透明白色，并检查未绘制背景像素。按源 alpha 合成后逐像素比较 Point/Clamp 放大区域，
允许 RGB 通道最多 1 级的硬件取整差异。mip 输入另外缩至 1 个物理像素，与最后一级 1×1 mip 比较。
RGBA8 cooked 基础层还必须与源图完全一致。BC3 矩阵要求三类 alpha 均有实际比较像素。
当前固定 Linear 纹理色彩空间、PremultipliedAlpha 混合和 ambientScale=1，
不覆盖 sRGB、UI Image、D3D11/12 以外的后端或性能基准。

未获得画面、上传失败、读回不支持、超时或像素错误均为失败。脚本不自动重试，每次进程记录命令、PID、
退出码、原始双流和耗时，输出目录保留 payload、PPM 与 summary。临时 Catalog 在退出时回收。

2027-01-01 已完成候选和正式安装路径的两套 16 场景矩阵。每套含 12 个像素场景与 4 个安全拒绝场景，
694504 个放大像素和 5 个末级 mip 像素全部匹配。原始崩溃、上传边界修复、双配置安装身份与验收限制
见 [BC1 GPU 验证记录](evidence/bc1-gpu-windows.md)。
随后同一正式 SDK 的 BC3 矩阵 16 场景通过，含三类 alpha 的实际混合像素对照，
最大误差 1 LSB、5 个末级 mip 像素精确匹配。本轮只新增验证入口，
未重跑 BC1 或重发 SDK，详见 [BC3 GPU 验证记录](evidence/bc3-gpu-windows.md)。
同一正式 SDK 随后通过 D3D12 BC1、BC3 各 16 场景。总计 1389008 个放大像素、
10 个末级 mip 像素和 8 个安全拒绝场景全部通过，安装身份保持不变。
详见 [D3D12 BC 验证记录](evidence/d3d12-bc-gpu-windows.md)。

### BC7 安装 SDK 的已知块 GPU 专项

`tina_sdk_bc_texture_gpu_probe` 也接收 BC7。先完成代码和文档，再统一构建同一外部 Release target，
运行 BC7 检查器回归和所需后端矩阵，不重复 BC1／BC3 的 GPU 验证。

```powershell
py -3 -B -m unittest discover -s tools/validation -p test_check_bc7_texture_gpu.py
py -3 -B tools/validation/check_bc7_texture_gpu.py --assetc D:/ProgramData/Tina/bin/tina_assetc.exe --probe <consumer-build>/Release/tina_sdk_bc_texture_gpu_probe.exe --output <new-evidence-directory> --temporary-root D:/ --api d3d11 --expected-build-id <installed-build-id>
```

对 D3D12 单独传入 `--api d3d12` 并指定新的证据目录。工具要求实际链接的 Release SDK 身份匹配，
显式后端禁用 fallback。当前 PNG 导入器没有 BC7 编码选项，本专项通过公开 `asset Texture2D` recipe
发布手写的 Texture2D v2 已知块，再从安装 SDK 打开 Catalog、载入和上传。
载入后的 payload 必须逐字节匹配原输入。

只覆盖 BC7 的单子集 mode 5 和 mode 6。mode 5 分别使用四种 RGBA rotation、独立颜色和 alpha 索引，
mode 6 使用四种端点 p-bit 组合及四位索引。参考解码器拒绝其他模式，固定十六进制块回归独立检查零值、
白色、rotation 和 p-bit。矩阵包括每种模式／变体的 4×4、混合块 8×8、12×8、非整块 5×3 和 1×1，
各运行单级和完整 mip 链，共 24 场景。后两组必须正常拒绝 GPU 上传，不计为像素通过。

放大区域按独立整数端点插值和 alpha 混合比较，每通道容许 1 LSB。mip 场景另对比末级 1×1，
要求三类 alpha、两个模式及四种 rotation 均有实际 GPU 比较。固定 Linear、Point/Clamp、白色背景和
Sprite2D，不覆盖 PNG 到 BC7 编码、其余六种 BC7 模式、sRGB、UI、3D、其他后端或性能基准。
进程失败、空输出和超时均保留原始双流，不自动重试。

2027-01-01 已完成正式安装版 0.6.0 `ebeeeed145333` 的 D3D11／D3D12 各 24 场景，
两后端共 2413568 个放大像素和 20 个末级 mip 像素精确匹配，另有 8 个安全拒绝场景。
独立参考与共用检查器 33 项回归通过，没有重新安装 SDK。具体身份及限制见 [BC7 GPU 记录](evidence/bc7-gpu-windows.md)。

## 基本规则

### 虚拟资源包专项（无窗口）

`tina_package_tests` 独立编译 Core IO/header-isolation，覆盖 TPCK schema、畸形范围/摘要、
长 UTF-8 path、超过 64 MiB 的对象、并发读、byte budget/OOM、原子替换和 view 寿命；
`tina_asset_tests` 另覆盖 Snapshot/异步/增量 cooker/无散文件 fallback。直接运行 executable，不用 CTest。
本轮 profile 为同一 Windows Release warm-cache workload 的前后比较，另列 view/copy 与显式 PMR 计数，
不从微基准推导 FPS，也不把 global-new hook 当作全部 heap 分配。

`tina_assetc` 多纹理导入可直接用同一 SDK 的两款命令行工具做专项检查。脚本需要 Python 3.10+，
先生成两张 PNG，按实际载入的 payload 大小检查带 mip 的 BC3 地表纹理与单层 RGBA8 像素纹理，
并验证同批命令的干净复用。改变地表纹理压缩选项，同时损坏像素纹理 PNG，确认暂存失败时返回解码错误，
原包与导入状态的内容和修改时间不变，且无候选包或候选导入状态。恢复 PNG 后沿用相同的暂存路径重试，
确认只重烘焙地表纹理，保留两个 AssetId，原包及导入状态不变，候选包可再次复用。
随后基于候选包移除像素纹理，检查暂存的新包只保留地表纹理，
且原 AssetId 与 payload 大小不变。移除时复用地表纹理，无需重烘焙，候选包及其导入状态保持不变。
再验证新包可直接复用，包与状态文件的内容和修改时间保持不变。
图集专项使用另一批 PNG，把 Point、Clamp、无 mip 的图集从 2×2 改切为 1×2 并暂存到新包。
检查只重烘焙图集，复用独立纹理，两个纹理的 AssetId 与 payload 大小均不变。
候选包继承两个 Sprite AssetId，其余两个旧条目被移除。每个 Sprite 有一条依赖，候选包通过校验并可直接复用。
图集暂存不修改原包与导入状态的内容和修改时间。生成内容均在专用临时目录，退出时回收。

```powershell
py -3 -B tools/validation/check_assetc_texture_batch.py `
  --assetc D:/ProgramData/Tina/bin/tina_assetc.exe `
  --validator D:/ProgramData/Tina/bin/tina_catalog_validate.exe
```

纹理批处理与 `check_assetc_bc1_import.py` 共用严格的 UTF-8 JSON 进程检查。工具退出码、顶层对象和
`status` 必须同时符合预期。启动失败、超时、空输出、编码错误、JSON 解析或状态不符时，诊断保留
完整 argv、实际及预期退出码、分别标注字节数的原始 stdout/stderr，控制字符以字节转义显示。
超时使用 Python `subprocess.run` 的终止与回收路径，保留可获得的部分输出。检查不会自动重试、
猜测编码、跳过前导日志或从 stderr 提取 JSON。将完整失败诊断随发布日志保留，可继续定位
[BC1 发布记录](evidence/bc1-texture-import-windows.md)中的间歇输出问题。该问题的历史根因仍未确定。

资源 CLI 的报告输出边界可用 `tina_asset_tests --gtest_filter=AssetCliJsonReportTest.*` 检查。
该组覆盖序列化失败、未闭合报告、正文或换行写入失败、延迟刷新失败、抛异常的流及诊断流同时不可用。
真实进程专项覆盖正常管道/文件、只读 stdout 文件句柄，以及 Windows 无读端管道。
两款工具均须在报告无法输出时返回 `1` 并尽力写 stderr。专项还检查输出失败后已提交包仍可验证、干净复用不改包和状态。
这项确定性故障回归不能证明历史间歇空输出异常具有同一根因。

```powershell
py -3 -B tools/validation/check_asset_cli_report_io.py `
  --assetc <build>/bin/Debug/tina_assetc.exe `
  --validator <build>/bin/Debug/tina_catalog_validate.exe
```

Windows 命令行转换由 `tina_asset_tests --gtest_filter=AssetCliUtf8ArgumentsTest.*` 覆盖中文、emoji、空参数、
引号与尾部反斜杠、argv 终止项、多参数存储寿命、非法 surrogate 拒绝和异常边界。
真实 CLI 专项在中文、空格和 emoji 路径下检查纹理图集导入、干净复用、增量暂存、AssetId 稳定及原文件保留，
独立检查 validator 的根目录、自定义包名和缺失包错误。Windows 还向两款工具各传入孤立高、低 surrogate，
要求返回 `2`、提供参数下标并保持零资源写入。脚本不重试，结束时检查临时目录已删除。

```powershell
py -3 -B tools/validation/check_asset_cli_unicode.py `
  --assetc <build>/bin/Debug/tina_assetc.exe `
  --validator <build>/bin/Debug/tina_catalog_validate.exe
```

检查器自身的回归覆盖真实管道、超时、错误输出和两个 CLI 检查脚本失败后的临时文件回收。
仅在授权测试时运行，不调用 CMake 或启动 Editor。

```powershell
py -3 -B -m unittest discover -s tools/validation -p test_check_assetc_json.py
```

1. 先区分用户请求：只要求编译/构建/生成版本时属于所有平台通用的 `compile-only`，不得执行 GoogleTest、
   CTest、sample、smoke、产品/视觉 gate，也不得启动编译产物；用户明确要求测试后才适用下列测试范围规则。
2. 开发中的小功能或单一切片只构建最小受影响 target，并优先用 `--gtest_filter` 运行新增用例及其直接
   回归用例；存在精确 filter 时，不得默认运行整个 executable、完整产品 gate 或无关 backend 矩阵。
3. 一个垂直切片功能闭环后，只扩大到该切片直接影响的 executable 和必要 sample smoke。多个连续小切片
   命中同一测试图时，合并后集中扩大一次，不在每个提交上重复全套验证。
4. 只有 Backlog 大功能/里程碑关闭、共享基础设施或跨模块公开契约变更、release candidate，以及明确要求
   生成正式产品证据时，才运行完整 executable 集、sanitizer、跨平台或完整产品 gate。
5. Windows 多配置输出使用 `bin/Debug` 或 `bin/Release`，不能混用运行时 DLL。
6. 同一 Visual Studio build tree 的 Debug/Release 构建串行执行。
7. 日常门禁不使用 `--clean-first`，不删除 `out/build`。
8. 测试数量是易变证据；架构状态不以固定数量定义。
9. sample exit 0 只证明生命周期/结构化断言；画面正确必须另有 Visual 证据。
10. sanitizer、真实 backend、字体和 accessibility 结果不能由 Null 单元测试替代。
11. 多 worktree 开发先提交并合并功能分支，再在核心集成 worktree 的常驻 build tree 集中验证；不要在
   每个功能 worktree 重复构建 bgfx、shaderc 或完整产品图。
12. 不得跨 worktree 共用 `binaryDir`。Preset 路径基于 `${sourceDir}`，CMake cache 和生成项目绑定源码
   绝对路径；需要隔离验证时使用该 worktree 自己的临时 build tree。
13. 同一提交/工作树的跨环境验证先构建一次，再用 source fingerprint + binary hash 复用产物；secondary
   环境不得为了“确认编译”重复 configure/build/test。最后一个环境完成后回收专用 build tree、容器、
   helper/watchdog/窗口管理器和 agent，并在结果中记录资源状态。
14. `compile-only` 与 test gate 严格分离：前者最多 configure/build 一次最小 target，且
    `testRuns=0`、`sampleRuns=0`；不得运行 GoogleTest、sample、smoke 或 visual/platform gate。相同
    source/toolchain/target 指纹已有成功结果时不重复编译。
15. Linux compile-only、Docker、临时 worktree 和 gate 专用 build tree 默认是 ephemeral。取得退出码与首错
    记录后，无论成功失败都回收，不能为了未来可能运行的测试保留数十 GiB 产物。收尾必须报告 tree 已不存在，
    且 compiler/helper/container/volume/agent 均归零；核心集成常驻 tree 和外部共享 `VCPKG_ROOT` 不在清理范围。

## Editor 开发与验证节奏

本节是上述通用“小功能最小构建/定向测试”规则的 Editor 专项例外，冲突时以本节为准。Editor 按 Backlog
大功能、完整用户工作流或明确里程碑划定统一验证边界，不以单个控件、命令、状态字段、错误修复或源码提交
作为验证边界。

1. 大功能尚未完整闭环时，连续实现其中的小功能和小细节；不得为 Editor 新增或修改测试代码，也不得执行
   configure、build、GoogleTest、CTest、sample、smoke、Visual 或平台 gate。
2. 实施期间只进行源码/API 阅读、定向静态搜索、编译契约人工核对、`git status` 和 `git diff --check`；这些
   静态检查不产生编译通过、测试通过或产品 smoke 通过的结论。
3. 大功能全部实现、交互与错误状态收口、文档同步完成后，在用户授权 test gate 时复用核心常驻 build tree 集中
   执行一次受影响 Editor target 的增量 build、仓库已有的定向 Editor executable，以及该功能确实需要的最短
   2D/3D smoke；若用户只要求编译给其手动测试，则只 build 并交付 `TinaEditor.exe`，不得执行任何产物。
4. 统一 gate 发现问题时，先完成同批问题修复，再只重跑失败项或直接受影响项；不得在每个修复点后重新执行
   整套 gate。完整 UI/Runtime/product/cross-platform 矩阵只用于 Editor 里程碑、release candidate 或明确要求的
   正式产品证据。

Editor 功能完成不以新增测试数量为条件。下文的 Editor 构建、测试和 smoke 命令都是“大功能统一 gate”入口，
不是日常小切片实施步骤。

## Compile-only 结果口径

所有平台 compile-only 的通过条件都只有“指定最小 target 编译 exit 0”。它不产生测试通过、sample 生命周期、真实
backend、sanitizer 或视觉结论；报告中不得出现相应的 passed 表述。需要这些结论时另开 test gate，优先复用
同一 source fingerprint 与 binary hash，直接运行对应 executable，不再次 configure/build。

| 请求类型 | configure/build | GoogleTest / sample | 临时资源生命周期 |
| --- | --- | --- | --- |
| Windows/Editor 编译给用户手动测试 | 常驻 build tree 中只构建指定 target | 一律不运行，也不启动 `TinaEditor.exe` | 保留核心常驻 tree；报告产物与进程状态 |
| 仅验证 Linux 编译 | 每个 source/toolchain/target tuple 最多各一次 | 一律不运行，`testRuns=0 sampleRuns=0` | 记录编译结果或首错后立即回收 |
| 同一轮 Linux 编译 + test gate | 只在 primary 构建一次 | 直接复用刚生成且 hash 匹配的 binary，各运行一次 | 最后一个 gate 结束后立即回收 |
| secondary helper/container 验证 | 不 configure、不 build | 不重复 GoogleTest/workspace smoke，只运行该环境独有的 helper probe | probe 结束后回收该环境及共享临时 tree |

后续只要求确认同一 tuple 是否编译通过时，复用已经记录的成功结论，不重新创建 build tree。后续确实需要运行
此前未要求的测试、但临时 binary 已按规则回收时，应把它作为新的 test gate 排期；不能以此为理由让
compile-only tree 跨任务常驻，也不能把重建成本隐藏成 compile-only 的“再次验证”。

推荐的结果与资源记录：

```text
mode=compile-only tuple=<source/toolchain/target fingerprint>
configureRuns=0|1 buildRuns=0|1 testRuns=0 sampleRuns=0
buildTree=<path> buildTreeState=absent
stagingTreeState=absent installTreeState=absent consumerTreeState=absent temporaryDirectoriesState=absent
ownedTemporaryBytesBefore=<bytes> ownedTemporaryBytesAfter=0
compilerProcesses=0 linkerProcesses=0 helperProcesses=0 watchdogProcesses=0 windowManagerProcesses=0
containers=0 namedVolumes=0 oneShotImages=0 ownedBuildCacheBytesAfter=0 agents=0
retainedCaches=<owner + path-or-id + bytes + 保留原因；没有则为 none>
cleanupStatus=complete
```

若清理前发现 build tree 异常增长，先按 `out/build` 直接子目录记录占用和 owner，再只删除本轮 ephemeral tree；
不递归扫描整个仓库，不删除核心 Windows 增量 tree，不清空共享 vcpkg cache，不执行全局 Docker prune。上面任一
临时资源状态非零、`buildTreeState` 不是 `absent`，或存在未登记的保留目录，都必须将 gate 标记为收尾未完成，
不能报告“资源已释放”。无法查询的字段必须写 `unknown` 和原因，不能用 `0` 代替未知状态。

## 安装版 SDK 弹窗像素测试

Windows 的 `tina_sdk_dialog_pixel_probe` 只链接已安装的 `Tina::GameSDK`。它使用隐藏窗口和 D3D11，
关闭 MSAA。下面的命令在仓库根目录执行，`$sdk` 指向带运行库的独立 Desktop SDK。

```powershell
$sdk = 'D:/ProgramData/Tina'
$build = 'out/build/sdk-dialog-pixels'
cmake -S tests/sdk_consumer_desktop -B $build -G 'Visual Studio 18 2026' -A x64 `
    "-DCMAKE_PREFIX_PATH=$sdk" -DCMAKE_CONFIGURATION_TYPES=Release
cmake --build $build --config Release --target tina_sdk_dialog_pixel_probe -- /nr:false /p:VcpkgEnabled=false
$savedPath = $env:PATH
try {
    $env:PATH = "$sdk/dependencies/bin;$savedPath"
    & "$build/Release/tina_sdk_dialog_pixel_probe.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Dialog pixel check failed' }
} finally { $env:PATH = $savedPath }
```

测试在 683×384 逻辑窗口中打开超高的可滚动弹窗，分别读取初始画面和滚动到底后的 RGBA8 帧。
预期边界根据窗口、显式宽度和边距计算。逐像素检查遮罩与四边，确认内容区内发生滚动、底部按钮可见，
内容区外的 RGB 保持不变。系统缩放为 200% 时应报告 `framebuffer=1366x768 marginLTRB=143,32,143,32 borderXY=2,2`。
其他缩放按实际帧缓冲尺寸换算，不能作为 200% 的实测证据。此项不验证字形质量或跨显示器 DPI 切换。

## 安装版 SDK 中文像素对齐测试

Windows 上带 `UIFreetype` 的 Desktop SDK 可以单独构建 `tina_sdk_text_snap_probe`。
该目标只链接 `Tina::GameSDK`，使用隐藏窗口、D3D11 和关闭 MSAA 的主帧缓冲。
在仓库根目录执行下列命令。字体必须含“生命魔法背包装备”八个汉字，缺少字体或缺字会使测试失败。

```powershell
$sdk = 'D:/ProgramData/Tina'
$build = 'out/build/sdk-text-snap'
cmake -S tests/sdk_consumer_desktop -B $build -G 'Visual Studio 18 2026' -A x64 `
    "-DCMAKE_PREFIX_PATH=$sdk" -DCMAKE_CONFIGURATION_TYPES=Release
cmake --build $build --config Release --target tina_sdk_text_snap_probe -- /nr:false /p:VcpkgEnabled=false
$savedPath, $savedFont = $env:PATH, $env:TINA_UI_FONT_PATH
try {
    $env:PATH = "$sdk/dependencies/bin;$savedPath"
    $env:TINA_UI_FONT_PATH = (Resolve-Path 'resources/fonts/SourceHanSansSC-Regular.otf').Path
    & "$build/Release/tina_sdk_text_snap_probe.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Text snap check failed' }
    & "$build/Release/tina_sdk_text_snap_probe.exe" --edit
    if ($LASTEXITCODE -ne 0) { throw 'TextEdit pixel check failed' }
} finally {
    $env:PATH, $env:TINA_UI_FONT_PATH = $savedPath, $savedFont
}
```

测试用 `TextShaper` 取得基线，通过实际帧缓冲尺寸换算物理像素。在同一个 Label 上连续读取 10 帧，
用 `None` 下的整数起点和横移 ¼ 像素两帧作参照。在相同坐标只改对齐模式时，`Baseline` 应保留横向小数，
`RunOrigin` 应对齐两轴，`None` 应恢复纵向小数。未对齐的 ¼ 像素位移必须更接近正向平移，
灰度绝对差之和须为整像素平移差值的 ⅛ 到 ½。对齐轴移动 ¾ 像素后应与参照平移一个像素的结果一致，
每个灰度值最多相差 1 级。复位后 RGB 要与首帧完全相同。此项检查当前显示比例下的切换和位移，
字形与原始轮廓的误差另见[中文小字号读回测试](#中文小字号读回测试)。

加 `--edit` 时单独检查单行 TextEdit 的 `RunOrigin` 对齐。第一帧保留完整文字作参照，随后把内容区缩窄到约
56 逻辑像素。依次选中末尾三个字、反向选择、收起选区、选到行首、全选至行尾，最后清除焦点，共读取 7 帧。
字形用红色，选区用绿色，光标用蓝色。测试按字体的实际插入点和帧缓冲比例预测三层的位置，逐像素检查
字形平移、选区覆盖和光标宽度。滚动后红色通道最多差 1 级，内容框外保持黑色。失焦后应恢复行首文字，
选区和光标都消失。测试通过公开接口设置焦点和选区，未模拟鼠标或输入法。

## 安装版 SDK 输入框拖选与输入法测试

带 `UIFreetype` 的 Desktop SDK 可单独构建 `tina_sdk_text_drag_probe`。复用上一节的 CMake 配置，
在同一个 PowerShell 窗口执行下列命令。这个测试使用思源黑体的等宽汉字，字号为 11.875 逻辑像素。

```powershell
cmake --build $build --config Release --target tina_sdk_text_drag_probe -- /nr:false /p:VcpkgEnabled=false
if ($LASTEXITCODE -ne 0) { throw 'TextEdit drag build failed' }
try {
    $env:PATH = "$sdk/dependencies/bin;$savedPath"
    $env:TINA_UI_FONT_PATH = (Resolve-Path 'resources/fonts/SourceHanSansSC-Regular.otf').Path
    & "$build/Release/tina_sdk_text_drag_probe.exe"
    if ($LASTEXITCODE -ne 0) { throw 'TextEdit drag check failed' }
    & "$build/Release/tina_sdk_text_drag_probe.exe" --ime
    if ($LASTEXITCODE -ne 0) { throw 'TextEdit IME check failed' }
    & "$build/Release/tina_sdk_text_drag_probe.exe" --ime-multiline
    if ($LASTEXITCODE -ne 0) { throw 'Multiline TextEdit IME check failed' }
} finally {
    $env:PATH, $env:TINA_UI_FONT_PATH = $savedPath, $savedFont
}
```

`PlatformFrameBuilder` 同时提交指针事件与帧末按键状态，`EngineHost` 负责路由和布局发布。
每档先记录八个汉字的字形位置，再把输入框缩窄至四字加光标宽度。按下主键后拖出右侧，
反向拖出左侧，再次右拖并回到框内，最终在右侧松键。静止帧只推进 UI 时钟，分别检查停留
49 毫秒和 50 毫秒的结果、反向重新计时、按已发布偏移命中以及松键后停止滚动。
在 `updateUI` 读取选区，在 `submitFrame` 对照字形平移、选区两端、光标和平台收到的逻辑插入位置。
默认模式每档提交 24 帧。

加 `--ime` 时每档提交 11 帧。首帧记录“生命魔法背包装备技能书”的字形，缩窄后选中“背包”，
预编辑“技”和“技能书”，在文字不变时移动组合光标并触发横向滚动。取消应恢复原选区和视口。
再次预编辑后，按 Windows 后端的顺序在同一帧提交 `Ended` 和 `TextInputTransition`。
正文只替换一次，确认时字形和光标保持原位，预编辑颜色消失。失焦后平台应收到空的插入位置。
测试分别核对更新阶段的正文与选区、平台收到的逻辑光标矩形和绘制指令中的字形、选区与光标。

加 `--ime-multiline` 时每档提交 15 帧。首帧记录十二个汉字，随后启用两行可见、每行两字的
`SoftWrap` 视口。选中“背包”后，第一行显示选区，第二行的“装”前显示光标。预编辑从“技”变为
“技能书页”后，仅移动组合光标使视口在“技能／书页”和“书页／装备”之间往返。每帧核对可见字形、
预编辑着色、裁剪框、选区和光标所在行，以及平台收到的逻辑矩形。取消后须恢复原来的“背包／装备”
和选区。再次预编辑并确认后，正文为“生命魔法技能书页装备”，光标仍在“装”前。失焦后保留滚动位置，
清除绘制光标和平台定位。

三种模式都用受控平台帧模拟 100%、125%、150%、175%、200% 缩放，验证到渲染指令提交为止。
不操作系统鼠标，不创建原生窗口，不验证真实显示器切换、系统输入法候选窗口或 GPU 输出。

## UI 细线读回测试

Windows 上的 `tina_ui_line_coverage_probe` 使用隐藏窗口和 D3D11，关闭 MSAA。与图集颜色测试一样，
需要显式构建，不加入默认无 GPU 测试集。

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug --target tina_ui_line_coverage_probe --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_line_coverage_probe.exe
```

测试保持 210×210 帧缓冲不变，依次提交 210、168、140、120、105 逻辑单位的正方形视口，
对应 100%、125%、150%、175%、200% 的 UI 投影。每帧从 `makeCanvasLine` 经过布局、绘制快照和
DisplayList 到主窗口回读。黑底白线的 RGB 值应等于像素覆盖面积乘以 255。逐像素检查水平线、
反向竖线的线身与平头端点，45° 斜线按像素内三角形面积计算。纯黑、纯白要求精确匹配，部分覆盖
允许 1 级量化偏差。GoogleTest 报告按缩放比例记录穿过线身的连续三个像素值。
此项验证同一设备上的逻辑到物理像素投影，不覆盖系统 DPI 切换、多显示器或跨 GPU 金标。

## 中文小字号读回测试

Windows 的 `tina_ui_glyph_coverage_probe` 需要 D3D11 和启用 FreeType 的测试构建。默认使用仓内思源黑体，
也可在配置阶段通过 `TINA_UI_FONT_PATH` 指定含下列等宽汉字的轮廓字体。缺少字体或缺字时跳过，
不把占位方块计为通过。这个测试需要显式构建，默认无 GPU 测试集不依赖它。

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug --target tina_ui_glyph_coverage_probe --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_glyph_coverage_probe.exe
```

同一个 Label 以 12 逻辑像素显示“生命魔法背包装备”。测试关闭 MSAA，从 100% 到 200% 每次增加 25%，
同步改变 UI raster scale 和逻辑视口，覆盖 12、15、18、21、24 物理像素/em。随后用 16 逻辑像素和 150% 缩放
在不同横向起点验证相同的 24 物理像素/em，再用 200% 缩放覆盖 23、25、27、29、30、31 物理像素/em，
检查四点采样、平滑混合和单点采样的交界。横向起点为 8.5 逻辑像素，
基线按默认策略吸附。参照图直接用 FreeType 在两个方向各放大 8 倍、关闭 hinting 绘制原始轮廓，
再将每组 8×8 灰度值平均，不读取 MSDF 图集或着色器结果。

GoogleTest 报告记录每档白色笔画的覆盖面积、误差及偏差最大的像素位置。总面积偏差最多 2%，
逐像素绝对误差之和必须小于参考总面积的 5%。单像素覆盖率差在 24 物理像素/em 及以下必须小于 0.25，
其余字号必须小于 0.45。
回到 100% 后整帧必须与首帧逐字节一致，
所有帧的图集页修订号必须相同。可将环境变量 `TINA_UI_GLYPH_CAPTURE` 设为现有目录下的 BMP 文件路径，
按上述顺序逐行查看 GPU 读回（左）和轮廓参考（右）。此项不模拟系统切屏，也不测量 GPU 上传次数。

## 图集颜色读回测试

Windows 上可单独运行 `tina_ui_image_color_probe`。它需要 D3D11 设备，用隐藏窗口读回一帧，
不加入默认构建或无 GPU 测试集。使用已配置的 2D 构建目录执行以下命令。

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug --target tina_ui_image_color_probe --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_image_color_probe.exe
```

同一帧比较 UI 纯色、ImageQuad 和无光照调色的 Sprite2D。每个 RGB 通道覆盖全部 256 个字节值，
另含两组图集色、半透明和全透明色。最近邻放大 4 倍，每个色块横向检查 4 个像素。
不透明 `Linear` 样本和纯色必须逐字节匹配，`Srgb` 对照按标准解码曲线计算。硬件解码和白底透明混合
允许每通道 1 级舍入差异。此测试只覆盖[直接呈现](ui.md#像素图集与纯色对齐)。

### 安装 SDK 的 Retained UI 颜色验收

`tests/sdk_consumer` 另提供默认不构建的 `tina_sdk_direct_color_gpu_probe`，只链接安装的 `Tina::GameSDK`。
它通过 `Desktop::CreateEngine` 创建窗口，在正常 State 生命周期中上传相同字节的 Linear 和 Srgb 纹理，
以 root-scoped image resolver 显示 Retained UI Image，另绘制同色面板和 Sprite2D。不需要游戏资源或字体。
探针核对已发布图片布局、窗口尺寸、frame pin 释放及两张纹理退役，运行 24 帧并读取真实 backbuffer。
显式指定 D3D11 或 D3D12，禁用后端回退，同时核对安装包和实际归档的版本、Build ID。

```powershell
cmake -S tests/sdk_consumer -B D:/Tina-direct-color-check -G "Visual Studio 18 2026" -A x64 -DCMAKE_CONFIGURATION_TYPES=Release -DCMAKE_PREFIX_PATH=D:/ProgramData/Tina
cmake --build D:/Tina-direct-color-check --config Release --target tina_sdk_direct_color_gpu_probe --parallel 2 -- /nr:false
py -3 -B -m unittest discover -s tools/validation -p test_check_direct_color_gpu.py
py -3 -B tools/validation/check_direct_color_gpu.py --probe D:/Tina-direct-color-check/Release/tina_sdk_direct_color_gpu_probe.exe --api d3d12 --expected-build-id <installed-build-id> --output <new-evidence-directory>
```

每帧有 274 个 RGBA8 色块，前三个通道各覆盖全部 256 个字节值。两组图集颜色各覆盖
0、1、32、64、127、128、192、254、255 的 alpha。五行分别是 Sprite Linear、Image Linear、
UI 纯色、Image Srgb、Sprite Srgb，独立 Python 曲线对照白底合成结果。
不透明 Linear 和纯色要求完全一致，硬件 sRGB 解码及半透明混合容许 1 LSB 舍入差异。
检查器覆盖每个色块的内部像素，拒绝缺色块、无画面、身份错误、超时和读回失败，无自动重试。
每次使用新证据目录，保留命令、PID、退出码、双流、探针 hash、PPM 与逐行像素统计。
本项仅覆盖直接呈现，未开启后处理、调色或场景光照，不代表 3D sRGB 或性能验收。

2027-01-01 的正式安装版已通过 D3D11 与 D3D12 各 24 帧、合计 175,360 个像素对照。
结果、首次配置失败和安装身份见[安装 SDK 颜色记录](evidence/direct-color-sdk-windows.md)。

### 安装 SDK 的 Mesh3D sRGB 颜色验收

`tina_sdk_mesh_srgb_gpu_probe` 是默认不构建的外部消费者，只链接安装版 `Tina::GameSDK`。
24 个 RGBA8 色块覆盖 sRGB 分段阈值附近、黑白、两组游戏图集颜色，以及
0、1、64、128、192、254、255 的 alpha。每帧 16 行分别组合 static/skinned、base color/emissive、
Opaque/Blend 和 Srgb/Linear。skinned 使用单 joint identity palette。

Linear 控制纹理使用解码值向上量化后的 RGBA8 RGB，再通过实例颜色或 emissive factor 补偿，
使其与 Srgb 组具有相同线性亮度。alpha 不参与传递函数或补偿。无方向光、点光、聚光或 IBL，
ambientScale=0.5、metallic=0、roughness=1，独立参考包含环境反射的 0.005 镜面项。

```powershell
cmake -S tests/sdk_consumer -B D:/Tina-mesh-srgb-check -G "Visual Studio 18 2026" -A x64 -DCMAKE_CONFIGURATION_TYPES=Release -DCMAKE_PREFIX_PATH=D:/ProgramData/Tina -DTina_DIR=D:/ProgramData/Tina/lib/cmake/Tina
cmake --build D:/Tina-mesh-srgb-check --config Release --target tina_sdk_mesh_srgb_gpu_probe --parallel 1 -- /nr:false
py -3 -B -m unittest discover -s tools/validation -p test_check_mesh_srgb_gpu.py
py -3 -B tools/validation/check_mesh_srgb_gpu.py --probe D:/Tina-mesh-srgb-check/Release/tina_sdk_mesh_srgb_gpu_probe.exe --api d3d11 --expected-build-id <installed-build-id> --output <new-evidence-directory>
```

一次调用分别运行 direct 和 HDR，各 24 帧。HDR 开启公共 `setPrimaryPostProcess`，
tone mapping=None、exposure=1，并要求 post-process 计数和运行时中间目标峰值至少为 2。
`EngineHost` 在调用 State `onExit` 前关闭主后处理目标，因此退出统计必须为 0。
直接路径先编码再进行表面混合，HDR 路径在线性目标混合后最终编码，参考分别计算。
每组色块内部像素必须处于独立曲线参考的每通道 1 LSB 内，Srgb 与 Linear 对照之间最大 2 LSB。
不自动重试，不覆盖已有证据目录。消费者检查尺寸稳定、frame pin 全释放、192 个 material 解绑、
48 个 mesh 和两张纹理接受退役并完成。额外的 `static-only` 探针参数用于隔离实例路径，
标准矩阵要求该诊断模式关闭，且 static/skinned 的提交与可见数量各为 192。

复用消费者构建树切换 SDK 前缀时，除 `Tina_DIR` 外还要更新仍指向旧安装的依赖包缓存，
并核对生成项目的实际库路径。本轮曾发现仅修改 `CMAKE_PREFIX_PATH` 会保留旧依赖路径。

2027-01-01 的正式 SDK 0.6.0 / `bf809ef4cfe7` 已通过 D3D11、D3D12 的上述四组矩阵，
共检查 442,368 个色块内部像素。独立参考误差至多 1 LSB，成对误差至多 1 LSB。

本项不覆盖真实动画形变、动态光源、法线贴图、PNG/glTF cook、压缩纹理、Mask、
其他 tone-mapping 算子、HDR 原始浮点目标读回或性能基准。运行结果见
[Mesh3D sRGB 记录](evidence/mesh-srgb-sdk-windows.md)。

### 安装 SDK 的瞬态几何预算与同帧重试

外部消费者 `tina_sdk_transient_budget_gpu_probe` 仅链接已安装的 `Tina::GameSDK`，默认不构建。
测试通过 `CreateEngineOptions::wrapWindowSurfaceRenderDevice` 在真实设备上检查提交和呈现。
游戏状态只负责在第 12 帧请求退出。窗口保持隐藏，读回使用实际 framebuffer 的物理像素。
Windows 下通过 `tina_install_product()` 按当前配置复制所有间接依赖，包含 FreeType 需要的 PNG 和 zlib。
正式版 0.6.0（`bf809ef4cfe7`）附带的 FriBidi 两种配置使用同名文件。下例显式指定 Debug 库及 DLL，
避免独立消费者在找不到 `fribidid.lib` 时选择 Release 文件。此参数适用于带预编译依赖的 Windows 安装。

```powershell
$sdk = 'D:/ProgramData/Tina'
$build = 'out/sdk-transient-consumer'
cmake -S tests/sdk_consumer -B $build -G "Visual Studio 18 2026" -A x64 `
    "-DCMAKE_CONFIGURATION_TYPES=Debug;Release" "-DCMAKE_PREFIX_PATH=$sdk" "-DTina_DIR=$sdk/lib/cmake/Tina" `
    "-DFriBidi_LIBRARY_DEBUG:FILEPATH=$sdk/dependencies/debug/lib/fribidi.lib" `
    "-DFriBidi_DLL_DEBUG:FILEPATH=$sdk/dependencies/debug/bin/fribidi-0.dll"
if ($LASTEXITCODE) { throw 'Configure failed' }
py -3 -B -m unittest discover -s tools/validation -p test_check_transient_budget_gpu.py
if ($LASTEXITCODE) { throw 'Checker tests failed' }
foreach ($config in 'Release','Debug') {
    cmake --build $build --config $config --target tina_sdk_transient_budget_gpu_probe --parallel 1 -- /nr:false
    if ($LASTEXITCODE) { throw 'Build failed' }
    $id = (Get-Content -Raw "$sdk/share/Tina/sdk-$config.json" | ConvertFrom-Json).buildId
    foreach ($api in 'd3d11','d3d12') {
        py -3 -B tools/validation/check_transient_budget_gpu.py --probe "$build/transient/$config/tina_sdk_transient_budget_gpu_probe.exe" --configuration $config --api $api --expected-build-id $id --output "$build/evidence/$config-$api"
        if ($LASTEXITCODE) { throw 'Transient budget check failed' }
    }
}
```

每次调用需要全新的证据目录，按离屏 UI 或 Sprite2D、顶点或索引限额组合运行四个独立进程。
每帧的离屏目标经 Copy、ToneMapping None 输出，再叠加主窗口 UI。先连续两次提交超限数据，
要求返回 `TransientBufferCapacityExceeded`，提交、呈现、绘制和资源计数保持不变。
移除一个 UI 四边形后，在同一个帧号上重新提交。顶点和索引需求从 624 和 72 字节降到 416 和 48 字节，
其中一项恰好达到上限。Sprite2D 的 192 字节顶点数据之后需要 16 字节对齐填充。

检查器核对配置、构建标识、需求峰值、拒绝原因、帧计数、资源释放和探针文件哈希。
逐像素检查最后一帧的绿色离屏图形、蓝色主窗口图形以及黑色背景，容差为每通道 1 LSB。
被拒绝请求独有的品红色方块不能出现在读回中。每个进程限时 120 秒，首次失败即停止并保留日志。
本项覆盖配置上限触发的拒绝，不模拟后端句柄耗尽，也不衡量帧时间和显存占用。
Windows 两种配置和两个后端的最终结果见[瞬态几何预算验收记录](evidence/transient-budget-sdk-windows.md)。

## Windows UI 快速门禁

MSDF/多语言/约束/UIPanel 的本轮统一门禁计划及结果入口：[诊断与交付报告](ui-text-msdf-report.md)。旧 R8 fixture 必须迁移为 RGBA8，并区分 glyph 数与 scalar 数；不能放宽断言来保留一字符一 glyph 的假设。集中验证 `tina_ui_tests`、`tina_ui_freetype_tests`、`tina_ui_render_integration_tests`、`tina_runtime_ui_tests`、`tina_render_tests`、`tina_render_bgfx_tests` 及真实 shader/font cook。

UI 日常修改使用统一入口，脚本负责增量构建、直接运行 GoogleTest、传递 filter 和编译进程退出检查：

```powershell
# 完整 tina_ui_tests
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunMsvcUiTests.ps1

# 定向回归
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunMsvcUiTests.ps1 `
  -GTestFilter 'UITextPaintEmitterTests.*:*Text*:*Ime*:*Paint*'

# 已确认 binary 对应当前源码时，只运行测试
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunMsvcUiTests.ps1 `
  -SkipBuild -GTestFilter 'UITextPaintEmitterTests.*'

# UI-MOTION-002 focused regression gate (build the affected targets first, then
# run the UI, Runtime facade, and workload assertions).
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunMsvcUiTests.ps1 `
  -SkipBuild -GTestFilter 'UIMotionTests.*'
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_runtime_ui_tests.exe `
  --gtest_filter='PrimaryWindowUICapabilityTest.TimelineFacadeOwnsDefinitionPlaybackAndExpiry'
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench_tests.exe `
  --gtest_filter='UIBenchmarkWorkloadsTests.*Timeline*'
```

### UI-DIALOG-001 集中 gate

Dialog storage/API、Runtime facade、Editor 与 sample consumer、测试和文档全部闭环后，复用常驻
`windows-msvc-vnext-bgfx-product-2d` tree 一次性增量构建，不在内部迁移切片重复 configure/build/test：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_ui_tests tina_runtime_ui_tests tina_editor_app_tests tina_editor_desktop `
           tina_sample_ui_showcase tina_sample_desktop_shell --parallel 2 -- /nr:false

out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_tests.exe `
  --gtest_filter='UIDialogTest.*:UIComponentProfileTest.*Dialog*'
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_runtime_ui_tests.exe `
  --gtest_filter='PrimaryWindowUICapabilityTest.*Dialog*'
```

随后直接运行完整 `tina_ui_tests.exe`、`tina_runtime_ui_tests.exe` 与 `tina_editor_app_tests.exe`，再执行
Showcase、Desktop Shell 以及 Editor 2D/3D 的既有最短 auto-demo smoke。必须分别验证初始 closed、intent/commit
边界、focus 进入/恢复、幂等、single-open 冲突、wrong-root/stale/generation 清理、dirty capacity 失败原子性、
Runtime phase expiry，以及三个产品 consumer 的最终 Dialog closed 证据。

### UI-GRID-COLLECTIONS 集中 gate

VirtualGridView/DataGrid 与 Editor consumer 的源码、测试和文档全部闭环后，复用常驻
`windows-msvc-vnext-bgfx-product-2d` tree 做一次集中增量构建；不得在内部小切片重复 configure/build/test：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_ui_tests tina_runtime_ui_tests tina_editor_app_tests tina_editor_desktop `
  --parallel 2 -- /nr:false

out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_tests.exe `
  --gtest_filter='UIVirtualGridViewTest.*:UIDataGridTest.*'
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_runtime_ui_tests.exe `
  --gtest_filter='UIInputRouteProducerTest.*Grid*:PrimaryWindowUICapabilityTest.DataGridFacade*'
```

随后直接运行完整 `tina_ui_tests.exe`、`tina_runtime_ui_tests.exe` 与既有 `tina_editor_app_tests.exe`，并执行
`TinaEditor.exe --auto-demo --frames=70 --frame-delay-ms=0 --workspace=2d|3d` 两个最短产品 smoke。逻辑门禁覆盖
100k logical item/row、固定 item/column/row/cell pool、响应式列、双轴/单轴 scrollbar、Pointer/Keyboard/Gamepad、
disabled navigation、selection/semantics/paint、capacity overflow、失败原子 publication 和 warmup 后 PMR allocation
不增长。具体 pass 数只能在本轮 executable 实际运行后回写 Backlog，不能由测试源码数量推断。

### UI-PAINT-002-A 逐角圆角统一 gate

强类型四角 authoring 是跨 UI/Integration/Render 的公开契约改动。源码、测试、Showcase 与文档全部完成后，
复用常驻 `windows-msvc-vnext-bgfx-ui-freetype` Debug tree 一次性增量构建；不重新 configure、不使用 CTest：

```powershell
cmake --build --preset windows-vnext-bgfx-ui-freetype-debug `
  --target tina_ui_tests tina_runtime_ui_tests tina_ui_render_integration_tests `
           tina_render_bgfx_tests tina_bench_tests tina_sample_ui_showcase `
  --parallel 2 -- /nr:false

out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_ui_tests.exe
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_runtime_ui_tests.exe
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_ui_render_integration_tests.exe
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_render_bgfx_tests.exe
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_bench_tests.exe
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_sample_ui_showcase.exe `
  --auto-demo --frames=120 --frame-delay-ms=0
```

逻辑断言覆盖四角 retained/canvas copy、rounded shadow/border/inset fill、descriptor/setter/Canvas/bridge 非法值
原子拒绝、逐角 anisotropic 投影与 checksum。`CornerRadius` direct transition 从非 uniform authored 值启动必须
返回 `InvalidStyle`，显式 keyframe0 的 scalar timeline 则允许启动并发布 uniform presentation。当前 Showcase smoke
还必须输出 `controls=24`、`componentProfiles=3`、`workbenchBands=5`、`asymmetricCornerProducts=3` 与
既有生命周期/图片/主题字段。rounded descendant clip、
backdrop/blur、per-corner Motion、新 shader/material 与跨 GPU/DPI golden 不由该 gate 证明。

2026-08-17 在上述常驻 tree 完成统一 gate，所有命令均 exit 0：

- 六个 target 增量 build：FastCtx job `j-ma0flp`；
- `tina_ui_tests` 672/672、`tina_runtime_ui_tests` 130/130、`tina_ui_render_integration_tests` 28/28；
- `tina_render_bgfx_tests` 111/111、`tina_bench_tests` 10/10；
- UI Showcase 120 帧 smoke：`status=ok`、`frames=120`、`controls=21`、`asymmetricCornerProducts=3`、
  `imageAtlasReleased=true`、`imageAtlasInvalidated=true`、`uiRootsCreated=1`、`uiRootsReleased=1`。

默认 topology 是 `windows-msvc-vnext-bgfx` Debug；没有 build tree 时自动 configure，已有 tree 由
CMake 在需要时自动 regenerate。脚本使用 `/nr:false`，不应再在调用处追加 `/m:2 /v:m`。

### TEXT-001 多行 / grapheme / Windows IME 矩阵

TEXT-001 的自动 gate 必须在同一轮先增量构建受影响 target，再直接运行下列 executable；不使用 CTest：

```powershell
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_ui_tests.exe `
  --gtest_filter='*TextEdit*:*Grapheme*:*Ime*:*TextInput*'
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_runtime_ui_tests.exe `
  --gtest_filter='*TextInput*:*TextEdit*'
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_platform_glfw_tests.exe `
  --gtest_filter='*TextInputPlacement*:*Imm32*'
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_ui_uia_tests.exe
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_ui_showcase.exe `
  --auto-demo --frames=120 --frame-delay-ms=0
```

矩阵要求覆盖：默认单行回归；LF/CR、soft-wrap、每编辑器 byte/visual-line 容量、固定 visual-row span
耗尽时零发布；二维 pointer hit、滚动边界 wheel 透传、Up/Down preferred-X、Home/End；组合字符/emoji
等 UAX #29 子集边界的移动、选择、删除；IME preedit/commit/cancel、focus loss；caret logical geometry
到 DPI-scaled client pixel 的转换、非 finite/0 高度/贴边 clip 清除与 Headless unsupported。当前自动证据为
`tina_ui_tests` 667/667、`tina_runtime_ui_tests` 130/130、`tina_ui_uia_tests` 12/12；Windows 真机
微软拼音候选窗跟随、提交、取消、失焦仍需人工矩阵，不能由单元或 Xvfb 结果替代。Linux 原生 XIM/Wayland
preedit/candidate placement 是独立后置平台项。

2026 年 8 月的定向复验见 [TextEdit Windows 验证记录](evidence/textedit-windows-2026-08.md)。

## 测试 target 拓扑

| Executable | 主要范围 | 可用条件 |
| --- | --- | --- |
| `tina_tests` | Core、Platform contract、Task、Runtime、NullRender、Input/Action、header isolation | 基础图 |
| `tina_text_tests` | BitmapFont/Atlas 所有权、Unicode/fallback/kerning、布局与 scratch/容量、header isolation | 基础图，无 FreeType 依赖 |
| `tina_serialization_tests` | Codec/JSON envelope、边界/重复字段/异常、TypeRegistry、ObjectId 图与 SaveStore 字节往返、header isolation | 基础图 |
| `tina_math_tests` | 向量、四元数、矩阵、几何查询、退化输入、列主序与深度、头文件隔离、四个历史数值回归及批量尾部、原地写回、重叠拒绝、矩阵精度与剔除边界 | 基础图 |
| `tina_save_tests` | `SaveStore` 槽位读写/备份晋升/revision 递增、损坏回退与 repair、gameId 隔离、owner-thread 与单事务闭锁、async 句柄一次性语义；`SaveMigrationPipeline` 确定性单边图、缺失路径与越界步骤、payload 上限、抛异常步骤收敛 | 基础图 |
| `tina_editor_tests` | Editor authoring document/tab/undo、Marquee、Transform gizmo、Viewport grid/navigation，以及 3D 单击拾取的 ray 构造、最近命中决胜、偏移包围球与退化输入 fail-closed（`EditorViewportPickTest`） | `TINA_BUILD_EDITOR=ON`（顶层默认 ON）|
| `tina_editor_app_tests` | Editor 桌面 app 层：composite image resolver、source-import ingress/selection/service/launch options、Linux file dialog | `TINA_BUILD_EDITOR=ON` + `TINA_BUILD_PLATFORM_GLFW=ON` + `TINA_BUILD_RENDER_BGFX=ON` |
| `tina_gameplay_tests` | Gameplay 模块：Action authoring/runner、Easing、Scheduler、Signal，以及每个公开头一个 TU 的 header isolation | 基础图 |
| `tina_animation3d_tests` | Skeleton3D、ClipSampler3D、PoseBlend3D、AnimationGraph3D、IkSolver3D | 基础图 |
| `tina_platform_android_tests` | Android backend 纯契约断言（无窗口/GPU/JNI）：输入桥、IME preedit 状态机、touch/key 计数；可交叉编译后 push 到设备直接运行 | `ANDROID`（交叉编译；宿主无 preset）|
| `tina_bench_tests` | `tina_bench` 的 UI 工作负载和 SIMD 报告契约 | `TINA_BUILD_BENCHMARKS=ON` 或 `TINA_BUILD_EXAMPLES=ON` |
| `tina_ui_tests` | UI tree/layout/hit/route/paint/semantics、Widget、文本/Glyph | 基础图 |
| `tina_runtime_ui_tests` | Runtime UI owner/capability/route/layout/display handoff | 基础图 |
| `tina_ui_render_integration_tests` | committed UI paint → Render DisplayList | 基础图 |
| `tina_scene_tests` | Entity/Transform/2D/3D component/extraction、CameraFollow2D、ParticleSystem2D、Trail2D | 基础图 |
| `tina_render_scene_tests` | Camera2D/3D、culling、sort/batch、world picking | 基础图 |
| `tina_asset_format_tests` | Cooked/Manifest 与 typed payload schema | 基础图 |
| `tina_asset_tests` | Catalog、AssetSystem、Handle/Lease、Cooker、upload/retirement | 基础图 |
| `tina_navigation2d_tests` | Grid 坐标/cost/blocker/revision、确定性 A*、路径平滑/跟随/Agent、共享 Flow field、工作区分配失败/移动与 TileMap 转换 | 基础图 |
| `tina_navigation3d_tests` | 体素索引布局三轴独立、可站立性（净空+支撑）、无隐式地板、agent profile 边界、blocker 引用计数/stale id、台阶与坠落上限、对角全高净空、分配失败注入与稳态零分配 | 基础图 |
| `tina_localization_tests` | 单 locale 表的 key 解析、缺失翻译与未知 key 分开、容量与非法数据 fail closed | 基础图 |
| `tina_audio_tests` | AudioEngine、voice、bus、command、completion，单声道与交错立体声 PCM 的增益、声像及批量尾部 | 基础图 |
| `tina_network_tests` | 数值地址解析、UDP、readiness poller、TCP 连接与 listener、HTTP/1.1、WebSocket 帧与握手原语、DNS。全部在 loopback，使用 ephemeral 端口故可并行 | 基础图 |
| `tina_platform_glfw_tests` | GLFW adapter 与 WindowSurface | `TINA_BUILD_PLATFORM_GLFW=ON` |
| `tina_render_bgfx_tests` | bgfx lifecycle、2D/3D/UI geometry/resource | `TINA_BUILD_RENDER_BGFX=ON` |
| `tina_ui_freetype_tests` | FreeType 字体加载、整形、回退、栅格化，以及多行 TextEdit 反向选中组合字符后移至中文行的高亮清除与光标定位 | `TINA_BUILD_UI_FREETYPE=ON`，缺少对应字体时相关用例跳过 |
| `tina_ui_uia_tests` | Windows UIA property/fragment、control pattern、action 与 provider lifecycle | `TINA_BUILD_UI_UIA=ON` (Windows) |
| `tina_physics2d_tests` | Box2D lifecycle/contact/query/deferred command/grid bridge | `TINA_BUILD_PHYSICS2D=ON` |
| `tina_audio_miniaudio_tests` | miniaudio null-device、decode/mix adapter | `TINA_BUILD_AUDIO_MINIAUDIO=ON` |
| `tina_network_tls_tests` | TLS 配置拒绝、平台信任库读取，以及对 in-process mbedTLS 服务端的**真实握手**：可信证书连通、主机名不匹配与无关签发者均拒绝、应用数据往返、`close_notify`、HTTP over TLS、WebSocket over TLS | `TINA_BUILD_NETWORK_TLS=ON` |

## 乘加色、手绘字体与结构化序列化

当前契约见 [ADR 0066](adr/0066-sprite-color-bitmap-text-and-serialization.md)、
[Bitmap fonts](bitmap-fonts.md) 与 [Serialization](serialization.md)。新增或迁移的测试源码分布：

- `tina_tests`：ColorTransform 的 signed/HDR/add-alpha、有限性；Core JSON 拒绝重复 key，线性成员枚举的所有权。
- `tina_text_tests`：独立字体与布局；`tina_scene_tests`：BitmapText2D quad/UV、page pin、等距锚点 depth、事务失败；
  `tina_asset_format_tests` / `tina_asset_tests`：Font wire、required page、PNG/source cook、排序 remap、预算与 malformed。
- `tina_ui_tests` / `tina_render_bgfx_tests`：BitmapCoverage/BitmapColor nearest、UI 行框与 scalar caret、DPI 不重烤、
  bitmap tint 与 Emoji opacity 区分；Sprite 顶点 RGBA 浮点乘加，不增加 batch key。
- `tina_serialization_tests`：DTO 与全宽整数、UTF-8、archive 深度/节点/字节预算、stable type ID、
  virtual-base factory、未知类型/错误 factory、detached 对象图与 SaveStore 字节往返。
- 按当前 wire 契约构建 fixture。World2D v9 的 entity record 为 512 bytes，Fx2D v3 的 payload 为 268 bytes，Shader payload 为 v5。

这些是测试覆盖入口，不是运行通过记录。当前实施按 compile-only 收口；未授权时不运行 GoogleTest、
Editor 或 sample。像素正确性、实际导入和交互仍需单独运行验收。

## 基础 Windows 门禁

```powershell
cmake --preset windows-msvc-vnext
cmake --build --preset windows-vnext-debug `
  --target tina_tests tina_math_tests tina_save_tests tina_ui_tests tina_runtime_ui_tests tina_ui_render_integration_tests `
           tina_scene_tests tina_render_scene_tests tina_asset_format_tests tina_asset_tests `
           tina_navigation2d_tests tina_navigation3d_tests tina_localization_tests `
           tina_audio_tests tina_network_tests tina_sample_network tina_sample_null --parallel 2 -- /nr:false

out\build\windows-msvc-vnext\bin\Debug\tina_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_math_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_save_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_ui_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_runtime_ui_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_ui_render_integration_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_scene_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_render_scene_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_asset_format_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_asset_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_navigation2d_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_navigation3d_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_localization_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_audio_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_network_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_sample_network.exe --frames=300
out\build\windows-msvc-vnext\bin\Debug\tina_sample_null.exe --frames=300
```

TLS 是独立 feature，需要单独一棵树：

```powershell
cmake --preset windows-msvc-vnext-network-tls
cmake --build --preset windows-vnext-network-tls-debug --target tina_network_tls_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-network-tls\bin\Debug\tina_network_tls_tests.exe --gtest_color=yes
```

测试数量随功能增长，不作为永久契约；本轮必须直接运行对应 GoogleTest executable，并以最终 gate
JSON 与退出码记录结果。

## Material v3 与内建 GPU 后处理集成（2026-09-08）

Windows/MSVC Debug 复用 `out/build/windows-msvc-vnext-bgfx`，build preset 为
`windows-vnext-bgfx-debug`，`--parallel 2 -- /nr:false`。六个下表测试 target，以及
`tina_sample_3d`、`tina_sample_3d_custom_shader`、`tina_editor_desktop` 集中编译退出码均为 0；
Shader 的 DXBC/GLSL/SPIR-V 编译包含新的线性离屏输出与 MASK depth 入口。

| 直接 GoogleTest executable | 实际结果 |
| --- | --- |
| `tina_tests` | 全量 666 项首次 665 通过；新蒙皮阴影夹具漏传 surface aspect ratio，失败于相机校验。仅修正夹具后增量重建，`RenderPassSchedulerTest.*:NullRenderDevicePostProcessTest.*` 复测 26/26 通过（exit 0），未重复运行无关 Runtime 测试 |
| `tina_render_scene_tests` | 96/96，exit 0 |
| `tina_render_bgfx_tests` | 143/143，exit 0 |
| `tina_asset_tests` | 410/410，exit 0 |
| `tina_asset_format_tests` | 150/150，exit 0 |
| `tina_scene_tests` | 193/193，exit 0 |

新增回归覆盖纯数字 texture ID 与 MASK cutoff 的解析歧义、非法参数、typed dependency 的准确拒绝层、
Bloom extent/mip、attachment sample/extent、深度效果 camera/sampling、跨 key 同 mip alias、离屏
scene 资源，以及 schedule overflow 不消费 frame index/surface/statistics。全部 executable 无 skip。
`git diff --check` 通过；本轮未运行 CTest、Editor、sample、smoke 或 GPU 视觉 gate。bgfx 单元测试
主要验证资源/数学/工厂契约，不构成 HDR/Bloom/MASK 阴影画面或真实 Editor 导入验收。

资源核验：常驻 buildTree 从 4,274,727,217 B 增至 5,290,416,278 B，保留增量对象、shader 与产品产物，
未执行 clean 或删除。process：本轮构建/测试后台 job 均结束，cmake/MSBuild/cl/link/mspdbsrv/shaderc/
ninja/TinaEditor/tina_* 残留进程为 0。临时 buildTree/helper/watchdog/container/volume/image/cache 均未创建，
无对应目录需要回收；未检查或修改其他任务已有的容器/缓存。agent：仅当前主 agent，无子 agent。

## 3D-SKIN-001 与 RENDER-002-TRANSPARENT（均已 Done）

两项的逐条 gate 明细、当时的测试计数与历史 schema 15 字段值只保留在 git history。当前由 product-3d
evidence schema 16 与常规 3D product gate 保护，仍需成立的契约为：

- **Skin**：`SkinnedMeshRenderer3D` 与 `MeshRenderer3D` 互斥；`Animator3D` CPU pose 无分配且失败原子；
  palette 为 packet-local 深拷贝；CUBICSPLINE、skin 外 animation target 与 malformed 一律 fail closed。
- **Transparent**：Material v3 与 Cooker 接受显式 `Opaque`/`Blend`/`Mask`，未知 alpha mode fail closed，
  不从 baseColor alpha 或纹理内容猜测 pass；Blend static/skinned 进入统一 back-to-front 全序，等距按
  stable Entity identity → kind → item index 决胜；透明 draw 容量独立固定且事务提交，超限不发半帧。
  Mask 留在 depth-writing 分区，主绘制与三类 static/skinned 阴影共用 cutoff；历史 schema 16 的 A/B
  证据不代表新增 Mask/emissive/HDR 已通过视觉验收。
- **Pass 顺序**（两项共同依赖）：CSM×4 → Spot×1 → Point×6 → Opaque3D → Transparent3D → Sprite2D → UI。
  Transparent3D 使用 straight-alpha、depth test less、不写 depth；不投 shadow 但仍接收 lighting/shadow/PBR/IBL。
- **schema 16 当前字段**：total/static/skinned mesh=`3/2/1`、Material=`4`。`--skin-animation=on|off` 与
  `--transparency=on|off` 的 A/B 要求同模式 fingerprint 稳定、跨模式不同且 RGB L1 达标。

命令见下方 `RunProduct3dGate.ps1` 一节；A/B 差分产生的临时 raw capture 必须在 `finally` 中回收。
## Tracy Profile 定向门禁

Trace backend 只在专用 Profile tree 验证，不改写常驻 Null tree，也不在功能 worktree 重建依赖：

```powershell
cmake --preset windows-msvc-vnext-profile-tracy
cmake --build --preset windows-vnext-profile-tracy-debug `
  --target tina_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-profile-tracy\bin\Debug\tina_tests.exe `
  --gtest_filter="TraceCompileTest.*:GameStatePolicyDispatchTest.*" --gtest_color=yes
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 `
  -BuildDirectory out\build\windows-msvc-vnext-profile-tracy -Configuration Debug
```

Tracy 图必须编译并运行 nested zone，同时保留 Runtime State dispatch consumer；relocated GameSDK consumer
必须从安装头编译、链接 Tracy 静态闭包并正常退出。随后在既有 `windows-msvc-vnext` tree 增量构建
`tina_tests` 并运行 `TraceCompileTest.*`，复证 None 不求值/不构造/不调用契约。正式 benchmark 继续使用
None，不能用 Profile capture 充当稳定回归 baseline。

## 安装 SDK consumer 门禁

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 `
  -BuildDirectory out\build\windows-msvc-vnext -Configuration Debug
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 -Consumer PlatformGlfw -Configuration Debug
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 -Consumer AudioMiniaudio -Configuration Debug
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 -Consumer Desktop -Configuration Debug
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 `
  -BuildDirectory out\build\windows-msvc-vnext-bgfx-ui-freetype `
  -Consumer Desktop -Configuration Debug
```

```bash
export VCPKG_ROOT=/opt/vcpkg
tools/linux/run-sdk-consumer-gate.sh
tools/linux/run-sdk-platform-glfw-consumer-gate.sh
tools/linux/run-sdk-desktop-bootstrap-consumer-gate.sh
tools/linux/run-sdk-audio-miniaudio-consumer-gate.sh
```

Windows Docker 入口为：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunLinuxDockerGate.ps1 -Gate sdk-consumer
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunLinuxDockerGate.ps1 -Gate sdk-platform-glfw-consumer
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunLinuxDockerGate.ps1 -Gate sdk-desktop-bootstrap-consumer
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunLinuxDockerGate.ps1 -Gate sdk-audio-miniaudio-consumer
```

这些脚本在 `cmake --install` 之前构建 `tina_sdk_install_artifacts`，由 package 收集实际安装的
GameSDK、私有第三方 archive 和 host tools。已完成统一构建时用 `-SkipEngineBuild` 复用该结果，
不重新编译同一引擎。不要在门禁脚本中复制 Runtime 源码分组清单。

反向的边界同样重要：**编辑器根本不是安装候选**。`cmake/TinaGameSdkPackage.cmake` 已不含 `tina_editor`、
`Editor` component 与 `include/tina/editor`（ADR 0041），所以它既不进 `Tina_GAME_SDK_TARGETS`、也不进
`tina_sdk_install_artifacts`。判断一个 target 是否该出现在 install 清单，看它有没有 `install(TARGETS ...)`
规则，不要看它是否恰好存在于当前 build tree —— 后者只反映别的构建留下了什么。

成功条件是：版本化 package 和声明的 `Tina_GAME_SDK_TARGETS` 全部可发现；实际安装头通过第三方
include/type token 扫描；所有 Tina imported target 的 include 都来自安装 prefix 而非源码树；外部
`tina_sdk_consumer` 只链接 `Tina::GameSDK`，并从 relocated installed headers 编译；consumer 还会
编译并链接 Runtime phase facade 的 stylesheet `BackgroundColor` transition setter/getter，覆盖对应公开
UI/Runtime 符号，而不只依赖仓库内 header-isolation。
`PrimaryWindowUIRootBuilder` 的 StyleClass/ColorToken 注册、token-backed stylesheet 安装与 root 创建调用，
以及 `PrimaryWindowUITreeUpdater` 的运行期 ColorToken getter/setter，
运行一帧后输出 `{"status":"ok","consumer":"installed-tina-sdk"}`。consumer 在返回成功前显式刷新
stdout，写入或刷新失败时输出诊断并以非零状态退出。验收同时检查退出码和捕获的 JSON。Headless consumer 不具备 primary
window UI，样式 facade 的运行期 phase/sticky-error 行为由 `tina_runtime_ui_tests` 覆盖。所有消费者
都只链接 `Tina::GameSDK`，验证它是唯一第一方 STATIC IMPORTED target，旧模块 targets 不存在。
PlatformGlfw consumer 创建隐藏窗口、读取 metrics、poll 一帧；Desktop consumer 要求 `Desktop` 能力并
隐藏窗口运行一帧；AudioMiniaudio consumer 验证内置 codec capability、null backend callback 与
shutdown、真实 Vorbis/Opus fixture，并输出 `{"status":"ok","consumer":"installed-tina-audio-miniaudio"}`。完整包必须解析全部
已编入能力的私有第三方闭包，不再按请求的 component 懒加载独立模块；Null 包仍不得依赖未启用的
GLFW/bgfx。未知能力、未编入能力和旧 `DesktopBootstrap` component 必须 fail closed。
`tina_sdk_archive_probe` 只调用 `Core::buildInfo()`，核对 package build-id 并测量未引用代码剔除效果。
每个门禁必须将安装树从
staging prefix 物理移动到 relocated prefix，证明原 prefix 已消失、package CMake 文件不泄漏原
prefix/build/source 路径，并仅从新位置 configure/link/run。该 moved-prefix 门禁仍不替代跨发行版
artifact transfer 或正式 ABI 兼容性验证。

跨发行版 gate 只在 release/ABI candidate 阶段按需运行，不进入日常回归矩阵：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkCrossDistroGate.ps1 `
  -OutJson artifacts\gates\sdk-001-linux-cross-distro-consumer.json
```

**0.1.0 起，该异编译器场景是 artifact transfer + ABI 拒绝门禁，不再是跨 GCC 链接成功门禁。**
Ubuntu 24.04/GCC 13 producer 产出 archive、metadata 和 SHA256；Debian 13/GCC 14 consumer 只读挂载
artifact，解包到新 prefix，执行 hash/header/path 扫描，再要求 configure 明确报 producer tuple 不匹配。
该 consumer 不 build、不 run。跨发行版成功链接需要相同工具链 tuple 的独立证据，不能由旧 GCC 13→14
记录推出。当前边界见 [ADR 0055](adr/0055-single-runtime-archive.md)，历史理由保留在 ADR 0024。

Windows tip moved-prefix 再证（GameSDK / PlatformGlfw / DesktopBootstrap / AudioMiniaudio）见
[sdk-001-windows-consumer-evidence.md](evidence/sdk-001-windows-consumer-evidence.md)。
Linux tip Docker + 跨发行版 tip 见 [docker-tip-evidence-20260803.md](evidence/docker-tip-evidence-20260803.md)。

## SIMD 固定负载

`tina_bench` 的 `--workload=simd_math_v1` 覆盖 7、64、257、4096 个元素的点变换、向量插值、矩阵调色板、
相机球剔除与 AABB 剔除。`--workload=simd_pcm_v1` 覆盖对齐和偏移输入、不同位置的非有限值、短调用
分派和交错立体声混音。报告的 `fingerprint` 中有目标架构与所选后端，每项记录元素数及耗时。

做性能对照时，固定机器、编译器、Release 配置、`--seed`、`--warmup` 与 `--samples`，分别比较
`TINA_ENABLE_CPU_SIMD=OFF` 和默认构建。在 x86_64 上可再用 `TINA_ENABLE_AVX2=OFF` 单独观察 SSE2。
PCM 会按可用后端增减测量项，应对齐 `cases` 内的操作、长度、偏移和无效值位置逐项比较。
结果的 `conclusion` 为 `provisional`。编译、功能回归和性能测量分别记录。

## UI performance quick run

`tina_bench` 的 UI workload 使用真实 `UIContext`、committed snapshots、pointer route、虚拟集合、
packet-local image resolve/pin 与 backend-neutral DisplayList。共享开发机只记录
`conclusion=provisional`；checksum、固定工作量、容量、资源归零和 warmup 后 UI PMR allocation delta
属于确定性不变量。

```powershell
cmake --build --preset windows-vnext-bgfx-debug --target tina_bench tina_bench_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench_tests.exe
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_static_commit_v1 --warmup=60 --samples=600 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_paint_dirty_v1 --warmup=60 --samples=600 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_route_v1 --warmup=60 --samples=600 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_virtual_collection_v1 --warmup=60 --samples=600 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_image_nineslice_v1 --warmup=60 --samples=600 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_component_build_v1 --warmup=10 --samples=100 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_style_state_v1 --warmup=60 --samples=600 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_v1 --warmup=30 --samples=120 --seed=0
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_v1 --warmup=30 --samples=120 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_v1 --warmup=30 --samples=120 --seed=2
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_timeline_v1 --warmup=30 --samples=120 --seed=0
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_timeline_v1 --warmup=30 --samples=120 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_timeline_v1 --warmup=30 --samples=120 --seed=2
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_layout_v1 --warmup=30 --samples=120 --seed=0
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_layout_v1 --warmup=30 --samples=120 --seed=1
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe --workload=ui_motion_layout_v1 --warmup=30 --samples=120 --seed=2
py -3 tools\bench\run_benchmark_gate.py --processes 5 `
  out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_bench.exe -- `
  --workload=ui_static_commit_v1 --warmup=60 --samples=600 --seed=1
py -3 -m unittest tools/bench/test_run_benchmark_gate.py -v
```

multi-process runner 顺序启动独立进程，要求所有子结果的 workload/fingerprint/checksum 完全一致，
并输出 run-level p99 median/MAD。上面的 Debug quick run 必须仍为 `conclusion=provisional`。
`--hard-gate` 仅接受 Release、正式采样规模、至少5个候选进程，以及匹配且 `approved` 的
`tina_bench_machine_profile` / `tina_bench_baseline` schema v1；候选噪声超过受审 relative MAD
阈值时直接拒绝。仓库当前没有受审 profile/baseline，所以不能在项目门禁中传 `--hard-gate`。

图片 workload 每个 measured build 固定为 256 Image + 232 Icon + 512 full NineSlice，必须得到
`Q=5096/U=64/B=1000`、64 次 resolver hit、5032 次 cache dedupe、64 次 pin acquire/release、零
missing/not-ready/extent mismatch、零 resource-intern dedupe、pin/resource 最终归零、稳定非零
DisplayList checksum 与 `allocation.delta=0`。

`ui_component_build_v1` 每个 sample 通过 `UIElementBuildTransaction` 创建 256 个四节点 Component：ScrollView
root（Scroll + 2 Canvas commands）、RangeInput + Activate + Toggle、TextEdit、Dropdown（Activate + Select）。
每事务固定预留 4 nodes、11 text bytes、2 Canvas commands，以及 Activate=2、Toggle/Range/TextInput/Scroll/
Selection=1；JSON 必须报告各池 requested=reserved=published、capacity failure/outstanding=0、稳定非零 tree
checksum、warmup 后 UI PMR allocation delta=0 与 clean commit rebuild=0。

`ui_style_state_v1` 固定 4096 nodes、64 classes、64 ColorToken capacity、256 rules 与每个 styled node 4 个
class link；当前 workload 不注册 token，JSON 必须报告 `registered_tokens=0`、token high-water=0。每个 sample
只切换一个 retained `Disabled` state，必须得到 inspected/resolved nodes=1、candidate rules=16、layout/hit=0、
clean commit style/rebuild=0、bucket/class-link high-water 稳定、非零 style/DisplayList checksum 与
warmup 后 UI PMR allocation delta=0。

`ui_motion_timeline_v1` 与 `ui_motion_layout_v1` 都固定创建 256 个 definition、1024 条 track、4096 个
keyframe，seed 0/1/2 只播放前 0/16/256 个 active timeline。两者都必须证明 full definition high-water
为 `256/1024/4096`、active-index high-water 为 `0/16/256`，且 warmup 后 UI PMR allocation delta 为 0。
paint-only workload 的 active sample 只重建 Paint，Layout/Hit rebuild 均为 0；layout workload 的 active
sample 则要求 sampled layout tracks 等于 sampled tracks，并且每个 measured iteration 恰好各一次
Layout、Hit、Paint publication、failure=0。active=0 时两类 workload 都不得重建任何 snapshot。

运行期 ColorToken 最小回归必须直接运行 `tina_ui_tests` 的
`UIStyleContextTests.RuntimeColorToken*` 与 `tina_runtime_ui_tests` 的
`PrimaryWindowUICapabilityTest.*StyleColorToken*`。前者验证只为 winning-token 依赖发布 Paint dirty、
Layout/Hit/Semantics 保持 clean、local override 排除、no-op
四个 counter 归零、owner-thread、dirty queue 容量失败原子性，以及失败时检查统计仍保留；后者验证
phase-scoped Runtime getter/setter、跨线程/过期 phase 拒绝与 sticky error。确定性断言按以下口径读取
`UIContextStatistics`：inspected=全部 live node，resolved=第一遍实际 resolver 的节点，affected=winning
token 等于目标 token 的节点，candidate=第一遍 matcher 检查数。当前 `ui_style_state_v1` 不注册 token，不能
替代这组运行期 reverse-dependency 更新测试；公开头变化还需继续通过 header-isolation 与安装 SDK consumer gate。

正式采样规模、fingerprint 与固定机规则见[性能与内存](performance-memory.md)和
[ADR 0018](adr/0018-benchmark-protocol.md)。

## UI showcase 门禁

完整控件、中文与主题视觉验收使用 bgfx + FreeType 图：

```powershell
cmake --preset windows-msvc-vnext-bgfx-ui-freetype
cmake --build --preset windows-vnext-bgfx-ui-freetype-debug `
  --target tina_sample_ui_showcase tina_ui_tests tina_runtime_ui_tests `
           tina_ui_render_integration_tests tina_ui_freetype_tests --parallel 2 -- /nr:false

out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_sample_ui_showcase.exe `
  --frames=150 --frame-delay-ms=0 --theme=dark --density=compact --auto-demo
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_sample_ui_showcase.exe `
  --frames=150 --frame-delay-ms=0 --theme=light --density=comfortable --auto-demo
```

两个自动 smoke 均须 exit 0，并输出 `controls=24`、`imageProducts=5`、`componentProfiles=3`、
`workbenchBands=5`、`desktopWorkbench=true`、`asymmetricCornerProducts=3`、`themeSwitches=2`、
`densitySwitchRequests=2`、`densityRebuilds=2`、`sliderChanges>0`、
`progressValue=84`、`dropdownSelection=1`、`listSelectionKey=1007`、`treeSelectionKey=4`、
`treeExpansionChanges=2`、`scrollOffset=80`、`componentScrollOffset=240`、`dialogOpen=false`、
`stylesheetInstalled=true`、`styleTokenUpdates>=3`、`motionBegins>=12`（auto-demo：2 次主题切换 x 6 panels）、
`stateEnters=3`、`stateExits=3`、`uiRootsCreated=3`、`uiRootsReleased=3`，最终主题与 density 分别回到
`initialTheme`/`initialDensity`。图片产品证据还必须满足
`imageAtlasUploaded=true`、`imageAtlasReleased=true`、`imageResolverCalls=imageResolverHits>0`、
`imageResolverUnavailable=0`、`maxImageQuads>=12`、`maxImageBatches>=3`、`maxUniqueImageResources=1`、
`imageLinear=true`、`imageNearest=true` 与非零 `paintOrderChecksum`；退出阶段还须有
`imageAtlasInvalidated=true`。`--auto-demo` 与显式 `--frames` 同用时至少 120 帧。

TMD-08 Desktop Shell 的 100%/150% 真实 DPI 视觉门禁使用专用入口，不能用 `--width/--height` 尺寸矩阵
替代 OS scale：

```powershell
# 100%：构建一次
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunTmd08DesktopShellVisualGate.ps1 `
  -ExpectedScalePercent 100 `
  -OutJson artifacts\gates\tmd-08-desktop-shell-100pct.json

# 150%：复用相同 EXE，并核验 EXE hash 与 logical geometry
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunTmd08DesktopShellVisualGate.ps1 `
  -ExpectedScalePercent 150 -SkipBuild `
  -PeerReportPath artifacts\gates\tmd-08-desktop-shell-100pct.json `
  -OutJson artifacts\gates\tmd-08-desktop-shell-150pct.json
```

脚本在 build/launch 前严格核对主显示器实际 scale；每轮执行 Dark/Light × Compact/Comfortable ×
960/1280/1600 logical width 共 12 个 case，验证非空稳定截图、sample 生命周期与 workflow、
logical/framebuffer/contentScale、committed pane geometry、icon atlas、关键区域内容和 theme/density raster 差分。
门禁只接受 FreeType 产品 preset，并记录真实字体路径/哈希，placeholder 不得计为 typography 证据；
`-PeerReportPath` 要求两轮 EXE 与字体 SHA-256 相同，并比较全部 logical geometry。报告属于同机同 backend DPI
证据，不证明混合 DPI 多显示器或跨 GPU golden。

UI-STYLE-001 产品 Visual（header accent ColorToken Dark/Light ROI 差分，同机同后端，非跨 GPU 金标）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunUiStyleVisualGate.ps1 -SkipBuild
```

脚本分别以 `--theme=dark` / `--theme=light` 捕获 showcase（无 auto-demo），比对设计坐标 header accent
ROI 平均 RGB；`maxChannelDelta` 须 ≥ 默认 12。JSON 写入
`artifacts/screenshots/ui-style/<stamp>/ui-style-visual-gate.json`。有 FreeType 图时可用
`-BuildPreset windows-vnext-bgfx-ui-freetype-debug`。

资源失效与 missing/unavailable 产品 smoke 使用独立模式，不能与 `--auto-demo` 同用：

```powershell
out\build\windows-msvc-vnext-bgfx-ui-freetype\bin\Debug\tina_sample_ui_showcase.exe `
  --frames=30 --frame-delay-ms=0 --image-lifecycle-demo
```

该模式第 10 帧销毁 atlas，第 20 帧释放 root-scoped resolver registration；必须 exit 0，并输出
`imageAtlasInvalidated=true`、`imageResolverCalls=19`、`imageResolverHits=9`、
`imageResolverUnavailable=10`、`imageResolverUnbound=true`、`imageFrames=9`、
`imageFreeFrames=21`、`maxImageQuads=12`、`imageFrameBorrowsAtRelease=0` 及非零
`paintOrderChecksum`。这证明 unavailable
阶段连续 skip、missing resolver 阶段不再调用 resolver，且非图片 UI 仍持续提交。

Image 产品的 Dark/Light content-scale-like 尺寸矩阵复用通用窗口捕获器：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunUiImageSizeMatrix.ps1 -SkipBuild
```

脚本运行 1280×980、1600×1225、1920×1470 三种 logical client footprint × Dark/Light 共 6 个
case。每个 case 必须有连续两张相同 SHA-256 的非空 PNG，sample JSON 必须保持 4 个 image product、
每帧 resolver hit、12 个 ImageQuad、4 个 image batch、单资源去重、Linear/Nearest、atlas 失效释放、
pin 归零、非零 checksum；当前 Windows GLFW 路径要求
`framebuffer≈logical×contentScale`，不再把原生像素 window extent 直接发布为 logical extent。汇总写入
`artifacts/gates/ui-image-size-matrix-<stamp>.json`；这只是 content-scale-like client footprint，
不冒充 OS Settings 100/150/200% 真 DPI、多显示器混 DPI 或跨 GPU 金标。

Visual/interaction 验收另跑不带 `--auto-demo` 的窗口：确认 Dark/Light 切换后既有控件同步换肤，
Primary/Destructive/Disabled Button 层次清楚，pointer press 会压低阴影并切换圆角 border ring 颜色，Tab focus 可辨，
Slider 与 ProgressBar 联动，Dropdown、List、Tree、Scroll 可操作，TextEdit 中文可读且左右 padding 与
pointer caret 一致。普通
`windows-msvc-vnext-bgfx` 图未启用 FreeType，placeholder text 不能计为字体或 CJK 视觉通过。

## Windows UIA 产品门禁

`RunUi002UiaGate.ps1` 使用 Windows UI Automation client API 从独立进程连接真实
`tina_sample_ui_showcase` HWND，验证外部发现、Tina Framework、唯一 RuntimeId/AutomationId、fragment
父链与 Invoke/Toggle/RangeValue/Value/Focus action；Invoke 后先验证动态 Name republish，再执行其余会改变
状态文案的 action。脚本正常发送 `WM_CLOSE`，让 EngineHost/UI owner 按产品路径退出。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunUi002UiaGate.ps1
```

该 gate 不替代 Narrator/Inspect 人工金标，也不证明 Linux AT-SPI。已有 build 可使用
`-SkipConfigure -SkipBuild`，并通过 `-OutJson` 固化结构化证据。tip 自动结果见
[ui-002-uia-evidence-windows.md](evidence/ui-002-uia-evidence-windows.md)；人工步骤见
[ui-002-narrator-inspect-checklist.md](ui-002-narrator-inspect-checklist.md)。

Focus 产品证据以 TextEdit 的 `HasKeyboardFocus`（`SetFocus` 之后）为准；全局
`FocusedElement.AutomationId` 仅作诊断，部分主机在节点已聚焦时仍返回空 id。

## 改动到门禁映射

| 改动范围 | 最小测试 | 追加 smoke/平台 |
| --- | --- | --- |
| Core/Result/Time/Memory | `tina_tests` | Null 300帧；Linux sanitizer |
| Platform/Input/WindowSurface | `tina_tests`、`tina_platform_glfw_tests` | `tina_sample_platform`，X11/Wayland |
| Task/关闭顺序 | `tina_tests` | Null/Desktop 300帧，失败注入 |
| Runtime phase/state | `tina_tests`、`tina_runtime_ui_tests` | Null、2D、3D products |
| UI/Widget/Text | `tina_ui_tests`、`tina_runtime_ui_tests`、bridge | FreeType、UI showcase、product-2d、截图 |
| Windows UIA/accessibility action | `tina_ui_tests`、`tina_ui_uia_tests`、`tina_runtime_ui_tests` | `RunUi002UiaGate.ps1` + Narrator/Inspect 人工金标 |
| RenderScene/Scene/2D-FX | `tina_render_scene_tests`、`tina_scene_tests` | extraction samples、2D/3D products |
| bgfx backend | `tina_render_bgfx_tests` | Desktop/2D/3D GPU samples + Visual |
| Asset format/Cooker | `tina_asset_format_tests`、`tina_asset_tests` | `assetc`→validate→sample、3D product |
| Shader payload / `ShaderBindingRegistry` / Sprite2D 自定义 fragment | `tina_asset_format_tests`、`tina_asset_tests`（`ShaderBindingRegistryTests.*`、`AssetGpuShaderTests.*`）、`tina_scene_tests`（`SceneSpriteAssetTest.*`）、`tina_render_bgfx_tests` | 三个 shader sample 全跑（见下方「Sprite2D 自定义 fragment」）|
| TileMap payload/runtime | `tina_asset_format_tests`、`tina_asset_tests`、`tina_physics2d_tests` | `tina_sample_2d`；验证显式 visual/collision/object layer |
| Audio | `tina_audio_tests` | miniaudio tests、product-2d |
| Physics2D | `tina_physics2d_tests`（body、Box/Circle/Capsule/ConvexPolygon、Distance/Revolute/Prismatic、sensor、query、grid bridge） | Release bench、product-2d |
| CMake/preset/dependency | 所有受影响 configure 图 | 最小 executable + product smoke |
| install/export/Game SDK | `RunSdkConsumerGate.ps1`、`run-sdk-consumer-gate.sh`、各 adapter wrapper | 跨发行版 artifact transfer；ABI/兼容策略 |

公共 API 变化还必须编译 header-isolation/consumer 测试，并扫描公开头是否出现第三方 token。

## Shutdown deadline

`RUNTIME-SHUTDOWN-DEADLINE` 的自动门禁归属 `tina_tests`，必须覆盖：

- Disabled/Bounded TaskSystem 拒绝非 finite 或非正 deadline，且非法调用不触发 stop；
- idle、queued drain 和已完成后的重复调用在 deadline 内成功；
- blocked Worker 触发 `TaskErrorCode::WaitTimeout` 后，TaskSystem 仍为 stopping，线程、队列和 owner storage
  未被 join/clear/reset；放行任务后对同一对象重试成功；
- `EngineHost` 将 `EngineConfig::shutdownDeadline` 原样传入 TaskSystem，且该值只预算
  Worker-exit/join 阶段，不被描述为 Audio/Render/整个 Host shutdown 的总耗时上限；
- Host 的 TaskSystem timeout death path 在 `std::terminate()` 前写入 `runtime.lifecycle` Diagnostics，
  并且不继续析构 TaskSystem、Platform、Clock、Diagnostics 等剩余 owner。

```powershell
cmake --build --preset windows-vnext-debug --target tina_tests --parallel 1 -- /nr:false
out\build\windows-msvc-vnext\bin\Debug\tina_tests.exe --gtest_color=yes `
  --gtest_filter="DisabledTaskSystemTest.ShutdownDeadline*:BoundedTaskSystemTest.ShutdownDeadline*:EngineHostCreationTest.PassesConfiguredShutdownDeadlineToTaskSystem:EngineHostShutdownDeadlineDeathTest.*"
out\build\windows-msvc-vnext\bin\Debug\tina_tests.exe --gtest_color=yes
```

仅观察进程终止不够：death test 同时匹配 `ShutdownDeadlineExceeded` Diagnostics 输出，并以析构哨兵证明
超时后没有 Task owner teardown。本轮 shutdown deadline 聚焦门禁和完整 `tina_tests` 均已直接执行通过。

## Crash 与 Editor fatal report

Core 最后故障报告归属 `tina_tests`：

- `CrashHandlerDeathTest` 覆盖显式 fatal reason、`std::terminate`、in-flight `std::exception::what()` 与
  `{"status":"crash"}` 非零退出；
- `CrashHandlerTest` 覆盖 GUI report file、armed marker 与 per-run 截断、重复 install 不自递归，以及
  uninstall 恢复 captured `std::terminate` handler。backtrace 按平台断言：Windows 要求 DbgHelp 解析出调用
  函数，其他平台要求出现 `unavailable on this platform`（两边都断言，段落缺失本身即失败）；
- **Windows fatal 矩阵**（受控 death-test 子进程，各自绕开 `std::terminate`）：access violation 必须报出
  读/写分类与 faulting address、pure virtual call、CRT invalid parameter，以及 cascade 只产生一份报告
  （terminate→abort→SIGABRT 只留第一个 reason，banner 计数为1）。AV 用例发现过一个真实缺陷：
  operation/address 只在 `SetUnhandledExceptionFilter` 分支提取，而 vectored handler 注册在前且 latch
  first-wins，故真实 AV 一直丢失这两个字段；现由两个入口共用同一 `describeExceptionDetail()`；
- `CrashHandler.hpp` 由独立 header-isolation TU 编译，公开面不得泄漏 Windows/DbgHelp/CRT token。

```powershell
cmake --build --preset windows-vnext-debug --target tina_tests --parallel 1 -- /nr:false
out\build\windows-msvc-vnext\bin\Debug\tina_tests.exe --gtest_color=yes `
  --gtest_filter="CrashHandlerDeathTest.*:CrashHandlerTest.*"
```

access violation、purecall 与 invalid parameter 现由受控子进程触发真实故障，但这些仍不等于 stack overflow、
GPU driver fault 或损坏堆下的产品证据 —— 后三者不在自动 gate 范围内，因为报告本身在那些状态下也可能不完整。
`TinaEditor.exe` 的每个进程使用系统临时目录下独立的 `tina_editor_diagnostics_*/crash.txt`。先查错误弹窗或
JSON 的 `diagnosticLog` 字段。进程直接崩溃且没有 JSON 时，按最近创建时间定位目录，再检查日志内容。
正常启动应有 armed marker，崩溃处理器记录 `status=crash`，顶层可表示的 `Core::Error` 记录 `status=fatal`
并保留 origin/context。重定向 stderr 时，应收到 `status=error`、`severity=fatal` 以及同一组结构化来源和上下文。
Windows 启动入口需验证含中文和空格的有效参数完整进入应用参数解析。用受控启动器传入无法严格转换成 UTF-8 的
UTF-16 参数时，应在创建引擎前退出，返回 `2`，并记录 `phase=decode-command-line`、参数下标和 Win32 错误码。
带参数失败时不应弹窗。无参数启动失败时应显示诊断日志路径，路径不可用时应显示固定提示。
统一验收时，可在 Windows 参数缓存分配及应用启动阶段分别注入 `std::bad_alloc`。确认进入对应异常处理时返回 `1`，
可写的输出保留 `OutOfMemory` 与正确阶段，JSON 分配失败时尽力保留纯文本摘要。另注入普通标准异常，确认
`exceptionDetail` 包含原始异常描述。此项只覆盖 C++ 异常处理，系统级崩溃仍由 Core CrashHandler 处理。
传入未知参数时，应返回 `2`，两处日志均应标记 `phase=parse-options`。给 `--report-output` 传入目录时，应返回 `2`
并标记 `phase=resolve-report-output`。报告目标通过启动前检查但最终写入失败时，应返回 `1` 并标记 `phase=write-report`。
在临时项目中使用 `--project-root`，分别把报告目标指向 `Source`、`Catalog` 和 `.tina` 下的探针文件。
另用隔离的配置目录验证 Editor 设置文件的冲突。确认返回 `2`、标记 `phase=resolve-report-output`，并核对已有文件内容未变。
在支持创建符号链接的环境，再验证目录内的链接指向目录外，以及目录外的链接指向受保护文件，两种情况都应拒绝。
用 `--auto-demo` 和单独的 `--rgba-output` 重复上述冲突检查，另验证现有目录和显式场景文件。预期返回 `2`，
日志标记 `phase=resolve-rgba-output`，原文件内容保持不变。两种输出配置为同一路径时，预期返回 `2`，
日志标记 `phase=resolve-report-output`，启动前不会创建任何输出文件。
将报告目标改为项目下独立的 `Diagnostics/session.json` 后，分别用普通模式和 `--profile-ui` 正常退出，
确认两者都能生成成功报告。采样模式另核对 `afterEngineDestroy`。
不传 `--project-root`，用指向测试项目 `Catalog` 中探针文件的 `--report-output` 启动，然后从界面打开该项目。
确认界面显示路径冲突，当前工作区保留。再从最近项目打开，确认冲突只阻止本次操作，最近项目记录仍保留。
验证新建项目和临时项目另存为时，向空测试目录配置一个位于其 `Source` 下的输出路径，确认操作停止且未创建项目目录结构。
让冲突用例正常退出，确认退出码为 `1`，原探针文件没有被报告替换。用独立的 `Diagnostics/session.json` 重试成功路径，并确认报告正常写入。
分别让设置文件单独冲突和两种输出同时冲突，确认设置文件保持原内容。随后从最近项目打开其他安全项目，
反复打开同一项目，确认列表只移动已有记录，计数不增加且不出现空项。
打开一个已保存文档并修改内容，分别尝试保存到 `--report-output` 与 `--rgba-output` 指定的路径。确认两次保存都被拒绝、文档仍为 dirty，
并检查目标文件在 Editor 退出前保持原内容。再将文档保存到独立路径，关闭 Editor 后确认报告写到预留目标。
再把 Scene Subtree Template 导出目标分别设为两种输出路径，确认导出被拒绝且原目标内容未变。
启动时把报告路径设为一个现存外部资源文件，进入 Editor 后通过 `Import Files...` 再选择同一文件，
确认导入在复制或 cook 前被拒绝，源文件内容保持不变，本次退出码为 `1`，且目标文件没有被报告覆盖。
从没有打开项目的 Start Center 重复一次，确认冲突在临时项目创建前拒绝，工作区仍停留在 Start Center。
将报告路径设为一个模板输入文件，再使用 `Paste Template...` 选择该文件，确认模板读取被拒绝、退出码为 `1`，且报告没有覆盖输入文件。
在隔离的 `APPDATA`/`XDG_CONFIG_HOME`/`HOME` 目录启动，再把 `TinaEditor/settings` 选作导入输入，
确认选择被拒绝，关闭 Editor 后设置文件字节保持不变，独立报告路径仍正常生成报告。
使用隔离设置目录，将文档 Save As 和 Scene Subtree Template 导出目标分别指向 `TinaEditor/settings`，
确认两种写入均被拒绝，设置文件字节在整个退出流程中保持不变。
打开测试项目后，将文档 Save As 和 Scene Subtree Template 导出目标分别指向 `Catalog` 与 `.tina` 内的已有探针文件，
确认操作在写入前被拒绝，探针字节和原 Catalog 状态保持不变；保存到 `Source` 下的独立 authoring 文件仍成功。
再将隔离 `APPDATA`/`XDG_CONFIG_HOME`/`HOME` 指向一个测试项目的 `Source` 目录，使 `TinaEditor/settings` 位于 `Source` 内。
分别从启动参数打开该项目和通过项目对话框打开，确认路径冲突在 Catalog 准备或项目切换前被拒绝，已有设置文件字节不变。
复现 Play 动画推进失败时，确认文件与 stderr 均记录 `status=warning`、`severity=recoverable` 和 `phase=play-animation`。恢复成功时编辑器留在
预览，只有恢复本身也失败时才额外记录致命错误。并行启动的两个实例应对应两个文件，第二次启动不得截断第一个文件。
文件不可用时检查 stderr 中的 `status=warning` 和 `reportPath`，Editor 不会另写当前工作目录。

backtrace 段按平台断言：Windows 要求解析出符号名，其他平台要求出现 `unavailable on this platform`。
非 ASCII Windows 路径验收与 Windows fatal SEH 矩阵仍由 `CORE-DIAG-001` 收口；Linux 真机 terminate/abort
artifact 复跑亦由该项跟踪（本轮只在 Windows 验证，Linux 分支按平台条件编写）。

## Editor 试听与资源切换（待统一验收）

1. 分别试听 MemoryPcm 和 EncodedStream，覆盖资产单次播放、AudioPlayer2D 循环、自然结束和播放期间改选其他节点。
   确认 Inspector 自动更新，命令面板和 Inspector 的 Stop 都能结束原声音。无设备构建和设备初始化失败时应禁用 Play。
2. 在试听中切换项目、手动 Refresh、提交导入。先用 dirty Catalog 文档阻止发布，确认原声音仍在播放。
   解除阻塞后观察停止入队、voice 回收、Lease 释放和 Catalog 发布顺序。快速点击 Play、Stop 并切换选择，不应在新项目播放旧请求。
3. 让混音器命令队列暂满，确认等待期间 UI 仍有响应，命令获接收后不重复入队。模拟不可重试的停止错误，确认错误可见且没有逐帧重发。
   在流式循环试听时退出，确认设备解绑、解码线程退出，音频载荷在 voice 退役前有效。
4. 分别让 Browser、固定文档和运行时预览在 Catalog 发布后首次重建失败，确认重试恢复时 Catalog 只发布一次。
   让 Prefab 发布失败，核对场景未被替换、已有文档仍为 dirty、自动保存副本未清除。导航烘焙失败时发布计数不得增加。
5. 用命令行、普通导入与 Stream Audio 导入组成混合项目，再依次执行 Retry、Reimport、临时项目另存、重开项目和重命名后改回原名。
   逐条检查 Source Imports 类型及音频载荷的 storage。拒绝流式输入后再走普通导入应得到 MemoryPcm。
   目标项目加载失败时旧项目 Source 不应收到这批文件，重命名后的路径预检失败时要还原原文件名。

## ASSET-HANDLE-SCENE（A1-A6 与 N16.1-N16.4 全部 Done）

九个切片已收敛为一个契约。逐切片的历史 gate 配方、当时的测试计数与被取代的 schema 4/13/14 字段值
只保留在 git history，不再作为当前预期；下列契约是仍需回归保护的部分：

- Scene/Prefab/FX/TileMap 只保存 weak `AssetHandle`，不持 Lease/payload/GPU owner；
- 全部 Sprite2D/Mesh3D Render item 只保存 packet-local `FrameResourceRef`，packet 固定资源预算320，
  超出返回 `FrameResourceCapacityExceeded`；
- `Sprite2DBindingRegistry` Entry 唯一拥有 resident `AssetLease`/`GpuTextureId`/binding；
  `Mesh3DBindingRegistry` 同时拥有 Mesh Lease/GPU/binding、Material Lease/binding，并按 AssetId 去重
  共享 Texture Lease/GPU，Material 引用计数阻止 live dependency 被退休；
- register 成功才消费 GPU owner；owner-thread、kind/store/state、PMR、ledger 与 backend failure 都保留
  Lease/GPU/Entry 供重试；active frame borrow/pin 阻止 retirement；
- invalid/stale/cross-store/wrong-kind/unbound/缺 resolver 一律 fail closed，分别映射为 Scene
  `UnresolvedSprite`/`UnresolvedMesh` 或 Asset `SpriteBindingNotFound`，TileMap 失败清空输出；
- hidden/off-camera/空集合不解析；Trail 每次非空 extract 解析一次，Particle 按 live item 解析。

门禁归属 `tina_scene_tests`、`tina_asset_tests`、`tina_render_scene_tests`、`tina_render_bgfx_tests`
与 2D/3D product gate。当前字段以 product-2d evidence schema 29 与 product-3d schema 16 为准：2D 的
`spriteBindingTextures=3`、三份 owner/retirement handoff、retirement ledger 全部 Released 且 live=0、
四类 resolver hits 非0；3D 为 3 Mesh / 4 Material / 3 Texture 全部 load/bind/retire。

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_scene_tests tina_asset_tests tina_sample_2d --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_scene_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_asset_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_sample_2d.exe --frames=300 --frame-delay-ms=0
```

## RENDER-001 3D lighting / shadow / tangent / IBL（全部 Done）

`RENDER-001-SCENE-LIGHTS`、`-POINT-LIGHTS`、`-SPOT-LIGHTS`、`-VERTEX-TANGENTS`、`-CSM`、
`-SPOT-SHADOW`、`-POINT-SHADOW`、`-IBL` 与 shadow extent 配置的逐条 gate 明细留在 git history。当前契约：

- **容量与裁剪**：directional ≤4；point/spot 各 ≤8，且 influence sphere 按 active `PerspectiveCamera3D`
  frustum **先裁剪再做容量检查**；超容量第 N+1 盏显式失败。所有灯按稳定 Entity identity 排序后逐帧
  深拷贝为 self-contained RenderScene snapshot。
- **shadow 唯一性**：directional CSM、spot shadow、point shadow 各最多一个 camera-affecting config；
  非法 near/depth/normal bias 与第二个可见 shadow 一律 fail closed。CSM 固定4级联写 2×2 sampled D16
  atlas；point 固定六面按 `+X/-X/+Y/-Y/+Z/-Z`，dominant-axis 选面。
- **extent 配置**：`ShadowMapExtentConfig` 为 startup-only，取值为 `[128,4096]` 内的2次幂，默认
  `1024/1024/512`（directional tile / spot / point face）；`EngineConfig` 在任何 factory 前校验，
  Null/bgfx 直接 factory 同样 fail closed，PCF texel size 只使用当前配置，无固定尺寸兼容分支。
- **顶点格式**：StaticMesh v3 固定 P3N3T4UV2 和 UInt32 三角索引。glTF authored TANGENT 优先，缺 tangent 由私有 MikkTSpace
  生成，缺 NORMAL/UV 显式失败；shader TBN 按 signed model scale 修正 handedness。
- **着色**：Opaque3D 使用 Cook-Torrance GGX direct light + cooked EnvironmentMap split-sum IBL
  （diffuse irradiance、roughness specular LOD、BRDF LUT、intensity、world-Y rotation），并保留
  directional 3×3 PCF。EnvironmentMap v1 固定 RGBA16F cubemap + 完整 specular mip 链 + RG16F BRDF LUT，
  三纹理 create failure 原子回滚。
- **不投 shadow 的 pass**：见上文 Transparent3D 一节。

product-3d schema 16 当前字段：authored/committed/culled=`3/2/1`（point 与 spot 各自），CSM cascade
常量=`4`，spot/point shadow authored/submitted=`1/1`，`--ibl=on` 的上传/bind/clear/retire=`1/1/1/1`
而 `--ibl=off` 为 `1/0/0/1`，两模式 diffuse/specular/mips/BRDF 固定 `2/4/3/4×4`。GPU 实绘由 bgfx
contract 测试与 A/B 视觉差分证明，不能只凭 API 调用计数判定通过。

功能切片收口时先跑对应 AssetFormat/Asset/Null/bgfx/shader filter 与30帧 product smoke，最后才执行完整
TEST-003；不在每个实现步骤重复全量测试。
## World2D serialization

`2D-SERIALIZATION` 的最小门禁只构建 `tina_asset_format_tests` 与 `tina_scene_tests`，然后定向运行：

```powershell
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_asset_format_tests.exe `
  --gtest_filter=World2DSnapshotTests.*
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_scene_tests.exe `
  --gtest_filter=World2DSnapshotSceneTests.*
```

当前 wire 是 schema v9（32-byte header、512-byte entity record）。修改 sprite 区偏移时，同时检查
`tests/asset_format/header_isolation/World2DSnapshotHeader.cpp` 的 `SchemaVersion` static_assert 与
`TypedPayloadMalformedCorpusTests`，因为后者按 `HeaderBytes + EntityBytes` 定位第二条记录。

AssetFormat 用例覆盖全组件/gameplay round-trip、确定性 bytes、旧 schema 拒绝、stable ID/parent 约束、
non-canonical absent component 与 parse failure 保留旧 storage。Scene 用例覆盖 hierarchy+stable-ID 排序、
Handle↔AssetId、capture→parse→instantiate→capture byte equality，以及容量、资源解析和 transform publication
失败时保留既有 World。两个 target 同时编译新公开头的 header-isolation TU。该切片不修改 backend、shader、
sample 或产品接线，因此开发闭环不运行完整 product gate；只有后续把存档接入产品 State 时才增加对应 sample
smoke。

## 2D Editor authoring document

以下命令只在 Editor 大功能或里程碑全部闭环后集中执行一次；日常小切片不构建、不运行 suite，也不新增或
修改 Editor 测试。统一 gate 只使用独立工具模块和仓库已有 suite，不重跑产品、bgfx 或完整 Asset/Scene executable：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug --target tina_editor_tests --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_editor_tests.exe `
  --gtest_filter=EditorPlaySessionTests.*:EditorSceneOperationsTests.*:EditorViewportNavigationTests.*:EditorViewportGridTests.*:EditorTransformGizmoTests.*:EditorMarqueeSelectionTests.*:TileMapGameplaySpawnPlanTests.*:SpriteAnimationAuthoringFileTests.*:TileMapAuthoringFileTests.*:ProjectAssetBrowserTests.*:EditorProjectWorkspaceTests.*:EditorProjectCreationTests.*
```

已有用例覆盖 canonical runtime preview、replace/load/upsert/erase-subtree/gameplay revision、undo/redo 与分支替换、
entry/byte budget 淘汰、非法 schema/parent/容量失败的 current + history 原子性以及公开头隔离。只有 Editor application
大功能接线或文件/cook 集成完整闭环时才扩大到 `TinaEditor.exe` 产品 smoke；Runtime samples 不是 Editor gate，
纯 document 小切片只做静态检查，不运行构建、测试或无关产品门禁。
TileMap suite 另覆盖 root v3 + chunk v1 canonical family、稳定 chunk AssetId、Paint/Erase、空 chunk 删除、layer/object
事务、payload-family load、root+chunk Cooked preview、bounded Undo/Redo 与失败不发布。Gameplay plan suite 覆盖 owning
stable-ID records、hidden object、unknown/duplicate/capacity failure，以及 encoder 完成后单次 World2D publication 和失败时
redo branch 保留。
SpriteAnimation suite 覆盖 clip identity、canonical v1 payload/dependency mapping、frame CRUD/duplicate/reorder/duration、
Once/Loop/PingPong、current-schema Cooked load、正式 Cook Preview、bounded Undo/Redo、容量失败与失败不发布。
File suite 直接比较 SpriteAnimation Cooked artifact 和 TileMap root/chunk artifact family 的 exact bytes、target platform、
artifact/byte count；TileMap 保存必须使用 canonical relative path 并 root-last 发布。
`ProjectAssetBrowserTests` 覆盖 canonical cooked path、完整排序 dependency ownership、Inspector snapshot 稳定性和非法依赖图；
`EditorProjectWorkspaceTests` 覆盖 strict UTF-8 canonical roots、Source/Catalog 隔离、容量和 Windows 大小写关系；
`EditorProjectCreationTests` 覆盖空目录创建/采用、非法 root/name/platform、non-empty root 保持不变，以及失败只回滚
本事务创建目录的行为；实现本身还在删除前核对 physical directory identity，并拒绝 symlink/junction/reparse root。
它们只证明基础 API；EditorApp `New` 的空 Catalog publish/reopen、Project `Open` + live switch 与 source-import 产品流程
仍由下述定向 EditorApp/unit + product smoke 证明，不用纯 document suite 代替。

TinaEditor GPU viewport 大功能完整闭环后只做一次受影响正式 target 的增量验证，不在内部小切片重复构建或测试，
也不重跑全量 UI/产品矩阵。
`--auto-demo` 的最小预算为 70 帧，正式 2D/3D smoke 固定使用 70 帧；Color Picker 阶段会等待
Inspector 自动滚动与目标控件几何一起 committed，再由 RenderDevice 捕获可见画面，并继续保留最终
Hierarchy selection 的确认帧：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_editor_desktop --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\TinaEditor.exe `
  --frames=70 --frame-delay-ms=0 --workspace=2d --auto-demo `
  --rgba-output=artifacts/editor/captures/delete-dialog-2d.rgba `
  --rgba-stage=delete-dialog
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\TinaEditor.exe `
  --frames=70 --frame-delay-ms=0 --workspace=3d --auto-demo `
  --rgba-output=artifacts/editor/captures/delete-dialog-3d.rgba `
  --rgba-stage=delete-dialog
```

布局/Catalog/GPU smoke 除既有 authoring/runtime-preview 字段外，还要检查 `editorLayoutRegions=9`、
`viewportLayoutReady=true`、`inspectorScrollConfigured=true`、`renderExtractions=frames`、
2D `gpuViewportSprites=14`（2 World Sprite + 12 Tile sprites）、3D `gpuViewportMeshes=3`、`gpuViewportReady=true`、
`gpuViewportDocumentRevision=documentRevision`，以及非空 logical rect、位于 `[0,1]` 内的 normalized viewport 和
`uiRootsCreated=1` / `uiRootsReleased=1`。auto-demo test fixture Catalog 还固定检查 entry/load=`14/12`、Texture/Mesh upload=`1/1`、
Sprite/Mesh/Material binding=`1/1/1`、unresolved=`0`。2D 最终应解析 2 个场景 Sprite，TileMap
layer/chunk/cell/artifact/emitted=`2/2/12/3/12`。3D 最终应解析 3 个 Mesh。两个工作区的动画都应有 4 帧，
预览帧索引有效，文档 revision 和 cook bytes 非零。
Project Browser/tabs 还要求 ready=`true/true`、visible assets 非零；自动演示从 4 个 pinned tab 打开一个额外 Animation，
再恢复 pinned Animation 与初始 workspace，固定 `documentTabCount/projectAssetOpenCount/tabOwnedDocumentLoads/tabOwnedDocumentSwaps=5/1/1/2`。
两次文档切换各刷新一次预览绑定，另计源导入和导航发布，即
`previewAssetBindingRefreshes = 2 + sourceImportCatalogReloads + navigationCatalogPublishes`。自动演示实际执行 Animation Next/Mode/Undo/Redo/Cook，
`editorActionsReady=true`；2D 自动路径还要求 gameplay generation/records/bytes 非零、source revision 非零，3D
对应四字段全为零；viewport 使用上一轮 committed
layout，所以首帧不提交 world，窗口尺寸改变后下一帧跟随新 rect。
普通模式的 2D/3D `--frames=1` 应报告 `frames=renderExtractions=gpuViewportLayoutSkips=1`，视口和网格
已就绪，`documentRevision` 非零，`gpuViewportDocumentRevision`、Sprite、Mesh 和 Tile 输出均为零。
只有实际只运行一帧且因缺少布局跳过提取时才校验这组零值。Catalog 阻塞不计入布局跳过次数。
`--frames=2` 和因 `--import-on-start` 延长到多帧的运行仍须满足 `gpuViewportDocumentRevision=documentRevision`。
不带 `--auto-demo` 就是默认人工操作模式。未打开项目时必须报告 `testFixtureCatalog=false` 且 Catalog
entry/load/GPU/resolved 计数全为零。2D 和 3D 空工作区、只导入 PNG 的空项目、引用该 PNG 的正常场景均应报告
`catalogUnresolvedReferences=0`。单独打开缺失 Sprite 的场景仍应计数，同 ID 同类型重复引用只计一次，
类型不匹配的引用独立计数。让 Catalog 的图片 ID 与空动画的占位 ID 相同时，缺失的场景 Sprite 仍须被过滤。
再导入匹配固定文档键的 TileMap 和动画，确认导入后与重开项目时都能解析真实图块和动画帧。
自动交互 smoke 必须消费 2D pan/anchored zoom 与 3D orbit/pan/dolly，且两个 workspace 都至少形成一个 navigation batch。
Translate/Rotate/Scale Gizmo 各 commit 一次，cancel/reject 为零；Rotate/Scale 各自必须是实际 multi-target commit，
`viewportMaximumGizmoTargets >= 2`，不能只依据 selection count。Translate delta、rotation degrees 和 scale factors
都必须有限且 non-identity，完整 TRS 在 canonical document、Scene preview 与结构化结果中一致。

Marquee Replace/Add/Toggle 各 commit 一次且 selection change=`3`，added/removed 非零、maximum selection 至少为 2。
Scene Add/Duplicate/To Root/Reparent/Delete 固定为 `1/1/1/1/2`，自动创建的两个 stable ID 均非零，结束时实体数恢复为该 workspace 的初始 fixture 数（2D auto-demo 17，3D 5）。
指定 `--rgba-output` 时必须同时指定 `--auto-demo`，可选的
`--rgba-stage=workspace|color-picker|delete-dialog` 默认为 `workspace`；单独传 stage 或非法 stage 都拒绝启动。
结果必须满足 `rgbaCaptureAttempted=true`、`rgbaCaptureOk=true`、`rgbaCaptureOutputWritten=true`，尺寸非零且
`rgbaCaptureBytes=width*height*4`，`rgbaOutput` 为实际写入的绝对路径。raw 文件来自 Tina RenderDevice 内部 capture。
像素检查至少拒绝全零/单色帧；workspace 检查工作台主要 band，color-picker 检查 Color Field/preview/RGB slider，
delete-dialog 检查中央 Dialog surface、全屏 scrim、title/body 与 Delete/Cancel action 所在区域。
Play Start/Pause/Step/Resume/Stop 固定为 `1/1/1/1/1`；即使 `--frame-delay-ms=0`，paused Step 仍必须令
`playSimulationSteps` 与 `playMaximumSimulationTick` 非零。最后继续检查 2D/3D workspace round-trip、runtime preview
多次重建、最终 document revision/undo depth 非零且 GPU revision 对齐。

Editor 文件加载/原子保存大功能进入统一 gate 时复用同一增量 build tree，只运行已有 Editor file filter 和带显式
UTF-8 路径的产品 smoke：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_editor_tests tina_editor_desktop --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_editor_tests.exe `
  --gtest_filter=World2DAuthoringFileTests.*:World3DAuthoringFileTests.*:SpriteAnimationAuthoringFileTests.*:TileMapAuthoringFileTests.*:ProjectAssetBrowserTests.*:EditorProjectWorkspaceTests.*:EditorProjectCreationTests.*
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\TinaEditor.exe `
  --frames=70 --frame-delay-ms=0 --workspace=2d --auto-demo `
  --world2d-path=artifacts/editor/smoke/world2d.tworld `
  --world3d-path=artifacts/editor/smoke/world3d.tprefab
```

两个 workspace 分别使用 `--world2d-path` / `--world3d-path`，不保留共享 path 参数。smoke 要检查每个 session 的
path-configured/loaded/dirty/saved-bytes 字段；编辑和 Save active document 后切到另一 workspace 再切回，inactive session
状态必须完全不变。随后对同一双路径运行一次不带 `--auto-demo` 的短 smoke，要求两个已存在文件各自 loaded/clean、
Undo/Redo depth 均为0。未给 active workspace 配置路径时 Save disabled，`authoringSaves=0` 且 active dirty=true。
Windows 人工 Save As 还应分别确认 `.tworld`、`.tprefab`、`.tasset` save-file dialog 与 TileMap folder picker；Cancel 后
path/baseline/dirty/tab/selection 不变。Linux 使用安装了 `zenity` 或仅安装 `kdialog` 的两种环境分别验证 open/save/folder、
Cancel、UTF-8 absolute path 与 helper 回收；其他未支持平台返回 `Unsupported` 后仍可从 TextEdit 路径完成保存。

验证固定文档的保存会话时，在同一次编辑器运行中完成以下操作。

1. 导入含固定 TileMap 和 Animation 的项目资源，在场景标签上通过时间轴新增一帧。确认活动文档指向动画，Undo 恢复 clean，
   Redo 再次标脏，手动刷新和切换项目受阻。切换回场景后，未保存的动画仍应阻止发布。
2. 动画另存到文件，地图修改图块后另存到目录。再导入一张无关 PNG 并刷新，检查两份文档内容、路径、历史和 clean 状态。
   再次修改和 Save 应写入原来的两个目标。未另存的资源随 Catalog 变更重建，地图要比较根与各个 chunk 的内容。
3. 切换到空项目，确认地图为空、动画只有一帧，两者无历史、无旧保存路径，也无占位引用错误。再次切回原项目应加载
   Catalog 的实际内容。若第二份文档加载失败，第一份也应保留原内容和保存会话，重试成功后再一起更新。

Linux Editor 自动门禁必须按顺序执行：

```powershell
# Primary：唯一一次 Linux configure/build/test + 2D/3D smoke，再验证 zenity。
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunLinuxDockerGate.ps1 `
  -Gate gcc13-editor-zenity -OutJson artifacts\gates\2d-editor-linux-zenity.json

# Secondary：只校验 primary 的 source fingerprint / executable SHA-256 并验证 kdialog；
# 不调用 CMake、不重复测试/smoke，成功后自动删除专用 Linux Editor build tree。
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunLinuxDockerGate.ps1 `
  -Gate gcc13-editor-kdialog -OutJson artifacts\gates\2d-editor-linux-kdialog.json
```

两个 helper 镜像互斥安装，`kdialog` 环境中 `zenity` 必须确实不存在，不能靠修改 `PATH` 模拟 fallback。
每个 open/save/folder/cancel case 都检查 probe 的直接子进程 executable/cmdline、UTF-8 absolute result 和
child 已 reaped。primary 成功暂时报告 `resource_build_tree=retained-for-kdialog-reuse`；secondary 成功必须报告
`resource_build_tree=removed`、`resource_processes=stopped` 和 `resource_temporary_directory=removed`。任何失败
不得启动第二套编译；保留的专用 tree 只用于首错诊断，完成重试或记录后定向删除。
Windows Project `New` 人工门禁选择一个空目录，要求生成 `Source/`、`Catalog/` 和零 entry current-schema manifest；随后
用 `openCatalogPackage()` 的 typed validation 重新打开成功，并在下一安全帧报告 `projectSwitches=1`、
`projectCatalogConfigured=true`、`testFixtureCatalog=false`，active Catalog root 指向新项目，空 Browser 与无资源 preview
仍保持有效。随后 Project `Open` 选择同一 root，应再次安全切换；选择缺少 Source/Catalog、含 reparse/junction 或无效
current-schema manifest 的 root 必须保留旧 Catalog、Browser 与 preview。另需先打开并修改一个 Catalog document，确认
New/Open 被阻止且旧状态不变；保存或丢弃后重试，确认动态 Catalog tab 被关闭、固定 TileMap/Animation tab 从已提交
Catalog snapshot 重新加载，Browser 不会复用 reload 前的磁盘快照。Linux 运行相同步骤并分别覆盖 `zenity` 与 `kdialog`
回退；其他未支持平台报告 folder selection unavailable。

Editor source import 只有在完整大功能收口后才使用独立 target 统一验证 launch parser 与 owner-thread service；实现
内部的小功能、小细节不构建、不新增或运行测试，统一 gate 也不重跑全量 Runtime/UI：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_asset_tests tina_editor_app_tests tina_editor_desktop --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_asset_tests.exe `
  --gtest_filter=SourceImportPipelineTests.*:GltfCookTests.CooksMinimalTriangleToMeshMaterialPrefab
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_editor_app_tests.exe
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\TinaEditor.exe `
  --frames=60 --frame-delay-ms=0 --workspace=2d `
  --project-root=C:\absolute\path\to\project `
  --import-recipe=C:\absolute\path\to\project\Source\game.recipe `
  --import-gltf=C:\absolute\path\to\project\Source\hero.glb `
  --import-on-start
```

parser unit 必须证明 mixed recipe/glTF 按 caller order 保留完整 intended unit 集、同 kind 的等价物理路径别名重复零突变、
absolute strict UTF-8、扩展名/importer kind、project `Source/` containment/容量门禁，以及 `--import-on-start` 对 project+unit
的组合要求；service unit 必须证明 worker 不触碰 owner-thread 状态、Ready
stage 在 acknowledge 前稳定、failure 在 dismiss 前稳定。Asset 定向 filter 证明 Linux target recipe 的首次 full recook/第二次
clean reuse，以及 glTF cooker 把显式 Linux target 写入 request/package。产品 smoke 要求 `sourceImportStarts/Completions/Failures=1/1/0`、
intended/total unit=`2/2`、`sourceImportStateCommitted=true`、Running/Ready=false，并检查 fresh stage 成为
`activeCatalogRoot`、Browser/documents/2D/3D/Animation preview 从已提交 snapshot 重建。先制造 dirty Catalog document 时 stage
必须保持 Ready 且旧 Catalog 不变；保存/丢弃后下一安全帧提交。`CatalogReloadBusy` 必须增加 busy retry、保持同一 stage，
直到后续安全帧成功。state 必须是来源 Catalog 的 sibling 文件。来源切换以
`.tina/cache/source-import/active-catalog.path` 作为原子 commit marker。结束后以同一 `--project-root` 无
`--import-on-start` reopen，要求恢复该 stage 及完整 intended unit 集，而不是退回固定 `Catalog/`。这是一轮大功能定向验收，
不要求同时运行全量 UI、Runtime 或 product-2d gate。ingress unit 需覆盖外部媒体分类复制、未 commit 回滚、整批预检零写入、
同名同内容复用、同名异内容后缀和重复物理选择单次复制。模型包验证覆盖嵌套依赖保留、按整包复用或分配后缀、回滚，
以及单个外部模型烘焙到 Ready Catalog。Rescan 不应将包内依赖登记为独立导入项，已登记依赖的改动仍触发重导入。
另需覆盖拒绝外部 recipe、缺失物理文件和 cooker 首错，确认均保留旧 Catalog，且有限帧 JSON 返回真实错误而不是 lifecycle 通用失败。
真实资源人工验收必须从普通模式 New/Open Project 开始，不使用 `--auto-demo`：用 `Import Files...` 直接选择项目外
`.png`/`.jpg`/`.jpeg`，确认源文件复制到 `Source/Imported/Images/`，Catalog 每张图只出现一个 Texture2D，并可把该
Texture2D AssetId 直接用于 Sprite2D 文档预览；关闭后第二次打开 `Import Files...`，确认 Windows dialog 仍能解析
项目初始目录（workspace 的 canonical `C:/.../Source` 必须先转换为 Windows native path，Shell 不得返回
`E_INVALIDARG`）。再从项目外选择带相对依赖的 `.gltf`/`.glb` 主文件，确认 Mesh/Material/Prefab 出现在 Browser
且 3D 文档能解析并绘制对应资源。live 切换前导入失败时旧 Catalog、
Browser 和 preview 必须保持不变，且不能显示 test fixture 的纹理或 Cube 作为回退。
Core 的目录替换失败回归保留在 `WriteFileTests.FailedAtomicReplacePreservesExistingTargetDirectory`；当前
`tina_tests` 是 Core + Runtime monolithic target，小型 Editor 切片不为单个 filter 重编全部对象，留到大功能统一 gate。

### Editor 项目持久化与异常恢复验收

以下用例留给 Editor 里程碑统一验收。每个用例使用独立测试目录。

1. 在固定 Catalog 和已导入项目中分别发布 Prefab2D、导航。重开核对编辑指针分别在 `authoring/active-catalog.path` 和来源阶段的 `authoring-catalog.path`。来源阶段下不得回退到旧全局编辑指针。检查 4096 字节路径、4096 个条目、16384 条总依赖、每资产 4096 条依赖及各自超限一项的行为。
2. 首次和覆盖导入分别模拟磁盘指针替换失败。确认 live 快照只切换一次，旧磁盘指针保持原值，界面显示 Unsaved，Retry 和 Open Output 可用。连续失败时自动重试至少间隔一秒，历史记录不在 Ready 和 Error 间闪烁。恢复写入并点击 Retry 后只完成一次，`sourceImportPublishFailures` 记录失败次数，Starts、Reloads 不增加。
3. 分别在写入恢复后和仍失败时关闭。前者最后一次发布成功，后者 `sourceImportPublishAborted=true` 且返回失败，旧来源与编辑阶段保留。占用原文件名使 rename 回滚失败时检查 `sourceRenameRollbackFailed`。外部替换来源或编辑指针、放入目录或链接时不得覆盖该路径。编辑 reload 和回滚均失败时保留新阶段。
4. 临时项目分别覆盖零导入单元但有编辑快照、混合音频模式、改名后稳定 ID、相对依赖及自动保存。另存后重开，核对来源与编辑指针均落在新根。复制中取消、退出、目标指针缺失或目标是原项目子目录时保留原项目。失败后普通导入不得清理原目录，再次另存成功才可回收。未完成迁移退出需报告 `recoveryProject`。
5. 修改面板比例和最近项目后重启，检查 settings 读取。分别重开固定 Catalog 与已导入项目，检查资源元数据。接受自动保存恢复提示并确认文档内容恢复，核对三个读取入口均传入有效的 PMR 资源。
6. 删除最后一个导入单元，模拟创建阶段失败，恢复后点 Retry，确认发布零条目的 Catalog。另在落盘前移走新阶段的 catalog 目录，确认磁盘指针保持原值。
7. 在固定 Catalog 中创建独立 Prefab2D 和 NavigationGrid2D，再执行首次导入、连续两次有变化的重导入和一次 `CleanReuse`。重开确认两项编辑仍按各自的 AssetId 和依赖可用。核对新来源的 `import-state.tmeta` 只记录来源输出，`sourceImportAuthoredObjectsPreserved` 只统计本批带入的差异。
8. 从来源 recipe 导入 Prefab2D 后在 Editor 中发布修改。分别保留来源旧值、使来源产生与编辑相同的结果、使来源产生不同的结果、删除该来源 Prefab2D、删除或改变编辑所引用资源的类型。前两种结果应保留修改，且相同结果无需额外编辑对象。其余情况应报告关联 AssetId，依赖错误还应指出依赖 ID。失败后重开应仍可访问原来源和编辑快照。
9. 让带合并快照的导入等待 dirty 文档。在 Ready 时取消，确认磁盘指针、原 Catalog 和未保存文档保持原状。再次导入并模拟合并指针写入失败或 live 切换后的来源指针写入失败，分别核对旧快照保持可用、Retry 复用已切换的快照。成功重开应恢复同一批来源和编辑。
10. 导入一个产出多项资源的 recipe 或 glTF，再用长路径与 Windows 8.3 形式打开同一项目。核对所有输出共享正确的来源文件名与相对目录，已有编辑元数据还能为没有来源路径的对象提供名称和目录。
11. 用两个 Editor 打开同一测试项目。在第一进程等待 Ready、重试落盘和另存复制时，由第二进程分别尝试导入及发布 Prefab2D 或导航。核对第二进程无法覆盖活动指针，首个进程退出后锁可重获，旧基线不能覆盖已更新的指针。
12. 在改名前、改名后、来源指针替换前后分别强制结束进程。重开时旧指针应恢复原名，新指针应保留新名。恢复原名后、移除项目日志前再次中断，重开仍应完成，检查 `sourceImportRecoveries`。模拟已提交但清理失败，检查 `sourceImportCleanupFailures` 与下次重开结果。
13. 分别移除或替换 `pending-owner`、篡改 `pending-import` 的阶段名、替换有效编辑指针、将阶段父目录或指针改成链接或 Windows 重解析点。恢复应拒绝冲突，保留现场。用其他文件占住原名时核对两份文件均保留，退出报告 `sourceImportRollbackFailed` 和 `sourceRenameRollbackFailed`。解除占用后检查恢复，再验证正常失败后的 Retry 会重复原改名请求，保持 AssetId。另覆盖 Windows 只改大小写的成功和回滚。
14. 在分块复制中和完整副本移入 Source 后分别强制结束，重开检查前者没有半份目标媒体，后者保留完整副本且再次导入可复用。分别替换候选包、状态文件、本批新建副本和复用副本，确认不会发布被替换的候选，回滚不删除替换文件。
15. 导入超过 64 份外部媒体，覆盖新阶段、`CleanReuse` 和落盘 Retry。确认分帧复核完成前不报告完成。阻塞 Ready 超过一秒后再修改副本，恢复时应重新检查。等待 `CatalogReloadBusy` 时改变搜索、类型和选中项，确认最终 Browser 保持最新选择。
16. 分别向空 Project Assets、已有资源列表和视口释放文件，排队时移动面板并进入 Play 或打开模态窗口。确认按释放时的落点处理，空白区不选择隐藏资源行。检查第 33 批、单条超过 4096 字节、单批超过 4096 条、累计超过 4 MiB 时整批拒绝。切换中拒绝新拖放，切换成功后旧队列不得导入新项目。
17. 在临时项目另存期间，分别修改已复制的来源文件、增删早先复制的目录中的文件、替换目标文件并取消。检查保存被中止，原项目仍可重试，替换后的目标文件保留。目标阶段不应带入原项目的归属记录或半份媒体副本。
18. 另存复制期间从第二个 Editor 打开目标目录，应拒绝打开。复制中强制结束第一进程，根据目标 `.tina/pending-save` 中的路径手动打开原项目，核对来源和编辑快照。另存成功后检查目标标记已移除，第二个 Editor 可正常打开。
19. 对 Texture2D、MemoryPcm 和 EncodedStream 各执行一次改名再改回原名，重开项目并重新导入未修改的来源。核对 ID、音频存储模式和已保存的显式 ID 设置一致，预期 `CleanReuse`，无多余的 cook。
20. 分别在大文件复制、纹理压缩或音频编码、后台已完成但尚未 poll、Ready 等待提交时取消。另用可控的慢操作延迟后台返回，记录发出取消请求、轮询、回滚完成和退出等待的耗时。取消帧不得等待后台返回，后续帧继续更新，项目锁保持到回滚完成。检查重复取消、被阻止的下一批导入、Play 与项目切换，确认取消后不再提交候选，原 Catalog 指针、未保存文档与外部源文件不变。回滚后重新导入应成功，关闭 Running 或 Cancelling 中的项目后锁可重获，候选与本批新副本已清理。
21. 使用超过 16 MiB 解码预算的 WAV 和空派生缓存，在后台进入 Opus 编码及回读校验时分别取消。通过错误上下文区分 `encodeOpus`、`validateStream` 和阶段间取消，分别记录取消到 worker 返回及回滚完成的耗时。覆盖普通选择自动转流式、增量重导入和 recipe 的 `stream` 文件。检查 `SourceImportCancelled`、无半份缓存或候选、旧包和导入状态未变、项目锁可重获。重新导入后核对 Opus 载荷及未修改源文件的 `CleanReuse`。

#### Editor 导入取消实测

2026-12-28 在 Windows MSVC Debug 上用相同输入对比 `445322eb` 与修改后的导入服务。用临时程序计时，从调用取消到函数返回计为请求耗时，从调用取消到服务回到 Idle 计为总耗时。以下为本机采样范围，包含系统调度和轮询间隔。

| 阶段 | 次数 | 原请求耗时 | 修改后请求耗时 | 修改后总耗时 |
| --- | ---: | ---: | ---: | ---: |
| 模拟慢读取 180 ms | 5 | 189～204 ms | 0.006～0.031 ms | 177～238 ms |
| 复制 48 MiB WAV | 3 | 2.59～6.20 ms | 0.006～0.007 ms | 13.75～14.34 ms |
| 处理 48 MiB WAV | 3 | 6.00～21.76 s | 0.006～0.493 ms | 5.93～6.53 s |

上述 11 次取消中，单次服务轮询最长 1.98 ms。另做 3 次慢读取中退出，停止请求和等待线程退出合计耗时 187～258 ms。

另用 Vulkan 工作区直接调用取消处理，音频导入时请求耗时 4.67 ms，后台收尾约 7.72 s，期间更新和渲染各 94 帧，最长一次更新循环约 517 ms。Ready 候选取消耗时 0.16 ms，回滚约 33 ms，单次轮询最长 0.38 ms。以上数据不含用户输入延迟，也不代表固定帧率。

取消后旧 Catalog 指针、未保存的场景内容、修订号和撤销深度均保持不变。改名回滚遇到同名文件时保留双方文件、日志与锁，移走冲突文件后自动重试成功。随后保存重开场景、Play→Stop、重新导入 PNG 均成功。分别在导入中、已请求取消、后台回滚中退出工作区，耗时约 827、293、325 ms，退出后均可重新取得项目锁。

#### 已有基线时取消来源探测

先导入一批 PNG，记录基线包和状态文件。再次导入时，分别在构造描述、收集单元标识、扫描基线和读取源文件途中发出取消，
记录从请求到 `executeSourceImportPipeline()` 返回的耗时及后续读取次数。检查返回 `SourceImportCancelled`、基线不变且无新阶段或状态文件。
另将最后一项临时移出来源目录，验证较早的取消不会被后续文件错误覆盖。未取消时仍应报告缺失，恢复来源后应能复用整批。

2026-12-29 在 Windows x64、MSVC Debug 上对比 `7f3def93` 和逐项检查取消的实现。16 个目录共 4096 张 1×1 PNG，
共用只读基线。每版各预热一次，交替先后顺序测四对。下表为发出取消到 Asset 同步管线返回的中位耗时，单位为 ms。

| 触发取消的位置 | `7f3def93` | 逐项检查取消 |
| --- | ---: | ---: |
| 独立线程观察到进程新增至少 256 次读取 | 999.65 | 4.01 |
| 构造完第 128 条描述 | 1529.44 | 0.37 |
| 校验完第 128 条描述 | 1317.70 | 3.66 |
| 扫描到第 128 个基线单元 | 992.82 | 4.94 |
| 读完第 128 份源文件快照 | 971.10 | 3.18 |

首行直接链接两版的 Tina 库，取消后新增的进程读取操作从 3951～3987 次降至 0～1 次。其余四行在临时源码副本的相同位置计数并触发取消，
新版在描述和基线阶段取消均未读取源文件，在快照阶段取消后不再读取剩余 3968 张图片。计时不含工作区回滚、解锁或界面响应。

新版取消均返回 `SourceImportCancelled`，未生成阶段包或新状态，原包和状态文件的摘要不变。恢复末尾缺失的图片后复用 4096 项，
改变一份来源、取消并重试后只重烘焙 1 项。另用一份 recipe 引用 256 个 WAV，在第 128 份快照处取消，后续读取由 129 次降至 0 次。
末尾依赖缺失时，取消仍返回取消错误，未取消则报告文件错误。恢复依赖后全部复用。

#### 增量探测单个大文件时取消

`ContentHashDigestTests` 对比分块和一次性计算的摘要，覆盖空输入、单块、跨块、非整块结尾及第二块读取失败。
`SourceImportProbeTests` 用一次性摘要建立基线，检查 2 MiB 主文件和带尾随数据的外部前缀。修改主文件末字节或前缀末字节应识别内容变化，
截短前缀应识别长度变化。只增加未消费的尾随字节仍可复用。

用同一份大 PNG 和导入基线，在独立进程中测量完整复用和中途取消。记录请求取消到管线返回的耗时、读取量和进程峰值工作集。
检查取消返回 `SourceImportCancelled`、无候选包或新状态，重试应复用原包。替换同长度来源后核对新包及状态文件字节。

2026-12-29 在 Windows x64、MSVC Debug 上对比 `807076ef` 和分块探测。单张 1×1 PNG 含 60 个 1 MiB 的附加数据块，
共 62,915,350 字节。用旧版首次导入，后续进程都使用该基线。各操作每版预热一次，再交替先后顺序各测八对，取中位数。
独立线程按管线调用时间或进程读取计数发出取消。下表的等待时间从发出请求起算，到 `executeSourceImportPipeline()` 返回为止。

| 取消时机 | 旧版等待 | 分块等待 | 旧版总读取量 | 分块总读取量 |
| --- | ---: | ---: | ---: | ---: |
| 调用后 12 ms | 23.74 ms | 0.63 ms | 60 MiB | 8 MiB |
| 调用后 25 ms | 13.85 ms | 0.49 ms | 60 MiB | 21.5 MiB |
| 观察到进程至少读完 8 MiB | 5.80 ms | 0.86 ms | 60 MiB | 8 MiB |

读取量取自进程计数器，包含 291 字节基线读取，表中按 MiB 取近似值。旧版一次读完整张图，第三组的触发点已在整张图读完之后。
新版 24 次正式取消全部返回取消错误，发出请求后新增读取量最多 1 MiB，无候选包或新状态。原始资源包和状态文件的摘要未变。
恢复后可以直接复用。改变最后一个附加数据块并更新 CRC 后，两版均识别出唯一来源需要重烘焙，产生的候选包和状态文件分别逐字节一致。

未取消的完整复用耗时从 87.59 ms 降至 67.50 ms，八对中五对更快。进程峰值工作集从 66.52 MiB 降至 7.54 MiB。
这些数据只覆盖 Asset 同步管线，不含实际图片解码、工作区回滚或界面响应，也不代表冷盘和 Release 表现。

#### 校验已有 Catalog 时取消导入

先导入 160 张 PNG，保持来源和基线只读。分别原样重试、新增一张图和指定缺失的状态文件，覆盖完整复用、增量烘焙和全量重建。
在扫描旧包期间请求取消，检查错误上下文包含 `executeSourceImportPipeline/validateBaseline`，候选目录为空，原包、来源和状态文件不变。
`CatalogPackageValidationTests` 另检查已取消的请求不会读取首个对象，空包也不会被标记为已完成校验。重试通过后应能挂载或重载同一快照。

2026-12-29 在 Windows x64 MSVC Debug 上，将同一个测试程序的目标文件分别链接到 `5f09fcfd` 和修改后的 `Tina.lib`。
基线为 159 张 512×512 和一张 1024×512 的 RGBA8 纹理，关闭 mip，包大小 168,871,960 字节。每次启动独立进程，
管线与监测线程固定到不同逻辑处理器。用相对初始工作集的增量触发取消，区分扫描早段与后段。该增量不等同于文件读取量。
每版预热后交替先后顺序，各测六对。下表为从发出取消到同步管线返回的中位耗时，单位为 ms。

| 场景 | 工作集增加 32 MiB 时，旧版 | 新版 | 工作集增加 100 MiB 时，旧版 | 新版 |
| --- | ---: | ---: | ---: | ---: |
| 完整复用 | 288.21 | 7.12 | 158.56 | 17.70 |
| 新增图片 | 322.19 | 8.68 | 154.22 | 21.20 |
| 缺少状态文件 | 321.97 | 7.17 | 169.53 | 22.56 |

新版 36 次取消均返回 `SourceImportCancelled`，最长等待 28.15 ms。将单对象预算设为 1.5 MiB 后，提前取消不会再被最后一个对象的超限错误覆盖。
不取消时两版都报告同一对象的 `CapacityExceeded`。取消后原地重试，增量和全量重建的包与状态文件分别和旧版逐字节一致，新增后重开可复用 161 项。

另用 `PackageReader::statistics()` 监测同一映射。在第 34、117 和最后一个对象的包摘要校验完成时取消，计数均未再增加。
对含 8 张贴图的位图字体，在第 2 张贴图校验期间取消，后续 6 张未加载。重复校验命中缓存时也能停止，原有内容校验级别仍可用于重载，
要求类型校验的重载会拒绝中断的快照。完整重试后可复用字体和全部贴图。

未取消时，两版完整复用耗时中位数分别为 378.21 和 369.70 ms，六对中各有三次更快。此测量不覆盖编辑器回滚、界面响应或 Release 性能。

#### 校验单个大对象时取消导入

`tina_package_tests` 在第一个摘要块完成后暂停首读线程。分别取消等待读取者和首读线程，检查其余读取者能完成同一条目的校验，
只缓存一次完整结果。另破坏最后一个字节，验证取消不计作损坏，重试后仍能检出并缓存损坏结果。

`CatalogPackageValidationTests` 对同一映射连续两次在第二块前发出取消，分别覆盖包条目和 cooked 载荷。
确认每次都返回 `SourceImportCancelled`，快照仍无法挂载。再次完整校验应复用已完成的包条目校验并通过类型检查。

`CatalogPackageValidationTests.InterruptedPcmScan*` 在第二个 PCM 块开始前取消，确认要求类型校验的 AssetSystem 拒绝挂载，
重试只复用包条目摘要，重新检查两个完整块和最后一个样本。`CancelledAudioOpen*` 在打开候选包时取消，
验证取消发生在读取末尾 NaN 之前，完整重试仍在 `typedAudioClip` 拒绝这份摘要正确的载荷。

`CatalogPackageValidationTests.InterruptedStaticMeshScans*` 在同一映射上依次中断顶点有限值、切线和索引的第二块检查。
每次中断后，要求类型校验的 AssetSystem 均拒绝挂载。完整重试复用包条目摘要，重算载荷摘要，按原顺序检查全部几何数据。
`CancelledStaticMeshOpen*` 在摘要正确的包内分别放入末尾 NaN、无效切线方向符号和越界索引。
在读取有误的末块前取消应返回 `SourceImportCancelled`，重新打开后应在 `typedStaticMesh` 报告 `InvalidLayout`。

`InterruptedSkinnedMeshScans*` 对蒙皮网格验证相同的取消、拒绝挂载和完整重试行为，并检查关节与权重在切线之后、索引之前校验。
测试网格只有末顶点受两个关节影响，覆盖关节表、权重表必须同步分块的约束。`CancelledSkinnedMeshOpen*` 在每个阶段的末块前取消，
完整重试除上述三种几何错误外，还要分别检出最后一个关节编号越界、权重和不等于 65,535，错误上下文应含 `typedSkinnedMesh`。

`InterruptedAnimationScans*` 在同一快照的第 2 个事件块和第 2 条轨道开始前分别取消，验证要求类型校验的 AssetSystem 拒绝挂载。
完整重试只复用包条目摘要，重算载荷摘要，按顺序从头校验所有事件和轨道。`CancelledAnimationOpen*` 在摘要正确的候选包中分别放入
无效事件标签、重复轨道、错误的时间或数值起点、越界关键帧数、重复末帧时间及零四元数。中断后重新打开均应在 `typedAnimationClip3D` 返回 `InvalidLayout`。

2026-12-29 在 Windows x64、MSVC Debug 上，用两份原始 glTF 和外部缓冲区生成包。将同一测量程序目标文件分别链接
`4dcaad13` 和支持 StaticMesh 分块取消的库。每组预热后交替运行 12 对独立进程，在进入网格类型校验约 1.2 ms 后由另一线程请求取消。
下表是请求到函数返回的中位耗时，不含此前的来源读取和摘要计算。

| 顶点数 / 索引数 | 校验入口 | 旧版 | 分块校验 |
|---|---|---:|---:|
| 262,146 / 786,438 | 已有快照 | 19.69 ms | 0.63 ms |
| 262,146 / 786,438 | 重新开包 OnOpen | 26.19 ms | 4.57 ms |
| 3 / 3,145,731 | 已有快照 | 2.73 ms | 0.23 ms |
| 3 / 3,145,731 | 重新开包 OnOpen | 5.48 ms | 2.83 ms |

旧版均到下一个条目才响应，新版均在网格内响应，48 对中有 47 对等待缩短。另将测量进程限制到同一逻辑处理器，
不发出取消请求，每份模型交替运行 24 对已有快照校验。网格完整扫描耗时的配对差值中位数分别为 −0.71 ms 和 +0.08 ms。
这些结果仅反映本机 Debug 校验，不代表完整导入耗时或界面延迟。

通过 `executeSourceImportPipeline()` 复用已有包时在 `meshVertices` 取消，添加第二个 glTF 后回读增量候选包时在 `meshTangents` 取消。
两次都保留原始文件、旧包和旧状态的内容与修改时间。回读取消时已写出候选包，尚未提交新状态。换新目录重试后，包和状态与未取消对照一致。

2026-12-29 在 Windows x64、MSVC Debug 上对照 `2f58a475` 和支持 SkinnedMesh 分块取消的库。两份原始 glTF 均使用外部缓冲区，
每个顶点有四个非零关节权重。复用同一测量程序目标文件，预热后每组交替运行 12 对独立进程。进入类型校验后，另一线程按下表的时刻请求取消。
表内耗时为请求到校验函数返回的中位数。旧版全部在下一条目响应，新版全部在所列阶段响应，72 对的等待时间均缩短。

| 顶点数 / 索引数 | 请求时刻 | 新版响应阶段 | 已有快照，旧版 → 新版 | 重新开包 OnOpen，旧版 → 新版 |
| --- | ---: | --- | ---: | ---: |
| 262,146 / 786,438 | 1.2 ms | 顶点有限值 | 66.99 → 0.80 ms | 66.53 → 5.08 ms |
| 262,146 / 786,438 | 32 ms | 关节编号和权重 | 40.97 → 0.25 ms | 35.49 → 4.06 ms |
| 3 / 3,145,731 | 1.2 ms | 索引范围 | 3.76 → 0.15 ms | 6.82 → 3.18 ms |

两份模型分别用新旧库从头导入，包与导入状态逐字节相同。固定到同一逻辑处理器，不发出取消请求，每份模型交替运行 24 对完整类型校验和
16 对 `CleanReuse` 导入。按上表两份模型的顺序，新版减旧版的配对差值中位数分别为校验 −2.32 / −0.36 ms、导入 −1.29 / +1.35 ms。
计时波动较大，无法据此判断整体吞吐量变化。通过 `executeSourceImportPipeline()` 在复用旧包和回读增量候选包时分别中断 `meshInfluences`，
原始文件、旧包和旧状态的内容与修改时间均不变。回读中断未提交新状态，换新目录重试得到的包和状态与未取消对照逐字节一致。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序的目标文件分别链接 `37192f3b` 和支持动画逐轨取消的库。
原始 glTF 含 64 条旋转轨，每轨 4,096 帧。进入片段类型校验约 1.2 ms 后由另一线程请求取消。预热后每个入口交替运行 12 对独立进程。
从请求到校验返回的中位耗时，已有快照从 9.34 降至 0.19 ms，重新开包 `OnOpen` 从 10.01 降至 0.98 ms。
24 对等待均缩短，旧版均在 `complete` 响应，新版均在第 6 或 7 条轨道开始前响应。固定到同一逻辑处理器，另测各 16 对无取消请求的运行。
动画扫描和 `CleanReuse` 整体导入耗时的配对差值中位数分别为 −0.19 ms 和 +0.16 ms，不能据此推断整体导入提速。

新旧库首次导入生成的包和状态逐字节一致。通过 `executeSourceImportPipeline()` 分别在复用旧包和回读增量候选包时中断 `animationTrack`，
原始文件、旧包及旧状态的内容与修改时间均不变。回读中断未提交新状态，换新目录重试后包和状态均与未取消对照逐字节一致。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序的目标文件分别链接 `9670cbb9` 和支持 PCM 分块取消的库。
用 8 MiB 单声道 PCM16 WAV 导入的 16 MiB PCM 样本，在进入类型解析约 0.8 ms 后由另一线程请求取消。
每条路径预热后交替运行 16 对独立进程。请求到校验函数返回的中位耗时，在已有快照上从 4.79 降至 0.18 ms，
重新打开同一包并执行 `OnOpen` 校验时从 7.27 降至 3.79 ms。32 对中旧版均在 `complete` 响应，新版均在 `pcm` 响应。
这些计时不含此前的读取和摘要计算。另经 `executeSourceImportPipeline()` 分别在复用基线和回读增量候选包的 `pcm` 阶段取消，
旧包和旧状态的内容及修改时间保持不变。回读取消时已写完候选包，尚未提交新状态。用新目录重试后，包和状态与未取消对照一致。

2026-12-29 在 Windows x64、MSVC Debug 上，用同一份测量程序目标文件分别链接 `67a2d904` 和分块校验版本。
基线为一张 4096×4096 PNG，烘焙为 RGBA8，关闭 mip，开启类型检查。增量导入另加一张 32×32 PNG。
每组预热后交替运行六对独立进程。下表为实际请求取消到同步调用返回的中位耗时。

| 取消位置 | 旧版 | 分块校验 |
|---|---:|---:|
| 旧包条目摘要 | 135.19 ms | 3.16 ms |
| 旧包载荷摘要 | 52.67 ms | 10.36 ms |
| 增量组装时加载复用对象 | 42.65 ms | 0.50 ms |
| 新包条目摘要 | 129.17 ms | 12.77 ms |
| 新包载荷摘要 | 56.20 ms | 15.54 ms |

旧包和新包均调用 `executeSourceImportPipeline()`，分别以调用开始和看到候选包为工作集采样起点。条目摘要在工作集增加 16 MiB 时取消，
载荷摘要分别在增加 62 MiB 后延时 12 ms 和增加 48 MiB 后延时 35 ms 取消。新包预热有一次未达到最初的 62 MiB 增量，未触发取消，
调整条件后才开始该组正式计时。工作集仅用于定位阶段，不能代替读盘字节数。复用对象单独调用增量组装函数，先预热包条目缓存，
开始组装约 8 ms 后请求取消。新版按错误上下文确认命中 `packageHash` 或 `cookedHash`，复用对象另含 `loadCleanObject`。

30 对测量中新版均更早返回，最长等待 26.86 ms。源图、旧包和旧状态的摘要、大小与修改时间不变。取消时未写入新状态，
回读新包时保留的完整候选包由调用方回收。原路径重试后，增量包和状态文件与旧版逐字节一致，再次打开复用两个对象。
未取消时，完整复用中位耗时从 154.60 ms 变为 145.13 ms，增量导入从 450.74 ms 变为 451.07 ms，后者各有三次更快。
同期有其他编译任务，数据仅反映本机采样，不含编辑器回滚、界面响应或 Release 性能。

#### 写入候选 Catalog 时取消导入

`tina_package_tests` 在单个跨块对象的摘要、临时文件写入和替换前分别中止。检查错误原样返回、旧包和已打开视图不变、
无临时文件残留。重试产物应与直接写包逐字节一致。首次写包在替换前停止时不应出现目标文件。

用相同的 PNG 分别执行首次导入和保留旧图的增量导入，在候选目录创建后、临时文件写入途中分别请求取消。检查
`publishCatalogPackage/hash` 和 `publishCatalogPackage/write` 错误上下文、取消后写入量及管线返回耗时。
回收私有目录后在原路径重试，比较原始图片、基线、产物和重新打开后的复用结果。

2026-12-29 在 Windows x64 MSVC Debug 上，将同一个测试程序的目标文件分别链接到 `dead4b9c` 和修改后的 `Tina.lib`。
首次导入两张 4096×3072 和一张 1024×1024 PNG。增量导入复用两张大图，只新增小图。两组均使用 RGBA8、关闭 mip，
开启类型校验，包大小为 104,858,760 字节。观察线程在发现候选目录 12 ms 后，或进程累计写入达到 52 MiB 后发出取消。
独立进程预热后交替运行，每组六对。下表给出实际请求取消到同步管线返回的中位耗时。

| 导入方式 | 取消时机 | 旧版 | 分块写包 |
| --- | --- | ---: | ---: |
| 首次 | 包内摘要计算中 | 394.98 ms | 71.17 ms |
| 增量 | 包内摘要计算中 | 492.59 ms | 43.41 ms |
| 首次 | 临时文件写入中 | 97.00 ms | 62.22 ms |
| 增量 | 临时文件写入中 | 95.27 ms | 47.61 ms |

新版在 24 对中均更早返回。摘要阶段取消后新增写入为 0。写入阶段实际触发位置约为 52–57 MiB，旧版继续写约 48 MiB，
新版最多新增 1,049,584 字节。进程写入计数包含流缓冲区刷出和轮询偏差。新版均返回 `SourceImportCancelled`，未留下临时文件、
候选包或新状态。源图、基线包和状态文件的大小、修改时间及摘要不变。原地重试的包和状态与旧版逐字节一致，重开复用三项。

未取消时，首次导入四对的中位耗时为旧版 2818 ms、新版 2357 ms。增量导入最初四对为 1302 和 1461 ms，
另十对为 879 和 940 ms。为定位差异，再用 Windows 目录变更通知记录候选目录、临时文件、完整包和状态文件的出现时间。
该组十对中，从目录创建到完整包可见的中位耗时为 335 和 218 ms，新版九对更快。整个增量导入为 1478 和 1295 ms。
各组机器负载不同，CPU 利用率一度达到 100%。这些数据无法证明正常导入稳定提速，也不覆盖编辑器回滚、界面刷新或 Release 性能。

#### 校验新生成的 Catalog 时取消导入

`SourceImportPipelineTests.FullAndIncrementalStageCancellationPrecedesObjectBudgetFailure` 在候选包已经写入、
开始为新快照分配内存时同步请求取消。首次导入和保留旧图再新增资源都应返回 `SourceImportCancelled`，候选状态文件应不存在。
使用相同的单对象预算、不携带取消信号重开候选包时，较大的对象仍应触发 `CapacityExceeded`。

2026-12-29 在 Windows x64 MSVC Debug 上，同一个测试程序的目标文件分别链接到 `b7729f6f` 和修改后的 `Tina.lib`。
首次导入 96 张 PNG，增量导入复用 95 张 512×512 的 PNG 并增加一张 1024×512 的 PNG。两种场景都使用 RGBA8，
关闭 mip，开启类型校验，新包均为 101,742,680 字节。在候选包写完后，以首次分配新快照内存的时刻为起点，
由另一线程延时请求取消。两线程各固定到不同逻辑处理器。每版预热后交替先后顺序，每组测六对独立进程。
下表是实际发出取消到同步管线返回的中位耗时，单位为 ms。

| 导入方式 | 计划延时 30 ms，旧版 | 新版 | 计划延时 100 ms，旧版 | 新版 |
| --- | ---: | ---: | ---: | ---: |
| 首次导入 | 227.19 | 32.09 | 141.61 | 39.23 |
| 增量导入 | 201.22 | 21.95 | 101.83 | 26.79 |

测量期间机器上还有其他编译任务，实际延时分别为 33–61 ms 和 101–125 ms。新版在 24 对测量中均更早返回，最长等待 59.89 ms。
取消后由调用方回收私有包，原路径重试的包和状态文件与旧版逐字节一致，重开可复用全部 96 项。旧包、旧状态和源图的摘要、大小及修改时间不变。
另在创建目录前请求取消，未创建候选目录。该次测量时写包内部尚无取消检查，创建目录后、原子写入结束前请求取消，两条路径均保留完整私有包，未挂载新快照或写入状态。
以上计时不包含编辑器回滚或界面刷新，也不代表整包写入或单个大型对象校验的等待上限。

#### 独立图片和音频烘焙读取原文件时取消

`ContentHashDigestTests` 检查单块和跨块读取返回的长度，拒绝空块、短块和超长块。
`MediaCookTests` 检查 1 MiB 前后和跨两块带尾部的快照，对照原始字节及一次性计算的摘要，并核对来源记录去重。
已取消的音频请求应在打开缺失文件前返回取消错误，重新请求才报告文件读取错误。

中途取消使用实际 `executeSourceImportPipeline()` 调用和独立线程。分别首次导入 PNG、在已有一张图片的基线上新增 WAV，
按进程累计读取量触发取消，检查错误上下文、派生缓存、候选包和导入状态。保留原始文件并在同一目录重试，
对照旧版的包、状态、缓存和 AssetId，随后检查再次导入是否直接复用。

2026-12-29 在 Windows x64、MSVC 14.50 Debug 上对比 `de521f80` 与分块读取版本。为单独观察读取开销，
8×8 PNG 包含 60 个 1 MiB 附加块，共 62,915,359 字节。单声道 PCM16 WAV 包含一个 60 MiB JUNK 块，
共 62,930,612 字节。管线和监测线程固定在两个不同的逻辑处理器，每版各预热一次，交换先后顺序测八对，
每次使用独立进程和空派生缓存。表中为发出取消请求到管线返回的耗时中位数，以及管线返回时进程读取量的中位数。

| 场景 | 触发条件 | 旧版等待 | 分块等待 | 旧版读取 | 分块读取 |
| --- | --- | ---: | ---: | ---: | ---: |
| 首次导入 PNG | 调用后 30 ms | 48.78 ms | 5.93 ms | 60 MiB | 18.5 MiB |
| 增量新增 WAV | 调用后 30 ms | 46.57 ms | 5.56 ms | 60 MiB | 22 MiB |
| 首次导入 PNG | 已读至少 8 MiB | 47.59 ms | 5.60 ms | 60 MiB | 8 MiB |
| 增量新增 WAV | 已读至少 8 MiB | 47.77 ms | 6.35 ms | 60 MiB | 8 MiB |
| 首次导入 PNG | 已读至少 40 MiB | 48.30 ms | 5.48 ms | 60 MiB | 40 MiB |
| 增量新增 WAV | 已读至少 40 MiB | 46.91 ms | 5.98 ms | 60 MiB | 40 MiB |

读取量按 MiB 取近似值，增量场景包含 368 字节的基线及旧来源读取。旧版的计数器一次增加整个文件长度，
按读取量触发时已经读完原文件。新版 48 次正式取消均在 `captureMediaPrimarySource/readSource` 返回
`SourceImportCancelled`，发出取消后最多又读取 1 MiB。未生成缓存、候选包或状态文件，来源与原基线摘要不变。
在按读取量触发的各组中，最后一次取消后原地重试，三类文件与旧版正常导入逐字节一致，AssetId 相同，再次导入均为 `CleanReuse`。

未取消时，PNG 导入耗时中位数从 96.19 ms 降至 83.32 ms，八对中七对更快。WAV 从 82.06 ms 变为 78.78 ms，
八对中五对更快。解码仍需预留完整文件的空间，Debug 进程峰值工作集未明显下降。结果仅覆盖上述 Asset 同步管线，
不代表大尺寸图像解码、长音频转码、界面响应或 Release 性能。

#### 读写派生媒体缓存时取消导入

`MediaCookTests.InterruptedCache*` 在包条目摘要、PCM 样本校验、载荷复制和写包摘要进入第二块时取消，
另在写完首块载荷后和原子替换前取消。检查错误上下文、烘焙次数、原有缓存与临时文件，验证重试可读完整内容。
最后一块只有一个 PCM 样本时，即使包摘要正确，非有限值仍应触发重烘焙。缓存目录不存在时仍应返回完整烘焙结果。

2026-12-29 在 Windows x64、MSVC Debug 上，用同一个测量程序的目标文件分别链接 `1f3a2f3a` 和修改后的 `Tina.lib`。
用 4096×4096 PNG（RGBA8，无 mip）和 48 kHz 单声道 WAV（4,194,294 个 PCM16 样本）生成旧版缓存。
每次调用 `executeSourceImportPipeline()` 时使用全新的 Catalog 和状态路径，开启类型校验。前三组复用旧缓存，写入组使用空目录。
各组预热后交替运行六对独立进程，表中为实际请求取消到同步管线返回的中位耗时。

| 取消位置 | 旧版 | 分块处理 | 新版更快的配对数 |
| --- | ---: | ---: | ---: |
| 纹理缓存条目摘要 | 61.18 ms | 2.52 ms | 6/6 |
| 纹理载荷复制 | 31.27 ms | 25.88 ms | 4/6 |
| PCM 样本校验 | 15.44 ms | 3.43 ms | 6/6 |
| 纹理缓存临时文件写入 | 54.81 ms | 7.56 ms | 6/6 |

摘要和复制分别在进程工作集增加 16 和 78 MiB 时取消。PCM 在增加 21 MiB 后延时 10 ms，写入在收到目录创建文件的通知后延时 2 ms。
工作集用于定位阶段，包含缓冲区分配，不能代表已复制的字节数。新版错误上下文分别为 `mediaPayloadCache` 下的
`packageHash`、`copy`、`pcm`、`write`。复制组最长等待 42.30 ms，并非每次都更快。进程累计写入量在请求取消后
旧版增加 67,105,000 字节，新版增加 1,044,672 字节。写入计数包含流缓冲和采样偏差，旧版写完了缓存，新版没有留下文件。

24 对均返回 `SourceImportCancelled`，未创建候选目录或状态。原始文件、旧缓存、旧包和状态的大小、修改时间和摘要均未变。
在取消写入和复制的路径上分别重试导入两种媒体，缓存键、缓存包、Catalog 和状态文件与旧版一致，重开均复用两项。
未取消时单独测量纹理缓存命中，六对的中位耗时从 99.63 ms 变为 94.55 ms，四对更快。结果只覆盖本机 Debug，
不代表整体导入提速，也不含编辑器界面响应或回滚耗时。

#### 独立 PNG/JPEG 解码时取消

`MediaCookTests.TextureDecode*` 使用固定图片，在 PNG 数据块、解压、第二个滤波行，以及渐进式 JPEG 的扫描、逆变换、
最后一个重采样行和解码返回时取消。核对取消阶段与错误码，再在同一线程重试并检查解码像素。截断的 PNG 或与预检尺寸
不一致的图片仍应返回 `InvalidCatalogConfig`。实际管线的取消耗时单独测量，单元测试不依赖计时。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一个测量程序的目标文件分别链接 `a2e9dfb2` 和本次修改后的
`Tina.lib`。三张原图均为 4096×4096，使用 RGBA8、关闭 mip、空派生缓存，调用 `executeSourceImportPipeline()`。
观察线程在进程工作集达到指定增量后延时发出请求。每组预热后交替运行六对独立进程，测量实际请求取消到同步管线返回的时间。
工作集含分配和缺页开销，仅用于安排取消时机。新版以错误上下文核对处理阶段，旧版使用相同触发条件。

| 取消位置 | 工作集增量与延时 | 旧版中位数 | 新版中位数 | 新版最长等待 |
| --- | --- | ---: | ---: | ---: |
| PNG 解压 | 12 MiB 后 35 ms | 272.10 ms | 6.52 ms | 13.81 ms |
| PNG 行滤波还原 | 80 MiB 后 30 ms | 138.00 ms | 12.98 ms | 18.92 ms |
| 普通 JPEG 扫描 | 12 MiB 后 35 ms | 315.01 ms | 3.98 ms | 4.95 ms |
| 普通 JPEG 重采样 | 45 MiB 后 12 ms | 138.86 ms | 9.15 ms | 17.37 ms |
| 渐进式 JPEG 扫描 | 12 MiB 后 35 ms | 675.00 ms | 7.37 ms | 13.84 ms |

30 对均返回 `SourceImportCancelled`，未写入缓存、候选目录或状态。新版每对等待时间都更短。PNG 解压、普通及渐进式 JPEG
扫描取消时，进程峰值工作集相对起点的增量中位数分别从 129、94、141 MiB 降至 65、30、77 MiB。较晚的滤波和重采样阶段
已经分配了输出缓冲区，两版峰值接近。五种位置各取一次取消后的原路径重试，缓存文件名和内容、Catalog、状态文件与旧版一致，
重开时均复用一个对象。原图与旧版产物的大小、时间戳和摘要未变。

另用 `cookTextureSource()` 关闭缓存测量正常烘焙。PNG、普通 JPEG、渐进式 JPEG 六对的中位数分别从 324.62、377.86、
798.49 ms 变为 309.53、424.69、786.24 ms。针对普通 JPEG 追加 20 对，旧版 394.94 ms、新版 390.49 ms，各快 10 次。
正常耗时存在波动，不能推断整体烘焙提速。上述数值不含编辑器界面响应、事务回滚或 Release 性能，也不构成取消耗时上限。

另在 320×256 的交错、无压缩、调色板、带透明色和 16 位 PNG 以及普通、渐进式 JPEG 上，按 18 组阶段和格式组合分别预热后
重复取消 20 次。MSVC Debug CRT 的 `_NORMAL_BLOCK` 存活数量和字节数均未增加，每组都能正常重试。两线程同时解码同一 PNG
时，在第一个线程的滤波检查点暂停，第二个线程完成后再取消第一个，20 轮均只有第一个线程返回取消。

#### 独立图片生成 mip 链和 BC3 压缩时取消

`MediaCookTests` 检查已取消的纹理请求在空缓存和已有缓存下都返回 `SourceImportCancelled`，重新导入可复用相同载荷。
直接向编码器传入已取消的信号，分别检查开启和关闭 mipmap 时的错误上下文。

中途取消另用实际图片测量，避免让单元测试依赖机器速度。对同一 PNG、相同设置、空派生缓存启动 `executeSourceImportPipeline()`，
用独立线程在调用中发出取消，按错误上下文 `buildMipChain` 和 `compressBc3` 记录阶段及请求到返回的耗时。
检查缓存目录、候选包、状态文件及原基线。重试后对比未取消版本的派生载荷、包、状态和 AssetId，再检查 `CleanReuse`。

2026-12-29 在 Windows x64、MSVC Debug 上对比 `fe519c02` 和支持纹理取消的版本。输入为 1024×1024 RGBA PNG（1,021,505 字节），
采用 sRGB、线性过滤和自动压缩。首次导入只有这一张图，增量导入保留已有的 8×8 PNG 并新增大图。每组每版预热一次，
独立进程交替先后顺序测六对。延时从调用管线起算，等待时间从线程实际发出取消请求起算，表中为中位数。

| 导入方式 | 计划延时 | 新版确认的取消阶段 | 旧版等待 | 新版等待 |
| --- | ---: | --- | ---: | ---: |
| 首次，开启 mipmap | 110 ms | 生成 mip 链 | 412.54 ms | 1.87 ms |
| 增量，关闭 mipmap | 90 ms | BC3 压缩 | 175.47 ms | 1.73 ms |
| 增量，开启 mipmap | 310 ms | BC3 压缩 | 207.57 ms | 2.41 ms |

两版各 18 次正式取消都未创建候选包或状态文件。旧版每次仍写完整派生缓存，新版全部返回取消错误且缓存目录保持为空，
最长等待约 3.29 ms。原图和基线摘要不变。三组分别在最后一次取消的目录中重试，派生缓存包、Catalog 包和状态文件与旧版
正常导入逐字节一致，AssetId 相同，再次导入均为 `CleanReuse`。

另测未取消的增量导入（开启 mipmap，每次空缓存）。有并发编译负载时，八对的耗时中位数为旧版 529.99 ms、新版 556.17 ms。
固定在同一逻辑处理器再测十二对，中位数分别为 527.66 ms 和 538.58 ms，各有六对更快。未能将耗时差异与调度波动分离，
不据此判断正常导入的吞吐量变化。以上只测 Asset 同步管线，不含编辑器回滚、界面响应或 Release 性能。

#### BC3 块编码耗时和压缩结果

`MediaCookTests.Bc3KeepsExactSelectorsForConstantFieldsTiesAndClampedEdges` 用 15×2 的 RGBA8 输入核对四个块的全部字节。
分别覆盖全透明块、量化后颜色相同而透明度不同、透明度相同且颜色通道跨度和调色板距离出现并列，以及右侧和底部同时需要补齐的混合块。
与逐级 mip 对照一起运行，防止完整导入和单级编码共用的实现出现相同偏差。

2026-12-29 在 Windows x64、MSVC 上对照 `969f561f` 与本次改动。每对交替先后顺序，独立进程的主线程固定在同一逻辑处理器。
Debug 测量程序的目标文件分别链接两版 `Tina.lib`。单级编码从内存 RGBA8 调用 `encodeImportedTexture()`，关闭 mip，计入载荷写入。
完整导入使用空派生缓存，从原始 PNG 调用 `executeSourceImportPipeline()`，包含解码、sRGB mip、自动 BC3、写包、校验和状态提交。
另用 `/O2 /DNDEBUG` 单独编译两版 `encodeBlock()` 和相同的遍历循环，预先分配输出，每进程先预热一次，再取 2 次（4096）或 4 次（2048）的中位数。

| 操作与输入 | 原中位耗时 | 新中位耗时 | 降幅 | 新版较快的对数 |
| --- | ---: | ---: | ---: | ---: |
| Debug 单级编码，4096×4096 混合透明度 | 3733.60 ms | 859.09 ms | 77.0% | 3/3 |
| Debug 完整导入，同图 PNG | 7103.55 ms | 3793.32 ms | 46.6% | 5/5 |
| /O2 块编码，同图 | 284.06 ms | 160.98 ms | 43.3% | 5/5 |
| /O2 块编码，2048×2048 不透明图案 | 70.89 ms | 49.63 ms | 30.0% | 4/5 |
| /O2 块编码，2048×2048 随机 RGBA | 129.67 ms | 91.60 ms | 29.4% | 5/5 |
| /O2 块编码，2048×2048 二值透明度 | 147.50 ms | 102.58 ms | 30.5% | 5/5 |
| /O2 块编码，2048×2048 各通道随机取 0、127、254 | 128.67 ms | 116.62 ms | 9.4% | 4/5 |
| /O2 块编码，2048×2048 端点量化后相同 | 110.59 ms | 45.35 ms | 59.0% | 5/5 |
| /O2 块编码，2048×2048 纯色 | 59.35 ms | 16.40 ms | 72.4% | 5/5 |
| /O2 块编码，2048×2048 全透明 | 43.17 ms | 7.81 ms | 81.9% | 5/5 |

测量期间有其他编译任务。完整导入旧版范围为 6.63–8.45 秒，新版为 3.54–5.40 秒。工作集峰值增量中位数均约为 139 MiB。
上述降幅仅描述本次测量，未测完整 Release 或 GUI。
另以 8 类输入和 11 组尺寸对照新旧 Debug 与独立 /O2 编码，共 170,656 个块逐字节一致，包含单行、单列、奇数边长及量化后端点相同的情况。
5 对大图及 6 对小图、窄图和 JPEG 的 AssetId 相同，资源包、派生缓存和状态文件共 33 对逐字节一致。新版直接读取 7 份旧版缓存，文件标识与修改时间不变，
使用旧版包和对应导入状态时均命中 `CleanReuse`。自动压缩带 mip、显式 BC3 关闭 mip 两种设置均在 `compressBc3` 阶段成功取消，未写入缓存、包或状态。
原路径重试与旧版输出逐字节一致，重新打开均复用一个对象。全部源文件的长度、修改时间和内容摘要保持不变。

#### 生成 mip 时按行扩展输出

`TextureMipChainTests.InitializesOnlyAcceptedMipRowsAndReusesStorageAfterCancellation` 用 17×9 图片分别验证借用和复制基础层的路径。
在第 1、2、5、8 个目标行开始前取消，检查输出已预留完整容量，且已初始化的缩小层分别为 0、32、128、168 字节。
复用同一缓冲区重试，核对完整层数和像素。直接写入 RGBA8 载荷时的末行取消由
`GltfCookTests.CancelsProgressiveJpegDecodeAndLastMipRowBeforeRetry` 覆盖。

2026-12-29，Windows x64、MSVC Debug，同一测量目标文件分别链接 `307fbb97` 和改动后的 `Tina.lib`。
用引擎解码 4096×4096 PNG，生成 sRGB mip。RGBA8 从基础层写完开始计时，BC3 从为缩小层分配存储前开始计时，
包括分配器耗时。测量线程和取消线程分别固定到逻辑处理器 0 和 1。每项交替顺序启动 6 对进程，每进程先预热一次。
首行检查前的等待取 24 对中位数。另测 30 对，从起点约 0.1 ms 后请求取消，分别记录检测到取消和函数返回的等待中位数。

| 路径 | 到首行检查，原版 → 新版 | 取消到检测，原版 → 新版 | 取消到返回，原版 → 新版 |
| --- | ---: | ---: | ---: |
| RGBA8 直接写载荷 | 0.838 → 0.004 ms | 0.686 → 0.232 ms | 6.698 → 6.921 ms |
| BC3 压缩前生成缩小层 | 6.578 → 3.031 ms | 4.625 → 3.286 ms | 4.643 → 3.307 ms |

两条路径分别有 28/30 和 22/30 对更早检测到取消。RGBA8 返回前还要释放未发布的载荷，BC3 的临时存储由调用方释放，
表中返回时间只覆盖各自生成函数。正常完成时，RGBA8 首次生成的 8 对各快 4 次，另测 8 对预热后的生成，新版快 5 次。
含解码的进程峰值工作集两版均约为 157.45 MiB 和 135.89 MiB。未观察到稳定的整体提速或峰值下降。

通过 `executeSourceImportPipeline()` 在 4096×4096 PNG 的 RGBA8 和自动 BC3 导入中分别于 `buildMipChain` 取消，
均未写入缓存文件、包或状态。原路径重试，加上 1537×1025 PNG 的 RGBA8 和显式 BC3 导入，共四组 AssetId 相同，
缓存、资源包和状态逐字节一致。使用旧缓存生成的包和状态相同，重开新旧包均为 `CleanReuse`，原图内容和修改时间不变。

#### RGBA8 直接生成 mip 时的内存峰值

`TextureMipChainTests.Rgba8ImportMatchesSuppliedLevelsAcrossTheBaseCopyBoundary` 使用 513×513 图片，基础层跨过 1 MiB 分块边界。
分别在开启和关闭 mip 时检查取消、重试以及 Point 过滤、Mirror 寻址下的完整载荷，与独立持有的各层写入结果逐字节比较。
`Texture2DPayloadTests.RejectsSizeMismatch` 还检查公开写入器拒绝只有尺寸、缺少像素的尾层。

2026-12-29 在 Windows x64、MSVC Debug 上，将相同的测量目标文件分别链接 `b934a1e6` 和改动后的 `Tina.lib`。
各次启动独立进程，固定主线程到同一逻辑处理器，每对交替先后顺序。下表为 sRGB、线性过滤、完整 mip 的中位数，
工作集增量为进程峰值减去调用前的工作集。编码从内存像素调用 `encodeImportedTexture()`。烘焙从原文件调用
`cookTextureSource()`，包含解码和写入空的派生缓存。完整导入调用 `executeSourceImportPipeline()`，还包含写包、映射校验和状态提交。

| 操作 | 对数 | 原工作集增量 | 新工作集增量 | 原耗时 | 新耗时 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 4096×4096 RGBA8 编码 | 5 | 106.76 MiB | 85.43 MiB | 1186.13 ms | 1229.06 ms |
| 4096×4096 PNG 烘焙 | 5 | 171.49 MiB | 150.14 MiB | 3259.31 ms | 2828.33 ms |
| 3841×2881 JPEG 烘焙 | 5 | 113.42 MiB | 99.34 MiB | 1375.56 ms | 1344.52 ms |
| 同一 PNG 完整导入 | 3 | 172.34 MiB | 172.26 MiB | 2852.22 ms | 2776.17 ms |
| 同一 JPEG 完整导入 | 3 | 114.20 MiB | 114.19 MiB | 1463.65 ms | 1845.11 ms |

编码及烘焙的 15 对均降低峰值，减少量与各缩小层的总大小相符。完整导入峰值基本持平，当时的 Catalog 组装仍同时持有请求载荷和带对象头的完整字节。
测量期间有并发编译。编译结束后针对 JPEG 完整导入另测 6 对，耗时中位数分别为 1511.07 和 1551.35 ms，双方各快 3 次。
关闭 mip 的 4096×4096 编码另测 6 对，每进程预热一次后取 10 次的中位数，分别为 20.85 和 20.96 ms。未观察到稳定的提速，未测 GUI 或 Release。

9 种设置或入口与 11 组尺寸组合的 99 对载荷逐字节一致，包括 1×1、单行、单列、奇数边长、分块边界和 BC3。
首轮 6 对大图和 9 对小图、窄图的 AssetId 相同，资源包、缓存和状态文件共 45 对逐字节一致。新版读取 11 份旧缓存时文件标识和修改时间不变，
使用旧包和状态时均为 `CleanReuse`。分别在 `copyBaseLevel` 和 `buildMipChain` 阶段取消，均未写入缓存、候选包或状态。
原路径重试的三类文件与旧版逐字节一致，重开均复用一个对象。全部源文件的大小、修改时间和摘要保持不变。

#### Catalog 分段写入和回读校验

`PackageFileTests.SplitEntriesMatchContiguousArchiveAndStopInsideEitherPart` 对比连续和分段输入生成的完整 TPCK，
包含乱序、空条目、非对齐长度和跨 1 MiB 边界的两段数据。分别在两段的摘要和写入过程中取消，检查旧包和临时文件，再在原路径重试。
`CatalogCookTests.FullAndIncrementalStagesMatchStandaloneObjectsAndPreserveRequests` 用独立写入器输出核对完整对象字节，
覆盖带依赖的变更对象、保留对象、原有快照和调用方请求。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序的目标文件分别链接 `d3d0ed79` 和分段写入版的 `Tina.lib`。
每次启动独立进程，主线程固定到同一逻辑处理器，逐对交替执行顺序。工作集增量为进程峰值减去调用前的工作集，表中列出各版中位数。
直接写包在计量前准备好 3 个对象，合计 96 MiB 加 3 字节，仅测 `cookAndPublishCatalogPackage()`。
大图从原文件导入，使用空派生缓存、RGBA8 和完整 mip 链，计入解码、烘焙、写包、回读校验和状态提交。

| 操作 | 对数 | 原工作集增量 | 新工作集增量 | 降幅 | 原耗时 | 新耗时 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 直接写包 | 6 | 96.836 MiB | 0.836 MiB | 99.14% | 419.03 ms | 325.75 ms |
| 4096×4096 PNG 全量导入 | 4 | 172.309 MiB | 150.328 MiB | 12.76% | 2707.07 ms | 2776.79 ms |
| 3841×2881 JPEG 全量导入 | 4 | 114.230 MiB | 99.555 MiB | 12.85% | 1700.13 ms | 1470.99 ms |
| 同时全量导入上述两张图 | 4 | 284.967 MiB | 185.115 MiB | 35.04% | 4651.62 ms | 4518.43 ms |
| 保留 571×511 旧图，增量导入上述 PNG | 4 | 175.467 MiB | 152.344 MiB | 13.18% | 2837.10 ms | 2691.87 ms |

表中 22 对的工作集和提交内存峰值增量均下降。另测 1×1 关闭 mip 和 513×513 自动压缩各一对，工作集增量分别从 1.621 升至 1.625 MiB、
从 2.996 升至 3.008 MiB。测量时有并发编译，表中每项两版各有一半次数更快，未观察到稳定提速。未测 GUI 或 Release。

24 对的 AssetId 和载荷大小一致，24 对资源包、22 对派生缓存和 18 对状态文件逐字节一致。
18 对导入结果分别由另一版重开，36 次均为 `CleanReuse`，文件内容和修改时间不变。
全量和增量导入分别在计算包摘要、写入临时文件和回读校验时取消，6 次均未提交状态，已有缓存和基线保持不变。
回读时取消会留下完整的候选包，由调用方回收。6 次原路径重试的文件均与旧版逐字节一致，重开均为 `CleanReuse`。

#### 大图生成 mip 和写入 Catalog 时的内存峰值

`TextureMipChainTests.SynchronousCookBorrowsOnlyTheBaseAndMatchesTheOwnedChain` 覆盖 1×1、单行、单列、奇数及偶数边长，
检查同步生成时基础层的地址、其余层的存储量，以及写完后修改输入不会影响载荷和独立持有的 mip 链。
`Bc3ImportMatchesIndependentCompressionOfEveryOwnedLevel` 逐级比较整链压缩和单独压缩每一层的结果。
全量及增量写包后的对象读取、基线保留和取消检查由 `CatalogCookTests` 和 `SourceImportPipelineTests` 覆盖。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序的目标文件分别链接 `4aa7a4f1` 和优化后的 `Tina.lib`。
每项交替顺序测三对，每次启动独立进程，主线程固定在同一个逻辑处理器。使用空派生缓存、sRGB、线性过滤和完整 mip 链。
烘焙项调用 `cookTextureSource()` 并写入缓存。完整导入调用 `executeSourceImportPipeline()`，包含写包、映射校验和状态提交。
工作集增量取进程峰值 `PeakWorkingSetSize` 减去调用前的 `WorkingSetSize`。下表列出每版中位数，文件比对和重新打开均在计时外。

| 原图和操作 | 原工作集增量 | 新工作集增量 | 降幅 | 原耗时 | 新耗时 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 4096×4096 PNG，RGBA8 烘焙 | 244.76 MiB | 171.50 MiB | 29.9% | 2441.63 ms | 2468.99 ms |
| 同图，RGBA8 完整导入 | 257.59 MiB | 172.27 MiB | 33.1% | 3274.11 ms | 2789.50 ms |
| 同图，自动 BC3 完整导入 | 202.20 MiB | 139.04 MiB | 31.2% | 7735.60 ms | 6988.68 ms |
| 3841×2881 JPEG，RGBA8 完整导入 | 170.46 MiB | 114.19 MiB | 33.0% | 1426.77 ms | 1387.45 ms |

12 对的工作集峰值增量和进程提交内存峰值增量均下降。每项均有一对新版耗时更长，测量期间观察到其他编译负载，
不据此推断稳定的速度提升。小图的工作集增量有升有降。测量范围限于 Asset 同步管线，未覆盖 GUI 和 Release。

大图另加 1×1、1×777、255×257 PNG 的 21 组设置对照，覆盖 Point、Linear 色彩空间、显式和自动压缩及关闭 mip。
33 对的 AssetId 相同，93 组对应输出文件逐字节一致。两版各重开 24 组，均为 `CleanReuse`。另在 4096×4096 PNG 生成 mip
和自动 BC3 压缩期间分别取消一次，两次都没有写入缓存、候选包或状态。原路径重试后与旧版输出逐字节一致，重开均复用一个对象。
五个源文件的长度、最后修改时间和内容摘要保持不变。

#### sRGB 纹理生成 mip 链的耗时与输出一致性

`TextureMipChainTests.SrgbDownsampleMatchesTheTransferCurveForEveryInputByte` 将 256 个通道值分别和半透明蓝色混合，
用双精度 sRGB 曲线计算预期值，逐个检查降采样后的四个通道。性能对比另用同一份 RGBA8 数据及其无损 PNG，
分别计时 `buildTexture2DMipChainRgba8()` 和空派生缓存下的 `executeSourceImportPipeline()`。计时外比对所有层级和落盘文件，
检查同一批次第二次导入返回 `CleanReuse`。

2026-12-29 在 Windows x64、MSVC 14.50 上对比 `3b2d6c1e` 和复用 sRGB 解码表的版本。输入是含透明区域和渐变的
1024×1024 RGBA8 图，PNG 为 1,416,888 字节。两版均固定在同一逻辑处理器，每组每版预热一次，随后交替先后顺序测十对，
每次使用独立进程。下表为耗时中位数。首次导入选择 RGBA8，增量导入保留一张 8×8 PNG 并新增大图，采用编辑器的自动压缩设置。

| 操作 | `3b2d6c1e` | 复用解码表 | 耗时降低 | 新版更快 |
| --- | ---: | ---: | ---: | ---: |
| sRGB 完整 mip 链，单独编译 `/O2` | 70.56 ms | 16.77 ms | 76.24% | 10/10 |
| sRGB 完整 mip 链，Debug | 173.66 ms | 48.97 ms | 71.80% | 10/10 |
| PNG 首次导入，RGBA8，Debug | 259.80 ms | 118.61 ms | 54.35% | 10/10 |
| PNG 增量导入，自动 BC3，Debug | 481.05 ms | 339.81 ms | 29.36% | 10/10 |

线性纹理作为对照，生成 mip 链在 `/O2` 下从 7.88 ms 变为 7.75 ms，Debug 下从 47.01 ms 变为 47.23 ms，未见稳定变化。
另对比 1×1、单行、单列、奇数边长等 12 种尺寸的两种色彩空间，以及关闭 mipmap 和选择线性纹理时的 PNG 导入。
新旧版的 mip 数据、派生缓存、Catalog 包和状态文件逐字节一致，AssetId 相同，重复导入均可复用。
`/O2` 仅测独立编译的 mip 生成代码。导入计时使用两版正式 Debug 库，不含界面响应，也未测完整 Release 编辑器。

#### 增量导入时复用规范路径

使用同一份已导入的 PNG 基线，倒序请求整批来源，在路径中加入中文目录和可消去的 `..` 分量。分别验证全部复用和仅替换一张同大小图片。
核对原始请求路径、输出顺序、`UnitId` 和 `AssetId`，检查原包与原状态不变。分开测量探测阶段的规范化调用次数和未插入计时代码的管线总耗时。

`SourceImportProbeTests` 将首个来源指向缺失文件，验证公开接口仍优先拒绝后续描述中的错误路径、越界、非法 UTF-8、NUL 和重复标识，
即使包修订号变化也不能跳过校验。管线内部刚生成的两个描述若路径写法不同、规范后指向同一单元，也必须在读取文件前拒绝。

2026-12-29 在 Windows x64、MSVC Debug 上用 16 个目录中的 4096 张 1×1 PNG 对比 `3c94be55` 与复用规范路径的实现。
临时源码副本记录构造描述和复核路径两处的调用。预热后交替测四对，每批调用总数从 8192 次降至 4096 次，复核路径的中位耗时从 319.55 ms 降至 0。
含构造描述的整个探测阶段从 1864.00 ms 降至 1674.46 ms，四对中三对更快。

下表直接链接两版的 Debug 库，仅计 `executeSourceImportPipeline()` 的调用耗时。两种操作各预热一次，再交替先后顺序各测六对，取中位数。

| 操作 | `3c94be55` | 复用规范路径 | 耗时降低 | 新版更快 |
| --- | ---: | ---: | ---: | ---: |
| 整批复用 | 2001.49 ms | 1761.11 ms | 12.01% | 6/6 |
| 替换一张同大小图片 | 2402.40 ms | 2212.39 ms | 7.91% | 5/6 |

整批复用未写入新包或状态。单图替换均仅烘焙 1 项、复用 4095 项，两版写出的包和状态文件分别逐字节一致。
另在实际管线中使用不存在的来源根目录，确认有效请求报告读取失败，含越界路径、通过 `..` 或 Windows 大小写重复的路径、NUL、
非法 UTF-8 或无效纹理设置的请求优先报告配置错误，均未写入阶段文件。以上计时不含编辑器工作区事务和 UI。

计时后只调整了公开批量入口的异常捕获。用单独的测试进程向该入口传入空描述，在构造错误信息时让下一次分配失败，
确认返回 `AllocationFailed`，未注入故障时仍返回 `InvalidCatalogConfig`。重新链接后 9 项 `SourceImportProbeTests` 全部通过。

#### Editor 批量导入的来源探测

在已有 4096 张 PNG 的项目里替换一张图，再按逆序请求所有来源。分别计量从发起到解锁的整批时间、
`probeSourceImportUnits()` 的耗时、工作区最慢的一次更新，以及后台事务 `commit()` 本身的耗时。
检查两次请求分别重烘焙 1 项和 0 项，逐一核对路径、AssetId、映射下标、选中项、发布后的项目锁和重开结果。

同一批次中，仅连续使用相同根目录的探测可复用已解析的路径。切换根目录时重新解析，单独调用不继承上批结果。
用多个根目录、无效描述和源文件内容变化检查复用边界。每个文件仍须验证打开后的实际路径和内容，
glTF 外部依赖仍限制在实际打开的主文件目录内。契约不匹配时应直接报告变更，不能要求源文件存在。

2026-12-29 在 Windows x64、MSVC Debug 下对比 `35c6923e` 与批内复用根目录的实现。临时程序通过 EngineHost、Headless Platform 和 Null Render
执行工作区导入事务。两版使用独立项目和 APPDATA，16 个目录下的 4096 张 4×4 PNG 在测试前逐字节一致。预热后交替执行四对，每轮重开项目，
先替换单图，再将全部来源和导入单元逆序提交。两版都只在探测函数外计时，未完成时轮询间请求休眠 1 ms。

下表为每版四次采样的中位数，单位为 ms。单次更新只计 `updateSourceImport()`，后台清理可与工作区更新并行。

| 操作 | 计时范围 | `35c6923e` | 批内复用根目录 | 变化 |
| --- | --- | ---: | ---: | ---: |
| 单图替换 | 来源探测 | 3487.80 | 1903.63 | −45.42% |
| 单图替换 | 发起到解锁 | 8603.14 | 7432.49 | −13.61% |
| 单图替换 | 批内最慢更新 | 13.09 | 19.93 | +52.27% |
| 单图替换 | 后台清理 | 10.32 | 12.07 | +16.97% |
| 逆序复用 | 来源探测 | 3323.78 | 1771.64 | −46.70% |
| 逆序复用 | 发起到解锁 | 12197.72 | 11827.00 | −3.04% |
| 逆序复用 | 批内最慢更新 | 10.61 | 10.23 | −3.56% |
| 逆序复用 | 后台清理 | 3.87 | 4.53 | +16.90% |

两种操作的来源探测均在四对采样中全部缩短，发起到解锁各有三对缩短。新版第四对单图替换的发布更新耗时 198.51 ms。
第三对逆序复用的后台清理耗时 1612.22 ms，发布后又经过 105 次更新才解锁，该批最慢更新为 10.54 ms。
两次延迟的原因尚未确定。未测桌面绘制或输入延迟。

8 轮共 16 批的重烘焙数、映射、选中项、锁和重开检查均符合预期。增量构建 `tina_asset_tests`、`tina_editor_app_tests` 和 `tina_editor_desktop` 成功。
资源测试筛选 `*SourceImport*:*SourceProbe*` 通过 22/22，EditorApp 通过 41/41。临时程序另通过 11 项检查，覆盖根目录 A/A/B/A 切换、
同大小文件替换、跨批与单项调用、根目录缺失、描述校验顺序、重复 ID、空集合和导入契约或 Catalog 修订不匹配。

#### 批量导入的输出映射

先导入一批 PNG，再逆序请求并替换其中一张。分别计量 `collectUnitOutputsFromCandidate()` 和整个 `executeSourceImportPipeline()`。
只在计时区间外检查每项的原始路径、UnitId、AssetId、类型和新 Catalog 中的对象。确认只重烘焙变更的单元，未变更的来源保持原有标识。
另检查首次导入、所有单元都变更、部分移除、全部移除和干净复用。重烘焙项排在请求开头时也必须按请求顺序返回。

2026-12-29 在 Windows x64、MSVC Debug 上对比 `4252d787` 和复用本批探测标识的实现。临时程序给两版管线加相同的计时和描述构建计数，
链接同一份 Tina 库。16 个目录的 4096 张 4×4 PNG 共用一份只读基线，最后一张换成同大小的新图，逆序请求全部来源。
每次在独立进程和新阶段目录中运行。两版各预热一次，再交替先后顺序测四对。下表是中位数，单位为 ms。

| 范围 | `4252d787` | 复用探测标识 | 耗时降幅 |
| --- | ---: | ---: | ---: |
| 从合并候选生成输出映射 | 549.72 | 37.90 | 93.11% |
| Asset 同步导入管线 | 3665.68 | 3019.24 | 17.64% |

两项计时在四对中均缩短。管线内 `makeProbeDesc()` 每批调用从 8192 次降至 4096 次，其中输出映射阶段从 4096 次降至 0 次。
采样时另一个工作树在编译，整批差异包含机器负载波动。计时不含工作区事务、资源面板和指针发布，不与编辑器从发起到解锁的耗时直接比较。

含预热的 10 次替换均只重烘焙 1 项、复用 4095 项。两版生成的 `catalog.pck`、`state.tmeta` 和逐项映射记录分别逐字节相同，
仅被替换的纹理相对于基线改变了内容。重开新阶段后复用全部 4096 项。另通过 7 个小批次场景，覆盖重复来源拒绝、固定 AssetId 和精灵表多输出等情况。
增量构建 `tina_asset_tests`、`tina_editor_app_tests`、`tina_editor_desktop` 成功。资源筛选 `*SourceImport*:*SourceProbe*` 通过 22/22，EditorApp 通过 41/41。

#### Editor 导入指针后台发布

在独立项目中导入 PNG 并替换其中一张。在 live Catalog 切换后延迟写入 `active-catalog.path`，分别记录切换时的工作区更新、后台保存、收取保存结果和整批耗时。
等待时应能持续轮询，项目锁仍由本批次持有，取消和再次提交均无效。核对完成计数、实际重烘焙数量、重开后的来源和 AssetId。干净复用不写指针。

阻止指针替换，检查旧指针和新预览、自动重试间隔以及手动重试。替换副本或候选文件应阻止重试，恢复后仅保存一次，无需再烘焙或切换 live Catalog。
分别在保存中、写入成功尚未轮询、写入失败时退出，检查等待、成功不重写、补写和失败回滚。

2026-12-29 在 Windows x64、MSVC Debug 上对比 `38063595` 与后台发布实现。临时程序使用 EngineHost、Headless Platform、Null Render，
初始化工作区文档、层级和预览绑定后直接调用 `updateSourceImport()`。两版各自首次导入 16 个目录中的 4096 张 4×4 PNG，随后每轮重开并替换一张图，
交替执行四对普通保存、两对在指针发布函数入口额外等待 200 ms 的保存，最后各做一次未修改来源的复用。更新间请求休眠 1 ms。

下表是每组中位数，单位为 ms。最慢更新只计工作区导入更新。指针发布包含保存前的复核与原子写入，新版中它与工作区更新可并行。

| 条件 | 计时范围 | `38063595` | 后台发布 |
| --- | --- | ---: | ---: |
| 普通保存 | 批内最慢更新 | 13.67 | 11.38 |
| 普通保存 | 指针发布 | 4.65 | 6.82 |
| 普通保存 | 发起到解锁 | 8262.59 | 8042.15 |
| 额外等待 200 ms | 批内最慢更新 | 223.58 | 10.25 |
| 额外等待 200 ms | 指针发布 | 212.91 | 212.39 |
| 额外等待 200 ms | 发起到解锁 | 8997.38 | 9055.37 |

普通保存的最慢更新有三对缩短，一对从 15.36 增至 16.16。指针发布本身四对都变慢，整批只有两对缩短。两对额外等待都未阻塞新版工作区，
整批各有一次变快和变慢。旧版在切换当次更新内完成保存，新版另一次更新收取结果并启动清理，普通保存时这次更新的中位数为 0.30 ms。
12 次替换均只重烘焙 1 项，两个复用批次均未重烘焙或发布指针。已检查映射、选择、锁和重开。人为等待只用于验证保存对工作区的影响，
上次 198.51 ms 的自然延迟没有复现，原因仍未确定。未测桌面帧率与输入延迟。

`tina_editor_app_tests` 和 `tina_editor_desktop` 增量构建成功，EditorApp 通过 41/41。临时程序另通过 12 个场景。
暂停发布时 200 次轮询合计 0.12 ms，迟到取消、重复提交和重试未启动第二次写入。用 Windows 文件共享限制阻止指针替换，自动重试在约 1013 ms 后启动。
另检查手动重试、70 个外部副本的重试与超时复核、候选状态文件缺失、任务启动失败时同步保存和干净复用。
退出覆盖正在保存、成功尚未收取、失败后补写成功和持续失败回滚。等待 200 ms 的保存中退出耗时约 221 ms，重开读取已发布版本。

#### Editor 导入发布后的后台清理

使用独立项目对照单图替换和干净复用。分别记录发布或确认复用的工作区更新、批内最慢更新、收回事务的更新和从发起到解锁的整批耗时。
后台清理可能跨过多个更新，不能用最后一次更新代替发布耗时。核对提交次数、实际重烘焙数、来源映射和重开结果。

在发布后暂停清理，检查新资源已生效、项目仍锁定、工作区轮询可以返回，迟到的取消不会撤销提交。分别验证正常结束、清理期间退出、
发布受阻后重试及退出补写。核对固定 Cooked 包、旧来源及其编辑快照、未知文件和所有权凭据。阻止日志移除后检查错误统计与重开恢复。

2026-12-29 在 Windows x64 上使用 MSVC Debug 对比 `61b6fff3` 与本次实现。临时程序使用真实 EngineHost、Headless Platform、Null Render 和工作区导入事务。
两个版本各用独立项目，在 16 个目录内放置 4×4 PNG。每种规模各预热一轮，再交替执行四对。每轮重开项目，先替换一张图片，再将全部来源和导入单元逆序提交。
单图替换只重烘焙一项，逆序复用的重烘焙数为零。两种操作均核对来源路径、AssetId、映射下标、选中项、项目锁和重开结果。

下表为旧版 / 新版的中位数，单位为 ms。单次更新只计 `updateSourceImport()`。整批从发起导入计到项目解锁，未完成时两次轮询之间请求休眠 1 ms。

| PNG 数量 | 操作 | 发布或确认复用的更新 | 批内最慢更新 | 最后一次更新 | 整批 |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1024 | 单图替换 | 19.21 / 8.84 | 19.21 / 8.84 | 19.21 / 0.13 | 1687.65 / 1661.29 |
| 1024 | 逆序复用 | 10.38 / 7.63 | 10.38 / 7.63 | 10.38 / 0.11 | 2757.07 / 2649.49 |
| 4096 | 单图替换 | 19.39 / 16.89 | 19.39 / 16.89 | 19.39 / 0.23 | 7476.60 / 7598.39 |
| 4096 | 逆序复用 | 20.23 / 11.21 | 22.07 / 11.21 | 20.23 / 0.19 | 11603.10 / 11638.45 |

新版在发布或确认复用后再经过 1～2 次更新收取结果。4096 张图逆序复用的四对采样中，批内最慢更新均缩短。
4096 张图的单图替换整批在四对采样中均增加，中位数增加约 1.63%。本次对照只测导入更新和整批耗时，未测桌面输入延迟或渲染帧率。

增量构建 `tina_editor_app`、`tina_editor_app_tests` 和 `tina_editor_desktop` 成功，已有 EditorApp 测试通过 41/41。另用临时程序通过 17 项专项场景，
覆盖后台暂停时的非阻塞轮询与锁持有、迟到取消、同步回退、落盘重试、退出等待及补写或回滚、干净复用、新旧指针冲突、
未知文件及其他归属凭据的保留、日志受阻后重开、改名后保持 AssetId 和 Prefab2D 编辑保留。暂停时单轮 200 次轮询合计约 0.04～0.08 ms。
未启动图形编辑器或 sample。

#### Editor 导入结果后台校验

用已有项目替换单张 PNG，检查只重新烘焙一个单元。再以相反顺序提交原有单元，检查干净复用。
两种模式分别核对 Ready 的 Catalog 根、状态文件、来源路径、AssetId 和映射下标。比较同一批数据在新旧版本中，从 Running 切换到 Ready 的那次
`poll()`、所在工作区更新、最后一次更新和整批耗时。分帧复核可能让接收结果和发布分属两帧。

让导入线程返回错误的模式、统计、来源、输出或副本归属，确认没有 Ready 候选，错误在调用 `dismissFailure()` 前可读，用户原件保留且本批副本回滚。
分别在后台运行中、结果已完成但尚未接收、Ready 等待提交时取消。检查取消优先、回滚后可重新导入，文件变化仍会阻止发布。

2026-12-29，Windows x64、MSVC Debug。临时程序使用真实 EngineHost、Headless Platform、Null Render 和工作区导入事务。
两版共用带分段计时的工作区目标文件，分别链接 `0ff1d119` 和本次 EditorApp 库。独立项目各用 16 个目录存放 4×4 PNG，每种规模各预热一轮，再交替执行四对。
每轮重开项目，先只选择一张已修改的图片，再将单元与全部来源逆序提交。两次都逐项检查来源、AssetId、映射、列表选择和事务状态。
下表为旧版 / 新版中位数，单位为 ms。`poll()` 包含接收结果时的线程汇合，整批从发起请求计到工作区确认完成，更新之间请求休眠 1 ms。

| PNG 数量 | 操作 | 接收结果的 `poll()` | 接收结果的工作区更新 | 最后一次工作区更新 | 整批 |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1024 | 单图替换 | 0.307 / 0.049 | 18.54 / 16.63 | 18.54 / 16.63 | 1663 / 1776 |
| 1024 | 逆序复用 | 0.263 / 0.035 | 3.40 / 3.55 | 10.41 / 10.04 | 2751 / 2853 |
| 4096 | 单图替换 | 1.013 / 0.032 | 25.31 / 24.30 | 25.31 / 24.30 | 8516 / 7757 |
| 4096 | 逆序复用 | 0.838 / 0.054 | 4.18 / 5.12 | 16.13 / 18.25 | 13271 / 11821 |

单图替换只重烘焙一个单元，接收与提交在同一次更新中完成。干净复用时两版都继续复核文件，分别再用 15 和 63 次更新完成。
16 对中有 15 对的接收轮询缩短，4096 张逆序复用最后一对为 0.97 / 1.40 ms。1024 张单图替换的整批耗时四对都增加，4096 张逆序复用的最后一次更新有三对变慢。
本次仅确认接收结果阶段的中位耗时下降，整批和完整更新未见稳定改善。未测桌面绘制或输入延迟。

4096 张单图替换时，新版每轮把候选阶段准备与核验、旧指针检查、发布、事务收尾、旧阶段清理五段相加，中位数 20.39 ms，逐轮占最后一次更新的比例中位数为 84.25%。
这些计时包含文件操作和相关逻辑。同组 `applyCatalogSnapshot()` 所在段和预览重建段的中位数分别为 1.92 和 0.84 ms。

`tina_editor_app_tests` 通过 41/41，无跳过。两版各执行 17 项独立检查。11 种无效结果均被拒绝，原件保留且可重试。
等待工作线程退出后、首次轮询前检查项目副本，旧版 11 项仍在，新版 11 项已回滚。另覆盖运行中取消、成功或失败尚未接收时取消、Ready 取消、
干净复用路径与文件变化复核、非工作区线程轮询拒绝和工作线程错误长度限制。

#### Editor 导入提交后释放旧数据

在已有项目中只替换一张 PNG，确认只重新烘焙一个单元，检查所有 AssetId、来源路径与列表选择。用同一批来源逆序请求干净复用，
检查资源列表仍在使用且来源下标更新。分别统计最后一次 `updateSourceImport` 的耗时、请求到完成的总耗时和完成后等待旧数据释放的时间。
交替运行相同配置和素材的新旧版本，对照旧资源列表、来源映射、单元和重试请求的释放开销。单独验证小批量、回收任务仍忙、
Catalog 切换等待、发布失败重试、取消和退出。确认后台任务只接管已替换的数据，重试请求在发布成功前仍可用。

Windows x64、MSVC Debug 下用临时程序分别链接 `d40704f6` 和本次 EditorApp 库。使用真实 EngineHost、Headless Platform、Null Render 和独立项目，
每个项目在 16 个子目录中导入 4×4 PNG 并预热。每种规模各做四对测量，交替先后顺序。每轮重开项目，替换单张图片，再逆序请求全部来源。
轮询之间请求休眠 1 ms，完成后立即在验证程序中等待回收结束，随后逐项检查。测量时同机有另一个工作树在编译，耗时受并发负载影响。
下表为中位数，单位为毫秒。整批经过时间截至工作区完成提交，不含额外等待。

| PNG 数量 | 操作 | 原最后一次调用 | 新最后一次调用 | 新版额外等待回收 | 原整批经过时间 | 新整批经过时间 |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1024 | 单图替换 | 43.16 | 41.03 | 5.37 | 3561.24 | 3447.40 |
| 1024 | 逆序干净复用 | 16.40 | 10.24 | 3.36 | 3446.90 | 3029.06 |
| 4096 | 单图替换 | 62.64 | 36.57 | 21.40 | 10816.01 | 11070.00 |
| 4096 | 逆序干净复用 | 16.51 | 10.42 | 8.93 | 8559.41 | 8567.91 |

另外用项目数据的独立副本测量原同步释放和新任务派发的主线程耗时。每轮先预热一次再测五次，每版每种规模共 20 次，排除构造副本、后台析构、磁盘和预览操作。
1024 张时中位数从 5.26 降到 0.10 ms，4096 张时从 16.64 降到 0.10 ms。后者原资源列表、映射、单元和重试请求各自的释放中位数为 7.28、4.28、2.38 和 2.46 ms。
4096 张单图替换和两种规模干净复用的最后一次调用在四对测量中均缩短。1024 张单图替换有两对变慢，整批耗时未见一致改善。未测真实桌面帧率和输入延迟。

`tina_editor_app_tests` 通过 41/41。独立验证用 MSVC Debug CRT 跟踪旧列表、映射、单元和重试请求各自拥有的路径字符串。
127 项时四者都在主线程释放，128 项时都在后台释放。逆序复用保留资源列表，回收任务被占用时就地释放。
连续两次 `CatalogReloadBusy` 保留两份数据。Ready 取消、来源被改写后拒绝和重试均通过。锁住发布指针使写入失败，旧列表和映射先在后台释放，
恢复后重试只释放旧单元和重试请求，未再次切换 Catalog。退出时等待回收、补写指针和重新打开项目均通过。

#### Editor 导入来源索引与批次状态

用已有多张图片的项目分别执行单图内容替换、顺序改变的干净复用和取消。逐项核对 AssetId、来源单元下标、文件路径和状态，检查等待时旧映射仍可用，
提交后接管候选索引，取消后旧索引恢复已提交状态。覆盖一个来源生成多个输出、移除部分或全部单元、来源变化导致提交失败与修复后重试。
记录工作区完成提交或取消的那次 `updateSourceImport` 耗时，另计从发起请求到完成的经过时间。对照时使用同一构建配置、素材、轮询间隔和项目规模。

Windows x64、MSVC Debug，临时程序分别链接 `0e941bc0` 和本次 EditorApp 库，使用 Headless Platform、Null Render 和真实项目导入事务。
两版各用独立项目，在 16 个子目录中导入 4×4 PNG 后各预热一轮。正式测量每轮重开项目，交替先后顺序，1024 张执行六对，4096 张执行四对，更新之间请求休眠 1 ms。
每轮先替换一张 PNG，确认只重烘焙一个单元，再逆序请求全部来源并确认复用，最后重新请求原顺序并在 Ready 时取消。每步都检查所有来源与状态。
下表为中位毫秒数。取消场景在启动导入线程后直接轮询服务，收到 Ready 后再通过工作区请求取消。整批时间包含等到 Ready 的时间，最后一次调用仅覆盖取消收尾。

| PNG 数量 | 操作 | 原最后一次调用 | 新最后一次调用 | 原整批经过时间 | 新整批经过时间 |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1024 | 单图替换 | 33.24 | 33.39 | 2389.47 | 2375.42 |
| 1024 | 逆序干净复用 | 13.48 | 11.69 | 2056.13 | 2068.70 |
| 1024 | Ready 取消 | 3.88 | 0.82 | 2105.62 | 2009.20 |
| 4096 | 单图替换 | 52.98 | 40.65 | 9470.97 | 9620.15 |
| 4096 | 逆序干净复用 | 29.65 | 15.78 | 7396.33 | 7555.87 |
| 4096 | Ready 取消 | 15.82 | 2.35 | 7827.83 | 7679.39 |

另将相同输出移出工作区后，单独计量接管输出、更新来源索引和确认状态的主线程开销。每轮预热两次再测 15 次，不含后台排序、旧输出对象析构、文件操作和预览更新。
1024 张每版 90 次，中位数从 2.8603 ms 降到 0.0084 ms。4096 张每版 60 次，中位数从 12.3769 ms 降到 0.0127 ms。

4096 张干净复用的预热轮最后一次调用为 25.98 / 29.04 ms，重开项目后四对均下降。两种规模的取消收尾耗时均下降。
单图替换波动较大，1024 张时最后一次调用为 23.16～45.99 / 21.88～39.69 ms，4096 张时为 37.68～222.38 / 31.33～66.05 ms。
未观察到单图替换和整批经过时间的稳定改善，未测桌面绘制和输入延迟。

`tina_editor_app_tests` 通过 41/41。另通过 12 项工作区检查，覆盖初次导入、逆序复用、两次 `CatalogReloadBusy`、Ready 取消、来源变动拒绝及重试、改名、
四切片图集、部分移除、发布前磁盘指针缺失后重试、清空与预检取消。等待期间保留原索引，发布重试沿用已安装的索引，未再次切换 Catalog。

#### Editor 后台构建导入资源列表

用同一批 PNG 在独立项目中执行完整导入，记录工作区收到 Ready 后至完成发布的各次 `updateSourceImport` 调用，单独记录发生 Catalog 切换的那次调用和整批经过时间。
`sourceImportCatalogCommitTiming` 只覆盖 `applyCatalogSnapshot`，无法反映之前构造列表的开销。对照两版时保持工作区、图片、构建配置和轮询频率相同。
检查 Ready 的候选条目与同步打开相同项目时的文件名、相对目录、依赖和编辑资源名称一致。等待期间修改筛选和搜索，核对逻辑选择、已删除项的回退以及空列表。
分别检查发布前取消、来源变化导致的拒绝、重新导入与 `CleanReuse`。取消或拒绝后原列表和已发布的指针保持有效，干净复用不创建替换的 Project Assets 列表。

Windows x64、MSVC Debug 下，临时程序使用 Headless Platform 和 Null Render，分别链接 `6c78eed3` 与改动后的 EditorApp 静态库。
每次从空项目开始，导入 Source 下 16 个子目录里的独立 1×1 PNG。工作区在两次更新之间请求休眠 1 ms。计时结束后同步重建列表，逐项核对全部描述和依赖。
两版各预热一次，正式跑三对，交替安排先后顺序。下表单位为毫秒，取中位数。提交调用包括最后一批文件复核、切换、预览更新和发布。
Ready 占用是首次收到候选至发布完成的工作区调用耗时之和，含提交调用。整批经过时间从发起导入到发布完成，包含后台处理和轮询等待。

| PNG 数量 | 原提交调用 | 新提交调用 | 原 Ready 占用 | 新 Ready 占用 | 原整批经过时间 | 新整批经过时间 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 | 61.70 | 20.82 | 73.25 | 32.20 | 908.83 | 805.62 |
| 1024 | 298.61 | 25.68 | 371.18 | 90.00 | 3791.45 | 3562.99 |

1024 张时，提交调用中位耗时下降约 91%。同期 `applyCatalogSnapshot` 单独计时为 0.44 / 0.51 ms，两版整批经过时间范围有重叠。
另用 4096 张各跑一次验证容量边界，两版均经 64 次 Ready 更新完成发布，提交调用为 878.92 / 38.92 ms。该组只有一对数据。
这些数字只反映上述项目的工作区调用和导入耗时，无法推断 GPU 绘制、输入延迟或其他素材的整批提速比例。

`tina_editor_app_tests` 通过 41/41。另分批通过 16 项工作区检查。让一次手动 GPU 上传保持未完成，连续两次触发 `CatalogReloadBusy`，
期间换选资源并修改搜索和筛选，候选条目地址保持不变，提交后保留隐藏的逻辑选择。另覆盖发布前取消与副本回收、来源变动拒绝与重试、
移除所选项和清空来源、中文图集四个切片的标签与依赖、合并 Prefab2D 的名称和目录、项目重开，以及元数据无效时回滚和修复后重试。

#### Editor 后台导入事务准备

从路径预检返回到启动导入线程，分别测量工作区发起事务准备、未完成时的非阻塞轮询、取回结果并启动线程的耗时。
将这几段工作区占用和包含调度及轮询等待的经过时间分开记录。用同机相同目录和请求对照同步准备，覆盖 256、4096 条路径和有无诊断输出。
单独核对路径预检结束前取消、准备中取消、已改名尚未取回结果时取消或退出。此时不得启动复制，已有 Catalog 保持可用。
检查旧指针变化、项目锁不可用及请求校验失败时的阶段回收与重试。若改名回滚时原路径被占用，应保留双方文件和事务锁，移走冲突文件后可恢复。
真实导入应发布新 Catalog，重命名后维持 AssetId，导入状态索引应能关联正确的来源。

Windows x64、MSVC Debug 实测使用改动前保留的 `c0efffe1` 静态库和本次增量构建的 EditorApp 库。两版均由临时程序在 Headless Platform 和 Null Render 下调用真实工作区入口。
每组一半为已有单元，一半为新选择的外部文件，使用同一批独立的 1×1 PNG。前四组不注入输出映射，最后一组为每个已有单元构造一个输出，单独观察导入状态索引的成本。
每组各预热一次，交替跑三对。计时从预检已完成、工作区尚未取回结果时开始，到正式启动导入线程为止。随后立即取消并等待回滚。
工作区占用为单批各次 `updateSourceImport` 调用耗时之和，经过时间包含后台调度和轮询间隔。表内单位为毫秒，单次峰值取最大值，其余取中位数。

| 路径数 | 诊断输出 | 模拟输出数 | 原工作区占用 | 新工作区占用 | 新单次峰值 | 原经过时间 | 新经过时间 |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 | 关闭 | 0 | 9.8733 | 0.2463 | 0.1525 | 9.8738 | 11.4092 |
| 256 | 截图和报告 | 0 | 8.2873 | 0.2636 | 0.1759 | 8.2879 | 10.7647 |
| 4096 | 关闭 | 0 | 14.4393 | 0.3529 | 0.3767 | 14.4406 | 27.8786 |
| 4096 | 截图和报告 | 0 | 13.6009 | 0.3712 | 0.3723 | 13.6013 | 20.2909 |
| 4096 | 关闭 | 2048 | 181.2020 | 0.8902 | 1.0079 | 181.2030 | 195.4220 |

4096 条路径且无模拟输出时，工作区占用减少约 97%，启动线程前的经过时间增加约 7～13 ms。最后一组波动较大，旧版单次耗时为 35.97～602.83 ms。
测量未覆盖整批烘焙、绘制或用户输入延迟。已有 `tina_editor_app_tests` 通过 41/41。另分批验证了 15 个场景，包括两阶段取消、项目锁冲突、改名回滚受阻、退出、失败重试和请求归属。
在已有来源包的测试项目里发布 Prefab2D，取消新导入后两份指针和阶段数保持不变。再次导入 PNG 后编辑快照保留 Prefab2D，重新解析项目可读到两个来源单元和对应的编辑快照。

#### Editor 后台导入路径检查

在隔离的设置目录和测试项目中分开测量发起请求、未完成时的单次轮询、后台路径检查和检查后的事务启动。
使用真实的独立 PNG，一半为已有单元，一半为新选择。分别关闭诊断输出和同时指定截图与报告，观察工作区线程等待时间。
发起后立即销毁选择列表，确认请求仍有效。预检期间应处于 Preparing，不能创建阶段、获取项目锁或更改原文件名。
预检未完成时取消、完成尚未取回时取消，都应保留现有 Catalog 和原文件。取消批次中最后一个输入与输出冲突时也要保护对应输出。
无项目时先选择冲突文件，确认没有创建临时项目。再用安全文件，激活项目前改变链接指向，确认第二次检查能阻止导入。
在预检期间请求退出，检查未完成时不得保存设置或诊断输出。重试、空集合移除和自动发现仍沿用各自的输入与来源标记。

Windows x64、MSVC Debug 增量构建后，已有 `tina_editor_app_tests` 通过 41/41。另用临时程序链接同一份 EditorApp 库，分批通过 15 个工作区场景。
覆盖请求所有权、取消、退出、输出冲突、重试和临时项目激活前后链接改指。真实 PNG 经过复制、烘焙和 Catalog 发布，
取消改名保留原文件，成功改名保留 AssetId，移除最后一项后发布空 Catalog 并保留源文件。
验证使用隔离的设置目录和空渲染设备。设置写入核对了文件内容，截图和报告只检查了保护标记，未运行图形窗口。

性能对照在同一版本中同步调用 `validateEditorSourceImportPaths`，后台组调用 `startSourceImport` 和 `updateSourceImport`。
每组使用独立的 1×1 PNG，预热一次，交替执行两种方式各三次。表中单位为毫秒，未完成轮询取最大值，其余取中位数。

| 文件数 | 诊断输出 | 同步路径检查 | 后台请求发起 | 发起至取回前经过时间 | 未完成轮询峰值 | 取回结果并启动事务 |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 256 | 关闭 | 51.2058 | 0.1752 | 70.0626 | 0.0526 | 8.6041 |
| 256 | 截图和报告 | 73.8865 | 0.2984 | 77.7025 | 0.0578 | 8.5033 |
| 4096 | 关闭 | 1579.6068 | 3.0725 | 1327.5554 | 3.2449 | 22.8374 |
| 4096 | 截图和报告 | 2604.7388 | 3.3020 | 1903.1261 | 0.4476 | 33.7738 |

经过时间包含后台调度及轮询间隔。4096 项发起请求占用工作区线程的时间比同步检查减少约 99.8%。
该次测量时，取回结果并启动事务仍在工作区线程执行，启用诊断输出时有一次达到 91.9453 ms。后续优化见[后台导入事务准备](#editor-后台导入事务准备)。
测量在导入事务启动后立即取消并等待回滚，未测量整批复制、解码、压缩、Catalog 切换或绘制的总耗时。

#### Editor 批量导入路径检查

使用隔离的设置目录，在同一批次中选择独立的报告目标和设置文件，调换顺序再试。两种顺序都应拒绝导入，
保留首个错误，并同时禁止写入设置和诊断输出。只命中一类时，另一类仍可写入。检查已有单元与新选路径混合、
无项目时仅选择外部文件、上级目录、路径别名和空集合。重试前改变链接指向，确认重新检查且不会清除之前的冲突标记。

2026-12-28，Windows MSVC Debug，EditorApp 41/41 通过，无跳过或禁用。另用临时程序分别链接 `19710a98` 和新版 EditorApp，
旧版沿用原有逐条检查循环，新版直接调用 `validateEditorSourceImportPaths()`。21 个场景涵盖上述检查、真实符号链接、
Windows 大小写、无效 UTF-8 和内嵌 NUL。旧版在两种选择顺序和跨已有单元与新选文件的混合批次中均漏记第二类冲突。
新版三种情况均同时设置两类保护标记，之后检查独立文件成功且不会清除标记。对照只检查返回值与保护标记，未启动图形工作区或执行退出写入。

两种规模各用一半已有单元和一半新选文件，均为独立的 1×1 PNG。按旧版、新版、新版、旧版顺序执行，
每次各配置预热一次，再交替测量三次。下表为各配置六次路径检查的中位毫秒数，包含工作区线程的路径解析和比较。

| 文件数 | 诊断输出 | 旧版（ms） | 新版（ms） | 耗时降低 |
| ---: | --- | ---: | ---: | ---: |
| 256 | 无 | 167.68 | 74.82 | 55.4% |
| 256 | 报告 | 345.75 | 91.46 | 73.5% |
| 256 | 截图和报告 | 456.50 | 118.59 | 74.0% |
| 4096 | 无 | 2530.56 | 978.91 | 61.3% |
| 4096 | 报告 | 5457.13 | 1408.50 | 74.2% |
| 4096 | 截图和报告 | 7533.43 | 1624.80 | 78.4% |

4096 个文件同时配置截图、报告和设置时，正常批次的路径解析次数由 24576 次降到 4099 次。
同期 Windows 进程的 `OtherOperationCount` 增量从 442368 降到 73782，该计数包含非读写操作，不能当作物理磁盘读取次数。
机器负载随时间波动，测量不含复制、cook、Catalog 切换或绘制。此表记录切换到后台检查之前的同步耗时。

#### Editor 选中原文件的提交复核

用 `tina_editor_app_tests.exe --gtest_filter=*SelectedSource*` 检查 Source 原文件在不同阶段发生变化时的处理。
在真实 PNG 完成后台处理后，用大小和修改时间相同的另一份文件替换原图，确认服务拒绝旧候选，用户文件留存且本批新副本已回滚。
已导入的图片再次选中并命中 `CleanReuse` 后，删除原文件，确认 Ready 复核拒绝该结果。混合选择中检查 64 项分帧边界、重复路径和复用目标。
切换 live Catalog 后修改原图，落盘重试只能继续检查副本，退出仍要保留用户替换的文件。

2026-12-28，Windows MSVC Debug。用提交 `6731a58e` 的 EditorApp 库和对应头文件运行前两项服务用例，旧版在替换后仍进入 Ready，
并通过了原图缺失时的缓存复核。修复后 EditorApp 41/41 通过，无跳过或禁用。两个场景均返回 I/O 错误，替换文件、外部原图和已提交的导入记录保留。
混合批次的 67 条路径对应 65 个文件，前后两次分别检查 64 项和 1 项。模拟切换完成后只复核 2 份副本，能识别复用目标的修改。
测试覆盖真实文件、PNG 导入服务与分帧复核接口，未启动图形工作区或注入真实磁盘写入故障。

#### Editor 扫描期间切换导入清单

使用 `tina_editor_app_tests.exe --gtest_filter=EditorSourceImportServiceTests.Watch*` 覆盖自动扫描与手动导入的交叉时序。
在 Source 中放入两张 PNG，让导入服务为其中一张生成新清单。在旧清单下发起扫描，取回结果前切换到新清单。
另一个用例在自动导入暂停时请求手动补扫，随即把已损坏的旧清单切换到有效状态。

2026-12-28，Windows MSVC Debug。同一份新增用例与修改前的 `EditorSourceWatch.obj` 链接时，两项均复现问题。
第一项等待 5 秒仍未收到另一张图片，第二项返回旧清单的文件头截断错误。改动后 EditorApp 38/38 通过，无跳过或禁用。
新增列表只包含第二张图片，增量导入只重新处理 1 个单元，最终保留 2 个单元的输出。移出再原样放回首张图片后触发复查，
没有再次新增。暂停期间的手动补扫按新清单返回。以上验证使用真实文件与后台服务，未启动图形界面。

#### Editor 长帧报告验证

用 `tina_editor_app_tests.exe --gtest_filter=EditorFrameProfileTests.*` 核对模拟时间被截短、缩放或暂停时的真实间隔，
并回读 JSON 检查峰值与阶段耗时来自同一帧。未呈现时不应沿用上一条设备记录。
导入结算所在帧要等下一次更新才能采到完整间隔，因此验证导入报告时应给结算后留出更新帧。
历史取消记录的 517 ms 来自外部计时，无法通过旧报告还原其阶段耗时。

2026-12-28，Windows MSVC Debug，`tina_editor_app_tests.exe` 通过 36/36，无跳过或禁用项。
向模拟时钟依次输入 517、20、15 ms，分别使用默认倍率、半速和暂停。模拟步长为 250、10、0 ms，
报告保留了全部三个真实间隔，平均 184 ms，峰值 517 ms，截短 1 帧。

用隐藏窗口的 Vulkan 工作区探针在三个独立项目中各导入一张 64×64 RGBA PNG。三次均保留原图、
提交一个资源，载荷均为 21,932 字节。按 Runtime 逐帧记录复算整体及导入前、中、后的统计，结果与 JSON 一致。

| 采样条件 | 运行帧数 | 真实峰值 | 模拟时钟峰值 | `clampedFrames` |
| --- | ---: | ---: | ---: | ---: |
| 无主动延时 | 32 | 1256.6125 ms | 250 ms | 6 |
| 每帧请求延时 300 ms | 10 | 1177.6206 ms | 250 ms | 10 |
| 关闭性能分析 | 8 | 未采样 | — | 0 |

无主动延时组导入前、中、后分别采到 1、2、29 个间隔。最长间隔对应 Runtime 第 1 帧（从 0 计数），
其中导入更新 120.0752 ms、UI 更新 397.3888 ms、呈现调用 470.1542 ms。关闭分析时各阶段计时和样本数均为零。
本机采样期间负载较高，这些读数仅用于核对计时和帧号，不能用来判断性能提升或推断历史卡顿的原因。

首次增量链接 `tina_editor_desktop` 时，链接器对 `Tina.lib(AudioCook.obj)` 报 `LNK1236`。
复用原库和对象文件，仅对该目标重试 `/p:LinkIncremental=false /p:BuildProjectReferences=false` 后成功。
未变更项目的默认链接设置，首错根因尚未确认。

#### MemoryPcm 载荷的样本校验

`AudioClipPayloadTests` 覆盖单精度最大有限值、带符号零、次正规数的逐位往返，并分别在每组 4 个样本和末尾 3 个样本的
每个位置插入正负无穷、静默 NaN 和信号 NaN。写入与解析都应返回 `InvalidLayout`。
`MediaCookTests.InterruptedCacheHitNeverRecooksAndRetryChecksTheLastPcmSample` 继续覆盖缓存回读时的分块取消与重试。

2026-12-29 在 Windows x64、MSVC 14.50 Debug 上，用下节的同一组输入和计时方式对比 `e4c5f0a8` 和批量校验版。
先在源码副本中计时，16 MiB PCM 载荷的 12 对增量导入中，新包的音频类型检查中位数从 16.59 降到 4.27 ms，
从开始打开候选包到完成对象检查的中位数从 45.00 降到 30.10 ms。两版每次都检查 2 个音频对象，包条目摘要与
载荷摘要各经过 18 次分块检查。下表为去掉计时插桩后分别链接两版正式库的整次管线耗时中位数。

| Recipe 输入 | 操作 | 对数 | 原版 | 批量校验 | 耗时降低 | 新版更快 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 16 MiB + 24 字节 AudioClip 载荷 | 增量导入 | 20 | 117.19 ms | 105.78 ms | 9.73% | 16/20 |
| 同上 | 重开 | 20 | 66.64 ms | 53.27 ms | 20.07% | 19/20 |
| 8 MiB + 44 字节 WAV | 增量导入 | 16 | 185.63 ms | 167.26 ms | 9.90% | 13/16 |
| 同上 | 重开 | 16 | 72.89 ms | 55.12 ms | 24.38% | 14/16 |

每次增量导入都重烘焙 1 项、复用 1 项。每对包和导入状态逐字节一致。含预热的 76 次交叉重开均返回 `CleanReuse`，
文件内容和修改时间保持不变。测试期间另有编译任务，WAV 增量导入两版都曾超过 600 ms。未测完整 Release 或 GUI。

另用临时程序将 1 到 32 个样本的缓冲区末尾紧贴不可读内存页。正式库和在源码副本关闭 SSE2 分支的标量实现各检查
22,672 组输入，读写判断与 `std::isfinite` 一致，各拒绝 4,224 组。直接导入原始 WAV 时，首次生成和复用同一派生缓存的
两份包与状态逐字节相同，缓存未改写。把 Recipe 载荷末样本改成信号 NaN 后，候选包回读在 `typedAudioClip` 处失败，
不提交导入状态，已落盘的候选包由测试目录所有者回收。

#### Recipe 增量导入的二进制读取

沿用下节更换一个单元、保留另一个单元的输入。每次从同一份只读基线开始，使用新进程和独立的候选目录，
启用类型校验，导入线程固定在同一逻辑处理器。两版各预热一次，随后交替执行顺序。计时外核对包、状态文件和重开结果。
进程读取计数来自 Windows 的 `GetProcessIoCounters`，包含系统缓存命中的请求，不能换算为物理磁盘访问次数。

2026-12-29 在 Windows x64、MSVC 14.50 Debug 下，先给 `599a6105` 和 `75aa9309` 的相关源码副本加相同的分段计时。
20 对中，16 MiB + 24 字节的载荷在两个版本中都触发了 4097 次进程读取。读取段耗时中位数分别为 50.47 和 47.40 ms，
管线总耗时分别为 163.31 和 159.35 ms，后者有 14 对更快。上轮观察到的增量导入变慢未稳定复现。

本机 MSVC 的 `filebuf::xsgetn` 以最多 4095 字节调用一次 `fread`。临时对照版直接按原请求块调用二进制 `fread`，
保留每 1 MiB 的取消检查。与 `75aa9309` 对比，10 对中载荷读取次数均从 4097 降为 17，读取段耗时中位数从 52.85 降为 6.29 ms。

下表使用同一测量程序分别链接两版正式 Debug 库，不插入分段计时。耗时为 `executeSourceImportPipeline()` 整次调用的中位数，
读取次数也包含基线和其他文件。两种输入分别使用 Recipe 直接引用载荷或从 WAV 烘焙相同的 AudioClip。

| 增量导入的依赖 | 对数 | `75aa9309` | 按块直接读取 | 耗时降低 | 新版更快 | 进程读取次数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 MiB + 24 字节的 AudioClip 载荷 | 20 | 170.80 ms | 103.87 ms | 39.19% | 20/20 | 4102 → 22 |
| 8 MiB + 44 字节的 WAV | 10 | 184.80 ms | 144.06 ms | 22.04% | 9/10 | 2053 → 13 |

每对读取字节数相同，均重烘焙 1 项并复用 1 项，包和状态文件逐字节一致。含每组预热，64 次交叉重开全部为 `CleanReuse`，
文件内容和修改时间不变。两种输入另在进程读取量达到 2 MiB 时请求取消，均返回 `SourceImportCancelled`，未生成候选包或状态。
原路径重试的产物与对照结果一致，旧版均能直接复用。测试时有其他编译任务，单次耗时有波动，未测 GUI 或 Release。

`ReadFileTests` 检查两类缓冲区都能保留 NUL、CRLF、Ctrl+Z 和高位字节。另在文件已打开且第一块尚未读取时截短文件，
验证末块短读返回 `Io`，跳过完成回调并允许按新长度重试。单元测试不依赖读取速度或特定平台的读取次数。

#### Recipe 读取和来源摘要期间取消

`ReadFileTests` 在预留前、第二块读取前和整份文件读取后分别中断，再完整读取跨块的二进制内容。
`SourceImportCaptureTests` 检查已取消的导入在查询文件前退出、第二块摘要和摘要完成时取消均保留原候选记录，
重试后摘要与一次性计算相同。常规测试通过同步检查点触发失败，不依赖线程调度或耗时阈值。

2026-12-29，Windows x64、MSVC 14.50 Debug。将同一测量程序分别链接 `599a6105` 和新版静态库，交替运行，
每次使用新进程，将执行导入的线程绑定到同一逻辑处理器。分别首次导入 16 MiB 的主文件、引用 8 MiB + 44 字节
WAV 的 Recipe 和引用 16 MiB + 24 字节 AudioClip 载荷的 Recipe。另测保留一个单元、将另一个单元改为引用该载荷的增量导入。
每种输入和触发时机测 5 对。表中为发出取消到 `executeSourceImportPipeline()` 返回的耗时中位数。

| 触发时机 | 对数 | 原耗时 | 新耗时 | 新版最长耗时 |
| --- | ---: | ---: | ---: | ---: |
| Debug CRT 报告开始分配目标文件缓冲区 | 20 | 55.64 ms | 3.75 ms | 7.42 ms |
| 进程读取计数较分配时增加 2 MiB | 20 | 44.99 ms | 1.40 ms | 4.44 ms |
| 读取计数达到文件长度后再等 1.5 ms | 20 | 11.87 ms | 1.97 ms | 2.76 ms |

60 对均返回 `SourceImportCancelled`，新版每对等待时间都更短，最后一组的 20 次新版取消均命中 `recipeSource/hash`。
在 2 MiB 处取消时，旧版进程读取计数又增加 6,291,500 至 14,680,620 字节，新版观测到的增量均为零。
进程计数包含缓冲和轮询误差，不能据此保证取消后没有在途读取。另用不符合目标格式的大文件分别替代位图字体 JSON、
字体贴图、本地化表和 Prefab2D，验证新版在上述三个时机均先返回取消，未进入格式解析。

取消后没有新候选目录、状态文件或缓存，原包和状态的大小、摘要和修改时间保持不变。在同一目录重试，20 对包和导入状态
内容一致，交叉重开 40 次均为 `CleanReuse`。正常增量导入前 5 对中位数为 145.78 和 154.09 ms，另用相同基线交替
补测 20 对为 130.62 和 136.38 ms，新版有 9 对更快。仅测同一载荷的 `loadCatalogCookRecipeSourceFile()`，
每版 12 个进程，每个进程预热一次、计时 5 次，全部样本中位数为 56.34 和 57.14 ms。各进程取中位数后双方各有 6 对更快。
这些数据支持取消等待缩短，正常增量导入的耗时差异仍需关注。未测 Release。

#### Recipe 文件读取和载荷移交

2026-12-29，Windows x64、MSVC 14.50 Debug。对同一个 8,388,652 字节的 WAV 分段计时 7 次，交替两种容器的先后顺序。
用 `new_delete_resource()` 的 PMR 字节数组和普通 `std::vector<std::byte>` 各自先预留完整容量，再初始化、读取并计算摘要。
初始化耗时中位数分别是 230.47 和 0.23 ms，读取是 20.13 和 18.33 ms，摘要是 5.11 和 5.40 ms。两者的摘要与
`Core::readFile` 所读字节的摘要一致。该实验单独测量了预留容量后的 `resize`，下面另测实际导入。

把同一个测量程序的目标文件分别链接 `a00ed09c` 和新版 `Tina.lib`。每次使用新进程，主线程绑定同一逻辑处理器，
交替两版的运行顺序。沿用下节的输入和工作集增量口径，表中均为中位数。测试时有其他编译任务，耗时有波动，未测 Release。

| Recipe 操作 | 对数 | 原耗时 | 新耗时 | 原工作集增量 | 新工作集增量 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 8 MiB + 44 字节的 WAV，完整导入 | 7 | 491.69 ms | 245.02 ms | 25.383 MiB | 25.398 MiB |
| 同一 WAV，仅加载并烘焙 | 5 | 456.90 ms | 87.03 ms | 25.039 MiB | 25.043 MiB |
| 16 MiB 的 Recipe，仅探测目标平台 | 5 | 696.91 ms | 64.83 ms | 16.473 MiB | 16.477 MiB |
| 16 MiB 的 Recipe，完整导入 | 5 | 702.52 ms | 81.76 ms | 17.504 MiB | 17.504 MiB |
| 直接引用 16 MiB + 24 字节的 AudioClip 载荷，完整导入 | 5 | 797.95 ms | 199.02 ms | 33.078 MiB | 17.656 MiB |

直接引用载荷时，Debug CRT 记录的大块分配从 16,777,240 和 16,777,287 字节两次减至 16,777,287 字节一次。
后者包括此版本标准库为大块数组对齐额外申请的 47 字节。另测略低于 8 MiB 的 WAV、单独加载通用载荷和小文件的两种音频存储方式。
共 39 对，26 对包、26 对来源状态、8 对独立载荷逐字节一致。跨版本重开 52 次均命中 `CleanReuse`，内容及修改时间不变。

空文件、内嵌 NUL、Recipe 超限一字节和 PCM 超限一帧的两版结果一致。新版解码中取消后原目录无候选文件，重试产物与基线一致。
直接运行 `tina_tests --gtest_filter=ReadFileTests.*:WriteFileTests.*`、`tina_asset_tests` 和
`tina_editor_app_tests --gtest_filter=EditorSourceImport*.*`，分别通过 13、491、32 项。

#### Recipe 输入缓冲区的峰值内存

2026-12-29，Windows x64、MSVC Debug。针对下节中 Recipe 导入 WAV 的额外内存，单独用 `Core::readFile`
读取同一份 8,388,652 字节的文件。Debug CRT 记录到默认 `unsynchronized_pool_resource` 向上游申请了
83,886,151 字节，换成 `new_delete_resource()` 后为 8,388,652 字节。两者均在解码前测量，分配大小与标准库实现有关。

把同一个测量程序的目标文件分别链接 `f0988825` 和新版 `Tina.lib`。各次在新进程中将主线程固定到同一逻辑处理器，
交替安排两版的先后顺序。下表取进程工作集峰值减去调用前工作集的中位数。完整导入包括写包、回读验证和提交状态。

| Recipe 操作 | 对数 | 原工作集增量 | 新工作集增量 | 降幅 |
| --- | ---: | ---: | ---: | ---: |
| 8 MiB + 44 字节的 WAV，完整导入 | 5 | 97.418 MiB | 25.363 MiB | 74.0% |
| 8 MiB − 8 字节的 WAV，完整导入 | 3 | 57.422 MiB | 25.367 MiB | 55.8% |
| 8 MiB + 44 字节的 WAV，仅加载并烘焙 | 3 | 97.055 MiB | 25.027 MiB | 74.2% |
| 16 MiB 的 Recipe，仅探测目标平台 | 3 | 176.559 MiB | 16.473 MiB | 90.7% |
| 16 MiB 的 Recipe，完整导入 | 3 | 177.730 MiB | 17.484 MiB | 90.2% |
| 直接引用 16 MiB + 24 字节的 AudioClip 载荷，完整导入 | 3 | 177.121 MiB | 33.082 MiB | 81.3% |

WAV 为 48 kHz 双声道 PCM16，分别含 2,097,152 和 2,097,139 帧。16 MiB 的 Recipe 用注释和空格填充，引用 `tone.wav`。
另各测一对小文件的内存和流式音频导入。共 22 对，16 对包、16 对来源状态、3 对独立载荷逐字节一致。
交叉重开 32 次均为 `CleanReuse`，文件内容及修改时间不变。第一行完整导入耗时中位数从 433.35 ms 变为 453.62 ms，
各次变化方向不一致。以上内存结果仅适用于本次 Debug 测量。

主文件超出 16 MiB 一字节时，平台探测和完整加载都在大块分配前返回 `CapacityExceeded`。双声道 PCM 超限一帧时返回
`DecodeLimitExceeded`。新版解码中取消返回 `SourceImportCancelled`，未写出候选文件，在原目录重试后包和来源状态与基线一致。
直接运行 `tina_asset_tests` 和 `tina_editor_app_tests --gtest_filter=EditorSourceImport*.*`，分别通过 491 和 32 项。
新增用例覆盖空文件、CRLF、末行无换行及平台名中嵌入 NUL。

#### MemoryPcm 分块导入与取消

2026-12-29 在 Windows x64、MSVC Debug 上，将同一个测量程序的目标文件分别链接 `193283b0` 和分块导入版的 `Tina.lib`。
每次在独立进程中把主线程固定到同一逻辑处理器，交换新旧版的执行顺序。表中为进程工作集峰值减去调用前工作集的中位数。
双声道样本为 48 kHz PCM16 WAV，共 2,097,152 帧，解码后恰好 16 MiB。仅烘焙从读取原文件计到取得载荷，
完整导入还包括空缓存下的写包、回读校验和状态提交。增量导入保留已有的 `tone.wav`。

| 操作 | 对数 | 原工作集增量 | 新工作集增量 | 降幅 |
| --- | ---: | ---: | ---: | ---: |
| 双声道，仅烘焙 | 3 | 40.934 MiB | 24.855 MiB | 39.3% |
| 双声道，完整导入 | 3 | 41.102 MiB | 25.230 MiB | 38.6% |
| 双声道，增量导入 | 3 | 41.625 MiB | 25.648 MiB | 38.4% |
| 同一文件经 recipe 完整导入 | 3 | 113.449 MiB | 97.418 MiB | 14.1% |
| 单声道 1,048,577 帧，完整导入 | 5 | 11.102 MiB | 7.227 MiB | 34.9% |

另测上述单声道仅烘焙，以及仓库五种音频格式各一次烘焙和完整导入。合计 28 对，AssetId 与载荷大小一致。
9 对独立载荷、19 对 Catalog、19 对导入状态及 16 对派生缓存逐字节一致。交叉重开 38 次均为 `CleanReuse`。
另用对方生成的派生缓存重新导入 12 次，缓存内容和修改时间不变，产物与冷缓存导入一致。双声道多一帧时两版均返回
`DecodeLimitExceeded`，未写入缓存、包或状态。部分采样期间有并发编译，单声道完整导入耗时中位数从 65.61 ms 变为 66.60 ms，
不能据此推断稳定的耗时变化。未测 GUI 或 Release。

用 Debug CRT 观察到首次约 16 MiB 分配后，独立文件和 recipe 延时 20 ms、增量导入延时 5 ms 发出取消。
新版三次均在 `cookAudioClipPayload/decodeSource` 返回 `SourceImportCancelled`，从请求到管线返回分别为 5.66、35.31、3.19 ms。
另一次增量导入延时 20 ms，已进入缓存摘要阶段，单独记录。四次均未产生新缓存、候选包或状态，基线保持不变。
在原目录重试均与旧版完整结果逐字节一致，重开均复用。每个场景只有一次命中解码阶段，耗时不代表上限。

直接运行 `tina_audio_tests`、`tina_asset_format_tests`、`tina_asset_tests` 和 `tina_editor_app_tests --gtest_filter=EditorSourceImport*.*`，
分别通过 97、163、490、32 项，无禁用或跳过。回归覆盖第二块写入失败、末样本非有限时丢弃先前块、修复源文件后重试，
以及五种格式经独立导入、recipe 和公开 PCM 写入接口产出的字节一致性。

#### 流式音频帧数验证

2026-12-28，Windows MSVC Debug。先用 `2cbe181e` 的 `tina_assetc` 导入两份 48 kHz、双声道 PCM16 静音 WAV，
再用新版工具和同一批源文件，指定旧包与旧导入状态为基线，输出到独立候选目录。下表按 AudioClip v2 的实际回读帧数比较。

| 输入 | 源帧数 | 原版 | 修复后 |
| --- | ---: | ---: | ---: |
| 直接导入 `--audio-stream`，48 MiB PCM，尾包剩 192 帧 | 12,582,912 | 12,583,368 | 12,582,912 |
| recipe `audioclip … file exact.wav stream`，恰好 5 包 | 4,800 | 4,488 | 4,800 |

两份结果的首音频页 granule 均为 960，末页均有音频包，末页 granule 减去 pre-skip（312）等于源帧数。
首次重导入报告 `importer-version-changed`，两个单元均从版本 5 升至 6，单元 ID、AssetId、设置哈希和源文件均不变。
再次导入为 `clean-reuse`，复用两个对象，包和导入状态文件的字节及修改时间均不变。

直接运行以下 GoogleTest 筛选项，分别通过 8、29、1 项。覆盖单声道和双声道各 9 个输入长度、末帧定位与 EOF、
seek 后的尾部脉冲、8 kHz WAV 重采样后直接与 recipe 载荷一致，以及编辑器自动选择音频存储方式。

```powershell
$bin = 'out/build/windows-msvc-vnext-bgfx-product-2d/bin/Debug'
& "$bin/tina_audio_tests.exe" '--gtest_filter=AudioEncodeTests.*:EncodedPcmStreamerTests.*'
& "$bin/tina_asset_tests.exe" '--gtest_filter=MediaCookTests.*:SourceImportProbeTests.*:SourceImportPipelineTests.*:BitmapFontCookTests.*:CatalogCookSourceTests.*:CatalogCookTests.AudioClipFileWavRecipe'
& "$bin/tina_editor_app_tests.exe" '--gtest_filter=EditorSourceImportServiceTests.OrdinaryAudioSelectionChoosesStorageOnlyForNewFiles'
```

#### 流式音频导入取消实测

2026-12-28，Windows MSVC Debug。在独立临时项目中调用 `EditorSourceImportService`、真实管线和项目事务。用同一份探针目标文件分别链接 `32c077fa` 和本次的 `Tina.lib`。输入为 48 kHz 双声道 PCM16 静音 WAV，数据区 48 MiB，初始派生缓存为空。

通过 Debug CRT 统计导入线程中与 960 帧双声道浮点缓冲区匹配的分配，达到 2048 次后请求取消。回读用例等到 13109 次后再等约 300 ms。以返回错误的上下文确认实际阶段。各列从调用 `requestCancel()` 前开始计时。最后一列包含轮询、删除项目副本、回滚、释放事务和重获锁。机器同期还有编译任务，以下为本机采样，未测窗口输入延迟或帧率。

| 路径 | 次数 | 管线返回 | 服务回到 Idle | 项目锁重新取得 |
| --- | ---: | ---: | ---: | ---: |
| 原版普通选择，编码中取消 | 1 | 8367 ms | 8560 ms | 8564 ms |
| 普通选择，自动转流式 | 3 | 7.2～11.3 ms | 65.0～221.7 ms | 66.9～227.7 ms |
| 增量导入，显式流式 | 1 | 16.0 ms | 120.9 ms | 122.4 ms |
| 增量导入，recipe 引用 | 1 | 137.7 ms | 263.1 ms | 265.4 ms |
| 编码完成后回读校验 | 1 | 5.3 ms | 43.8 ms | 45.3 ms |

原版取消后计数从 2088 增到 13110，写完派生缓存才退出。新版五次编码中取消后计数最多再增一次，错误上下文均含 `encodeOpus`。回读取消命中 `validateStream`。六次均返回 `SourceImportCancelled`，无新缓存、候选或待恢复记录，外部源文件未变。增量场景的原包、状态文件与活动指针保持原值。

显式流式导入取消后重试，复用旧对象 1 个。与原版完整导入得到的 406443 字节 Opus 码流逐字节一致，靠近末尾的 seek 和读取成功。再次导入命中 `CleanReuse`，复用 2 个对象。直接运行 `tina_audio_tests`、`tina_asset_tests`、`tina_editor_app_tests` 分别通过 94、466、33 项，无跳过或禁用。

## 2D-LIGHT N1-N5（Done，跨 GPU exact golden 除外）

`ShadowOccluder2D`、`PointLight2D` camera culling、finite-source soft shadow 与 Sprite2D normal map 的
逐条 gate 明细留在 git history。当前契约：

- **容量与裁剪**：active `PointLight2D` ≤8，先按 resolved、pixel-snapped `Camera2D` 做旋转相机空间的
  精确 circle-vs-rectangle 裁剪，只有 camera-affecting light 占槽，第9盏仍显式失败；无相机或 0x0 surface
  保留未裁剪语义。`ShadowOccluder2D` ≤32 个 active segment，**不参与裁剪**。
- **软阴影**：source radius 默认0精确保留 hard ray；正值以 normalized-depth segment projection 连续计算
  finite line-source visibility，多段使用固定成本 multiplicative transmittance。
- **normal map**：`SpriteRenderer2D::normalTexture` 是 optional weak Texture2D handle，经独立 resolver
  取得 packet-local ref；缺 resolver/stale/wrong-kind/empty 统一 `UnresolvedSprite` 且失败发生在
  `addSprite2D()` 之前；连续 batch identity 为 `(baseTexture, normalTexture)`；derivative TBN 自动覆盖
  rotation、signed scale、atlas UV 与 flip。normal **只**调制 point-light contribution，ambient、shadow
  visibility、attenuation、premultiplied alpha 与无 normal 分支保持不变。
- **不变量**：fragment→light 相交只清零点光贡献；ambient、透明排序与 premultiplied alpha 不受影响；
  排序 checksum 不受 normal binding 影响。

product-2d schema 29 当前字段（继承 schema 16..19）：authored/committed/culled=`3/2/1`、
`shadowOccluder2DCount=2`、`softShadowPointLight2DCount=2`、`normalMappedSpriteCount=1`（off 模式为0）、
`texturesUploaded=3` 且3份 Texture owner/retirement lifecycle 完整。

A/B 视觉差分（soft/hard、normal on/off）要求同模式 RGBA8 fingerprint 可重复、跨模式必须不同；这不声明
跨 GPU exact golden，后者由 `UI-003` 跟踪。开发阶段先跑 Scene resolver、RenderScene propagation 与
Null/bgfx resource/batch 定向 filter，闭环后再跑产品视觉差分与完整 product gate。
## 产品与样例的证据边界

| Executable | 证明 | 不证明 |
| --- | --- | --- |
| `tina_sample_null` | EngineHost、固定帧、Headless/Null lifecycle | GLFW、GPU、可见 UI |
| `tina_sample_platform` | GLFW window/input/WindowSurface + NullRender | bgfx 绘制 |
| `tina_sample_desktop` | Desktop bootstrap、真实 bgfx surface、UI pass | 2D/3D 产品内容 |
| `tina_sample_ui_showcase` | 24 控件 + Image/NineSlice + Dark/Light + Tree/List；startup stylesheet + header accent ColorToken 换肤；JSON `stylesheetInstalled`/`styleTokenUpdates` | 正式编辑器 / authoring 写入；完整 CSS |
| `TinaEditor.exe` (`tina_editor_desktop`) | `Tina::EditorApp` 驱动 World2D/Prefab v5 World3D/TileMap v3+v1/SpriteAnimationClip v2 完整产品；Project Browser/分类过滤/资源 Inspector/current-schema Catalog open/refresh、fixed 32 px asset list、active-tab AssetId Inspector 与 fixed 36 px dependency list、固定容量且独立拥有 document/history/session 的 tabs；Inspector 完整 TRS transaction、routed-pointer viewport Move、Tile tools、Navigation bake/publish、SpriteAnimation Timeline frame CRUD/播放/模式/时长/重排/event marker/Undo/Redo/Cook、World3D Physics/Animation/Camera 属性与隔离 Play、Windows native 与 Linux `zenity`/`kdialog` open/save/folder dialog、Project `New` 创建 Source/Catalog 并原子发布/reopen 空 current-schema catalog.pck、Project `Open` 与下一安全帧 live Catalog switch、canonical dirty baseline 与 dirty-close Modal；`--project-root` + mixed recipe/glTF intended set + `--import-on-start` 证明后台 validated fresh stage + sibling state、主线程 Catalog reload/busy retry、dirty commit gate、单一 active pointer commit 与 reopen 恢复；`--catalog-root` + AssetSystem + Sprite/Tileset/Mesh registry 解析真实 AssetId、GPU owner 与 packet-local refs，committed UI rect 驱动 Camera2D/Sprite/多 Tile layer 或 PerspectiveCamera/Mesh viewport；JSON 报告 layout、browser/tabs、gizmo、TileMap、Navigation bake、Animation marker、session、source import、Catalog/GPU resolve、document revision 与 preview 状态 | 本轮 World3D Gameplay3D/Physics3D Play 仍待定向 build、short smoke 和人工 Stop/document-isolation 验证；Linux Editor target 定向编译与 `zenity`/`kdialog` 真实 open/save/folder/cancel 产品门禁；Fx2D 当前只有公共 authoring document，没有专用 EditorApp 面板 |
| `tina_sample_asset` | Catalog→Task→AssetSystem→ReadyGpu/Lease | 可见纹理/mesh |
| `tina_sample_2d_infrastructure` | CPU/Null Camera2D/Sprite extraction | Catalog/产品 UI/GPU |
| `tina_sample_2d_infrastructure_bgfx` | fixture Sprite2D（含 Additive glow）、位图标题、Canvas 指南针、mixer loop BGM、Action `pauseAll`/`resumeAll` | 正式 Catalog TileMap 产品；人工看/听请加 `--interactive --frame-delay-ms=16` |
| `tina_sample_2d` | Catalog TileMap v3 root + deferred TileMapChunk、NavigationGrid2D v1 与 Fx2D v3；每帧 visual=10/collision=20 demand→pump→commit；Navigation live derive 与 Cooked data bit-exact，并验证 weighted A*、dynamic blocker、分步取消与 revision；PhysicsNavigationSync2D 将显式注册 crate body 的 transform/AABB 同步为 dynamic blocker；SpriteAnimation notify 被产品消费；Fx2D factory 驱动 fixed-capacity Particle/Trail；Physics 含 Box/Circle/Capsule/ConvexPolygon/Chain、sensor enter/exit 与 Distance/Revolute/Prismatic joint；Sprite2D 使用 packet-local `FrameResourceRef`；schema 29 保留既有证据并新增 navigation physics sync counters | Registry transaction/PMR/owner-thread 压力、跨 GPU lighting golden、可见 FX effect graph/GPU simulation、更多高级约束、Linux |
| `tina_sample_2d_custom_shader` | Sprite2D 自定义 fragment 端到端：`tina_assetc --shader-source` cook 出带 profile 表的 payload、`uploadShaderFromCooked`、packet-local Shader/ShaderUniforms ref；两相 pinned `u_pulse.x` 上 custom 区域 RGB 均值差 `>= 8` 而引擎对照区域差 `== 0`，并在对照精灵四象限上断言 2×2 棋盘（红/绿/蓝/白）证明 UV/采样正确 | 自定义 fragment 消费引擎 lighting（见 `tina_sample_2d_shader_lighting`）；Mesh3D 自定义 draw 路径 |
| `tina_sample_2d_shader_materials` | 同一 program 三套独立 uniform binding：`minimumMaterialSeparation` 断言三种 material 之间的像素差有下界，`maximumSameMaterialDelta == 0` 断言同 material 的两个精灵逐字节相同，`flatMaterialSpread == 0` 排除「整帧变亮」这类伪证据。**value 表按名匹配**：第三个 material 故意把两个 value 倒序发布，`flatMaterialTexelDistance == 0` 断言它落在自己 UV 指向的那个纹素上（左上象限色）——按位取值会让 UV 出界钳到别的边缘色，**同样平坦**，所以 `flatMaterialSpread` 对这类缺陷失明。负对照实测：强制设备按位取值 → spread 仍 0、distance 110、exit 1 | 逐 material 纹理切换；author 侧 material authoring UI |
| `tina_sample_2d_shader_lighting` | 自定义 fragment **读**引擎契约而非替换它：`s_normalTex`、`u_spriteLightParams`、`u_spriteLightPosRadius`、`u_spriteLightColors`、`u_spriteShadowSegments`。六个精灵交错排布使相邻 draw 不共享 (shader, normal) 组合，证据是帧内差分——`normalVsFlatSeparation`、`normalLeftVsRight`、`shadowedVsLit`、`engineControlSpread`，整帧亮度变化无法满足 | 跨 GPU lighting exact golden；多光源/多遮挡的组合爆炸 |
| `tina_sample_3d_extraction` | CPU/Null Perspective/Mesh extraction | 可见 GPU 3D |
| `tina_sample_3d_infrastructure` | procedural fixture Cube/depth/instance | Cooked product mesh |
| `tina_sample_3d` | 双静态 mesh glTF→MikkTSpace tangent→Cooked P3N3T4UV2，以及独立 SkinnedMesh/AnimationClip3D witness→`Animator3D` CPU pose→packet palette→bgfx GPU skinning；AssetSystem→Prefab/Scene weak Handle→engine-provided、State-owned Mesh3D registry→packet-local geometry/material ref；evidence schema 16 固定 total/static/skinned mesh=`3/2/1`、Material=`4`、joints=`2`、skinned Prefab instances=`3`、`tangentMeshesUploaded=2`，并以独立 Blend Material、双 static transparent witness、统一 back-to-front sort checksum 与 transparency on/off RGB 差分证明 Transparent3D；同时继承 skin-animation、IBL、CSM/Spot/Point shadow、实时 framebuffer aspect、响应式 UI、资源 retirement、逐帧 lighting snapshot、Dark→Light→Dark 与 final-present capture | Registry transaction/PMR/owner-thread 压力（由 `tina_asset_tests` 证明）、跨 GPU golden |
| `tina_sample_3d_authored_level` | 当前源码中以 Prefab v5→`Scene3DRuntime` 统一独立产品与 Editor Play 的 Camera3D、AssetLease、Animator/notify event、Physics3D Character/contact 路径 | 本轮尚未执行 build/smoke；不能以它声称现有 static 3D 产品门禁已经覆盖 authored gameplay |

`tina_sample_2d` 是唯一产品 2D target；中间迁移名 `tina_sample_2d_tilemap_bgfx` 已删除。

**`tina_sample_gallery_desktop` 不在上表，因为它不是门禁。** 上面每一个都是「跑固定帧数、打印 JSON 证据、
返回退出码」的程序，而 gallery 跑到用户关窗为止，不打印证据也不断言任何东西 —— 它证明的是「引擎能被人
用手操作」，那不是 CI 能读的东西。**不要把它加进任何门禁清单**：它没有可比较的输出，一个「通过」只意味着
进程没崩。

它存在的理由是上表暴露的一个空缺：20 个示例里没有一个能回答「让我在手机上看看这引擎」。它们是门禁，
其中 8 个还绑死 GLFW（Android 编不了）。gallery 因此拆成两半 —— `tina_sample_gallery`（场景库，不链
GLFW，Android 也链它）加各自的宿主前端 —— 所以一个场景写一次、两端都跑。**现有 20 个门禁示例一个都没动**：
它们是既有证据，改写成可交互场景等于拿已证明的换好看的。

## Asset/Cooker E2E

```powershell
cmake --build --preset windows-vnext-debug `
  --target tina_asset_format_tests tina_asset_tests tina_scene_tests tina_assetc tina_catalog_validate tina_sample_asset --parallel 2 -- /nr:false
out\build\windows-msvc-vnext\bin\Debug\tina_asset_format_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_asset_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_scene_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext\bin\Debug\tina_assetc.exe --out <catalogRoot> --recipe <recipe> `
  --source-root <authoringRoot> --import-state <toolCache>\import-state.tmeta
# --out/--stage-out 目录必须事先不存在；无 --import-state 时每次都是 full-recook 进 fresh root
# 下一行不带 --recipe/--gltf/--texture，cook 的是默认 2x2 fixture，不是上一行 recipe 的 recook
out\build\windows-msvc-vnext\bin\Debug\tina_assetc.exe --out <catalogRoot> --stage-out <candidateRoot>
out\build\windows-msvc-vnext\bin\Debug\tina_assetc.exe --out <catalogRoot> `
  --recipe <recipeA> --texture <imageB> --source-root <authoringRoot> `
  --import-state <toolCache>\import-state.tmeta `
  --stage-out <candidateRoot> --stage-import-state <toolCache>\candidate.tmeta
out\build\windows-msvc-vnext\bin\Debug\tina_catalog_validate.exe --root <catalogRoot> --typed-payloads
out\build\windows-msvc-vnext\bin\Debug\tina_sample_asset.exe --frames=60 --catalog=<catalogRoot>
```

ASSET-002 multi-unit mixed fresh-stage 只需构建 `tina_asset_format_tests`、`tina_asset_tests`、`tina_assetc`，直接运行
`SourceImportMetadataFormatTests.*:SourceImportCaptureTests.*:SourceImportPlanTests.*:SourceImportProbeTests.*:SourceImportExecutorTests.*:CatalogCookTests.Incremental*`
filter。CLI 对同一 recipe/glTF/Texture batch 连续执行两次：首跑必须为 `full-recook`，第二跑必须为 `clean-reuse`；第二跑前后比较
manifest/object/state 的 bytes 与 mtime，均应不变。修改 WholeFile 任意 byte、Prefix 已消费范围内 byte、importer
contract 后，只允许对应 unit recook 并写入 fresh stage；未变 unit 的 object bytes 必须相同。Added/Removed unit 必须更新
完整 manifest/state ownership，stage full validation 失败不得修改 baseline package/state。旧 schema 或 manifest revision
失配必须 full recook；只在 Prefix 已消费范围后追加 bytes 仍应 clean。该切片不要求
运行完整 `tina_asset_tests`、Scene/sample 或 shader/bgfx target。

ASSET-002 Catalog watcher 只需增量构建 `tina_asset_tests`，直接运行
`CatalogPackageWatcherTests.*:CatalogPackageChangeDetectorTests.*`。真实 Windows/Linux 测试覆盖 watcher 先 arm 后捕获
baseline、目标 manifest write/rename/delete/replace、同目录 sibling 过滤、目录失效 `RescanRequired`、move ownership 与
结构化配置/路径失败；该切片不构建 `tina_assetc`、sample、shader 或 bgfx target。overflow 由平台实现映射为
`RescanRequired`，host 收到该状态后必须重新 capture revision，不能直接接受 candidate。

ASSET-002 resident CPU + Sprite/Mesh active GPU owner transaction 只需增量构建 `tina_asset_tests`，直接运行
`AssetSystemCatalogReloadTests.*`。门禁覆盖 Modified Texture + Affected Material 同时换代、稳定旧→新 Handle 映射、
旧 Lease 保留旧 payload、新 index 指向 candidate payload、最后 lease 释放回收旧 generation，以及
validation/change-plan/result-capacity/Store 双驻留 headroom/queued work 的失败原子性。GPU participant 场景还覆盖
Sprite replacement、upload/binding prepare rollback、active frame borrow 全局门禁、后 participant 失败逆序 abort、
Mesh+Material+shared Texture 联合换代、Material 新增 resident Texture dependency，以及 backend retirement reject 后
owner 可重试。该 focused gate 不运行完整 Asset、sample、shader 或 bgfx target。

multi-mesh glTF Cooker 的库级测试与 `tina_sample_3d` 双 mesh 产品 E2E（3D-001）均已完成：distinct
mesh/material AssetId、Prefab dependency、AssetId→Handle→registry-owned binding→packet-local ref 与双 mesh
binding 可验证。Opaque3D 已做
baseColor/MR/normal 贴图 **采样**、authored/MikkTSpace vertex tangent、material factors、Cook-Torrance GGX、
cooked EnvironmentMap split-sum IBL、World directional/point/spot lights 的逐帧 snapshot、固定4级联 CSM、
固定单 SpotLight shadow 与固定单 PointLight 全向 shadow；三类 D16 extent 已支持 startup-only 配置。

`GltfCookTests.PreservesU32IndicesAcrossThe16BitBoundary` 导入含 65,537 个顶点和原始切线的单图元，
从 StaticMesh 载荷回读索引 0、65,535、65,536，并核对最后一个索引指向的顶点坐标。
`RejectsU32MeshOverVertexBudgetBeforeBufferLoad` 只写 glTF 声明，顶点数设为 `MaxVertexCount + 1`，
确认导入器在尝试读取外部缓冲区前就报告几何数据超限。

2026-12-29 在 Windows x64、MSVC Debug 上，用同一份含 262,146 个顶点、786,438 个索引的单图元 glTF
运行 `executeSourceImportPipeline()`。`1a563caf` 在属性预检处拒绝，新版生成网格、材质和预制体。重开得到 `CleanReuse`，
源文件、包和导入状态的内容及修改时间不变。另实测单图元 GLB 的 1,048,576 个顶点和 3 个索引，最大索引为 1,048,575。
蒙皮网格在索引 65,536 处的关节和权重正确。无索引图元和需生成切线的图元也通过回读与 Null 设备上传、释放检查。
索引越界或两个图元合计超出顶点预算时，均未生成包或导入状态。以上检查未覆盖 GPU 实绘。

`GltfCookTests.CancelsGeneratedTangentMeshBeforeAndAfterMikkAndDuringStaticWrite` 在生成切线前后、按角点拆分顶点及写入静态网格时中断，
再从原文件重试。`CancelsWithinSkinnedMeshPassesAndRetryStillChecksLastWeight` 用 24,576 个无索引顶点，分别在几何转换和蒙皮量化的
第二块取消。重试须检出末尾的零权重。修正后再中断写入前的校验和各数据流写入，最后对比带检查点和普通入口的资产 ID 及全部载荷字节。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序目标文件分别链接 `1686ab12` 和本次修改后的 `Tina.lib`。
每组预热一对，再交替先后顺序测 12 对独立进程。每次从原始 glTF 和外部缓冲区开始，输出到新路径。开启类型校验，
用独立线程从 `executeSourceImportPipeline()` 开始后延时请求取消。下表列出实际发出请求的时刻和从发出到管线返回的等待时间中位数。

| 图元 | 请求时刻，旧版 → 新版（ms） | 旧版等待（ms） | 新版等待（ms） |
| --- | ---: | ---: | ---: |
| 蒙皮，262,146 个顶点、786,438 个索引 | 39.30 → 32.24 | 730.78 | 35.89 |
| 同一模型 | 111.47 → 110.92 | 655.76 | 5.54 |
| 同一模型 | 212.46 → 214.86 | 530.02 | 7.72 |
| 静态，262,146 个顶点、786,438 个索引 | 37.67 → 34.88 | 226.35 | 7.18 |
| 静态，3 个顶点、3,145,731 个索引 | 37.55 → 33.83 | 82.07 | 6.61 |

60 对的等待均缩短，新版都在 `gltfSource` 返回取消，没有创建包目录或导入状态。第一组都在外部缓冲区加载后的图元入口响应，
仍包含等待当前读取、摘要或复制完成的时间。另在增量加入第二份 glTF 和首次导入单文件 GLB 时中断 `influences`，
来源和已有包、状态均未改变。重试输出与未取消对照逐字节一致。

不取消时固定逻辑处理器 7，每份 glTF 各测 12 对完整首次导入，包和状态与旧版逐字节一致。每顶点四个非零权重的蒙皮模型
耗时中位数从 880.25 ms 降至 617.68 ms，12 对中 10 对缩短。单独调用同规模的蒙皮写入器，36 对中位数从 212.18 ms 降至 68.18 ms。
静态写入和大索引模型完整导入都只有半数配对缩短。此处计时只描述本机 Debug 样本，不推断其他模型或 Release 的加速比例。

#### glTF 动画转换与取消

`GltfCookTests.CancelsSecondAnimationAndRevalidatesLastKeyOnRetry` 使用两个动画片段。第二个片段的旋转通道有 1,025 个关键帧，
源文件中排在平移之前，写入时排在平移之后。分别在读取最后一个关键帧前和校验最后一轨前取消，重试须能检出无效时间和零四元数。
修正后在预留、写时间、写数值和完成第二个片段时分别取消。再次导入须与普通入口的全部资产 ID 和载荷字节一致。
`AnimationClip3DPayloadTests.RoundTripsCanonicalTracks` 另核对不同时间序列、三分量与四分量的值，以及紧随其后的事件块。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序目标文件分别链接 `48bac756` 和修改后的 `Tina.lib`。
每个片段有 64 条旋转轨，每轨 4,096 帧，共 262,144 个关键帧。单片段 glTF 引用外部缓冲区，双片段 GLB 内嵌同一组采样数据。
从 `executeSourceImportPipeline()` 首次导入，开启类型校验，测量进程限用逻辑处理器 0 和 1。每组预热一对，再交替顺序测 10 对独立进程。
独立线程延时请求取消，等待从实际发出请求算到管线返回。表中均为中位数。

| 输入 | 发出请求时刻（ms） | 取消等待（ms） | 取消导入进程峰值工作集（MiB） | 另测正常导入耗时（ms） |
| --- | ---: | ---: | ---: | ---: |
| glTF 单片段 | 21.11 → 15.91 | 51.86 → 1.44 | 17.33 → 10.93 | 111.95 → 95.09 |
| GLB 双片段 | 12.65 → 16.35 | 124.25 → 1.30 | 22.32 → 10.54 | 204.92 → 136.57 |

20 对取消等待均缩短。两版收到请求时均已读完来源。新版在关键帧读取、通道入口和写入前校验分别响应 14、5、1 次，均未创建候选目录或导入状态。
另测 20 对正常导入，耗时均缩短，包和导入状态逐字节一致，峰值工作集基本不变。测量时另有并行编译，数据仅描述本机 Debug 样本。

两种输入分别取消后在原目录重试，重开命中 `CleanReuse`，分别复用 4 和 5 个对象。增量新增和修改模型时在关键帧读取中取消，
来源、基线包及状态保持不变。重试各复用 4 个对象，重新烘焙 4 个对象，与旧版对照逐字节一致。同一进程对双片段 GLB 连续取消 60 次，
再正常导入，三个采样点的 Debug CRT 普通存活块均为 6 个、784 字节，句柄数均为 46。

#### glTF 和 GLB 主文件读取与取消

`GltfCookTests.CancelsPrimaryGlbChunksAndRetriesWithEmbeddedImageInLastChunk`
将内嵌 PNG 放在 GLB 的第三块，分别在预留前、第二和第三块初始化前、读取前、更新摘要前及全部处理后取消。
重试时检查读取和摘要次数、网格与贴图的产出，以及整份 GLB 的一次性摘要。无需记录来源的入口仍须成功烘焙且跳过来源摘要。
`CancelsBeforeParsingInvalidPrimaryJsonAndHashesTheLastByteOnRetry`
用无效 glTF 文本确认取消能在最后一个字节的摘要更新前或解析前中止。修正文件后，末尾的换行符也须计入来源摘要。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序目标文件分别链接 `762647b7` 和修改后的 `Tina.lib`。
用 64 MiB GLB 首次导入一个三角形，顶点属性放在 BIN 末尾。每组预热一对，再交替先后顺序测 12 对独立进程。
等待时间从另一线程请求取消算到 `executeSourceImportPipeline()` 返回。表中均为中位数。

| 请求取消的条件 | 旧版等待（ms） | 分块版等待（ms） | 返回时进程新增读取量（MiB，旧版 → 分块版） |
| --- | ---: | ---: | ---: |
| 独立线程延时，实际请求时刻 33.30 → 29.05 ms | 57.66 | 6.92 | 64 → 14.5 |
| 进程累计新增读取至少 8 MiB | 53.90 | 6.31 | 64 → 8 |
| 进程累计新增读取至少 48 MiB | 50.88 | 6.45 | 64 → 48 |

旧版一次读取整个主文件，按读取量触发时已经读完。分块版 36 对的取消等待均缩短，33 次在请求前最后一次采样后没有新增读取，
3 次多读了 1 MiB。取消均发生在主文件处理期间，未创建候选包和状态文件。正常导入耗时从 90.15 降至 84.94 ms，仅 8 对缩短，
峰值工作集均约 71 MiB。此处只确认本机 Debug 取消响应改善。

首次导入、增量添加及修改已有 GLB 时分别取消，再沿原路径重试，包与状态都和旧版对照逐字节一致。
只修改 BIN 末尾附近未被网格引用的一个字节也会触发重烘焙，包字节保持不变，来源状态更新。
同一进程连续取消 48 次再正常导入，预热后、取消后及重试后的 Debug CRT 普通块均为 6 个共 784 字节，句柄数均为 52。

#### glTF 贴图解码与 mip 生成期间取消

`GltfCookTests.CancelsEmbeddedPngAndRetriesWithoutAnExternalSource` 在 GLB 内嵌图片的头探测、PNG 解压、行滤波、
解码返回和写入 1×1 基础层时取消，重试只记录主文件。`CancelsProgressiveJpegDecodeAndLastMipRowBeforeRetry`
覆盖外部渐进式 JPEG 的扫描、逆变换、最后一个重采样行以及 mip 的中间行和最后一行，重试核对最小层的实际像素。
`CooksMaskWithFourTextureRolesAndSrgbEmissiveMipChain` 核对四个通道共享一次解码，处理中途取消后可重试，
底色保留透明度且其他三个通道使用全覆盖。`TextureMipChainTests.CancelsAcrossOpaqueBaseChunksWithoutChangingSharedPixels`
在 513×513 纹理的第二块复制和修改 alpha 前取消，检查输入不变，重试的全部层与预先设为不透明的参考纹理一致。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序的目标文件分别链接 `0b62b469` 与修改后的 `Tina.lib`。
三角形分别引用 2048×2048 外部 RGBA8 PNG、GLB 内嵌渐进式 JPEG，以及四个材质通道共享的同一张 PNG。
每组先预热一对，再交替先后顺序运行 6 对独立进程。下表记录另一线程发出取消请求到 `executeSourceImportPipeline()`
返回的等待时间和进程峰值工作集，均为中位数。两版发出请求时均已读完文件。测量期间本机另有并行编译负载。

| 输入与新版取消位置 | 实际请求时刻（ms，旧 → 新） | 取消等待（ms，旧 → 新） | 峰值工作集（MiB，旧 → 新） |
| --- | ---: | ---: | ---: |
| 外部 PNG，`pngInflate` | 75.03 → 76.02 | 418.69 → 6.01 | 51.03 → 47.15 |
| 内嵌 JPEG，`jpegScan` | 74.52 → 77.42 | 579.06 → 3.45 | 46.96 → 27.58 |
| 四通道共享 PNG，`textureMipRow` | 562.60 → 562.59 | 805.41 → 7.17 | 124.38 → 65.75 |

旧版均在 `gltfSource/mesh` 响应。18 对取消等待均缩短，无候选包或状态文件。对三种输入各另测 6 对正常导入，
包和来源状态均逐字节一致。正常导入耗时中位数依次为 643.61 → 617.12、712.99 → 704.29、1746.87 → 1682.01 ms，
分别有 4、4、2 对缩短，无法确认稳定提速。四通道正常导入的峰值工作集中位数从 124.37 降至 108.56 MiB，单通道基本不变。

外部 PNG 和内嵌 JPEG 首次导入取消后在原目录重试，重开均复用 4 个对象。增量添加模型和替换其贴图时，分别在 PNG 解压和 mip
输出行取消，已有包、来源和状态保持不变。重试均复用 4 个、烘焙 7 个对象，结果与旧版逐字节一致。同一进程连续取消 60 次再重试，
预热后、取消后及重试后的 Debug CRT 普通存活块均为 8 个共 912 字节，句柄数均为 46。

#### glTF 外部图片读取与取消

`GltfCookTests.CancelsExternalImageChunksAndRetriesWithPngDataInLastChunk` 用带转义空格的 URI 引用 PNG，
将像素数据放在第三块。分别在打开前、预留前、第二和第三块初始化、读取及更新摘要前、全部处理后取消。
重试时核对分块次数、解码结果、来源路径和整份 PNG 的一次性摘要，并检查无需记录来源的入口跳过摘要。
`ChecksExternalImageSizeBeforeReserveAndCancellationBeforeHeader` 检查 64 MiB 加一个字节的图片在预留前被拒绝，
无效图片头在请求取消时返回取消错误，再次导入才报告图片头错误。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序目标文件分别链接 `c3e9fb8b` 和修改后的 `Tina.lib`。
用一个三角形引用外部 PNG。第一份 PNG 为 2×2，带私有附加块，文件共 64 MiB，用来分离文件读取与像素处理的成本。
旧版单独测 9 次，读取快照、记录来源和解码的中位数分别为 34.13、54.47 和 0.06 ms。
第二份为 2048×2048 随机 RGBA8，文件约 16 MiB，无附加块。各组交替运行新旧独立进程，前 3 组各另预热一对。
下表为另一线程请求取消至 `executeSourceImportPipeline()` 返回的等待时间及返回时进程新增读取量的中位数。

| 输入和取消条件 | 对数 | 旧版等待（ms） | 分块版等待（ms） | 读取量（MiB，旧版 → 分块版） |
| --- | ---: | ---: | ---: | ---: |
| 64 MiB，延时请求，实际请求时刻 28.25 → 25.80 ms | 12 | 61.64 | 7.98 | 64 → 9 |
| 64 MiB，累计读取至少 8 MiB | 12 | 58.47 | 7.57 | 64 → 8 |
| 64 MiB，累计读取至少 48 MiB | 12 | 56.99 | 6.29 | 64 → 48 |
| 2048×2048，累计读取至少 4 MiB | 4 | 270.65 | 2.04 | 16 → 4 |

40 对的取消等待均缩短。旧版在贴图处理结束后的 `mesh` 响应，分块版在 `imageResize`、`imageRead` 或 `imageHash` 响应，
没有创建候选包和状态文件。从请求前最后一次读取计数采样到返回，38 次没有新增读取，2 次多读了 1 MiB。
2048×2048 取消组的进程峰值工作集中位数从 54.96 降至 22.90 MiB。已进入第三方解码器的调用仍须等待返回。

正常导入 64 MiB 图片的首批 12 对耗时中位数从 89.20 升至 97.39 ms。再随机排列 36 对同一输入和 12 对 2048×2048 输入，
各自平衡先后顺序。合计 48 对 64 MiB 输入从 98.55 变为 101.67 ms，23 对缩短。2048×2048 从 358.35 变为 354.86 ms，
7 对缩短。这组 Debug 结果无法确认正常导入吞吐量有稳定变化。

首次导入、增量添加、只改 PNG 附加块末字节及其 CRC 时分别取消，基线和来源保持不变。重试的包和状态与旧版对照逐字节一致。
重开复用 4 个对象，增量时复用 4 个、烘焙 4 个。外部图片累计恰好 256 MiB 时导入成功，预算耗尽或只超出 1 字节时都在第五张图预留前拒绝。
同一进程连续取消 48 次再正常导入，预热、取消结束和重试后的 Debug CRT 普通块均为 6 个共 784 字节，句柄数均为 52。

#### glTF 外部缓冲区读取与取消

`GltfCookTests.CancelsExternalBufferChunksAndRetriesWithOnlyTheDeclaredPrefix` 把三角形最后一个索引放在第三块，
在分配前、第二和第三块读取及计算摘要前、全部处理后分别取消。重试须检出末尾的错误索引。修正后核对读取和摘要次数，
并将来源记录与声明前缀的一次性摘要比较。`CountsUnconsumedTailsAgainstTheTotalExternalBufferBudget` 让每个缓冲区
只消费 104 字节，整份文件长 64 MiB。四个缓冲区正好达到总预算，第五个必须被拒绝。

2026-12-29 在 Windows x64、MSVC Debug 上，将同一测量程序目标文件分别链接 `12afdb7e` 和分块直读版的 `Tina.lib`。
使用一个三角形和 64 MiB 外部文件，顶点属性放在声明区间末尾，最后 12 字节不参与导入。这样可以单独观察缓冲区成本。
每组预热一对，再交替先后顺序测 12 对独立进程。下表记录从发出取消到 `executeSourceImportPipeline()` 返回的等待中位数。

| 取消条件 | 旧版等待（ms） | 分块直读等待（ms） | 管线返回时进程新增读取量中位数（MiB，旧版 → 分块直读） |
| --- | ---: | ---: | ---: |
| 独立线程延时，实际请求时刻中位数 58.39 → 58.87 ms | 155.11 | 16.62 | 64 → 15 |
| 进程累计新增读取至少 8 MiB | 156.94 | 13.84 | 64 → 9.5 |
| 进程累计新增读取至少 48 MiB | 134.86 | 13.24 | 64 → 49 |

旧版一次读完整个前缀，按读取量触发时计数已经达到约 64 MiB。36 对中新版等待均缩短，全部在 `bufferRead` 或 `bufferHash`
返回取消，没有创建候选包和状态文件。从发出请求前最后一次读取计数采样到返回，27 次没有新增读取，9 次多读了 1 MiB。
不取消时，12 对的进程峰值工作集均降低，中位数从 134.62 降至 71.04 MiB。完整导入中位耗时从 206.90 降至 179.18 ms，
只有 7 对缩短，无法据此判断正常导入的吞吐量是否稳定提升。

首次和增量导入取消后沿原路径重试，包与状态均和旧版未取消对照逐字节一致。增量重试复用 3 个对象、烘焙 3 个对象。
仅改动末尾 12 字节后重开仍为 `CleanReuse`，强制重建也得到相同字节。另在同一进程对第三个外部缓冲区连续取消 48 次，
再正常导入。预热后、取消结束和重试完成时，Debug CRT 普通块均为 6 个共 784 字节，进程句柄数均为 52。

`ASSET-SEC-001` 的定向门禁是 `GltfCookTests.*`：覆盖主/外部文件 64MiB 上限、短 buffer、strict UTF-8
与 percent-decoded traversal、root 内和逃逸 symlink/junction、bufferView/accessor/count/overflow、PNG
dimension/decoded-byte budget、multi-primitive 与完整 PBR fixture 回归。Windows 还直接运行完整
`tina_asset_tests`；Linux 至少用 GCC13 重新编译 `tina_asset` 与该测试 TU，并从仓库 build tree 链接同一
测试后端运行 filter。不得用只编译 TU 或临时 probe 代替测试结果。

```powershell
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_asset_tests.exe `
  --gtest_filter=GltfCookTests.* --gtest_color=no
```

`ASSET-SEC-002` 使用 `TypedPayloadMalformedCorpusTests.*` 统一登记 glTF 之外的 current-schema typed payload
恶意输入。资源炸弹用“小 payload + 超限 header/count”构造，parser 必须在按该 count 分配或发布前返回
`Result` error；只返回 borrowed view 的 parser 不存在 caller storage 发布，Prefab/World2D 则用 sentinel
storage 验证完整校验成功前旧值保持不变。下表的 `N/A` 表示 wire format 没有该类字段，不为追求表面全绿
而制造伪 UTF-8、伪 index 或把 opaque half-float image bytes 当作运行时 float 语义。

| Typed payload | 截断/长度 | 越界 index / 自引用 | 超容量/resource bomb | 非法 UTF-8 | NaN/Inf | 失败发布语义 |
| --- | --- | --- | --- | --- | --- | --- |
| Texture2D | header 截断、pixelBytes/尾随不一致 | N/A | dimension 超限，小 payload | N/A | N/A（像素为 opaque bytes） | borrowed view，不发布 owner storage |
| Sprite | 固定 40B 截断/尾随 | N/A | N/A（固定尺寸） | N/A | UV、pivot、pixelsPerUnit | borrowed view |
| Tileset | entry 截断、count/长度不一致 | unknown material flags + reserved tail | tileCount 超限，小 payload | N/A | UV | borrowed view |
| TileMap root | header/stream 截断、尾随 | Cooked root→自身 chunk dependency | layer/property/object count 超限 | layer/property/object string | cell size / object geometry | borrowed view；stream 完整验证后返回 |
| TileMap chunk | cell stream 截断、cell/nonEmpty count 不一致 | Cooked chunk id = parent id | dimension/coordinate 超限 | N/A | N/A | borrowed view |
| SpriteAnimationClip | frame/event block 截断、长度不一致 | dependency index、event range、Cooked self dependency | frame/event/per-frame event count 超限 | N/A | frame duration | borrowed view；event block 全覆盖校验 |
| StaticMesh | vertex/index block 截断、尾随、typed block 未对齐 | vertex index / submesh range | vertex/index/submesh count 超限 | N/A | bounds、vertex stream | borrowed view；形成 typed span 前验证实际地址对齐 |
| SkinnedMesh | skin/geometry block 截断、尾随 | joint parent / influence joint index | joint/vertex/index/submesh count 超限 | N/A | bounds、inverse bind、joint/vertex stream | borrowed view；完整 skin 与 geometry 校验后返回 |
| AnimationClip3D | track/time/value block 截断、尾随 | joint index、key/value exclusive-scan range | track/per-track/aggregate key count 超限 | N/A | duration、key time/value | borrowed view；全部 track 分区校验后返回 |
| Material | v3 固定 48B 截断/尾随、拒绝旧 schema | flags/reserved/alpha mode 拒绝 | N/A（固定尺寸） | N/A | base color、metallic/roughness、cutoff、emissive | borrowed value view |
| Prefab | node block 截断、长度不一致 | 零/重复 stable ID、self/forward parent | nodeCount 超限，小 payload | N/A | transform、零/非有限 quaternion | 局部 vector 完整校验后 `swap`；失败保留 sentinel |
| EnvironmentMap | image block 截断、byte count/mip 不一致 | N/A | 极端 dimension 在 byte-layout/payload budget 处拒绝 | N/A | N/A（预过滤 image bytes 为 opaque half-float encoding） | borrowed view |
| AudioClip | schema≠2、MemoryPcm PCM 截断/尾随/未对齐、EncodedStream 非 Opus 或 encodedBytes=0 | N/A | channel/frameCount 超限，MemoryPcm >16 MiB，小 payload | N/A | MemoryPcm：每个 float sample；EncodedStream：Ogg Opus 码流 | borrowed view；v1 拒绝；storage/codec 必须匹配 |
| NavigationGrid2D | table 截断/尾随、cellCount 不一致 | invalid flag/cost/reserved | dimension/cellCount 超限，小 payload | N/A | origin/cell size | borrowed view；table 完整校验后返回 |
| Fx2D | 固定 268B 截断/尾随 | dependency index / zero dependency ID / reserved | particle/trail capacity 超限 | N/A | particle/trail float fields | 返回独立 value，不发布 owner storage |
| World2D snapshot | entity/gameplay block 截断、尾随 | 零/重复 stable ID、self/forward parent | entity/gameplay count 超限，小 payload | N/A | transform 与 component values | 局部 vector 完整校验后发布；失败保留 sentinel |

本矩阵已于 2026-08-16 统一执行以下定向 gate：

```powershell
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_asset_format_tests.exe `
  --gtest_filter=TypedPayloadMalformedCorpusTests.* --gtest_color=no
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_asset_tests.exe `
  --gtest_filter=TypedPayloadValidationTests.RejectsMalformedEnvironmentMapWhenTypedRequired --gtest_color=no
```

结果为 `tina_asset_format_tests` 124/124、`TypedPayloadMalformedCorpusTests.*` 17/17、
`tina_asset_tests` 312/312，EnvironmentMap typed-required 定向验证通过。该矩阵不依赖外部资源、网络、GPU、
Physics2D 或 FreeType；`ASSET-SEC-002` 据此转为 Done。

`SpriteAnimationClip` 覆盖 payload/schema、Catalog typed view、dependency contract 与
`SpriteAnimator2D` 的 Once/Loop/PingPong、暂停、倍速和大 delta；`tina_sample_2d` 再提供
`Idle -> Walk -> HitWall` 的产品状态证据。

TileMap 当前最小回归覆盖：root schema v3 与 `TileMapChunk` v1 round-trip（含 layer/object visibility、
chunk ref、parent/layer/coord/extent/non-empty）；旧 schema、重复/零稳定 ID、非法几何/UTF-8 拒绝；recipe
显式 layer block与旧裸 `row` 拒绝；Cooker 在 Manifest 发布前验证 eager Tileset、deferred chunk dependency
和所有非零 tile localId。Runtime 还覆盖仅加载 visible chunk、demand shift 的 cancel/unload、capacity
transaction、retain overflow 自动淘汰与 demand-recency LRU、Asset async active-read move/destroy 生命周期，
同一 chunk 最高 priority 聚合、`priority desc -> layerId -> chunkY -> chunkX` 新请求顺序与已 dispatch IO 不抢占，
以及 residency generation 驱动 dirty cache 重建；render/collision 全部显式传 layer ID。desired load window
单独超 capacity 仍必须验证旧 active set 不变。产品 smoke 必须看到 `objectLayerConsumed=true`、
`objectLayerObjects=2`、唯一 role/kind 消费和 `tileMapStreamRequests/Committed/Resident=2`。priority 小切片只需运行：

```powershell
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_asset_tests.exe `
  --gtest_filter=TileMapStreamTests.AggregatesHighestPriorityAndOrdersOnlyNewRequests
```

```powershell
cmake --build --preset windows-vnext-bgfx-debug `
  --target tina_asset_format_tests tina_asset_tests tina_sample_2d --parallel 2 -- /nr:false
cmake --build --preset windows-vnext-bgfx-physics2d-debug `
  --target tina_physics2d_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_asset_format_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_asset_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-physics2d\bin\Debug\tina_physics2d_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_2d.exe --frames=300 --frame-delay-ms=0
```

## 2D Navigation

2026-09-06 玩法导航与共享 Flow field 已增加定向回归，当前本机直接 GoogleTest 39/39；四个新公开头进入
header-isolation。安装消费面使用 `tests/sdk_consumer_navigation2d`，不要求 Null-only package，且只链接
`Tina::Navigation2D`；实际覆盖动态 blocker 重规划和 stale flow 拒绝。命令/产物/hash/资源状态见
[2D 导航](navigation2d.md)，该记录不是 GPU FPS 或 Editor 验收证据。

日常 Navigation2D 修改只构建独立模块测试，并优先运行新增 suite；TileMap 转换改动同时包含
`TileMapNavigation2DTests.*`。公开头、CMake export 或产品接线完成后，再增量构建 `tina_sample_2d`。

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_navigation2d_tests tina_sample_2d --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_navigation2d_tests.exe `
  --gtest_filter="*Navigation*" --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_sample_2d.exe `
  --frames=300 --frame-delay-ms=0
```

模块门禁覆盖 `NavigationGrid2DContract` 的尺寸/flag/traversal cost 拒绝、PMR 深拷贝、初始预留/按需增长与失败事务性、
generation-safe blocker、重叠引用计数、revision、四向/对角确定性 weighted A*、严格防切角/允许切角、
destination cost 与 `pathCost`、blocked endpoint/不可达、分步取消、Grid mutation/address invalidation、query
capacity 失败保留旧结果，以及 Create 后成功 query、预留内 blocker mutation 的存储复用。新增的超预留、65536 重叠计数、
稳定 move/增长 OOM 回归源码尚未运行，编译状态见 [内存策略](memory-policy.md)。TileMap bridge 覆盖
solid tile + exact full-material-flags cost rule + property-tagged visible Rectangle、重复/零 flags/越界 cost、
wrong layer kind、tagged Point 拒绝和 non-resident chunk 原子失败。

payload/typed gate 还覆盖 `NavigationGrid2DPayloadTests.*` 与 `NavigationFxTypedViewTests.*`：32-byte header、
row-major flags/cost round-trip、reserved/layout/range 拒绝、零 dependency contract、ContentHash，以及从 Cooked
file 深拷贝 immutable data。Editor 统一 smoke 要求 bake/source revision、payload bytes、ready/published 为真且
dirty 为假；Source Import reload 后 authoring overlay 仍独立保留。

产品 smoke 还要求 schema 29 的 `navigationReady=true`、`navigationFromCookedAsset=true`、
`navigationCookedBitExact=true`、静态 Cooked grid 的 solid/rectangle/blocked=`11/0/11`、weighted/max-cost=`1/5`，
以及 Physics bridge 的 synchronizations/adds/updates/removes=`301/1/5/0`、registered/published=`1/1`。
base/dynamic/strict/corner-cut path cells/cost 均为 `5/40`，独立 weighted path=`7/60` 且未经过高代价
`(3,2)` cell；incremental expanded nodes=`1`、revision/mutations=`10/2` 与 `navigationCancelled=true`。
sample exit 0 是结构化产品接线证据；当前导航没有独立视觉结论。

## Sprite2D 自定义 fragment

`ASSET-SHADER-001` 的三个 sample 递进覆盖，改 shader payload、`ShaderBindingRegistry`、extraction 的
shader/uniform resolver 或 bgfx Sprite2D 提交路径时应全跑，因为它们各自断言的是不同的失效模式：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_asset_tests tina_scene_tests tina_render_bgfx_tests `
           tina_sample_2d_custom_shader tina_sample_2d_shader_materials `
           tina_sample_2d_shader_lighting -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_asset_tests.exe `
  --gtest_filter="ShaderBindingRegistryTests.*:AssetGpuShaderTests.*"
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_scene_tests.exe `
  --gtest_filter="SceneSpriteAssetTest.*"
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_sample_2d_custom_shader.exe --frames=32
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_sample_2d_shader_materials.exe --frames=120
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_sample_2d_shader_lighting.exe --frames=120
```

`flatMaterialTexelDistance == 0` 现在同时是自定义 sampler 的判据：那个 material 在同一 binding key 上发布
一张 1×1 青色 mask，期望色是 `(0,40,40)` 而非纹素原色。所以这个 0 不只要求 UV 正确，也要求 `s_mask` 绑在
stage 2；错一格会让 mask 采到全黑，`minimumMaterialSeparation` 掉到 0、这一项变成 26。sampler register 与
stage 的一致性另有 cook 时检查（`tina_tests --gtest_filter="ShaderSampler*"`，11 个用例），那层不需要 GPU。

`--frames=32` 对 `2d_custom_shader` 已足够（它的证据只需要两相 pinned uniform），另外两个需要 120 帧。
三者的判据都是**帧内**差分而非跨帧亮度变化：`customSpriteDelta` vs `engineSpriteDelta == 0`、
`maximumSameMaterialDelta == 0` 与 `flatMaterialSpread == 0` / `flatMaterialTexelDistance == 0`、以及 `normalVsFlatSeparation` /
`shadowedVsLit` 配 `engineControlSpread`。任何一个 sample 的 `evidenceError` 非空即视为失败，
即使 exit code 为 0——`status=ok` 与 `evidenceCollected=true` 必须同时成立。

Scene 侧的 `SceneSpriteAssetTest.*` 覆盖 shader/uniform resolver 必须成对提供、两个 ref 各自 kind 正确、
wrong-kind 与 stale handle 均 `UnresolvedSprite`、以及隐藏 sprite 不触发任何 resolver。

## Mesh3D 自定义 fragment

与 Sprite2D 共用 payload/registry/extraction，故改动那三处要连带跑 3D 侧。当前**没有** Mesh3D
shader sample，证据只到单测层：

```powershell
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_scene_tests.exe `
  --gtest_filter="SceneMeshAssetTest.*"
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_render_scene_tests.exe `
  --gtest_filter="ShaderUploadDescTest.*"
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_render_bgfx_tests.exe `
  --gtest_filter="BgfxOpaque3DGeometryTest.*"
```

`SceneMeshAssetTest.ResolvesCustomShaderForRigidAndSkinnedMeshes` 要求刚性与蒙皮 item 在同一帧
各自拿到同一对 ref（蒙皮 ref 悄悄留空仍会提交，只是跑引擎 program，所以必须逐 item 断言）；
`Mesh3DShaderWithoutUniformResolverIsUnresolvedMesh` 要求半套 binding 在任一 resolver 运行前
就以 `UnresolvedMesh` 失败。`ShaderUploadDescTest.AcceptsMesh3DBecauseBothDrawPathsCanBindIt`
钉住共享校验器接受 Mesh3D —— 这里拒绝而 backend 能链接就是不可达能力，这里接受而 backend
不链接就是 headless 绿、真后端红。**未覆盖：** GPU 上真的用自定义 Mesh3D fragment 画过一帧，
没有像素证据。

## CameraFollow2D

`CameraFollow2DTest.*` 归属 `tina_scene_tests`，覆盖非法 config/step 事务失败、dead zone、最大速度、
world-bounds clamp、viewport 大于 world 时按轴居中、previous/current simulation center 与 presentation
interpolation。产品 smoke 还要求 `cameraFollowUpdates>0`、已 primed 的 simulation center，且存在
`cameraInterpolatedExtracts>0`；streaming 使用 current center，render extraction 使用 interpolated center。

## 2D-FX

`tina_asset_format_tests`、`tina_asset_tests` 与 `tina_scene_tests` 分别覆盖 `Fx2DPayloadTests.*`、
`NavigationFxTypedViewTests.*` 和 `Fx2DFactoryTests.*`：固定 268-byte payload、reserved/range/capacity 拒绝、
恰好一个 required Sprite dependency 与 payload AssetId 对账，以及 factory 创建 Particle/initial burst/Trail 和
空 Sprite fail closed。`tina_scene_tests` 还覆盖 `ParticleSystem2D` / `Trail2D` 的 Create 固定 PMR allocation 与失败
回收、300帧无 storage growth、固定 seed 可复现、burst validation/capacity/stable-key failure 原子性、
stable key 过期后不复用、update preflight 零发布，以及向 `RenderSceneWriter` 的 lifetime/size/color/width
extraction 和 writer capacity failure。A3 进一步覆盖 weak Sprite Handle 保留、空 handle 发布前拒绝、
stale/wrong-kind/missing/zero resolver fail closed、空集合不解析与 Trail 每次非空 extraction 只解析一次。
专项为 Particle 18/18、Trail 13/13；A5 新增 3D Handle 边界后，完整 `tina_scene_tests` 为91/91。

```powershell
cmake --build --preset windows-vnext-debug --target tina_scene_tests --parallel 2 -- /nr:false
out\build\windows-msvc-vnext\bin\Debug\tina_scene_tests.exe --gtest_color=yes
```

product-2d gate 还必须构建并直接运行上述三个 executable，再验证 sample 的 `evidenceSchema=29`。通用结构化
字段包括 `texturesUploaded=3`、`spriteBindingTextures=3`、`spriteTextureLeasesAcquired=3`、
`spriteTextureRetirementsAccepted=3`、`spriteBindingRegistryReleased=true`、
`spriteTextureHandlesInvalidated=3`、`spriteTextureRetirementRecords=3`、
`spriteTextureRetirementReleased=3`、`spriteTextureRetirementLive=0`、
`spriteBindingResolverHits>0`、`tileMapSpriteBindingResolverHits>0`、`particleSpriteBindingResolverHits>0`、
`trailSpriteBindingResolverHits>0`、`sprite2DLightingConfigured=true`、`authoredPointLight2DCount=3`、
`pointLight2DCount=2`、`culledPointLight2DCount=1`、
`shadowOccluder2DCount=2`、`softShadowPointLight2DCount=2`、`normalMappedSpriteCount=1`、
`sceneLightingFrames=submittedRenderFrames`，并要求
`submittedRenderFrames + skippedSuspendedSurfaceFrames=renderExtractions`、
`particleCapacity=12`、`particleRandomSeed=1414090305`、`particleEmitted=10`、
`trailCapacity=8`、`trailSegmentsCreated=3`、`trailBreaks=1`，以及32字符小写 hex
`fxInitialFingerprint`；该 fingerprint 的哈希输入内部 schema 为2。Theme 门禁还要求
`uiThemeDemoRequested=true`、`uiThemeSwitches=2`、`uiThemeButtonActivations=0`、
`uiThemeFinalLight=false`。TreeView 门禁还要求13个 logical item、12个 materialized slot、两次 selection、
最终 stable key `402`/index `12`、滚动、Theme paint 与 Tree/TreeItem selected semantics。300帧 gate 进一步要求
Flow base/pause Screen push/pop=`2/1`、Back/Confirm/Menu action register/clear=`4/4`；无人输入 smoke 要求
`uiFlowBackActionInvocations=0`、`uiFlowConfirmActionInvocations=0`、`uiFlowMenuActionInvocations=0`、
`pauseOpenActionInvocations=0`、`pauseAutoResumeRequests=1`。Runtime UI 定向测试证明 Escape/Gamepad East Back、
未被 focused control 消费的 Enter/Keypad Enter/Gamepad South Confirm，以及未被 TextEdit 优先消费的
P/Gamepad Start Menu 会调用对应 callback；匹配 Up 在 Screen pop 后仍被消费，无 callback 时 gameplay
transition 保留。300帧 gate 还要求
`particleExpired=0`、`particleActive=10`、
`particleExtracted=10`、`trailActive=3`、`trailExtracted=3`。这些字段证明固定配置下的 simulation/extract
数量与初始状态指纹；`pixelCaptureOk` 和单机 golden/非空窗口证据仍单独证明可见输出。

## UI 与视觉

UI 逻辑门禁至少包括：

- generation/root ownership、容量失败与 PMR 回收；
- layout/hit/paint/semantics 的事务提交；
- 50,000 层 structure/layout/hit/paint 非递归 stress 与 popup stable publication；
- routed input、default action、consume/claim、reset/cancel；
- Flow Layer/Screen publication、Back/Confirm/Menu callback 生命周期、Dropdown-first Back、focused-control-first Confirm、TextEdit-first printable P 与 exact Down/Up latch；
- Button/Checkbox/Slider/ProgressBar/RadioButton/TextEdit 的 kind/property/错误路径；
- UTF-8、LF/soft-wrap 多行 TextEdit、UAX #29 grapheme 子集边界编辑、IME preedit/commit/cancel、
  committed caret geometry、Windows IMM32 placement conversion/clear 与 Glyph atlas/FreeType adapter；
- Runtime phase facade 过期、sticky error 与跨 root 拒绝。

Visual 证据必须同时记录 sample 返回码、client-area 尺寸、是否强制终止、blank/black 比例、字体来源和
截图。初始化白帧不得作为稳定画面；截图通过也不能替代 UIA/AT-SPI。

2D/3D 产品 sample 还提供 backend primary-frame 的单机像素门禁。第一次运行采集
`pixelFingerprint`，第二次把同机、同 backend、同尺寸、同资源版本的值传回 exact golden 参数：

```powershell
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_2d.exe --frames=300 --frame-delay-ms=0
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_2d.exe --frames=300 --frame-delay-ms=0 `
  --expect-pixel-fingerprint=<first-run-pixelFingerprint>

out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_3d.exe --frames=30 --frame-delay-ms=0
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_3d.exe --frames=30 --frame-delay-ms=0 `
  --expect-pixel-fingerprint=<first-run-pixelFingerprint>
```

通过必须同时看到 `pixelCaptureOk=true`、非零 width/height/bytes、
`pixelGoldenChecked=true` 与 `pixelGoldenMatched=true`。该 exact hash 是 machine-local gate，不得跨 GPU、
driver 或 backend 复制为通用金标。需要可人工查看的 PNG 与 blank/black 分析时，再使用
`tools/windows/CaptureSampleWindow.ps1 -RequireNonBlank`；内置 hash 不替代该窗口证据。
bgfx 截图回调是异步的；backend 在最终 present 后使用有界120-frame/1ms poll wait 等待 render thread
交付。超限必须保留 `FrameCaptureFailed`，gate 不得通过 PowerShell 盲重试把首次失败掩盖为成功。

**`pixelFingerprint` 在同机、同二进制上也会偶发漂移。** 2026-08-29 实测：连续 6 次 `tina_sample_2d
--frames=300`，前两次得到 `76bc083a…` 与 `58f17167…`，后四次稳定在既有基线 `1428d901…`；全部 6 次
`status=ok` 且 `pixelGoldenMatched=true`。所以**单次指纹变化不构成回归证据** —— 在把它当成渲染改动的信号
之前，先不带 `--expect-pixel-fingerprint` 连跑几次，分辨拿到的是稳定值还是漂移值。判断 sample 是否健康优
先看 `status=ok` 与 `evidenceFingerprint`（实测稳定，且是逐字段的行为证据）。漂移根因未查明（疑与首帧
合成/驱动时序有关，参见本文档关于「初始化白帧不得作为稳定画面」的既有约束），故此处只记录现象与应对，
不声称已定位。

## Physics2D 与 Audio

完整 product-2d 图直接运行：

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_navigation2d_tests tina_scene_tests tina_physics2d_tests tina_ui_tests tina_runtime_ui_tests tina_ui_render_integration_tests `
           tina_ui_freetype_tests tina_audio_tests tina_audio_miniaudio_tests tina_sample_2d --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_navigation2d_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_scene_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_runtime_ui_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_render_integration_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_ui_freetype_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_physics2d_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_audio_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_audio_miniaudio_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_sample_2d.exe `
  --frames=300 --frame-delay-ms=0 --ui-theme-demo --ui-tree-demo
```

miniaudio null-device 证明 adapter callback/mix/lifecycle，不证明真实扬声器质量。Physics2D Release bench
是模块基线。统一 schema 使用 `tina_bench`（ADR 0018 schema v1；共享机仅 provisional）。

Audio N7 模块门禁除 one-shot/pitch/pan/fade 外，还覆盖 fixed ring 的 submit/mix/EOF/retire、非 EOF
underrun 静音恢复、整块原子 submit 与 wrap、completion ring 满时 terminal debt、mix-slot reuse ABA、
wrong-owner/bounded shutdown、active callback reader quiescence、terminal absorbing、fractional stream 最小
容量和 terminal priority。关键测试入口包括：

- `PcmStreamSubmitsMixesSignalsEofAndRetires`；
- `PcmStreamUnderrunOutputsSilenceWithoutFakingEof`；
- `PcmStreamSubmitIsWholeChunkAtomicAndWraps`；
- `PcmStreamCancelCompletionSurvivesFullCompletionRing`；
- `DeferredStreamTerminalDoesNotClearReusedMixSlot`；
- `PcmStreamValidationWrongThreadAndShutdownAreBounded`；
- `PcmStreamCancelConcurrentWithRealtimeMixRetiresExactlyOnceBeforeReuse`；
- terminal absorbing/priority、cancel-vs-EOF exactly-once 与 concurrent shutdown 回归。

`MiniaudioDeviceTest.NullBackendConsumesBoundedStreamEofAndCancel` 验证 adapter 作为 realtime consumer 的
EOF/Cancel 路径。产品 300帧还要求 `audioStreamQueued/submitted/eof/mixed/drained/stopped/retired=true`、
submitted/consumed frame 数一致且 `audioStreamUnderrunFrames=0`；当前 product evidence schema 为29。

Physics2D 模块门禁覆盖：`createBody/createShape/createJoint` 独立 generation、多
Box/Circle/Capsule/ConvexPolygon/Chain shape/body、polygon 3..8 顶点严格凸性/非共线/非自交与 local
center/angle transform、shape 单独销毁、sensor enter/exit、Distance/Revolute/Prismatic joint 的
create/query/destroy、spring/limit/motor state、body 级联退休 shape/joint、wrong-world/stale/capacity/PMR
rollback，以及 Chain 4..64 finite/separation/static-only/non-sensor/open-loop lifecycle、multi-segment AABB/ray
query 去重与 TileMap bridge/CharacterController coexistence。产品 300 帧还要求
`physicsSensorEnters>0`、`physicsSensorExits>0`、`physicsJointReady=true`、
`physicsConvexPolygonReady=true`、`physicsRevoluteJointReady=true`、`physicsPrismaticJointReady=true`、
`physicsChainReady=true`。

## Network gate

`tools/windows/RunNetworkGate.ps1` 固化 NET-001 拓扑，跨**两棵**构建树，因为传输层无条件
构建而 TLS 是可选 feature：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/windows/RunNetworkGate.ps1 `
  -OutJson artifacts/gates/network-<date>.json
```

`windows-msvc-vnext` 跑 `tina_network_tests` 与 `tina_sample_network`；
`windows-msvc-vnext-network-tls` 跑 `tina_network_tls_tests`。`-SkipTls` 只在无法提供
mbedTLS 时使用 —— 那样这轮门禁对 TLS 不构成任何证据，故不是默认。

三条断言方式值得说明：

- **sample 跑两次并要求逐字节一致。** 确定性比任何单个字段更重要:运行间有差异意味着
  状态跨帧泄漏或计数器读到未初始化内存。
- **按 JSON 字段做类型比较,不用子串正则。** `httpStatusCode\":200` 这种无锚点模式也会
  匹配 2000,于是一个多出一位的值会静默通过。这条沿用 `RunProduct2dGate.ps1` 的做法。
- **TLS 侧显式要求四个握手用例出现在 OK 列表里**（可信证书连通、主机名不匹配拒绝、
  HTTP over TLS、WebSocket over TLS）。它们是「TLS 编译过」与「TLS 能用」的分界;一个
  跳过了它们的全绿套件对握手不构成证据。

`tina_network_tests` 预期恰好 1 个 skip（本宿主 loopback 吞下多兆字节发送,真实背压
不可达）。门禁记录该数量,使第二个无关的 skip 无法藏在它后面。

**2026-08-29 证据：** `artifacts/gates/network-20260829.json` —— `ok=true`、
`skips=1`、sample 两次运行逐字节一致、`tcpConnectionsAccepted=3`、
公开头扫描 299/299、`readPlatformAnchors=True`（Windows ROOT store 真实读取）。

Windows 同轮 product-2d 拓扑由 `tools/windows/RunProduct2dGate.ps1` 固化：包含
`tina_navigation2d_tests`、`tina_scene_tests` 的上述测试 executable 全部 exit 0 后，再跑 sample 300 帧并校验
`productGate=bgfx-physics-freetype-audio` 与 schema 29 Theme、TreeView、UI Flow、Sprite owner/retirement、
TileMap/Particle/Trail Handle resolver，并校验 `authoredPointLight2DCount=3`、`pointLight2DCount=2`、
`culledPointLight2DCount=1`、两条 `ShadowOccluder2D` 和逐次 submitted lighting snapshot 字段；schema 16 的
双灯双遮挡历史字段继续保留，同轮 `tina_scene_tests` 还覆盖 N3 camera-space culling 的容量与失败语义；

2026-08-13 六项 2D 收口证据：`tina_asset_format_tests` 96/96、`tina_asset_tests` 298/298、
`tina_navigation2d_tests` 16/16、`tina_scene_tests` 156/156、`tina_physics2d_tests`（含 Chain 与
PhysicsNavigationSync bridge）、`tina_editor_tests` 114/114、`tina_editor_app_tests` 13/13。
`tina_sample_2d` 300帧 exit 0 且 `evidenceSchema=29`；Editor 2D/3D 60帧 auto-demo 均 exit 0。完整
product-2d gate 在已通过全部 test executable 与产品 sample 后，发现 Shadow/NormalMap 子脚本仍期望旧
evidence schema；同步为29后，仅重跑失败或直接受影响项：
`RunProduct2dShadowVisualGate.ps1` 与 `RunProduct2dNormalMapVisualGate.ps1` 均 exit 0，且各模式 A/B 可重复、
on/off 或 soft/hard 像素与结构 fingerprint 均存在差异。
N4 另以 committed soft count=2 和 soft/hard 四跑差分覆盖连续 penumbra；N5 再断言默认
`normalMappedSpriteCount=1`、3份 Texture lifecycle，并调用 normal on/off 四跑差分脚本。

2026-08-14 已通过的 Windows 同轮 product-3d 拓扑由 `tools/windows/RunProduct3dGate.ps1` 固化
（TEST-003）：当时默认使用
`windows-msvc-vnext-bgfx-ui-freetype`，直接构建并运行 Core、Scene、AssetFormat、Asset、bgfx Render、
UI、Runtime UI、UI Render bridge 与 FreeType 测试，再执行300帧
`--ui-theme=dark --ui-theme-demo --ibl=on --point-shadow=on --skin-animation=on`。
当前断言以 product-3d evidence schema 16 为准（3 Mesh / 4 Material / 3 共享 Texture、skinned mesh=`1`、
joints=`2`、point/spot 各 authored/committed/culled=`3/2/1`、CSM cascade=`4`、spot/point shadow
authored/submitted=`1/1`、EnvironmentMap 上传/bind/clear/retire 与 `2/4/3/4×4` 尺寸、retirement ledger
全部 Released 且归零、Dark→Light→Dark 与 final-present capture）。schema 15 及更早的逐字段数值只保留在
git history，不作为当前预期；shadow 字段只证明配置与固定级联数，GPU 实绘由 bgfx contract 与产品视觉 gate
证明。开发期 resize 定向 smoke 可直接使用 `--width=1280 --height=720` 与 `--width=1440 --height=900`，
无需重跑完整 gate：

```powershell
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_3d.exe --frames=30 --frame-delay-ms=0 --width=1280 --height=720
out\build\windows-msvc-vnext-bgfx\bin\Debug\tina_sample_3d.exe --frames=30 --frame-delay-ms=0 --width=1440 --height=900
```

完整 gate 还以默认 `IblComparisonFrames=30` 执行 `--ibl=on` 两次和 `--ibl=off` 两次；每次都由 sample
自校验 EnvironmentMap upload/retire 与条件 bind/clear。脚本要求同模式全帧及中央 3D RGB ROI fingerprint/
通道总量稳定、on/off ROI fingerprint 不同，并通过自动回收的临时 raw RGB capture 计算逐像素 L1；L1 至少
达到 ROI 每像素 1 个 code value。alpha、顶部标题、右侧 inspector 与底部状态栏不参与 IBL 可见性结论。
随后 gate 复用一份 `--ibl=on --point-shadow=on --skin-animation=on` baseline，执行一次
`--skin-animation=off`：off 仍需 Animator update/skinned draw=`30/30`、palette joints=`2`，但 pose changes=`0`；
on/off ROI fingerprint 必须不同，raw RGB 长度必须精确等于 pixel count×3，逐字节 L1 至少为 ROI pixel count。
再执行一次 `--point-shadow=off`；off run 的
point shadow authored/submitted 必须为 `0/0`，两次中央 3D RGB ROI fingerprint 必须不同且逐像素 L1 大于0。
三类比较的临时 raw RGB capture 都在脚本 `finally` 退出前回收。

2026-08-15 已通过 schema 16：所有既有运行默认增加 `--transparency=on` 并校验统一透明提交统计；另增加
一次 `--transparency=off`，复用 IBL-on baseline 完成 RGB fingerprint 与逐字节 L1 差分。透明 comparison
与既有 IBL、skin-animation、point-shadow capture 均由同一个 `finally` 路径回收。

历史 N16.4 的两轮验收命令（两轮均为脚本默认 `windows-msvc-vnext-bgfx-ui-freetype` topology）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunProduct3dGate.ps1 `
  -SkipConfigure
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\windows\RunProduct3dGate.ps1 `
  -SkipConfigure -SkipBuild -OutJson artifacts\gates\product-3d.json
```

推荐用法是先 `-SkipConfigure` 执行 build、测试与 sample，再以
`-SkipConfigure -SkipBuild -OutJson artifacts\gates\product-3d.json` 无重建复验并写报告 `ok=true`。
历史逐 executable 计数（2026-07-29 基线的 `tina_tests` 335/335 等）已被当前数量取代，只保留在 git
history；测试数量属易变证据，不在本文固化。

2026-07-30 当前 DirectionalLight3D 提交候选使用 MSVC 14.50 `cl.exe` 和上述第一条命令完成同轮
build、测试与300帧 sample。`tina_tests` 336/336、`tina_scene_tests` 96/96、
`tina_asset_format_tests` 59/59、`tina_asset_tests` 204/204、`tina_render_scene_tests` 41/41、
`tina_render_bgfx_tests` 63/63、`tina_ui_tests` 488/488、`tina_runtime_ui_tests` 97/97、
`tina_ui_render_integration_tests` 16/16、`tina_ui_freetype_tests` 3/3、`tina_ui_uia_tests` 12/12；
`tina_sample_3d` 300帧 exit 0，最终输出
`product-3d gate ok schema=5 frames=300 theme=dark-light-dark collections=list-tree`。

文档扫描（DOC-002）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\docs\CheckDocs.ps1
```

健康输出必须同时含 `markdown_files=` 与 `errors=0`。没有 `markdown_files=` 那行说明脚本崩了，
不是通过。未知 target 现已扫描 `add_custom_target` 与 `tina_add_*_frontend` helper。

UI-003 单机视觉 ROI 门禁（映射单测之外的截图证据；排除 PrintWindow 白帧；可选 baseline 比对）：

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\windows\RunUi003VisualGate.ps1 `
  -SkipBuild -OutDir artifacts\screenshots\ui-003-visual
# 写入/更新本机金标（同机回归）：
#   ... -WriteBaseline
# 默认读取 tools/windows/baselines/ui-003-sample2d-960x540.json
# 当截图 raster 与 logical 尺寸不同时，自动选择同目录的
# ui-003-sample2d-960x540-raster-Npct.json，避免跨采样密度比较 avgRgb。

# 逻辑 / content-scale-like 尺寸矩阵（非 OS Settings DPI；sample --width/--height）
# 含 960×540 / 1200×675 / 1440×810 / 1280×720 / 1920×1080；按尺寸 ROI baseline
powershell -ExecutionPolicy Bypass -File .\tools\windows\RunUi003SizeMatrix.ps1 -SkipBuild
# 首次/刷新各尺寸 baseline：
#   ... -WriteBaselines
```

**已证明：** ContentScale* 映射单测；单机 ROI + blankLike 排除；设计 960×540 absolute 布局 baseline；
逻辑窗口 content-scale-like 矩阵；sample JSON `logicalPixel*` / `framebufferPixel*` / `contentScale*`
一致性（GLFW metrics，非 COM DPI API）；**字体 identity fingerprint**（`fontFingerprint`：env
`TINA_UI_FONT_PATH` / repo fixture path、`sha256`、`freeTypeLikelyOn`、`identity`；baseline schema 3；
与 baseline 不一致时默认 fail，`-AllowFontFingerprintMismatch` 可 provisional 跳过 ROI 比对）。ROI `rectPx`
比较前会按各自 logical-to-capture scale 还原为 logical rect；avgRgb 金标按 raster scale 分文件保存。同一
Windows 宿主在用户切换 OS 设置后已完成 100%/150%/200% 对应 baseline 与独立复跑；100%/150% 另以
`PER_MONITOR_AWARE_V2` Win32 探针确认 system DPI 为 96/144。

**未证明：** 多显示器混 DPI；跨 GPU 像素金标。

## Android 平台后端

`tina_platform_android_tests` 是纯契约断言（无窗口、无 GPU、无 JNI），所以它**能**在宿主交叉编译后推到设备
或模拟器上直接跑 —— 这是它与 compile-only 的区别。宿主没有 preset（理由见
[building.md](building.md)）：

```bash
export ANDROID_NDK_HOME=/path/to/Android/Sdk/ndk/28.2.13676358
cmake -S . -B out/build/tmp-android-x64 -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$ANDROID_HOME/cmake/3.22.1/bin/ninja.exe" \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
  -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DVCPKG_TARGET_TRIPLET=x64-android -DANDROID_ABI=x86_64 -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Debug -DTINA_BUILD_TESTING=ON -DTINA_BUILD_EXAMPLES=OFF \
  -DTINA_BUILD_BENCHMARKS=OFF -DTINA_BUILD_PLATFORM_GLFW=OFF -DTINA_BUILD_SHADERS=OFF \
  -DTINA_BUILD_PHYSICS2D=OFF -DTINA_BUILD_AUDIO_MINIAUDIO=OFF \
  -DTINA_BUILD_UI_FREETYPE=OFF -DTINA_BUILD_UI_UIA=OFF -DTINA_BUILD_RENDER_BGFX=OFF
cmake --build out/build/tmp-android-x64 --target tina_platform_android_tests
adb push out/build/tmp-android-x64/bin/tina_platform_android_tests /data/local/tmp/
adb shell chmod 755 /data/local/tmp/tina_platform_android_tests
adb shell /data/local/tmp/tina_platform_android_tests --gtest_color=no
```

在 Git Bash 下必须 `export MSYS_NO_PATHCONV=1`，否则 `/data/local/tmp` 会被改写成一个 Windows 路径，
`adb push` 报 `secure_mkdirs() failed` 而**退出码仍是 0**、随后的 `chmod` 才失败。

**2026-08-30 记录：80/80** 在 Android 36 x86_64 模拟器实机通过（较上轮 +20：preedit 状态机全表含两条
「什么都不发」、`Ended` 必先于其文本的顺序、光标 UTF-16→codepoint 换算与夹取、512 边界与溢出拒绝、
窗口销毁取消在飞组词、caret latch 与 physical 转换、非法几何拒绝、读取不清除）。同轮宿主侧
`tina_tests` 455/455、`tina_ui_tests` 839/839、`tina_runtime_ui_tests` 151/151、
`tina_platform_glfw_tests` 53/53。

实机四条输入路径共存实测：`keys=1 textCommits=1 composition=1/1/1/0 editCodepoints=2`，
`presses`/`releases` 平衡，`droppedTouches=0 droppedKeys=0`，零 `FATAL`。旋转（native window 替换，
ADR 0034 路径）后计数从 0 重新开始且继续增长 —— 这是**预期**的：manifest 刻意不排除 `configChanges`，
所以 Android 会重建 activity。判读时看的是「旋转后帧数继续爬升且无 error」，不是「计数保持连续」。

#### Android Vulkan 帧延迟对照

使用同一台高刷新率真机、相同场景、屏幕模式和温度条件。以下命令用于已安装当前调试包的开发设备。
显式 Vulkan 请求失败时不会回退到 GLES。每次切换参数重新创建进程，检查日志里实际的 renderer 和 vulkanFrameLatency。

```bash
adb shell am start -S -n dev.tina/.TinaActivity --ez tina.vulkan true --ei tina.vulkanFrames 1
adb logcat -s Tina:I
adb shell am start -S -n dev.tina/.TinaActivity --ez tina.vulkan true --ei tina.vulkanFrames 2
adb shell am start -S -n dev.tina/.TinaActivity --ez tina.vulkan true --ei tina.vulkanFrames 1 --ez tina.probePixels true
```

可附加 `--ei tina.probeHz 120` 请求当前窗口的刷新率，实际取值以设备日志为准。该选项只对诊断窗口生效。
两组关闭读回的运行各舍弃首个窗口，再分别比较至少三个连续 120 帧窗口的 `frameProbe`。记录刷新率、Choreographer 帧间隔和
native tick 墙钟耗时的 P50/P95。两组单独启用 `tina.probePixels` 检查首批画面、连续显示、横竖屏切换、后台恢复。
`surfaceProbe` 通过 PixelCopy 对 SurfaceView 取 64×64 样本，统计至少一个 RGB 通道达到 8 的像素。
首帧无数据与读回错误单独记录。非黑测试场景持续 0 个亮点应调查。读回不能证明最终合成屏幕正确，须同步核对实机显示。

安装启用渲染的 debug 和 androidTest 包后，可用 `adb shell am instrument -w -e frames 1 -e hz 120 -e pixels true dev.tina.test/dev.tina.TinaRenderInstrumentation`
执行非黑画面检查。将 `pixels` 设为 `false` 可改为四个纯计时窗口，两项分别用 `frames 2` 复测。每次独立启动。
画面检查覆盖初始、返回前台和旋转三段，每段要求有完整的帧窗口及至少两次非黑读回。

**IME 相关的验证边界要说清楚。** 非 ASCII 与组词过程**都无法**从测试工具注入：`adb shell input text` 按
keycode 合成，既表达不了代理对、也不携带组词区。故 APK 提供两条诊断入口，都走**与真实键盘完全同一条**
`InputConnection` 路径而非绕过转换伪造结果：

```bash
adb shell am start -n dev.tina/.TinaActivity --ez tina.commitEmoji true   # U+1F600 走 commitText
adb shell am start -n dev.tina/.TinaActivity --ez tina.composeText true   # ni→nihao→commit 你好
adb logcat -s Tina:I    # 看 composition=start/update/end/cancel 与 preeditDrawn / editCodepoints
```

`composeText` 每 30 帧推进一步：TextEdit 需要一个已提交的帧才可聚焦，且分帧才能让 preedit 在屏幕上停留
足够久、各 stage 落在不同 poll。判读时 `preeditDrawn=true` 是关键 —— 平台的 stage 计数在**无 TextEdit
聚焦**时照样递增（`routeTextComposition` 走「无焦点」分支返回未消费），所以计数递增而 `preeditDrawn` 恒为
false 恰好就是「平台通了、UI 从未看见」。`editCodepoints` 上升则证明组词最终落成了真实文本，而不是画了一段
preedit 又被丢掉。典型序列：第 120 帧 `composition=1/1/0/0 preeditDrawn=true editCodepoints=0`，
第 180 帧 `1/1/1/0 preeditDrawn=false editCodepoints=2`。

**两条判读陷阱，都实测踩过：**

- **先点面板再按键会让 `keys=` 归零**，因为点击把焦点从 TextEdit 移走了（正确行为）。反过来说，**聚焦的
  TextEdit 会消费除 Tab / Enter / Escape 以外的每一个键**，所以方向键在有文本框聚焦时也不产生 action。
  按顺序验：先按 Enter（此时 TextEdit 仍聚焦），再点面板。
- **进度行突然停止而 `Tina` tag 里什么都没有时，先看 `adb logcat -s AndroidRuntime:E`。** 帧循环跑在
  Handler Runnable 上，Java 异常会静默杀掉它。实测：`CursorAnchorInfo.Builder.build()` 在设了位置却没设
  matrix 时抛 `IllegalArgumentException`，而这条路径**只有真实输入法索取 cursor updates 时才走到** ——
  比任何脚本化诊断都晚，所以在那之前从未被执行过。

**未证明：** ① **候选窗是否真的跟随光标。** `CursorAnchorInfo` 已按 `requestCursorUpdates()` 上报，但某个
输入法是否索取、候选窗是否真的跟着走，不由本工程决定，需要一个会索取 cursor updates 的中文输入法加人眼；
归 `TEXT-001`。② **真实中文/日文输入法的完整组词矩阵**（`composeText` 证明的是链路，不是任一具体输入法的
行为）。③ **真机 Vulkan 路径**（模拟器 `vulkan.ranchu.so` 在 swapchain 创建时 segfault，只能验证 GLES）。

## Linux 与 sanitizer

Linux 门禁必须记录 compiler、stdlib、CMake、vcpkg baseline、display backend 和 sanitizer 环境。
Clang preset 通过 chainload 固定 libstdc++15；Ubuntu 默认旧工具链不能冒充正式结果。

### Compile-only 不是测试门禁

任务只要求验证 Linux 编译兼容性时，必须显式记录 `mode=compile-only`。该模式最多对当前
source/toolchain/target tuple 执行一次 configure 和一次最小 target build，不运行 GoogleTest、sample、
workspace smoke、visual/platform gate；即使构建生成了测试 executable，`testRuns` 和 `sampleRuns` 也必须为0。
已有匹配指纹的成功编译结论时直接复用，不重复编译，更不能为了“确认”而重跑测试。

compile-only 取得退出码和首个错误后立即进入资源收尾，成功与失败执行同一规则。Docker/临时 worktree
产生的 build、staging、install、consumer tree，以及本轮容器、volume、一次性镜像/缓存、编译/helper/watchdog
进程和 agent 都必须定向回收。失败产物只允许保留到错误完成记录，不得跨任务保留。完整生命周期与保留例外
见 [building.md](building.md#linux-compile-only-与临时资源生命周期)。

### Docker Desktop（Windows 宿主）— GCC13 Null 子图

见 [m12-evidence-linux.md](evidence/m12-evidence-linux.md)。快捷：

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\windows\RunLinuxDockerGate.ps1 `
  -Gate gcc13-null -OutJson artifacts\gates\test-001-linux-gcc13-null.json
```

2026-07-23 tip `e0d94faa`：GCC13 Null exit 0。  
2026-07-24 tip `d883d787`：GCC13 Platform/GLFW + Xvfb exit 0（34/34）。  
2026-07-24 tip `66374135`：Clang22 Null + Clang22 sanitizer Null 全 executable exit 0。  
详见 [m12-evidence-linux.md](evidence/m12-evidence-linux.md)；TEST-001 主验收已关。

### 本机 Linux / Clang sanitizer

```bash
cmake --preset linux-clang22-vnext-sanitize
cmake --build --preset linux-clang22-vnext-sanitize-debug \
  --target tina_tests tina_ui_tests tina_runtime_ui_tests tina_ui_render_integration_tests tina_sample_null

ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
LSAN_OPTIONS=exitcode=23 \
./out/build/linux-clang22-vnext-sanitize/bin/tina_tests --gtest_color=no
```

其余 executable 逐个运行。只有 GLFW/X11 进程允许使用已记录的 `_XimOpenIM` 精确 suppression；基础、
Asset、UI、RenderScene 测试不得继承宽泛 suppression。

## 证据记录模板

每次正式门禁至少记录：

```text
commit/worktree: <sha + dirty files if any>
date/platform/toolchain: <...>
preset/configuration: <...>
mode/runs: <gate | compile-only; configure/build/test/sample 次数>
build command + exit code: <...>
test/sample command + exit code: <...>
test summary / structured JSON: <...>
visual/sanitizer evidence: <not run | path/result>
resource cleanup: <all temporary trees=absent; ownedTemporaryBytesAfter=0; processes/containers/volumes/images/owned cache/agents=0>
retained caches: <owner + path-or-id + bytes + 保留原因；没有则为 none>
cleanup status: <complete | incomplete + 未回收或 unknown 项>
known limitations: <...>
```

测试日志不得包含 token、凭据、用户名或不必要的绝对路径。

### 资源清单与写入一致性

`CookedAssetWriterTests.HeaderPlanMatchesWrittenFileAndFailedWritesPreserveOutput` 覆盖三种对齐、对象头回读和写入失败时的输出保护。
`CatalogCookTests.ManifestOnlyCookMatchesPublishedBytesForUnsortedInputs` 以逆序输入生成清单，与实际暂存包中的 manifest 逐字节比较，同时覆盖空 payload 被拒绝的路径。

### 资源上传与热重载回归

- `NullUploadLedgerTest` 检查跨 ledger 票据隔离、移动所有权、暂存软预算、PMR 分配失败后的重试。
- `AssetGpuUploadTests` 检查保留 Ready 票据时的小预算轮询、提前退役和槽位复用、共享 ledger 的析构清理。
- `AssetStoreTests` 和 `GenerationPoolTest` 检查错误类型、按类型统计、失败上传的延迟回收及存活租约的独立释放。
- `AssetSystemCatalogReloadTests` 和 `SourceImportPipelineTests` 覆盖校验级别、干净基线复用、手动上传忙时重试和依赖先行。
- `AssetSpriteRenderTests` 拒绝 ID 不匹配的参考纹理。`SceneExtractTest.CameraAndMeshEqualityIncludesProjectionViewportAndLocalBounds`
  覆盖相机投影、视口和网格局部包围球的值比较。

`tina_sample_asset --frames=60 --staging-budget-bytes=1` 可观察单个超大文件的推进。无 `--catalog` 时使用合成 Sprite 和纹理。
成功时 `peakStagingBytes` 可以超过 1，`stagingBytes` 应归零。`gpuBackpressure` 累计提交受阻次数，实际次数取决于 IO 完成顺序。
`residentCookedFileBytes`、`leasedCookedFileBytes`、`texture2DResidentBytes` 取自根资源卸载前。
`pendingUnloadBytes` 在仍持有租约时采样。释放后 `pendingUnloadBytesAfterRelease` 应归零，
`residentBytesAfterRelease` 可能仍包含根资源依赖。`peakResidentCookedFileBytes` 记录整个 Store 生命周期峰值。
