# ABI 面事实底盘（研究票 #591 · 地图 #590「ABI 面机械守卫」）

> **时点**：2026-12-17，`master` @ `f416127dc`（`Merge pull request #589 from wt159/implement/todo-closeout`），工作树开始时干净。
> **口径**：本文是**时点事实快照**；行号、数值、命令输出均以该时点为准，**与源码冲突以源码为准**。
> **分层**：正文逐条标注【事实】（源码原文 / 本机实测 / 现有文档原文）、【推断】（未在本机直接执行或跨环境外推）、【建议】（研究结论，供裁决票裁定）。【事实】与【推断】【建议】不混写。
> **只读边界**：未改任何 tracked 文件（结束时 `git status --short` 为空）、未改 CI / 文档规格 / 仓库设置；所有探针、副本、输出只写本目录 `.workbuddy/tmp/wayfinder-chart-20261217/abi/`（下称 `$TMP`；该目录不被跟踪）。
> **本机环境**：Windows + MinGW-w64 g++ 7.3.0（`/d/Qt/Tools/mingw730_64/bin`，与 `sdk-windows` CI 同版本）、CMake 3.31.6、GNU binutils 2.30（`nm` / `objdump`）；WSL2 Ubuntu 24.04 g++ 13.3.0、GNU binutils 2.42（与 `sdk-coverage` CI 的 `ubuntu-24.04` 同发行版，用于 Linux 侧实测）。现有 `build/` 为 MinGW Debug 配置（`CMAKE_BUILD_TYPE=Debug`，`MinGW Makefiles`）。

---

## 0. 方法、证据索引与复算入口

| 产物（均位于 `$TMP`） | 内容 |
|---|---|
| `audit_before.txt` / `audit_plain.txt` | 本机实跑 `python scripts/audit_invariants.py --ctest`（43 行，全部 `[ok]`，exit 0）与不带 `--ctest`（38 行，exit 0） |
| `probe_layout.cpp` / `probe_layout_out.txt`（MinGW）/ `probe_layout_linux_out.txt`（WSL GCC 13.3） | 公开类型 `sizeof` / `alignof` / `offsetof` / 类型特征 / 版本函数读数探针，双平台实跑 |
| `probe_traits.cpp` | 编译期类型特征与成员函数签名钉子探针（双平台 `-Wall -Wextra -Werror` 通过） |
| `probe_subclass.cpp` | `PlayerCallbacks` 纯虚集合钉子（探针子类 + `static_assert(!std::is_abstract<...>)`），双平台通过 |
| `mut_include/`、`mut_include2/`、`probe_size.cpp` | 变异副本（`PlayerCallbacks` 加纯虚 / `TrackInfo` 加字段）验证「改坏 → 编译期红」，双平台实测 |
| `probe_mangle.cpp` / `mangle_mingw.txt` / `mangle_linux.txt` | 14 个公开符号修饰名在 MinGW 7.3 与 GCC 13.3 下逐行相同（`diff` 为空） |
| `nm_defined_soundbridge.txt` / `nm_public_mangled.txt` | `build/sdk/libsdk.a` 中 `soundbridge::` 命名空间的已定义全局符号（50 个，全部 `T`） |
| `abi_macro_mentions.txt` | 全仓（排除 `3rdparty`）对 `SOUNDBRIDGE_ABI_VERSION` 的 75 处提及逐行短上下文清单 |
| `api_surface_proto.txt` + `probe_api_surface.py` | 公开头声明面正则抽取原型（70 行输出） |
| `version_h_history.txt` | `version.h` 的两次提交 diff 与初始版本原文 |

---

## 1. ABI 面是什么、现在有哪些守卫

### 1.1 公开头面清单（`sdk/include/soundbridge/`，共 5 个文件 264 行）

标签：**A**=对象布局/大小（跨调用边界按值/按引用传递或成员），**B**=vtable 槽位，**C**=枚举值，**D**=内联函数语义，**E**=默认成员初值（源级语义），**S**=导出符号名/签名。

#### `error.h`（54 行）

| 行 | 声明 | 类别 | ABI 脆弱面 |
|---|---|---|---|
| 8–17 | `enum class ErrorModule { Unknown, File, Extractor, Decode, Resample, Playlist, AudioDevice, Player }`（9–16 各成员） | C | 隐式值 0..7；成员/顺序/底层类型任何变化都改值；`sdk/error_impl.cpp:70-92` 仅与内部 `sdk::ErrorModule` 逐值互钉 |
| 19 | `enum class ErrorSeverity { Info, Warning, Error, Fatal }` | C | 隐式 0..3；`error_impl.cpp:94-105` 仅与内部互钉 |
| 21 | `enum class ErrorAction { None, SkipTrack, StopPlayback, CheckFile, ReportBug }` | C | 隐式 0..4；`error_impl.cpp:107-120` 仅与内部互钉 |
| 23–29 | `struct ErrorInfo` 字段：`ErrorModule module`(24) `ErrorSeverity severity`(25) `bool recoverable`(26) `ErrorAction action`(27) `const char *message`(28) | A | **最脆弱**：`GetErrorInfo` 把内部 `sdk::ErrorCodeInfo` `reinterpret_cast` 成它返回引用（`error_impl.cpp:122-123`），布局必须与内部一致；但 `error_impl.cpp:11-23` 的断言只钉「公开==内部」，不钉「==ABI 2 基线」 |
| 31–46 | `enum class ErrorCode : int32_t`，14 个常量：`Ok=0`(32) `FileOpenFailed=0x010001`(33) `ExtractorUnsupported=0x020001`(34) `ExtractorInitFailed=0x020002`(35) `DecodeInitFailed=0x030001`(36) `DataTruncated=0x030003`(37) `DataCorrupted=0x030004`(38) `ResampleInitFailed=0x040001`(39) `ResampleFailed=0x040002`(40) `PlaylistEmpty=0x050001`(41) `PlayerNoCurrent=0x060001`(42) `AudioDeviceOpenFailed=0x070001`(43) `AudioDeviceStartFailed=0x070002`(44) `Unknown=0x7fffffff`(45) | C | 显式值；`error_impl.cpp:26-67` 逐值钉公开==内部；`audit_error_codes()` 再钉公开/内部枚举 `(name,value)` 列表相等 |
| 48 | `const ErrorInfo &GetErrorInfo(ErrorCode code);` | S + A | 返回引用指向内部静态对象（布局耦合）；符号 `_ZN11soundbridge12GetErrorInfoENS_9ErrorCodeE` |
| 49–51 | `const char *ToString(ErrorModule module);`(49) `ToString(ErrorSeverity)`(50) `ToString(ErrorAction)`(51) | S | 三个重载，修饰名含参数枚举类型 |
| 52 | `std::string FormatError(ErrorCode code, const std::string &detail);` | S | 修饰名含 `std::__cxx11::basic_string`（libstdc++ C++11 ABI 标签） |

#### `logging.h`（23 行）

| 行 | 声明 | 类别 | ABI 脆弱面 |
|---|---|---|---|
| 7 | `enum class LogLevel { Info, Warning, Error, Fatal, Debug, Verbose }` | C | 隐式 0..5；**无任何 static_assert/审计互钉** |
| 9–14 | `struct LogConfig`：`std::string directory = "./log"`(10) `std::string filePrefix = "soundbridge"`(11) `int singleFileSizeBytes = 10 * 1024 * 1024`(12) `int maxFileCount = 20`(13) | A + E | 调用方按值构造后传 `const&`；字段增删/换序/改类型改布局；默认初值是源级语义；无 static_assert |
| 16 | `bool InitializeLogging(const LogConfig &config);` | S + A | 参数布局属调用 ABI |
| 17 | `bool IsLoggingInitialized();` | S | — |
| 18 | `void LogMessage(LogLevel level, const char *tag, const std::string &message);` | S | 修饰名含 `LogLevel` 与 `std::__cxx11::string` |
| 19 | `void LogPrintf(LogLevel level, const char *tag, const char *format, ...);` | S | 可变参 |
| 20–21 | `void LogPrintfWithTrace(LogLevel level, const char *tag, const std::string &traceId, const char *format, ...);` | S | 可变参；跨两行声明 |

#### `player.h`（138 行）

| 行 | 声明 | 类别 | ABI 脆弱面 |
|---|---|---|---|
| 12 | `enum class PlayerState { Playing, Paused, Stopped }` | C | 隐式 0..2；**无 static_assert/审计互钉**（三态取值是规格契约，`player-state-contract.md:203` 提「取值集合不变」，但无机械守卫） |
| 14 | `enum class PlaybackMode { Sequential, Loop, Random, SingleOnce, SingleLoop }` | C | 隐式 0..4；无机械守卫 |
| 16–24 | `struct TrackInfo`：`int index`(17) `std::string name`(18) `std::string id`(23) | A | **最脆弱**：ABI 1→2 就是加 `id` 导致 40→72 字节（`docs/research/track-identity-key.md:268`）；经 `onPlaylistChanged(const std::list<TrackInfo>&)` 与 `TrackInfo` 值语义跨边界；无 static_assert |
| 26–29 | `struct PlayerConfig`：`std::string logDirectory`(27) `bool autoSkipOnError = true`(28) | A + E | 构造参数 `const&`；无 static_assert |
| 38–49 | `class PlayerCallbacks`：`virtual ~PlayerCallbacks() = default;`(40)；纯虚 `onStateChanged(PlayerState)`(41) `onTrackChanged(int)`(42) `onDurationChanged(uint64_t)`(43) `onPositionChanged(uint64_t)`(44) `onPlaylistChanged(const std::list<TrackInfo>&)`(45) `onError(ErrorCode, const std::string&, int, const std::string&, const std::string&)`(46–48) | B | **最脆弱**：vtable 槽位由声明顺序决定（析构 + 6 个纯虚）；加/删/换序/重载任一项即破 ABI（`docs/research/scan-terminal-facts.md:139` 记「`PlayerCallbacks` 加纯虚 → vtable 槽位变化 = ABI 破坏，必须 2→3」）。无 key function：`libsdk.a` 中**没有** `PlayerCallbacks` 的 vtable/typeinfo（见 §1.5），每个客户端 TU 各自生成 COMDAT vtable |
| 51–136 | `class Player`（pimpl 具体类，无虚成员；私有 `class Impl;`(134) + `std::unique_ptr<Impl> m_impl;`(135)） | A + S | 对象布局 = 一个 `unique_ptr`（8 字节）；**加非虚成员函数不改布局/vtable/既有符号修饰名**（`player-state-contract.md:170`、ADR 0018:72） |
| 53 | `explicit Player(PlayerCallbacks *callbacks, const PlayerConfig &config);` | S + A | C1/C2 两个符号 |
| 54 | `~Player();` | S | **非虚**；D1/D2 两个符号 |
| 56–57 | `Player(const Player &) = delete;` `Player &operator=(const Player &) = delete;` | 源级 | 删除的拷贝操作 |
| 60–64 | 播放控制：`addMusicDirectory(const std::string&)`(60) `play()`(61) `pause()`(62) `stop()`(63) `seek(uint64_t)`(64) | S | 各一个导出符号 |
| 67–70 | 列表导航：`next()`(67) `previous()`(68) `setCurrentTrack(int)`(69) `trackCount() const`(70) | S | — |
| 81–83 | 列表编辑（ADR 0018）：`addTrack(const std::string&)`(81) `removeTrack(int)`(82) `clearPlaylist()`(83) | S | 先例：加入后 ABI 仍 2 |
| 92–93 | 重排（ADR 0018 追加注记 / 0022）：`moveTrack(int from, int to)`(92) `setPlaylistOrder(const std::vector<int>&)`(93) | S | 先例：加入后 ABI 仍 2 |
| 96–99 | 状态查询：`state() const`(96) `duration() const`(97) `position() const`(98) `currentTrackName() const`(99) | S | 其中返回 `std::string` 的两个带 `[abi:cxx11]` 标签 |
| 107 | `uint64_t trackDuration(int index) const;` | S | — |
| 115 | `std::string trackDirectory(int index) const;` | S | 带 `[abi:cxx11]` 标签 |
| 118–121 | 设置：`setPlaybackMode(PlaybackMode)`(118) `playbackMode() const`(119) `setAutoSkipOnError(bool)`(120) `autoSkipOnError() const`(121) | S | — |
| 128–131 | 音量（ADR 0013）：`setVolume(int)`(128) `volume() const`(129) `setMuted(bool)`(130) `muted() const`(131) | S | 先例：与 `TrackInfo.id` 同批加入；升版由 `TrackInfo` 布局驱动 |

