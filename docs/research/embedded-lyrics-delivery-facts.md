# 内嵌歌词交付：调用链、ABI 与测试夹具事实（#654 取证）

> 取证票：GitHub issue #654（`wt159/SoundBridge`，地图 #652 的 research 子票）。
> 时点快照：**2026-12-20**，基线 `origin/master` **`f59a85563`**（独立 worktree `SoundBridge-research-654`）。
> 方式：只读源码 / 规格 / ADR / 测试；未改任何生产代码、用例、规格或地图 #652。
> 行号为时点值、仅作辅助；引用以**路径 + 符号**为准。**事实**与**推断**分开标注。

## 结论（先读）

1. **扫描期就触碰每个文件，不是播放/切歌才碰**：`addMusicDirectory` 提交目录扫描，扫描线程对白名单内每个文件跑完整 `probeMusicFile`——构造 `FileSource`（构造即开文件）→ `initCheck()` → `ExtractorFactory::createExtractor`（**extractor 构造即 init，工厂出口再调 `extractor->initCheck()`**）→ 拷出 spec / `durationMs` → 立即 `release()` 句柄。**extractor 对象本身留在条目里**（`MusicProperties::processProperties.extractor`）常驻到条目销毁。播放 / 切歌不重建 extractor，只 `SourceLease(source)` 重开句柄并复用同一 extractor。
2. **`TrackInfo` 有且只有一个构造点**（`PlayerCallbacksAdapter::onMusicPlayerMusicListChanged`，`sdk/player_impl.cpp:70-100`）；内层 `sdk::MusicIndex` 也只有一个填充点（`MusicPlayer::Impl::updateMusicList`，`sdk/MusicPlayer.cpp:1179-1190`）。app 经 `PlayerCallbacks::onPlaylistChanged` → `PlayerController` → `PlayerViewState`（值信号跨线程）拿列表。
3. **四案影响分野**（只列事实）：
   - `TrackInfo` 加字段：**真 ABI 破坏**（sizeof 72 变化）→ `SOUNDBRIDGE_ABI_VERSION` 2→3；`sdk/version.cpp:39/43` 静态断言编译期即失败；`MusicIndex` 必须同步加字段；列表每次发布都要拷贝该字段。
   - `PlayerCallbacks` 加虚函数（纯虚或带默认体）：**vtable 变化 = ABI 破坏** → 须 2→3；仓库内 4 个实现者（纯虚时全部编译失败）；另需在 `PlayerCallbacksAdapter` 加转发。
   - `Player` 加**非虚**方法：**ABI 保持 2**（ADR 0018 / 契约 §4.3、§4.4、§4.5 三轮先例）；但必须走「发布点快照」而非活读条目；若 UI 要查，`PlayerCommandPort` 22→23、`FakeCommandPort` 同步改。
   - 借用既有回调侧挂：六个回调现有载荷里**没有歌词正文载体**；唯一能放的只有 `TrackInfo.name` / `TrackInfo.id`（语义已被 `UI-L1`、收藏、`locateLrcFile` 占用）或 `onError.detail`（内部英文术语，不得外显）⇒ 不改公开面就无新通道。
4. **发布时序陷阱**：扫描首条成功入列时即发 `onTrackChanged`（先于扫描结束的 `onPlaylistChanged`）；此刻 app 的 `trackIds` 仍为空。扫描期间**不发** `onPlaylistChanged`，只在全部结果落地后发一帧（列表非空时）。
5. **ABI 机械门禁只有两处**：`sdk/version.cpp` 的 `static_assert`（编进 `sdk` 静态库，编译期红）与 `scripts/audit_invariants.py` 的 `audit_abi()`（比对 `version.h` 宏 ↔ `doc/error-and-instrumentation-spec.md` 末条锚，CI 三处 workflow 跑）。**零运行时校验、零 ctest 断言 `abiVersion()`**。
6. **测试能力**：`sdk/*` 用 `RealMediaFixture`（`music/` 27 个文件、78,391,499 B ≈ 74.8 MiB，**0 个 `.lrc`**、无带内嵌歌词的专门样本）或 `TempMediaDir` + `SyntheticWav` 临时文件；纯自动 UI 测试 `sdk_app_ui_tests` 走 `FakeCommandPort`（**不构造 `Player`、不经过 SDK**），offscreen + dummy 音频；其余 14 个目标不设 offscreen/dummy。

---

## 1. 扫描 / 打开 / 解码时序

