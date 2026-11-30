# 曲库扫描与单文件加入的现状事实盘点（#376 取证）

> 取证票：GitHub issue #376（`wt159/SoundBridge`，地图 #374「曲库入口与文件接入」的 research 票，阻塞 #377–#380）。
> 勘察日期：**2026-11-30**；基线 commit：**`324d9a382`**（origin/master，2026-11-29，merge PR #373）。
> 取证方式：**只读源码 / ADR / 规格**，未构建、未跑测试、未改任何生产代码。
> 结论分级：**【已证实】** = 源码 / 文档直接可见；**【文档推断】** = 依据 Qt 文档或打包规则的推断，未运行验证；**【待运行验证】** = 需要实机构建 / 运行才能落锤。
> 行号会漂移；引用以**路径 + 符号**为准，行号辅助定位。

---

## 结论速览

1. 扫描触发链五环全部是**纯转发或提交即返回**，UI 线程零文件系统访问（ADR 0021 落地后）；构造期调用点与规格 §6.3 第 4 步逐项对得上。
2. 路径硬编码 `applicationDirPath() + "/../../music"` 在**构建态**指向仓库根 `music/`；在 **portable 态**指向包目录上两级的 `music`，与打包规则放进包内的 `<pkg>/music/` **不重合**——这是一个真实的口径缺口。
3. `Player::addTrack` 契约完整（传目录丢弃、允许重复路径、空列表首发设为当前、失败 `onError(index=-1)`），`id` 在探测期（入列前）派生，加入成功即有 id；它不进 `PlayerCommandPort` 是显式决策（无 UI 入口 + `QFileDialog` 被 ADR 0015 否决）。
4. 格式过滤双闸：目录扫描按 `defaultExtractorMap`（11 项白名单）**预过滤**，单文件路径无白名单、由 `ExtractorFactory` 扩展名注册 + magic sniff 兜底；扫描白名单**大小写敏感**（`.WAV` 会被滤掉）。
5. QSettings 现行键表为 **7 键**（票面口径「8 键」与 §6.1 表格及代码实况不符）；三个命名区、三档写入时机与 §6.1 注记逐键一致。
6. 全 app/ 无任何 `setAcceptDrops` / drag-drop 处理器；`Qt::Window` 下主窗口 `acceptDrops()` 默认 `false`，文件拖放默认不响应——接收面现状为**零**。

---

## 1. 扫描触发链

### 1.1 全链路签名与线程归属

| 环 | 位置 | 签名 | 线程 | 语义 |
|---|---|---|---|---|
| ① UI 入口 | `app/mainwindow.cpp:847-858` `MainWindow::scanSongs()` | 无参无返回 | UI 线程 | `QDir(mMusicDirectory).absolutePath()` 存在性检查；存在 → `m_commands->addMusicDirectory(absolutePath.toUtf8().constData())`；不存在 → Warning 日志 `dir not exist`，**不弹窗、不阻塞**（规格 §3.5 `doc/app-ui-spec.md:195`） |
| ② 端口 | `app/playerport.h:55` `PlayerCommandPort::addMusicDirectory` | `virtual void addMusicDirectory(const std::string &path) = 0` | — | 纯虚命令口 19 方法之一；`MainWindow` 只依赖本接口（ADR 0016） |
| ③ 控制器 | `app/playercontroller.cpp:74-77` `PlayerController::addMusicDirectory` | `void (const std::string &path)` | 调用者线程（= UI 线程） | 一行直转发 `m_player->addMusicDirectory(path)`，无线程切换、无检查 |
| ④ 公开 Player | `sdk/include/soundbridge/player.h:59`；实现 `sdk/player_impl.cpp:255-258` → `Impl::addMusicDirectory` `:148` | `void Player::addMusicDirectory(const std::string &path)` | 调用者线程 | 转发 `MusicPlayer::addMusicDir`（`sdk/MusicPlayer.cpp:1367-1370` → `Impl::addMusicDir :233-242`）；后者做 `isShuttingDown()` 检查后 `m_musicList->scanDirectory(dir)` |
| ⑤ SDK 列表 | `sdk/MusicPlayList.cpp:365-382` `MusicPlayList::scanDirectory` | `void (const std::string &rootPath)` | 调用者线程提交，**扫描线程执行** | 三件事：`cancelScan()`（后者胜）→ 新建 `ScanRequest`（`generation = ++m_scanGeneration`）→ `m_scanExecutor->submit(...)`。**提交即返回，调用线程零文件系统访问** |