> 计数：`Player` 公开非删除成员函数 **28** 个（5+4+3+2+6+4+4）+ 构造/析构 + 2 个 deleted 拷贝操作；`PlayerCallbacks` 6 个纯虚 + 虚析构；自由函数 5（error.h）+ 5（logging.h）；枚举 7 个（含 `ErrorCode`）；公开结构体 4 个（`ErrorInfo` / `LogConfig` / `TrackInfo` / `PlayerConfig`）。

#### `sdk.h`（9 行）

仅聚合 include：`error.h`(6) `logging.h`(7) `player.h`(8) `version.h`(9)。自身无声明。

#### `version.h`（40 行）

| 行 | 声明 | 类别 | ABI 脆弱面 |
|---|---|---|---|
| 3–5 | `#define SOUNDBRIDGE_VERSION_MAJOR 1` / `MINOR 0` / `PATCH 0` | 源级宏 | 与第 11 行字符串是同一文件内 4 个可互漂移的字面量（现一致，无守卫） |
| 7–9 | 注释两行 + `#define SOUNDBRIDGE_ABI_VERSION 2` | 源级宏 | **本图主角**；`audit_abi()` 只回显；全仓唯一读点是 `abiVersion()`（第 32 行） |
| 11 | `#define SOUNDBRIDGE_VERSION_STRING "1.0.0"` | 源级宏 | 与 3–5 行可漂移 |
| 15–18 | `inline int versionMajor() { return SOUNDBRIDGE_VERSION_MAJOR; }` | D | 无导出符号；零调用者 |
| 20–23 | `inline int versionMinor() { ... }` | D | 同上 |
| 25–28 | `inline int versionPatch() { ... }` | D | 同上 |
| 30–33 | `inline int abiVersion() { return SOUNDBRIDGE_ABI_VERSION; }` | D | 同上；**全仓零调用者** |
| 35–38 | `inline const char *versionString() { return SOUNDBRIDGE_VERSION_STRING; }` | D | 同上 |

**公开头的平台条件编译实测**：5 个头中除 `#pragma once` / `#include`（与 `version.h` 的 5 个 `#define`）外**没有任何 `#if` / `#ifdef`**。

```text
$ grep -nE "^\s*#" sdk/include/soundbridge/*.h | grep -vE "#pragma once|#include"
sdk/include/soundbridge/version.h:3/4/5/9/11  (5 个 #define)
```
⇒【事实】公开面文本在 Windows / Linux 完全同源，无平台分支；差异只能来自编译器/标准库（见 §1.7）。

---

### 1.2 `sdk` 目标类型、链接方式、ABI 边界

- 【事实】`sdk/CMakeLists.txt:40`：`add_library(sdk ${SDK_LEGACY_SOURCES} ${SDK_PUBLIC_SOURCES})` —— **未写类型关键字**。
- 【事实】全仓 tracked 文件（排除 `sdk/3rdparty`）`git grep -n "BUILD_SHARED_LIBS"` **零命中**；`build/CMakeCache.txt` 亦无 `BUILD_SHARED_LIBS` 条目。
- 【事实】本机 `build/sdk/` 产物只有 `libsdk.a`（静态归档，7,033,918 字节，Dec 17 08:58）；`find build -maxdepth 3 -iname "*sdk*.dll"` 为空。
- 【事实】`objdump -p build/app/SoundBridge.exe | grep "DLL Name"` 与 `UnitTests.exe` 的 DLL 依赖清单中**没有** `sdk*.dll`（只有 KERNEL32 / USER32 / WS2_32 / Qt5*·SDL2d / av* / FLAC / vorbis / libgcc_s_seh-1 / libstdc++-6 / libwinpthread-1 / msvcrt / swresample / api-ms-win-core-synch）。
- 【事实】CMake 在未指定类型且未设 `BUILD_SHARED_LIBS` 时 `add_library` 默认 `STATIC` —— 与上面三条产物证据一致。
- 【事实】链接路径：
  - `sdk/CMakeLists.txt:42`：`target_link_libraries(sdk Extractor AudioDevice AudioResample LogWrapper)`；
  - `sdk/CMakeLists.txt:45-51`：`target_include_directories(sdk PUBLIC $<BUILD_INTERFACE:${SDK_ROOT_DIR}/include> $<INSTALL_INTERFACE:include> PRIVATE ${SDK_ROOT_DIR})`；
  - `app/CMakeLists.txt:55-56`：`add_library(app_core STATIC ...)`；`target_link_libraries(app_core PUBLIC Qt5::Widgets sdk)`；
  - `app/CMakeLists.txt:72,82`：`add_executable(${PROJECT_NAME} WIN32 ...)`；`target_link_libraries(${PROJECT_NAME} app_core)`；
  - `app/CMakeLists.txt:90,99`：`AppUiTests` 链 `Qt5::Widgets Qt5::Test sdk app_core`；
  - `sdk/test/CMakeLists.txt:25-32, 188-195`：`SDK_TEST_COMMON_LIBS` 含 `sdk`，`UnitTests` / `TestSdkSuite` / `LiveSmoke` 均静态链它。
- 【事实】公开头无任何 `__declspec(dllexport|dllimport)` / `visibility` / `EXPORT` 宏（`grep -nE "__declspec|visibility|EXPORT|dllexport" sdk/include/soundbridge/*.h` 零命中）；首方 CMake 无任何 `install(` 规则（`git grep -n "install(" -- CMakeLists.txt sdk/CMakeLists.txt app/CMakeLists.txt cmake/` 零命中）。
- 【推断】在本仓现行形态下，`sdk` 是**仅存在于构建树内的静态库**，随 exe / 测试可执行一起链接，未作为独立 DLL/SO 分发，也无安装规则；因此不存在「旧客户端在运行期加载新 SDK 二进制」的动态 ABI 边界。「ABI 兼容」在本仓是**面向外部源码/预编译消费者的契约标记与纪律**（ADR 0014 的「已编译的第三方调用方必须重编」即此口径），不是动态链接器强制的事实。⇒ 任何机械守卫都是「防自己人忘事」的自检，不改变分发形态。

---

### 1.3 「ABI 兼容」在本仓的既有定义与先例

**定义原句**（`doc/player-state-contract.md:170`）：

> **ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**。`Player` 无虚成员、析构非虚、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员函数不改对象布局、不改 vtable、不改任何既有符号的修饰名；`PlayerCallbacks` 与 `TrackInfo` 一字未动。ADR 0014 的 1 → 2 由 `TrackInfo` 加字段（布局变化）驱动，同批加入的四个音量方法并未单独成为升版理由。

`version.h:7-8` 的定义注记（原句）：

> `// ABI version: increment only when binary compatibility is broken`
> `// 2（2026-11-21，地图 #235）：TrackInfo 追加 std::string id；Player 追加音量四方法。`

**时间线（【事实】，git 与文档原文）**：

| 时间 | 事件 | 证据 |
|---|---|---|
| 2026-03-27 | 初始公开接口提交 `ea13e5b5a`（`feat: add commercial SDK public interface`），`SOUNDBRIDGE_ABI_VERSION 1`、`VERSION_* 1.0.0`、`VERSION_STRING "1.0.0"` 一次性写入 | `git show ea13e5b5a:sdk/include/soundbridge/version.h`（原文见 `version_h_history.txt:40-79`） |
| 2026-11-21 | 提交 `70a208813`（`feat(sdk): 曲目身份键与软件音量增益（#245）`，地图 #235）把 **ABI 1 → 2**：diff 为 `-#define SOUNDBRIDGE_ABI_VERSION 1` → 增注释行 + `+#define SOUNDBRIDGE_ABI_VERSION 2` | `git show 70a208813 -- sdk/include/soundbridge/version.h`（`version_h_history.txt:25-38`）；`git log --follow` 显示 `version.h` 全历史只有这 2 个提交 |
| 2026-11-21 | ADR 0013 后果：「新增公开面 4 个方法 + ABI 1 → 2；`MusicPlayer` 同步暴露同名接口供遗留路径使用。」 | `docs/adr/0013-software-volume-gain.md:43` |
| 2026-11-21 | ADR 0014 后果：「公开契约变更两处：`TrackInfo` 加字段、`SOUNDBRIDGE_ABI_VERSION` 1 → 2（`sdk/include/soundbridge/version.h`）。…」 | `docs/adr/0014-track-identity-and-favorites-ownership.md:39` |
| 2026-11-21 | 研究快照：「`TrackInfo` 尺寸 40 → 72，已编译的第三方调用方必须重编」 | `docs/research/track-identity-key.md:268` |
| 2026-11-21 | 规格注记：「「SDK 公开契约」被覆盖一次：…`SOUNDBRIDGE_ABI_VERSION` 1 → 2。此覆盖是**定向的**…」 | `doc/app-ui-spec.md:1797` |
| 2026-11-22 | ADR 0018（playlist edit：`addTrack`/`removeTrack`/`clearPlaylist`）：后果段「`Player` 公开面只增三个 `void` 方法，`PlayerCallbacks` 与 `TrackInfo` 一字未动，**ABI 保持 2**（`Player` 无虚成员、单成员布局，既有符号的修饰名与对象大小都不变）。」 | `docs/adr/0018-playlist-edit-contract.md:72`；规格注记 `doc/app-ui-spec.md:1802` |
| 2026-12-13 | ADR 0018 追加注记（`moveTrack` / `setPlaylistOrder`）：「…新增**非虚**成员不改布局与 vtable ⇒ `SOUNDBRIDGE_ABI_VERSION` 仍 2（原文的论证在此逐字复用）。」 | `docs/adr/0018-playlist-edit-contract.md:91`；`doc/app-ui-spec.md:1840`；`doc/player-state-contract.md:304` |
| 2026-11-25 ~ 12-15 | 多轮「无 ABI 改动」判定：`doc/player-state-contract.md:243,265`；`docs/adr/0016-app-ui-test-injection-seams.md:26,56-58,66`；`docs/adr/0019-datasource-open-close-lease.md:55`；`docs/adr/0020-switch-open-bounded-wait.md:103`；`docs/adr/0021-scan-thread-model-and-handle-budget.md:88`；`doc/streaming-playback-spec.md:120`；`doc/app-ui-spec.md:1099,1433,1577,1583,1720,1809,1826,1832,1870-1894` |
| 2026-12-13 | ADR 0022（random shuffle bag）不变量：「`SOUNDBRIDGE_ABI_VERSION` 保持 2。」且「不改 `sdk/include/` 任何头文件」 | `docs/adr/0022-random-shuffle-bag.md:149-150` |
| 2026-12-15 | 错误/观测规格界外清单：「新增公开能力位 / 新增错误码值 / ABI 升到 3；合并两份枚举真源。」；不变式行「… `SOUNDBRIDGE_ABI_VERSION` **2** …」 | `doc/error-and-instrumentation-spec.md:203,213` |

**被明确判为「不改 ABI」的改动形态（【事实】归纳）**：

1. 给 `Player` 追加**非虚**成员函数（ADR 0018 的三个、0018 注记的两个、0013 的四个——后者未单独成为升版理由），理由固定为「`Player` 无虚成员、析构非虚、只有 `unique_ptr<Impl>` 一个数据成员」。
2. 只动 `sdk/` 内部头与 `.cpp`（`DataSource` 的 `acquire/release`、`FileSource`、`MusicPlayList`、`MusicPlayer` 内部；ADR 0019/0020/0021 与原 0022 范围）。
3. app 层接缝扩张（`PlayerCommandPort` 20→22、`AppUiPorts` 4 字段）不属 SDK ABI。
4. 反例（判为**破坏**）：`TrackInfo` 加字段（布局变化，1→2）；`PlayerCallbacks` 加纯虚（vtable 槽位变化，研究结论写「必须 2 → 3」，`docs/research/scan-terminal-facts.md:139`）。

---

### 1.4 现有全部 `static_assert` / `sizeof` / `offsetof` / 版本断言

**全仓首方（排除 `sdk/3rdparty` 与 `sdk/test/thirdparty/doctest/doctest.h` 的 16 处）只有 1 个文件、38 条 `static_assert`，全部在 `sdk/error_impl.cpp` 的 `GetErrorInfo()` 函数体内（块作用域）**：

| 段 | 行 | 条数 | 内容 |
|---|---|---|---|
| 布局（公开 vs 内部孪生） | 11–23 | 7 | `static_assert(sizeof(ErrorInfo) == sizeof(sdk::ErrorCodeInfo), "ABI mismatch");`(11)；`offsetof` 五字段 `module`/`severity`/`recoverable`/`action`/`message` 各一（12,14,16,18,20）；`sizeof(ErrorInfo::recoverable) == sizeof(sdk::ErrorCodeInfo::recoverable)`(22) |
| `ErrorCode` 逐值 | 26–67 | 14 | 每个枚举值 `static_cast<int32_t>(ErrorCode::X) == static_cast<int32_t>(sdk::ErrorCode::X)` |
| `ErrorModule` 逐值 | 70–92 | 8 | 同上（`int`） |
| `ErrorSeverity` 逐值 | 94–105 | 4 | 同上 |
| `ErrorAction` 逐值 | 107–120 | 5 | 同上 |