### 1.1 `addMusicDirectory` 到扫描提交（事实）

| 步 | 位置 | 行为 |
|---|---|---|
| 公开入口 | `Player::addMusicDirectory`（`sdk/player_impl.cpp:287-290` → `Impl::addMusicDirectory` `:172`） | 转发 `m_player->addMusicDir(path)` |
| 内层入口 | `MusicPlayer::Impl::addMusicDir`（`sdk/MusicPlayer.cpp:240-249`） | `isShuttingDown` 守卫后直接 `m_musicList->scanDirectory(dir)`，**不碰文件系统** |
| 提交扫描 | `MusicPlayList::scanDirectory`（`sdk/MusicPlayList.cpp:439-456`） | 取消旧请求、建 `ScanRequest`、提交给 `ScanExecutor` 后返回；调用线程（生产 = UI 线程）零 IO |
| 遍历 | `recursiveFileSearch`（`sdk/extractor/FileSearch.cpp:12-31`） | `recursive_directory_iterator` + 扩展名白名单 `defaultExtractorMap`（`sdk/extractor/ExtractorHelper.hpp:51-79`，18 个扩展名键，含 `.aif`/`.aiff`、`.asf`/`.wma` 别名）；**`.lrc` 不进列表** |
| 逐文件探测 | `MusicPlayList::runScanRequest`（`sdk/MusicPlayList.cpp:1091-1124`） | 扫描线程顺序对每个路径 `probeMusicFile(paths[i])`（`:1101`），结果回投控制队列按到达序插入 |
| 探测体 | `MusicPlayList::probeMusicFile`（`:968-1042`） | `FileSource` 构造（构造即 `openInternal()`，`sdk/extractor/FileSource.cpp:56-67`）→ `source->initCheck()`（`:998`，即 `isOpen()`，`:264-269`）→ `ExtractorFactory::isSupportedExtension` + `createExtractor(source.get(), ext, true)`（`:1011-1014`）→ 拷 `spec` / `durationMs`（`:1033-1034`）→ `processProperties.extractor = extractor`（`:1031`）→ `source->release()`（`:1038`） |
| 工厂出口 | `ExtractorFactory::createFromEntry` / `finalizeExtractor` / `createExtractor`（`sdk/extractor/ExtractorFactory.cpp:133-170, 208-279`） | 调 `entry.creator(source)`（**各格式构造函数内 `m_initCheck = init()`**，例：`sdk/extractor/mp3/MP3Extractor.cpp:295,380`；`sdk/extractor/flac/FLACExtractor.cpp:28,139`）；随后 `extractor->initCheck() != OK` 或 spec 不可用 ⇒ 删对象返回 `nullptr`（`:133-153`；拒绝唯一出口，ADR 0002） |
| 入列 | `MusicPlayList::insertProbedTrack`（`sdk/MusicPlayList.cpp:1046-1082`） | 仅控制线程：`index = size()`（`:1055`）、`uid = m_nextUid++`（`:1070`）、`push_back`（`:1071`）、计数镜像（`:1073`）、首曲登记（`:1074-1079`） |

**事实**：`initCheck()` 在**扫描探测期**对每个可识别扩展名的文件都会调用（经由工厂 `finalizeExtractor`）；`FileSource::initCheck()` 也在探测期调用（`probeMusicFile:998`）。公开 `Player::addMusicDirectory` 的调用线程不触碰文件。

### 1.2 播放 / 切歌会不会重跑 init（事实）

- `MusicPlayList::replacePlaybackTask`（`sdk/MusicPlayList.cpp:1528-1551`）：只检查 `processProperties.extractor != nullptr`，然后 `SourceLease lease(processProperties.source)`（`:1544` → `FileSource::acquire()`，`sdk/extractor/FileSource.cpp:185-206`，句柄计数 0→1 时 `openInternal()`）→ `installSwitchTask`。
- `MusicPlayList::installSwitchTask`（`:1555-1603`）：`decoder->start(musicProperties->processProperties.extractor.get())`（`:1578`）。extractor 是探测期造的那一个对象，**不重新构造、不再次 `initCheck()`**。`beginSwitch`（`:1606+`，ADR 0020 pending 路径）同样只 acquire 同一 extractor。
- `AudioStreamDecoder::start`（`sdk/audio/decode/AudioStreamDecoder.cpp:139-158`）直接读 `m_extractor->getAudioSpec() / getAudioCodecID()`；其内部 `initCheck()` 调用属于 `AudioDecode`（解码器），不是 extractor（`:101` 是 `r->initCheck()`，`r` 为解码器对象）。
- 探测后句柄已关闭（`MusicPlayList.cpp:1038`），所以列表里**非当前条没有打开句柄**；`PlaybackTask` 持有 `owner`（`MusicPropertiesPtr`）保活 extractor（`sdk/MusicPlayList.h:128-155`）。