**【已证实】** 全链无一处同步等待：UI 线程在 ⑤ 提交即返回（`sdk/MusicPlayer.cpp:239-241` 注释即 ADR 0021 决策 1/2 的落地锚点）。

### 1.2 扫描线程与请求级语义（ADR 0021）

- **执行器**：`sdk/ScanExecutor.h:28-57`——单线程；队列深度 1，`submit()` 时**尚未开始的旧作业被直接替换**（调用方负责先置旧请求 cancelled，保证正在执行的那份也在一个文件边界内退出，`ScanExecutor.h:35-37`）；`shutdown(graceMs)` 有界等待后 detach（析构侧实参 200 ms，`sdk/MusicPlayList.cpp:330-333`）。
- **扫描线程主体**：`MusicPlayList::runScanRequest`（`sdk/MusicPlayList.cpp:1068-1101`）——`recursiveFileSearch(rootPath)` 后逐文件 `probeMusicFile()`；**取消检查在每个文件边界**（`:1075-1077`），卡在 `_wfopen`/`read` 里的那一次不可取消。
- **背压**：`kScanInsertOutstandingMax = 8`（`sdk/MusicPlayList.h:200`），扫描线程在 `request->space.wait(...)` 上等「已回投未插入」条数降回上限以下（`sdk/MusicPlayList.cpp:1083-1086`）。目的是防千条结果一次性涌入把 10 ms 消费节拍挤在后面（ADR 0021 决策 3）。
- **代际 + 取消双守卫**：控制线程 `onScanResultsReady`（`:1122-1144`）插入前校验「未取消且仍是当前请求」（`:1138`），否则丢弃、只递减 `pending`，**不产生任何回调**。
- **取消不产汇总**：`maybeFinishScan`（`:1147-1169`）对已取消 / 已过期请求直接返回（`:1157-1159`）；汇总 `summaryReported` 只发一次（`:1162-1167`）。`cancelScan()`（`:386-398`）幂等，只置位 + 唤醒背压等待。
- **按扫描序增量插入**：扫描线程**串行**产出 ⇒ 回投到达序 == 扫描序 ⇒ 控制线程按到达序 `insertProbedTrack`（`:1141`），`index = size()` 在插入时赋（`:1032`），无需 seq 重排槽（ADR 0021 决策 3；`doc/app-ui-spec.md:196`「扫描顺序即列表顺序」保住，§11 2026-11-25 变更记录再次确认）。
- **第二次 `addMusicDir` = 后者胜**：`scanDirectory` 先 `cancelScan()` 再开新请求（`:370-378`）；ADR 0021 决策 6 明文「与 ADR 0020 决策 3 同形；排队会让用户看到『第二次选目录没反应』」。

**【已证实】** 以上语义在 ADR 0021（`docs/adr/0021-scan-thread-model-and-handle-budget.md` 决策 1–7）与源码一一对应；`clearPlaylist` 也走 `cancelScan()`（`sdk/MusicPlayList.cpp:1272`），清空是在途扫描的终态命令。

### 1.3 构造期调用点与 §6.3 启动顺序的对应关系

- 调用点：`app/mainwindow.cpp:182`，在构造函数内、`restoreWindowState()`（`:179`）之后、按钮/列表信号连接（`:185` 起）之前。构造函数自身顺序：布局（`:140`）→ 窗口策略（`:141`）→ 媒体初始化 / 建 Player（`:144`）→ 曲库根回填（`:150-153`）→ 浮层与定时器 → 读设置（`:179`）→ `scanSongs()`（`:182`）→ 连接信号 → 首次渲染（`main.cpp:129` `w.show()`）。
- 规格：`doc/app-ui-spec.md` §6.3（`:362-372`）第 4 步「构造 `MainWindow`：布局 → 窗口策略 → 创建 `Player`/控制器 → 读设置 → **扫描 `music`** → 连接信号 → 首次渲染」，且要求「扫描必须在首次渲染前发起（结果可异步到达）」。