- 【事实】`sdk/error_impl.cpp:25` 注释：「`// #556：两份 ErrorCode 的手抄数值必须逐值相等（只钉 size 与首值挡不住中间漂移）。`」`doc/error-and-instrumentation-spec.md:188` 把其中 31 条称为「#556 的 31 条编译期数值断言」（14+8+4+5=31；加 7 条布局 = 38）。
- 【事实】这三组断言是**双实现对齐钉**（公开面 == 内部 `sdk::*`），不是「ABI 基线钉」：若两端同步改（如 `ErrorInfo` 与 `sdk::ErrorCodeInfo` 同时加同型字段、或两套 `ErrorCode` 同时改值），38 条仍全绿，而 `SOUNDBRIDGE_ABI_VERSION` 不会被迫 +1。
- 【事实】`TrackInfo` / `PlayerConfig` / `LogConfig` / `PlayerCallbacks` / `Player` / `PlayerState` / `PlaybackMode` / `LogLevel` / `version.h` 的宏与内联函数 **零 `static_assert`、零 `sizeof` 断言、零 `offsetof`、零版本断言**。
- 【事实】全仓对 `SOUNDBRIDGE_ABI_VERSION` 的**代码**命中只有 `version.h:9`（定义）、`version.h:32`（`abiVersion()` return）与 `scripts/audit_invariants.py:189,191,193`；没有任何比较 / 断言 / CMake 检查 / 加载期校验。

---

### 1.5 版本符号调用点实测（含 `app/`、测试）

命令（tracked 文件、排除 `sdk/3rdparty`）：

```bash
git grep -nE "abiVersion|versionMajor|versionMinor|versionPatch|versionString|SOUNDBRIDGE_ABI_VERSION|SOUNDBRIDGE_VERSION" -- . ':!sdk/3rdparty'
```

结果（【事实】，去注释摘录）：

- `sdk/include/soundbridge/version.h:3,4,5,9,11,15,17,20,22,25,27,30,32,35,37`（定义自身）。
- `scripts/audit_invariants.py:189,191,193`（只读回显，见 §2(a)）。
- `sdk/version.cpp` 全文仅 5 行：`#include "soundbridge/version.h"` + 空命名空间注释（`// Version functions are inline in header`）→ 目标里由它编出的对象不含任何版本符号。
- **`app/`、`sdk/test/`、`sdk/*.cpp`、`CMake`、`scripts`（除审计脚本）零命中**。5 个版本函数全仓（含 `app/`、测试）**零调用者**；`SOUNDBRIDGE_VERSION_MAJOR/MINOR/PATCH/STRING` 除 `version.h` 自身外零引用。
- 二进制侧复核：`nm build/sdk/libsdk.a | grep -iE "abiVersion|versionMajor|versionString|versionMinor|versionPatch"` **零命中**（内联且无人调用 ⇒ 归档里不产生任何符号）。
- 调用者 TU 一侧的形态（探针 `probe_mangle.cpp` 调用 `abiVersion()` 与 `versionMajor()` 后 `-c`）：Linux GCC 13.3 `nm` 见 `W _ZN11soundbridge10abiVersionEv` / `W _ZN11soundbridge12versionMajorEv`（弱符号）；MinGW 7.3 同一探针见 `T _ZN11soundbridge10abiVersionEv`（COFF 下强定义）。两边都只在调用者 TU 内联/落地，不来自 `libsdk.a`。
- 【事实】运行期读数（探针实跑，双平台一致）：`abiVersion=2 versionMajor=1 versionMinor=0 versionPatch=0 versionString=1.0.0`。

---

### 1.6 两套版本号：`version.h` 的 1.0.0 与根 `VERSION` 的 0.1.2

| 项 | SDK 头版本 | 产品版本真源 |
|---|---|---|
| 载体 | `sdk/include/soundbridge/version.h:3-5,11`：`SOUNDBRIDGE_VERSION_MAJOR 1` / `MINOR 0` / `PATCH 0` / `SOUNDBRIDGE_VERSION_STRING "1.0.0"` | 根目录 `VERSION` 文件，单行 `0.1.2` |
| 来源/引入 | 初始提交 `ea13e5b5a`（2026-03-27）起就是 `1.0.0`，`git log --follow` 仅 2 次提交，**从未变过** | ADR 0023（2026-12-02）：`VERSION` 为发布版本单一真源；`VERSION` ─`configure_file`→ `<build>/generated/sb_version.h`（模板 `cmake/sb_version.h.in:5-9` 定义 `SB_VERSION` / `SB_VER_MAJOR/MINOR/PATCH/TWEAK`）与（Windows）`version.rc` |
| 消费者 | 无：5 个版本内联函数零调用者；`versionString()` 零引用；libsdk.a 无符号 | `app/main.cpp` 的 `setApplicationVersion` 与启动日志首行（`app/CMakeLists.txt:72-80` 把 `SB_BUILD_TYPE` 与生成目录喂给 exe）；`PKG-A10` 校验包内 exe 版本 == `VERSION`（`doc/distribution-spec.md:489`）；tag 镜像 |
| CMake 派生 | 不参与任何 CMake 解析；`cmake/version.cmake` 不读 `version.h` | `cmake/version.cmake:12-57` 是唯一读取者；`doc/distribution-spec.md:68`：「任何一处出现硬编码版本号即失败（`PKG-A10`）」——该判据的「版本」指产品版本链，不覆盖 `version.h` |
| 文档登记 | **无**：`git grep "SOUNDBRIDGE_VERSION"` 在 `doc/`、`docs/`、`AGENTS.md` 零命中；`doc/`、`docs/` 里 `1.0.0` 仅出现在 `doc/distribution-spec.md:56` 的假设句「`0.x` 是唯一允许回调 minor 的诚实声明——1.0.0 发出去就不可能退回 0.x」（讲产品 SemVer，不是 SDK 头版本） | 登记于 ADR 0023、`doc/distribution-spec.md` §2（§2.1/§2.2）、`AGENTS.md` 相关条目 |

- 【事实】两套号**互相独立**：没有任何文档、脚本、CMake 或注释说明二者关系；`version.h` 的 `1.0.0` 是 2026-03-27 初始商业 SDK 接口提交遗留的字面量，早于根 `VERSION`（2026-12-02 引入）近 8 个月；`SOUNDBRIDGE_ABI_VERSION` 同样与根 `VERSION` 无关。
- 【推断】`version.h` 里的 `SOUNDBRIDGE_VERSION_*` 当前无任何消费者与登记，实际是「装饰性常量」；把两套号合并/派生（例如让 SDK 头版本跟 `VERSION` 走）属于**改公开头 + 可能触发 ABI 语义**的独立决策，且不在 #590 目的地「常量真源 + 公开面/布局/调用可验证」的必要条件内。
- 【建议】本图不合并两套号；若要「登记关系」，只在裁决票落地时加一条纯新增注记（例如 `doc/distribution-spec.md` §2 或 `version.h` 注释注明「SDK 头版本独立于产品 `VERSION`，当前无消费者」）即可。可顺手在审计里加一条**无基线**的 `version.h` 自洽检查：`SOUNDBRIDGE_VERSION_STRING == "MAJOR.MINOR.PATCH"`（现为 `"1.0.0"` ↔ `1,0,0`，静态可读，不引入第三份数字）。

---

### 1.7 布局探针实测（双平台一致）

```bash
# Windows MinGW 7.3.0（c++11 与默认 gnu++14 均通过，-Wall -Wextra 无告警）
g++ -std=c++11 -Wall -Wextra -I sdk/include $TMP/probe_layout.cpp -o $TMP/probe_layout.exe && $TMP/probe_layout.exe
# WSL Ubuntu 24.04 GCC 13.3.0（-std=c++11 与默认 gnu++17 均通过）
wsl -e bash -lc "g++ -std=c++11 -Wall -Wextra -I /mnt/d/workspace/SoundBridge/sdk/include $TMP/probe_layout.cpp -o $TMP/probe_layout_linux && $TMP/probe_layout_linux"
```

输出（`$TMP/probe_layout_out.txt` 与 `$TMP/probe_layout_linux_out.txt` **逐行相同**）：

```text
sizeof(ErrorModule)=4 alignof=4
sizeof(ErrorSeverity)=4 sizeof(ErrorAction)=4 sizeof(ErrorCode)=4 sizeof(LogLevel)=4
sizeof(ErrorInfo)=24 alignof=8 offsets m=0 s=4 r=8 a=12 msg=16
sizeof(TrackInfo)=72 alignof=8 offsets index=0 name=8 id=40
sizeof(PlayerConfig)=40 alignof=8 sizeof(LogConfig)=72 alignof=8
sizeof(Player)=8 alignof=8 polymorphic=0 standard_layout=1
sizeof(PlayerCallbacks)=8 alignof=8 polymorphic=1 standard_layout=0
abiVersion=2 versionMajor=1 versionMinor=0 versionPatch=0 versionString=1.0.0
__cplusplus=201103
```

| 类型 | `sizeof` | `alignof` | 备注 |
|---|---|---|---|
| `ErrorModule`/`ErrorSeverity`/`ErrorAction`/`ErrorCode`/`LogLevel` | 4 | 4 | 默认底层 `int`（`ErrorCode` 显式 `int32_t`） |
| `ErrorInfo` | 24 | 8 | 偏移 module=0, severity=4, recoverable=8, action=12, message=16 |
| `TrackInfo` | 72 | 8 | index=0, name=8, id=40（libstdc++ `std::string` 32 字节；与 `track-identity-key.md:268`「40 → 72」一致） |
| `PlayerConfig` | 40 | 8 | `std::string`(32) + `bool`(1) + 7 填充 |
| `LogConfig` | 72 | 8 | 2×`std::string`(64) + 2×`int`(8) |
| `Player` | 8 | 8 | 仅 `unique_ptr<Impl>`；非多态、standard-layout |
| `PlayerCallbacks` | 8 | 8 | 多态（vptr）、非 standard-layout |

【事实】两个 CI 工具链对应版本（MinGW 7.3.0 / Ubuntu 24.04 GCC 13.3.0）在 x86_64 + libstdc++（`std::string` 32 字节、C++11 dual ABI `__cxx11`）下上述读数完全一致；probe 内 7 条 `static_assert`（`sizeof(ErrorInfo)==24`、`is_standard_layout<ErrorInfo/TrackInfo/Player>`、`is_polymorphic<PlayerCallbacks>`、`!is_polymorphic<Player>`、`sizeof(Player)==sizeof(void*)`）双平台编译通过。
【推断】这些数值由 x86_64 指针宽度 8 + libstdc++ `std::string` 布局决定；若改用 32 位 ARM（`cmake/toolchain/toolchain.linux_arm_gnueabihf_gcc.cmake`，`README.md:87` 提及、不在 CI）或非 libstdc++ 标准库，指针宽度/字符串尺寸改变会使绝对值断言失效。当前 CI 与发布链只有 x86_64 + GCC/libstdc++。

---

## 2. 候选机械守卫的逐项可行性

### 2.0 先看审计脚本与 CI 时点（后面每项都要用到）

- 【事实】`scripts/audit_invariants.py:9-14` 设计约束原句：「**不引入第二真相源**。期望值一律从文档自身读…脚本只做『文档 vs 源码 vs 文档』的交叉比对，不存任何基线数字。」「只读，不改任何文件。」「纯标准库；`--ctest` 可选（需要已配置的 `build/`，跑 `ctest -N` 与 `ctest --show-only=json-v1` 读属性，不执行用例）。」
- 【事实】`audit_abi()`（`scripts/audit_invariants.py:188-193`）全文：
  ```python
  def audit_abi() -> None:
      m = re.search(r"#define\s+SOUNDBRIDGE_ABI_VERSION\s+(\d+)", read(VERSION_H))
      if not m:
          failures.append("  [FAIL] version.h 里找不到 SOUNDBRIDGE_ABI_VERSION")
          return
      ok("SOUNDBRIDGE_ABI_VERSION", m.group(1))
  ```
  只有「找不到」才进 `failures`；找到任意数字都只 `ok()` 回显 ⇒ 宏改 3、改 99 都不会失败（【事实】，源码可见；`--ctest` 实跑输出第 13 行 `[ok]   SOUNDBRIDGE_ABI_VERSION: 2`，见 `audit_before.txt:13`）。