### 1.3 探测期各格式读到哪（与内嵌歌词相关的已证事实）

- MP3：`MP3Extractor` 构造 → `init()` → `parseItunesGaplessInfo(m_dataSource)`（`sdk/extractor/mp3/MP3Extractor.cpp:236-241, 380`）构造局部 `ID3 id3(source, true)`；`ID3::parseV2` 会**整块 `malloc(size)` 并把整个 ID3v2 tag 读进内存**（`sdk/extractor/mp3/ID3.cpp:259-281`），随后只迭代 `COM`/`COMM`（gapless 用）；`APIC`/`PIC` 帧的 `Iterator` 在 `ID3.cpp:469`（`getMetaData` 路径，生产链不调用）。**无 `USLT` / `SYLT` / `TXXX` 帧读取**。
- FLAC：`FLACExtractor::init`（`sdk/extractor/flac/FLACExtractor.cpp:139-211`）顺序走完 metadata 块，只为取 `STREAMINFO` 与音频起点；其余块（`VORBIS_COMMENT` / `PICTURE` 等）只按 size 跳过、不解析（`:155-156, :174-205`）。
- 其余容器（M4A / ASF / APE / OGG / AIFF 等）元数据读取当前为零（`docs/research/lyrics-and-position-channel-facts.md` §1 逐格式核对）。
- 推论（推断）：若在 `init()` 里顺手解析缓存内嵌歌词，对 MP3 而言 tag 字节在探测期已经读入过一次；对 FLAC 则需新增块内容读取。耗时与常驻字节**未实测**。

### 1.4 `TrackInfo` 构造与发布链（事实）

1. 列表发布的**唯一两个实体点**（`MusicPlayList`）：
   - `publishPlaylist()`（`sdk/MusicPlayList.cpp:817-820`）：无门禁；调用者为列表编辑命令（`:1214` 等，`addTrackSync` / `removeTrackSync` / `clearPlaylistSync` / `moveTrackSync` / `setPlaylistOrderSync`）。
   - `_updateList()`（`:1409-1414`）：`if (m_musicListProperties.size() > 0)` 门禁；扫描完成由 `maybeFinishScan` 调（`:1191`）。
   - 扫描增量插入 `insertProbedTrack` **不发布列表**；一次扫描只在 `maybeFinishScan`（`:1170-1192`）收尾时发一帧。
2. `MusicPlayer::Impl::updateMusicList`（`sdk/MusicPlayer.cpp:1171-1193`）：清空并重建 `std::list<sdk::MusicIndex>`，逐条填 `index/name/id/durationMs/directory`（`:1179-1190`），再 `m_listener->onMusicPlayerMusicListChanged(m_musicListIndex)`（`:1192`）。`MusicPlayerListener::onMusicPlayerMusicListChanged` 形参**按值** `std::list<MusicIndex>`（`sdk/MusicPlayer.h:52`）。
3. `PlayerCallbacksAdapter::onMusicPlayerMusicListChanged`（`sdk/player_impl.cpp:70-100`）：
   - `TrackInfo info; info.index = item.index; info.name = item.name; info.id = item.id;`（`:75-79`）——**全仓唯一 `TrackInfo` 构造点**（测试代码不构造，只消费）。
   - 同批写 adapter 快照 `m_trackNames` / `m_durations` / `m_directories`（`:84-93`），各自以 `item.index` 为键；`Player::trackDuration/trackDirectory` 经 `Impl`（`:218-220`）读这些快照（`:130-142`）。
   - 然后 `m_callbacks->onPlaylistChanged(tracks)`（`:98`）。
