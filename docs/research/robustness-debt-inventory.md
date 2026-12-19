# 生产代码健壮性债底盘盘点（研究快照 · 票 #643 / 地图 #642）

> **研究快照，不合并 `master`**：本文由研究票 [#643](https://github.com/wt159/SoundBridge/issues/643) 产出，提交在临时分支 `research/robustness-debt-inventory`；按地图 [#642](https://github.com/wt159/SoundBridge/issues/642) 的交付约定只供裁决票引用，**不是**已合入的规范。行号、计数均为下列时点的源码事实；与源码冲突处以源码为准。
>
> **时点**：2026-12-19。**基线**：`master @ c3e736600`（`git rev-parse HEAD`，起图时点，工作树干净）。
> **范围**：`sdk/**`（排除 `sdk/test`、`sdk/3rdparty`、`sdk/cosmos`）+ `app/**`（排除 `app/tests`）。
> **实测状态**：本机为 Windows（Git Bash），**未**在 Linux/WSL 上构建 `-DENABLE_ASAN=ON` 通道（见 `docs/research/asan-core-channel.md`），也**未**运行 ctest。以下每一条均为**源码证据，未实测**（静态通读 + 定位 grep），凡涉及可达性的判断均写出调用链依据。
> **不重开既有裁决**：对 #610（三套错误约定 / `setAbortFlag` / 行缓冲 / `packetAt` / `seekPacketByte`）、#611（生产测试接缝 18 个与平台条件分支 24 行）、#608（5 个并发/解码核心函数）已裁「维持」的条目，本文只做交叉引用与「仅在本票登记新证据」，不给出相反建议。
> **只读**：本票除新增本文外不改受跟踪文件；不触碰 `GLOSSARY.md`、公开头、构建、测试、CI。

---

## 0. 口径、方法与计数

### 0.1 范围实测与票面数字的差异

| 项 | 数值 | 说明 |
|---|---|---|
| 本票扫描 | **126 文件 / 27,617 行**（`.h` 62、`.cpp` 57、`.hpp` 7；`sdk/` 110、`app/` 16） | `os.walk` + 扩展名过滤，排除 `sdk/test`、`sdk/3rdparty`、`sdk/cosmos`、`app/tests`；行数按 `\n` 计数（CRLF 文件与 `wc -l` 同口径） |
| 票面数字 | 119 文件 / 26,536 行 | 差 7 文件 / 1,081 行；去掉 `sdk/include/`（5 文件 264 行）后仍是 121 / 27,353，差因未定位（疑为票面取数早于若干文件或扩展名过滤不同）。**本文按实测口径计数，结论不受这 7 个文件影响**（多为声明/小头文件） |
| 粗扫定位计数 | `std::thread` 6 行、`std::mutex` 107 行、`std::atomic` 62 行；`new` 105 行、`delete` 约 36 行；`memcpy`/`memmove`/`memset` 约 122 处；`reinterpret_cast` 16 行；`goto` 5 处（全在 `AudioDecode.cpp`）；`sscanf` 1 处；`malloc/free` 集中在 ID3 两文件 | 仅用于定位，不构成判据；`std::atomic` 本票粗扫 62 行与票面 59 的差为注释/过滤口径，未逐行对齐 |
| 资源获取型文件 | 约 30 个（§1.1 配对表逐项列出） | 其余 96 个文件不直接获取上述资源（纯算法 / 声明 / Qt 父对象树） |
| ASan | 未执行 | 通道为 Linux/WSL 专用且不进 CI；本文所有候选的「可复现」均待落地票用双端 ctest（必要时 ASan 通道）证实 |

### 0.2 判级与处置用语

- **风险类型**：泄漏 / UB（未定义行为或越界读写）/ 静默失败（含误报日志、错误-EOF 混同）/ 竞态（数据竞争、生命周期、阻塞）。
- **建议处置**：**偿还** = 建议裁决票批准在后续落地票修复（均为失败/错误路径清理或防御，不改公开 API/ABI、不新增错误码）；**维持** = 本轮不动，附重开条件。
- 每条给一行 `文件:行号 → 现状 → 风险 → 证据（调用点、可达性）→ 处置`。`A1`=资源生命周期，`A2`=错误路径，`A3`=UB/边界，`A4`=并发与生命周期。

### 0.3 总览计数

| 轴 | 条目数 | 建议偿还 | 建议维持 | 其中「部分偿还 + 部分维持」 |
|---|---:|---:|---:|---|
| 一、资源生命周期与泄漏 | 3 | 3 | 0 | A1-01（`SDL_Quit` 部分维持） |
| 二、错误路径与静默失败 | 9 | 6 | 3 | — |
| 三、UB 与内存/边界安全 | 10 | 5 | 5 | — |
| 四、并发与对象生命周期 | 6 | 0 | 6 | — |
| **合计（新候选）** | **28** | **14** | **14** | 另含 #608/#610/#611 交叉引用 5 行，不计入 |

> 结论先行：**资源获取/释放配对本身基本健康**——通读与配对表未发现确定性的生产泄漏或重复释放；真正值得偿还的是**失败路径上的语义缺口**（AIFF COMM 校验、`parseInt64` 溢出、重采样输出容量/错误传播、网络 `Content-Length` 体无上限、POSIX 短读与 `avio_read` 错误被吞、`AudioDevice` 非幂等 `stop()/close()` 误报、`AudioResample` 重试覆盖泄漏、`FLACDecode` 忽略 init 失败、`HlsExtractor` 重开状态残留）。

### 0.4 本票执行过的定位命令（可复现，只读）

| # | 命令（均在仓库根执行） | 用途 / 输出 |
|---|---|---|
| C1 | `git rev-parse HEAD`、`git status --short` | 基线 `c3e736600…`，起图与收尾工作树干净 |
| C2 | `os.walk`（Python，排除 `sdk/test`、`sdk/3rdparty`、`sdk/cosmos`、`app/tests`）后按 `\n` 计数 | 126 文件 / 27,617 行（§0.1） |
| C3 | 按显式文件列表逐文件正则统计 `new` / `delete` / `malloc` / `av_malloc` / `avio*` / `avformat_open_input` / `SDL_*` / `fopen` / `socket` | 资源获取型文件约 30 个（§1.1 配对表来源） |
| C4 | `grep -rn "std::thread" sdk app --include=*.cpp --include=*.h --include=*.hpp`（排除 3rdparty/test/cosmos/app tests） | 6 行：`AudioStreamDecoder`、`ScanExecutor`、`SwitchOpenExecutor` 三处线程对象与构造；`WorkQueue.hpp` 在 `sdk/cosmos` 范围外 |
| C5 | 同上替换 `std::mutex` / `std::atomic` | 107 行 / 62 行（票面 59，口径差见 §0.1） |
| C6 | `grep -n` 定点通读 §9 所列文件 | §1–§4 的 `文件:行号` 全部来自此轮读取；未运行任何程序或测试 |
| C7 | `HTTP_PROXY= HTTPS_PROXY= gh issue view 643/642 --json body` | 对齐票面问题、约束与地图 `Decisions so far` 的空位 |

> 复现提示：定位不得对 `sdk/3rdparty` 做全仓递归搜索；本票所有计数均用显式范围过滤，`build/` 下的临时脚本（未入库）只读源码。

---

## 1. 轴一：资源生命周期与泄漏

### 1.1 经手文件「获取 → 释放」配对表

`√` = 所有已读分支配对成立；`△` = 配对成立但有失败路径/幂等性注意点；`✗` = 发现缺口（见候选）。

| 文件 | 获取点 → 释放点 | 判定 | 说明 |
|---|---|---|---|
| `sdk/audio/decode/AudioDecode.cpp` | parser `:140` → `:217`；ctx `:146` → `:221`（`avcodec_free_context`）；extradata `:170-171` → `:203-206`（先 `av_free` 再置空）；pkt `:176` → `:209`；frame `:181` → `:213` | √ | 构造失败只走 `~Impl` 收尾；`extradata` 先手 Free 再置空，`avcodec_free_context` 不二次释放；`m_pkt->data` 仅借指向调用方缓冲，不持有所有权 |
| `sdk/audio/resample/AudioResample.cpp` | `swr_alloc_set_opts` `:141`、`swr_init` `:148`、`m_inData/m_outData` `:154-155`、`av_samples_alloc` `:156,161`、`reallocSampleBuffer` `:344-346` → `~Impl` `:74-88`、`reallocSampleBuffer` `:360-361` | △ | 一次性使用的正常/失败析构配对成立；**重复调用公开 `init()`** 时会覆盖非空成员造成泄漏，见 A1-02 |
| `sdk/audio/device/AudioDevice.cpp` | `SDL_Init` `:71` → `SDL_Quit` `:85`；`SDL_OpenAudioDevice` `:117` → `SDL_CloseAudioDevice` `:136` | △ | open/close 按 `m_isOpen`/`m_deviceID` 守卫配对；`SDL_Init` 返回值未检查且晚于枚举；`SDL_Quit` 为进程全局，见 A1-01 |
| `sdk/audio/decode/FLACDecode.cpp` | `lineData` `new[]` `:393-396,410`、`lineSize` `:394` → 析构 `:36-47`、重分配 `:376-387,407` | √（清理） | 清理配对；但构造期 `init()` 失败只打日志仍继续，且 `initFromDataSource` 恒返回 true，见 A2-01 |
| `sdk/audio/decode/VorbisDecode.cpp` | `ov_open_callbacks` `:201` → `ov_clear` `:36,185,211`；`lineData/lineSize` `new[]` `:160-161,176` → 清理 `:131-141`、`~` `:33-40` | √ | `m_vfOpened` 与 `m_decSpec` 标志保证幂等清理；`open()` 重入时先 `ov_clear` 旧句柄 |
| `sdk/extractor/HttpSource.cpp` | WSA 引用计数 `wsaAcquire` `:51-62` → `wsaRelease` `:64-74`（构造 `:627-631` / 析构 `:643-648`）；`doRequest` 内 socket `:419` → `closeSocket` 各返回分支（`:444,451,456,472,485,492,497`） | √ | `WSAStartup` 失败不增计数、`m_wsaHeld` 仅在成功后置位；socket 不跨请求持有，失败分支逐一关闭 |
| `sdk/extractor/FileSource.cpp` | `_wfopen` `:97` / `fstream::open` `:113` → `fclose` `:143` / `close` `:150`；租约 `acquire` `:185-205` / `release` `:208-220`；计数 `:130` / `:145,151` | √ | 构造持 1 租约；重开/关闭与 `readAt` 共用 `m_lock`（`@2026-11-22` 修复）；`release()` 对不配对调用做了防负保护 |
| `sdk/extractor/UrlSource.cpp` | `avio_open2` `:208` → `avio_closep` `:227` | √ | 失败时 `avio` 未打开；打开后所有出口都在 `:227` 关闭；`avformat_network_init()` 每调用一次但幂等、无 deinit（进程级） |
| `sdk/extractor/hls/HlsExtractor.cpp` | `m_fmt` `:92`/`avformat_open_input` `:115`、`m_pkt` `:162` → `closeFmt` `:64-71`（析构 `:59-62`、各失败分支 `:127,134,154`） | √ | `avformat_open_input` 失败后已自行释放 `m_fmt`，代码把 `m_fmt` 置空再交 `closeFmt` 口径；`closeFmt` 可重复调用（成员被 FFmpeg 置空） |
| `sdk/extractor/ape/APEPacketReader.cpp` | `av_malloc` `:124`、`avio_alloc_context` `:130`、`avformat_alloc_context` `:139`、`avformat_open_input` `:153`、`av_packet_alloc` `:176` → `close()` `:185-196` | √ | `AVFMT_FLAG_CUSTOM_IO` 在 `open_input` 前置位（`:145-147`），FFmpeg 不接管/不关闭 `pb`，由 `avio_context_free(&m_avio)` 统一释放；`.._free` 均置空，重复 `close()` 安全 |
| `sdk/extractor/asf/ASFPacketReader.cpp` | 同构：`av_malloc :124`、`avio_alloc_context :130`、`avformat_alloc_context :139`、`open_input :153`、`av_packet_alloc :176` → `close :185-196` | √ | 同上；失败路径逐级 `close()`/`avio_context_free` 配对 |
| `sdk/extractor/m4a/M4APacketReader.cpp` | `av_malloc :124`、`avio_alloc_context :136`、`avformat_alloc_context :143`、`open_input :157`、`av_packet_alloc` → `close` （`:196` 附近同构） | √ | 同上 |
| `sdk/extractor/mkv/MKVPacketReader.cpp` | 与 APE/ASF 同构（`:124,130,139,153,176` → `:185-196`） | √ | 同上 |
| `sdk/extractor/ExtractorFactory.cpp`、`ExtractorFactory.h` | 工厂 `new TYPE(source)`（宏 `ExtractorFactory.h:52,62`）→ `finalizeExtractor` 在 `initCheck()!=OK`（`:139-141`）或 spec 不合格（`:146-149`）时 `delete extractor`；成功则交调用方 `unique_ptr`/`shared_ptr` | √ | 检查了 `source != nullptr` 之外的失败出口；没有泄漏分支 |
| `sdk/MusicPlayList.cpp` | `selectProbeSource` 手工 `new UrlSource/HttpSource`（`:204,221,228,245,247`）→ 各分支 `delete`（`:214,220,227,235`）或 `sel.source.reset(...)`（`:206,231,245,247`）；执行器 `new SwitchOpenExecutor/ScanExecutor`（`:390-391`）→ `unique_ptr`（`MusicPlayList.h:467,469`）；析构 `:399-418` 先 `shutdown` 执行器再 `stopCurrentTask` | √ | 逐分支核对，所有提前返回前均 `delete` 或已交 `shared_ptr`；执行器析构顺序与线程退场见 A4-03（维持） |
| `sdk/extractor/mp3/MP3Extractor.cpp` | `new ID3::Iterator` `:243,246` → `delete com` `:245,268`；`parseItunesGaplessInfo` 无其它持有 | √ | 两个分支均释放；`com` 无泄漏 |
| `sdk/extractor/mp3/ID3.cpp` | `malloc` `:263`（`mData`）、`:280`（`copy`）、`:562`（V1 `mData`）→ 错误路径 `free`（`:273,282,292,302,306,564,571`）与析构 `:81-84` | √ | `parseV2` 失败路径逐步释放；`copy` 在 `:302` 释放；`~ID3` 统一 `free(mData)`；`new (std::nothrow) MemorySource` `:67` → `delete source` `:77` |
| `sdk/extractor/mp3/ID3Iterator.cpp` | `strdup` `:20` → `free(mID)` `:28-30` | √（所有权） | 失败后 `mID==NULL` 的语义问题见 A2-08（维持） |
| `sdk/utils/AudioBuffer.cpp`、`AudioBuffer.h` | `new char[size]` `:8` → `delete[] m_data` `:20` | △ | 正常配对；二参构造（外部指针）与隐式拷贝的语义风险见 A3-05/A3-06（维持） |
| `sdk/utils/AudioRingBuffer.cpp` | `new char[m_capacity]` `:22`（`unique_ptr<char[]>` 持有至析构） | √ | RAII 持有；容量极值/32 位移位问题见 A3-08（维持） |
| `sdk/log/LogWrapper.cpp`、`boost_log/LogWrapper.cpp` | 单例/后端 `new`（各 1–2 处）→ 进程期持有或 `unique_ptr` | √ | 非会话级资源；未发现每次调用的分配 |
| `app/mainwindow.cpp`、`app/popuppanel.cpp`、`app/playercontroller.cpp` | Qt 控件/布局/定时器/委托等 `new`（各 27/27/1 处） | √（Qt 父对象树） | 绝大多数据带父对象（或经 `addWidget`/layout 重设父对象）；`mController.reset(new PlayerController(...))` `mainwindow.cpp:1609` 由 `unique_ptr` 持有；未发现脱离父树的裸指针成员 |
| 其余文件 | 无直接资源获取 | — | 纯算法/声明/头文件 |

### 1.2 轴一候选条目

| ID | 文件:行 | 现状 | 风险 | 证据（调用点、可达性） | 建议处置 |
|---|---|---|---|---|---|
| A1-01 | `sdk/audio/device/AudioDevice.cpp:56-71, 85` | `Impl` 构造函数先 `SDL_GetNumAudioDevices` / `SDL_GetAudioDeviceName` 枚举（`:56-60`）再 `SDL_Init(SDL_INIT_AUDIO)`（`:71`，返回值丢弃）；`:59` 的 `SDL_GetAudioDeviceName` 返回值直接构造 `std::string`；`~Impl` 无条件 `SDL_Quit()`（`:85`） | 静默失败 + 生命周期 | SDL2 要求音频子系统先 `SDL_Init`，未初始化时枚举可能返回 0/错误（当前因此常得到空列表，属静默降级）；若枚举返回非 0 而 name 为 NULL，`std::string(NULL)` 为 UB。`SDL_Quit` 全局语义已有文档化依赖：`sdk/MusicPlayer.cpp:120-124` 注释与 `setAudioDeviceForTest`（`:463-477`）必须保留被换下的真实设备以免其析构触发 `SDL_Quit`。单实例生产链下 `SDL_Quit` 行为现状可接受 | **偿还（前半）**：检查 `SDL_Init` 失败并记录错误、把枚举移到 `SDL_Init` 之后、判空 `SDL_GetAudioDeviceName`（小，仅构造期；不改接口）。**维持（后半）**：`SDL_Quit` 留在 `~Impl`；重开条件：生产出现多 `AudioDevice` 实例或运行期换设备 |
| A1-02 | `sdk/audio/resample/AudioResample.cpp:141-171, 154-155, 400-403` | `init()` 可被公开接口重复调用：`m_isInit` 仅在成功末尾置 true（`:172-173`）。若在 `swr_alloc_set_opts` 成功之后失败（`swr_init` 失败 `:148-152`、`av_samples_alloc` 失败 `:156-160,162-166`），成员仍持有部分资源但 `m_isInit=false`；再次 `init()` 直接覆盖 `m_swrCtx`、`m_inData`、`m_outData`，旧指针失去引用；`:154-155` 两次 `av_malloc` 返回值未判空即传给 `av_samples_alloc` | 泄漏 + UB（空指针解引用） | 生产链 `AudioStreamDecoder::createResampler()`（`AudioStreamDecoder.cpp:95-107`）每次新建对象、失败即弃，不走重试；但 `AudioResample::init` 是公开成员（`AudioResample.h:14`），测试/未来调用方可在失败后再次 `init()`。OOM 下 `av_malloc` 返回 NULL 后 `av_samples_alloc` 行为依赖 FFmpeg 是否判空（源码推断，未实测） | **偿还（小）**：`init()` 入口对 `m_swrCtx/m_inData/m_outData` 判空失败立即 return（或 `m_initCheck` 失败后禁止重入）；`av_malloc` 判空并在失败时走统一清理；`m_initCheck` 只置一次。行为变化仅限失败路径 |
| A1-03 | `sdk/audio/device/AudioDevice.cpp:131-134, 165-170`；`sdk/MusicPlayer.cpp:587-590, 1089-1091, 1280-1283` | `AudioDevice::Impl::stop()` 在 `!m_isStart` 或 `!m_isOpen` 时打 `LOG_ERROR`（`:167`），`close()` 在 `!m_isOpen` 时打 `LOG_ERROR`（`:132`）。`MusicPlayer::Impl::_releaseAudio()` 无条件依次 `stop()`/`close()`；`onMusicPlayListError()` 在 `m_audioDev` 未打开时也调用 `stop()`+`close()`（如 `AudioDeviceOpenFailed` 分支 `:518-521` 进入 `:1280-1283`，以及 `handleDecodeError` `:1089-1091` 之后再到 `_stop()`） | 误报日志（静默失败的对偶：假错误） | 可达：无声卡/无驱动环境 `open()` 失败即打两条 `AudioDevice is not start or not open` / `Audio device is not open` 的 ERROR 级日志，污染「设备错误」诊断；重复 `stop/close` 功能上安全（无状态破坏） | **偿还（小）**：二选一——让 `stop()/close()` 对「已停止/未打开」静默幂等返回，或调用方按 `isOpen()` 守卫；不改变任何成功路径行为。判据可用日志面/现有错误注入测试 |

---

## 2. 轴二：错误路径与静默失败

与 #610 的切分：本节不重提三套错误约定、`setAbortFlag`、行缓冲（已登记维持，见 §5 交叉引用），只列**新的可偿还候选**。

### 2.1 候选条目

| ID | 文件:行 | 现状 | 风险 | 证据（调用点、可达性） | 建议处置 |
|---|---|---|---|---|---|
| A2-01 | `sdk/audio/decode/FLACDecode.cpp:30-34, 66-74` | 构造函数 `::FLAC__StreamDecoderInitStatus init_status = this->init();` 失败时只 `LOGE` 后继续（未置失败标志、`processOne/decode` 仍可被调用）；`initFromDataSource(src, audioOffset, dataSize)` 无条件返回 true，不校验 `src` 与 `dataSize >= audioOffset` | 静默失败 + 部分初始化 | `AudioDecodeProcess::init()`（`:109-121`）以 `dataSource != nullptr` 判定调用 `initFromDataSource`，随后循环 `processOne()`；`init()` 实际失败点极少（回调整形固定），但 `initVFFromSource`/`decode` 路径不经过回调初始化校验；`m_dataSourceSize = dataSize - audioOffset` 在 `audioOffset > dataSize` 时为负（当前调用点 `audioOffset=0`，安全） | **偿还（小）**：构造保存 `m_initOk`（或 `m_initCheck`），`processOne/decodeOne/decode` 在未初始化时返回负值；`initFromDataSource` 校验 `src != nullptr && dataSize >= audioOffset`。与 `VorbisDecode::open` 的失败返回口径对齐 |
| A2-02 | `sdk/extractor/HttpSource.cpp:462-498` | 带 `Content-Length` 的响应读取体时**无体积上限**（`:469-480`，与 `parseInt64` 组合后 CL 可达 `INT64_MAX`）；只有无 CL 分支设 `kNoContentLengthBodyCap = 1MB`（`:486-500`）。循环只受 `recv` 超时（每片 3 s，可被慢速滴流无限续期）与 `sbAbortRequested` 约束 | 静默失败 / 内存耗尽 | 服务器由 URL 指定（不可信，可被恶意/配置错误的 HTTP 端点触发）；`out.body.insert` 持续增长可抛 `std::bad_alloc`，异常从 `HttpSource` 构造/`doRequest` 一路向上，生产链无 catch（`MusicPlayList.cpp:221` 等）→ 未捕获异常终止。阈值判定只在 probe 期：探测只需头 16 B（`probe()` `:697`）与尾部 1 B（`verifyTail`），无需允许整段 CL | **偿还（中）**：给带 CL 的分支同样加体上限（按请求的 Range 长度 × 小余量，或 probe 期单独上限），超限返回失败；体量校验与现有 `resp.body.size() != contentLength` 判定共存。改动集中在 `doRequest` 一处，可用本地 mock server 扩既有 HTTP 测试 |
| A2-03 | `sdk/extractor/FileSource.cpp:311-324`（对照 Windows `:298-309`） | POSIX 分支 `m_file.read(data, size)` 后只看 `!m_file.good()`：只要 EOF 前读到的字节少于 `size`，`failbit` 置位即返回 `FAILED_TRANSACTION`，不返回实际短读字节数；Windows 分支返回 `fread` 的 `got`（不把 EOF 短读当错误） | 静默失败 / 双端行为不一致 | `PcmPacketReader::nextPacket`（`sdk/extractor/PcmPacketReader.hpp:63-70`）依赖「短读返回实际字节数」以在 init 后文件变短时交出尾包并结束；POSIX 下短读变成 `-` 错误码，`got <= 0` 被当作序列正常结束——尾包丢失且无日志（错被 `if (!m_file.good())` 的 ERROR 记录后仍走 EOS 兜底）。可达：wav/aiff 播放期间文件被截断（POSIX） | **偿还（小）**：POSIX 失败分支改为读取 `gcount()`：若 `eof() && !bad()` 返回实际字节数（与 Windows 对齐），仅真正 I/O 错误返回 `FAILED_TRANSACTION`。可在 Linux sdk-coverage 用截断夹具验证 |
| A2-04 | `sdk/extractor/UrlSource.cpp:219-232` | `fetchHead` 循环 `avio_read` 返回 `n <= 0` 一律 `break`；注释自述「EOF 或读错误」。错误被当作正常结束，函数返回 `true`；随后 `sniffHead()` `:165-192` 返回 true，构造把 `m_initCheck = OK`（`:139-140`），但 `headPlaylist=false` → 分派层（`MusicPlayList.cpp:205`）当作「非清单」回落 `HttpSource` 探测 | 静默失败（错误→非清单误分类） | 网络超时/连接被重置发生在 `avio_read` 时可达（`timeout=3000000`）；表现为一次额外的 P0 探测、错误原因只剩一行无上下文的 `avio_open2`/`headBytes` 日志，`avio_read` 错误码未记录；与注释声明的「嗅探失败 → P0 二选一」在语义上混淆了「取回失败」与「取回成功但非清单」 | **偿还（小）**：`n < 0` 且非 `AVERROR_EOF` 时记录错误码并 `fetchHead` 返回 false（或显式标记失败）；`n == 0` 视 EOF。不改变白名单/拒绝语义 |
| A2-05 | `sdk/audio/decode/AudioStreamDecoder.cpp:951, 1001-1010` | `onAudioDecodeCallback` 末尾调用 `writeDecodedBytes(...)` 但**丢弃返回值**（`:951`；另一处 `:818` 有保存返回值）；`writeDecodedBytes` 内重采样 `ret < 0`（`AudioResample::resample` 失败，如 `-3/-4` 容量或 `swr_convert` 错误）与 `cancelRequested()` 一样返回 `false`（`:1005-1008, 1015-1017`） | 静默失败（整首丢音、无错误态） | 一旦重采样失败，后续每帧 `writeDecodedBytes` 都进入 `ret < 0` 早退，`m_state` 不置 ERROR、不 `setError`，解码线程继续拉到曲尾；播放侧只表现为无声/欠流，自动跳过/错误回调均不触发。根因层面 `resample` 失败概率低（内存/非法状态），但属于「错误被取消语义吞掉」的结构性缺口 | **偿还（中）**：区分取消与重采样失败（例如重采样失败时 `setError(DataCorrupted/DecodeInitFailed 既有码)` 并返回失败让解码循环收尾；`onAudioDecodeCallback` 检查 `writeDecodedBytes` 返回值）。不新增错误码；测试可用注入失败重采样替身（扩展现有测试文件）。与 #608 `threadFunc` 维持裁决的边界：本项只动失败分支错误传播，不改状态机线程模型 |
| A2-06 | `sdk/extractor/hls/HlsExtractor.cpp:64-71, 74-171` | `open()` 入口不重置 `m_audioSpec`、`m_declaredDurationUs`、`m_codecExtraData`；`closeFmt()` 只释放 `m_pkt/m_fmt` 并清 `m_audioIndex`。重开（`reopenConnection()` `:245-256` → `closeFmt()+open()`）若新连接无 extradata，旧的 `m_codecExtraData` 仍保留；`m_audioSpec`/`m_declaredDurationUs` 在 `open()` 早退失败时也保留上次值 | 失败后状态残留 | 解码线程 `reconnectForLiveCore`（`AudioStreamDecoder.cpp:1192-1210`）对重开成功后比对 `AudioSpec` 与 codec，不一致即计失败；但 extradata 按既有裁决不参与身份比对（代码注释引 #163），因此「同 spec 但无 extradata」的新连接可能静默沿用旧 extradata 送给解码器。可达：LIVE 重连跨不同 segment 属性 | **偿还（小）**：`open()` 顶部或 `closeFmt()` 中重置三者（`m_audioSpec = AudioSpec()`、`m_declaredDurationUs = 0`、`m_codecExtraData.reset()`）；不改诊断旁路（`m_lastReadError/m_diagValid` 已有重置 `:78-80`） |
| A2-07 | `sdk/audio/decode/AudioDecode.cpp:454-455, 486` | `decodePackets` 里对 `m_callback` 判空后调用（`:454`），`decode()` 里 `m_callback->onAudioDecodeCallback(out)` 无判空（`:486`）；否则会在回调处崩 | UB（空指针） | 构造参数 `AudioDecodeCallback *callback` 无契约断言；当前生产调用点全部传 `this`（`AudioStreamDecoder.cpp:1060`、`AudioDecodeProcess.cpp:181`），测试目标可能传 null 但测试构造点未在本次范围检索；现阶段**不可达** | **维持**；重开条件：出现允许 `callback == nullptr` 的构造调用方（如单测替身），届时统一判空或断言。改动面：1 行 |
| A2-08 | `sdk/extractor/mp3/ID3Iterator.cpp:20, 325, 399, 451` | `strdup(id)` 失败时 `mID=null`，而 `findV22Frame/findV23Frame/findV1Frame` 中 `if (!mID) { mFrameData = ...; return true; }` 把空 `mID` 当作匹配任意帧 | 静默失败（OOM 下取错帧） | 仅 OOM 时 `strdup` 失败；帧 id 均为短字符串（4 字节以内），实际不可达 | **维持**；重开条件：低内存策略纳入范围或 fuzz 发现。改动面：1 处构造函数 | 
| A2-09 | `sdk/audio/resample/AudioResample.cpp:236-244` | `widenPackedInputToSwr` 为 `void`：宽裁不匹配（非 `numChannel*3 → numChannel*4`）时只 `LOG_ERROR` 后返回，`m_inData[0]` 已被 `memset` 成 0，`resample()` 继续用全零输入跑 `swr_convert` 并返回 0 成功 | 静默失败（静音输出） | 当前只有 S24 满足 `m_inPackedBytes != m_inSpec.bytesPerSample`，且 S24 正好命中合法分支（`AudioSpec2AudioResampleSpec` `:299-313` 只支持 `AudioFormatS24`）；其余格式在 init 即失败，**现不可达** | **维持**；重开条件：新增第二种打包宽度与 swr 容器宽度不等的输入格式。届时把函数改为返回 bool 并由 `resample()` 返回失败 |

---

## 3. 轴三：未定义行为与内存/边界安全

### 3.1 候选条目

| ID | 文件:行 | 现状 | 风险 | 证据（调用点、可达性） | 建议处置 |
|---|---|---|---|---|---|
| A3-01 | `sdk/extractor/aiff/AIFFExtractor.cpp:168-182, 236-242, 254` | COMM 块读取后直接 `commonChunk2AudioSpec`：`audioSpec.durationMs = numSampleFrames * 1000 / sampleRate`（`:242`），未校验 `sampleRate != 0` → **整数除零**；`bytesPerSample = sampleSize >> 3`（`:239`），`sampleSize` 为 0–7 时 `bytesPerSample==0`，播放期 `AudioBuffer2HostEndian` 的 `for (size_t i = 0; i < size; i += spec.bytesPerSample)`（`:254`）**步长 0 死循环**；且 `:181` `offset += ck.chunkSize - sizeof(temp)` 在 `ck.chunkSize < 18` 时是无符号下溢（`ck.chunkSize` 提升为 `size_t`），offset 回退可能重复解析同一区域 | UB（除零、死循环）+ 边界 | 全部来自文件字节：构造一个 `FORM/AIFF` + `COMM`（sampleRate=0 或 sampleSize<8 或 chunkSize<18）即可触发；`AIFFExtractor::init()` 的 COMM 分支（`:162-182`）无任何值域校验，只有 `parseSoundChunk`（`:114`）事后用 `bytesPerSample > 0` 保护除法（保护不到 `durationMs` 与 `AudioBuffer2HostEndian`）。对比 `WAVExtractor`：采样率/位深/声道均有白名单（`WAVExtractor.cpp:130-153,196-210`） | **偿还（中）**：在 COMM 分支校验 `numChannels`（1..8）、`sampleSize ∈ {8,16,24,32,64}`、`sampleRate` 非 0（与 WAV 同口径）且 `chunkSize >= 18`，不合法即 `m_validFormat=false; break`；`AudioBuffer2HostEndian` 循环加 `bytesPerSample > 0` 防御。建议补 AIFF BadInput 夹具（扩既有 BadInput 测试文件，不新增 ctest 目标） |
| A3-02 | `sdk/extractor/HttpSource.cpp:316-327` | `parseInt64` 逐位 `v = v * 10 + (c - '0')`，无溢出检查；`off64_t` 有符号溢出为 UB | UB + 静默失败 | 输入来自服务器 `Content-Length` / `Content-Range` 头（不可信，头总量上限 256 KB）；`-O2` 下编译器可假设不溢出；溢出后可能得负数使 CL 校验失效或进入异常分支（与 A2-02 同一数据流）。调用点：`:370-371`（`parseTotal`）、`:465`（CL） | **偿还（小）**：每位前检查 `v > (INT64_MAX - d) / 10` 即返回 false；增加针对超长数字头的测试（可放既有 HTTP 测试文件） |
| A3-03 | `sdk/audio/resample/AudioResample.cpp:177-233`；`sdk/audio/decode/AudioStreamDecoder.cpp:985-1010` | `resample()` 只检查 `inLen/outLen/*outLen` 非空/非零，**不校验 `*outLen` 作为输出容量的上界**：先写满 `m_outData`，最后 `memcpy(out, m_outData[0], outSize)`（`:227`）后把 `*outLen = outSize`；头文件注释亦称 outLen「may be larger than calculated」（`AudioResample.h:20-21`，语义自相矛盾）。另未校验 `in==nullptr`/`out==nullptr` | UB（调用方缓冲溢出） | 唯一生产调用点 `AudioStreamDecoder::writeDecodedBytes`（`:989-1004`）用启发式 `numerator/denominator + 4096` 估算 `m_resampleBuf.size()` 并把 `estimate` 作为 `*outLen` 传入；典型比率下 4096 B 余量足以覆盖 `av_rescale_rnd(..., AV_ROUND_UP)` 的至多 1 帧与 swr delay，但「容量 = 启发式估算」无硬保证（大比例上采样、延迟累积、异常 spec 时 `outSize > estimate`）→ `memcpy` 越界写 `std::vector` 堆缓冲。当前常见设备/源组合未观测到（源码推断，未实测） | **偿还（中）**：把 `*outLen` 当入参容量：`outSize > *outLen` 时不写并返回负值（或扩 `m_outData` 后返回所需容量）；调用方看到失败扩容重试。同步补 `in/out == nullptr` 检查，并修正头文件注释。仅失败路径与容量语义变化，不改成功路径字节 |
| A3-04 | `sdk/extractor/mp3/ID3.cpp:29-36` | `MemorySource::readAt`：`off64_t available = (offset >= (off64_t)mSize) ? 0ll : mSize - offset;`——`offset < 0` 时 `available > mSize`，`copy` 取 `size`，`memcpy(data, mData + offset, copy)` 从 `mData` 之前读；`offset > mSize` 且 `copy == 0` 时仍计算 `mData + offset`（越界指针运算，形式 UB）；未判 `data==nullptr`/副本为 0 | UB（越界读） | 生产唯一调用 `ID3 id3(source, true)`（`MP3Extractor.cpp:241`，offset 默认 0），路径内偏移均合法；`ID3(const uint8_t*, size, ignoreV1)` 与三参构造是内部可用入口（测试/未来调用），零长输入时 `mData=null` 且 `memcpy(..., 0)` 触碰空指针（形式 UB） | **偿还（小）**：`readAt` 先判 `offset < 0`、`(size_t)offset >= mSize` 或 `data == nullptr` 返回 0，再计算拷贝；不改变正常路径返回 |
| A3-05 | `sdk/utils/AudioBuffer.cpp:25-45` | `setData/getData` 先算 `size_t available = m_size - offset;`：`offset > m_size` 时无符号下溢为极大值，`available >= len` 为真 → `memcpy(m_data + offset, ...)` 越界写/读。源/目标指针亦未判空 | UB（越界） | 生产调用点只有 `AudioDecodeProcess.cpp:35,56`：`offset` 由同一函数内 `offset += bytesPerSample` / `buf->size()` 累加，且新缓冲大小等于总和，数学上自洽；`setData` 无外部 offset 来源。**当前不可达** | **维持**；重开条件：出现外部传入 offset 的调用或该工具类被新模块复用。若顺手偿还：在 4 个 memcpy 前加 `if (offset >= m_size) return;` + 判空（极小，可搭车 A3-03 的解码清理票） |
| A3-06 | `sdk/utils/AudioBuffer.cpp:11-23`；`sdk/utils/AudioBuffer.h:13-20` | 二参构造 `AudioBuffer(char *buffer, size_t size)` 不接管所有权语义却由析构无条件 `delete[] m_data`；类有用户析构但未删除隐式拷贝构造/赋值（按值复制即双重释放） | UB（双重释放/所有权错配） | 全范围检索：二参构造在 `sdk/`、`app/` 生产代码**零调用**；`AudioBuffer` 也没有按值传递/容器值存（均 `shared_ptr<AudioBuffer>`） | **维持**；重开条件：出现外部缓冲构造或按值使用。可退让偿还：`AudioBuffer(const AudioBuffer&) = delete; operator= = delete;`（编译期约束，零运行期行为） |
| A3-07 | `sdk/audio/common/PcmGain.hpp:20, 76`；`sdk/audio/decode/VorbisDecode.cpp:330`；`sdk/extractor/aiff/AIFFExtractor.cpp:255-270` | 对 `char*` 数据直接 `reinterpret_cast<int16_t*/int32_t*/float*/uint16_t*>` 解引用或写入：`std::vector<char>` / `new char[]` 只保证 1 字节对齐；AIFF 换序用 `uint16_t*`/`uint32_t*`/`uint64_t*` 写回 | UB（未对齐访问，理论）+ 严格别名 | 调用点：`applyGainRamp` 作用于 `MusicPlayer::Impl::consumeAudioData` 的 `std::vector<char> buf`（`MusicPlayer.cpp:971-978`）与 `AudioBuffer` 数据；Vorbis 从 `m_interleavedBuf.data()` 读；x86_64/ARM64 允许未对齐普通访问，实际未观测崩溃，但 UBSan 会报 | **维持**（平台实测安全）；重开条件：CI 引入 UBSan 或新增严格对齐目标/向量化优化。偿还方案（若做）：逐样本 `memcpy` 到局部值再写回（改动局限 4 个循环，但属热路径，不应与错误清理票混做） |
| A3-08 | `sdk/utils/AudioRingBuffer.cpp:5-17, 19-27, 92-97` | `nextPowerOfTwo` 含 `v \|= v >> 32`（按位或赋值，右移 32 位）：32 位 `size_t` 平台上移位量等于位宽是 UB；`capacity > 2^63` 时 `v+1` 回绕到 0（`m_capacity=0`、`m_mask=SIZE_MAX`，`memset` 0 字节，release 下 assert 失效）；`reset()` 对 `m_buf` 的 `memset` 与两个原子位置写入不持锁 | UB（32 位/极值容量）+ 竞态（reset） | 当前唯一构造点是播放任务创建解码 ring（容量为固定常量级，远小于 2^63）；`reset()` 按 `AudioStreamDecoder.cpp:209-213` 注释只由解码线程在启动时调用（先于生产/消费），生产链达成串行；32 位目标不在现行 CI | **维持**；重开条件：新增 32 位工具链目标（届时以 `#if SIZE_MAX > UINT32_MAX` 守卫 `>> 32`）、或 `reset()` 需要从控制线程调用 |
| A3-09 | `sdk/audio/decode/AudioDecodeProcess.cpp:30, 48-57, 65-72` | `size = samples * numChannel * bytesPerSample`（`size_t` 连乘，无溢出检查）；`mergeDecodeBuffer` 总长累加无检查；`m_decSize * 1000 / bytesPreMs`（`off64_t` 乘 1000 可溢出，量级需 >9×10^15 字节）；`bytesPreMs == 0` 已有守卫（`:65-70`）。`mergeDecodeBuffer` 内 `buf->size()` 未判 `buf` 空 | UB（理论溢出/空指针） | 旧式整段解码路径；`samples/numChannel/bytesPerSample` 来自解码器回调或提取器 spec（已被各提取器约束到合理值）；累计时长在人类可播放文件范围内不会溢出。`m_decBufVec` 只 push `make_shared` 结果 | **维持**；重开条件：`AudioDecodeSpec` 允许超长样本/超大文件（>9 PB）或新增非受约束的解码后端 |
| A3-10 | `sdk/extractor/ape/APEPacketReader.cpp:75-106`、`asf/ASFPacketReader.cpp:75-106`、`m4a/M4APacketReader.cpp:79-110`、`mkv/MKVPacketReader.cpp:75-106` | 四个 `avioSeek` 同构：`newPos = ctx->pos + offset`（`SEEK_CUR`）、`ctx->size + offset`（`SEEK_END`）均在 `int64_t` 上有符号运算，无溢出检查；随后才做 `<0` / `>size` 钳制；溢出为 UB 且可能让非法定位绕过钳制 | UB（有符号溢出） | `offset/whence` 来自 FFmpeg 解复用器对容器元数据（cue/index/seek table 等）的字节定位请求；损坏容器可给出极端 `int64` 偏移（不可信输入）。四个文件复制同一实现；`source->readAt` 另有钳制兜底，但溢出发生在到达它之前 | **偿还（小-中）**：四处统一改写为溢出安全钳制（如先按符号分支比较边界再加减，或用 `__int128` 不可移植时以 `if (offset > 0 && ctx->pos > INT64_MAX - offset)` 判定后钳到 `size`/返回 -1）；保持 `AVSEEK_SIZE` 与 `SEEK_SET` 分支不变。可放既有 packet reader 单测夹具扩展 |

---

## 4. 轴四：并发与对象生命周期

### 4.1 已登记维持（#608）的交叉引用——仅在本票登记新证据

| 条目 | 位置 | 本票新证据 | 处置 |
|---|---|---|---|
| #608 `threadFunc` / `runFfmpegPacketLoop` | `sdk/audio/decode/AudioStreamDecoder.cpp:557-870, 1068-1286` | 未发现数据竞争新证据：共享状态均为 `std::atomic`（`m_stopRequest/m_seekRequestMs/m_abortDecode/m_state/m_threadFinished`，`AudioStreamDecoder.h:192-252`）；`seekToMs` 单槽先写后读的发布语义见 `:260-271` 与 `:370-375`；队列/锁只出现在 `setError`（`m_errorMutex`）。本票 A2-05 只涉及其调用的 `writeDecodedBytes` 失败分支错误传播，不改线程模型 | 已登记维持（见 #608），不重开 |
| #608 `consumeAudioData` | `sdk/MusicPlayer.cpp:913-1040` | `consumeAudioData` 作为 `WorkQueue` 定时任务与控制命令同队列串行；`m_audioDev` 调用（`write/getQueuedBytes/clearQueue`）未加锁，依赖这一串行前提保持成立。未发现锁序/可见性新问题 | 已登记维持（见 #608），不重开 |
| #608 `AudioDecodeProcess::init` / `AudioDecode::Impl::Impl` | `sdk/audio/decode/AudioDecodeProcess.cpp:75-216`；`sdk/audio/decode/AudioDecode.cpp:70-199` | 两者构造期完成；`av_log_set_level`/`av_log_set_callback` 改写 FFmpeg 进程级日志状态（`AudioDecode.cpp:87-90`、`AudioResample.cpp:100-118`），若未来并行构造多个解码器会与 FFmpeg 日志读取构成数据竞争——当前生产单解码线程下不成立，登记为“新证据，条件未满足” | 已登记维持（见 #608），不重开 |

### 4.2 候选条目

| ID | 文件:行 | 现状 | 风险 | 证据（调用点、可达性） | 建议处置 |
|---|---|---|---|---|---|
| A4-01 | `sdk/ScanExecutor.cpp:68-81`；`sdk/SwitchOpenExecutor.cpp:88-101`；`sdk/MusicPlayList.cpp:402-418, 455, 1644-1670` | 两个执行器 `shutdown(graceMs)` 超时后 `m_thread.detach()`；detach 的线程继续持有 `shared_ptr<Shared>` 及 `Job` | 生命周期（detach 后线程越界访问） | detach 安全性已逐点核对：扫描 job 为 `[weakSelf, request]` 调 `runScanRequest(weakSelf, request)`（`MusicPlayList.cpp:454-455`）；开闭 job 为 `[weakState, weakSelf]`，`weakSelf.lock()` 失败即不触碰 `MusicPlayList`（`:1645-1666`）；执行器对象析构后线程只访问自己的 `shared_ptr<Shared>`。ADR 0020 决策 5 / ADR 0021 决策 7 已文档化。残余风险仅为进程退出时 OS 回收长阻塞线程——有意接受 | **维持**；重开条件：新增不经 `weak_ptr` 的 job 提交方，或 ADR 0020/0021 的 detach 让步被修订 |
| A4-02 | `sdk/audio/device/AudioDevice.cpp:47-197`（所有成员无锁） | `m_isOpen/m_isStart/m_deviceID/m_sdlSpec` 无任何互斥或原子保护；接口注释未声明线程安全 | 竞态（若跨线程调用） | 生产调用全部落在 `WorkQueue` 单工作线程：`_play/_stop/_releaseAudio/onMusicPlayListError/handleDecodeError` 均为控制队列任务，`consumeAudioData` 为同一 `WorkQueue` 的定时任务（`MusicPlayer.cpp:1129`），解码线程不直接触碰 `AudioDevice`；因此串行前提成立。测试接缝 `setAudioDeviceForTest` 的跨线程调用属 #611 测试接缝范围 | **维持**；重开条件：`consumeAudioData` 或设备控制被移出同一 `WorkQueue` 线程、或新增真实多设备并发调用。建议在 `IAudioDevice.h` 注释登记该串行前提（文档性改动，非必须） |
| A4-03 | `sdk/extractor/HttpSource.cpp:651-653, 656-690`；`:419-457`（持锁网络） | `m_initCheck` 为普通枚举：`readAt` 在取锁**前**读一次（`:658`）、`initCheck()` 读时不取锁（`:651-653`），而 `close()` 在锁内写（`:688-689`）；`readAt` 全程持 `m_lock` 做 HTTP 请求（最长受 3 s 超时与取消位约束，慢速滴流可拉长），`getSize()/close()` 同锁需等待 | 竞态（`close()` 与 `readAt` 并发时）+ 阻塞 | 生产链中 `close()` **零调用**（检索 `sdk/`、`app/` 的 `DataSource::close` 调用点，仅 `AudioDevice` 同名方法），`m_initCheck` 在构造完成后不再变；`getSize()` 只在提取器初始化的单线程阶段调用。当前不构成实际数据竞争 | **维持**；重开条件：把 `close()` 接入取消/停止控制通道（届时把 `m_initCheck` 改为 `std::atomic` 并在锁内重读，或把网络 I/O 移出 `m_lock`） |
| A4-04 | `sdk/utils/AudioRingBuffer.cpp:32-88, 92-97` | SPSC 无锁环：`availableWrite/write`（生产者）与 `availableRead/read`（消费者）用 acquire/release 配对；`reset()` 直接清零两个位置并 `memset` 整个缓冲，无同步 | 竞态（若 reset 与生产/消费并发） | 调用合约：`AudioStreamDecoder.cpp:209-215` 明确「`reset()` 只能由解码线程发起，新段清零由 `threadFunc()` 第一件事完成」；生产链每次任务新建 ring，消费者在 reset 完成前读到的是空环。`read/write` 的发布顺序正确（写数据后 release 写 `m_writePos`，读方 acquire 读 `m_writePos`）；消费者读完 release 更新 `m_readPos`，生产者 acquire 读 | **维持**；重开条件：`reset()` 需要由控制线程触发（如整曲重播复用 ring）或出现多生产者/多消费者 |
| A4-05 | `sdk/extractor/FileSource.cpp:17-31, 189-196, 242-252, 292-296` | 三个进程级静态原子测试钩子（`g_readDelayMs/g_openDelayMs/g_probeDelayMs`）被所有实例共享；`readAt` 持 `m_lock` 期间按 `g_readDelayMs` `sleep_for`（`:292-296` 在 `:275` 锁内） | 竞态（测试串扰）+ 阻塞 | 钩子默认 0、仅测试设置且要求测后清零，属 #611 已登记的 18 个生产测试接缝之一；延时持锁期间控制线程的 `release()/initCheck()` 会阻塞等锁（测试刻意模拟慢介质，且 `acquire()` 延时刻意在锁外 `:191-195`） | 已登记维持（测试接缝见 #611）；仅登记新证据：`g_readDelayMs` 在锁内生效，未来若把该钩子用于生产诊断会放大控制路径阻塞。不重开 |
| A4-06 | `sdk/extractor/HttpSource.cpp:33-75`；`sdk/extractor/ExtractorFactory.cpp:24-60` | `wsaRefCount/mutex`、`extractorRegistry/mutex` 均为函数内静态变量 + `std::mutex` 保护；`ExtractorFactory` 在锁内拷贝 `ExtractorEntry` 后锁外调用 creator | 竞态（注册表/引用计数） | C++11 起函数内静态初始化线程安全；WSA 计数所有增减在锁内（`wsaAcquire/wsaRelease`）；工厂 `lookupEntry/createFromEntry` 锁外执行用户代码避免死锁，`ExtractorEntry` 含 `std::function` 可按值拷贝。未发现锁序问题 | **维持**（无缺陷，登记为已核对项）；重开条件：出现运行期动态注册/注销与 `createExtractor` 并发以外的共享可变状态 |

---

## 5. 与票面「已登记维持」项的边界核对

- **#610（三套错误约定 / `setAbortFlag` / 行缓冲；`packetAt` / `seekPacketByte`）**：本文不重新裁决。A2-05 的 `writeDecodedBytes` 失败返回值虽经 `AudioStreamDecoder`，但未改 `setAbortFlag` 语义；`DataSourceBase::m_abortFlag`（`sdk/extractor/DataSource.hpp:140-168`）为原子指针，`AudioStreamDecoder::start/stop` 在起线程前绑定、join 后解绑（`AudioStreamDecoder.cpp:147-148, 244-247`），满足既有维持理由。行缓冲相关日志不在候选之列。
- **#611（生产测试接缝 / 平台条件行）**：`FileSource` 的 3 个静态延迟原子与 `openHandleCount/peakHandleCount`（`FileSource.cpp:17-31, 223-253`）属已登记接缝；A2-03 只修 POSIX 短读的错误码语义，不是测试接缝调整。
- **#608（5 个并发/解码核心函数）**：仅 §4.1 登记新证据，不改维持结论；A2-05 的改动面被明确限制在 `writeDecodedBytes` 失败分支与 `onAudioDecodeCallback` 的返回值处理，不触碰 `threadFunc/runFfmpegPacketLoop/consumeAudioData/AudioDecodeProcess::init/AudioDecode::Impl::Impl` 的控制流。
- ASan：**未执行**；`docs/research/asan-core-channel.md` 记录的首轮 15/15 零报告是 2026-11-24 的时点事实，不能替代对本次候选路径的验证。建议落地票在 Linux 侧对 AIFF 坏 COMM、`HttpSource` 长 CL、`AudioResample` 容量做定向测试，必要时在 WSL/ASan 通道复跑（不进 CI）。

---

## 6. Top 偿还候选清单（按建议优先级）

| 排名 | 条目 | 文件:行 | 风险类型 | 建议 | 预估改动面 |
|---|---|---|---|---|---|
| 1 | A3-01 AIFF COMM 校验缺口 | `sdk/extractor/aiff/AIFFExtractor.cpp:168-182, 236-242, 254` | UB（除零/死循环/下溢） | 偿还 | 1 文件约 15–25 行 + BadInput/单测夹具 2–3 例 |
| 2 | A2-02 HttpSource 带 CL 响应体无上限 | `sdk/extractor/HttpSource.cpp:469-480`（对比 `:486-500`） | 内存耗尽/未捕获异常 | 偿还 | 1 文件约 10–15 行 + 本地 mock server 1 例 |
| 3 | A3-03 AudioResample 输出容量不入参 / 空参 | `sdk/audio/resample/AudioResample.cpp:177-228`；`AudioStreamDecoder.cpp:989-1010` | UB（堆越界）+ 失败语义 | 偿还 | 2 文件约 25–40 行 + 重采样单测 1–2 例 |
| 4 | A2-05 重采样失败被当取消吞掉 | `sdk/audio/decode/AudioStreamDecoder.cpp:951, 1001-1010` | 静默失败 | 偿还 | 1 文件约 10–15 行 + 注入失败替身 1 例 |
| 5 | A1-02 AudioResample 重试/部分初始化覆盖 | `sdk/audio/resample/AudioResample.cpp:141-171, 400-403` | 泄漏 + 空指针 | 偿还 | 1 文件约 15–25 行 + 单测（重复 init / 失败后 init） |
| 6 | A3-02 + A3-10 解析溢出（HTTP 头 / 四个 packet reader seek） | `HttpSource.cpp:316-327`；四个 `*PacketReader.cpp` `avioSeek` | UB（有符号溢出） | 偿还 | 5 文件约 30–45 行（四处同构可抽 helper）+ 单测各 1 例 |
| 7 | A2-01 FLACDecode init 失败忽略 | `sdk/audio/decode/FLACDecode.cpp:30-34, 66-74` | 静默失败 | 偿还 | 1 文件约 10–20 行 + 构造/失败测试 1 例 |
| 8 | A1-03 AudioDevice `stop()/close()` 非幂等误报 | `AudioDevice.cpp:131-134, 165-170`；`MusicPlayer.cpp:587-590, 1280-1283` | 误报日志 | 偿还 | 1–2 文件约 5–15 行 + 日志面断言（扩既有测试） |
| 9 | A2-03 + A2-04 FileSource POSIX 短读、UrlSource `avio_read` 错误 | `FileSource.cpp:311-324`；`UrlSource.cpp:219-232` | 静默失败/双端不一致 | 偿还 | 2 文件约 10–20 行 + Linux 截断夹具 / mock HTTP 1 例 |
| 10 | A1-01 AudioDevice 初始化顺序与返回值 | `AudioDevice.cpp:56-71` | 静默失败 | 偿还 | 1 文件约 10 行（构造期，不改接口） |
| 11 | A2-06 HlsExtractor 重开状态残留 | `HlsExtractor.cpp:64-71, 74-171` | 状态残留 | 偿还 | 1 文件约 5–10 行 + 重开夹具扩展 |
| — | 其余 14 条（A2-07/08/09、A3-05/06/07/08/09、A4-01…06） | 见 §2–§4 | — | 维持 | 0（仅登记重开条件） |

**规模估计**：全部偿还候选约 12 个文件、200–320 行净改动（含注释），测试以扩既有文件为主，不新增 ctest 目标、不改公开头/错误码/硬不变量。若裁决票希望压缩，最小高价值切片为 Top 1–4（约 2 个解码/提取器文件 + 1 个数据源文件，70–100 行）。

### 6.1 已核对但不建议本轮偿还的观察（防范围膨胀）

| 观察 | 位置 | 不建议偿还的理由 |
|---|---|---|
| `getSize(off64_t*)` 未判空输出指针 | `HttpSource.cpp:678-684`、`FileSource.cpp:328-337` | 全范围调用点都传栈变量地址；接口为内部 `DataSourceBase` 虚函数，改判空无实际收益 |
| `HttpSource::sendAll` 的 `(int)(len - sent)` 截断 | `HttpSource.cpp:104-108` | 仅当请求行 >2 GB 才触发，URL 来自用户/播放列表，实际长度 KB 级 |
| `ExtractorHelper::getMetaData()` 的 `total` 累加未防溢出 | `ExtractorHelper.hpp:165-190` | 仅测试仪器走该视图；生产为 `PacketCursor` 逐包拉取，不整段拼合 |
| `ASFExtractor` / `M4A` / `MKV` 等 FFmpeg 兜底路径的 `totalPktDuration * timeBaseMs` 乘法 | `ASFExtractor.cpp:249-259` | 量级受包数与时间基约束，破坏需构造 >9×10^12 的累计时长；优先级低于已立项的解析溢出 |
| `AudioDecodeProcess::mergeDecodeBuffer` 未判 `buf` 空 | `AudioDecodeProcess.cpp:48-57` | 容器元素只由 `make_shared<AudioBuffer>` 或 `PacketCursor` 非空包进入 |
| `AudioResample::Impl::getAVErrText` 未检查 `av_strerror` 返回与缓冲区初值 | `AudioResample.cpp:367-370` | `av_strerror` 对未知负值也会填 `"Unknown error occurred"`，仅日志文本层面 |
| `ID3::applyV2ExtendedHeader` / `removeUnsynchronizationV2_4` 的 AOSP 边界细节 | `ID3.cpp:330-436` | 关键步已有 `mSize/offset/dataSize` 守卫；逐分支形式化需 fuzz/ASan 支撑，暂列观察而非候选 |
| 各 `extractors` 的 `sniff` 魔数比较（memcmp 长度固定、buf 先读满） | `ExtractorFactory.cpp:280-312` 等 | `readHeader` 确保读满 16 字节，比较长度 ≤ 已读字节；无越界 |
| 「四个 PacketReader 没有 HLS 式读错误诊断旁路」 | `sdk/extractor/{ape,asf,m4a,mkv}/*PacketReader.cpp` | 属设计边界（ADR 0002 可解性由 EOS 汇总兜底；HLS 的旁路由 P3 规格单独要求），新增诊断接口超出清理范围 |

---

## 7. 给地图的裁决票拆分建议（#644–#647）

| 建议票 | 主题 | 覆盖条目 | 依赖 | 说明 |
|---|---|---|---|---|
| #644 | 初始化失败清理与设备生命周期 | A1-01、A1-02、A1-03、A2-01、A2-06 | 本票 | 偏「失败后留下的对象状态」：AudioDevice（构造/幂等 stop/close）、AudioResample、FLACDecode、HlsExtractor。改动小、无跨模块语义 |
| #645 | 数据源与容器的错误路径硬化 | A2-02、A2-03、A2-04、A3-02、A3-10 | 本票 | 网络/文件 IO 与解析边界：HttpSource CL 上限与 parseInt64、FileSource POSIX 短读、UrlSource 读错误、四个 packet reader seek 溢出。可拆为「网络子票」与「本地/容器子票」，但建议同票以统一错误出口口径 |
| #646 | 解码与重采样边界及错误传播 | A2-05、A3-03、A3-01、A3-04（可搭车 A3-05、A3-06 防御） | 本票 | 解码链路：AudioResample 容量契约 + 失败传播、AIFF COMM 校验、ID3 MemorySource 边界。与 #645 并行不冲突（文件不重叠） |
| #647 | 维持项批确认与重开条件登记 | A2-07、A2-08、A2-09、A3-05、A3-06、A3-07、A3-08、A3-09、A4-01…06 + #608/#610/#611 交叉项 | 本票 | 不落地代码或仅允许 `= delete` 类编译期约束；逐条写入「维持 + 重开条件」，关闭地图前作为维持清单核对。若裁决票倾向把 A3-05/A3-06 一并偿还，可移入 #646 |

**待裁决票回答的开放点**（回应地图 `Not yet specified`）：

1. **测试判据形态**：上述偿还项全部可在既有测试文件内扩展（AIFF BadInput 夹具、HttpSource mock server 用例、AudioResample/AudioStreamDecoder 单测、FileSource Linux 截断夹具），不新增 ctest 目标；日志类改动（A1-03）是否允许以日志面断言为判据，还是仅以行为不变 + 人工核对？
2. **A3-07（未对齐 `reinterpret_cast`）是否纳入偿还**：若 CI 不加 UBSan，建议明确维持并在重开条件写「引入 UBSan」；若希望本轮消除，可从 #646 单列一小项（热路径 `memcpy` 重写，零功能变化）。
3. **A1-01 的 `SDL_Quit`**：确认维持「`~Impl` 调 `SDL_Quit`」的现状（并接受未来多实例需改造），还是在本轮把清理改为引用计数（会触及 `MusicPlayer` 设备替身生命周期，不建议与本次清理混做）。
4. **与 #608/#610/#611 的维持项**：本票未发现需要翻转既有裁决的新证据；#647 只做清单化确认。

---

## 8. 附：本票未覆盖与限制

- 未构建、未运行测试、未跑 ASan；所有「可达/不可达」为静态调用链分析。
- 未逐行通读 `app/` 16 个界面文件（仅核查 `new` 所有权模式与已知 `PlayerController` 边界），UI 线程与 `Player` 回调的重入语义不在四轴内；如后续需要，可另立 UI 线程票。
- 提取器的通用头部嗅探/魔数探测（`ExtractorFactory.cpp`、各 `sniff`）只检查了返回值与空指针，没有对每个魔数比较分支逐一做边界证明；`sdk/cosmos/WorkQueue.hpp` 在范围外，仅作为依赖引用其行为注释（`MusicPlayer.cpp:228-234`）。
- 计数为定位性粗扫，不是审计判据；落地的精确改动行以实施票 diff 为准。

---

## 9. 逐文件核对记录（含未立项观察）

下表是本票通读/定点核对过的生产文件与结论摘要；「未立项」不等于已证明无缺陷，只表示在四轴与当前可达性判断下没有形成独立候选。

| 文件 | 核对重点 | 结论 / 未立项原因 |
|---|---|---|
| `sdk/extractor/FileSource.cpp` | `openInternal/acquire/release/readAt` 锁与句柄计数、短读 | 配对成立；POSIX 短读立项 A2-03；负 offset 时 `m_length - offset`（`:289`）理论上可溢出但 `offset=INT64_MIN` 无生产来源，登记为 A3 类维持观察；`getSize` 不解引用空指针（调用方均传栈变量） |
| `sdk/extractor/HttpSource.cpp` | URL 解析、头解析、CL/无 CL 体、Range、WSA 计数、锁 | A2-02、A3-02 立项；`parseUrl` 拒绝 https、空 host、越界端口交由 `getaddrinfo` 报错；`resolveLocation` 只接受 http 相对/绝对路径并拒绝 `https://`（`:523`）；重定向次数上限 5（`:693`）；`sendAll` 的 `(int)(len-sent)` 截断需 URL 路径 >2 GB，不可达（维持） |
| `sdk/extractor/UrlSource.cpp` | 白名单与超时、`avio_read` 错误、variant 复查、`resolveUrl` | A2-04 立项；`sniffHead` 对 variant 取回失败显式置 `m_headLive=false` 拒绝，符合 ADR 语义；`kHeadSniffMaxBytes` 上限外最多多收 4 KB（遍历前判上限、`insert` 整段），可忽略；`avformat_network_init()` 每调用幂等、无 deinit（维持） |
| `sdk/extractor/hls/HlsExtractor.cpp` | 打开/关闭/重开、诊断旁路、白名单、extradata | A2-06 立项；`avformat_open_input` 失败后把 `m_fmt=nullptr` 归一口径（`:124-127`）与注释一致；`protocol_whitelist=http,tcp`、`rw_timeout=3000000`（`:106-113`）；`m_consume` 重开归零（`:253`）；`closeFmt()` 幂等 |
| `sdk/extractor/DataSource.hpp`、`AbortInterrupt.hpp` | `SourceLease` 移动语义、`setAbortFlag` 原子指针、`getUri`、大端读取帮助函数 | `SourceLease` 删除拷贝、移动后清 `m_acquired`（`:224-246`）；`m_abortFlag` 默认 `{nullptr}` 且 release/acquire 配对（`:140-168`）——#610 维持项，无新缺陷；`getUri` 的 `snprintf` 结果判定 `ret >= 0 && ret < bufferSize`（`:194-200`）正确 |
| `sdk/extractor/ExtractorHelper.hpp` | `getMetaData()` 拼合、`PacketCursor`、`packetCount=kUnknown` | `total` 累加无溢出检查（理论，packet 总量即文件总长级）；`packetAt` 空包跳过、`countKnown=false` 遇 `nullptr` 即停（`:314-334`），与 ADR 0002 一致；生产零调用 `getMetaData`（仅测试仪器），维持 |
| `sdk/extractor/ExtractorFactory.cpp`、`ExtractorFactory.h` | 注册表锁、sniff、失败释放 | `finalizeExtractor` 两个失败出口均 `delete`（`:139-149`）；`createFromEntry` 调用 creator 在锁外；`sniffExtensionByMagic` 读 16 字节且 `readHeader` 判空源；未立项 |
| `sdk/extractor/PcmPacketReader.hpp` | 包切片对齐、短读尾包 | `alignPacketBytes` 对 `frameBytes==0` 退回 64 KB、对 `frameBytes>=64KB` 返回 `frameBytes`；生产上 AIFF/WAV 的 frameBytes 受位深/声道白名单约束，WAV 有校验、AIFF 缺校验归入 A3-01；短读逻辑依赖数据源返回真实字节数（见 A2-03） |
| `sdk/extractor/{ape,asf,m4a,mkv}/*PacketReader.cpp` | FFmpeg 上下文生命周期、`avioRead/avioSeek`、取消与 EOF | 生命周期配对成立（§1.1）；`avioSeek` 溢出四处同构归入 A3-10；`av_read_frame` 返回负值一律视为包结束，可解性交 EOS 兜底（ADR 0002，且 `HlsExtractor` 另有诊断旁路；四个 PacketReader 无诊断旁路——登记为设计现状，不单独立项） |
| `sdk/extractor/mp3/MP3Extractor.cpp` | `Resync` 循环边界、`ID3::Iterator` 释放、`sscanf` | `sscanf` 返回值按 `== 2` 检查（`:259`），未检查 `value` 长度但目标为 `int32_t` 且格式固定；`Resync` 的 `buf/tmp/remainingBytes` 在 `remainingBytes<4` 时先拷贝剩余再重填（`:160-179`），`bytesToRead = 1024 - remainingBytes` 不会越界；`new/delete` 配对；未立项 |
| `sdk/extractor/mp3/ID3.cpp`、`ID3Iterator.cpp` | `MemorySource::readAt`、`parseV2/V1` 内存、unsynchronization、`getAlbumArt`、`getstring` | A3-04 立项；`parseV2` 对 `size/header/padding` 均有上界核对（`:370-436`），`getAlbumArt` 各步有 `consumed >= size` 守卫（`:469-510`）；`v2.4` 去同步循环边界依赖原始 AOSP 逻辑，未逐分支证明（未立项，待 fuzz/ASan 才升级）；`strdup` 见 A2-08 |
| `sdk/extractor/aiff/AIFFExtractor.cpp` | COMM / SSND / 偶字节对齐、`AudioBuffer2HostEndian` | A3-01 立项；SSND 有 `min(声明长度, 文件剩余)` 截断保护（`:96-110`）；未知块计数上限 16（`:198-201`）；偶字节 padding 修正（`:220-222`）逻辑正确；`FVER` 读完 4 字节但 `ck.chunkSize` 可能 ≠4，随后未按 `ck.chunkSize` 对齐（与注释「逐 chunk 严格前进」不符的残余：FVER 若声明更大 size，后续解析会错位，属格式容错而非 UB） |
| `sdk/extractor/wav/WAVExtractor.cpp` | fmt/data 校验、PCM 帧宽、时长 | 声道 1..8（`:130`）、采样率非 0（`:146`）、位深白名单（`:196-210`）齐全；`chunkSize > remainingSize` 拒绝（`:303`）；`bytesPerMs` 有 0 值守卫（`:247,256`）；未立项 |
| `sdk/extractor/{flac,aac,ogg,ape,asf,m4a,mkv} Extractors` | spec 合法性、魔数/头解析、初始化失败返回、整块与流式分支 | 各 `init` 失败路径返回 `NO_INIT`/错误并保留 `m_initCheck`；`APEExtractor` 在 sr/ch/bps 为 0 时回退 `parseApeHeader` 并重新判空；`AACExtractor` 显式 `sampleRate==0` 拒绝；`ASFExtractor` 顶层对象数上限 1024、对象头长度与剩余校验（`:131-158`）、`appendMultiplePayloads` 的 `remain` 与 `remainingPayloads` 除法有非零保护（`:700-706`）；未形成新候选 |
| `sdk/extractor/flac/FLACFrameReader.cpp`、`aac/AACFrameReader.cpp`、`mp3/MP3FrameReader.cpp` | 帧头扫描上限、缓冲区增长、整数下标 | `findHeader/emit/appendChunk` 均按当前缓冲长度限定读指针，`kMaxScanBytes/kReadChunk` 常量封顶扫描；`MP3FrameReader` 位率/采样率表下标先校验范围；未立项（局部索引证明以现有 BadInput 覆盖为主） |
| `sdk/extractor/HttpSource` 之外的数据源（`UrlSource`、`DataSource.hpp`） | `readAt/getSize/initCheck/close` 接口一致性 | `UrlSource::readAt` 恒 `-1`（直通路径不供数），`close()` 继承基类空实现；`FileSource/HttpSource` 的 `getSize` 不判空指针（调用方均传有效栈变量，维持） |
| `sdk/audio/decode/AudioDecode.cpp` | FFmpeg 上下文与 extradata、parser、`goto err/end`、`m_callback` | 配对成立；`goto` 的 `err:` 在循环外做 `av_packet_unref` 后返回 `ret`（`:430-476` 范围）不泄漏所有权（`m_pkt->data` 为借用指针）；`av_mallocz` 结果由 `if (m_ctx->extradata)` 守卫（`:171-174`）；`m_scratch` 仅在 `decodePacket` 线程使用；A2-07 为判空一致性；未立项 |
| `sdk/audio/decode/AudioStreamDecoder.cpp`、`.h` | 线程起停、单槽 seek、取消、重采样路径、回调写入 | 起停与槽语义按 #608 维持（§4.1）；A2-05 立项；`m_interleaveBuf/m_resampleBuf` 只在解码线程使用（`held` 统计读容量，`:331` 只读）；`createResampler` 失败返回 nullptr 由 `setError(DecodeInitFailed)` 承接（`:909-913`）；未发现新竞态 |
| `sdk/audio/decode/FLACDecode.cpp` | libFLAC 回调、lineData 重分配、seek/长度、MD5 | A2-01 立项；`write_callback` 在 `numChannel/blocksize` 变化时先释放旧 `lineData/lineSize` 再分配（`:373-411`），与析构配对；`initFromDataSource` 无校验（并入 A2-01）；`m_callback` 无判空（构造恒传 `this`/`AudioDecodeProcess`）；未另立项 |
| `sdk/audio/decode/VorbisDecode.cpp` | `ov_open_callbacks/ov_clear`、Ogg 回调、seek、`decodeOne` |  reopenAsStreaming 只在未产出音频时调用一次（`:275-289`），递归深度 1；`ov_info` 校验 channels/rate；`m_interleaveBuf` 固定 8192 字节；A3-07 对齐项涉及 `int16_t*` 读（维持）；未立项 |
| `sdk/audio/decode/AudioDecodeProcess.cpp` | 三条 `init` 分支、`onAudioDecodeCallback`、`finalizeDecodeBuffer` | 各分支失败返回 `INVALID_OPERATION` 且 `m_decBuf` 尚未发布；`bytesPreMs==0` 已守卫（`:65-70`）；A3-09 溢出理论项维持；`mergeDecodeBuffer` 未判空 `buf` 但唯一来源为 `make_shared` 非空；未立项 |
| `sdk/audio/resample/AudioResample.cpp`、`.h` | `init` 重试、容量重分配、24-bit 扩宽、输出拷贝 | A1-02、A2-09（维持）、A3-03 立项；`reallocSampleBuffer` 先用新指针再释放旧指针（`:341-365`），失败时 `av_freep(&newBuffer)` 且旧缓冲保留，状态自洽；`ensureInputCapacity/ensureOutputCapacity` 比较的是 `requiredSamples > samples`；未另立项 |
| `sdk/audio/device/AudioDevice.cpp`、`.h` | SDL 生命周期、open/start/stop/write/close、无锁状态 | A1-01、A1-03 立项；A4-02 维持（单 WorkQueue 线程）；`AudioDevice` 外层方法恒返回 0/缓存错误码，错误由内层日志呈现（既有约定，非新债务） |
| `sdk/utils/AudioBuffer.cpp/.h`、`AudioRingBuffer.cpp/.h`、`PcmGain.hpp`、`ByteUtils.cpp`、`PrefillGate.cpp`、`Utf8Path.h` | 缓冲边界、原子环、增益、字节序、预填门 | A3-05/06/07/08 维持、A3-03 涉 `PcmGain` 调用侧；`ByteUtils` 为无状态内联读写；`PrefillGate` 为条件变量门控（由既有单测覆盖，未发现虚假唤醒/超时缺口）；未另立项 |
| `sdk/MusicPlayer.cpp`、`MusicPlayList.cpp`、`player_impl.cpp`、`ScanExecutor.*`、`SwitchOpenExecutor.*` | 控制队列与解码线程的 stop/join 次序、执行器 detach、`m_audioDev` 替换、回调 | A1-03（误报日志）、A2-05 调用点、A4-01/02/03 维持；`~Impl` 先 `m_workQueue.shutdown()` 再 `_releaseAudio()`（`MusicPlayer.cpp:228-234`），注释与现状一致；`retiredTask`/`pendingSwitch` 均用 `shared_ptr`+弱引用回投，未发现悬垂；未另立项 |
| `sdk/LogWrapper`/`log/*`、`ErrorCode*`、`Metrics.*`、`version.cpp`、`LogApi.cpp`、`logging_impl.cpp` | 单例/log 宏、指标、错误码 | 无会话级资源；`std::mutex` 用于日志/指标内部串行；未立项 |
| `app/*.cpp/.h`（16 文件） | `new` 所有权、`PlayerController` 与 `Player` 边界、`main` 生命周期 | Qt 父对象树 + `unique_ptr` 持有主控制器（`mainwindow.cpp:1609`）；`new QSpacerItem`（`mainwindow.cpp:40`）返回给布局接管；未逐行审计 UI 线程与回调重入（§8 限制） |
| `sdk/log/boost_log/LogWrapper.cpp`、`sdk/log/LogWrapper.cpp` | 后端单例 `new` | 进程期持有，无会话生命周期；未立项 |

---

## 10. 实施注意（供裁决票/落地票引用）

1. **不改公开面**：所有偿还候选都位于 `sdk/audio/**`、`sdk/extractor/**`、`sdk/utils/**` 或 `sdk/MusicPlayer.cpp` 内部；不改 `sdk/include/soundbridge/*.h`、错误码枚举、能力位、审计判据、ctest 目标数。
2. **不改成功路径字节**：A3-03（容量契约）与 A2-05（失败传播）需用现有播放/解码断言证明成功路径逐字节不变；A3-01 只把原先会崩溃/死循环的坏 COMM 从「进入解析器」改为 `NO_INIT` 拒绝，WAV 同口径。
3. **测试承载**：
   - AIFF 坏 COMM（`sampleRate=0`、`sampleSize=4`、`chunkSize=0`）→ 扩 `sdk/test` 既有 BadInput/提取器用例文件（不新增 ctest 目标）；预期 `initCheck()!=OK` 且进程不崩溃。
   - HttpSource 超长 `Content-Length`、超长数字头 → 扩既有本地 mock server 用例；超限请求应在体上限处失败且不抛异常出构造。
   - `AudioResample::resample` 传入小容量 `*outLen` → 返回负值且不越界；`init` 失败后重复调用不泄漏（ASan 通道验证最直接）。
   - `AudioStreamDecoder` 重采样失败注入 → 进入 ERROR/错误回调而非静默空播。
   - `FileSource` 短读行为在 Linux `sdk-coverage` 侧验证，Windows 保持不变。
4. **不引入新平台 `#ifdef _WIN32`**：A2-03 只改既有 `#else` 分支内的 `gcount()` 逻辑；A3-10 的溢出钳制写成平台无关的 `int64_t` 判断。
5. **与 #647 的关系**：维持条目只需在裁决票正文逐条抄录「处置=维持 + 重开条件」，不产生代码提交；若某条被裁决为「偿还」，建议按所属文件并入 #644–#646 对应落地提交，每项独立提交并单独通过双轴评审。
6. **风险排序复核**：Top 1–4（A3-01、A2-02、A3-03、A2-05）是本票认为唯一可能在真实输入/部署下表现为「崩溃、内存耗尽、越界写、整首无声」的四项；其余偿还项主要价值在错误可诊断性与双端一致，可按裁决票节奏拆分。

---

## 11. 后续取证清单（可选，非本票范围）

下列动作需要编译或运行环境，本票未做；供裁决票决定是否让落地票顺带执行：

| 动作 | 针对条目 | 环境 | 预期证据 |
|---|---|---|---|
| 用构造的 AIFF 夹具（`sampleRate=0` / `sampleSize=4` / COMM `chunkSize=0`）跑提取器初始化 | A3-01 | 本机 Windows + Linux | 当前预期：除零/死循环/负偏移读失败（需加超时保护观测） |
| 在 ASan 通道（`-DENABLE_ASAN=ON`，`build-asan` 或 WSL 配方）跑 `ctest -R '^sdk_' -j2` | A3-03、A1-02、A3-01、A2-02 | Linux / WSL | 确认修复前后越界/泄漏报告差异；不设 CI 门禁 |
| 本地 mock HTTP server 返回 `Content-Length: 9223372036854775807` 与逐字节滴流 | A2-02、A3-02 | 任一平台 | 观察内存增长/超时与 `parseInt64` 行为；验证修复后上限生效 |
| `AudioResample::resample` 传入 `*outLen=1` 与小缓冲，检查返回与哨兵区 | A3-03 | 任一平台 | 修复前写越界哨兵，修复后返回负值 |
| 重复 `AudioResample::init`（首次中途失败后再次调用） | A1-02 | 任一平台 + ASan | 修复前泄漏/空指针，修复后单一初始化语义 |
| Linux 下播放中截断本地文件（`PcmPacketReader` 尾包） | A2-03 | Linux `sdk-coverage` | 现行为丢尾包并报 `FAILED_TRANSACTION`；修复后交出短尾包后正常 EOS |
| 构造超大 `SEEK_END/SEEK_CUR` 偏移的 MP4/Ape/ASF/MKV 夹具或直接单测 `avioSeek` | A3-10 | 任一平台 | UBSan 下命中 signed-integer-overflow；修复后钳制到 `[0, size]` |
| 触发 `AudioStreamDecoder` 重采样失败（低内存/替身） | A2-05 | 任一平台 | 现行为继续跑完整曲无错误回调；修复后进入错误态 |
| `thread_local`/TSAN 视角复核 `av_log_set_callback` 与双解码器并行构造 | §4.1 交叉项 | Linux TSAN（非 CI） | 现单解码线程不触发；若未来并行构造需改为进程一次初始化 |

**本票结论复核**：以上清单不改变 §6 的排序与 §7 的拆分建议；若落地票因测试判据不得不缩小范围，优先保留 A3-01 与 A2-02（输入即崩/内存耗尽），A3-03/A2-05 次之，其余可按 #644–#647 的依赖顺序后置。