- 【事实】调用顺序（`main()`，`:696-710`）：常驻 12 个 `audit_*`（含 `audit_abi`，第 4 个）→ `--ctest` 时再加 `audit_ctest()`、`audit_ctest_properties()`，共 14 个函数；AGENTS.md 把 `--ctest` 两项同计为「审计项 13」（`AGENTS.md:107`）。
- 【事实】三条会跑审计的 workflow 与**审计步的相对位置**：

| workflow | 触发 | 审计命令 | 审计步之前 / 之后 | 审计时 `build/` 状态 |
|---|---|---|---|---|
| `invariants.yml` | `push`(master+paths)、`pull_request`（**无 paths，无条件**）、`workflow_dispatch` | `python3 scripts/audit_invariants.py`（`:45`，不带 `--ctest`） | 之前：仅 checkout；之后：无 | **不存在 `build/`** |
| `sdk-coverage.yml` | `push`/`pull_request` 均带 paths（`CMakeLists.txt`、`cmake/**`、`app/**`、`scripts/**`、`sdk/**`、workflow 自身、`VERSION`、`THIRD-PARTY-NOTICES.txt`、`licenses/**`、`installer/**`） | `python3 scripts/audit_invariants.py --ctest`（`:95`） | 之前：装 lcov、构建 3rdparty、**Configure coverage build**（`:88-89`）；之后：`cmake --build build --target coverage`（`:97-98`） | 已 configure，**未 build**（无 `libsdk.a`/Test 可执行） |
| `sdk-windows.yml` | 同构 paths（`:20-40`、`:42-59`） | `python scripts/audit_invariants.py --ctest`，`PYTHONUTF8: '1'`（`:158-164`） | 之前：setup 脚本已配置根工程、导出 PATH（`:131-139`）、PKG-A13；之后：`cmake --build build --parallel`（`:166-170`）、`ctest`（`:178-182`） | 已 configure，**未 build** |
| `release-windows.yml` | tag/手动（不细列） | **不跑** `audit_invariants.py`（`git grep` 零命中） | — | — |

- 【事实】`sdk-coverage.yml:91-93` 注释原句：「静态不变量审计…放在 6 分钟构建之前是刻意的：结构坏了不该等构建完才发现。硬门禁（无 continue-on-error）。」
- 【事实】`invariants` 是 `master` 分支保护唯一 required check（`AGENTS.md:106`；`doc/test-integrity-spec.md:318`）⇒ **审计脚本里新增/扩展的检查会作用在每一个 PR 上**（即使纯文档 PR）；ctest / 编译期断言不会。
- 【事实】`doc/test-integrity-spec.md:312`（§7.4 F-4）：「不新增 ctest 目标（ADR 0017）；执行票只在现有目标内加例。」`doc/test-integrity-spec.md:316`：「不新增 ctest 目标（仍 15）；审计不注册为 ctest 目标（§4.6 语义不变）」；`doc/error-and-instrumentation-spec.md:44`：「§4.6『不进 ctest』与 ctest 15 目标维持不变。」
- 【事实】`AGENTS.md:91`：「期望值一律从文档自身读（§9.7.2 的最新计数注记、`kAnchors`、`defaultExtractorMap`），脚本不存基线数字；返回码 ≠ 0 即不一致。」

---

### 2.(a) 审计项对 ABI 常量做第二真源比对

**事实**

1. 第二真源候选逐个清点（`$TMP/abi_macro_mentions.txt`，全仓 75 处 `SOUNDBRIDGE_ABI_VERSION` 提及）：

| 候选 | 原文（文件:行 + 原句） | 形态 / 解析可行性 | 问题 |
|---|---|---|---|
| **A. `doc/error-and-instrumentation-spec.md:213`（不变式行）** | 「判据 **115**（自动 102 / 半自动 10 / 人工 3）· 锚点 **39** · `PlayerCommandPort` **22** · `SOUNDBRIDGE_ABI_VERSION` **2** · `AppUiPorts` 4 字段 · ctest **15** 目标 · 坏输入 **55 例 / 400 断言** · 工厂注册表 19 / 扫描白名单 18 / 覆盖度矩阵 24 行 × 18 扩展名。」 | 该文件里 `SOUNDBRIDGE_ABI_VERSION` **仅此 1 处**；模式 `` `SOUNDBRIDGE_ABI_VERSION`\s*\*\*(\d+)\*\* `` 全文唯一命中 | 是「既有行」：真升 3 时要么改这一行的 `**2**`，要么在文件内追加同形态新行并让脚本取「最后一条」（现脚本无此先例于该文件）；此文件 §8 标题即「不变式」，是全仓唯一把 ABI 2 与其他硬不变量并列成一行的地方 |
| **B. `doc/player-state-contract.md:170`（及 :243、:265、:304）** | 「**ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**。…」 | 4 处同形「**保持 2**」（`:170`、`:243`、`:265`、`:304`）；模式 `` `SOUNDBRIDGE_ABI_VERSION`\s*\*\*保持\s*(\d+)\*\* `` 命中 4 次且都=2 | 这是各节的功能性 ABI 论证句（绑定具体改动），升版时要改 4 处，维护成本高；属「定向声明」而非全局不变量 |
| **C. `doc/app-ui-spec.md`（39 处提及）** | 例：`:1802`「…`SOUNDBRIDGE_ABI_VERSION` **保持 2**——新增非虚成员函数不改…」、`:1840`「…`SOUNDBRIDGE_ABI_VERSION` **保持 2**——…」、`:1433`「…`SOUNDBRIDGE_ABI_VERSION` 仍 **2**（…）」；同时夹历史箭头 `:1797`「`SOUNDBRIDGE_ABI_VERSION` 1 → 2」与变更记录 `:1871`「…`SOUNDBRIDGE_ABI_VERSION` 2…」 | 39 处混排：加粗/不加粗「保持 2」「仍 2」、变更记录纯数字 2、历史「1 → 2」 | 直接全扫或取末条都易误伤：变更记录 `:1871`–`:1896` 是追加式历史，末条 `:1896` 是「`SOUNDBRIDGE_ABI_VERSION` 2」（#549 注，无加粗）；真升 3 时旧行原文不能改（追加式），「取最后一条」需新发一条 changelog 并约定格式，脆 |
| **D. `docs/research/*.md` 快照** | 如 `docs/research/datasource-reopen-facts.md:295`「当前值 **`SOUNDBRIDGE_ABI_VERSION 2`**」、`docs/research/list-info-density-facts.md:34`「值 **2**」 | 时点快照 | 时点事实，天然会过期；不可当期望值真源（与「研究快照不改写」冲突） |
| **E. `docs/adr/0014:39` / `0022:149` / `0018:91` / `0016:58`** | 「`SOUNDBRIDGE_ABI_VERSION` 1 → 2」「保持 2」「仍 2」「仍为 2」 | 历史 ADR 原文一字不动 | 不能当当前值真源（0014 写的是历史的「1 → 2」） |
| **F. 测试常量 / 专门清单文件（新增）** | 目前**不存在**任何 ABI 清单文件、测试常量 | 需新建 tracked 文件或常量 | 会把「文档 → 代码」的交叉比对退化成「清单 → 代码」；与脚本头 `:9-11`「不引入第二真相源…不存任何基线数字」及 `AGENTS.md:91` 的口径直接冲突，除非裁决票显式授权并定义其地位（相当于新真源） |
| **G. 代码内自洽** | `version.h:30-33` `abiVersion()` 返回宏 | 同一头内 Tautology（除非有人改函数体） | 抓不到改宏；`SOUNDBRIDGE_VERSION_STRING` ↔ `MAJOR/MINOR/PATCH` 的自洽是**另一条**可在同文件内做的无基线检查（现一致：1.0.0 ↔ 1,0,0） |

2. 【事实】审计脚本现有「从文档读真值」的先例：`audit_criteria()` 从 `doc/app-ui-spec.md` §9.7.2 的**最新计数陈述**（取 `pattern` 的最后一次匹配，`:140-151`）读期望；`audit_metrics()` 从 `doc/error-and-instrumentation-spec.md` 的指标表读；`audit_unreported_codes()` 从 `doc/player-state-contract.md` 的「**有码但不承诺上报**：」段读；`audit_coverage_gate()` 则是两处代码常量互比、不读文档。
3. 【事实】`audit_abi()` 位于 `main()` 的常驻列表（任何 workflow 都执行），不依赖 `--ctest` 与 `build/`。目前实跑输出 43 行全 `[ok]`（`audit_before.txt`）。
4. 【事实】`AGENTS.md:87` 命令说明把此审计描述为「终态不变量核验（只读；判据 / 锚点 / 命令口 / ABI / 格式三处清单 / …）」；`AGENTS.md:107` 记「审计项 13」。脚本自身**不校验审计项个数**（`main()` 无计数断言；`audit_before.txt` 无审计项数输出）。
5. 【事实】`doc/app-ui-spec.md` 的 §9.7.2 计数陈述语义与此类似（变更记录里「A → B」增量式 + 文末全量陈述，脚本取最后一条并打印出处行号，`audit_invariants.py:136-152`），说明本仓已接受「文档内可演化真值 + 脚本取末条 + 打印出处行号」这一模式。

**推断**

- 候选 A（`doc/error-and-instrumentation-spec.md:213` 不变式行）是**单一、无歧义、与其他硬不变量同句式**的锚：全文唯一命中、无双解；缺点是它是既有行，真升 3 时必须要么修改该行（需裁决认定「升版时允许改这一处」或「规格既有行一字不动」的边界），要么约定「同文件追加新不变式注记，脚本取文件中最后一条匹配」（与 `audit_criteria` 取末条同构，但当前 §8 后无变更记录区，追加落点需另外指定，例如文末）。
- 候选 B（`player-state-contract.md:170`「保持 2」）次稳：模式唯一性尚可但 4 处重复；升版要同步 4 处。候选 C 不宜作真源（历史混杂）。候选 F 违反既有脚本约束，除非裁决改写该约束本身。
- 语义边界：第二真源比对只能抓「`version.h` 宏与文档声明值不一致」这一种漂移；它**不能**判定「某个布局改动算不算破 ABI」，也**不能**在「代码与文档一起忘了升版」时报警（两者一致地停在 2）。它把「升版 = 代码与文档同步动作」机械化，正好补上「宏改 3 审计仍绿」的洞。

**建议（研究层，供裁决）**

- 若采用：扩展现有 `audit_abi()` 原地实现（审计项数仍 13，`AGENTS.md:107` 不动；`AGENTS.md:87`/样本描述可不动或纯新增注记），内部读 `version.h` 宏 + 读所选锚（推荐 A；解析后与所有「保持/仍/数值」计数一并打印出处行号，失败走 `bad()`/`failures.append`），并附加一条无基线的 `SOUNDBRIDGE_VERSION_STRING == MAJOR.MINOR.PATCH` 自洽检查。真升版时：改 `version.h` 两处（宏 + 注释）+ 锚行（或追加）。若裁决要求「规格既有行一字不动」，则锚应改为「文末追加的 ABI 注记」并采用「取最后一条匹配 + 打印行号」模式——这部分是**裁决票的待定项**，不是事实。
- 不采用 F（新清单文件）作为审计真源；不改「不存基线数字」原则。

**能否稳定绿 / 时点 / 触及文件**

- 能否稳定绿：**能**（纯文本正则、无平台差异、无环境依赖；只在有人单边改值/改文档时确定性变红）。前提是锚唯一且格式稳定。
- 时点：**configure 前**、**无需 build 产物**；三条 workflow（含 `invariants.yml` 无条件 PR）全部生效。
- 触及文件：`scripts/audit_invariants.py`（必须）；若新增审计函数而非原地扩展 → `AGENTS.md:107`（13→14）与 `doc/error-and-instrumentation-spec.md` / `doc/test-integrity-spec.md` 的纯新增注记；若动锚或加注记 → 对应 `doc/*.md` 纯新增注记。
- 成本：脚本增量 < 1 ms（纯读 2 个小文件 + 正则）。

---

### 2.(b) 单元测试调用 `abiVersion()` 断言 == 宏 / == 期望值

**事实**