4. app 侧：
   - `PlayerController` 继承 `QObject` + `soundbridge::PlayerCallbacks` + `PlayerCommandPort`（`app/playercontroller.h:10-12`）；`onPlaylistChanged`（`app/playercontroller.cpp:277-300`）把 `TrackInfo.name/id` 拷入 `QStringList`，并调用 `m_player->trackDuration(idx)` / `trackDirectory(idx)` 填并行数组；`publishViewState()`（`:316-329`）`emit viewStateChanged(m_viewState)`（值传递）。
   - `MainWindow` 以 `SLOT(renderPlayerViewState(PlayerViewState))` 连接（`app/mainwindow.cpp:291-292`）；渲染时从 `viewState.trackIds.at(index)` 取当前曲目身份键（`:1662-1666`），调用 `updateLyrics(mCurrentTrackId, viewState.positionMs)`（`:1679`，定义 `:1800-1847`）。`PlayerViewState` 字段表见 `app/playerport.h:32-55`。
5. **扫描首曲先于列表帧**（事实）：`insertProbedTrack` 在 `!userInitiated && m_selectMusicProperties == nullptr` 时立刻 `m_callback->putMusicPlayListCurBuf(...)`（`sdk/MusicPlayList.cpp:1074-1079`）→ `MusicPlayer::Impl::putMusicPlayListCurBuf`（`sdk/MusicPlayer.cpp:1146-1169`）依次 `onMusicPlayerListCurrentIndexChanged`（`:1163`）→ `onMusicPlayerDurationChanged`（`:1164`）→ `reportPosition`（`:1167`）⇒ **`onTrackChanged` 可在 `onPlaylistChanged` 之前到达**（契约 §3.1 注 `doc/player-state-contract.md:72` 已登记实测相反顺序）。此刻 app `viewState.playlist/trackIds` 尚空：`title` 落 `—`（`playercontroller.cpp:323-327`），`updateLyrics` 收到空键落 `Empty`（`mainwindow.cpp:1808-1811`）。

---

## 2. 四案影响清单（只列事实，不裁定）

### 2.0 公开面基线与 ABI 门禁（事实）

- 公开头只有 5 个：`sdk/include/soundbridge/{sdk.h, player.h, version.h, error.h, logging.h}`；`sdk.h` 聚合包含其余 4 个。
- `sdk/include/soundbridge/player.h`：`TrackInfo` 字段 `int index; std::string name; std::string id;`（`:16-24`）；`PlayerCallbacks` 6 个纯虚（`:38-49`）+ 线程/重入注释（`:31-37`）；`Player` 方法（`:60-131`）；`std::unique_ptr<Impl> m_impl`（`:133-136`）。
- `SOUNDBRIDGE_ABI_VERSION` 定义 `sdk/include/soundbridge/version.h:9`（值 **2**）；同处注释 `:7-8`：「increment only when binary compatibility is broken」「2（2026-11-21，地图 #235）：TrackInfo 追加 std::string id；Player 追加音量四方法」。代码读点只有 `abiVersion()`（`:30-33`），**零调用者**（`docs/research/scan-terminal-facts.md` §4.3 复核一致）。
- 编译期守卫 `sdk/version.cpp`（编入 `sdk` 静态库，`sdk/CMakeLists.txt:34`）：
  - `sizeof(TrackInfo) == 72`（`:39`）、`offsetof(TrackInfo, id) == 40`（`:43`）、`is_standard_layout`（`:40`）；
  - `PlayerCallbacks` 抽象、虚析构（`:77-79`），6 个纯虚签名逐个 `is_same`（`:91-109`），`ProbeCallbacks` 全 override 且非抽象（`:111-122`）；
  - `Player` 非多态/标准布局/单指针（`:80-87`），28 个公开成员签名逐个 `is_same`（`:126-198`）；末尾注释列了「改 ABI 时同一提交」要动的三处（`:12-15`）。
- 外侧机械校验：`scripts/audit_invariants.py::audit_abi()`（`:188-219`）读 `version.h` 宏值并与 `doc/error-and-instrumentation-spec.md` 中**最后一条**「`` `SOUNDBRIDGE_ABI_VERSION` **N** ``」锚（`:213`，当前 2）比对；CI 调用点 `.github/workflows/invariants.yml:45`、`sdk-coverage.yml:97`、`sdk-windows.yml:166`。**无运行时比较、无 ctest 断言 `abiVersion()`**。
- ABI 先例：
  - `TrackInfo` 加字段 = 破坏，1→2（ADR 0014 `:39-42`）；同批 4 个音量方法**未单独**成为升版理由（契约 §4.3 `:243`）。
  - `Player` 加非虚成员 = 不破坏、保持 2：ADR 0018（`docs/adr/0018-playlist-edit-contract.md:72`，3 个方法）、契约 §4.3 `trackDuration`（`:242-243`）、§4.4 `trackDirectory`（`:259-265`）、§4.5 `moveTrack/setPlaylistOrder`（ADR 0018 追加注记 `:91` 起）。
  - `PlayerCallbacks` 加虚函数 = vtable 变化、破坏，须 2→3（契约 §4.3 注 3 `:252`；`docs/research/scan-terminal-facts.md` §3.4 / §4.2 同结论）。仓库内**无**「带默认体的新虚函数」先例。