**【已证实】** 代码构造顺序与 §6.3 第 4 步逐项一致。ADR 0021 落地后「冻结首帧」的旧背景已消除：遍历与探测都在扫描线程，UI 线程只剩提交动作。

---

## 2. 路径硬编码

### 2.1 准确构造代码

**【已证实】** `app/mainwindow.cpp:149-153`：

```cpp
/* 曲库根（ADR 0016）：注入优先，缺省维持现状。 */
mMusicDirectory = ports.musicDirectory;
if (mMusicDirectory.isEmpty()) {
    mMusicDirectory = QCoreApplication::applicationDirPath() + "/../../music";
}
```

注入缝：`AppUiPorts::musicDirectory`（`app/playerport.h:84-85`），注释「空 ⇒ applicationDirPath() + "/../../music"（现状）」；缺省语义 = **空串即生产现状**，非空即测试 / 注入方接管（ADR 0016 的注入缝，三字段全空缺省 = 生产现状，`app/playerport.h:12-13`）。

`scanSongs()` 先做 `QDir::absolutePath()` 两次归一（`app/mainwindow.cpp:849-852`）：相对的 `../../music` 先被解析成绝对路径再判存在——所以「`..` 越过根」的形态不会传给 SDK，SDK 拿到的恒为绝对路径。

### 2.2 两种形态下各指向什么

- **构建态**：`applicationDirPath()` = 构建产物中 exe 所在目录（如 `<build>/app/` 或部署 staging 目录）。`/../../music` 指向构建树上两级的 `music`。仓库根确有 `music/` 目录（历史取证 `docs/research/track-identity-key.md:73` 记录过 `D:/workspace/SoundBridge/music\...` 形态的日志）。→ **【待运行验证】** 具体构建配置下该相对路径是否恰好落在仓库根 `music/`（取决于 exe 输出目录深度），历史日志与 CI 冒烟说明构建态可用，但「每级上跳恰好两次」依赖 exe 输出位置这一事实未在本次静态取证中复跑。
- **portable 态（Windows）**：`package_portable` target（`CMakeLists.txt:71-81`）传 `-DMUSIC_DIR="${CMAKE_CURRENT_LIST_DIR}/music"`；打包脚本 `cmake/package_portable.cmake:52-54` `file(COPY "${MUSIC_DIR}" DESTINATION "${PACKAGE_DIR}")` —— CMake `file(COPY <dir> DESTINATION <d>)` 复制的是**目录本身**，产物布局为 `<pkg>/SoundBridge.exe` + `<pkg>/music/...`（与 exe、Qt DLL 同级）。Linux 版同构（`cmake/package_portable_linux.cmake:76-78`，另加 `lib/` 与 `run.sh`）。
  **【已证实】** 此时代码硬编码解析为 `<pkg>/../../music` —— 指向**包目录上两级**的 `music`，与包内自带的 `<pkg>/music/` **不重合**。二者重合要求包被解压到恰好「距仓库根两级」的位置，portable 语义（任意目录解压即用）下不成立。**【待运行验证】** portable 产物实跑时扫描落空、列表为空（只有 Warning 日志，不弹窗）——按 §3.5 规则这是「不阻塞启动」的静默降级，但曲库入口等于失效。注意 §10 把「打包、安装器、便携版路径策略」列为界外（`doc/app-ui-spec.md:808`），本票只记事实、不裁决。

---

## 3. 单文件加入面

### 3.1 `Player::addTrack` 签名与语义（ADR 0018）

**【已证实】** 公开签名：`void Player::addTrack(const std::string &path)`（`sdk/include/soundbridge/player.h:80`；实现转发链 `sdk/player_impl.cpp:300-303` → `MusicPlayer::Impl::addTrack` `sdk/MusicPlayer.cpp:327-334`，投控制队列 → `_addTrack` `:673-677` → `m_musicList->addTrackSync(path)`）。