- 【事实】现有测试对公开头版本的覆盖：`sdk/test/unit/test_error.cpp:4` 只 `#include <soundbridge/error.h>`；`sdk/test/TestSdkSuite.cpp:1` 与 `sdk/test/mocks/PlayerMocks.hpp:4` 以相对路径 `#include "../include/soundbridge/player.h"`；全 `sdk/test/` **无任何文件** `#include` `soundbridge/version.h` 或 `soundbridge/sdk.h`（`git grep -n '#include.*soundbridge/' -- sdk/test` 只有上述 3 行）。`app/` 侧 5 个文件经 `"soundbridge/sdk.h"` 间接包含 `version.h`（`app/mainwindow.h:4`、`app/playercontroller.h:5`、`app/playerport.h:29`、`app/main.cpp`、`app/tests/AppUiTests.cpp`），但零调用版本函数。
- 【事实】`UnitTests` 目标（`sdk/test/CMakeLists.txt:151-186, 188-207`）：`test_error.cpp` 是 `UNIT_TEST_SOURCES` 之一（`:176`），链 `${SDK_TEST_COMMON_LIBS}`（含 `sdk`，`sdk` 的 `PUBLIC` include 目录 `sdk/include` 传递可见，`:25-32, 190-195`）。`test_error.cpp` 现有两个套件：`TEST_SUITE("sdk::ErrorCode")`（`:6`）与 `TEST_SUITE("soundbridge::ErrorCode")`（`:244`），共 36 个 `TEST_CASE`（`grep -c TEST_CASE` = 36）。
- 【事实】ctest 分组：`sdk_unit_tests` 运行 `UnitTests` 并排除 `BadInput Rejection/Frames/Duration/Tags`、`StreamingBudget`、`MusicPlayer Interactive Paths`、`PublicPlayer Interactive Paths`（`sdk/test/CMakeLists.txt:225-245`）⇒ `test_error.cpp` 的两个套件都归 `sdk_unit_tests`（TIMEOUT 180；注释记本地实测 77–81 s，约 2.2–2.3 倍余量，`:244`）。
- 【事实】`sdk_unit_tests` 的 `SB_MEDIA_DIR` 注入、目标名与属性被 `audit_ctest_properties()` 校验（`audit_invariants.py:316-416`；本机 `audit_before.txt:37-41` 全 `[ok]`）；**不校验用例条数**（`doc/test-integrity-spec.md:320` 记 `// env-dep:` 注释与 `TestSdkSuite` 计数不入审计；doctest 计数亦无门禁）。`BadInput` 55 例/400 断言基线不涉及 `test_error.cpp`。
- 【事实】`version.h` 的函数全部 `inline`，测试 TU 调用后无需从 `libsdk.a` 取符号；两平台 `-O0` 下甚至在测试 TU 内落地（见 §1.5）。
- 【事实】`sdk_unit_tests` 由 `sdk-windows.yml:178-182`（`ctest -R sdk_ -j4`）与 `sdk-coverage.yml:97-98`→`scripts/coverage/run_linux.sh`（内部 `ctest`）执行；`release-windows.yml:180-181`（Release）也跑。`invariants.yml` 不跑测试。
- 【事实】`test-integrity-spec.md:312` 允许「只在现有目标内加例」；`sdk/test/AGENTS.md:100` 仍写「`ctest -R sdk_` 共 14 个目标」（陈旧，现实为 15，`ctest -N` 实测 15；非本票改动面，仅登记）；`sdk/test/AGENTS.md:103-106` 记 14→15 一次性例外。

**推断 / 断言形态的强弱**

| 断言写法 | 抓什么 | 强度 |
|---|---|---|
| `CHECK(soundbridge::abiVersion() == SOUNDBRIDGE_ABI_VERSION)` | 仅抓 `abiVersion()` 函数体被改（改成不返回宏） | 弱：同一头内恒真式，宏改 2→3 照绿 |
| `CHECK(soundbridge::abiVersion() == 2)` + `CHECK(versionMajor()==1)` … `CHECK(std::string(versionString())=="1.0.0")` | 改宏/改返回值/改字符串都会红 | 中：把期望值复制进测试成了**第三份数字**（代码、测试、文档）；升版要改测试；失败信息直白；满足「`abiVersion()` 至少一个调用者」 |
| 再加运行时 `CHECK(sizeof(TrackInfo)==72)` / `offsetof` 等 | 改布局会红（但只在测试运行时） | 弱于编译期 `static_assert`（§2(c)）；且同样硬编码 |

**能否稳定绿 / 时点 / 触及文件**

- 能否稳定绿：**能**（纯内存整数/字符串比较，无 IO、无线程、无环境变量、无媒体依赖；耗时微秒级；180 s 预算无感知；`ctest --show-only=json-v1` 属性不变；不触 BadInput 基线）。
- 时点：**build 之后**（需编译进 `UnitTests`）；不满足「configure 前/后」；**需要 build 产物**；`invariants.yml` 不执行它。
- 触及文件：`sdk/test/unit/test_error.cpp`（加 `#include <soundbridge/version.h>` 或 `sdk.h` + 1 个 `TEST_CASE`；放 `soundbridge::ErrorCode` 套件旁或新开 `TEST_SUITE("soundbridge::Version")`，同一文件即可，无需改 `sdk/test/CMakeLists.txt`）。若新建 `unit/test_version.cpp` 则必须同步 `UNIT_TEST_SOURCES`（`sdk/test/AGENTS.md:51` 反模式），不推荐。
- 触及路径的 CI：`sdk/**` → `sdk-coverage` 与 `sdk-windows` 的 push/PR 都触发；`invariants` 的 PR 无条件、push paths 含 `sdk/**`。
- 备注：`== 宏` 单独用价值接近零；`== 期望值` 才是真断言。若与 §2(a) 二选一，(a) 覆盖面更广且能在纯文档 PR 上生效；但它做 (b) 的补位（把 `abiVersion()` 从零调用变成被测）是有意义的。

---

### 2.(c) 编译期 `static_assert`

**事实（双平台实测）**

- 【事实】已有先例：`sdk/error_impl.cpp:11-23` 在函数体内用 `sizeof` / `offsetof` / `static_assert` 钉 `ErrorInfo` 与内部 `sdk::ErrorCodeInfo`（7 条布局 + 31 条枚举值 = 38 条）。全仓首方再无其他 `static_assert`。
- 【事实】本机双编译器（MinGW 7.3.0 / WSL Ubuntu 24.04 GCC 13.3.0）以 `-std=c++11 -Wall -Wextra -Werror` 与默认标准分别编译 `$TMP/probe_traits.cpp`（20 条 `static_assert`：`is_abstract<PlayerCallbacks>`、`has_virtual_destructor<PlayerCallbacks>`、`!has_virtual_destructor<Player>`、`!is_copy_constructible<Player>`、`!is_copy_assignable<Player>`、`!is_polymorphic<Player>`、6 个 `PlayerCallbacks` 成员函数指针类型 `is_same` 钉子、6 个 `Player` 成员签名抽样钉子）→ **四组全部 rc=0**。
- 【事实】`$TMP/probe_traits.cpp` 的布局断言（`sizeof(ErrorInfo)==24`、`sizeof(TrackInfo)==72`、`sizeof(Player)==sizeof(void*)`、`sizeof(PlayerConfig)==40`、`sizeof(LogConfig)==72`、`is_standard_layout<...>` 等）在 `probe_layout.cpp` 中双平台编过并实跑读数相同（§1.7）。
- 【事实】纯虚集合钉子（`$TMP/probe_subclass.cpp`）：在 TU 内定义 `struct ProbeCallbacks : PlayerCallbacks` 用 `override` 实现 6 个纯虚 + `static_assert(!std::is_abstract<ProbeCallbacks>::value)`，双平台 rc=0。**变异实测**：把公开头副本（`$TMP/mut_include/`）给 `PlayerCallbacks` 加第 7 个纯虚 `onScanFinished(int,int)` 后，同一文件双平台均编译失败：MinGW `error: static assertion failed: PlayerCallbacks pure-virtual set / signature changed`（rc=1），GCC 同（rc=1）。去掉纯虚或改签名也会因 `override` 无基虚函数而编译失败（【推断】，由 `override` 语义决定；加纯虚已实测）。
- 【事实】布局变异实测：给 `TrackInfo` 加 `int abiProbeExtra`（`$TMP/mut_include2/`）后 `static_assert(sizeof(soundbridge::TrackInfo) == 72, ...)` 双平台失败：MinGW 同上式（rc=1）；GCC 报 `note: the comparison reduces to ‘(80 == 72)’`（rc=1）；未变异的原始头通过。
- 【事实】`TrackInfo` / `Player` / `PlayerCallbacks` 的 `sizeof`/偏移/类型特征由 x86_64 + libstdc++ 决定（§1.7 尾部推断）；`enum` 的 `static_cast<int>` 值（`PlayerState` 0..2、`PlaybackMode` 0..4、`LogLevel` 0..5）是源码顺序的隐式值，双平台默认底层 `int` 4 字节（实测 `sizeof` 均为 4）。
- 【事实】编译期断言的落点候选：
  1. `sdk/version.cpp`（`sdk/CMakeLists.txt:34` 已在 `SDK_PUBLIC_SOURCES`；现 5 行仅 include `version.h`）：加入 `#include "soundbridge/sdk.h"`（或分别 include error/logging/player）+ 断言；**不改公开头、不改 CMake、不新增目标、不新增源文件**。当前该 TU 不产生任何 `soundbridge::` 符号（§1.5）；`static_assert` 不生成代码 ⇒ 归档符号集合不变。
  2. 分散到各实现 TU：`sdk/error_impl.cpp` 续写（`ErrorInfo` 已有）、`sdk/player_impl.cpp:3` 已 `#include "soundbridge/player.h"`（可放 `TrackInfo`/`Player`/`PlayerCallbacks`/枚举断言）、`sdk/logging_impl.cpp:2` 已 `#include "soundbridge/logging.h"`（`LogConfig`/`LogLevel`）——改 3 个文件，但断言与类型定义处邻近。
  3. 新建 `sdk/abi_surface.cpp`：需改 `sdk/CMakeLists.txt` 的 `SDK_PUBLIC_SOURCES`（不动目标数，但多一个文件/CMake 变更）。
  4. 放进公开头：不推荐（会改公开头文本/API 面，且每个客户端 TU 都再评估一遍；`docs/adr/0022:150` 的口径是「不改 `sdk/include/` 任何头文件」）。
- 【事实】编译期断言由两条主 workflow 的构建步骤执行：`sdk-windows.yml:166-170`（`cmake --build build --parallel`）、`sdk-coverage.yml:97-98`（`cmake --build build --target coverage`，其依赖 `TestSdkSuite`/`UnitTests` → 链接 `sdk`）、`release-windows.yml:170`（Release）。`invariants.yml` 不编译，但任何 `sdk/**` 改动都会触发两条主 workflow（paths 见 §2.0）。
- 【推断】硬编码 `sizeof` 数值与 `enum` 隐式值属「代码内基线」，但本仓已有同类先例（`error_impl.cpp` 的 38 条、`sdk/playerport.h` 的 `PlayerCommandPort` 由审计计虚函数行数等），不触碰「审计脚本不存基线」的约束（它不进审计脚本、不进文档）。若要避免 32 位工具链误伤，可用 `static_assert(sizeof(void*) == 8, ...)` 把整套断言限定在 64 位，或把指针/字符串相关绝对值标为 CI x86_64 专有。

**能否稳定绿 / 时点 / 触及文件**

- 能否稳定绿：**能**（已在两套 CI 同版本编译器 + 两种 `-std` 上实测；无运行期、无环境/时序/媒体依赖；`-Werror -Wextra` 下零告警）。**限制**：x86_64 + libstdc++；vtable **槽位顺序**（例如把 `onDurationChanged` 与 `onPositionChanged` 在头里对调）**抓不到**（不改变任何类型特征或签名）；`Player` 新增数据成员可被抓（`sizeof(Player)==sizeof(void*)` + `is_standard_layout`/`!is_polymorphic`）；`Player` 加虚函数被抓（`!is_polymorphic<Player>` + `!has_virtual_destructor` 若同时加虚析构）。
- 时点：**编译期**（configure 后、build 阶段；无需运行产物被独立消费）；不需测试运行；不新增 ctest 目标。
- 触及文件：最小 `sdk/version.cpp` 一个文件（+ 可选 `sdk/error_impl.cpp`/`sdk/player_impl.cpp`/`sdk/logging_impl.cpp`）；**不触公开头**、不触 CMake（若选 1/2）。若同时配套文档，则按纯新增注记处理。

---

### 2.(d) 公开头 API 面快照

**事实**