### 2.1 案 A：`TrackInfo` 扩字段（如 `std::string lyrics` 或 `bool hasLyrics`）

| 面 | 事实 |
|---|---|
| 公开头 | `player.h:16-24` 加字段；`version.h:9` 2→3 + 注释；`sdk/version.cpp:39/43` 的 `sizeof/offsetof` 断言**不改就编译失败**（`ProbeCallbacks`/成员签名不受影响） |
| 内部构造链 | `sdk/MusicPlayer.h` `MusicIndex`（`:32-43`）同步加字段（否则值出不到外层，ADR 0014 `:40`）→ `MusicPlayer.cpp:1179-1190` 填值（数据源需存在于 `MusicProperties`：可放 `FileProperties`/`MusicProperties` 新字段，或探测期由 extractor 产出后存放）→ `player_impl.cpp:75-79` 逐字段拷入 `TrackInfo` |
| 拷贝成本 | `onMusicPlayerMusicListChanged(std::list<MusicIndex> list)` 按值（`MusicPlayer.h:52`）→ adapter 再构造 `std::list<TrackInfo>`（`player_impl.cpp:70-81`）→ 回调 const 引用。每帧列表发布对全部条目各拷贝一次字符串字段（两次结构体拷贝）；发布点 = 扫描结束 1 次 + 每次成功列表编辑 1 次（`MusicPlayList.cpp:817-820, 1191`）。千曲级成本**未实测**（推断：歌词文本按条计通常 ≥ 数百字节，显著大于现有 `name/id`） |
| app 适配面 | `PlayerViewState`（`app/playerport.h:32-55`）加并行字段；`PlayerController::onPlaylistChanged`（`playercontroller.cpp:277-300`）填；`FakeCommandPort`（`app/tests/FakeCommandPort.hpp:23,28`）与 LYR 区注入用例（`app/tests/AppUiTests.cpp:4087+`）需设该字段；`PlayerCommandPort` 方法数不变（数据随 `viewStateChanged` 值信号走） |
| 既有断言/文档 | 编译断言即红点；`doc/player-state-contract.md` §4.3 注 `:251-253` 记「重发全量列表被否决（全量重建、闪动）」；`doc/app-ui-spec.md` §8.12 `:1099` 与历史注记 `:1832, 1871` 的「零 SDK 改动 / ABI 2」是文档承诺、非机械门禁 |

### 2.2 案 B：`PlayerCallbacks` 加虚回调（纯虚或带默认实现）

| 面 | 事实 |
|---|---|
| 公开头 | `player.h:38-49` 追加虚函数；vtable 槽位变化 ⇒ ABI 2→3（`version.h:9`） |
| 编译期断言 | 纯虚：`sdk/version.cpp:111-119` 的 `ProbeCallbacks` 缺 override 变抽象 → 编译失败（`:121-122` 断言红）；带默认体：现有断言可通过（只钉 6 个既有签名），但 ABI 仍破坏 |
| 仓库内实现者（4） | `app/playercontroller.h:10-12`（+ `.cpp:235-314` 六个 override）、`sdk/test/mocks/PlayerMocks.hpp:11`、`sdk/test/TestSdkSuite.cpp:64`（`PublicPlayerProbe`）、`sdk/version.cpp:111`（`ProbeCallbacks`）。纯虚时四处都需补实现；`PlayerMock*s` 被 `test_scan_thread.cpp`、`test_player_integration.cpp`、`test_player.cpp`、`test_mock_publish_order.cpp` 等实例化 |
| 内部转发 | `PlayerCallbacksAdapter`（`sdk/player_impl.cpp:9-154`，实现 `sdk::MusicPlayerListener`）需加 override，并在 `MusicPlayer::Impl` 的某个发布点调用（现有六个对应点：`:1163-1168`、`:1192`、`:1208`、`:1358/1365` 等） |
| 时序/契约 | 回调在 SDK 单一串行线程同步发出（`player.h:31-37`；契约 §3.1 `:61`）；回调内禁控制命令（`:67`）。§3.1「曲目切换固定三连 `onTrackChanged → onDurationChanged → onPositionChanged`」（`:62`）与「`onDurationChanged` 每曲恰好一次」（`:65`）是既有承诺，新增回调要选挂点并改文档；首曲/切歌时 `onTrackChanged` 可先于 `onPlaylistChanged`（§1.4 第 5 点） |
| app 适配面 | `PlayerController` 新增 `override` 后落到 `publishViewState()` 或新 Qt 信号；`PlayerViewState` 加字段（同案 A 的 app 面）。回调在 SDK 线程执行（`PlayerController` 未 `moveToThread`），重活会占住控制队列（现状 `onPlaylistChanged` 只做字符串转换与 emit，`playercontroller.cpp:277-300`） |

