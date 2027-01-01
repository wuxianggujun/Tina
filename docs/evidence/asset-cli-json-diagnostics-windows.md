# Windows 资源 CLI 输出诊断记录

本页记录 2027-01-01 对 [BC1 发布过程](bc1-texture-import-windows.md)中间歇 JSON 解析失败的后续工作。
本轮只修改 Python 验证工具和文档，未修改 Runtime、Editor、CLI 二进制或正式 SDK。

## 改动

功能提交为 `7563a285ab1acb17c459e51b16ce20c633ae9ebd`。
`check_assetc_texture_batch.py` 的 `run_json` 同时被 BC1 检查复用。
进程退出码、UTF-8 JSON 顶层对象和 `status` 必须全部符合预期。
启动失败、超时、退出码不符、编码或解析失败、对象或状态不符时，错误信息包含完整 argv、
实际及预期退出码，以及各自标注字节数的原始 stdout/stderr。字节转义保留空输出、控制字符和非法编码。

不自动重试、不猜测其他编码、不跳过前导日志。超时沿用 Python `subprocess.run` 的子进程终止和回收，
并记录可获得的部分输出。默认超时仍为 30 秒。

## 真实失败证据

首次运行正式安装版的完整纹理批处理时，已再次捕获同类异常。
失败发生在暂存成功后的候选包干净复用，命令目标是 `D:/ProgramData/Tina/bin/tina_assetc.exe`。
本次返回的进程事实如下。

| 字段 | 结果 |
| --- | --- |
| 实际退出码 | `0` |
| 预期退出码 | `0` |
| stdout | `0` 字节，`b''` |
| stderr | `0` 字节，`b''` |
| JSON 解析 | `Expecting value`，检查失败并返回 `1` |

完整命令和输出已保存在本机 `out/verification/asset-cli-json-7563a285/installed-texture-batch.log`。
这次证据将问题缩小到成功退出但没有报告的工具调用，历史两次失败缺少原始输出，不能认定原因完全相同。

随后执行的观测与最终回归均成功，但未定位空输出的根因。不得将诊断增强或后续成功解释为该问题已修复。
本轮没有通过修改 CLI、放宽 JSON 接受条件或自动重试掩盖失败。

## 集中验证

| 范围 | 结果 |
| --- | --- |
| Python 检查器回归 | 13 项通过，0 failure/error，5.476 秒 |
| 实际子进程管道 | UTF-8 与含空格中文参数、空 stdout 加 stderr、超时部分输出均通过 |
| 两个 CLI 检查脚本的失败路径 | 返回 `1`，诊断完整，无 traceback，专用临时文件回收 |
| 定向观测 | 纹理和 BC1 各 3 组，共 57 次工具调用，全部通过，记录 PID、命令、输出和耗时 |
| 输出目标对照 | 候选包复用，管道和文件输出各 20 次，40 次均通过 |
| 最终正式路径纹理检查 | 批处理、失败恢复、移除及图集重切全部通过，临时文件 `11387 → 0` 字节 |
| 最终正式路径 BC1 检查 | 导入、格式切换、alpha 拒绝和恢复全部通过，临时文件 `4127 → 0` 字节 |

正式 SDK 仍为 `0.6.0`，Build ID 为
`bfc0fe4ad113869b1c42a0dae855813f40951e327107f9b15e45205e16320ead`。
本机记录同时保留两份 manifest 的身份与两个工具的 SHA256。
本轮无需编译或重新发布 SDK，也未执行 GoogleTest、2D/3D smoke、GPU 或 Editor 真实交互验收。

## 清理与保留

本轮独立工作树 `D:/Tina-asset-cli-diagnostics-ad13980f` 已合入 dev。
清理脚本先预览并核对绝对路径、reparse point、活跃进程、干净状态与已合并提交，再删除自己的生成目录和工作树。
工作树共 `4613381 → 0` 字节，其中生成样本 `36314` 字节，已核验路径不存在，功能分支已删除。
本轮没有创建构建树、container、volume、image 或子 agent。
收尾进程匹配数为 `0`，本轮使用 Python `-B`，未生成 bytecode cache。

诊断日志和辅助脚本保存在本机 `out/verification/asset-cli-json-7563a285/`，未加入版本控制。
两棵已有的 Editor 与完整 SDK 常驻构建树保留作增量复用，本轮未写入。
收尾重新统计的占用如下。

| 保留路径 | 字节 |
| --- | --- |
| 主仓 `out/build/windows-msvc-vnext-bgfx-product-2d` | `11904732908` |
| `D:/Tina-ui-dialog-bfb900b5/out/build/windows-msvc-vnext-sdk` | `7059670665` |

三处其他会话的跨平台未提交内容保持原哈希。