- 【事实】公开头只有 5 个、264 行（`error.h` 54 / `logging.h` 23 / `player.h` 138 / `sdk.h` 9 / `version.h` 40），且**无平台条件编译**（§1.1 末）⇒ 从文本抽取的声明面在 Windows / Linux 天然一致；跨平台差异只可能来自编译器对声明的解释（而声明文本两端同源）。
- 【事实】原型 `$TMP/probe_api_surface.py`（纯标准库正则，去注释/去预处理行）对 5 个头输出 70 行清单（`$TMP/api_surface_proto.txt`）：4 个 `enum` 成员表（`error.h` 的 `ErrorModule`/`ErrorSeverity`/`ErrorAction`/`ErrorCode`）、`logging.h` 的 `LogLevel`、`player.h` 的 `PlayerState`/`PlaybackMode`、4 个 `struct` 字段表（`ErrorInfo`/`LogConfig`/`TrackInfo`/`PlayerConfig`）、`PlayerCallbacks` 6 个虚函数、`Player` 的公开方法列表、自由函数、`version.h` 内联函数。耗时 < 0.1 s。
- 【事实】原型的两类缺陷（实测输出可见）：(i) 正则把 `enum class X {` 误当成 `class X`（输出里出现 `class ErrorModule: virtual=0 methods=0` 等 7 行噪声）；(ii) 跨行声明被漏：`logging.h:20-21` 的 `LogPrintfWithTrace` 与 `version.h:35` 的 `versionString` 未出现在清单里。⇒ 文本正则抽取**可行但不免费**：需要按「去注释 → 规格化空白 → 分号切声明」或限定抽取结构，否则既漏又误报；且任何纯文本清单对注释/换行敏感（需先统一规范化）。
- 【事实】本仓无任何已提交的 API/符号基线文件（`docs/research/` 只有叙述性清单如 `public-api-contract-facts.md`（时点快照，262 行，基于 `dc8c12229`）；无机器比对的基线）。审计脚本「不存基线数字、期望值从文档读」（§2.0）。现有与「清单」有关的审计模式：① 代码↔代码（`audit_error_codes` 公开枚举 vs 内部枚举；`audit_formats` 三处清单互比）；② 文档表↔代码（`audit_metrics`）；③ 文档叙述段↔代码（`audit_unreported_codes`）。**没有**「新增基线文件」的先例。
- 【事实】API 面若按全量快照比对：任何合法增面都会红——本仓已有 4 次「公开契约被覆盖」的合法增面（`doc/app-ui-spec.md:1797` 的 `TrackInfo.id` + 音量四方法、`:1802` 的列表编辑三方法、`:1840` 的 `moveTrack`/`setPlaylistOrder`；以及早期的 `trackDuration`/`trackDirectory` 等）；其中 3 次明确保持 ABI 2。

**推断**

- 全量公开面快照 = 「API 冻结清单」而非「ABI 守卫」：它对 ABI 安全的加方法同样红，且需要每次合法变更同步更新基线 → 维护噪声大，还把「文档真源」与「基线文件」的关系搞复杂。
- 若收窄为**ABI 脆弱面快照**（只抽：`ErrorInfo`/`TrackInfo`/`PlayerConfig`/`LogConfig` 字段序列、`PlayerCallbacks` 虚函数声明序列（含顺序）、`Player` 的数据成员/虚函数/继承（应无）、`ErrorCode`/`PlayerState`/`PlaybackMode`/`ErrorModule`/`ErrorSeverity`/`ErrorAction`/`LogLevel` 的枚举名序对（含显式值）、`version.h` 宏值），则对「加非虚 `Player` 方法」不红、对加字段/改虚表序/改枚举值红；与 §2(c) 互补之处只在于**能抓 `PlayerCallbacks` 虚函数声明顺序对调**（static_assert 抓不到），以及枚举顺序对调（若 static_assert 未钉值则抓不到）。仍需要一个基线（新文件或文档内嵌清单），属裁决面。
- 另一变体：不做文本基线，而做「编译期全量声明钉子」——在 TU 里对全部 28 个 `Player` 方法、5+5 个自由函数、6 个纯虚取地址并与期望成员指针类型 `is_same`（§2(c) 已抽样实测可行，扩展到全量仍零运行期、无需基线文件、双平台一致），等价于「把 API 面快照写成代码」。它能抓删/改签名/改名（编译失败或断言失败），抓不到虚函数顺序对调（同 §2(c)）。

**能否稳定绿 / 时点 / 触及文件**

- 能否稳定绿：文本快照方案需把抽取器写稳（避免原型的两类缺陷）并维护基线；同一头文本两端一致 ⇒ **能**稳定一致；风险在**合法变更时的人为更新**（忘更新 → 假红；批量改 → 失去意义）。
- 时点：文本抽取 = **configure 前**、无需 build（可进 `audit_invariants.py`，三条 workflow 全生效）；编译期声明钉子 = **build 阶段**（同 §2(c)）。
- 触及文件：`scripts/audit_invariants.py`（若走文本）＋新建基线（文件或文档内嵌清单，需裁决）；若走编译期钉子：`sdk/version.cpp` 或 `sdk/player_impl.cpp` 等（同 §2(c)，不加审计项、不加文件）。
- 【建议】不首选全量快照；若要补「虚表顺序/枚举值顺序」这一静态断言盲区，可考虑「脆弱面清单」的窄快照（落文档或小而明确的清单），但需裁决授权其作为新基线；否则第一层用 (a)+(c) 已覆盖大部分可机械判定面。

---

### 2.(e) 导出 / 符号名快照

**事实**

- 【事实】`sdk` 是 STATIC 归档（§1.2）。`nm build/sdk/libsdk.a | awk '$1!="" && $2 ~ /^[TWVtwv]$/ && $3 ~ /^_ZN(K)?11soundbridge/ {print $2,$3}' | sort -u` 得 **50 个**已定义全局符号（全部类型 `T`，位于 `$TMP/nm_defined_soundbridge.txt`）：
  - 自由函数 10：`FormatError`、`GetErrorInfo`、`InitializeLogging`、`IsLoggingInitialized`、`LogMessage`、`LogPrintf`、`LogPrintfWithTrace`、`ToString`×3；
  - `Player` 32：构造 `C1`/`C2`、析构 `D1`/`D2`、17 个非 const 方法、11 个 const 方法（`_ZNK11soundbridge6Player…`，其中 `currentTrackName`/`trackDirectory` 带 `B5cxx11` 标签）；
  - `soundbridge::PlayerCallbacksAdapter` 8：6 个 `onMusicPlayer*` 转发 override + `D0`/`D1`（**内部适配器类**，定义在 `sdk/player_impl.cpp:9`，不在公开头，却因位于 `soundbridge` 命名空间而出现在符号表里）。
- 【事实】`PlayerCallbacks` 自身的 vtable / typeinfo **不在**归档里（`nm -C build/sdk/libsdk.a | grep -E "vtable for soundbridge::PlayerCallbacks|typeinfo for soundbridge::PlayerCallbacks"` 仅命中 `PlayerCallbacksAdapter` 的）；`abiVersion` / `version*` 零符号（§1.5）。
- 【事实】修饰名跨平台一致性实测：`$TMP/probe_mangle.cpp` 引用 14 个公开符号（自由函数 + 抽样成员 + ctor/dtor + 两个 `[abi:cxx11]` 方法），MinGW 7.3.0 与 WSL GCC 13.3.0 的 `nm` 未定义符号列表 `diff` 为空（`$TMP/mangle_mingw.txt` 与 `mangle_linux.txt` 各 14 行，逐行相同）。两平台都走 Itanium C++ ABI；仓内无 MSVC 构建（toolchain 只有 gcc）。
- 【事实】工具可得性：本机 MinGW `nm`/`objdump` 为 GNU binutils 2.30（`/d/Qt/Tools/mingw730_64/bin`）；`sdk-windows.yml:131-139` 在审计步之前把该目录写入 `GITHUB_PATH`，故审计步 PATH 内可有 `nm`；WSL Ubuntu 24.04 为 binutils 2.42；GitHub `ubuntu-24.04` runner 预装 binutils（`sdk-coverage.yml` 未显式安装，但 `gcc`/`objdump` 可用，仓内 `AGENTS.md:114-115` 记用过 `objdump -p` 核对）。`invariants.yml` 只 checkout + 审计（不带 `--ctest`），无 `build/`。
- 【事实】时点障碍：审计步在两条主 workflow 里都在 **build 之前**（`sdk-coverage.yml:94-95` vs `:97-98`；`sdk-windows.yml:158-164` vs `:166-170`），`build/sdk/libsdk.a` 此时不存在（本机 `build/` 是已有构建产物；新配置目录仅 configure 不会产生 `.a`）。注释明确把审计前置的理由是「结构坏了不该等构建完才发现」（`sdk-coverage.yml:91-93`）。
- 【事实】`release-windows.yml` 跑 Release 构建 + `ctest`，但不跑 `audit_invariants.py`；Release 与 Debug 的目标文件/内联/符号集合是否一致未在本机实测（本机只有 Debug `build/`）。
- 【推断】符号名快照的收益/代价比最低：
  1. 静态库没有运行期 ABI 边界，符号表只是链接期产物；仓内无共享库、无导出宏、无 install 规则；换编译器/标准库/优化等级（Debug↔Release）或后续改 SHARED 都会使清单漂移。
  2. **对布局漂移不敏感**：`TrackInfo` 加字段不改变任何 `Player` 成员/自由函数的修饰名（`TrackInfo` 只作为 `std::list<TrackInfo>` 模板实参出现在 `onPlaylistChanged` 的签名里，名字不变）；符号快照抓不到 ABI 1→2 那类变动。
  3. **对合法增面敏感**：加非虚方法会多符号（本仓 4 次合法增面都如此）。
  4. 审计步需 `nm` 与已构建的 `libsdk.a`：要么把审计移到 build 之后（违背前置注释、把失败反馈推迟 6–9 分钟），要么另设 build 后步骤（改 workflow 结构），要么在既有 ctest 目标内加 `nm` 调用（引入外部工具依赖到测试，且 Windows 需 PATH 已含 MinGW bin）。
  5. 若做，必须剔除内部 `PlayerCallbacksAdapter` 的 8 个符号（不在公开头），只保留公开头声明的符号；仍需固化 Debug/Release 规则。
- 【建议】不作为主守卫；可作为「可选加强项」仅在裁决认为需要「导出符号冻结」时另议（需明确 build 后时点 + 剔除内部符号 + Debug/Release 口径）。

---

### 2.6 五项对比总表

| 项 | 性质 | 抓什么（实测/源码） | 抓不到什么 | 能否稳定绿 | 时点 | 需 build 产物 | 触及文件 |
|---|---|---|---|---|---|---|---|
| (a) 审计第二真源比对 | 审计（纯文本、纯标准库） | `version.h` 宏值 ≠ 锚文档声明值；可选 `VERSION_STRING` 自洽 | 代码与文档一起停在旧值；布局/虚表/符号漂移 | 能（锚唯一时确定性） | **configure 前** | 否 | `scripts/audit_invariants.py`（+ 可选纯新增注记） |
| (b) 单元测试调 `abiVersion()` | 运行期 doctest | `abiVersion()` 返回 != 宏（弱）或 != 期望字面量（中）；顺带让零调用者变 1 调用者 | 布局/虚表；宏改 3 而不断言字面量时照样绿 | 能（微秒、无环境依赖） | build 之后（ctest） | 是（UnitTests） | `sdk/test/unit/test_error.cpp` |
| (c) 编译期 `static_assert` | 编译期 | `ErrorInfo`/`TrackInfo`/`PlayerConfig`/`LogConfig` 尺寸与偏移；`Player` 非多态/非虚析构/单指针/不可拷贝；`PlayerCallbacks` 抽象+虚析构+6 签名（+探针子类抓加/删纯虚）；枚举底层大小与可选显式值；`Player` 方法抽样/全量签名 | 虚表**槽位顺序**对调；枚举隐式值（若未写显式值断言）；改文档不改代码 | 能（MinGW 7.3 与 GCC 13.3 四组实测通过；变异实测两处真红） | **编译期**（build 时） | 否（编译即判定） | `sdk/version.cpp`（最小）或 `sdk/error_impl.cpp`+`sdk/player_impl.cpp`+`sdk/logging_impl.cpp`；不触公开头/CMake |
| (d) 公开头 API 面快照 | 审计（文本）或编译期钉子 | 声明增/删/改名/改签名/改字段序列（窄化版可含虚表顺序） | 不区分 ABI 破/不破（全量版对合法增面也红）；语义/内联体变化 | 文本方案能但需维护基线；编译钉能 | 文本：configure 前；钉子：build | 文本否 / 钉子否 | `scripts/audit_invariants.py` + 新基线（需裁决）或 `sdk/*.cpp` |
| (e) 符号名快照 | 构建产物 nm 比对 | 导出符号名增/删/改签名（对 ABI 安全增面也红） | 布局变化（`TrackInfo` 加字段不换名）；静态库无运行期边界 | 能（14/14 跨平台同形）但受时点/Debug-Release 口径拖累 | **build 之后**（现审计在 build 前） | **是**（`libsdk.a`）+ `nm` | 审计脚本（需改时点）或新 workflow 步 |