### 2.3 案 C：`Player` 加**非虚**方法（如 `std::string trackLyrics(int index) const`）

| 面 | 事实 |
|---|---|
| 公开头 / ABI | `player.h` `Player` 段加 `const` 非虚方法；不改对象布局（仍 `sizeof == sizeof(void*)`）、不改 vtable、不改既有符号修饰名 ⇒ **ABI 保持 2**（`version.cpp:77-87`；先例 ADR 0018、契约 §4.3/§4.4/§4.5）。`version.cpp` 的 28 个签名断言需新增一行、文件头「28」计数注释需同步（不加断言不会编译失败，只是无钉） |
| 内部实现 | `Player::Impl`（`player_impl.cpp:156-278`）转发到 `PlayerCallbacksAdapter` 快照（与 `m_durations/m_directories` 同址，`player_impl.cpp:83-93, 130-142`）；按契约 §4.3 `:244-246` / §4.4 `:266-268` 的纪律，值只能来自 `onPlaylistChanged` 发布点一次性快照，**禁止**按 `index` 活读 `m_musicListProperties`（无锁、扫描期 realloc）；需要 `MusicPlayer::Impl::updateMusicList`（`MusicPlayer.cpp:1178-1191`）把值填进 `MusicIndex`（内部结构，无 ABI 约束）⇒ **要求探测期就拿到歌词并存进 `MusicProperties`**（同案 A 的探测期存储），或另行设计发布点快照 |
| app 适配面 | 若 UI 走查询：`PlayerCommandPort`（`app/playerport.h:62-93`，现 22 纯虚方法）加 1 个 → `PlayerController`（`playercontroller.h/.cpp`）与 `FakeCommandPort`（`app/tests/FakeCommandPort.hpp`）同步实现，`app-ui-spec` 的「`PlayerCommandPort` 22」计数与 `audit_invariants.py::audit_command_port()`（`:180-185`，数 `virtual` 行）文档锚要同步。若把值并入 `PlayerViewState` 快照则端口方法数不变（改 app 面同案 A） |
| 时机 | 该方法可读任意 `index`（含未播条目）⇒ 数据必须在扫描探测期产生并常驻；惰性读取（播放打开时）只能服务当前曲，无法满足按条查询（推断）。`0`/空串语义可沿用 §4.3/§4.4 的「越界或未知返回 0/空串」先例 |

### 2.4 案 D：借用既有回调侧挂（不改任何公开签名）

- 现有回调载荷（`player.h:41-48`）：`PlayerState` / `int` / `uint64_t` / `uint64_t` / `std::list<TrackInfo>` / `(ErrorCode, detail, index, path, traceId)`。**可承载文本的字段只有** `TrackInfo.name`、`TrackInfo.id`、`onError.detail`、`onError.path`。
- 冲突事实：
  - `TrackInfo.name` = `fileName`（基名 + 最后扩展名，`MusicPlayer.cpp:1181`；`FileProperties::fileName` 口径见 `MusicPlayList.h:47-50,72`）；列表行文本逐字等于 `playlist[i]`（`UI-L1`，`docs/research/list-info-density-facts.md` §6 已记）。
  - `TrackInfo.id` = `deriveMusicId(fullPath)`（归一化绝对路径，`MusicPlayList.cpp:327-378`，填充 `MusicPlayer.cpp:1182`）；app 用它做收藏键（`mainwindow.cpp:1662-1667`）与歌词定位（`locateLrcFile`，`app/lyrics.cpp:165-212`）；`player.h:19-23` 明示**不保证列表内唯一**。
  - `onError.detail/path`：detail 是内部英文术语、不得外显（`playercontroller.cpp:53-55`），语义限定为错误；`onError` 只在失败/汇总路径发。
