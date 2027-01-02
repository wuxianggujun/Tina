# Audio

Tina 的正式 Audio backend 方向是 miniaudio（ADR 0012）。`tina_audio` 提供 backend-neutral engine，
源解码与可选声卡分离：`tina_audio` 始终提供解码，`tina_audio_miniaudio` 只提供可选 device adapter。
不引入 SDL_mixer 或第二套公开音频 API。音频源能力在 SDK **0.3.0** 落地（[ADR 0061](adr/0061-audio-source-decoding.md)）；
驻留二元化（MemoryPcm / EncodedStream）在 SDK **0.5.0** 落地（[ADR 0069](adr/0069-audio-clip-residency.md)）。
Scene2DRuntime 的 voice/Lease 终态迁移见 [内存策略](memory-policy.md)。

## 当前实现

`AudioEngine` 当前具备：

- fixed-capacity generation voice registry；
- Master/Music/SFX bus volume 与 mute；
- 有界 Play/Stop command 和 Started/Stopped/Rejected completion；
- non-owning float32 interleaved PCM view；
- voice gain `[0,1]`、pitch `[0.25,4]`、pan `[-1,1]` 与可取消 fade；
- `playOneShotPcm()` / `playPcm(clip, AudioPlayDesc)`、线性重采样 `mixRealtime()`、natural-stop 与主线程 `pumpCompletions()`；
- mixer 内 `AudioLoopMode::Loop` 把 cursor 包进 `[loopStart, loopEnd)`，不在 clip 末尾发 Stopped；engine PCM stream 仍拒绝 loop，EncodedStream 由 `EncodedPcmStreamer` seek 实现循环；
- one-shot 在显式 Stop 或 natural end 后自动 retire，不占用永久 voice slot；
- `playPcmStream()`、owner-thread 整块原子 submit、EOF drain、underrun 静音计数与 cancel；
- Create 按独立流槽预分配双声道 PCM ring，callback 与 submit 不扩容。
- clip 与 stream 的 terminal completion 都在 completion ring 满或 realtime reader 未退出时延迟但不丢失；
- Disabled/Enabled/Stopped 生命周期、stale handle 与重复 shutdown；
- PMR-backed Tina-owned storage 和统计。

`EngineHost` 已支持可选 `AudioEngineFactory`，并在 Fixed/Frame context 暴露 phase-local AudioEngine
borrow。Desktop 默认创建 backend-neutral AudioEngine；miniaudio device 由完整 feature 产品路径显式创建、
attach 和 start。Android JNI 宿主在 `EngineHost::start` 之后对 `EngineHost::audioEngine()` attach
`MiniaudioDevice`（`useNullBackend=false`），并在 Activity `onPause`/`onResume` 上 stop/start，避免后台继续
混音。C++ `Android::CreateEngine` 调用方若不用 JNI，需要自己做同样的 attach。

## 源格式与导入

WAV（整数/float PCM）、FLAC、MP3、Ogg Vorbis、Ogg Opus 是基础 SDK 能力，**不需要声卡、device feature
或单独开启 codec**。Editor 的文件选择、启动参数 `--import-audio`、recipe `audioclip <id> file <path> [memory|stream]`、
`tina_assetc --audio` / `--audio-stream` 和 CMake `AUDIOS` / `AUDIO_STREAMS` 使用同一个 decoder/cooker。
入口接受 `.wav .flac .mp3 .ogg .oga .opus`，扩展名大小写不敏感；实际 codec 由内容识别，改后缀不能绕过校验。

`decodeAudioMemory(encoded, config)` 返回 move-only `DecodedPcmBuffer`；使用 `channels()`、`sampleRate()`、
`frameCount()`、`interleavedPcm()` 和 `clipView()`，由 RAII 自动释放，不再有裸指针所有权或 `freeDecodedPcm()`。
`clipView()` 借用 owner 内存，开始播放后必须保活至 terminal completion 被 pump（见下文）。

- 默认上限：encoded **64 MiB**、PCM **256 MiB**；按声明帧数预检并在分块解码时持续检查，不发布部分输出。
- 文件导入的 `MemoryPcm` 限额为 **16 MiB**，只计算样本。Cooker 与 `decodeAudioMemory()` 共用分块解码和长度检查。
  Cooker 将已检查的样本直接追加到 AudioClip 载荷，确认实际帧数和字节数后再填写 24 字节的头部。