`player.h:71-79` 注释即契约全文：

- **单个文件，传目录丢弃**（执行时判，`sdk/MusicPlayList.cpp:1180-1184` `pathIsDirectory` → Warning 日志 + `return false`，调用者线程零文件系统访问）；
- **允许重复路径**（无去重，同路径入列两条同 id 记录）；
- **只在列表原本为空时设为当前曲目，不自动播放**（`sdk/MusicPlayList.cpp:1185-1195`：`wasEmpty && m_selectMusicProperties == nullptr` 才登记当前，且「设为当前」排在 `publishPlaylist()` 之后以满足 R1「PL 先于 TC」）;
- **失败发一次 `onError(index == -1)`，列表不变**（`userInitiated=true` 走 `reportError`，`sdk/MusicPlayList.cpp:1040`、`:1790-1796`：显式命令失败条目从未入列，index 固定 -1；`:1802-1804` 批量扫描降噪门槛不适用于显式命令）。

ADR 0018（`docs/adr/0018-playlist-edit-contract.md`）背景与决策：`addTrack` 是三条列表编辑命令之一（同批 `removeTrack` / `clearPlaylist`），ABI 保持 2（`Player` 无虚成员）；`uid`（进程内身份，`insertProbedTrack` 里 `m_nextUid++`，`sdk/MusicPlayList.cpp:1047`）**不进公开面**——`TrackInfo` 只有 `id`，失败记账、补位、洗牌袋全按 uid（ADR 0018 决策 2、ADR 0022 决策 9）。

### 3.2 为何不进 `PlayerCommandPort`

**【已证实】** `app/playerport.h:48-50` 注释：「列表编辑两条（removeTrack / clearPlaylist……）只覆盖 UI 有的入口；`addTrack` 无 UI 入口，故不进端口。」端口语义理由链：`QFileDialog` 是 `QDialog` 子类，被 ADR 0015 的浮层机制否决（`doc/app-ui-spec.md:524`、§10 注记 `:820`：「『打开文件/目录』仍是界外——这正是 `addTrack` 只有 SDK 面、没有 UI 入口的原因」）；ADR 0018 后果段（`docs/adr/0018-playlist-edit-contract.md:80`）同口径：「它今天的用途是测试造数据」。`PlayerCommandPort` 方法数 17 → 19 不含 `addTrack`（`doc/app-ui-spec.md:818`）。

### 3.3 `TrackInfo::id` 在加入路径上的派生时机

**【已证实】** id 的唯一产生点是 `probeMusicFile()`（`sdk/MusicPlayList.cpp:905-907`）：

```cpp
// 身份键的唯一产生点（ADR 0014）：addMusic / addMusicWithNotify / URL 直通三条入口
// 都经过这里，归一化只算这一次，下游（MusicIndex → TrackInfo::id）原样传递。
fileProperties.musicId = deriveMusicId(musicPath);
```

`addTrack` → `addTrackSync` → `addMusicInternal`（`:1061-1064`）→ `probeMusicFile` 同一 choke point ⇒ **加入即有 id**（探测在入列前同步完成，条目成功落列时 `musicId` 已填好；探测失败条目不入列，自然无 id）。归一化口径：Windows 宽字符绝对化 → 词法归一（消 `.`/`..`，盘符并入前缀）→ 分隔符统一 `/` → `towlower` 折叠；URL 原样返回（`deriveMusicId`，`sdk/MusicPlayList.cpp:253-304`）。公开注释与「不保证列表内唯一」的边界见 `sdk/include/soundbridge/player.h:18-22`（ADR 0014）。

---

## 4. 格式过滤

### 4.1 注册扩展名清单

**【已证实】** 两份清单，分工不同：