- 结论（事实）：不改公开面时，**既有回调没有承载内嵌歌词正文的字段**；现在能跑通的「零 SDK」路径是 app 用 `TrackInfo::id` 读同目录 `.lrc`（`mainwindow.cpp:1800-1847`），它不读内嵌 tag。绕过公开面直接调内部 extractor 在生产 app 中无先例：app 生产源只 include `soundbridge/sdk.h`（`playercontroller.h:5`、`playerport.h:29`）；`ExtractorFactory` 是 `sdk/extractor/` 内部头，只有 `AppUiTests` 借 target include 用它（`app/CMakeLists.txt:57-60`、`AppUiTests.cpp:25`）。

---

## 3. 读取时机、内存与线程（事实 + 标注推断）

- **探测期全量读**：已在扫描窗口内为每个文件建 extractor（§1.1）；若把歌词解析放进各格式 `init()` 或紧随其后、结果存入条目字段，则在列表发布前就绪（满足发布点快照），成本落在扫描线程、`openMs` 统计的同一窗口；句柄预算不变（探测结束即 release）。
- **惰性读（打开/播放时）**：探测后句柄已关（`MusicPlayList.cpp:1038`），非当前条无打开句柄；extractor 对象虽常驻，但要读文件需先 `SourceLease`（`DataSource.hpp:209-270`、`MusicPlayList.cpp:1544`）或另行开文件。因此惰性只能覆盖「当前曲/正在播放」，无法服务「列表任意条查询」或随 `onPlaylistChanged` 一起交付（推断，基于上述句柄生命周期事实）。
- **回调线程与 app 映射**：SDK 回调都在内部单一串行线程同步发出（`player.h:31-37`；契约 §3.1 `:61`）。`PlayerController` 不 `moveToThread`，回调里只写自身字段并 emit 值信号（`playercontroller.cpp:235-329`）；`MainWindow` 在主线程通过 `SLOT()` 收到 Queued 拷贝（`mainwindow.cpp:291-292`）。回调内禁止调用控制命令（契约 §3.1 `:67`）。
- **app 现状读盘点**：`updateLyrics` 只在 `trackId != mLyricsTrackId` 时做目录枚举 + 读文件 + 解析（`mainwindow.cpp:1806-1844`），位置帧只 `setPositionMs`（`:1846`）；读盘发生在 UI 线程渲染帧。若歌词改由 SDK 探测期取出并随 `viewState` 到达，app 消费点仍是同一个渲染帧函数。

---

## 4. 测试与夹具能力（事实）

### 4.1 ctest 目标与超时

- 共 **15** 个 `sdk_*` 目标：`sdk/test/CMakeLists.txt` 注册 14 个（legacy 7：`sdk_core_tests` `:81`、`sdk_resample_tests` `:90`、`sdk_decode_tests` `:99`、`sdk_player_tests` `:108`、`sdk_extractor_iso_tests` `:121`、`sdk_media_smoke` `:131`、`sdk_extractor_spec_tests` `:140`，均 60 s；`sdk_unit_tests` `:237` 180 s；坏输入四段 `sdk_${slug}_tests` `:252-263` 各 60 s；`sdk_streaming_tests` `:266` 180 s；`sdk_interaction_tests` `:277` 180 s）；第 15 个 `sdk_app_ui_tests` 注册在 `app/CMakeLists.txt:124-128`（`TIMEOUT 120`，`ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SDL_AUDIODRIVER=dummy;LD_LIBRARY_PATH=..."`）。sdk 测试只设 `LD_LIBRARY_PATH` 与 `PATH`/`SB_MEDIA_DIR`，**不设 offscreen 或 dummy 音频**；`sdk_interaction_tests` 注释明确「真实音频设备 + 真实文件」（`CMakeLists.txt:284`）。新增目标需另开 ADR 0017 例外（ADR 0017 `:19-23` 与 `sdk/test/AGENTS.md`）。

### 4.2 真实素材与夹具