- 默认保留 mono/stereo 和采样率；surround 按 codec channel map 下混为 stereo。可显式指定输出 mono/stereo，
  及 1000–192000 Hz 采样率；Opus 原生输出为 48000 Hz。
- Ogg 校验 page CRC、序号、packet continuation、单 logical stream 与 EOS；截断/损坏返回 `DecodeFailed`，
  未知格式或不支持的 chained/multiplexed Ogg 返回 `NotSupported`，超预算返回 `DecodeLimitExceeded`。
- source decoder 可在 cooker/worker/owner thread 运行，绝不在实时 callback 内解码或读文件。

AudioClip **schema v2** 有两种显式驻留：`MemoryPcm`（interleaved float32，短 SFX）与
`EncodedStream`（catalog 内为 48 kHz 单 logical stream Ogg Opus，长音乐）。v1 catalog 直接拒绝。
Audio 导入器版本为 **6**。存储选项和稳定 ID 的设置哈希仍用 `tina.import.audio.v5`，编辑器重开项目时可恢复原设置。MemoryPcm 解码超过 **16 MiB** 失败。
非 Opus EncodedStream 拒绝。`EncodedPcmStreamer` 在专用线程按块解码；码流借用 catalog mmap，
不把整份 bitstream 再拷进 heap。owner `pump()` 只向 PCM ring submit；callback 仍然只读 PCM。
Editor 用 Import Stream Audio / `--import-audio-stream` 显式选档。普通 Import Files 初次导入预计超过 16 MiB PCM 或长度未知的音频时会自动选择流式存储。