- **扫描白名单** `defaultExtractorMap`（`sdk/extractor/ExtractorHelper.hpp:32-44`）：`.wav .aac .mp3 .flac .m4a .ogg .aiff .asf .ape .mkv .wma` 共 **11 项**。注释写明它是「受支持格式的唯一真源」，人读版 `doc/format-support.md`，与注册表的一致性由 `test_extractor.cpp` 用例锁定（`:924-934`）。
- **工厂注册表**（`sdk/extractor/ExtractorFactory.cpp:334-348`）：上述 11 项全部 `REGISTER_EXTRACTOR_WITH_SNIFF`，另加 `.wma`（复用 ASFExtractor，无 sniff 宏）与 `.m3u8`（HlsExtractor，**不进** defaultExtractorMap——本地扫描白名单不动，`ExtractorFactory.cpp:345-348`）。

**【已证实】** 目录扫描的预过滤：`recursiveFileSearch`（`sdk/extractor/FileSearch.cpp:26-32`）按 `iter->path().extension().string()` 在 `defaultExtractorMap` 里查找，未命中直接跳过。**扩展名匹配是大小写敏感的字符串查找**（map key 全小写，`extension()` 保留文件系统原样大小写）⇒ `Music.WAV` 不会进扫描结果，也不会有任何日志。这是目录扫描路径的一个已证实事实。

### 4.2 magic sniff 行为

**【已证实】** `sniffExtensionByMagic`（`sdk/extractor/ExtractorFactory.cpp:65-117`）读头 16 字节，按序匹配：RIFF+`WAVE`→`.wav`；FORM+`AIFF/AIFC`→`.aiff`；`fLaC`→`.flac`；`OggS`→`.ogg`；`ID3`→`.mp3`；`MAC `→`.ape`；EBML→`.mkv`；`0xFF 0xFx`（ADTS）→`.aac`；ASF GUID→`.asf`；`ftyp`→`.m4a`；`#!AMR`→`.amr`（`.amr` 未注册，sniff 命中后 lookup 落空仍拒绝）。

调用侧（`createExtractor`，`:234-305`，扫描路径 `enableSniff=true`，`MusicPlayList.cpp:991`）：

1. 扩展名已注册且构造成功 → 直接用；
2. 扩展名已注册但头坏了 → 一次魔数回退，「命中即用、不递归」（规格 5.4 H4，`:246-263`）；
3. 扩展名未注册 → 先魔数 sniff，命中注册项即用（`:273-281`）；再退到逐条目的自定义 `sniffer`（`:283-301`）；全失败才拒绝。

### 4.3 不可解码路径的拒绝方式

**【已证实】** 拒绝的唯一出口是 `createExtractor` 返回 `nullptr`（`finalizeExtractor` `:159-179`：`initCheck() != OK` 或 spec 无效 → 释放并拒绝；`allowEmptySpec` 只给测试替身）。错误码按「扩展名是否注册」二分（`sdk/MusicPlayList.cpp:985-999`）：注册过但被拒 → `ExtractorInitFailed`（detail `extractor rejected the file header`）；未注册且魔数认不出 → `ExtractorUnsupported`（detail `createExtractor returned nullptr`）。文件打不开 → `FileOpenFailed`（`:975-983`，detail 按句柄耗尽 / 权限 / 找不到分级，#278）。

回调路径：`insertProbedTrack` 失败分支（`:1033-1041`）→ `reportError`（`:1787-1806`）→ `PlayerCallbacks::onError(code, detail, trackIndex, path, traceId)`（`sdk/include/soundbridge/player.h:45-47`）。`trackIndex`：扫描路径（非 userInitiated）= 当时 size（`sdk/MusicPlayList.cpp:1030-1031`），但受降噪门槛约束——已有当前曲目时扫描失败**不逐文件报错**（`:1804`，汇总替代）；显式命令（`addTrack`）恒 `index == -1` 且必报。

### 4.4 UI 层与 SDK 的分工现状

**【已证实】** `app/` 全目录 grep：无任何扩展名白名单 / 过滤代码（命中仅 `setSelectionMode` 两处，与过滤无关）。分工现状：目录扫描的过滤**完全在 SDK**（FileSearch 白名单预过滤 + 工厂 sniff 兜底）；单文件 `addTrack` **无白名单**，任何路径都进 `probeMusicFile` 由工厂裁决。若 UI 层将来做拖放白名单，SDK 侧的等价能力是 `ExtractorFactory::isSupportedExtension()`（`ExtractorFactory.cpp:307-316`）与 `registeredExtensions()`（`:318-331`），但两者当前**均无 app 侧调用点**（仅 SDK 测试使用）。