---

## 3. 升版纪律与联动

### 3.1 历史 `SOUNDBRIDGE_ABI_VERSION` 1→2 与后续「不改 ABI」判定

见 §1.3 完整时间线。要点复述（【事实】）：

- 1→2 唯一变更点：提交 `70a208813`（2026-11-21，执行票 #245 / 地图 #235），`version.h` diff 仅 3 行（注释 + 宏 1→2），由 ADR 0014 `TrackInfo` 加 `std::string id`（尺寸 40→72，布局变化）驱动；ADR 0013:43 把同批的 4 个音量方法一并记为「新增公开面 4 个方法 + ABI 1 → 2」，而 `doc/player-state-contract.md:170` 后来明确「同批加入的四个音量方法并未单独成为升版理由」。
- 之后被裁定「不改 ABI（保持 2）」的公开面改动：ADR 0018（三个 `void` 方法）、ADR 0018 追加注记（`moveTrack`/`setPlaylistOrder`）、`doc/app-ui-spec.md:1802,1840`、`doc/player-state-contract.md:170,243,265,304`、`doc/app-ui-spec.md:1099`（`TrackInfo::id` 读取不新增字段）、`:1577,1579,1583,1720`（`AppUiPorts` 扩张不触 SDK）、`:1809,1826,1832`（接缝/lyrics 等）、ADR 0016 注记、ADR 0019/0020/0021、`doc/streaming-playback-spec.md:120`、ADR 0022:149。
- 判为「破 ABI」的形态：`TrackInfo` 加字段（1→2 实例）；`PlayerCallbacks` 加纯虚（`docs/research/scan-terminal-facts.md:139` 的裁决语境结论「必须 2 → 3」，未实际发生）。`doc/error-and-instrumentation-spec.md:203` 把「ABI 升到 3」列为界外。
- 现有硬不变量清单句（`doc/error-and-instrumentation-spec.md:213`）：判据 **115**（102/10/3）· 锚点 **39** · `PlayerCommandPort` **22** · `SOUNDBRIDGE_ABI_VERSION` **2** · `AppUiPorts` 4 字段 · ctest **15** 目标 · 坏输入 **55 例 / 400 断言** · 工厂注册表 19 / 扫描白名单 18 / 覆盖度矩阵 24 行 × 18 扩展名。

### 3.2 若加守卫，ABI 真升版（2→3）时如何更新、哪些文档需纯新增注记

【推断 / 建议】（供裁决票确定）：把「升版」定义为一个原子动作，各候选守卫的同步面：

| 守卫 | 升版时必改 |
|---|---|
| (a) 审计第二真源 | `sdk/include/soundbridge/version.h` 宏（+ 第 8 行注释）**与**所选文档锚同一提交改：若锚=A，改 `doc/error-and-instrumentation-spec.md:213` 的 `**2**`（或按裁决采用「同文件追加末条」写法）；若锚=B，改 `doc/player-state-contract.md` 4 处「**保持 2**」；若采用「取末条」模式，需在约定落点追加新一条注记。**不改 → 审计红**（这正是「真红」）。 |
| (b) 单元测试 | 若断言 == 期望值，改测试字面量；若只断言 == 宏，无需改（也说明其无升版协同价值）。 |
| (c) 编译期断言 | 纯加版本号本身不影响任何 `static_assert`（它们钉布局/形状，不读 `SOUNDBRIDGE_ABI_VERSION`）；真正的 ABI 破面（加字段/改虚表/改枚举）一旦发生，断言自动红 —— **升版不是「改断言让它变绿」**，断言表达的是「ABI 2 的形态」；升到 3 后若要记录新形态，需按新形态更新数值（如 72→80），即升版 PR = 改宏 + 改文档锚 + 改断言数值/签名钉子 + 说明。若刻意「不更新断言」，则下次同形态改动不再被拦——需在裁决里写明口径。 |
| (d) 快照 | 更新基线清单（若有）。 |
| (e) 符号快照 | 升版不改符号；触发更新的是符号本身的增删（与升版无关）。 |

【事实】需要纯新增注记（不改既有行）的文档位点候选：`doc/error-and-instrumentation-spec.md` §8 不变式行之后/文末、`doc/test-integrity-spec.md` §7.4（每个地图收口都在 §7.4 追加「> **2026-12-xx #xxx 注记**」段落，见 `:304,306,308,316,318,320`）、`AGENTS.md` 尾部条目与 `:87-91`/`:107` 附近、`docs/research/` 新快照/落地记录。**不需要**新开 ADR（ADR 三条件「难回退 + 反直觉 + 真权衡」未命中，且有 #580/#566/#573 等纯新增注记先例）。

### 3.3 既有硬约束对落点的影响（逐条）

| 约束（原句/出处） | 对五个候选的影响 |
|---|---|
| ctest 15 目标（ADR 0017:20「目标数 14 → 15 为一次性显式例外…此后任何新增目标需另开例外」；`doc/test-integrity-spec.md:312`「不新增 ctest 目标（ADR 0017）；执行票只在现有目标内加例」） | (b) 必须放进现有目标 `UnitTests`（`test_error.cpp` 在 `sdk_unit_tests` 内），不得新建 ctest 目标；(c)(d)(e) 不涉 ctest 目标 |
| 审计不注册为 ctest 目标、`--ctest` 才读 `build/`（`doc/error-and-instrumentation-spec.md:44,160`；`test-integrity-spec.md:316`；`audit_invariants.py:13-14`） | (a)(d) 放审计里天然不进 ctest；若要审计读 build 产物（如 (e)）就撞「审计步在 build 前」的时点（§2.0） |
| `audit_invariants.py` 只读 / 纯标准库 / 不存基线数字 / 期望值从文档读（脚本头 `:9-14`；`AGENTS.md:91`） | (a) 必须选文档锚，不能把 2 硬编码进脚本；(d) 文本基线文件与此冲突需裁决；(e) 还要引入 `nm` 外部进程（脚本目前只有 `ctest` 一处 `subprocess`，且仅在 `--ctest`）；(a) 无需任何外部进程 |
| `--ctest` 需要已配置 `build/`（脚本 `:296-299, :346-349`：`build` 不存在则 `[skip]`） | 审计里新增的常驻检查（如 (a)）不受影响：三条 workflow 都跑；若新检查依赖 `build/` 必须挂在 `--ctest` 下，则 `invariants.yml` 不覆盖 |
| 审计项数被 `AGENTS.md:107` 写成「审计项 13」（脚本不校验个数） | 原地扩展 `audit_abi()` → 数字不变、零文档同步；新增独立函数 → 需在 `AGENTS.md:107`（或新注记）记「13→14」，可能还要 `doc/test-integrity-spec.md` §7.4 新注记（惯例如此） |
| workflow paths（`sdk-coverage.yml:10-49`、`sdk-windows.yml:20-59`、`invariants.yml:17-27`；`invariants` 的 `pull_request` 无 paths） | 改 `scripts/audit_invariants.py` → 触发 `sdk-coverage` + `sdk-windows`（push/PR 的 paths 均含 `scripts/**`）+ `invariants`（PR 无条件；push paths 含 `scripts/**`）；改 `sdk/**`（version.cpp / test_error.cpp）→ 触发 `sdk-coverage` + `sdk-windows` + `invariants`；**只改 `doc/**` / `docs/**` / `AGENTS.md`** → 只触发 `invariants`（PR 无条件；push paths 含 `doc/**`、`docs/**`、`AGENTS.md`），另两条不跑属预期（`AGENTS.md:129`） |
| 分支保护 required 仅 `invariants`（`AGENTS.md:106`；`test-integrity-spec.md:318`） | 放进审计脚本（(a)/(d)）的检查会挡**每一个** PR（含纯文档）；(b)/(c) 只在触发构建的 PR 上生效（但任何代码改动必触发构建） |
| 规格既有行一字不动、只纯新增注记（地图 #590 Notes）；`doc/error-and-instrumentation-spec.md:44,304` 等大量「原文不改，注记为准」先例 | 锚若是「既有行」（A 的 `:213`、B 的 `:170/243/265/304`），未来升版改它会与「既有行一字不动」冲突 → 需裁决定「锚可以是可演化行」或「追加末条」；本图落地若只加审计检查 + 纯新增注记，则不冲突 |
| 不新增 ADR 除非「难回退 + 反直觉 + 真权衡」同时满足（地图 #590 Notes；`player-state-contract.md:265` 先例） | 本图任何守卫都无需新 ADR；记录落在 `doc/test-integrity-spec.md` §7.4 新注记 / `AGENTS.md` / `doc/error-and-instrumentation-spec.md` 纯新增注记即可 |
| 不新增能力位 / 错误码 / 不改 `sdk/include/` 任何头文件（ADR 0022:150；地图 #590 out of scope） | (a)(b)(c)(d) 推荐形态均不改公开头；(c) 落 `sdk/version.cpp`（实现 TU），不改 `version.h` |
| 不改 toolchain / `cmake/utils.cmake` / `sdk/3rdparty`（地图 Notes；Windows 3rdparty 缓存 key） | 推荐形态全不触及 |
| 跨平台：触及 CMake / 审计脚本 / 公开头 / 测试的改动以三条 workflow 真实结果为准（地图 Notes） | (a) 改审计脚本：三条 workflow 都会跑（PR 侧 invariants 无条件，coverage/windows 因 `scripts/**`）；(b) 改测试：两条主 workflow 跑；(c) 改 `sdk/*.cpp`：两条主 workflow 跑（Release 侧 `release-windows` 也编） |

---

## 4. 推荐的守卫形状（按推荐度排序）

> 以下均为【建议】，供裁决票 #592 / 落地票 #593 裁定；不改变任何既有硬不变量（`SOUNDBRIDGE_ABI_VERSION` 仍 2，ctest 仍 15，判据 115 等）。

### 推荐 1（首选）：扩展 `audit_abi()` —— 宏值 ↔ 文档不变式锚 的双向比对 + `version.h` 自洽检查

- **形状**：在现有 `audit_abi()`（审计项仍 13，不改 `AGENTS.md:107` 的「审计项 13」）里：
  1. 保留原 `re.search(r"#define\s+SOUNDBRIDGE_ABI_VERSION\s+(\d+)")`；
  2. 从所选文档锚解析期望值，`if int(got) != int(expected): bad(...)`（走既有 `bad()` 输出 `[FAIL] … 期望 x，实测 y`）；
  3. 附带 `SOUNDBRIDGE_VERSION_STRING == "<MAJOR>.<MINOR>.<PATCH>"` 的自洽比对（不引入文档/基线，纯文件内 4 字面量互证）；
  4. `ok()` 行把「宏值 + 锚值 + 锚出处行号」一起打印（与 `audit_criteria` 打印计数出处行号 `:151` 同风格），便于真升版时一眼定位要改哪一行。
- **锚的建议**：首选 `doc/error-and-instrumentation-spec.md:213` 的不变式行（全文件唯一、句式与其他硬不变量并列）；裁决若坚持「规格既有行一字不动」，则改约定为「同文件/指定位置的追加式 ABI 注记 + 取最后一条匹配 + 打印行号」（与 `audit_criteria` 的取末条同构），并在新注记里写明格式。**不要在脚本里硬编码 2**，不要新建清单文件。
- **理由**：(i) 直接堵住背景里的洞「宏改 3 审计不红」且**双向**（只改文档不改宏也红）；(ii) 纯文本、无平台差异、<1 ms、configure 前、无 build 依赖；(iii) 随 `invariants.yml` 作用于每个 PR（唯一 required check），失败最早、反馈最快；(iv) 不动 ctest 15、不动公开头、不动 CMake/toolchain/3rdparty；(v) 不触「审计不存基线数字」——真值来自文档。
- **局限（需在裁决里如实登记）**：抓不到「代码与文档一起忘了升版」；抓不到布局/虚表/符号漂移（由推荐 2 补）；真升版时需与锚同提交改（流程纪律），且锚的「可演化」写法需裁决一句话定死。

### 推荐 2（与 1 互补，建议同图落地）：编译期 `static_assert` 放 `sdk/version.cpp`（或分放各实现 TU）