流式导入以源解码器实际输出的 48 kHz PCM 帧数为准。每包 960 帧，普通音频页的 granule 从零起按包累计。
编码器在源结束后补零排出延迟样本，最后一个音频包标记 EOS，granule 等于实际输入帧数加 OpusHead 的 pre-skip。
回读得到的帧数必须与输入一致，否则导入失败。已有项目重新导入后生效，详见[流式音频帧数验证](testing.md#流式音频帧数验证)。

```cmake
tina_cook_catalog(mygame
    AUDIOS "${CMAKE_CURRENT_SOURCE_DIR}/assets/jump.ogg"
    AUDIO_STREAMS "${CMAKE_CURRENT_SOURCE_DIR}/assets/music.ogg"
                  "${CMAKE_CURRENT_SOURCE_DIR}/assets/voice.opus"
    SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    DESTINATION "content")
```

离线 CLI 使用 `tina_assetc --audio <path> --source-root <root> --out <catalog>`；
`--audio` 可重复并与 recipe/glTF/texture 混合，增量管线复用同一 Audio importer。

## miniaudio adapter

| 能力 | 当前状态 |
| --- | --- |
| Device | owner-thread start/stop/shutdown，null backend 或 OS default backend |
| Android | AAudio（API 26+，dlopen）优先，失败回退 OpenSL ES；`libaaudio` 不进入 DT_NEEDED，所以 API 24 仍能加载。`backendName()` 报告实际后端；`ma_result` 进入错误消息 |
| Callback | 调用 `AudioEngine::mixRealtime()`，按 **device 实际** sample rate/channels 混音，无分配、无锁等待、无异常/日志 |
| Decode | 基础 Audio 中的 memory payload → float32 PCM；WAV/FLAC/MP3 使用 miniaudio 内置 decoder |
| Vorbis | 基础 Audio 显式注册 miniaudio 0.11.25 custom libvorbis backend |
| Opus | 基础 Audio 显式注册同版本 custom libopus/opusfile backend |

五种 codec 始终可用，`queryAudioDecodeCapabilities()` 均为 true。旧 codec feature/options 和
`CodecNotEnabled` 已删除。miniaudio/Vorbis/Opus 类型不进入公开 Tina 头。

## Voice 控制与实时混音

公开 voice 控制为 `setVoiceGain()`、`setVoicePitch()`、`setVoicePan()`、
`startVoiceFade(AudioVoiceFadeDesc)`、`cancelVoiceFade()` 和 `voicePlaybackState()`。范围常量为
`AudioVoiceMin/MaxGain`、`AudioVoiceMin/MaxPitch`、`AudioVoiceMin/MaxPan`：

- gain 必须是有限值 `[0,1]`；
- pitch 必须是有限值 `[0.25,4]`；
- pan 必须是有限值 `[-1,1]`；
- fade target gain 仍为 `[0,1]`，`Core::Duration` 表示正的 rendered output time；
- `AudioFadeEndAction::KeepPlaying` 到达 target 后继续播放，`StopVoice` 到达 target 后走正常
  Stopped completion 与 one-shot retirement。

pitch 使用线性插值，source cursor 每个输出 frame 的步进为：

```text
sourceStep = sourceSampleRate / outputSampleRate * pitch
```

因此 source/output sample rate 不同时也会推进播放，不再以“静音但 cursor 不前进”冒充重采样。
pan 使用兼容既有中心响度的 linear balance，而不是 equal-power pan：

```text
leftPanGain  = pan <= 0 ? 1 : 1 - pan
rightPanGain = pan >= 0 ? 1 : 1 + pan
```

`pan=-1/0/1` 分别得到 left-only、既有 center 双声道响度、right-only；mono 输出忽略 pan。最终采样增益
由 Master/SFX bus、voice gain 与对应 pan gain 相乘，mixer 仍不做隐式 limiter 或 heap fallback。

voice 参数由 owner thread 修改；正在播放时在下一次 realtime callback block 边界可见。fade 也只在 block
边界 start/cancel，避免 callback 中途读取半份控制状态；cancel 停止后续 ramp，并保留 callback 已推进到的
当前 gain。Stop、natural end、destroy 和 shutdown 会清除未完成 fade，不得重复发布 Stopped。

## PCM 与 Asset 生命周期

`AudioPcmClipView` 是 non-owning borrow，AudioEngine **不会**自动取得 AssetLease。调用方必须让 PCM
frames 存活到 voice 停止并完成 completion drain。

判定"frames 可以释放"的唯一依据是 terminal completion 被 pump，**不是** `isVoicePlaying()` 返回 false。
clip terminal 与 stream terminal 一样会在 completion ring 满或 realtime reader 未退出时延迟发布，而排队
terminal 的同时就已清除 `playing`；因此在该窗口内 voice 报告 not playing，frames 却仍被 mixer 借用。
`bindVoiceClip()`、`clearVoiceClip()` 与 `destroyVoice()` 在这个窗口内一律返回 `InvalidConfiguration`
且不改变状态——它们要么交出释放许可、要么擦除调用方唯一的通知来源。窗口内到达的 `Play` 被吸收
（terminal intent 是 absorbing，与 stream 一致），不会让 voice 重新开始播放。

`AudioPcmStreamChunkView` 只在 `submitPcmStreamFrames()` 调用期间借用 producer 内存。成功返回前，
完整 chunk 已复制到 Tina-owned 固定 ring；空间不足返回 `CapacityExceeded`，不得发布半块。stream
descriptor 的逻辑容量不得超过 `AudioEngineConfig::streamBufferFrameCapacity`，并至少保留两个 frame，
以保证 fractional linear interpolation 在等待下一个 sample 时仍能让 producer 继续推进。

普通 `createVoice()` 返回的 voice 仍由调用方显式销毁，但 `destroyVoice()` 只接受既不 playing、也没有
未 pump completion 的 voice：正在播放的 clip voice 返回 `InvalidConfiguration`，必须先 `enqueueStop()`
并 pump。这与 streaming voice 必须走 EOF/`cancelPcmStream()`/Stop 是同一条约束——擦除 record 会让调用方
永远收不到"PCM 已不再被读取"的信号。`playOneShotPcm()` 创建的是 transient voice，
显式 Stop 或 natural end 被 `pumpCompletions()` 收口后自动 retire。Stopped event 中的 one-shot
`AudioVoiceId` 只用于关联完成事件，pump 返回后允许已经 stale，不能再作为长期 owner。

`playPcmStream()` 同样创建 transient voice。EOF 幂等且拒绝后续 submit；callback 排空 ring 后发布唯一
`Stopped`。cancel/Stop 是 absorbing terminal intent，拒绝后续 submit/Play，并分别发布唯一
`Cancelled`/`Stopped`。completion ring 满或旧 callback reader 尚未退出时，terminal debt 保留在 stream
slot，voice 继续可查询，直到后续 pump 成功发布并 retire。

产品 2D 当前路径为：

```text
recipe / direct import: WAV, FLAC, MP3, Ogg Vorbis/Opus
  -> Cooked AudioClip v2 (MemoryPcm float32 | EncodedStream Ogg Opus)
  -> Catalog / AssetHandle
  -> AssetLease keeps Cooked bytes alive
  -> parseAudioClipFromCooked
  -> MemoryPcm: pcmClipViewFromAudioClipPayload -> playPcm / playOneShotPcm
  -> EncodedStream: EncodedPcmStreamer (dedicated decode thread) -> owner pump submitPcmStreamFrames
  -> owner-thread mixRealtime drain
  -> completion pump
```

这里的强生命周期 owner 是产品 State 保存的 `AssetLease`，不是 AudioEngine 内部 lease。State 关闭时先
停止 voice，并在接入 miniaudio device 时先停止/关闭 device，再释放 lease，不能让 realtime consumer
读取已卸载 payload。

## 线程与队列

所有公开 voice/bus/command/stream producer 操作由 owner thread 提交。EncodedStream 的解码在
`EncodedPcmStreamer` 专用线程上完成，PCM 块经 mutex/condvar 交回 owner `pump()` 再 `submitPcmStreamFrames`。
解码器复用四块缓冲，按混音环可用空间分段提交。循环先播放前奏，到排他端点后回到起始帧。
`finished()` 表示已经提交 EOF 或生产者已停止。停止与取消只能选一种，语音回收以 `isVoiceLive()` 为准。
`Tina::Audio` 不把持续预填放进共享 TaskSystem。miniaudio callback 只是实时 mixer consumer；同一
AudioEngine 同时只允许一个 non-overlapping `mixRealtime()` consumer。

Callback 中禁止：

- heap allocation/free；
- 文件 IO、Asset 查询、Task wait；
- mutex/condition-variable 阻塞；
- 格式化日志、异常传播、UI/Event callback；
- 销毁 Engine、Asset、Scene 或 device owner。

command/completion ring 创建时固定容量。Play/Stop queue 满返回 `CapacityExceeded`，不做无界 fallback；
主线程按 phase pump completion 并重新校验 generation。当前 EngineHost 在 `updateFrame()` 后 pump。

PCM 自然结束与显式 Stop 均使用 per-voice terminal parking。ring 满时保留 `Stopped`，不提前回收
one-shot；后续 pump 在事件成功入队后回收 voice。`pumpCompletions(out, budget)` 先处理/发布、再 drain，
因此本次 drain 腾出的空间可能到下一次 pump 才发布停放的终止事件。

stream terminal completion 优先偿还既有 debt，不能被持续到来的普通 Started/Rejected completion
无限饿死。非 EOF 空 ring 只输出静音并累加 stream/global underrun；它保持 playing，不能伪造 EOF 或
terminal completion，producer 后续仍可继续 submit。

voice control/fade publication 不在 callback 中分配或加阻塞锁。callback block 是控制状态的提交边界；
owner thread 同一边界前的多次 fade start/cancel 以最后一次已发布状态为准。

## 关闭顺序

产品 State 先停止产生 Play，并关闭其 miniaudio device；随后 Runtime 调用 State `onExit()`、Application
`onShutdown()`，最后 `EngineModules` 按 AudioEngine → Render → Task → Platform 顺序关闭。

`AudioEngine::shutdownFor(deadline)` 幂等：先关闭新的 realtime 进入，再有界等待已进入的 callback block
quiesce。超时返回 `ShutdownDeadlineExceeded`，Engine 保持 `Stopping`，保留 voice、PCM 与 stream storage；
普通 producer API 返回 `EngineClosed`，调用方在 device callback 退出后重试。成功后才同步清空有界
command/completion/stream/voice 状态；shutdown 本身不承诺补发尚未 pump 的 terminal event。

`EngineHost::stop()` 把 `EngineConfig::shutdownDeadline` 的同一剩余预算传给 Task 与 Audio，Audio 超时会保留
application/module owner，后续 `stop()` 可重试。`AudioEngine::shutdown()` 仍是无界析构硬边界：销毁前必须先
stop/detach 外部 device，不得强杀 callback 线程或用提前析构制造 UAF。

## 产品证据

完整 product-2d 报告已证明：

- AudioEngine 存在并成功 queue one-shot；
- Started completion 可观察；
- PCM 来自 Catalog-held AssetLease；
- Cooked clip frame count/sample rate 有效；
- voice gain/pitch/pan 配置可查询，fade start/cancel/stop 状态可观察；
- one-shot Stop/natural end 后自动 retire，不累积 live voice；
- 同一 Catalog-held PCM 已走固定容量 stream 的 submit、EOF、owner-thread 确定性 drain、Stopped 与自动
  retire；
- stream submitted/consumed frame 数一致且产品路径 underrun 为0；
- 300帧 sample exit 0。

产品 sample 的 Advanced Audio 混音证据来自显式固定帧数的 `mixRealtime()`，不依赖异步 device callback
调度。miniaudio callback 调用 mixer 及 device lifecycle 由 `tina_audio_miniaudio_tests` 的 adapter 测试
单独证明；null backend 证据不代表真实扬声器音质、延迟或 OS backend 兼容性。

## 验证

```powershell
cmake --preset windows-msvc-vnext-audio-miniaudio
cmake --build --preset windows-vnext-audio-miniaudio-debug `
  --target tina_audio_tests tina_audio_miniaudio_tests --parallel 1 -- /nr:false
out\build\windows-msvc-vnext-audio-miniaudio\bin\Debug\tina_audio_tests.exe --gtest_color=yes
out\build\windows-msvc-vnext-audio-miniaudio\bin\Debug\tina_audio_miniaudio_tests.exe --gtest_color=yes
powershell -NoProfile -ExecutionPolicy Bypass -File `
  .\tools\windows\RunSdkConsumerGate.ps1 -Consumer AudioMiniaudio -Configuration Debug
```

安装 consumer 只链接 `Tina::GameSDK` 并验证真实 Vorbis/Opus 解码及 null backend callback/shutdown；
Linux GCC13 使用 `tools/linux/run-sdk-audio-miniaudio-consumer-gate.sh`。基础 `tina_audio_tests` 覆盖五种
真实源格式、预算、损坏输入、RAII、转换与播放，device OFF 图也编译该测试；不再存在独立 codecs preset。

产品接线还需 product-2d 300帧 smoke。测试数量随工作树变化，不在本文固化；完整命令见
[测试说明](testing.md)。

## 流式内存预算

`AudioEngineConfig::streamSlotCapacity` 默认 4，实际取它和 `voiceCapacity` 的较小值。设成 0 可以关闭流式播放并保留普通 clip。
默认环形缓冲共 `4 × 16384 × 2 × sizeof(float) = 524288` 字节，旧的 32 声部配置需要 4194304 字节。
该计算不含解码线程、预取块、设备缓冲、声部元数据和分配器开销。需要更多并发时按音乐、对白、视频的同时播放峰值配置。

`playPcmStream` 和 `EncodedPcmStreamer` 共用槽池。耗尽时返回 `CapacityExceeded`，不会抢占已有流。
初始块提交或 Play 排队失败立即回滚。已提交的流会等实时读者退出且终止事件成功排队后归还槽。
`AudioEngine::stats()` 提供实际 `streamSlotCapacity`、占用 `streamingVoices`、峰值 `streamSlotHighWater`、
预留字节 `streamStorageBytes` 和累计欠载帧 `streamUnderrunFrames`。

`SpatialAudio.hpp` 已提供由调用方 listener/emitter 计算的距离衰减、声像、Doppler pitch
和遮挡 gain，并可写入现有 voice；调用方负责场景、监听者与声音生命周期。
其模块证据与边界见 [Runtime / Gameplay 验证记录](evidence/runtime-gameplay-foundation-windows.md)。

## 尚未完成

- OS 真实扬声器的质量/延迟/设备切换门禁（Android 已有 JNI 设备接线与 pause/resume，仍缺独立音质门禁）；
- 高质量 band-limited resampler、HRTF、DSP graph 与场景驱动的空间音频产品验收；
- chained/multiplexed Ogg；
- 专用解码线程池（当前每 EncodedStream voice 一条线程）；
- Audio callback benchmark 纳入 ADR 0018 的统一协议。

`2D-AUDIO-ADV` 已关闭 A 的 voice control/线性 pitch/pan/fade/one-shot retirement，以及 B 的 bounded
streaming EOF/underrun/cancel/terminal backpressure/shutdown 收口。上述尚未完成项属于后续独立切片。
