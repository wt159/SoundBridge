# 零结果扫描的终态钩子与各候选改动面（时点事实）

> 研究票 [#510](https://github.com/wt159/SoundBridge/issues/510)，地图 [#509](https://github.com/wt159/SoundBridge/issues/509)「扫描终态的可判性与零结果反馈」。
> **时点快照**：2026-12-12，基线 master `c7fedaee782952c2d3d32bf7bcaced8edcd177d7`；快照分支 `research/scan-terminal-observability`。
> 行号为时点值，**与源码冲突以源码为准**。本文件只记事实与代价，不含产品裁决。
> 量测方式：临时探针 `build/research_probe/Probe510.cpp` / `Probe510b.cpp` / `Probe510c.cpp`（不入版本控制，链接 `build/` 下同一份 `libsdk.a`，只调公开 `soundbridge::Player`）。`sdk/`、`app/` 零改动。

## 摘要（先读这条，它与票面的一处前提相反）

`_updateList` 的门禁 **`m_musicListProperties.size() > 0` 判的是「列表非空」，不是「本次扫描产出非空」**（`sdk/MusicPlayList.cpp:1330`）。因此：

- **列表非空时，零结果扫描今天就已经发一次 `onPlaylistChanged`**（载荷 = 当前列表，探针实测 1 帧，见 §6）。
- 唯一真正静默的档是**「列表为空 + 扫描产出 0」**——即首次扫描空目录、清空后扫空目录、以及无效根路径。

票面「零文件目录全程零回调」在「列表非空」的前提下**不成立**；它只在空列表前提下成立。这一处更正直接改变候选 (c) 的增量：**(c) 的全部新增行为只是「空列表上扫描完成 → 发一帧 `[]`」**，非空列表行为一字不变。

## 1. `_updateList` 门禁的完整语义

### 1.1 两个发布函数

| 函数 | 门禁 | 位置 | 调用点 |
|---|---|---|---|
| `publishPlaylist()` | **无门禁**（无条件 `m_callback->updateMusicList(...)`） | `sdk/MusicPlayList.cpp:743-746` | `addTrackSync` `:1191`、`removeTrackSync` `:1235`、`clearPlaylistSync` `:1289` |
| `_updateList()` | **`if (m_musicListProperties.size() > 0)`** | `sdk/MusicPlayList.cpp:1328-1333` | `updateList()` 公开入口 `:439-442`；`maybeFinishScan` `:1168` |

- 全仓 `m_callback->updateMusicList(...)` **只有两处实体调用**：`:745`、`:1331`（`grep -rn "updateMusicList" sdk/ app/ | grep -v 3rdparty` 的 2 个 `m_callback->` 命中）。票面说的「441 与 1168」是 `_updateList` 的**调用点**，其真实发布点统一落到 `:1331`。
- `updateList()`（`MusicPlayList.h:251`）在生产路径**无调用者**，唯一调用者是测试 `sdk/test/unit/test_scan_thread.cpp:345`（用它在控制队列上占位）。生产里 `_updateList` 只从 `maybeFinishScan:1168` 进入。
- 下游 `MusicPlayer::Impl::updateMusicList`（`sdk/MusicPlayer.cpp:1107-1129`）**立即**重建 `m_musicListIndex` 并 `m_listener->onMusicPlayerMusicListChanged(...)`（`:1128`），**无去抖、无延迟**（旧的 `m_pendingAdd` 去抖已在重构中消失；契约 `doc/player-state-contract.md:72` 的注记描述的是旧实现）。探针实测：`addTrack` 的帧在 9 ms 内到达，静置 2 s 无迟到帧（`out510b.txt:3-5`）。

### 1.2 为什么 `clearPlaylist()` 能发 `onPlaylistChanged([])` 而零结果扫描不能

| | `clearPlaylist` | 零结果扫描 |
|---|---|---|
| 入口 | `clearPlaylistSync`（`:1268-1291`） | `maybeFinishScan`（`:1147-1169`） |
| 发布函数 | `publishPlaylist()` `:1289` → **无条件** | `_updateList()` `:1168` → **`size()>0`** `:1330` |
| 空列表时 | 幂等丢弃、**零回调**（`:1276-1279`，探针 §6 场景 H 实测 0 帧） | 门禁挡住、**零回调**（探针 §6 场景 A/B 实测 0 帧） |

差异不是语义选择而是**两个不同的发布函数**：清空走无门禁的那一个，扫描终态走有门禁的那一个。而门禁在列表非空时**不生效**——这正是 §6 里「非空列表 + 零结果仍发帧」的成因。

## 2. 扫描线程的终态点：**不存在「所有扫描都必经的一行」**

`runScanRequest`（`sdk/MusicPlayList.cpp:1068-1101`）的两条取消出口都在收尾块之前 `return`：

```cpp
1068  void MusicPlayList::runScanRequest(const std::weak_ptr<MusicPlayList> &weakSelf,
1069                                     const std::shared_ptr<ScanRequest> &request)
1070  {
1071      const std::vector<std::string> paths = recursiveFileSearch(request->rootPath);
1072      for (size_t i = 0; i < paths.size(); ++i) {
1073          // 取消检查在**每个文件边界**（决策 6）……
1075          if (request->cancelled.load(std::memory_order_acquire)) {
1076              return;                       // ← 出口 1：取消，不经收尾
1077          }
...
1087              if (request->cancelled.load(std::memory_order_acquire)) {
1088                  return;                   // ← 出口 2：取消（背压等待返回），不经收尾
1089              }
...
1095      {
1096          std::lock_guard<std::mutex> lock(request->mutex);
1097          request->scanFinished = true;      // ← 只有「走完循环」才到这里
1098      }
1100      postScanResultsReady(weakSelf, request);
1101  }
```

控制线程侧的收尾漏斗 `maybeFinishScan`（`:1147-1169`）：

```cpp
1147  void MusicPlayList::maybeFinishScan(const std::shared_ptr<ScanRequest> &request)
1148  {
1154      if (!finished || request->pending.load(...) != 0) { return; }      // 多次进入，未完成即返
1157      if (request->cancelled.load(...) || !isCurrentScan(request)) { return; }  // 取消/换代即返，零回调
1162      if (request->summaryReported) { return; }                          // 一次性闩
1165      request->summaryReported = true;
1167      reportScanSummaryFor(request);
1168      _updateList();                                                     // ← 正常完成才到这里
1169  }
```

结论（逐条）：

- **扫描执行体没有「所有扫描必经」的一行**：取消路径在 `:1076` / `:1088` 提前返回，`scanFinished`（`:1097`）只有正常走完循环才置位。
- **`maybeFinishScan` 不是「一行」而是「一个函数 + 三道早退」**：它被 `onScanResultsReady`（`:1143`）每轮调用一次，取消/换代在 `:1157` 静默返回（ADR 0021 决策 6「清空胜」= 取消零回调，注释 `:384-385`、`:1166`）。
- 因此「最小契约变更的唯一挂点」**不是一个现成行**：可选的挂点是 `:1167-1168` 之间（正常完成，1 行插入，但**取消永不通知**）、或 `:1157` 之前（需自带 `once` 闩 + 判定 `cancelled`，改动 ≥3 行，且与「取消零回调」的既有决策冲突，须先改 ADR 0021 决策 6）。
- 另有第三条不可忽略的事实：`ScanExecutor` 对**尚未开始的旧作业直接丢弃**（`sdk/ScanExecutor.h:21-24` 注释 + `submit` 语义），即「后者胜」时旧 job 连闭包体都不执行——**连「任务闭包结束」都不是所有提交过的扫描必经的点**。

## 3. 新增一个纯虚回调的外溢清单（grep 实测，非估计）

### 3.1 实现者（3 个类，全仓）

```
$ grep -rn "public soundbridge::PlayerCallbacks" --include=*.h --include=*.hpp --include=*.cpp app sdk
app/playercontroller.h:11:                        public soundbridge::PlayerCallbacks,
sdk/test/mocks/PlayerMocks.hpp:11:class MockPlayerCallbacks : public soundbridge::PlayerCallbacks {
sdk/test/TestSdkSuite.cpp:64:struct PublicPlayerProbe : public soundbridge::PlayerCallbacks {
$ grep -rl ... | wc -l
3
```

### 3.2 编译失败处数（实测）

把 `sdk/include/soundbridge/player.h` 复制到 `build/research_probe/mirror/include/soundbridge/` 并插入一条纯虚 `onScanFinished(int,int)`，用同一套 `-I` 编译真实 TU：

| TU | 结果 | 原因 |
|---|---|---|
| `app/mainwindow.cpp`（`new PlayerController` @ `:1265`） | **1 处**：`invalid new-expression of abstract class type 'PlayerController'`（实测原文） | 唯一的生产构造点 |
| `app/playercontroller.cpp` | **0 错误**（实测 exit=0） | 抽象类可定义成员；vtable 缺槽由 `__cxa_pure_virtual` 补 |
| `sdk/test/unit/test_mock_publish_order.cpp` | 1 类 × 5 处实例化 → **该 TU 报错** | 报错文本见下 |
| `sdk/test/unit/test_player.cpp` | 11 处实例化 → 报错 | `grep -c MockPlayerCallbacks` = 11 |
| `sdk/test/unit/test_player_integration.cpp` | 21 处实例化 → 报错 | = 21 |
| `sdk/test/unit/test_scan_thread.cpp` / `test_switch_pending.cpp` | **0 错误** | 只 include 头、不实例化（`grep -c` = 0） |
| `sdk/test/TestSdkSuite.cpp` | **4 处错误**（`:439/498/542/592`，实测原文 `cannot declare variable 'probe' to be of abstract type '{anonymous}::PublicPlayerProbe'`） | `PublicPlayerProbe probe;` ×4 |

**复现注意**：`sdk/test/TestSdkSuite.cpp:1` 与 `sdk/test/mocks/PlayerMocks.hpp:4` 都用 `#include "../include/soundbridge/player.h"` 这种相对跳转，最终解析到**同一个** `sdk/include/soundbridge/player.h`；只把改过的头塞进 `-I` 第一顺位**不会**生效（实测：镜像 `-I` 下 TestSdkSuite 编译 0 错误，换成镜像目录树 `mirror2/test/` + `mirror2/include/` 后立刻报 4 处）。

实测报错样本（`mirror/tu.cpp`，包含 `PlayerMocks.hpp` + 实例化）：

```
error: cannot declare variable 'c' to be of abstract type 'MockPlayerCallbacks'
note:   because the following virtual functions are pure within 'MockPlayerCallbacks':
note:   virtual void soundbridge::PlayerCallbacks::onScanFinished(int, int)
```

**汇总：需要改的实现类 3 个；不修就报错的 TU 5 个、报错点 8 处**（`app/mainwindow.cpp` ×1、`TestSdkSuite.cpp` ×4、`test_player.cpp` / `test_player_integration.cpp` / `test_mock_publish_order.cpp` 各 ≥1）；另有 2 个 TU include 了 mock 头但不实例化（不报错，但语义上须补）。改完 3 个类后编译面归零，**报错点数不是修改点数**——不要在票里把「21 处实例化」当工作量。

### 3.3 需要改的文档

| 文档 | 节 | 为什么 |
|---|---|---|
| `doc/player-state-contract.md` | §3.1 承诺表（`:57-70`，尤其「频率」「顺序（其他）」两行） | 新回调的线程/顺序/频率/一次性必须入表；`:64` 的「`onPlaylistChanged` 先于扫描引发的 `onTrackChanged`」已被 `:72` 注记为实测相反，新回调的位次不能踩进去 |
| 同上 | §4 控制命令表「无效输入」行（`:96`：「空目录扫描 → 空操作或既有扫描汇总，不新增错误码」） | 加回调后「空操作」不再成立 |
| 同上 | §10.2 `player.h` 建议注释文本（`:357-365`） | 公开头注释块 |
| `doc/app-ui-spec.md` | §8.10 末尾（`:905`：「`PlayerCallbacks` 无扫描完成/成功汇总信号……UI 无法得知扫描何时结束。若将来需要排队或进度，须先扩 SDK 回调面」） | 这句是**明确写着「先扩回调面」**的接口约定，扩了必须改它 |
| `doc/app-ui-spec.md` | §8.10「已知代价」与 §9.7.2 的 `UI-LIB1`–`UI-LIB11` | 是否新增「零结果」判据由 #511 裁，本票只登记位置 |

### 3.4 ABI

`PlayerCallbacks` 加纯虚 → **vtable 槽位变化 = ABI 破坏**，`SOUNDBRIDGE_ABI_VERSION` 必须 2 → 3（`sdk/include/soundbridge/version.h:9`）。这条与 (b) 的结论相反，是 #511 的关键分野。

## 4. `Player` 公开面的非虚查询与 ABI

### 4.1 现有 `const` 成员（11 个，全部非虚）

`trackCount()` `:69`、`state()` `:85`、`duration()` `:86`、`position()` `:87`、`currentTrackName()` `:88`、`trackDuration(int)` `:96`、`trackDirectory(int)` `:104`、`playbackMode()` `:108`、`autoSkipOnError()` `:110`、`volume()` `:118`、`muted()` `:120`（`sdk/include/soundbridge/player.h`）。

- **没有一个表达「扫描状态」**：既无 in-flight、无代数、无最后结果。`trackCount()` 只能证明「列表里有东西」，对「扫描完了但 0 个文件」与「扫描还在跑」给出同一个读数（0）。
- 除 `trackCount()` 外其余 10 个都与扫描终态无关，**无可复用者**。

### 4.2 加非虚成员是否动 vtable：**不动**

`Player` 形态：无虚成员、析构非虚（`player.h:53`；`sdk/player_impl.cpp:281` `Player::~Player() = default;`）、唯一数据成员 `std::unique_ptr<Impl> m_impl`（`player.h:123-124`）。新增一个非虚成员函数 = 新增一个导出符号，**不改对象大小、不改 vtable（本来就没有）、不改既有符号修饰名**，与 ADR 0018 先例（加 3 个方法仍 ABI 2，`docs/adr/0018-playlist-edit-contract.md:72`）同形。代价只落在 `Player::Impl`（私有、不完整类型，布局变化对外不可见）。

### 4.3 `SOUNDBRIDGE_ABI_VERSION` 的运行时校验点：**0 个**

```
$ grep -rn --include=*.h --include=*.hpp --include=*.cpp --include=*.txt --include=*.cmake "abiVersion" . | grep -v 3rdparty
./sdk/include/soundbridge/version.h:30:inline int abiVersion()
```

`SOUNDBRIDGE_ABI_VERSION` 的全部代码命中只有 `version.h:9`（`#define ... 2`）与 `version.h:32`（`abiVersion()` 的 `return`）。**没有任何比较、断言、`static_assert`、加载期校验或 CMake 检查**；`abiVersion()` 本身也**零调用者**。即：升版号是**纯文档行为**，运行时不会拦任何东西，也不会因为忘升而报错。旧记录里「零消费」的说法**核实为真**。

## 5. 扫描是否递归 / 跟随符号链接 / 跳过隐藏

遍历实现：`sdk/extractor/FileSearch.cpp`。

| 问题 | 事实 | 决定性位置 |
|---|---|---|
| 递归子目录 | **是** | `FileSearch.cpp:23` `fs::recursive_directory_iterator iter(rootPath);` |
| 跟随符号链接 / 目录联接 | **否**（实测：Windows junction 不被进入，联接目标的曲目 0 条） | `:23` 默认构造 ⇒ `symlink_option::none`；探针 §6 场景 J |
| 跳过隐藏项 | **否**（实测 `.hidden.wav` 被扫描入列） | `:29-35` 只做 `is_regular_file` + 扩展名白名单（`normalizeExtractorExtension` + `extractorMap`），无任何 dot-前缀/隐藏属性过滤 |
| 无效根 | 返回空 vector，不报错 | `:18-21`（`!exists || !is_directory` → `return fileVec;`，仅 `LOG_FATAL`） |

**⇒ 候选 (d) 在这条上被判死**：非递归探测会把「只含子目录的文件夹」判成空（实测 `nested/sub/deep.wav` 能被 SDK 扫到，探针 §6 场景 D），文案就成了假陈述；而要让探测与 SDK 一致就必须自己递归 —— 那正是 ADR 0021 从 UI 线程移走的那段遍历（`doc/app-ui-spec.md:902`：「UI 线程**只做单层 stat**，不递归遍历」，`:903`「目录内容**不预筛**（不遍历即无从预筛）」）。两条路都撞墙。

补充：`recursiveFileSearch` **不判断文件是否可播**，能否入列还取决于逐文件探测（`probeMusicFile`，`MusicPlayList.cpp:894-1019`）。所以「目录里有 3 个 `.flac` 但全部头坏」也是零结果——(d) 连「有受支持扩展名的文件」都不够。

## 6. 非空扫描的帧数与粒度（探针实测）

探针 `Probe510b`，`build/research_probe/out510b.txt`（真实 `libsdk.a`，公开 API）：

| 场景 | 命令 | 观测到的回调 |
|---|---|---|
| 1 | `addTrack(1 个文件)`，列表空 | `LIST(1)` + `TRACK(0)` + `DUR`，同一毫秒；静置 2 s **无迟到帧** |
| 2 | **非空列表** + 扫描**空目录** | **`LIST(size=1)` 恰 1 帧** ← 门禁因列表非空而放行 |
| 3 | **非空列表** + 扫描**只有 readme.txt 的目录** | **`LIST(size=1)` 恰 1 帧** |
| 4 | 非空列表 + 扫描 **3 个 wav** | **`LIST(size=4)` 恰 1 帧**（不是 3 帧） |
| 5 | `clearPlaylist`（非空→空） | `LIST(0)` + `STATE(Stopped)` |
| 6 | **空列表** + 扫描**空目录** | **0 帧** |
| 7 | 空列表 + 扫描 3 个 wav | `TRACK(0)` + `DUR` → `LIST(3)`（**先 TC 后 PL**，与契约 `:64` 的表文相反、与 `:72` 注记的实测一致） |
| 8 | 空列表 + **不存在的根** | **0 帧**（`FileSearch.cpp:18-21` 静默返回空） |
| D | 只含子目录 `nested/sub/deep.wav` | 1 帧，`trackCount=1` → 递归为真 |
| E | 只有 `.hidden.wav` | 1 帧，`trackCount` 递增 → 不跳隐藏 |
| J | 含 junction 指向的目录 | `trackCount=0`、0 帧 → 不跟随联接 |

**插入粒度 = 「整次扫描一次」**：`insertProbedTrack`（`:1023-1059`）**不发布列表**，只在首条入列时 `putMusicPlayListCurBuf`（`:1051-1056`，触发 `onTrackChanged`）；列表帧只在 `maybeFinishScan:1168` 发一次。现有断言已锁死这点：`sdk/test/unit/test_scan_thread.cpp:263` `CHECK(callback.publishCount.load() == 1)`（5 文件扫描）。

### 判据式表述（可直接引用的那一句）

> **一次扫描结束后必然有 `onPlaylistChanged`，当且仅当扫描结束时列表非空**；空列表上产出 0 条的唯一情形（空目录/无效根/全部拒绝）**零回调**。零结果本身不是静默的判据，**列表是否为空才是**。

（推论：`onPlaylistChanged` 无法用于「这次扫描是否产出 0 条」——非空列表时零结果与有产出的帧只在载荷内容上不同，而这与「用户刚 addTrack 一帧」的载荷也无差别：帧不可归因。）

## 7. 五候选表（回填）

| 候选 | 需要什么 | 最小改动面（行级） | 外溢（逐项数） | 风险 | 判死 |
|---|---|---|---|---|---|
| **(a) 新增纯虚 `onScanFinished`** | `PlayerCallbacks` 加一条纯虚 + 一个发布点 | `player.h:44` 后**加 1 行**声明；`MusicPlayList.cpp:1167-1168` 之间**加 1 行**发布（或在 `:1157` 前加，改 ≥3 行且须先改 ADR 0021 决策 6） | 实现类 **3**（`app/playercontroller.h:56-63`+`.cpp`、`PlayerMocks.hpp:11`、`TestSdkSuite.cpp:64`）；不修则报错 TU **5**、报错点 **8**（`app/mainwindow.cpp:1265`、`TestSdkSuite.cpp:439/498/542/592`、`test_player.cpp`、`test_player_integration.cpp`、`test_mock_publish_order.cpp`）；include 但不实例化 TU **2**；文档 **4 处**（contract §3.1/§4 行/§10.2 + app-ui-spec §8.10:905）；**ABI 2→3** | 破所有外部实现者；「取消是否也通知」必须显式裁（现行为是零回调，`MusicPlayList.cpp:1157,1166`）；回调内禁控制命令，回投线程语义要写死 | **否**（唯一能给「扫描结束」以独立事件的形态） |
| **(b) 新增非虚查询 + 复用既有事件** | `Player` 加一个 `const` 非虚（如 `scanInFlight()` / `lastScanFinishedSeq()`） | `player.h` **+1 行**声明；`player_impl.cpp` **+1 行**转发 + `Impl` **+1 行**；`PlayerCallbacksAdapter` 记状态 **+2~4 行** | SDK 侧 3 文件 ≈4 行；app 侧端口 `app/playerport.h` **+1 纯虚**（20→21）⇒ 实现类 **2** 都要改（`app/playercontroller.h/.cpp`、`app/tests/FakeCommandPort.hpp`）；文档 **3 处**（contract §4.3/§4.4 先例式新增一节 + §3.2 + app-ui-spec §8.10:905）；**ABI 保持 2**（ADR 0018 先例） | **没有事件可复用**：零结果时既无 `onError`（`:847-849` 空汇总直接 return）也无 `onPlaylistChanged`，只能轮询 ⇒ 撞契约 `doc/player-state-contract.md:251` 已否决的「时点不可知、UI 只能轮询」与 `UI-S12`；`PlayerCommandPort` 加虚函数是 app 层破坏面 | **否，但「复用既有事件」这半边不成立**——只剩轮询 |
| **(c) 放开 `_updateList` 的 `size()>0` 门禁** | 一行条件改动 | `MusicPlayList.cpp:1330` **删/改 1 行**（`if (m_musicListProperties.size() > 0)` → 无条件） | 编译点 **0**；现有断言 **0 条会失败**（唯一相关测试 `test_playlist.cpp:515`「updateList with empty playlist does not call callback」**只 `REQUIRE(getMusicCount()==0)`、根本没调 updateList、也没断回调**，是空转测试，只会变成名字撒谎）；文档 **1~2 处**（contract `:96` 无效输入行、§3.1 频率行） | 见 §8：**不重置列表内容**，但会多一次 app 全量重建；空帧语义被扩义；`cancelScan` 路径仍静默（`:1157`），所以 (c) 只让「正常完成的空结果」可观测，**取消仍不可观测** | **否**（成本最低，但增量只在空列表档） |
| **(d) 应用侧目录探测（零契约变更）** | UI 侧 `readdir` 判「有没有文件」 | 约 15~30 行（`app/mainwindow.cpp` 新静态 helper + 在 `restartLibraryScan`/`scanLibraryRoot` 调用点埋标记） | 编译点 0；测试替身 0；文档 0 | **已被 §5 判死**：扫描递归（`FileSearch.cpp:23`）⇒ 非递归探测把「只含子目录」误判为空（文案成假陈述）；若递归则违背 `app-ui-spec.md:902-903` 的「UI 线程零递归遍历」；且扩展名白名单与逐文件探测结果（头坏/不支持）都不可预判 | **是**（决定性行号 `FileSearch.cpp:23`） |
| **(e) 关门（维持沉默）** | 零 | **0** | 0 | 残余继续挂账：空列表 + 零结果这一档**今天完全不可判**（探针场景 A/B/6/8 全 0 帧） | 不适用（无改动） |

## 8. 三个必须回答的问题

### 8.1 (c) 放开 `_updateList` 门禁后，会不会把 `Open files` / 拖入加进来的曲目**重置**？

**不会重置列表内容。** 发布的是**当前** `m_musicListProperties` 的镜像（`:1331` 传活引用，`MusicPlayer.cpp:1114-1127` 逐条拷贝成 `MusicIndex`），列表本体在 `insertProbedTrack`（`:1043-1056`）之外没有任何清空动作；`_updateList` 只读。探针场景 C 直接验证了这个前提：`addTrack` 一条用户曲目后扫空目录，`trackCount` 保持 1、`trackDuration(0)` 保持 200 ms，且**今天就已经收到一帧 `LIST(size=1)`**（因为列表非空，门禁本来就放行）——载荷里就是用户那条曲目。所以 (c) 对「非空列表」是**零行为变化**，对「空列表」发布的是 `[]`，也无内容可重置。

**但会丢 UI 状态、会有一次多余重建**：app 侧 `onPlaylistChanged` 是**全量重建**（`app/playercontroller.cpp:247-270` 整体替换 `playlist/trackIds/...` 后 `publishViewState()`；呈现层 `doc/app-ui-spec.md:307`：「全量重建（`clear()` + 逐项 `addItem`）；重建期间禁用重绘」）。契约自己也把这条列为已知代价（`doc/player-state-contract.md:251`：「重发 `onPlaylistChanged`（app 侧是全量重建，播放期闪动并丢滚动/选中）」，属**已否决**的替代路径）。所以：**列表不丢数据，但滚动位置与手动选中会丢，且可能闪一帧**——而且这件事**今天已经在非空列表的零结果扫描上发生**（探针场景 2/3），(c) 不会让它变多；(c) 只新增「空列表」那一帧，那里本来就无可丢失的滚动/选中，视觉上等同无变化。

### 8.2 (c) 会不会破坏 §8.10「换根 = `clearPlaylist` → 等空帧 → `addMusicDirectory`」的链式等待？

**不破坏，但污染空帧语义。** 两层事实：

1. **顺序保证**：清空的空帧由 `clearPlaylistSync:1289` 在**清空这条命令内**同步发布，跑在 `WorkQueue` 控制线程上；扫描终态的帧要等扫描线程回投（`postScanResultsReady` → `onScanResultsReady` → `maybeFinishScan`）再排进同一队列。同一串行队列 ⇒ 清空的空帧必然先到，app 的 `mPendingLibraryScan`（`app/mainwindow.cpp:1307-1311`）在那一帧就被消费并清空，之后扫描的帧只当普通帧处理。
2. **不会有多余的空帧抢先**：想让扫描在清空之后发帧，必须 `isCurrentScan(request)` 为真，而 `clearPlaylistSync:1272` 已经 `cancelScan()` 把 `m_scanRequest` 换成 `nullptr`，`maybeFinishScan:1157` 直接返回。探针场景 6/8 也显示空列表 + 零结果是 0 帧，所以今天连「扫描发帧」都不存在。

**真正的代价是语义被扩义**：`onPlaylistChanged([])` 的既有生产者只有「`clearPlaylist`」（`:1289`）与「`removeTrack` 删掉最后一条」（`:1235`），两者都是**列表编辑命令**；(c) 会加入第三个生产者——**扫描完成**。三者载荷完全相同、**接收方无法区分**。后果有两个方向：
- 对 §8.10 现状无害（链只看「第一帧是不是空帧」，且清空帧必然最先）；
- 但对任何「用空帧当扫描完成判据」的未来实现是**反向污染**：用户点一次清空，就会看到一次「扫描完成、零结果」。同理，未来若按空帧切「零结果提示」，链式清空的那一帧也会命中。

一句话：#8.10 的等待**不被破坏**；被污染的是「空帧 ⇒ 清空完成」这一**隐含歧义**，而它今天只是隐含、不是明文契约（契约与 §8.10 都只用它做一次性链式等待）。

### 8.3 取消（ADR 0021 决策 6「清空胜」）在五个候选下都**仍不可观测**

`cancelScan`（`:386-398`）只置位 + 唤醒，`maybeFinishScan:1157` 静默返回，注释 `:1166`「被取消的请求走不到这里：取消是终态命令，零回调」。所以 (a) 若把发布点放在 `:1167-1168` 之间，被取消的扫描照样没有终态事件；(b)(c)(d) 一律没有。要让「取消」也可观测，须先改 ADR 0021 决策 6，不属于本轮任何候选的隐含范围——这是 #511 必须显式裁的一条。

## 9. 探针与复现

- 源码：`build/research_probe/Probe510.cpp`（A/B/C/D/E/F/G/H 场景）、`Probe510b.cpp`（门禁矩阵 + 粒度）、`Probe510c.cpp`（junction）。均不入库。
- 链接：`build/research_probe/link510b.rsp`（由 `build/sdk/test/CMakeFiles/TestSdkSuite.dir/linkLibs.rsp` 改写路径、末尾补 `-lswresample -lavutil -lavcodec -lavformat` 以解静态库顺序）。
- 运行：`PATH=<3rdparty>/bin:<Qt>/bin:<mingw>/bin ./probe510b.exe > run510b.log 2>&1`（Git Bash 直跑 stdout 会被吞，必须重定向）。
- 输出：`build/research_probe/out510.txt`、`out510b.txt`、`out510c.txt`。
- ABI 外溢实验：`build/research_probe/mirror/`（mock TU）、`mirror2/`（TestSdkSuite 的镜像目录树，绕开 `../include` 相对跳转）、`abi510/`（打了纯虚的 player.h 副本）。
- 清理：删 `build/research_probe/tmp510*`（探针自己创建的临时目录与 junction）。

## 10. 会改变 #511 裁决的意外事实（按影响排序）

1. **门禁语义是「列表非空」而非「扫描产出非空」**（`:1330`）。这使 (c) 的增量缩小到「空列表 + 零结果」一档，也使「零结果静默」这个 ticket 标题在非空列表下根本不成立。
2. **帧含 `onPlaylistChanged` 不可归因**：非空列表上「零结果扫描完成」与「用户刚 addTrack」产生同构的一帧（都是把当前列表整体发一次）。任何「看到帧 ⇒ 扫描产出 X」的推断都是错的。
3. **扫描路径的 `onTrackChanged` 早于 `onPlaylistChanged`**（探针场景 7），与契约 §3.1 表文相反（该表已被 `:72` 注记标为实测相反）。新增扫描终态事件若要求「PL 先于 TC」会与实测冲突。
4. **`SOUNDBRIDGE_ABI_VERSION` 零运行时校验**（§4.3）：升版号不产生任何机械保护；(a) 需要 +1 这件事**只能靠人守**，没有任何构建/运行时门禁会提醒。
5. **「所有扫描必经的一行」不存在**（§2）：最小契约变更不是「插一行」，取消路径要么保持静默要么需要改 ADR。`#511` 若假设「一行可挂」，要先纠正。
6. **`ScanExecutor` 会静默丢弃未开始的旧作业**（`ScanExecutor.h:21-24`）：连提交过的扫描任务都可能一次都不执行 ⇒ 任何「每次提交必有一次终态」的契约都做不到，只能承诺「执行过的扫描」。

## 11. 收口后更正（2026-12-12，审计 [#515](https://github.com/wt159/SoundBridge/issues/515)）

> 本节是**事后追加**，§1–§10 一字未动。快照的义务是记「当时的量测」；但下表这一行不只是量测口径问题，它给出的**结论是错的**，留在 master 里会被当成可用依据，故在此显式更正。

**(c) 行的「判死 = 否」不成立。** §7 候选表把「放开 `_updateList` 的 `size() > 0` 门禁」记为「删/改 1 行、编译点 0、现有断言 0 条会失败、文档 1~2 处」，判死列写 **否**（即成本最低、可行）。复核后该判定应反过来：

- 它撞的是**契约层的成文承诺**，不是「文档顺手补一笔」：`doc/player-state-contract.md` §4.1 的「空列表的可观测性」段明写空列表守卫**不放开**，并把命名用例 `updateList with empty playlist does not call callback`（`sdk/test/unit/test_playlist.cpp:515`）列为既有契约；`sdk/MusicPlayList.h:408` 的注释同义（「扫描路径仍走 `_updateList()` 的空列表守卫」）。
- 「现有断言 0 条会失败」技术上成立（该用例确实只 `REQUIRE(getMusicCount()==0)`、不调 `updateList`），但**恰恰因此不等于成本低**：放开守卫会把一条名字正确的契约用例变成名字撒谎的用例，改动面是「用例 + 契约文档 + 头文件意图」，不是「1 行」。**教训：以「没有测试会红」推断「改动便宜」，只在被测行为与承诺一致时成立。**
- 裁决见 [#511](https://github.com/wt159/SoundBridge/issues/511)（关门，ABI 维持 2）；规格落点见 `doc/app-ui-spec.md` §8.13 的 [#509](https://github.com/wt159/SoundBridge/issues/509) 注记。

**顺带更正一处跨文档引用**：`doc/player-state-contract.md` 的同一段把守卫括注成 `MusicPlayList.cpp:564-569`，该区间现在落在 `MusicPlayList::seatingOrder()`（补位序的 `count == 0` 早退）内。守卫的实证位置是 `_updateList():1328-1333`，调用点 `:441`（`updateList()` 经 `asyncRunTask`）与 `:1168`（`maybeFinishScan` 尾部）；契约文档已就地追加更正注记（原文不动）。