- **形状**（已在双平台 + 变异实测）：
  - 布局/尺寸：`sizeof(ErrorInfo)==24` + 5 个 `offsetof` + `sizeof(ErrorInfo::recoverable)==sizeof(bool)`（公开头自身基线，比现有「公开==内部」多钉一层）；`sizeof(TrackInfo)==72` + `offsetof(index)==0 / name==8 / id==40`；`sizeof(PlayerConfig)==40`；`sizeof(LogConfig)==72`；各枚举 `sizeof==4`；
  - 形态：`!std::is_polymorphic<Player>`、`std::is_standard_layout<Player>`、`std::has_virtual_destructor<PlayerCallbacks>`、`!std::has_virtual_destructor<Player>`、`!std::is_copy_constructible<Player>`、`!std::is_copy_assignable<Player>`、`sizeof(Player)==sizeof(void*)`、`std::is_standard_layout<ErrorInfo/TrackInfo>`；
  - `PlayerCallbacks` 纯虚集合：6 个成员函数指针类型 `is_same` 钉子 + TU 内 `ProbeCallbacks : PlayerCallbacks`（6 个 `override`）+ `static_assert(!std::is_abstract<ProbeCallbacks>::value)`（实测：加第 7 个纯虚 → 双平台静态断言红；删/改签名 → `override` 编译红）；
  - `Player` 成员签名：至少抽样（实测 6 个），可扩到 28 个全量（`is_same<decltype(&Player::x), 期望类型>`）；
  - 可选：`static_assert(static_cast<int>(PlayerState::Playing)==0)` 等钉住 `PlayerState`/`PlaybackMode`/`LogLevel` 的隐式值（`error.h` 的 4 个枚举已由 `error_impl.cpp` 与内部孪生互钉）。
- **落点**：首选 `sdk/version.cpp`（已是 `SDK_PUBLIC_SOURCES` 成员，现为空壳；只改 1 个文件、不改公开头/CMake/目标；不产生任何符号）；次选分散写入 `sdk/error_impl.cpp`（续在函数体内，或文件作用域）/ `sdk/player_impl.cpp` / `sdk/logging_impl.cpp`。不写进公开头。
- **理由**：(i) 补「布局漂移」这一最实的 ABI 风险（1→2 就是 `TrackInfo` 加字段），改坏即**编译红**（变异已证）；(ii) 零运行期、零 flake、零环境/媒体依赖；(iii) 不加 ctest 目标、不进审计脚本、不违反「不存基线」；(iv) 双平台同版本编译器 + 两种 `-std` 实测通过；(v) 与推荐 1 正交：1 管「版本号与文档同步」，2 管「形态真的没变」。
- **局限**：绝对尺寸绑定 x86_64 + libstdc++（若要 32 位 ARM 可加 `sizeof(void*)==8` 门限）；抓不到 `PlayerCallbacks` 虚函数**声明顺序**对调；硬编码数值在升版破面后需要同步改写（口径由裁决写清）。

### 推荐 3（可选，补「调用可验证」）：在 `sdk/test/unit/test_error.cpp` 现有目标内加 1 个 `TEST_CASE`

- **形状**：`#include <soundbridge/version.h>`；断言 `abiVersion()==2`、`versionMajor()==1`、`versionMinor()==0`、`versionPatch()==0`、`std::string(versionString())=="1.0.0"`、`abiVersion()==SOUNDBRIDGE_ABI_VERSION`（把期望值写进用例；值由裁决认定是否允许与文档锚重复）。放 `sdk_unit_tests`（既有目标、既有文件、不改 `sdk/test/CMakeLists.txt`）。
- **理由**：以极小代价把 5 个零调用者内联函数从「无人调」变成「被断言」，`ctest` 两份主 workflow + Release 侧都跑；无 flake；不触 BadInput 基线；对「`abiVersion()` 函数体被改」有分辨力。
- **局限**：单独用几乎不增加对「改宏」的防护（`== 期望值` 才有多一份字面量，属第三份）；与推荐 1 的职责重叠但时点不同（runtime）；若不想在测试里再写一份数字，可以只保留 `abiVersion()==SOUNDBRIDGE_ABI_VERSION` + `versionString()==...` 的组合，但那样升版协同价值低。**这是可裁剪项**。

### 不推荐作为本图主守卫

- **推荐 4 / (d) 全量公开头 API 面文本快照**：抽取器需重写稳（原型已误/漏）、需要新基线文件（撞「不存基线数字」需裁决）、合法加方法即红（本仓已有 4 次合法增面）；如确要，收窄为「ABI 脆弱面清单」（struct 字段序、`PlayerCallbacks` 虚函数声明序、枚举名序与显式值）作为可选加强项，并把盲区（虚表顺序）如实登记。
- **推荐 5 / (e) 导出符号名快照**：静态库无运行期边界；对布局漂移不敏感、对合法增面敏感；审计时点在 build 之前拿不到 `libsdk.a`；依赖 `nm`、Debug/Release 口径未证；收益最低、耦合最高。仅当裁决明确要「符号冻结」时另议。

### 最小可行组合建议

**推荐 1 + 推荐 2**（审计 1 处小改 + 1 个 SDK 实现 TU 的编译期断言）= 同时覆盖「常量 ↔ 文档真源」与「公开面形态（布局/虚表成员集合/签名）不漂移」两轴，且：
- 不改公开头、不改 CMake/toolchain/3rdparty、不新增 ctest 目标、不新增审计项编号（若原地扩展）、不存基线数字、不新开 ADR；
- 变更面：`scripts/audit_invariants.py`、`sdk/version.cpp`（或实现 TU）+ 必要纯新增注记（`doc/test-integrity-spec.md` §7.4、`AGENTS.md` 等）；
- CI 影响：改 `scripts/**` 与 `sdk/**` → 三条 workflow 的路径规则均覆盖（`invariants` PR 无条件），落地 PR 需三条全绿；无需新装依赖（`scripts` 只有 Python 标准库）。
- 推荐 3 可作为「调用可验证」的低成本附加；4/5 不建议。

---

## 5. 明确不作为证据的弱面（防后续误引）

- `scripts/audit_invariants.py:13` 的 `[ok]   SOUNDBRIDGE_ABI_VERSION: 2`（`audit_before.txt:13`）只是**回显**，不是断言；「审计全绿」不代表 ABI 被守住。
- `sdk/error_impl.cpp:11-23,26-120` 的 38 条 `static_assert` 是**公开↔内部孪生对齐**，不是 ABI 2 基线；两端同时改照样绿。
- `nm build/sdk/libsdk.a` 里的 50 个符号包含 8 个**内部** `PlayerCallbacksAdapter` 符号（公开头未声明），不能当「公开 ABI 符号集」直接引用。
- `docs/research/*.md` 里所有「值 2 / 当前值 2 / 保持 2」都是**时点快照**（各自标了时点 master），不能当当前真值锚。
- `doc/app-ui-spec.md` 变更记录里的 `SOUNDBRIDGE_ABI_VERSION 2` 与历史箭头「1 → 2」是**追加式历史**（原文不改），不是当前值声明。
- `sdk/test/AGENTS.md:100` 的「`ctest -R sdk_` 共 14 个目标」为陈旧文字（实测 `ctest -N` 为 15），不作为目标数证据。
- 探针 `probe_layout` 的 `sizeof` 数值是 **x86_64 + libstdc++** 事实（双编译器实测一致），不是 C++ 标准保证；换 ABI 环境不成立。
- `probe_traits` 的签名钉子只能抓签名/集合变化，**抓不到** `PlayerCallbacks` 虚函数声明顺序对调（vtable 槽位顺序），也未声称能抓。

---

## 6. 复算命令清单（全部只读；输出只落 `$TMP`）

```bash
cd /d/workspace/SoundBridge
TMP=.workbuddy/tmp/wayfinder-chart-20261217/abi

# 1) 工作树与基线
git status --short && git log --oneline -1

# 2) 审计实跑（PYTHONUTF8 防 Windows 编码问题）
PYTHONUTF8=1 PYTHONIOENCODING=utf-8 python scripts/audit_invariants.py --ctest > $TMP/audit_before.txt 2>&1; echo rc=$?
PYTHONUTF8=1 PYTHONIOENCODING=utf-8 python scripts/audit_invariants.py > $TMP/audit_plain.txt 2>&1; echo rc=$?

# 3) 全仓符号调用点（排除 3rdparty）
git grep -nE "abiVersion|versionMajor|versionMinor|versionPatch|versionString|SOUNDBRIDGE_ABI_VERSION|SOUNDBRIDGE_VERSION" -- . ':!sdk/3rdparty'
git grep -n "BUILD_SHARED_LIBS" -- . ':!sdk/3rdparty'

# 4) 版本号两套
cat VERSION                                  # 0.1.2
git log --follow --oneline -- sdk/include/soundbridge/version.h   # ea13e5b5a, 70a208813
git show 70a208813 -- sdk/include/soundbridge/version.h

# 5) 布局探针（Windows MinGW 7.3）
g++ -std=c++11 -Wall -Wextra -I sdk/include $TMP/probe_layout.cpp -o $TMP/probe_layout.exe && $TMP/probe_layout.exe
g++ -std=c++11 -Wall -Wextra -Werror -I sdk/include -fsyntax-only $TMP/probe_traits.cpp; echo rc=$?
g++ -std=c++11 -Wall -Wextra -Werror -I sdk/include -fsyntax-only $TMP/probe_subclass.cpp; echo rc=$?
# 变异（改坏 → 红）：见 $TMP/mut_include、$TMP/mut_include2
g++ -std=c++11 -I $TMP/mut_include  -fsyntax-only $TMP/probe_subclass.cpp; echo rc=$?   # 期望 1
g++ -std=c++11 -I $TMP/mut_include2 -fsyntax-only $TMP/probe_size.cpp; echo rc=$?       # 期望 1

# 6) 同一探针在 Linux（WSL Ubuntu 24.04 g++ 13.3.0，与 sdk-coverage CI 同发行版）
wsl -e bash -lc 'cd /mnt/d/workspace/SoundBridge/.workbuddy/tmp/wayfinder-chart-20261217/abi && \
  g++ -std=c++11 -Wall -Wextra -I /mnt/d/workspace/SoundBridge/sdk/include probe_layout.cpp -o probe_layout_linux && ./probe_layout_linux && \
  g++ -std=c++11 -Wall -Wextra -Werror -I /mnt/d/workspace/SoundBridge/sdk/include -fsyntax-only probe_traits.cpp && \
  g++ -std=c++11 -Wall -Wextra -Werror -I /mnt/d/workspace/SoundBridge/sdk/include -fsyntax-only probe_subclass.cpp && echo ALL_RC0'

# 7) 静态库符号面（现有 MinGW Debug build/）
nm build/sdk/libsdk.a | awk '$2 ~ /^[TWVtwv]$/ && $3 ~ /^_ZN(K)?11soundbridge/ {print $2, $3}' | sort -u > $TMP/nm_defined_soundbridge.txt
nm build/sdk/libsdk.a | grep -iE "abiVersion|versionMajor|versionString|versionMinor|versionPatch"   # 零命中
nm -C build/sdk/libsdk.a | grep -E "vtable for soundbridge::PlayerCallbacks|typeinfo for soundbridge::PlayerCallbacks"  # 仅 Adapter
objdump -p build/app/SoundBridge.exe | grep "DLL Name" | sort -u      # 无 sdk dll

# 8) 修饰名跨平台（14 个抽样）
g++ -std=c++11 -I sdk/include -c $TMP/probe_mangle.cpp -o $TMP/probe_mangle_mingw.o
nm $TMP/probe_mangle_mingw.o | awk '$1=="U"{print $2}' | grep soundbridge | sort > $TMP/mangle_mingw.txt
wsl -e bash -lc 'cd /mnt/d/workspace/SoundBridge/.workbuddy/tmp/wayfinder-chart-20261217/abi && g++ -std=c++11 -I /mnt/d/workspace/SoundBridge/sdk/include -c probe_mangle.cpp -o probe_mangle_linux.o && nm probe_mangle_linux.o | awk "\$1==\"U\"{print \$2}" | grep soundbridge | sort > mangle_linux.txt'
diff $TMP/mangle_mingw.txt $TMP/mangle_linux.txt && echo IDENTICAL

# 9) 公开面清单与提及清点
python $TMP/probe_api_surface.py . > $TMP/api_surface_proto.txt   # 见 $TMP/probe_api_surface.py
# SOUNDBRIDGE_ABI_VERSION 全量提及：$TMP/abi_macro_mentions.txt（75 行）
```

**交付边界核对**：以上命令与探针未写任何 tracked 路径；结束时 `git status --short` 输出为空（快照文件本身写在 `.workbuddy/tmp/`，随后经 git plumbing 写入独立分支 `research/abi-guard-facts` 的 `docs/research/abi-guard-facts.md`，不触及 master 工作树）。