---

## 5. QSettings 读写点

### 5.1 代码实况全表

**【已证实】** 组织名/应用名：`app/main.cpp:106-107`（`SoundBridge` / `SoundBridge`）。生产代码中 `QSettings` 写盘点共 4 处（`app/mainwindow.cpp`，另见 `:88-94` `warnIfSettingsWriteFailed` 的静默失败告警约定）：

| 函数（行号） | 时机 | 读写内容 |
|---|---|---|
| `restoreWindowState()` `:515-569` | 构造期（`:179`） | 读全部 7 键：`window/geometry`（`:518`）、`window/maximized`（`:519`）、`playback/auto_skip_on_error`（`:520`）、`playback/mode`（`:521-523`，**读后回写修正值**）、`playback/volume`（`:534-540`，越界钳制 + 脏值回写）、`playback/muted`（`:541`）、`library/favorites`（`:548-553`，空串丢弃、悬挂条目保留） |
| `persistWindowState()` `:571-582` | `closeEvent`（`:621-625`） | 写全部 7 键（`:574-580`） |
| `persistVolumeState()` `:584-590` | 音量/静音变更后**去抖 400 ms**（定时器 `:160-163`，`QTimer` singleShot） | 写 `playback/volume` + `playback/muted` |
| `btn_favorite_clicked()` `:644-659` | 收藏 toggle **立即写**（`:654-657`，注释引规格 §6.1「低频、点了就存住」） | 写 `library/favorites`（`favoritesToList` 整体覆写，无增量键） |

测试侧另有 pid 化隔离（`app/tests/AppUiTests.cpp:1728-1734` `QSettings::setDefaultFormat(IniFormat)` + `setPath`），非生产路径。

### 5.2 与 §6.1 键表的逐键核对

**【已证实】** `doc/app-ui-spec.md` §6.1 键表（`:326-339`）为 **7 键**：`window/geometry`、`window/maximized`、`playback/auto_skip_on_error`、`playback/mode`、`playback/volume`、`playback/muted`、`library/favorites`。代码实况与表格逐键、逐默认值、逐回退口径一致：

- 三命名区：`window/*`（2 键）、`playback/*`（4 键）、`library/*`（1 键）——与 §6.1 注记（`:343-348`）及 `app/AGENTS.md:20` 的三分区口径一致；代码中不存在三个区之外的键。
- 三档写入时机：closeEvent 统一兜底 / 音量静音去抖 400 ms / 收藏即写——与 §6.1 注记第 2 条逐档一致；「模式回写修正值」是表内登记的运行期写例外（`:523`）。
- `QSettings::status()` 检查 + Warning 日志、不弹窗（`:88-94`），与注记第 4 条一致。

**偏差记录**：票面（#376）表述「8 键」，而 §6.1 现行表格与代码实况均为 **7 键**——票面口径与规格 / 代码不符，本表按 7 键记录。**【已证实】**（票面文本与规格文本、代码三方比对）。

`library/*` 区的现有写入模式：仅收藏集合一键，`QStringList` 每次整体覆写（toggle 即写 + closeEvent 兜底），无子键、无增量、无 schema 版本键（注记第 4 条：形态变化时再加 `schema/version`）。

---

## 6. 窗口接收面

### 6.1 拖放相关代码现状

**【已证实】** `app/` 全目录 grep `setAcceptDrops|acceptDrops|dragEnterEvent|dropEvent|dragMoveEvent|dragDropMode|setDragEnabled`：**零命中**。即：