- `SB_MEDIA_DIR=${SDK_ROOT_DIR}/../music`（`sdk/test/CMakeLists.txt:129`，注入到 `sdk_media_smoke` `:132`、`sdk_extractor_spec_tests` `:141`、`sdk_unit_tests` `:238` 等）；`RealMediaFixture::mediaDir()` 优先读环境变量，其次 `__FILE__` 推导、相对路径兜底（`sdk/test/fixtures/RealMediaFixture.hpp:13-36, 101-105`）；`RealMediaFixture::create` 走 `FileSource` + `ExtractorFactory::createExtractor(..., true)`（`:45-57`）。
- `music/` 素材：**27 个文件、78,391,499 B（≈74.8 MiB）**，**0 个 `.lrc`**，无任何「为内嵌歌词构造」的样本（本次 `find`/`du` 实测）；`music/` 被 `sdk_media_smoke`、`test_media_coverage.cpp` 等依赖，改集合会影响覆盖度基线。
- 合成/临时素材能力：`TempMediaDir`（`sdk/test/fixtures/TempMediaDir.hpp`）按 pid 在系统临时目录建目录、析构清理；`SyntheticWav`（`sdk/test/fixtures/SyntheticWav.hpp`）生成 16 kHz 单声道 PCM16 方波 WAV，`SyntheticWavFixture.hpp` 用其写 `music.wav`；`test_scan_thread.cpp:6-7, 233-260` 用 5 个合成 WAV + `ScanRecordingCallback` 断言扫描顺序 / 发布次数（`publishCount == 1`） / 句柄峰值；`test_player_integration.cpp:1770-1790` 把 `music/` 真实素材复制到 `TempMediaDir` 后 `player.addMusicDirectory(temp.dir())`。
- 模拟回调/设备：`MockPlayerCallbacks`（`sdk/test/mocks/PlayerMocks.hpp:11`，记录 6 个回调序列）、`PublicPlayerProbe`（`sdk/test/TestSdkSuite.cpp:64`）、`FakeAudioDevice` 等；`sdk_extractor_spec_tests` 即 `TestSdkSuite extractor` 分组（`CMakeLists.txt:139-146`），可覆盖各格式 extractor 的解析行为。
- 造内嵌歌词样本的现有能力：无 tag 写入工具（`SyntheticWav` 只产 PCM WAV）；MP3/FLAC 等只能依赖 `music/` 现成容器或测试内对临时副本做字节级改造（推断可行：MP3 前置 ID3v2 `USLT` 帧；FLAC 插入 `VORBIS_COMMENT` 块——**本次未实测**）。

### 4.3 `sdk_app_ui_tests`（AppUiTests）能力边界

- 构造 `MainWindow` 用 `AppUiPorts` 注入 `FakeCommandPort`（`AppUiTests.cpp:140-147`）；`FakeCommandPort` 只继承 `QObject` + `PlayerCommandPort`（`FakeCommandPort.hpp:23`），**不继承 `PlayerCallbacks`、不构造 `soundbridge::Player`、不扫描任何真实曲库**；测试槽只改 `fake.state` 再 `inject()`（`AppUiTests.cpp:187` → `renderPlayerViewState`）。
- 临时根：`g_musicDir` / `g_lyricsDir` 建在 `QDir::tempPath()` 下并带 pid（`AppUiTests.cpp:452-462`）；LYR 区用 `makeLyricsDir` / `writeTextFile` 写假冒 `RIFF` 文件与 `.lrc`（`:118-133`、`:4066-4110`、`:4222-4246`），仅验证「定位 → 读取 → 解析 → 当前行」呈现，不经过 SDK。
- ⇒ 若歌词经 SDK 新公开面交付，AppUiTests 不自动覆盖；需要在 `PlayerViewState` / `PlayerCommandPort` / `FakeCommandPort` 加对应字段或方法并提供注入，否则 UI 层判据只能继续用 `.lrc` 素材。

---

## 5. 未实测与留给裁决/后续的开口

1. 内嵌歌词解析在探测期/打开期的实际耗时与常驻字节（未实测；仅确认 extractor 在扫描期构造并常驻）。
2. 首曲 `onTrackChanged` 先于 `onPlaylistChanged` 的窗口（§1.4）对「首曲歌词立即呈现」的口径影响。
3. `PlayerCallbacks` 新回调用纯虚还是带默认实现（两者都破坏 ABI；前者迫使 4 个实现者改，后者不报编译错但旧二进制缺槽）。
4. 升 ABI 3 的外部影响不可在本仓验证（仓库内全部同仓编译）；升版按 `sdk/version.cpp:12-15` 纪律同步 `version.h`、`doc/error-and-instrumentation-spec.md` 末条锚、`version.cpp` 断言与注释。
5. 测试样本形态（改造 `music/` 还是测试内字节级造样本/新增合成样本）未决；现有 `music/` 计数与体积基线 27 文件 / 74.8 MiB。
