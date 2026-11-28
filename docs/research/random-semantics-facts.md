# 事实核对：Random 语义的全部落点与既有承诺

> 基线：`master @ 21c5233df`（`21c5233df77d8ec6ac5ce32765c93467a6b3c42a`，"Merge pull request #324 from wt159/impl/scan-thread-model"）。
> 取证时点：**2026-11-28**。
> 取证票：GitHub issue [#326](https://github.com/wt159/SoundBridge/issues/326)（取证：Random 语义的全部落点与既有承诺）。
> 取证方式：**只读仓库一手来源**（`sdk/`、`app/` 源码、`doc/*.md`、`docs/adr/*.md`、`sdk/test/`、`app/tests/`），不运行用例、不改任何源码。每条断言给 `文件:行号` 与关键原文（必要时截短）。**只写代码/文档事实上是什么，不提建议、不做裁决。**
> 检索范围：`sdk/*.cpp sdk/*.h sdk/audio sdk/extractor sdk/include sdk/cosmos sdk/test app doc docs`；显式排除 `sdk/3rdparty`、`build/`、`music/`。

---

## 0. 事实速览

| # | 入口 | 定义处 | 是否读 `m_playbackMode` | 前进序（代码事实） | 谁调它 |
|---|---|---|---|---|---|
| 1 | `advanceToNextTrack()` | `sdk/MusicPlayList.cpp:489` | **看**（`switch`，`:500`） | 按模式分支：单曲一次=false；单曲循环=自己；顺序=后半段；循环=环形全序；Random=除当前外的全表洗牌 | 仅 EOS 路径 `sdk/MusicPlayer.cpp:970` |
| 2 | `seatingOrder(size_t p)` | `sdk/MusicPlayList.cpp:552` | **看**（`== Random`，`:560`） | Random=全表洗牌；其余=从 `p` 起环形 | 补位两处 `:1083`、`:1096` |
| 3 | `skipToNextPlayable()` | `sdk/MusicPlayList.cpp:533` | **不看** | `(start+1..start+count-1) % count`，纯模运算 | 自动跳轨两处 `sdk/MusicPlayer.cpp:1047`、`:1249` |
| 4 | `nextSync()` | `sdk/MusicPlayList.cpp:455` | **不看** | `(index+1) % count` | `sdk/MusicPlayer.cpp:620`（`_next`） |
| 5 | `previousSync()` | `sdk/MusicPlayList.cpp:463` | **不看** | `(index+count-1) % count` | `sdk/MusicPlayer.cpp:643`（`_previous`） |
| 6 | `selectTrack(size_t)` | `sdk/MusicPlayList.cpp:1129` | **不看** | 直接落到给定下标 | `:460`、`:468`、`:480` |
| 7 | `setPlaybackMode()` | `sdk/MusicPlayList.cpp:445` | 写入方（`atomic::store`） | — | `sdk/MusicPlayer.cpp:357` ← `:1434` ← `sdk/player_impl.cpp:192-211` ← `app/playercontroller.cpp:142` ← `app/mainwindow.cpp:681` |

一句话形态（均为代码事实）：**只有「段末自动前进」与「删除当前曲目的补位」读模式；用户按下一首/上一首、自动跳轨、点选条目都不读模式。**

---

## 1. 入口与调用图

### 1.1 `advanceToNextTrack()` —— 看模式

- 定义 `sdk/MusicPlayList.cpp:489`；声明 `sdk/MusicPlayList.h:243`。
- **唯一调用者**：`sdk/MusicPlayer.cpp:970`
  ```cpp
  // sdk/MusicPlayer.cpp:963-984
  if (st == StreamDecoderState::EOS && ring->availableRead() == 0) {
      if (!isShuttingDown() && !m_switching.load() && !m_switching.exchange(true)) {
          const uint64_t guardUid = cur->uid;
          m_workQueue.asyncRunTask([this, guardUid]() {
              if (!isShuttingDown() && currentTrackIs(guardUid)) {
                  if (!m_musicList->advanceToNextTrack()) {
                      _stop();
  ```
  该 lambda 由 10 ms 消费定时任务 `consumeAudioData()` 投递（`sdk/MusicPlayer.cpp:1068` 起 `startTimerTask(true, 10, ...)`），实际执行在 WorkQueue 单线程上。
- 模式分支 `sdk/MusicPlayList.cpp:500-529`：
  - `CurrentItemOnce`：`return false`（`:501-502`）。
  - `CurrentItemInLoop`：`order.push_back(currentIndex)`（`:503-505`）。
  - `Sequential`：`for (size_t index = currentIndex + 1; index < count; ++index)`（`:506-510`）——**尾部即止，不回绕**。
  - `Loop`：`for (size_t step = 1; step <= count; ++step) order.push_back((currentIndex + step) % count)`（`:511-515`）。
  - `Random`：
    ```cpp
    // sdk/MusicPlayList.cpp:516-528
    case MusicPlaybackMode::Random: {
        for (size_t index = 0; index < count; ++index) {
            if (count > 1 && index == currentIndex) {
                continue;
            }
            order.push_back(index);
        }
        std::shuffle(order.begin(), order.end(), m_randomEngine);
        if (order.empty() && count == 1) {
            order.push_back(currentIndex);
        }
    ```
    即：候选集是 `[0, count)` **去掉当前曲**（仅当 `count > 1`），一次性洗成**全序**；`count == 1` 时退化为「重选自己」。候选集不排除「本会话已播过的其它曲」——每拍都从全表现算。
- 收尾 `sdk/MusicPlayList.cpp:530`：`return tryCandidates(order, 0, SwitchOrigin::EndOfStream);`
- `count` 取 `m_count.load()`（`:495`），`currentIndex` 取 `m_selectMusicProperties->index`（`:496`）。

### 1.2 `seatingOrder(size_t p)` —— 看模式

- 定义 `sdk/MusicPlayList.cpp:552`；声明 `sdk/MusicPlayList.h:360`（注释 `:358-359`：「Sequential / Loop / 单曲模式 → 从 p 起的环形顺序；Random → 剩余条目的随机全序」）。
- **仅两个调用点**，都在 `removeTrackSync` 的补位分支：`sdk/MusicPlayList.cpp:1083`、`:1096`。
- Random 分支 `:560-566`：
  ```cpp
  if (m_playbackMode.load() == MusicPlaybackMode::Random) {
      for (size_t index = 0; index < count; ++index) {
          order.push_back(index);
      }
      std::shuffle(order.begin(), order.end(), m_randomEngine);
      return order;
  }
  ```
  与 1.1 的差别：这里**不排除**任何下标（连 `p` 也参与洗牌）。
- 其余模式 `:567-572`：`for (size_t step = 0; step < count; ++step) order.push_back((p + step) % count);`，注释 `:567-568` 明写「单曲模式在补位语境下退化为顺序补位序」。

### 1.3 `skipToNextPlayable()` —— 不看模式

- 定义 `sdk/MusicPlayList.cpp:533`；声明 `sdk/MusicPlayList.h:244`。
- 全函数体内**没有任何 `m_playbackMode` 读取**（`:533-550`）。核心：
  ```cpp
  // sdk/MusicPlayList.cpp:542-549
  std::vector<size_t> order;
  order.reserve(count > 0 ? count - 1 : 0);
  for (size_t step = 1; step < count; ++step) {
      order.push_back((startIndex + step) % count);
  }
  return selectFirstPlayable(order, SwitchOrigin::AutoSkip);
  ```
- **两个调用者**，都是自动跳轨：
  - 解码错误：`sdk/MusicPlayer.cpp:1047`（`handleDecodeError` 内排队 lambda）。
  - 入列/重开错误：`sdk/MusicPlayer.cpp:1249`（`onMusicPlayListError` 的 autoSkip 分支）。
- ADR 0018 明确记过这条性质：`docs/adr/0018-playlist-edit-contract.md:56`「也不能改用 `skipToNextPlayable()`：它忽略播放模式（纯顺序模运算）。」

### 1.4 `nextSync()` —— 不看模式

- 定义 `sdk/MusicPlayList.cpp:455`：
  ```cpp
  bool MusicPlayList::nextSync()
  {
      if (m_count.load() == 0 || m_selectMusicProperties == nullptr) {
          return false;
      }
      return selectTrack((m_selectMusicProperties->index + 1) % m_count.load());
  }
  ```
- 调用者：`sdk/MusicPlayer.cpp:620`（`_next()`），链路：
  `app/mainwindow.cpp:632 MainWindow::btn_next_clicked` → `app/playercontroller.cpp:104 PlayerController::nextTrack`（`stop()` / `next()` / `play()` 三连）→ `sdk/player_impl.cpp:158 void next() { m_player->next(); }` → `sdk/MusicPlayer.cpp:1397 MusicPlayer::next` → `:298 Impl::next`（`asyncRunTask`）→ `:606 Impl::_next` → `:620 nextSync()`。
- `MusicPlayList::next()`（异步包装，`sdk/MusicPlayList.cpp:409-412`）与 `_next()`（`:1152`）在本仓**零调用者**（`MusicPlayer` 只调 `nextSync`，见 §5 统计）。

### 1.5 `previousSync()` —— 不看模式

- 定义 `sdk/MusicPlayList.cpp:463-470`：`selectTrack((index + m_count.load() - 1) % m_count.load())`。
- 调用者：`sdk/MusicPlayer.cpp:643`（`_previous()`）；UI 链路 `app/mainwindow.cpp:638` → `app/playercontroller.cpp:114` → `sdk/player_impl.cpp:160` → `sdk/MusicPlayer.cpp:1402` → `:306` → `:629` → `:643`。
- `MusicPlayList::pervious()`（`:413`）/`_pervious()`（`:1156`）同样**零调用者**。

### 1.6 `selectTrack(size_t)` —— 不看模式

- 定义 `sdk/MusicPlayList.cpp:1129`；`switch (beginSwitch(next, SwitchOrigin::User))`（`:1140`），除「是否接受意图」外不读任何模式。
- 三个内部调用点：`nextSync`（`:460`）、`previousSync`（`:468`）、`setCurrentIndexSync`（`:480`）。
- 公开面入口是 `setCurrentIndex`：`sdk/MusicPlayer.cpp:651 Impl::_setCurrentIndex` → `:665 setCurrentIndexSync(index)`；UI 侧「点列表行」`app/mainwindow.cpp:735`、`:831` → `app/playercontroller.cpp:124 PlayerController::selectTrack`（`stop()` / `setCurrentTrack` / `play()`）→ `sdk/player_impl.cpp:162`。

### 1.7 `setPlaybackMode()` —— 写入方，无副作用

- 列表层 `sdk/MusicPlayList.cpp:445-448`：
  ```cpp
  void MusicPlayList::setPlaybackMode(MusicPlaybackMode mode)
  {
      m_playbackMode.store(mode);
  }
  ```
  只有一次 `atomic` 写入；不改当前曲目、不重排、不触发回调、不清失败集合。
- 完整写入链：`app/mainwindow.cpp:661 MainWindow::btn_playMode_clicked`（`Sequential → Loop → Random → SingleOnce → SingleLoop` 循环，`:663-681`）→ `app/playercontroller.cpp:142`（写自己的 `m_playbackMode` 镜像并 `publishViewState()`，`:144-146`）→ `sdk/player_impl.cpp:192-211`（`PlaybackMode` → `MusicPlaybackMode` 五值一一映射，`SingleOnce → CurrentItemOnce`、`SingleLoop → CurrentItemInLoop`）→ `sdk/MusicPlayer.cpp:354` → `:357` → `MusicPlayList::setPlaybackMode`。
- 另有构造期默认值两次写入：`sdk/MusicPlayList.cpp:310`（成员初值 `Sequential`）与 `sdk/MusicPlayer.cpp:213`（`m_musicList->setPlaybackMode(MusicPlaybackMode::Sequential);`）。
- 读回链：`MusicPlayer::playbackMode()`（`sdk/MusicPlayer.cpp:1437`）→ `Impl::playbackMode`（`:361`）→ `MusicPlayList::playbackMode`（`sdk/MusicPlayList.cpp:450-453`）。

### 1.8 `tryCandidates()` —— 候选序的实际消费点

- 定义 `sdk/MusicPlayList.cpp:580`；循环体 `:584-609`，跳过失败条目 `:590-592`、`beginSwitch` 失败即记账继续 `:594-597`、`Pending` 时把**本次 order 与下一个候选下标**存进 `m_pendingSwitch`（`:598-606`）、同步命中则 `publishSelection`（`:607`）。
- 它对**序**不做任何加工，模式的全部影响都已体现在调用方传入的 `order` 里。

---

## 2. 既有规格承诺（逐条原文）

### 2.1 ADR 0018 补位序表

`docs/adr/0018-playlist-edit-contract.md:42-46`（Random 行正是 `:45`，即票面所指「第 45 行附近」）：

```markdown
| 模式 | 补位序 |
|---|---|
| Sequential / Loop | 从删除点 `p` 起的环形顺序 `[p…n-1] [0…p-1]` |
| Random | 剩余全部条目的随机全序 |
| SingleOnce / SingleLoop | 模式不提供候选，**退化为顺序补位序** |
```

同文件相关表述：

- `:40`「于是补位序按模式生成，但**保证有落点**：」
- `:48`「落点跳过 `m_failedUids` 中已知失败的条目；逐个试播失败则记账并继续；全部不可播或列表为空才停止。**Paused 下补位后保持 Paused**，不擅自恢复播放。」
- `:56`「**（c）删除当前曲目复用 `advanceToNextTrack()`。** 否决：它在末尾返回 false、在 `SingleOnce` 返回 false、在 `SingleLoop` 重播同一首——三种情况都违反「必须有落点」。也不能改用 `skipToNextPlayable()`：它忽略播放模式（纯顺序模运算）。」
- `:60`「**（e）引入「已播集合」，把 Random 变成 shuffle-bag。** 否决（本图内）：compaction 之后随机模式的候选集 `[0, count)` 与真实位置恒等，错位问题自动消失，没有 bug 要修；而引入集合会改掉 `Random` 的既有可观测行为（同一会话内不再重复抽中同一首），属新语义。登记为将来 effort。」
- `:76`「`m_failedUids` 里会留下已删除条目的 uid（无害且不增长过快，进程内有效）。不在删除路径清理，避免多一次全表扫描。」

### 2.2 `doc/app-ui-spec.md` §4.4

`doc/app-ui-spec.md:229-236`：

```markdown
### 4.4 播放模式

- 点击 `btn_mode` 按固定顺序循环：`Sequential → Loop → Random → SingleOnce → SingleLoop → Sequential`。
- 五个模式对界面的唯一表达是按钮提示文案：
  - tooltip / statusTip / accessibleDescription 均为 `Playback mode: <Mode>`；
  - `<Mode>` ∈ {`Sequential`, `Loop`, `Random`, `Single Once`, `Single Loop`}。
- 模式变化不改变列表、不改变标题、不改变 subtitle。
- 持久化见 §6.1；读回的非法值回退 `Sequential`。
```

要点（原文即可读出）：§4.4 **只规定 UI 文案与循环顺序**，对「Random 下按下一首去哪首」零表述。

相邻条款：

- `doc/app-ui-spec.md:218-223`（§4.2 上一首/下一首）：「`trackCount() == 0` 时直接忽略。否则顺序固定：`stop()` → `previous()` / `next()` → `play()`。……判据只看最终态：曲目变化 + `Playing` + 位置从 0 附近开始。」——只说命令顺序，**不含「下一首在 Random 下应是哪首」**。
- `doc/app-ui-spec.md:333`（§6.1 持久化键表）：`| playback/mode | int | Sequential | 五个枚举值 | Sequential（并回写修正值） | 构造期 | 关闭时 |`
- `doc/app-ui-spec.md:383`：`| UI-P3 | 手改 playback/mode=99 后启动 | 模式回退 Sequential，设置被回写为合法值 | B |`
- `doc/app-ui-spec.md:483`：「列表增删需要 SDK 新增公开接口并联动播放状态机、失败集合与**随机模式**，属界外（§10）。」（该句随后被 `:485` 的注记部分解除，注记只谈「增删」「清空」，未再提随机模式。）

### 2.3 `doc/test_implementation_plan.md:137`

`doc/test_implementation_plan.md:126-139`：

```markdown
#### 1.4 test_playlist_advance.cpp ⭐⭐
**目标**: 覆盖 MusicPlayList::advanceToNextTrack 和 skipToNextPlayable
// 测试场景
TEST_CASE("CurrentItemOnce advanceToNextTrack returns false")
TEST_CASE("CurrentItemInLoop advanceToNextTrack stays on same track")
TEST_CASE("Sequential advanceToNextTrack moves to next")
TEST_CASE("Sequential at end returns false")
TEST_CASE("Loop advanceToNextTrack wraps to first")
TEST_CASE("Random advanceToNextTrack picks random track")
**验收标准**: MusicPlayList.cpp 行覆盖率 > 93%
```

`:137` 原文即 `TEST_CASE("Random advanceToNextTrack picks random track")`；该清单共 6 条场景，落成用例后与实际的差异见 §3。

### 2.4 `doc/player-state-contract.md`

- `:97`（§4 控制命令语义表，「播放模式」行）：「五种 `PlaybackMode` 语义沿用现状映射（`player_impl.cpp:185-221` 的 `SingleOnce → CurrentItemOnce`、`SingleLoop → CurrentItemInLoop`）；`setCurrentTrack` 与自动跳轨冲突时以显式命令为准；播放列表变更后索引以 `onTrackChanged` 为准。**只裁契约，不重设计列表逻辑。**」
- `:122`（§4.1 语义表，「当前曲目」行）：「仅当原本无当前曲目时设为该条 | 删的是当前曲目 ⇒ **补位**（ADR 0018） | 变为「无当前曲目」」
- `:181`（§4.1 播放期重开失败表，「重试」行）：「**不重试**：一次失败即上报，并把该 `uid` 记入本会话失败集合（`markTrackFailed`），**补位序与 `skipToNextPlayable` 自然跳过它**」
- `:30`（术语）：「**播放状态**：……它只回答「此刻是否在消费音频」，不回答解码进度、错误原因或音频来源。`_Avoid_`：播放任务状态、**播放模式**、流式状态。」
- `:201`（2026-11-25 扫描期注记，④）：「`seek` / 音量 / **播放模式** / `stop` / `pause` 与平时**完全一致**，扫描不再使其延迟」

### 2.5 `doc/buffering-switching-spec.md`：票面所指「模式行为表」在该文件中不存在

- 全文检索 `模式` / `mode` / `Mode` / `随机` / `Random`：**零命中**（文件结构：文首标题 `:1` + 12 个编号节，节标题在 `:8`、`:19`、`:67`、`:96`、`:128`、`:198`、`:211`、`:323`、`:338`、`:350`、`:365`、`:382`）。票面点名的「模式行为表」无法在该文件核对。
- 该文件中与「前进」有关、但**不涉及模式**的三条：
  - `:141`：「所有「延迟前进」的排队 lambda（EOS 的 `advanceToNextTrack`、auto-skip 的 `skipToNextPlayable`）必须在执行前校验发起时的 `cur->uid` 仍等于当前曲目的 uid，不成立则**放弃本次前进**。」
  - `:160`：「**返回语义**：`nextSync()` / `previousSync()` / `setCurrentIndexSync()` / `skipToNextPlayable()` 的 `bool` 表示「是否接受了切换意图」，Pending 也返回 true；调用方用 `switchPending()` 判断是否已 commit。公开面不变。」
  - `:190-192`（§5.5 不预解下一首）：「只解冻「旧任务延迟退出」这一半；`prev/next` 预缓冲仍只留曲目元数据，**不建下一首的 decoder / ring**。」

### 2.6 其余涉 Random / 前进序的文档表述

- `doc/live-source-spec.md:243`（§8.5）：「`SingleLoop` / `SingleOnce` 对无限流**不构成终点**：循环语义是「曲目结束时重播」，无限流不主动结束 ⇒ 永不触发，等同「永远是同一曲」；不新增模式专属规则。」
- `doc/live-source-spec.md:245`：「直播曲目与本地文件混排时，切歌 / 跳轨 / autoSkip **完全沿用上位规格 §8.4**。」
- `docs/adr/0020-switch-open-bounded-wait.md:43`：「`nextSync()` / `previousSync()` / `setCurrentIndexSync()` / `skipToNextPlayable()` 的 `bool` 返回值语义改为「**是否接受了切换意图**」（Pending 也算 true）……公开面不变。」（该行把四个入口并列，**未提及 `advanceToNextTrack` 与 `seatingOrder`**，而两者的 `bool` 同样已是「是否接受意图」，见 `sdk/MusicPlayList.cpp:530`、`:1096`。）
- `doc/流式方案介绍.md:36`（设计草案的调用栈示意）：「`└─ EOS + ring 耗尽 → advanceToNextTrack()`」。
- `doc/2026-04-02-sdl-push-mode-refactor-plan.md:381`（重构计划中的旧代码片段）：`if (!m_musicList->advanceToNextTrack()) {` —— 该片段无 `guardUid` 前提校验，与现行 `sdk/MusicPlayer.cpp:965-970` 不同，属历史计划文本。
- `doc/streaming-playback-spec.md:83`（§4.3 所有权表）：「`MusicProperties` / prev+next 预缓冲 …… **只留曲目元数据**（路径 / spec / 标称时长），不留 ring / decoder 实例」——与「不预解下一首」一致，与模式无关。

---

## 3. 既有判据（用例名 + 真实断言）

### 3.1 有真实断言、且断言内容与「模式」有关

| 文件:行 | 用例名 | 真实断言 |
|---|---|---|
| `sdk/test/unit/test_playlist.cpp:206` | `Default playback mode is sequential` | `REQUIRE(playlist->playbackMode() == MusicPlaybackMode::Sequential)`（`:209`） |
| `sdk/test/unit/test_playlist.cpp:212` | `Set playback mode persists` | `setPlaybackMode(Random)`（`:215`）后 `REQUIRE(playbackMode() == Random)`（`:216`）——**只验存取往返** |
| `sdk/test/unit/test_playlist.cpp:304` | `Current item once advanceToNextTrack returns false` | `setPlaybackMode(CurrentItemOnce)`（`:312`）后 `REQUIRE(advanceToNextTrack() == false)`（`:314`） |
| `sdk/test/unit/test_playlist.cpp:330` | `Sequential advanceToNextTrack returns false at end` | `REQUIRE(... == false)`（`:340`）——两曲列表、当前在第 1 条（`makePositionedTwoTrackPlayList` 把当前设为 `1`，`sdk/test/unit/test_playlist_advance.cpp:82`） |
| `sdk/test/unit/test_playlist.cpp:343` | `Loop advanceToNextTrack wraps and returns true` | 仅 `REQUIRE(... == true)`（`:353`）——名字含「wraps」但未断言落点 |
| `sdk/test/unit/test_playlist_advance.cpp:124` | `Sequential returns false at end` | `CHECK(... == false)`（`:134`） |
| `sdk/test/unit/test_player.cpp:51` | `Default playback mode is sequential`（`LegacyMusicPlayer` 套件） | `CHECK(player.playbackMode() == Sequential)`（`:56`） |
| `sdk/test/unit/test_player.cpp:59` | `Set and verify playback mode` | 逐值设置后 `CHECK(playbackMode() == 该值)`，Random 在 `:71-72` |
| `sdk/test/unit/test_player.cpp:101` | `Default playback mode is sequential`（`PublicPlayer` 套件） | `CHECK(... == soundbridge::PlaybackMode::Sequential)` |
| `sdk/test/unit/test_player.cpp:110` | `Set and verify playback mode`（`PublicPlayer` 套件） | `soundbridge::PlaybackMode` 五值往返，Random 在 `:123-124` |
| `sdk/test/unit/test_player_integration.cpp:512` | `default playback mode is sequential` | `CHECK(... == Sequential)` |
| `sdk/test/unit/test_player_integration.cpp:521` | `playback mode can be changed` | 三值往返，Random 在 `:530-531` |
| `sdk/test/TestSdkSuite.cpp:424` | （自研 check 断言） | `player.playbackMode() == Random` + 文案 `"MusicPlayer stores random playback mode"`（`:425-426`） |
| `sdk/test/TestSdkSuite.cpp:451` | 同上（公开 `Player`） | `:452-453` |
| `app/tests/AppUiTests.cpp:698` | `t5_mode_button_tooltip_cycle` | 5 次点击后 `QCOMPARE(mode->toolTip(), tip)` 逐项比对 `{"Playback mode: Loop", "Playback mode: Random", ...}`（`:706-713`）；末尾 `QCOMPARE(fake.state.playbackMode, Sequential)`（`:716`） |
| `app/tests/AppUiTests.cpp:719` | `t6_mode_and_autoskip_survive_restart` | 重启后 `QCOMPARE(fake2.lastArgOf("setPlaybackMode"), "Loop")`（`:737-739`） |

### 3.2 名字承诺了、但没断言的「空壳」

| 文件:行 | 用例名 | 名字承诺 | 真实断言 | 缺什么 |
|---|---|---|---|---|
| `sdk/test/unit/test_playlist_advance.cpp:111` | `CurrentItemInLoop returns true and stays on same track` | 「**stays on same track**」 | 仅 `CHECK(advanceToNextTrack() == true)`（`:121`） | 未断言落点仍是原曲；`TestPlayListCallback::lastCurrentIndex`（`:12`、`:16`）可用但未使用 |
| `sdk/test/unit/test_playlist_advance.cpp:151` | `Loop wraps to first track` | 「**wraps to first track**」 | 仅 `CHECK(... == true)`（`:161`） | 未断言落点是 index 0 |
| `sdk/test/unit/test_playlist_advance.cpp:164` | `Random selects different track` | 「**selects different track**」 | 仅 `CHECK(... == true)`（`:174`） | 未断言「different」，也未断言任何具体落点 |
| `sdk/test/unit/test_playlist.cpp:356` | `Random advanceToNextTrack returns true` | 名称本身只承诺 true | `REQUIRE(... == true)`（`:366`） | 名字不夸口，但**这是全仓唯一名为 Random 的行为用例**，对随机性零断言 |
| `sdk/test/unit/test_playlist_advance.cpp:137` | `Sequential returns true when not at end` | 名称只承诺 true | `CHECK(... == true)`（`:148`） | 未断言「落到下一条」 |

### 3.3 全仓缺口（检索结论，非判断）

在 `sdk/test/`、`app/tests/` 内检索 `Random`/`random`/`shuffle` 的全部命中（见 §7 检索清单），**不存在**以下断言的用例：

1. Random 在 EOS 前进时「不选中当前曲」（代码在 `sdk/MusicPlayList.cpp:517-521`）。
2. Random 的 `order` 是 `[0, count)` 的一个排列、长度为 `count-1`（`count > 1`）。
3. `seatingOrder()` 在 Random 下的任何行为（无对 `seatingOrder` 的直接用例；`removeTrackSync` 的用例均未设 Random）。
4. `nextSync()` / `previousSync()` 在 Random 下仍按 `±1`（无用例）。
5. `skipToNextPlayable()` 在 Random 下仍按环形顺序（无用例）。
6. `mt19937` 的播种或可复现性（无注入 seam、无固定种子用例）。

有真实断言、且与「失败集合 / 身份」相关（间接关系到补位序跳过谁）：

- `sdk/test/unit/test_playlist.cpp:592`（`failed tracks stay failed after a removal above them`）：`setCurrentIndexSync(1)` → `markTrackFailed(uidOfThird)`（`:613`）→ `removeTrackSync(0) == RemovedOther` → `skipToNextPlayable() == true` → `CHECK(callback.lastCurrentIndex == 2)` + `CHECK(isTrackFailed(uidOfThird))`（`:619-624`）。这是少数真正断言「落点下标」的用例。
- `sdk/test/unit/test_playlist_advance.cpp:299`：`skipToNextPlayable triggers streaming on valid track` → `CHECK(callback.lastCurrentIndex == 1)`（`:311-312`）。
- `sdk/test/unit/test_switch_pending.cpp:322`：`cancelling a seat-replacement pending re-seats a new current track`（补位 pending 作废后重新落点；未设 Random）。

---

## 4. RNG 与线程

### 4.1 `m_randomEngine` 的全部使用点（全仓共 4 处，无 `sdk/3rdparty` 命中）

| 位置 | 形态 |
|---|---|
| `sdk/MusicPlayList.h:395` | `std::mt19937 m_randomEngine;`（成员声明；无锁、非 `atomic`、无注释） |
| `sdk/MusicPlayList.cpp:312` | `, m_randomEngine(std::random_device {}())`（构造初始化列表） |
| `sdk/MusicPlayList.cpp:523` | `std::shuffle(order.begin(), order.end(), m_randomEngine);`（`advanceToNextTrack` 的 Random 分支） |
| `sdk/MusicPlayList.cpp:564` | `std::shuffle(order.begin(), order.end(), m_randomEngine);`（`seatingOrder` 的 Random 分支） |

- 全仓无 `seed(` 调用（`sdk/*.cpp`、`sdk/*.h` 检索零命中），即**不存在重新播种路径**；每个 `MusicPlayList` 实例只在构造时取一次熵。

### 4.2 播种的位置与时机

- `MusicPlayList` 由 `MusicPlayer::Impl` 构造时创建：`sdk/MusicPlayer.cpp:212`
  ```cpp
  m_musicList = std::make_shared<MusicPlayList>(this, &m_workQueue, m_devSpec);
  ```
  即在**创建 `sdk::MusicPlayer` 的那个线程**上完成 `std::random_device{}()` 取熵与 `mt19937` 播种（生产路径是 app 的 UI 线程：`app/playercontroller.cpp` 持有 `m_player`；测试路径是各用例主线程）。
- 一个 player 一份引擎；`MusicPlayList` 不重建则不重播种。`std::random_device` 的返回值未落日志、未进任何可观测面。

### 4.3 `std::shuffle` 在哪个线程执行

**结论（代码结构事实）：在 WorkQueue 的唯一工作线程上执行，不在解码线程、也不在调用者线程（UI 线程）。**

证据链：

1. `m_workQueue` 是单个 `WorkQueue`，只有一个 `std::thread`：`sdk/cosmos/WorkQueue.hpp:167` `m_thread = std::thread(&WorkQueue::threadLoopFunc, this);`、`:268` `std::thread m_thread;`。
2. `threadLoopFunc()` 在**同一个循环**里既执行 `asyncRunTask` 投递的任务，也执行重复定时任务：`sdk/cosmos/WorkQueue.hpp:193-261`，出队后统一 `task->func();`（`:256`），重复任务「先 pop 再改 key 再 push」（`:239-245`）。
3. 消费拍本身就是这个队列上的定时任务：`sdk/MusicPlayer.cpp:1068`
   ```cpp
   m_consumerTaskID = m_workQueue.startTimerTask(true, 10, [this]() { this->consumeAudioData(); });
   ```
   ⇒ 「消费线程」与「控制队列线程」在实现上是**同一条线程**。
4. 两次 `shuffle` 的到达路径：
   - `advanceToNextTrack`：`consumeAudioData()` 在 EOS 分支里 `m_workQueue.asyncRunTask(...)`（`sdk/MusicPlayer.cpp:966`），lambda 内调用 `advanceToNextTrack()`（`:970`）→ 之后在队列线程执行 `shuffle`。
   - `seatingOrder`：`Impl::removeTrack` 先 `m_workQueue.asyncRunTask`（`sdk/MusicPlayer.cpp:342`）→ `_removeTrack`（`:680`）→ `removeTrackSync`（`:691`）→ `seatingOrder`（`sdk/MusicPlayList.cpp:1096`）。
5. 解码线程不触碰该引擎：`std::shuffle`/`m_randomEngine` 在 `sdk/audio` 下零命中（§4.1 的检索范围为 `sdk/*.cpp sdk/*.h sdk/audio sdk/extractor sdk/include`）。

### 4.4 重新播种的代价（代码层面可核对的部分）

- 代码中**没有**「重新播种」这一步，因此也不存在重复取熵的运行时开销；每次进程内新建 player 只取一次 `std::random_device`。
- 单次 `std::shuffle` 为 O(n)（n = 列表长度），`advanceToNextTrack` 额外先 O(n) 填 `order`（`sdk/MusicPlayList.cpp:517-522`）。两步都**无计时、无日志、无指标**（对照：切歌与 open 有 `track_switch_ms` / `switch_open_ms`，`:1351`、`:1411`）。
- `std::random_device` 的取熵来源与耗时、`mt19937` 播种本身的耗时，仓库内无任何计量或注释，见 §7 未确认事项 1。

### 4.5 并发可观测性

- `m_randomEngine` 无互斥保护（`sdk/MusicPlayList.h:395` 只是普通成员），其安全性完全依赖「只有队列线程调用它」这一所有权事实（§4.3）。
- 与之对照，`m_playbackMode` 是 `std::atomic`（`sdk/MusicPlayList.h:392`），可被任意线程读写；因此「谁读模式」与「谁动 RNG」的线程约束并不相同。

---

## 5. 第二处真相源：「由播放模式决定前进序」的代码路径清点

在本仓，能决定「接下来播哪一条」的路径共 **7 条**（`sdk/*.cpp` 内，均以 `beginSwitch`/`selectTrack` 为落点）：

| # | 触发 | 入口函数 | 是否读模式 | 证据 |
|---|---|---|---|---|
| A | 段末（EOS + ring 空） | `advanceToNextTrack()` | **是** | `sdk/MusicPlayer.cpp:963-985` → `sdk/MusicPlayList.cpp:500-529` |
| B | 解码错误自动跳轨 | `skipToNextPlayable()` | **否** | `sdk/MusicPlayer.cpp:1040-1060`（`handleDecodeError` 排队 lambda，`:1047`） |
| C | 入列/重开错误 autoSkip | `skipToNextPlayable()` | **否** | `sdk/MusicPlayer.cpp:1222-1263`（`:1249`） |
| D | 用户下一首/上一首 | `nextSync()` / `previousSync()` | **否** | `sdk/MusicPlayer.cpp:620`、`:643` |
| E | 用户点选条目 | `setCurrentIndexSync()` → `selectTrack()` | **否** | `sdk/MusicPlayer.cpp:665` → `sdk/MusicPlayList.cpp:480` |
| F | 删除当前曲目补位 | `seatingOrder()` | **是** | `sdk/MusicPlayList.cpp:1083`、`:1096` |
| G | pending 失败续做 | `tryCandidates(state->order, nextCandidate, origin)` | **否（用冻结的 order）** | `sdk/MusicPlayList.cpp:1525-1527`；`order` 在 `:601-604` 冻结 |

补充事实：

- G 的「冻结」语义：`Pending` 发生时把**当时的** `order` 与 `nextCandidate = i + 1` 写入 `m_pendingSwitch`（`sdk/MusicPlayList.cpp:598-605`），后续 `settlePendingFailure` 只按这份 order 继续（`:1525-1527`）。等待期内 `setPlaybackMode` 不会改变这次前进的候选序（`setPlaybackMode` 只 `store`，`sdk/MusicPlayList.cpp:445-448`）。
- `settlePendingFailure` 的注释自陈了另一个真相源风险：`:1522-1524`「自动跳轨 / 补位从下一个候选继续；……注意：等待期发生过的 compaction 会让候选下标漂移，`tryCandidates` 的越界防御与 commit 的 uid 守卫兜底（最坏是跳错一首，不崩溃）。」
- `MusicPlayList::next()` / `pervious()`（`:409-416`）与 `_next()` / `_pervious()`（`:1152-1159`）是**死代码**：`MusicPlayer.cpp` 对列表层的全部调用里没有 `next()`/`pervious()`（`grep "m_musicList->"` 结果见 §7），只有 `nextSync`/`previousSync`。
- 公开面 `soundbridge::Player` 的 `next()` / `previous()` / `setCurrentTrack()` 是直接转发、无任何模式分支：`sdk/player_impl.cpp:158`「`void next() { m_player->next(); }`」、`:160`「`void previous() { m_player->previous(); }`」、`:162`「`void setCurrentTrack(int index) { m_player->setCurrentIndex(index); }`」。
- 因此「模式决定前进序」的真相源有且只有两处：`advanceToNextTrack` 与 `seatingOrder`，且二者**同处一个文件、读同一个 `m_playbackMode`**；B/C/D/E 四条前进路径全部与模式无关。

---

## 6. 列表变更路径与「已播 / 未播」记账

### 6.1 全仓不存在「已播 / 未播」集合

- `sdk/` 源码检索 `已播` / `played` / `history` / `notPlayed` / `shuffleBag`：唯一命中是提示文案 `" file cannot be played"`（`sdk/MusicPlayList.cpp:695`）与注释中的措辞；**无任何集合、位图或计数器记录「本条是否播过」**。
- 唯一的「负面记账」是 `sdk/MusicPlayList.h:424` 的 `std::set<uint64_t> m_failedUids;`（注释 `:421-423`：按 uid 而非 index，因为「压缩重排不会让「已知坏曲」漂移到别人头上」）。它记的是**本会话失败**，不是**已播**。

### 6.2 `addMusic` / `addTrack`

- `addMusic`（`sdk/MusicPlayList.cpp:344-348`）→ `_addMusic`（`:728-731`）→ `addMusicInternal(path, false)`（`:903-906`）→ `probeMusicFile` + `insertProbedTrack`（`:865`）。
- 插入点 `insertProbedTrack`：
  ```cpp
  // sdk/MusicPlayList.cpp:874, 889-898
  outcome.properties->index = m_musicListProperties.size();
  ...
  musicProperties->uid = m_nextUid++;
  m_musicListProperties.push_back(musicProperties);
  m_count.store(m_musicListProperties.size());
  if (!userInitiated && m_selectMusicProperties == nullptr) {
      m_selectMusicProperties = musicProperties;
      m_callback->putMusicPlayListCurBuf(m_selectMusicProperties);
  }
  ```
  即：`index` 在插入时按当前 `size()` 赋（append-only，扫描期不改变既有条目下标），`uid` 单调递增、不复用（`sdk/MusicPlayList.h:393-394`）。
- `addTrack`（`:421-425`）→ `addTrackSync`（`:1018`）：先 `pathIsDirectory` 丢弃目录（`:1022-1026`），再走同一个 `addMusicInternal(path, true)`（`:1028`），补发全量载荷（`:1033`），空列表首发时登记当前曲（`:1034-1037`）。
- 两条入列路径对「已播 / 未播」**零记账**——它们只写 `index` / `uid` / 计数 / 首曲登记 / 拒绝累计。

### 6.3 `removeTrack`（compaction 重编号）

- `removeTrack`（`:426-430`）→ `_removeTrack`（`:1041-1044`）→ `removeTrackSync`（`:1046`）。
- 重编号：`sdk/MusicPlayList.cpp:1067-1072`
  ```cpp
  m_musicListProperties.erase(m_musicListProperties.begin() + position);
  // compaction（ADR 0018 §1）：删除即压缩，不留空洞；index 恒等于位置。
  for (size_t k = position; k < m_musicListProperties.size(); ++k) {
      m_musicListProperties[k]->index = k;
  }
  m_count.store(m_musicListProperties.size());
  ```
- 载荷先发（`:1075` `publishPlaylist()`），再分三支：`!isCurrent`（`:1077-1090`，必要时重新补位）、空列表（`:1091-1094`）、补位（`:1096-1100`）。
- 对「已播 / 未播」：**零记账**（本函数不触碰任何与播放历史相关的状态；全仓也无此状态，见 §6.1）。
- 对 `m_failedUids`：**不清理**。ADR 0018 明写该选择（`docs/adr/0018-playlist-edit-contract.md:76`：「不在删除路径清理，避免多一次全表扫描」）。代码侧 `removeTrackSync` 全文（`:1046-1101`）无 `m_failedUids` / `clearFailedTracks` 调用。
  - 副作用可观测形态：被删条目的 uid 留在集合里，而 uid 不复用（`m_nextUid++`），因此该集合只增不减，直到 `clearPlaylist` 或 `play()`。

### 6.4 `clearPlaylist`

- `clearPlaylist`（`:431-435`）→ `_clearPlaylist`（`:1103-1106`）→ `clearPlaylistSync`（`:1108-1127`）：
  ```cpp
  cancelScan();
  cancelPendingSwitch();
  if (m_musicListProperties.empty()) { return false; }   // 幂等
  m_musicListProperties.clear();
  m_count.store(0);
  m_selectMusicProperties.reset();
  // 列表已空，失败集合无意义；uid 不复用，留着只会无界增长（#263 §5）。
  clearFailedTracks();
  publishPlaylist();
  ```
- 清 `m_failedUids` 的地方在本仓只有两处：本处 `clearFailedTracks()`（`sdk/MusicPlayList.cpp:1124`）与 `MusicPlayer::Impl::play()` 的排队 lambda（`sdk/MusicPlayer.cpp:257-260`，注释 `:258`「用户主动播放 = 新的播放会话」）。
- 清空同样对「已播 / 未播」零记账（不存在该状态）。

### 6.5 与 Random 的关系（代码事实，不含判断）

- `advanceToNextTrack` 的 Random 候选集每次从 `[0, count)` 现算（`sdk/MusicPlayList.cpp:516-522`），`seatingOrder` 亦然（`:560-565`）——两者都**不读取任何历史**，因此 compaction 只改变下标含义，不改变候选集大小。
- `removeTrack` 之后若当前曲目被补位替换，补位序由 `seatingOrder(position)` 生成（`:1083`、`:1096`），Random 下是 `[0, count)` 的随机全序（`:560-566`）；`tryCandidates` 再跳过 `m_failedUids` 中的条目（`:590-592`）。

---

## 7. 本票未能确认的事项

1. **`std::random_device{}()` 在本仓两个工具链（MSVC / MinGW-w64）上的取熵来源与耗时**。仓库内无计量、无注释；本票不跑实验。已查范围：`sdk/MusicPlayList.cpp:312` 的调用点、全仓 `random_device` 检索（仅此一处）。
2. **同一 seed 下 `std::shuffle` 的排列是否跨工具链一致**。`std::mt19937` 的输出序列由标准规定，但 `std::shuffle` 所用的均匀分布映射由实现定义；代码与文档均未声明「随机序需跨平台可复现」，也未提供固定种子的注入 seam（检索 `seed(` 零命中）。
3. **ADR 0018:60 括注「同一会话内不再重复抽中同一首」与代码的对应关系**。代码在 `advanceToNextTrack` 里只排除**当前曲**（`sdk/MusicPlayList.cpp:517-521`），并不排除「本会话已播过的其它曲」；该括注究竟指「shuffle-bag 会带来的新性质」还是「既有性质」，本票只登记原文，无法从代码与文档其他段落判定。
4. **票面点名的 `doc/buffering-switching-spec.md`「模式行为表」不存在**。全文检索 `模式` / `mode` / `Mode` / `Random` / `随机` 零命中，无法核对；该文件与前进相关的三条表述见 §2.5。
5. **Random 落点无运行时证据**。全仓无任何用例断言 Random 的落点（§3.3），因此「Random 在 EOS 时不会选中当前曲」目前只有代码证据（`sdk/MusicPlayList.cpp:517-521`），本票未运行用例加以确认。
6. **`doc/app-ui-spec.md` §4.2 与 SDK 行为的对应**：§4.2 只写命令顺序 `stop() → next() → play()`，未写「Random 下 `next()` 的语义」；SDK 侧 `nextSync()` 恒为 `+1`（`sdk/MusicPlayList.cpp:460`）。文档是否**有意**不描述这一点，本票无法确认（无相关 ADR 或注记）。
7. **`doc/2026-04-02-sdl-push-mode-refactor-plan.md:381` 的旧片段与现行代码的差异**（缺 `guardUid` 前提校验）是否为已废弃文本，本票只按「历史计划文本」登记，未核实其状态字段。

---

## 8. 取证检索清单（可复现）

均在 `D:/workspace/SoundBridge`、基线 `21c5233df` 下执行，**路径显式限定**，未触碰 `sdk/3rdparty`：

| 目的 | 命令（要点） |
|---|---|
| 模式/随机在源码与文档的落点 | `grep -rn "Random\|随机\|playbackMode\|PlaybackMode\|播放模式" app/*.cpp app/*.h doc/*.md docs/adr/*.md sdk/*.cpp sdk/*.h sdk/audio sdk/extractor sdk/include` |
| 七个符号的全部引用 | 对 `advanceToNextTrack` / `skipToNextPlayable` / `seatingOrder` / `nextSync` / `previousSync` / `selectTrack` / `setPlaybackMode` 逐个 `grep -rn`（范围同上 + `app/tests`） |
| RNG 使用点 | `grep -rn "m_randomEngine\|random_device\|mt19937\|std::shuffle" sdk/*.cpp sdk/*.h sdk/audio sdk/extractor sdk/test/unit sdk/test/*.cpp sdk/include` |
| 是否有已播集合 | `grep -rn "已播\|notPlayed\|played\|shuffleBag\|shuffle-bag" sdk/*.cpp sdk/*.h sdk/audio sdk/extractor sdk/include app doc docs/adr` |
| 失败集合读写点 | `grep -rn "m_failedUids\|clearFailedTracks\|markTrackFailed\|isTrackFailed" sdk/*.cpp sdk/*.h sdk/test/unit/*.cpp` |
| 列表层被调用面 | `grep -n "m_musicList->" sdk/MusicPlayer.cpp \| ... \| sort \| uniq -c`（结果中无 `next()` / `pervious()`） |
| WorkQueue 线程模型 | `sdk/cosmos/WorkQueue.hpp:61,93,104,162-196,239-268` |