- `MainWindow`（`QMainWindow` 子类）从未调用 `setAcceptDrops(true)`；也无任何 drag/drop 事件处理器重写。Qt 中 `QWidget::acceptDrops()` 默认为 `false`，未开启的 widget 不接收拖放事件（`dragEnterEvent` 默认 ignore）⇒ 文件拖到主窗口上默认**无任何响应**。**【文档推断】**（Qt 文档事实：`setAcceptDrops(false)` 是默认态；未运行验证）。
- `setWindowFlags(Qt::Window)`（`applyWindowPolicy`，`app/mainwindow.cpp:507-513`；规格 §6.2 `doc/app-ui-spec.md:352`）只设窗口类型，不改变拖放接收面——`Qt::Window` flag 与 `acceptDrops` 无交互。**【文档推断】**。
- 两个列表均未启用任何内建拖放属性：
  - 主列表 `mListWidget`：`app/mainwindow.cpp:258` `new QListWidget()`，`:263` 仅 `setSelectionMode(SingleSelection)`；
  - 面板列表 `mPanelList`：`app/popuppanel.cpp:210-216`（`PlaylistPopup` 构造，`objectName = "mPanelList"`），仅 `setUniformItemSizes / setSelectionMode / setHorizontalScrollBarPolicy / setTextElideMode`。

`QListWidget` 继承 `QAbstractItemView`，`dragDropMode` 默认 `NoDragDrop`、`setDragEnabled` 默认 `false` ⇒ 两个列表对文件 / 条目拖放均无内建接收。**【文档推断】**（Qt 文档事实，未运行验证）。

### 6.2 规格侧对应状态

**【已证实】** 「打开文件/目录、**拖放**、曲库扫描策略与排序」在 §10 界外清单（`doc/app-ui-spec.md:801`），2026-11-22 注记（`:819`）明确「重排、搜索、**拖放**、多选仍属界外」。即拖放是本图（#374）要新开的能力，现状接收面为零是规格内的一致状态，不是缺口。

---

## 7. 对三张裁决票的事实输入摘要

- **交互机制票**（#377）：接收面现状零（§6）；列表增量插入语义由扫描链定义（§1.2），单文件加入若走 `addTrack` 则复用同一插入点 `insertProbedTrack`（含空列表首发设为当前）；拖放白名单若做在 UI，SDK 有 `isSupportedExtension` 可用但无现成调用点（§4.4）。
- **曲库根配置票**（#378）：硬编码的注入缝已在（`AppUiPorts::musicDirectory`，空即现状）；portable 态硬编码与包内 `music/` 不重合是可运行复核的事实缺口（§2.2）；portable 路径策略在 §10 界外清单内（`:808`），改口径需先动 §10。
- **端口扩展票**（#379）：`addTrack` 进端口 = `PlayerCommandPort` 19 → 20；现状 19 方法（`app/playerport.h:51-76`），不进端口的理由（无 UI 入口 + ADR 0015 否决 `QFileDialog`）一旦被 #374 推翻即自动失效；`id` 加入即有（§3.3），收藏按 id 判定（§5）可直接复用于拖入文件。

---

## 附：取证命令留痕

- `gh issue view 376`（票面全文，覆盖六项与「8 键」口径）。
- 全部结论出自静态阅读：`app/mainwindow.cpp`、`app/mainwindow.h`、`app/playerport.h`、`app/playercontroller.cpp`、`app/popuppanel.cpp`、`app/main.cpp`、`sdk/include/soundbridge/player.h`、`sdk/player_impl.cpp`、`sdk/MusicPlayer.cpp`、`sdk/MusicPlayList.cpp/h`、`sdk/ScanExecutor.h`、`sdk/extractor/ExtractorFactory.cpp`、`sdk/extractor/ExtractorHelper.hpp`、`sdk/extractor/FileSearch.cpp`、`CMakeLists.txt`、`cmake/package_portable*.cmake`、`doc/app-ui-spec.md`、`docs/adr/0014/0015/0016/0018/0021/0022`。
- grep 关键词：`QSettings`、`setAcceptDrops|dragEnterEvent|dropEvent|dragDropMode|setDragEnabled`、`scanSongs|musicDirectory|applicationDirPath`、`addMusicDirectory|addTrack|deriveMusicId|kScanInsertOutstandingMax|ScanRequest`。
