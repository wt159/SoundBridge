# 生产代码 TODO 收口事实快照（设备枚举/选择 · ASF 四处 · MP3 seeker · WAV double · .wsig）

> **时点**：2026-12-17。**基线**：`master` = `5e5b881a104acbd97b8dc7ed32f21760d43d9923`（2026-12-17 00:30:04 +0800，`Merge pull request #576 from wt159/implement/coverage-residual-notes`；`git branch --show-current` = `master`，`git status --short` 为空）。
> **票据**：研究票 [#583](https://github.com/wt159/SoundBridge/issues/583)，父地图 [#582](https://github.com/wt159/SoundBridge/issues/582)「地图：生产代码 TODO 收口（设备枚举/选择 · ASF 解析 · MP3 seeker · WAV double · .wsig）」。
> **取证方式（全部只读，未改任何 tracked 源码 / 测试 / 文档 / 配置，未提交）**：
> 1. 直读 `master` 源码 / 文档 / CMake / `.github/workflows`；
> 2. `HTTP_PROXY= HTTPS_PROXY= gh issue view 519 --comments` / `523 --comments`（原始裁决与落地评论）；
> 3. 只读 `git log --all -S "XINGSeeker" -- sdk`、`git show research/...:docs/research/...`、`git diff --stat c3603f7c3..HEAD`；
> 4. 只读 `python scripts/audit_invariants.py`、`(cd build && ctest -N)`；
> 5. 只读 `ffprobe`（系统安装版）/ `python` 读文件头；在 `sdk/3rdparty/ffmpeg-4.4.4` 源码里 `grep -i wsig`；
> 6. 只读直读 `sdk/3rdparty/SDL-release-2.28.1` 头文件与 `src/audio/SDL_audio.c`；
> 7. **运行既有构建产物** `build/sdk/test/UnitTests.exe`（`build/` 为 `.gitignore` 忽略目录，文件时间 2026-12-16 21:41；运行时设 `SDL_AUDIODRIVER=dummy` 并把 `sdk/3rdparty/dist/windows_x86_64_gcc_debug/bin` 加入 `PATH`），执行 `-ts=MediaCoverage -s`、`-ts=AudioDevice -s`、`-tc="*wsig*" -s`；测试日志落在 `build/sdk/test/log/`（同样被 `.gitignore` 覆盖，不产生 tracked 改动）。
> 8. 未在本机重跑 lcov 覆盖率（`which lcov` 无结果），覆盖率数字只引用既有 CI 快照分支。
>
> **性质**：时点快照，不是规格、不是登记册。行号会漂移，以「`文件:行` + 原句 / 命令输出」为准。
> **符号约定**：`【事实】`＝源码 / 命令 / 日志直接可见；`【推断】`＝由事实推出但未直接打印，已逐条标注。
> 本快照正文经 git plumbing 写入独立分支 `research/todo-closeout-facts` 的 `docs/research/todo-closeout-facts.md`，主工作树零改动。

---

## 0. 结论速览

| # | 项 | 事实结论（一句话） | 推荐终态 | 主要代价 / 风险 |
|---|---|---|---|---|
| 1 | `AudioDevice` 枚举 / 选择 | `getDeviceList()` / `selectDevice()` 是两个 `return 0` 空桩（`AudioDevice.cpp:88-98`）；且 `Impl` 构造把枚举写在 `SDL_Init(SDL_INIT_AUDIO)` 之前（`:56-71`），实测首建进程打印 `Audio device number: -1`、`m_devSpecList` 为空。`open()` 恒 `SDL_OpenAudioDevice(nullptr, 0, …)`（`:114`）。全仓生产代码无调用者（`MusicPlayer` 只调 `getDeviceSpec`），调用者只有测试与替身。 | **显式不支持（不造桩）**：改口径注释 + 改两条会误导的测试断言；保留 `open()` 默认设备 | 低风险、纯注释/测试；真机枚举需硬件，`SDL_AUDIODRIVER=dummy` 下数量不可判 |
| 2 | `ASFExtractor` 四处 TODO | `:187` 的 TODO **过时**：`parseDataObject` 已在 `:467-674` 完整实现并被回退路径 `:190` 调用；`parseOpaqueData`（`:676`）与 `parseIndexObject`（`:901`）**全仓零调用点**，是 `return OK` 空壳；`guidSimpleIndex` 分支（`:196-197`）为空体＝跳过该对象，偏移照常前进（`:202`）。播放 seek 走 `avformat_seek_file(..., AVSEEK_FLAG_BYTE)`（`ASFPacketReader.cpp:264-280`），不依赖自仓解析索引。 | **清过时注释 + 删两个空壳 + 在 `asf/AGENTS.md` 显式登记**（不回填索引解析） | 无行为变化；覆盖率只升不降（删 0 命中行） |
| 3 | `MP3Extractor` seeker | `:261-273` 的 `XINGSeeker` / `VBRISeeker` / `mMeta` / `kKeyEncoderDelay` 全是注释里的名字，**全仓与全部 git 历史均不存在对应类**；`:273` 的 `void *mSeeker = NULL;` 是构造器里的**局部变量**，`:274` 与 `:326` 两条分支恒为「无 seeker」，走 `:326-339` 的文件大小 ÷ 首帧码率估算。仓库 3 份 MP3 素材全是带 `Info` 头的 CBR（无 `Xing` / `VBRI`），MediaCoverage 实测 `declared == measured`。 | **纯清理死变量与注释 + 登记 VBR 局限**；不接回 seeker | 清理约 30 行、行为逐位不变；接回需自写解析器且无 VBR 素材 / 无消费面 |
| 4 | `WAVExtractor` 64-bit double | `:233-236` 对非扩展 `WAVE_FORMAT_IEEE_FLOAT` 仅接受 32-bit，64-bit 返回 `ERROR_UNSUPPORTED`；`AudioFormat` 枚举 / 位深映射 / 字节宽 / `AudioDecode` / `AudioResample` / 重采样测试**均已支持 `AudioFormatDBL64`**。但 `WAVE_FORMAT_EXTENSIBLE` 分支只比对 GUID 尾 14 字节且不校验位深（`:195-227`），【推断】扩展型 float64 现会被放行。无任何测试 / 素材覆盖 IEEE_FLOAT 或 64-bit。 | **明确拒绝并删 TODO 注释**（并补扩展分支同口径检查）；若产品要 float64，补支持也仅 1 条件 + 测试 | 拒绝：注释/文档 + 1–2 条合成用例；补支持：改 1 条件 + 合成素材 + `start()`/重采样测试，需实测 |
| 5 | `.wsig` | `ExtractorFactory.cpp` 注册表与 `defaultExtractorMap` 均无 `.wsig`；`test_extractor_isolated.cpp:515-540` 用真实素材（`music/music-wwsig.wsig`，796024 B，`RIFF`+`WSIG`，已 tracked）锁「查表为假 + 开 sniff 仍为 null」；ffmpeg 4.4.4 源码零 `wsig` 命中，`#519` 裁决「拒绝」、`#523` 落地拒绝用例。 | **维持拒绝、零代码改动**；可选把 `doc/format-support.md:160` 那行拆行整理成显式口径 | 零风险；仅 1 行文档仍把 `.au/.nsp/.w64` 与 `.wsig` 写在同一行（`:162` 已有更正注） |
| 6 | 改动面 / 硬不变量 | 当前真源审计：判据 **115**（102/10/3）、锚点 **39**、`PlayerCommandPort` **22**、`SOUNDBRIDGE_ABI_VERSION` **2**、`AppUiPorts` **4**、ctest **15**、工厂注册表 **19**、`defaultExtractorMap` **18**、覆盖度矩阵 **24 行 / 18 扩展名**、BadInput **55 用例 / 400 断言**、`AppUiTests` 素材 **27** / 注册表常量 **19**。以上五个 TODO 的**任何**清理/登记方案都不触及这些数字；只有「新增格式 / 往 `music/` 加素材 / 新增 ctest 目标」才会触及（本批均不需要）。 | 保持全部数字不动 | — |

---

## 1. `AudioDevice` 设备枚举 / 选择

### 1.1 现状代码（`sdk/audio/device/AudioDevice.cpp`）

- 【事实】`Impl` 私有成员（`:19-20`）：`std::map<uint64_t, AudioDevSpec> m_devSpecList;`、`std::map<uint16_t, std::string> m_driverList;`；`AudioDevSpec = std::pair<std::string, SDL_AudioSpec>`（`:10`）。
- 【事实】构造器顺序（`:47-81`）：
  - `:55-62`：`m_devSpecList.clear(); m_deviceNum = SDL_GetNumAudioDevices(0); for (i…) { SDL_GetAudioDeviceName(i,0); SDL_GetAudioDeviceSpec(i,0,&spec); m_devSpecList.emplace(i, …); }`
  - `:63-67`：`m_driverList` 填 `SDL_GetNumAudioDrivers()` / `SDL_GetAudioDriver(i)`；
  - `:69`：`printInfo();`
  - `:71`：**`SDL_Init(SDL_INIT_AUDIO);`**（在枚举之后；返回值未检查）。
  - `:73-80`：默认 desired SDL spec（44100 / `AUDIO_S16SYS` / 2ch / 882 samples / callback NULL）→ `m_devSpec`。
- 【事实】桩（`:88-98`）：
  ```cpp
  int AudioDevice::Impl::getDeviceList(std::vector<AudDevPair> &devList)
  {
      // TODO: implement
      return 0;
  }

  int AudioDevice::Impl::selectDevice(uint64_t id)
  {
      // TODO: implement
      return 0;
  }
  ```
- 【事实】公开包装（`:291-306`）：`AudioDevice::getDeviceList()` 建空 `devList` → `m_impl->getDeviceList(devList)` → 返回（**忽略 `Impl` 返回值**，总是返回空 vector）；`AudioDevice::selectDevice(uint64_t id)` 直通 `m_impl->selectDevice(id)`；`getDeviceSpec` 直通 `getAudioSpec`（`:100-104`，回填 `m_devSpec`、恒 0）。`AudioDevice.cpp:284-289` 构造/析构自管 `Impl`，`:83-86` 析构调 **`SDL_Quit()`**（整进程 SDL，而非 `SDL_QuitSubSystem`）。
- 【事实】`AudioDevice.h:42` 声明 `std::vector<AudDevPair> m_deviceList;`——全仓 grep 只有这一处声明，**从未读写**。
- 【事实】`IAudioDevice.h:14-16` 原句：「接口覆盖 AudioDevice 的全部公开实例方法。设备枚举与选择也在接口内，但生产侧只是转发 SDL；替身不承担设备表保真责任。」；`:19` `using AudDevPair = std::pair<uint64_t, std::string>;`；`:23-25` 纯虚 `getDeviceList()` / `getDeviceSpec()` / `selectDevice(uint64_t)`。
- 【事实】`open()`（`:106-124`）：已 open 返回 `-1`；`:114` **`m_deviceID = SDL_OpenAudioDevice(nullptr, 0, &m_sdlSpec, &obtained, 0);`**（首参 `nullptr`＝默认设备；`allowed_changes = 0`）；返回 0 时 `m_deviceID == 0` 视为失败返回 `-1`；成功后 `m_isOpen = true`。其余失败语义：`start()` 未 open 返回 `-1`、已 start 幂等返回 0（`:144-158`）；`write()` 未 open 返回 `-1`、否则返回 `SDL_QueueAudio` 结果（`:170-180`）；`close()`/`stop()` 无返回值语义（包装恒返回 0，`:313-333`）。**当前对外失败值只有 `-1`（无 `-2` 等分档）。**

### 1.2 枚举顺序的一手实测（【事实】）

- SDL 2.28.1 源码头（`sdk/3rdparty/SDL-release-2.28.1/include/SDL_version.h:60-62`）：`SDL_MAJOR_VERSION 2 / MINOR 28 / PATCHLEVEL 1`；仓库以 CMake `find_package(SDL2 REQUIRED)` 链接 `SDL2::SDL2`（`sdk/audio/device/CMakeLists.txt:5,11`），3rdparty 构建 `sdk/3rdparty/SDL-release-2.28.1`（`sdk/3rdparty/CMakeLists.txt:108-124`）。
- SDL 实现（`sdk/3rdparty/SDL-release-2.28.1/src/audio/SDL_audio.c`）：
  - `:1049-1055` `SDL_GetNumAudioDevices`：`if (!SDL_GetCurrentAudioDriver()) { return -1; }`
  - `:1072-1081` `SDL_GetAudioDeviceName`：未初始化返回 `NULL` 并置错
  - `:1101-1112` `SDL_GetAudioDeviceSpec`：未初始化返回错 `"Audio subsystem is not initialized"`
  - 头文件注释（`include/SDL_audio.h:424-425`、`:470-471`）：「only valid after successfully initializing the audio subsystem」。
- **运行日志**（本次运行 `build/sdk/test/UnitTests.exe -ts=AudioDevice -s`，`build/sdk/test/log/unittest_2476_20261217_010728_00000.log:1-6`）：
  ```
  [AudioDevice] SDL version: 2.28.1
  [AudioDevice] Audio device number: -1
  [AudioDevice] Audio Driver number: 5
  [AudioDevice] Driver ID: 0 … Driver name: wasapi
  [AudioDevice] Driver ID: 1 … Driver name: directsound
  [AudioDevice] Driver ID: 2 … Driver name: winmm
  ```
  （驱动枚举在未初始化时可用，共 5 个；输出设备枚举为 `-1`。）
- 【推断】在新进程里第一次构造 `AudioDevice` 时音频子系统尚未初始化 ⇒ `m_deviceNum = -1` ⇒ `:58` 循环一次不执行 ⇒ `m_devSpecList` 为空。之后 `SDL_Init` 才执行；析构又 `SDL_Quit()`。因此除「同一进程里已有一个存活的 AudioDevice」外，构造器里的**整段设备枚举实际不生效**；`getDeviceList()` 空桩返回空与现状无从区分。另：若初始化后 `SDL_GetAudioDeviceName` 返回 `NULL`，`:59` 用 `NULL` 构造 `std::string` 是 UB——当前顺序反而掩盖了它。【推断】

### 1.3 全仓调用者与测试依赖（逐条）

- 【事实】grep 全仓（排除 `sdk/3rdparty`）：`getDeviceList` / `selectDevice` 的调用点仅出现在：
  - `sdk/test/unit/test_audio_device.cpp`（断言行见下）；
  - `sdk/test/mocks/AudioDeviceDouble.hpp:41,45`（装饰器**直通内层**：`return m_inner->getDeviceList();` / `return m_inner->selectDevice(id);`，不模拟、不记录）；
  - `sdk/test/unit/test_scan_thread.cpp:197-212`（`class FakeAudioDevice : public IAudioDevice`，`getDeviceList()` 固定返回 `{}`、`selectDevice(uint64_t)` 返回 0，是局部测试假件）；
  - `sdk/audio/device/AudioDevice.cpp` 自身；`doc/class-uml.drawio` 等文档。
  - **生产代码**：`sdk/MusicPlayer.cpp:214-215` 只 `m_audioDev = std::make_shared<AudioDevice>(); m_audioDev->getDeviceSpec(m_devSpec);`（另有 `open/start/stop/close/write/getQueuedBytes/isOpen`），**从不调用** `getDeviceList` / `selectDevice`；`app/` 零命中。
- 【事实】`sdk/test/unit/test_audio_device.cpp`（属于 `UnitTests` 目标，`sdk/test/CMakeLists.txt:157`；`TEST_SUITE("AudioDevice")`）依赖桩返回值的断言逐条：

  | 行 | 用例 / 断言 | 与桩的关系 |
  |---|---|---|
  | `:18-23` | `Get device list`：`CHECK(devList.size() >= 0);` | **恒真（弱断言）**：`size()` 是 `size_t`，无符号 `>= 0` 永远成立；不能当「返回空 / 枚举正确」的证据 |
  | `:101-112` | `Select device`：`devList = getDeviceList(); if (!devList.empty()) { selectDevice(devList[0].first); CHECK(selectResult == 0); } else { CHECK(true); }` | 桩使 `devList` 为空 → 走 `:110 CHECK(true)`；本次实跑日志 `test_audio_device.cpp:110: SUCCESS: CHECK( true )` ⇒ 有效路径**从未执行** |
  | `:139-146` | `Get device list returns empty or valid`：`CHECK(devList1.size() == devList2.size());` | 任何确定性实现都过；不能证明非空/保真 |
  | `:148-154` | `Select invalid device`：`int result = device.selectDevice(99999); CHECK(result == 0);` | **依赖桩返回 0**，把「无效 id 成功」写成期望；本次实跑 `:153 SUCCESS`。若实现「无效 id 返回错误」此例必红，必须先改 |
  | `:25-33` | `Get device spec`：`REQUIRE(result == 0); CHECK(spec.sampleRate > 0); CHECK(spec.numChannel > 0);` | 依赖真实 `getAudioSpec`（非桩返回 0）；`spec` 为构造期默认值 |
  | `:156-177, :259-294` | 默认 spec（44100/2ch/S16）与位宽工具 | 与枚举无关；`AudioDevice.cpp:241-282` 的 `SDLAudioSpec2AudioSpec` |
  | `:35-99, :114-137, :179-256` | open/close/start/stop/write/queue 分支 | 不调枚举；大量 `if (open == 0) { CHECK(true) … } else { CHECK(openResult == -1); }`（`:40-46` 等）在本机 dummy 驱动下走的是 `open` 成功或失败任一分支 |
- 【事实】`sdk/test/unit/test_audio_device_lifecycle.cpp` **没有** `getDeviceList` / `selectDevice` 调用；其 `open` 失败只接受 `-1`（`:46` 等），`default construction initializes` 用 `getDeviceSpec` 判 44100/2ch/S16（`:25-36`）。
- 【事实】`sdk/test/TestAudioDevice.cpp`（旧手工示例）只在构造时 `m_dev.getDeviceSpec(m_devSpec);`（`:67`），不调枚举/选择。
- 【事实】CI 一律 `SDL_AUDIODRIVER: dummy`：`.github/workflows/sdk-windows.yml:72-73`（注释「无头 runner 没有音频设备，走 SDL 的 dummy 驱动（与 Linux 侧一致）」、「`SDL_AUDIODRIVER: dummy`」）、`sdk-coverage.yml:100`、`release-windows.yml:104`；`app/CMakeLists.txt:128` 的 ctest `ENVIRONMENT` 也带 `SDL_AUDIODRIVER=dummy`。`test_player_integration.cpp` 有 29 处 `skipCase("no usable audio device: play never reached Playing")` / `device queue never accumulated…`（如 `:578`、`:619`、`:1288`），即很多集成判据在无可用设备时直接跳过。

### 1.4 SDL2 能做什么（仓库所用 2.28.1 头/源原文）

- 【事实】`SDL_audio.h:465` `SDL_GetNumAudioDevices(int iscapture)`；`:492` `SDL_GetAudioDeviceName(int index, int iscapture)`；`:518-520` `SDL_GetAudioDeviceSpec(int index, int iscapture, SDL_AudioSpec *spec)`；`SDL_audio.h:569-572` 原文：「Passing in a `device` name of NULL requests the most reasonable default … The `device` name is a UTF-8 string reported by SDL_GetAudioDeviceName(), but some drivers allow arbitrary and driver-specific strings」（`:644` 重复 `\param device a UTF-8 string reported by SDL_GetAudioDeviceName() or …`）。
- 【事实】`SDL_OpenAudioDevice` 首参是**设备名字符串**，不是索引；`NULL` = 默认设备（与 `SDL_OpenAudio` 等价）。`SDL_GetAudioDeviceSpec` 越界返回 `SDL_InvalidParamError("index")`（`SDL_audio.c:1117-1126`）。
- 【推断】`selectDevice(uint64_t id)` 的 id 语义若实现，只能是「本进程枚举出的设备序号/内部 id」（与 `m_devSpecList.emplace(i, …)` 的 `i`、`AudDevPair.first` 对齐，`0..N-1`），`open()` 时把它换成 `SDL_GetAudioDeviceName(id, 0)` 的字符串传给 `SDL_OpenAudioDevice(name, 0, …)`；未选择时保持 `nullptr`＝默认设备。环境变化后索引会漂（SDL 官方也要求重调 `SDL_GetNumAudioDevices` 重探测），所以 id 不宜跨探测持久化。
- 【事实】`open()` 现状：「`m_deviceID = SDL_OpenAudioDevice(nullptr, 0, &m_sdlSpec, &obtained, 0);`（`:114`）」——**总是默认设备**，与 `selectDevice` 无任何联动（桩不存状态）。
- 【推断】错误语义现状只有 `-1`（`open` 重入/SDL 失败、`start` 未 open、`write` 未 open）；没有 `-2` 或错误码枚举。若实现 `selectDevice`，最省事是与惯例一致：`id` 不在当前设备表 → 返回 `-1`；但这会与 `test_audio_device.cpp:153` 现有 `CHECK(result == 0)` 冲突。

### 1.5 约束（文件:行 原句）

- `sdk/audio/AGENTS.md:38`：「不要把 SDL 设备选择/驱动枚举当成已完成能力；`AudioDevice::getDeviceList()` 和 `selectDevice()` 目前还是 TODO 桩实现。」
- `docs/adr/0011-device-double-and-injection-surface.md:21`：「设备枚举与选择**转发给真实设备、不模拟**——`MusicPlayer` 从不调用这两个方法，替身不承担枚举保真责任。」；`:55`：「设备枚举与选择在替身下转发真实设备，替身不模拟枚举；真实设备行为仍只由人工冒烟覆盖。」
- `doc/app-ui-spec.md:809`（§8.5 音量「不做」行）：「**不做**：多输出设备选择、系统音量、设备级音量（SDL2 无此能力，见 ADR 0013）、>100 放大。」——**产品面不要求多输出设备选择**，SDK 层即使实现也无 UI 入口。
- `sdk/audio/AGENTS.md`（CONVENTIONS 段）：「`device/` 走 SDL 全局初始化与回调模型；任何改动都要同时考虑 `open → start → stop → close` 状态转换」。
- 【推断】`doc/buffering-switching-spec.md` §7.2 / ADR 0011 把「设备枚举与选择」当转发面而非判据面；若实现，不改变 `IAudioDevice` 方法数（仍 11 个），不改 ABI / AppUiPorts / 判据。

### 1.6 三方案对比

| 方案 | 改动面（预估） | 风险 / 测试判据 | 结论 |
|---|---|---|---|
| **A. 完整实现** | `AudioDevice.cpp`：构造顺序改为先 `SDL_Init(SDL_INIT_AUDIO)`（检查返回值）再枚举；`getDeviceList` 从 `m_devSpecList` 产出 `AudDevPair{id,name}`；`selectDevice(id)` 校验表内成员并记录所选名字/索引；`open()` 用所选名字（未选传 `nullptr`）；无效 id 返回 `-1`（写入 `IAudioDevice.h` 注释）；`AudioDevice.h:42` 的 `m_deviceList` 删除或落实。`audio/AGENTS.md:38` 反模式改口。测试：`test_audio_device.cpp` 重写 4 处（`:18-23` 改非恒真断言、`:101-112`、`:139-146`、`:148-154` 的 `99999` 改期望 `-1`），可加选设备后 `open` 用例；`AudioDeviceDouble` 不用改。 | 真实设备行为 CI **不可判**（无头 runner 强制 dummy；`SDL_AUDIODRIVER=dummy` 下 `SDL_GetNumAudioDevices` 返回 0/1 不确定、是否有固定 name 未实测）；确定性可测的只有「无效 id 返回 -1」「设备表形如 unique id / 非空 name（空表时真空通过）」。需要人工真机冒烟（ADR 0011:55）。另有 `SDL_Quit()` 整退 SDL 的既有副作用。 | 仅在产品改 `app-ui-spec.md:809` 或确有多设备需求时值得做；否则是「有实装、无判据」 |
| **B. 部分实现**（例如只修初始化顺序 + 实现 `getDeviceList`，`selectDevice` 仍 no-op；或只做 `selectDevice` 校验） | `AudioDevice.cpp` 少量；测试同步 `:22` / `:110` / `:153` 的弱断言说明 | 仍无法在 CI 断言列表内容（dummy 下设备数不确定）；「部分」容易让调用者误以为选择已可用；`selectDevice` 仍返回 0 与「无效 id」语义相悖 | 不推荐：收益（真机日志里能看到设备名）有限 |
| **C. 显式不支持（不造桩）** | ① `AudioDevice.cpp:88-98`：把 `// TODO: implement` 换为显式口径（「不实现：产品不做多输出设备选择，见 app-ui-spec §8.5 / ADR 0011；getDeviceList 恒空、selectDevice 为 no-op」）；可选把 `selectDevice` 改为返回 `-1`（「不支持」）并同步 `:148-154` 期望；② `AudioDevice.h` 删未用 `m_deviceList`；③ `IAudioDevice.h:14-16` 与 `sdk/audio/AGENTS.md:38` 改写为「显式不支持（不是待办）」；④ `test_audio_device.cpp`：`:18-23` 删恒真检查或标 weak；`:139-146`/`:148-154` 改成贴合口径的断言（若仍返回 0，则 `:153` 改为文档化 no-op 或删该例）；⑤ `doc/app-ui-spec.md:809` 不动（已写明不做）。 | 零风险、零生产行为变化；所有硬不变量不动；测试可本地/CI 确定性通过。注意：如果仍保留 `selectDevice` 返回 0，要如实写成「no-op 恒 0」而不是「合法 id 成功」；若改成 `-1`，要写清「不支持 ≠ 无效参数」。 | **推荐**：成本最低、诚实；与「产品不做、ADR 不模拟、AGENTS 点名未完成」现状一致 |

- 【事实】无声卡 CI 的现状判据：`test_audio_device.cpp` 的枚举/选择断言**全部是弱断言或桩返回**（上表），`AudioDeviceDouble` 不模拟枚举（`AudioDeviceDouble.hpp:41,45`），`test_scan_thread.cpp:199,212` 的 Fake 也只是返回空/0；集成层靠 `skipCase` 跳过（29 处）。没有任何现有用例能在无真实声卡时验证「枚举非空 / 选择生效 / open 打开指定设备」。
- 【推断】若将来做 A，最现实的可测切分：把「id 合法性校验」与「表构造」抽成不依赖 SDL 的纯逻辑（但改名/加函数面应先过 ADR 评审），否则只能断言无效 id 的拒绝；真实设备枚举/打开继续按 ADR 0011:55 人工冒烟。不要用 `CHECK(devList.size() >= 0)` 或 `CHECK(true)` 冒充判据。

---

## 2. `ASFExtractor` 四处 TODO

### 2.1 四处标记的逐条事实

| 行 | 原文 | 事实 |
|---|---|---|
| `sdk/extractor/asf/ASFExtractor.cpp:187` | `// TODO: parse data object` | **过时**：`parseDataObject` 已实现（`:467-674`），就在下一行被调（`:190` `ret = parseDataObject(offset, m_dataObj);`）。注释与实现矛盾 |
| `sdk/extractor/asf/ASFExtractor.cpp:196-197` | `} else if (obj.id == guidSimpleIndex) { // TODO: parse simple index object }` | 分支体为空（无语句）；`offset = objectStart + obj.size`（`:202`）照常前进——即**静默跳过 Simple Index Object**，不解析、不校验、不报错（与 `:198-200` 的 `Unknown object, skip it` 仅差一条 LOGW） |
| `sdk/extractor/asf/ASFExtractor.cpp:676-681` | `// TODO: parse opaque data` | `parseOpaqueData` 定义后**全仓无任何调用点**：grep 只命中 `ASFExtractor.h:259`（声明）与本定义；函数体只 `LOGI("%s: exit", __func__); return OK;` |
| `sdk/extractor/asf/ASFExtractor.cpp:901-906` | `// TODO: parse index object` | `parseIndexObject` 同样**全仓零调用点**（仅 `ASFExtractor.h:263` 声明 + 本定义），函数体只 `LOGI` + `return OK` |

- 【事实】`ASFExtractor.h` 声明（`:258-263`）：`parseDataObject`、`parseOpaqueData`、`parsePayloadData`、`parseIndexObject` 均为 `private` 成员；相关结构体：`GUID`（`:17-27`）、`Object`（`:29-33`）、`FilePropertiesObject`（`:35-50`，含 `playDuration` 等）、`WAVEFormatEx`（`:52-60`）、`StreamPropertiesObject`（`:61-75`）、`HeaderObject`（`:77-83`）、`ErrorCorrectionData`（`:85-98`）、`PayloadParsingInfomation` + `PayloadInfoLengthType_*`（`:99-144`）、`SinglePayload` / `MultiplePayload` / `PayloadData`（`:145-165`）、`PaddingData` / `OpaqueData`（`:166-171`）、`DataPacket`（`:173-178`）、`DataObject`（`:180-184`，含 `std::vector<DataPacket> dataPacketVec`）。成员 `ASF::HeaderObject m_headerObj`、`ASF::DataObject m_dataObj`（`:270-271`）。
- 【事实】`parseDataObject` 实现行为（`:467-674`）：读 26 字节 data header（`:475-485`）；逐包解析 error correction / length flags / payload info（`:501-642`），对每包调 `parsePayloadData`（`:647`）；`parsePayloadData` 把匹配 `m_audioStreamNumber` 的负载拼进**局部** `std::vector<uint8_t> audioData`（`:830-835`、`:888-892`）；该 `audioData` 在 `parseDataObject` 末尾只用于 LOG（`:672-673`）后丢弃；只累加 `m_audioPacketCount`（`:651-655`）。返回 OK/NO_INIT。
- 【事实】四处都在**手写回退路径**：`ASFExtractor::init()`（`:127-210`）第一句是 `status_t demuxRet = initWithFFmpegDemux(); if (demuxRet == OK) return OK;`（`:129-132`）；只有 ffmpeg demux 失败才进入扫对象循环。`sdk/extractor/asf/AGENTS.md` 原句：「优先路径 `ASFExtractor::initWithFFmpegDemux()` … 回退路径 `ASFExtractor::init()` demux 失败后扫描 GUID/object header」；`ASFExtractor.h` 注释：「以下手写 object parser 只在 ffmpeg demux 失败时回退使用：解析 spec 并做快速终止判定，不再产出常驻 payload」。
- 【事实】`initWithFFmpegDemux()`（`:212-299`）：`ASFPacketReader scanner(...)` → `scanner.open()` → `streamInfo(info)` → 逐包扫描累加时长（`:255-263`）；`measuredMs > 0` 用包时间轴写 `m_audioSpec.durationMs`（`:272-273`），否则用 `declaredDurationUs()` 兜底（`:284-287`）；`m_audioSpec.durationMs` 只在该函数出现（grep：`:104` 初始化 0、`:273`、`:285`、`:287`）。【推断】手写回退路径不设 `durationMs`（`WAVEFormatEx2AudioSpec` `:104` 置 0、之后无赋值），`fpObj.playDuration` 只被读入并 dump（`:402,409`）未转成时长——回退路径的行为是「判可解析 + spec」，不承诺时长。
- 【事实】当前播放期 seek / 时长不依赖自仓索引解析：`ASFPacketReader::seekTo`（`ASFPacketReader.cpp:264-280`）先 `close(); open();`，`offset <= 0` 直接返回，否则 `avformat_seek_file(m_fmt, -1, INT64_MIN, offset, INT64_MAX, AVSEEK_FLAG_BYTE)` 后 `avformat_flush`；即**字节 seek 交给 ffmpeg demux**。`ASFExtractor::reader()` / `packetAt()` / `seekPacketByte()`（`:301-349`）只操作 `ASFPacketReader`。
- 【事实】`initWithFFmpegDemux` 末句 `normalizeAudioSpec(m_audioSpec)`（`:297`）与 AGENTS 注释一致；`formatTag2AudioCodecID`（`:78-94`）只映射 `0x161/0x162/0x163` → WMAV2/WMAPRO/WMALOSSLESS、`0x7A21/0x7A22` → GSM，其余 NONE。

### 2.2 测试、素材与覆盖率现状

- 【事实】ASF 相关用例（全部经正常 `music/` 素材 + `ExtractorFactory`，无一条显式断言手写回退的 `parseDataObject` / `parseOpaqueData` / `parseIndexObject`）：
  - `test_extractor.cpp:582-610`「asf exposes packet boundaries through the cursor without a resident table」（`萨克斯机.asf`，`packetCount()==kUnknownPacketCount`、`heldPayloadBytes()==0`、cursor 遍历包数 >1、总量 >0）；
  - `test_extractor.cpp:806-822`「ASF audio spec from checked-in media」、`:824-842`「WMA audio spec from checked-in media」；
  - `test_extractor.cpp:846-885`「real media extractors report a usable audio spec」（含 `.asf`/`.wma`，`CHECK(spec.sampleRate > 0)` 等弱形态断言）；
  - `test_extractor_isolated.cpp:165-190`「ASF extractor initialization and lifecycle」、`:230-250`「WMA extractor initialization and lifecycle」；
  - `test_bad_input.cpp:1172-1197`「asf object with zero size terminates instead of spinning」、`:1199-1224`「wma object with zero size terminates instead of spinning」（克隆真实文件、`zeroRange(data, 12, 128)`，断言 `cost < 5000`、`rejected(outcome)`、日志增量 < 1MB）；`:1887`「asf bad frame plays to the end and reports corruption」；`:2076`「asf duration follows the packet timeline instead of the declared field」（`patchAsfPlayDuration` 把 File Properties 的 `playDuration` ×2，对比 120s 量测区间）；
  - `test_media_coverage.cpp` 的 `MediaCoverage` 矩阵含 `萨克斯机.asf`、`十七岁-陶喆.96.wma` 两行（`:54-55` 附近）。
- 【事实】覆盖率快照（分支 `research/coverage-gate-facts`，run `49438634374` @ `c3603f7c3`，2026-12-15）：`sdk/extractor/asf/ASFExtractor.cpp` **22.3%**（129 / 579，未覆盖 450 行）；`ASFPacketReader.cpp` **75.5%**（120 / 159，未覆盖 39 行）；模块 `sdk/extractor/asf` 2 CU / 738 行 / 249 hit = **33.7%**；同一快照的 `coverage-target-and-regression-facts.md` 也记 `129/579 = 22.3%`、未覆盖 450 行。快照时点文件与当前 `master` 的关系：`git diff --stat c3603f7c3..HEAD` 对 `sdk/extractor/asf/**`、`sdk/extractor/mp3/**`、`sdk/extractor/wav/**`、`sdk/audio/device/**` **零改动**（sdk 侧只有 `sdk/extractor/HttpSource.cpp | 4 ++++`；其余是文档/脚本/`sdk/test/CMakeLists.txt`/`test_player_integration.cpp`/`test_resample_formats.cpp` 等）。
- 【推断】22.3% 构成：`initWithFFmpegDemux`、`ASFPacketReader` 及正常路径被覆盖；手写回退的 `parseHeaderObject` / `parseDataObject` / `parsePayloadData` 大体只在 `asf object with zero size` 之类坏输入才走到，`parseOpaqueData` / `parseIndexObject`（零调用）是 ~4-6 个可执行行 100% 常量未命中；`dump()` 系列与 `getGuid*` 的部分分支也未命中——与「450 行未覆盖」量级相符。本机无 `lcov`，未复测逐行命中。
- 【事实】旧文档/注释漂移：`sdk/extractor/asf/AGENTS.md` 的「数据包解析」表仍写 `parseDataObject(), parsePayloadData()`「只抽音频 stream payload，拼成 `m_metaBuf`」——现存代码无 `m_metaBuf`（`ASFExtractor.h` 无该成员，payload 是局部 vector 后丢弃），这句已与实际不符（顺带登记）。

### 2.3 方案与成本

| 方案 | 改动面 | 成本 / 收益 / 风险 |
|---|---|---|
| **清注释**（最小） | `ASFExtractor.cpp:187` 删掉或改成「data object 已在回退路径解析」；`:196-197` 注释改成「Simple Index Object 跳过：索引由 ffmpeg demux 负责」；`:678`、`:903` 同理或随空壳删除 | 零行为变化；差集仅在注释；解决「TODO 看起来还没做」的误导 |
| **删空壳** | 删 `parseOpaqueData`、`parseIndexObject` 的定义（`ASFExtractor.cpp:676-681`、`:901-906`）与 `ASFExtractor.h:259,263` 的声明；`DataPacket::opaqueData` / `OpaqueData` 结构可留可删（`ASFPacketReader` 不引用时一并清） | 零调用者（grep 全仓），删后不影响编译语义；覆盖率方向：删 0 命中行，行覆盖率分子不变、分母减小；无风险（需一次编译验证） |
| **真实现**（Simple Index / Index Object / Opaque） | 需要在回退路径解析 ASF Simple Index / Index Object 并接到 seek/时长；但 `ASFPacketReader::seekTo` 已用 `avformat_seek_file(..., AVSEEK_FLAG_BYTE)`、正常路径不读自仓索引，回退路径也不产出常驻 payload | **无可观测收益**：正常 `.asf/.wma` 播放/时长/seek 全走 ffmpeg demux + 包时间轴，改这些不会改变现有任何用例或用户可见行为；只增加未走代码与覆盖负担。不建议 |
| **显式登记** | 在 `sdk/extractor/asf/AGENTS.md` 记：手写回退只覆盖 Header/File Properties/Stream Properties/Data 的 spec 与终止判定；Simple Index、Opaque Data、Index Object **明确不解析**（由 ffmpeg demux 负责索引），并更正「拼成 `m_metaBuf`」的过时句子 | 纯文档；让下一轮审计不再把这三处当缺口。推荐与「清注释 + 删空壳」同批做 |

**推荐**：清 `:187` 过时 TODO + 删除 `parseOpaqueData` / `parseIndexObject` 空壳（含声明）+ `asf/AGENTS.md` 显式登记。总改动约 2 个文件、~25 行净删改；不新增格式、不碰不变量、不改变覆盖率门禁。

---

## 3. `MP3Extractor` seeker（XING / VBRI）

### 3.1 现状代码（`sdk/extractor/mp3/MP3Extractor.cpp`）

- 【事实】`:261-273`（构造器内，`Resync` 成功之后）：
  ```cpp
  // XINGSeeker *seeker = XINGSeeker::CreateFromSource(m_dataSource, mFirstFramePos);
  // if (seeker == NULL) {
  //     mSeeker = VBRISeeker::CreateFromSource(m_dataSource, post_id3_pos);
  // } else { … mMeta.setInt32(kKeyEncoderDelay, encd); … }
  void *mSeeker = NULL; // FIXME:
  ```
- 【事实】`:273` 的 `void *mSeeker = NULL;` 是**构造器局部变量**（不是成员：`MP3Extractor.h` 私有成员清单 `:21-40` 只有 `m_initCheck / m_dataSource / m_audioCodecID / m_metaBuf / m_validFormat / m_spec / m_firstFramePos / m_fixedHeader / m_dataSize / m_audioEnd / m_reader / m_nextPacketIndex / m_sequenceOffset`，无 `mSeeker`、无 `mMeta`）。
- 【事实】`:274-292`：`if (mSeeker != NULL) { …跳过 XING/VBRI 帧并再 Resync… }` ——局部恒 NULL ⇒ **永不执行**（但编译器仍编译该分支）。
- 【事实】`:324-344`：
  ```cpp
  int64_t durationUs;
  if (mSeeker == NULL /* || !mSeeker->getDuration(&durationUs) */) {
      off64_t fileSize;
      if (m_dataSource->getSize(&fileSize) == OK) {
          off64_t dataLength = fileSize - m_firstFramePos;
          if (dataLength > INT64_MAX / 8000LL) durationUs = INT64_MAX;
          else durationUs = 8000LL * dataLength / bitrate;
      } else durationUs = -1;
  }
  if (durationUs >= 0) { m_spec.durationMs = static_cast<uint64_t>(durationUs / 1000); … }
  ```
  即：**永远走 `fileSize − m_firstFramePos` ÷ 首帧 `bitrate` 的估算**；`bitrate` 来自 `:294-298` `GetMPEGAudioFrameSize(header, …, &bitrate)`（`mp3::parseFrameHeader`，`MP3FrameReader.cpp:25-…`，首帧头的码率索引）。
- 【事实】`m_validFormat`、`m_fixedHeader` 在 `MP3Extractor.cpp` 中只被初值化/赋值（`:237,240,259,291`），**无读取点**（grep）。
- 【事实】`:349-381`（iTunSMPB）：`ID3 id3(m_dataSource, true);` 读 ID3，若有 `COMM`/`COM` 且描述后缀 `iTunSMPB`，`sscanf` 出 `delay, padding` 后**只 `LOGI("delay: %d, padding: %d")`**，`mMeta.setInt32(kKeyEncoderDelay/Padding)` 两行被注释（`:371-372`）；全仓不存在 `kKeyEncoderDelay` / `kKeyEncoderPadding` / `getEncoderDelay`（grep `sdk` 排除 3rdparty：零命中），`AudioSpec` 也无 encoder delay 字段。
- 【事实】`MP3Extractor.cpp:383-400`：`m_audioCodecID = AUDIO_CODEC_ID_MP3;`；`m_dataSize = fileSize`；`m_audioEnd = m_dataSize`，若尾部 128 字节以 `"TAG"` 开头则 `m_audioEnd -= 128`（ID3v1 不进包序列）。**注意 `:329` 的估算用 `fileSize` 而非 `m_audioEnd`**（差 128 B 尾标与任何尾部标签，CBR 下 ~8 ms，可忽略但属于口径小瑕疵）。
- 【事实】全仓（含 `sdk/3rdparty`、旧文件）与 git 历史均**没有** `XINGSeeker` / `VBRISeeker` 定义：`grep -rn "XINGSeeker\|VBRISeeker"` 只命中 `MP3Extractor.cpp:261,263` 的注释；`git log --all --oneline -S "XINGSeeker" -- sdk` 与 `-S "VBRISeeker" -- sdk` **均无任何提交**（该名字只存在于注释里，来自早期外部实现移植的残影）。
- 【事实】`MP3FrameReader` 播放期按 offset 现场认帧（`MP3Extractor.cpp:402-434` packetAt/seekPacketByte；`MP3FrameReader.cpp`），seek 是字节偏移 + 帧重同步，**不需要** seeker 表。

### 3.2 当前估算的误差影响与素材/测试

- 【事实】探测（系统 `ffprobe`；非仓库构建的 4.4.4 二进制）：
  | 文件 | ffprobe 时长 / 平均码率 | 首部标签（Python 读前 16KB） |
  |---|---|---|
  | `music/小镇姑娘-陶喆.128.mp3`（4,735,938 B） | 295.666667 s / 128142 bps | `Info@4132`，`Xing@-1`，`VBRI@-1` |
  | `music/像我这样的人-毛不易.128.mp3` | 207.466667 s / 128048 bps | `Info@81`，`Xing@-1`，`VBRI@-1` |
  | `music/消愁-毛不易.320.mp3` | 261.346667 s / 320075 bps | `Info@81`，`Xing@-1`，`VBRI@-1` |
  ⇒ **三份素材都是 CBR（Xing 的 `Info` 帧，不是 `Xing`/`VBRI`）**。
- 【事实】`MediaCoverage` 实跑（`UnitTests.exe -ts=MediaCoverage -s`，2026-12-17，worktree 对应构建）矩阵行读数：
  - `像我这样的人-毛不易.128.mp3: declared 207542ms, measured 207542ms, tolerance 2075ms`
  - `消愁-毛不易.320.mp3: declared 261407ms, measured 261407ms, tolerance 2614ms`
  - 汇总 `test cases: 2 | 2 passed | 0 failed | 700 skipped` / `assertions: 109 | 109 passed`；比较值是 `RealMediaFixture::coverageToleranceMs`（`1%` 且 ≥150ms、上限 25%，`RealMediaFixture.hpp` 注释与 `test_media_coverage.cpp`）。`小镇姑娘-陶喆.128.mp3` 不在 `MediaCoverage` 矩阵（矩阵 `.mp3` 两行是上面两首），只在 `test_extractor.cpp:753-771` 的 spec 弱断言与 `TestSdkSuite` 冒烟里出现。
  - ⇒ 在现有 CBR 素材上 `declared == measured`（0ms 偏差），估算公式准确到毫秒；**VBR 误差在仓库里没有素材、没有用例可观测**。
- 【推断】若换成 VBR：按首帧（常为低码率帧或 Xing 帧）的 `bitrate` 线性外推整首 `fileSize`，高码率 VBR 文件会把时长显著高估（例如首帧 128 kbps、平均 256 kbps 时约 2×）；反过来低首帧/高均值也会偏差。另外**当前流水线不消费** encoder delay / padding（无字段、无 API），所以即使接回 XING/VBRI，可观测收益只剩「VBR 时长更准」，不存在 gapless 出口。

### 3.3 三方案对比

| 方案 | 改动面 | 成本 / 风险 / 收益 |
|---|---|---|
| **纯清理死变量与注释** | `MP3Extractor.cpp`：删 `:261-273` 整段注释 + 局部 `mSeeker`；删 `:274-292` 不可达 if 块；`:326` 改为无条件 `if (true)` 块体（去掉 `if (mSeeker == NULL /* || !mSeeker->getDuration */)`，保留估算）；可选把 `:329` 改用 `m_audioEnd`（会改数值——不要混在纯清理里；建议只登记、不动）；可选清 `MP3Extractor.cpp:371-372` 的已注释旧行或保留日志；删头文件未用 `m_validFormat` / `m_fixedHeader` 若编译器允许（属可选，单独最小 diff）。 | 行为逐位不变（`mSeeker` 恒 NULL、`if` 恒真）；约 −25 行；无测试改动（`test_extractor.cpp:753`、`isolated:77`、`MediaCoverage` 均不受影响）；0 风险。**推荐**：把 `// FIXME:` 这种「看起来还要做」的悬挂标记清掉，并在 `mp3/`（或 `sdk/extractor/AGENTS.md`）登记「时长按首帧码率估算，VBR 未覆盖」。 |
| **接回 XING/VBRI seeker** | 需从零写 `XINGSeeker` / `VBRISeeker`（Xing/Info 帧结构：`Xing` 头在首帧内、flags/ frames / bytes / TOC；VBRI 在首帧偏移 36 附近）+ 解析 `frames`/`bytes` 求时长，或逐帧扫描建表；另需保证 `init` 仍 O(1) 摘要（ADR 0003「只留 O(1) 摘要」——逐帧扫描会违反初始化成本口径，只能读头部 Xing/VBRI 帧）。测试：需新增 VBR MP3 素材（仓库 3 份都是 CBR；`music/` 新增会改动 `AppUiTests` 素材常量 27 等计数，且许可/体积；若合成则还需自行生成合法 VBR 流），并补时长精度判据；`MediaCoverage` 矩阵可加行但会改 24/18 计数与 `AppUiTests` 常量。 | 高成本、低收益：「播放 seek 用字节偏移 + 帧重同步、不看 seeker」；gapless 无消费面；VBR 素材缺位、CI 无法验证真实 VBR。不建议。 |
| **维持但登记** | 不动 `:261-273`，只在 `mp3/AGENTS.md` / 文档注明 VBR 局限；但 `void *mSeeker = NULL; // FIXME:` 与注释堆仍会反复被审计当待办 | 零代码风险但留噪声；不推荐单独采用，应与「纯清理」合并。 |

**推荐**：纯清理 + 登记 VBR 局限（不接 seeker）。

---

## 4. `WAVExtractor` 64-bit double

### 4.1 现状代码（`sdk/extractor/wav/WAVExtractor.cpp`）

- 【事实】格式常量（`:25-35`）：`WAVE_FORMAT_PCM = 0x0001`、`WAVE_FORMAT_IEEE_FLOAT = 0x0003`、`WAVE_FORMAT_ALAW = 0x0006`、`WAVE_FORMAT_MULAW = 0x0007`、`WAVE_FORMAT_MSGSM = 0x0031`、`WAVE_FORMAT_EXTENSIBLE = 0xFFFE`；`:38-39` `WAVEEXT_SUBFORMAT = "\x00\x00\x00\x00\x10\x00\x80\x00\x00\xAA\x00\x38\x9B\x71"`、`AMBISONIC_SUBFORMAT = "\x00\x00\x21\x07\xD3\x11\x86\x44\xC8\xC1\xCA\x00\x00\x00"`。
- 【事实】`fmt ` 解析（`:102-247`）：读 `m_waveFormat`，仅放行 PCM / IEEE_FLOAT / ALAW / MULAW / MSGSM / EXTENSIBLE（`:152-157`）；`bitsPerSample` 从 `formatSpec[14]` 读、`bytesPerSample = bitsPerSample >> 3`、`format = getAudioFormatByBitPreSample(bitsPerSample)`（`:189-191`）。
- 【事实】`:233-236`（非扩展 `WAVE_FORMAT_IEEE_FLOAT`）：
  ```cpp
  } else if (m_waveFormat == WAVE_FORMAT_IEEE_FLOAT) {
      if (m_audioSpec.bitsPerSample != 32) { // TODO we don't support double
          return ERROR_UNSUPPORTED;
      }
  }
  ```
  ⇒ 非扩展 32-bit float 放行；**`bitsPerSample == 64` 等一律 `ERROR_UNSUPPORTED`**（`fmt ` 分支返回错误 → `init` 返回，构造失败）。PCM 分支 `:228-232` 只允许 8/16/24/32。
- 【事实】`WAVE_FORMAT_EXTENSIBLE` 分支（`:195-227`）：校验 `validBitsPerSample` 必须等于 `bitsPerSample`（`:196-205`）、`channelMask`（`:207-220`）、`m_waveFormat = U16_LE_AT(&formatSpec[24])`（`:222`，GUID 的 Data1 低 16 位）、`memcmp(&formatSpec[26], WAVEEXT_SUBFORMAT, 14)` 或 `AMBISONIC_SUBFORMAT`（`:223-226`）。**该分支不校验位深**（`bitsPerSample` 任意 8 的倍数可通过），且只比对 GUID 的第 2..15 字节（`&formatSpec[26]` 起 14 字节）——`KSDATAFORMAT_SUBTYPE_PCM`（Data1=`01 00 00 00`）与 `KSDATAFORMAT_SUBTYPE_IEEE_FLOAT`（Data1=`03 00 00 00`）这两个 GUID 从第 2 字节起完全相同（`00 00 00 00 10 00 80 00 00 AA 00 38 9B 71`）。【推断】因此**扩展型 64-bit float WAV 现状不会被 `:233-236` 拒绝**（它只在非扩展分支），会带着 `bitsPerSample=64` 继续走到 `data` 块并放行——`extensible` 口径与 `IEEE_FLOAT` 口径不一致。此条是静态阅读推断，未经实跑。
- 【事实】`data` 块（`:250-303`）：`m_audioCodecID = AUDIO_CODEC_ID_NONE`（`:298`）；durationMs 用声明 `chunkSize` 计算（`:281-289`，含 `bytesPerSample` 乘数，64-bit 时 `bytesPerSample = 64>>3 = 8`，公式无需改）；`m_audioSpec.samples = m_dataSize / (numChannel * bytesPerSample)`；`normalizeAudioSpec(m_audioSpec)`（`:301`）；`m_dataSize == 0` 时 `NO_INIT`（`:292-296`）。
- 【事实】`PcmPacketReader`（`sdk/extractor/PcmPacketReader.hpp`）按 `frameBytes = channels × bytesPerSample` 对齐切 64KB 包（`WAVExtractor.cpp:62-70`、`PcmPacketReader.hpp`），与 `bytesPerSample=8` 兼容；WAV 小端无需 `AudioBuffer2HostEndian`。

### 4.2 解码链 / 重采样 / 增益对 64-bit float 的支持现状

- 【事实】`AudioFormat` 枚举（`sdk/audio/common/AudioCommon.hpp:5-23`）已含 `AudioFormatDBL64`、`AudioFormatDBL64BE`；`getAudioFormatByBitPreSample(64)` 返回 `AudioFormatDBL64`（`:25-41`，`:36-38`）；`getBytePreSampleByAudioFormat(DBL64/DBL64BE) = 8`（`:44-69`，`:64-66`）。
- 【事实】`AudioDecode`：`getAudioFormat(AVSampleFormat)` 把 `AV_SAMPLE_FMT_DBL` / `AV_SAMPLE_FMT_DBLP` 映射为 `AudioFormatDBL64`（`sdk/audio/decode/AudioDecode.cpp:239-243`）。
- 【事实】`AudioResample`：`AudioSpec2AudioResampleSpec` 把 `AudioFormatDBL64 / DBL64BE` 映射到 `AV_SAMPLE_FMT_DBL`（`sdk/audio/resample/AudioResample.cpp:286-292`；`:290-291` 为 DBL64/DBL64BE），swr 本身支持 DBL；`resample()` 对非 S24 的打包宽度直接用 `m_inPackedBytes`（`:264-283`、`:300-310`），64-bit 不需要 `widenPackedInputToSwr` 那条 3→4 字节特例。
- 【事实】已有重采样测试：`sdk/test/unit/test_resample_formats.cpp:217-237`「resample DBL64 to DBL64」——`REQUIRE(resample.initCheck() == sdk_utils::OK)`、`CHECK(result == sdk_utils::OK)`、`CHECK(outLen > 0)`。**没有** DBL64→S16 或 S16→DBL64 的用例（测试列表 `:140`-`:260` 为 FLT32→FLT32、DBL64→DBL64、S32→S16 等）。
- 【事实】`AudioSpec` 的结构（`AudioCommon.hpp`）：`sampleRate / format / numChannel / bitsPerSample / bytesPerSample / samples / durationMs`，容量足够的 64-bit 值（`bitsPerSample` int）。
- 【事实】软件增益 `PcmGain.hpp:52-96`：`applyGainRamp` 的 `switch` 只处理 `S16/S32/S8/U8/FLT32`；`default` 分支返回 `false` 且不改字节（`:93-96`），注释写明「double 与大小端变体都不在增益路径上：直通不改，由调用方记一次 Warning」。但 `doc/format-support.md:55` 记：设备规格固定 `AUDIO_S16SYS`，增益作用于**设备格式**的 ring 输出（`MusicPlayer.cpp:912` 传 `m_devSpec.format`），所以源为 DBL64 的设备输出仍经重采样成 S16 后再进增益——**只要重采样把 DBL64 换成设备 S16，增益不直接见 double**（【推断】基于 `format-support.md:55` 与该 switch）。
- 【事实】播放期对 WAV 的链路：`AudioStreamDecoder.cpp:18-21` `shouldTrustExtractorPcmFormat(codecId)` 对 `AUDIO_CODEC_ID_NONE`（WAV/AIFF）返回 true ⇒ 不把 `m_srcSpec.format` 清成 Unknown（`:158-164`）；WAV 因 `codecId == NONE && packetCount() != 0` 走 raw 逐包分支（`:740` 起），每包直接 `writeDecodedBytes(packet)`；`writeDecodedBytes` 在 `m_srcSpec != m_devSpec` 时经 `m_lazyResample` 重采样（`:870-930` 首帧回填 + `:1005` `resamplePtr->resample(...)`）。【推断】若 WAV 源被标为 `DBL64 / bytesPerSample 8`，首帧回填/`m_bytesPerMs = sr × ch × 8 / 1000`、包切帧与重采样（DBL→S16）路径装配完整，具备可行性；但**未实测**，且 `AudioResample` 只被同格式 DBL64→DBL64 的测试打到过。

### 4.3 素材 / 测试现状

- 【事实】`music/` 27 个文件里无 IEEE_FLOAT / 64-bit WAV：素材是 `music.wav`、`ring.wav`、`music-s24.wav`（24-bit PCM）等；`sdk/test/fixtures/SyntheticWav.hpp` 的 `makeWavBytes(...)` 只写 `WAVE_FORMAT_PCM`（`:41 putU16(20, 1); // WAVE_FORMAT_PCM`），支持 16/24-bit 样本写回（`bitsPerSample == 24` 分支 `:59-66`），不生成 float/double。
- 【事实】全测试 grep `IEEE|WAVE_FORMAT_IEEE|0x0003|double|DBL64`：`test_*.cpp` 中仅 `test_resample_formats.cpp` 的 DBL64→DBL64 和 `test_audio_common` 的格式工具断言；**没有** WAV float/double 提取、拒绝、播放用例；`test_bad_input.cpp` 也无 64-bit WAV 坏输入例。
- 【事实】`doc/format-support.md:48-56`「位深」一节只写 24-bit 承载约定（3 字节紧凑打包、重采样左移 8 位扩宽等），全文无 64-bit float 的登记（grep `double|64-bit|DBL64` 在 `doc/format-support.md`、`doc/bad-input-spec.md` 零命中）。`doc/format-support.md:21` 的 `.wav` 行写「项目自实现，PCM 直通」。

### 4.4 两方案取舍

| 方案 | 改动面 | 成本 / 风险 / 收益 |
|---|---|---|
| **明确拒绝并删 TODO** | `WAVExtractor.cpp:233-236`：把 `// TODO we don't support double` 改成显式口径（例如「IEEE float 仅支持 32-bit；64-bit（double）按不支持拒绝」）并把 `bitsPerSample != 32` 写成 `bitsPerSample != 32 /* 32-bit float only；64-bit double not supported */`；若要口径一致，在 `WAVE_FORMAT_EXTENSIBLE` 分支补同式位深校验（按 subformat 是 IEEE float 时只许 32-bit——需先把 `:223-226` 的 14 字节比较改成能区分 PCM / IEEE float 的完整 GUID 16 字节比较，否则无法判 subformat）；`doc/format-support.md` 加一句「`.wav` 的 IEEE float 仅 32-bit，64-bit double 明确拒绝」；`test_extractor_isolated.cpp` 可加 1 条合成 64-bit float WAV 被拒的用例（用 `TempFileSet` 合成字节，不进 `music/`，或不加）。 | 最低风险；显式拒绝 = 现在非扩展 float64 的实际行为，测试只锁现状；若同时补 extensible 口径检查则【推断】会把现在可能被误放行的扩展型 float64 改为拒绝——可能改变行为，需用合成文件实测确认当前是否真的会被接受（建议实现票先做这条复现）。不新增格式/不改变注册表、矩阵、`AppUiTests` 计数。 |
| **补支持** | ① `WAVExtractor.cpp:234` 改为允许 32 或 64（`bitsPerSample != 32 && bitsPerSample != 64` 才拒），32-bit float 现状保留；② 校验 `data` 时长/样本公式（无需改，`bytesPerSample=8` 自然成立）；③ 测试：`SyntheticWav.hpp` 加 float64 生成器或新 fixture，`test_extractor_isolated.cpp` 加「64-bit float WAV 提取出 DBL64 / bits=64 / bytes=8 / duration」；`test_stream_decoder.cpp` 仿 `24-bit source is resampled to the device format instead of failing at start`（`:359`）加一条「64-bit float 源经重采样到设备 S16 并产出字节」；④ `doc/format-support.md` 位深一节加 float64 行；⑤ 可选：`PcmGain` 的 default 已按「直通不改」处理，无需动。 | 改动本身很小（~1 条件 + 1-2 测试 + 文档）；但：无真实素材（只能合成）、DBL64→S16 的重采样转换未有任何现存用例（swr 支持但本项目未打过），需要新判据实测；且 `PcmGain` 明确把 double 归为「不在增益路径」——需确认产品是否愿意把「能播」建立在「增益不作用」之上（按 `format-support.md:55` 设备输出 S16 后增益作用于设备格式，理论不影响）。属扩能力，不是 TODO 清理必需。 |

**推荐**：明确拒绝并删 TODO（含把扩展分支口径一并写清，先在实现票里实测扩展型 float64 是否真被接受）；若地图想要「补支持」收益，则把它作为独立小执行票（改动小但必须带 DBL64→S16 重采样与 `start()` 判据，不能只改一行条件就宣称支持）。

---

## 5. `.wsig`

### 5.1 文档与判据现状

- 【事实】`doc/format-support.md:160`（「不支持（明确摘除，别再注册回去）」表）：`| `.au` / `.nsp` / `.w64` / `.wsig` | 从未注册 | 素材或许可解，但补支持属于「扩格式面」，不在正确性基线范围内 |`
  - `:162` 有 2026-12-12 更正条：「上面那一行如今只剩 `.wsig` 有效——`.au` / `.nsp` / `.w64` 在当天已注册并移入上方的「受支持」表（素材本就随仓库下发，这正是原文「素材或许可解」的由来；`.wsig` 则由 `test_extractor_isolated.cpp` 的确定性拒绝用例锁住）。…原文保留不回改，判定按本条；下一轮审计看到这一行请按「只剩 `.wsig`」读。」
  - `:164` 另有 2026-12-13 更正条（只谈 `.amr` / `.opus` 两行作废）。⇒ 该表实际只有 `:160` 的 `.wsig` 一项仍然有效，但文字仍与 `.au/.nsp/.w64` 写在同一行。
- 【事实】`doc/app-ui-spec.md:1484`：「可入列数量：`music/` 现有 **27** 个文件，其中 **26** 个在 `defaultExtractorMap` 内，唯一例外仍是 `.wsig`（由 `test_extractor_isolated.cpp` 的确定性拒绝用例锁住）。原文与上条一律保留不改。」；`:1482` 记载 `#527` 后只剩 `.wsig` 未注册；`:1893`（执行注释）记 `.wsig` 补确定性拒绝用例。
- 【事实】`sdk/extractor/ExtractorHelper.hpp:33-61` 的 `defaultExtractorMap` 18 项（`.wav/.aac/.mp3/.flac/.m4a/.ogg/.aiff/.aif/.asf/.ape/.mkv/.wma/.mka/.au/.w64/.nsp/.amr/.opus`），**无 `.wsig`**；`ExtractorFactory.cpp` 的 `REGISTER_EXTRACTOR*` 段（`:310-347`）逐项为 `.wav/.aac/.mp3/.flac/.m4a/.ogg/.aiff/.aif/.asf/.ape/.mkv/.wma/.mka/.au/.w64/.nsp/.amr/.opus/.m3u8`，**无 `.wsig`**。`ExtractorHelper.hpp:13-30` 的 `standardExtractors` 枚举也无 `.wsig`。
- 【事实】`scripts/audit_invariants.py`（只读运行）输出：「`工厂注册表扩展名: 19`」「`defaultExtractorMap 扩展名: 18`」「`覆盖度矩阵: 24 行 / 18 扩展名`」「`只进注册表、不进扫描白名单: ['.m3u8']`」「`每个受支持扩展名都有覆盖度素材: 18`」。
- 【事实】`test_extractor_isolated.cpp:515-540` 原文摘要：注释写明 `#519 / #523：`.wsig` 明确不扩支持——ffmpeg 4.4.4 无 `wsig` demuxer（探针报 `Invalid data`）`；`命门在「内容像 RIFF 也不放行」… 把 `.wsig` 注册进工厂注册表或 `defaultExtractorMap` 任一处，本条立刻红`；`TEST_CASE("wsig stays unsupported even with sniffing enabled")`：`if (!fixture.exists("music-wwsig.wsig")) { skipCase("real-media: music-wwsig.wsig 未随仓库下发"); return; }`；`CHECK_FALSE(ExtractorFactory::isSupportedExtension(".wsig")); CHECK_FALSE(ExtractorFactory::isSupportedExtension("WSIG"));`；`fixture.create("music-wwsig.wsig", ".wsig", source)`（`RealMediaFixture::create` 内部传 `enableSniff=true`，`RealMediaFixture.hpp:68-73`）；`REQUIRE(source != nullptr); REQUIRE(source->initCheck() == sdk_utils::OK); CHECK(extractor == nullptr);`。
- 【事实】fixture 素材：`music/music-wwsig.wsig` 已被 git 跟踪（`git ls-files music | wc -l` = **27**，`git ls-files music | grep wsig` 命中该文件），文件大小 **796024 B**，头 4 字节 `RIFF`、偏移 8 起 `WSIGsdsc`（Python 读数）；`music/README.txt`/打包策略（`doc/distribution-spec.md:140` 说打包产物里由 `music/README.txt` 占位）不影响仓库检出（CI checkout 有该文件）。
- 【事实】运行实测（`UnitTests.exe -tc="*wsig*" -s`）：`test cases: 1 | 1 passed | 0 failed | 701 skipped`、`assertions: 5 | 5 passed | 0 failed`；日志有 `[ExtractorFactory] createExtractor sniff failed: .wsig`、`[FileSource] file size: 796024`（所以**未跳过**，fixture 存在且实跑了 5 条断言）。

### 5.2 ffmpeg 4.4.4 无 `wsig` demuxer 的证据（分层）

- 【事实】仓库源码：`grep -rn -i "wsig" sdk/3rdparty/ffmpeg-4.4.4/libavformat sdk/3rdparty/ffmpeg-4.4.4/configure sdk/3rdparty/ffmpeg-4.4.4/libavcodec` **零命中**；`ls sdk/3rdparty/ffmpeg-4.4.4/libavformat/*wsig*` 不存在；同目录 `allformats.c:303` 有 `ff_nsp_demuxer`、`:81` `ff_au_demuxer`、`:469` `ff_w64_demuxer`、`:53` `ff_amr_demuxer` 等，但无 `wsig`。
- 【事实】Issue [#519 评论](https://github.com/wt159/SoundBridge/issues/519) 原始裁决：「`.wsig` | **拒绝** | 无 demuxer；素材是 RIFF 外壳 + `WSIG` 型别，probe 报 `Invalid data found`」；同一评论：「ffmpeg 无 wsig demuxer（按 `wsig` 与 `wav*` 双向检索均无）。素材 `music-wwsig.wsig` 是 `RIFF` + `WSIG` 型别，probe 报 `Invalid data found when processing input`。」并更正旧记载「`sdk/test/**` 对 `wsig` 零引用」，要求执行票补确定性用例。
- 【事实】Issue [#523 评论](https://github.com/wt159/SoundBridge/issues/523) 落地记录：PR `#524` → master `e8d46a7e7`；「`.wsig` 用例：`createExtractor` 即便开 sniff 也返回空 + `isSupportedExtension` 两种写法为假」；变异「把 `.wsig` 注册进工厂 ⇒ 用例红 2 条（`isSupportedExtension(".wsig")` / `("WSIG")`），而 `createExtractor == nullptr` 那条仍绿」，并记「不新增 `ErrorCode`、不加 UI 分支」。
- 【事实】本机用系统 `ffprobe`（版本高于 4.4.4，非仓库构建）对 `music/music-wwsig.wsig` 实测：`Invalid data found when processing input`。未运行 ffmpeg 4.4.4 二进制（只有源码与构建摘要，证据以源码检索 + #519 探针原文为准）。

### 5.3 方案与成本

- 【事实/推断】**建议维持拒绝**：无 ffmpeg demuxer、无自研解码路径，且 #519 裁决明确「拒绝项的价值在文档 + 确定性用例，不扩错误/UI 面」。当前代码面（工厂 + map + 枚举）零 `.wsig`，测试 5 断言实跑通过，`MediaCoverage` 与 `AppUiTests`（27 文件 / 19 注册表）均按「26 入列 + 1 例外」一致。
- 可选的**显式口径整理**（不改行为）：
  - `doc/format-support.md:160`：把行拆成 `.wsig` 单行（如「`.wsig`｜从未注册｜ffmpeg 4.4.4 无 wsig demuxer（`#519` 裁定拒绝）；确定性拒绝用例见 `sdk/test/unit/test_extractor_isolated.cpp:515-540`；不新增 ErrorCode / UI 分支（§10 界外）」），或至少保留 `:162` 更正注（现有文字已说「按只剩 `.wsig` 读」，但表格原文仍含 `.au/.nsp/.w64`，新读者先读到的是旧行）。改表不改受支持清单，不影响一致性用例（`supported extensions match the registry` 只对 `defaultExtractorMap` 与注册表）。
  - `test_extractor_isolated.cpp:515-540` 的注释已明确，无需改；若要补强可把 `skipCase` 缺失路径记入已知弱面（但不属必做）。
  - 不要改 `doc/app-ui-spec.md:1484` 等历史注记（已与现状一致且明文「原文保留不改」）。
- 成本：零代码改动；若做文档整理只有 1 处表格行（+ 可选 1 行注），不触碰任何硬不变量或注册面数字。

---

## 6. 改动面清单与硬不变量核对

### 6.1 当前真源（本次只读实测）

- `python scripts/audit_invariants.py`（`master @ 5e5b881a`）输出（摘录）：
  - `§9.7.2 判据 id 唯一: 115`；`最新计数陈述（真源）: 115 = 102/10/3`；`计数陈述出处: doc/app-ui-spec.md:1896`；`表展开实测: 115 = 102/10/3`
  - `锚点 kAnchors …: 39`；`命令口 PlayerCommandPort …: 22`；`SOUNDBRIDGE_ABI_VERSION: 2`；`AppUiPorts 字段: 4`
  - `工厂注册表扩展名: 19`；`defaultExtractorMap 扩展名: 18`；`覆盖度矩阵: 24 行 / 18 扩展名`；`扫描白名单 ⊆ 工厂注册表: 是`；`只进注册表、不进扫描白名单: ['.m3u8']`；`覆盖率门禁两源一致: 33%`；其余各项全部 `[ok]`、末行「全部一致」。
- `(cd build && ctest -N)`：`Total Tests: 15`（`Test #15: sdk_app_ui_tests` 在列）。
- `doc/bad-input-spec.md:717`（原句）：「实跑变为 **55 用例 / 400 断言**（203+36+57+104，2026-12-13 复测）」；`doc/bad-input-spec.md:110` 的 55/396 为旧时点值。
- `app/tests/AppUiTests.cpp:986` `QCOMPARE(mediaFiles.size(), 27);`；`:989-997` 注册表常量「锁定为 19（2026-12-13 #527 起；此前 17…）」`QCOMPARE(static_cast<int>(registered.size()), 19);`。
- `git ls-files music | wc -l` = 27。

### 6.2 各方案触及文件（不含「不改」项）

| 方案 | 源码 | 测试 | 文档 | 是否触及硬不变量 / 注册面 |
|---|---|---|---|---|
| 1-C AudioDevice 显式不支持（推荐） | `sdk/audio/device/AudioDevice.cpp`（注释 / 可选 return -1）、`AudioDevice.h`（删未用 `m_deviceList`）、`IAudioDevice.h`（注释） | `sdk/test/unit/test_audio_device.cpp`（`:18-23` / `:139-146` / `:148-154` / 可选 `:101-112`） | `sdk/audio/AGENTS.md:38`（改写反模式句） | 均不变：不新增 ctest 目标（仍 15，测试仍在 `UnitTests` 既有源列表 `sdk/test/CMakeLists.txt:157`）；判据 115 / 锚点 39 / 命令口 22 / ABI 2 / AppUiPorts 4 / BadInput 55/400 / 扩展名 19 / map 18 / `AppUiTests` 27,19 全不动 |
| 1-A AudioDevice 完整实现 | `AudioDevice.cpp`（构造顺序、枚举、选择、open）、`AudioDevice.h`、`IAudioDevice.h`（无效 id 语义注释） | `test_audio_device.cpp`（重写 4 例 + 新例）；可能 `test_audio_device_lifecycle.cpp`（如改 `selectDevice` 返回语义） | `sdk/audio/AGENTS.md:38`；ADR 0011 的「现状」可加注（不新增 ADR 必须；`doc/app-ui-spec.md:809` 若产品放开则需另票） | 同上全不变；不新增 ctest；不新增锚点/判据（测试不属于 app-ui 判据计数体系）；ABI 不变 |
| 2-ASF 清注释 + 删空壳 + 登记 | `sdk/extractor/asf/ASFExtractor.cpp`（`:187` 注释、`:196-197` 注释、删 `:676-681`、`:901-906`）、`ASFExtractor.h`（删 `:259,263` 声明；`OpaqueData` 可选） | 无（可选加 1 条合成拒绝，不必须；不加则测试文件零改动） | `sdk/extractor/asf/AGENTS.md`（登记未解析对象 + 更正 `m_metaBuf` 句） | 全不变；不新增 ctest；覆盖度矩阵 24/18 不变 |
| 2-ASF 真实现 | `ASFExtractor.cpp/.h`（+若干结构） | 可能需要新素材/新用例 | `asf/AGENTS.md`、`doc/format-support.md` 若改 | 若往 `music/` 加素材或加格式会触及 27/19/24/18 等；不建议 |
| 3-MP3 纯清理 + 登记 | `sdk/extractor/mp3/MP3Extractor.cpp`（`:261-292`、`:326` 条件；可选清头文件未用 `m_validFormat`/`m_fixedHeader` 于 `MP3Extractor.h:28,31`） | 无 | `sdk/extractor/mp3/` 无 AGENTS.md，可登记到 `sdk/extractor/AGENTS.md` 或新增说明（按现有目录惯例：`asf/`、`mkv/` 等有子 AGENTS；若无则文档说明即可） | 全不变；无素材/格式变化 |
| 3-MP3 接回 seeker | `MP3Extractor.cpp`（+新类文件）、`MP3Extractor.h`、可能 CMake 源列表（`sdk/test/CMakeLists.txt` / extractor CMake） | 新 VBR 用例 + 新素材（`music/` 加文件 ⇒ `AppUiTests:986` 的 27 需递增，`MediaCoverage` 若加行 ⇒ 24/18 计数与文档同步） | `doc/format-support.md` 覆盖度基线、`app-ui-spec.md:1896` 邻域注记等 | **会**触及 27 / 矩阵行数；若加 ctest 目标还会动 15；不建议 |
| 4-WAV 明确拒绝 + 删 TODO | `sdk/extractor/wav/WAVExtractor.cpp`（`:233-236` 注释；可选 `:223-226` 扩展分支口径校验） | 可选 `test_extractor_isolated.cpp` 加合成 64-bit float 拒绝例（用 `TempFileSet`，不进 `music/`） | `doc/format-support.md` 位深/受支持行补一句「IEEE float 仅 32-bit；64-bit double 拒绝」 | 全不变（只要不加 `music/` 素材、不改扩展名清单） |
| 4-WAV 补支持 | `WAVExtractor.cpp:234` 条件改 32/64；`SyntheticWav.hpp` 或新 fixture 生成 float64；`AudioResample` 无需改（已映射 DBL） | `test_extractor_isolated.cpp` 新例；`test_stream_decoder.cpp` 新例（仿 `:359` 的 24-bit 例）；`test_resample_formats.cpp` 可用例扩 DBL→S16（现有 `:217` 只测 DBL→DBL） | `doc/format-support.md` 位深一节 + `.wav` 行备注 | 全不变（合成素材入测试不入 `music/`；不新增 ctest 目标；不改注册表） |
| 5-wsig 维持 + 文档整理（推荐） | 无 | 无（现有 `test_extractor_isolated.cpp:515-540` 已锁；实跑 5 断言过） | `doc/format-support.md:160` 拆行/措辞（不改 `:162` 更正注的既有事实；不新增/删除支持扩展名） | 全不变（清单/注册表/矩阵/AppUiTests 常量均不动；audit script 仍全 ok） |
| 5-wsig 任何「注册/加 ErrorCode」 | 需改 `ExtractorFactory.cpp`、`ExtractorHelper.hpp` 等 | 现有 `.wsig` 例必红（#523 变异已证） | 多处 | **会**触及注册面（19/18）与判据/文案；与 #519/#523 裁决冲突，不可做 |

### 6.3 弱断言与「不能当证据」的清单（如实登记）

- `sdk/test/unit/test_audio_device.cpp:22`：`CHECK(devList.size() >= 0);` —— 无符号 `size_t`，**恒真**；不是「设备列表非空」或「枚举正确」的证据。
- `test_audio_device.cpp:101-112` 的 `else { CHECK(true); }`（`:110`）与 `:139-146`（两次空列表大小相等，任何确定性桩都过）：在空表下**零分辨力**；本次实跑 `:110` 打印 `SUCCESS: CHECK( true )`。
- `test_audio_device.cpp:153`：`CHECK(result == 0)` 是**钉住桩返回值**，而不是对「无效 id」语义的规格；改动选择语义时它会是假红源。
- `test_audio_device_lifecycle.cpp` 有显式 `// weak:` 标注的用例（如 `close without open`、`stop without start`）；以及 `test_audio_device.cpp` 多处 `CHECK(true)` / `if (open == 0) … else CHECK(openResult == -1)` 在无设备环境走不到成功侧。
- `test_extractor.cpp` 的 ASF/WMA/MP3 `audio spec from checked-in media` 只断言 `sampleRate > 0` / `numChannel > 0` / `durationMs > 0`，对 mock 常量级别不敏感；真正有分辨力的是 `test_bad_input.cpp` 的零对象终止 / 包时间轴时长 / 坏帧用例与 `MediaCoverage` 的双向容差（declared vs measured）。
- `test_extractor_isolated.cpp:515-540` 的 `.wsig` 拒绝例：有真实素材且 `createExtractor == nullptr` 可红（#523 变异记录：注册进工厂 → `isSupportedExtension` 两断言红）；唯一弱点是 `fixture.exists` 缺失时 `skipCase` 跳过——但 `music/` 素材已 tracked 在仓，本次实跑确认未跳过。
- 不能把 `MediaCoverage` 的 `declared == measured` 当作「代码覆盖率」证据：它是时长正确性实跑；覆盖率数字只有 CI coverage run 的逐文件统计（ASFExtractor.cpp 22.3%，129/579）。

---

## 7. 复现命令与证据索引（只读）

| # | 命令 / 位置 | 关键输出（本次） |
|---|---|---|
| C1 | `git branch --show-current`；`git status --short`；`git log -1 --format='%H %ci'` | `master`；空；`5e5b881a104acbd97b8dc7ed32f21760d43d9923 2026-12-17 00:30:04 +0800` |
| C2 | `grep -rn "TODO\|FIXME" sdk --include=*.cpp --include=*.h --include=*.hpp \| grep -v 3rdparty` | 仅 8 处（AudioDevice.cpp×2、ASFExtractor.cpp×4、MP3Extractor.cpp:273、WAVExtractor.cpp:234；`sdk/test/thirdparty/doctest` 之外无其他） |
| C3 | `python scripts/audit_invariants.py` | 判据 115=102/10/3、锚点 39、命令口 22、ABI 2、AppUiPorts 4、注册表 19、map 18、矩阵 24/18、门禁两源一致 33%；「全部一致」 |
| C4 | `(cd build && ctest -N)` | `Total Tests: 15`（含 `sdk_app_ui_tests`） |
| C5 | `SDL_AUDIODRIVER=dummy PATH=…/dist/windows_x86_64_gcc_debug/bin:$PATH build/sdk/test/UnitTests.exe -ts=MediaCoverage -s` | 2 cases / 109 assertions 全过；`萨克斯机.asf: declared 34874ms, measured 34737ms, tolerance 348ms`；`十七岁-陶喆.96.wma: declared 259164ms, measured 261642ms, tolerance 2591ms`；`像我这样的人-毛不易.128.mp3: declared 207542ms, measured 207542ms`；`消愁-毛不易.320.mp3: declared 261407ms, measured 261407ms`（完整 24 行见日志） |
| C6 | 同上 `-ts=AudioDevice -s` | `test cases: 22 \| 22 passed` / `assertions: 32 \| 32 passed`；含 `test_audio_device.cpp:110 SUCCESS: CHECK( true )`、`:153 SUCCESS: CHECK( result == 0 )`、`:22 SUCCESS: CHECK( devList.size() >= 0 )`；构造日志 `Audio device number: -1` / `Audio Driver number: 5` / `SDL version: 2.28.1` |
| C7 | 同上 `-tc="*wsig*" -s` | `1 case \| 1 passed \| 0 failed \| 701 skipped`；`5 assertions \| 5 passed`；日志 `createExtractor sniff failed: .wsig`、`file size: 796024` |
| C8 | `grep -rn -i wsig sdk/3rdparty/ffmpeg-4.4.4/{libavformat,configure,libavcodec}` | 零命中；`ls …/libavformat/*wsig*` 无文件；`allformats.c:303 ff_nsp_demuxer`、`:81 ff_au_demuxer`、`:469 ff_w64_demuxer`、`:53 ff_amr_demuxer` 存在 |
| C9 | `python` 读 `music/music-wwsig.wsig` 头 + `ffprobe` | `796024 b'RIFF' b'WSIGsdsc'`；`ffprobe: Invalid data found when processing input` |
| C10 | `python`/`ffprobe` 读 3 份 MP3 | 均 `Info@81` 或 `Info@4132`，`Xing@-1`、`VBRI@-1`；ffprobe `295.666667s/128142`、`207.466667s/128048`、`261.346667s/320075` |
| C11 | `git log --all --oneline -S "XINGSeeker" -- sdk`；`-S "VBRISeeker"` | 均零提交（无输出） |
| C12 | `git show research/coverage-gate-facts:docs/research/coverage-gate-facts.md`（§2.2 表）；`research/coverage-target-and-regression-facts` | `ASFExtractor.cpp 22.3% (129/579, 未覆盖 450)`；`ASFPacketReader.cpp 75.5% (120/159, 未覆盖 39)`；`sdk/extractor/asf 模块 33.7%`；run `49438634374 @ c3603f7c3` |
| C13 | `git diff --stat c3603f7c3..HEAD` | 相关生产目录（`sdk/extractor/asf|mp3|wav`、`sdk/audio/device`）零改动；sdk 侧仅 `HttpSource.cpp +4`；`test_resample_formats.cpp | 2 +-` 等测试/文档改动 |
| C14 | `HTTP_PROXY= HTTPS_PROXY= gh issue view 519 --comments` / `523 --comments` | #519 七项裁定表（`.wsig` 拒绝：无 demuxer、probe `Invalid data`）；#523 落地记录（PR #524 → `e8d46a7e7`；`.wsig` 用例 5 断言；变异记录；不新增 ErrorCode/UI） |
| C15 | `grep -rn "getDeviceList\|selectDevice" sdk app --include=… \| grep -v 3rdparty` | 生产侧无调用；仅 `AudioDevice.*`、`AudioDeviceDouble.hpp:41,45`、`test_scan_thread.cpp:199,212`、`test_audio_device.cpp` |
| C16 | `grep -n "SDL_AUDIODRIVER" .github/workflows/*.yml app/CMakeLists.txt` | `sdk-windows.yml:73`、`sdk-coverage.yml:100`、`release-windows.yml:104`、`app/CMakeLists.txt:128`（dummy） |

> **快照写入方式**：正文先落 `.workbuddy/tmp/wayfinder-chart-20261217/mapB/todo-closeout-facts.md`（`.workbuddy/` 已在 `.gitignore`），再用 `git hash-object -w` + 临时 `GIT_INDEX_FILE` 的 `read-tree master` / `update-index --cacheinfo` / `write-tree` / `commit-tree -p master` 生成提交，`git update-ref refs/heads/research/todo-closeout-facts <commit>` 并 `git push origin refs/heads/research/todo-closeout-facts`；主工作树未 checkout / switch / reset / stash，未改任何 tracked 文件。
