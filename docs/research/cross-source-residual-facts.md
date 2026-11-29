# 事实核对：跨源判据残留 —— 暴露窗口与同源规则候选

> 基线：`master @ 7912e9aaf`（"Merge pull request #337 from wt159/fix/mock-publish-order"）。
> 取证时点：**2026-11-29**。取证票：地图 #338 / 票 #339。
> 前置：#334 根修（PR #337，提交 `fc936578f`）把 mock 回调的发布序改为「锁内先入列序列、再写标量与计数」，
> 并以 `sdk/test/unit/test_mock_publish_order.cpp`（suite `Mock Publish Order`，10 例）把该窗口变成可判定。
> 取证方式：**只读** `sdk/test/unit/`、`sdk/test/mocks/`、`sdk/MusicPlayList.*`、`sdk/player_impl.cpp`；不跑用例、不改源码、不动 git。

---

## 1. 结论

- 清单 10 处逐处核实后，**真正仍有跨源窗口、能误判的只有 2 处**：`test_scan_thread.cpp:407-430`（用另一个量猜扫描阶段）与 `test_playlist_advance.cpp:176/311`（返回值与回调标量跨源）。两者都与 #336 的发布序无关，#336 修不掉。
- 另有 **1 处无窗口但会假红**：`test_player_integration.cpp:2250-2253` 的 AND 谓词把「计数单调」与「位置可归零」两个方向相反的量绑在一起。
- 其余 6 处**无害**，但要分两类：`test_switch_pending.cpp` 的 `size()`/`back()` 与 `test_player_integration.cpp:2554` 其实是**同源**（同一 vector/同一原子，同一把锁）；`test_switch_pending.cpp:350`、`test_player_integration.cpp:2236`、`1913`、`2250` 是**跨源但发布序单向兜底**（门控量在回调前/后已被固定）。
- 一条关键实现事实决定了大部分判据的安全性：`commitSwitch` 路径上 `m_switchPending.store(false)`（`MusicPlayList.cpp:1659`）**先于** `publishSelection`（`:1664`）；`MockPlayerCallbacks` 各回调里标量/序列**先于**计数（`PlayerMocks.hpp:66-69` 等）；`Player` 适配器的 `m_position`（`player_impl.cpp:63`）**先于** `onPositionChanged`（`:66`）。三条都是「被断言的量后发布」，故「等门控量、读被断言量」不会读到旧值。

---

## 2. 逐处核实

| 文件:行 | 量A（来源） | 量B（来源） | 同源？ | 剩余窗口 | 后果 | 处置 |
|---|---|---|---|---|---|---|
| `test_switch_pending.cpp:148/161/164` | `snapshotIndexes().size()`（`currentIndexes` vector，持 `callback.mutex` 拷回） | `snapshotIndexes().back()`（**同一** vector、**同一** mutex，另一次拷贝） | **是**（同容器同锁，只是两次快照） | 无跨源窗口；仅有两次快照之间的漂移，且漂移只能由「多发 TC」造成 | 假红（正确报错，只是报在 `back()` 而非 `size()`） | 可保留；若要收紧，取一次快照后同时断 `size()` 与 `back()` |
| `test_switch_pending.cpp:277/280` | 同上 `size() == baseline+1` | 同上 `back() == 2` | **是** | 同上 | 同上 | 同上 |
| `test_switch_pending.cpp:350` | `snapshotIndexes().size()`（回调 vector） | `playlist->switchPending()`（`m_switchPending` 独立原子） | 否（**不同源**） | **无**：`:1659` 先置 false，`:1664` 才发 TC ⇒ 观察到新 TC 时 flag 必已 false | 无 | 保留 |
| `test_player_integration.cpp:2236-2244` | `track_change_count`（独立原子） | `last_track_index`（独立原子，同回调内**先**写，`:129` → `:130`） | 否（两个独立原子），但**发布序有序** | **无**：#336 后计数必在标量之后 ⇒ 计数到 +1 时标量必已写 | 假红（`==` 等值门控，若一次到 2 则永不相等而超时） | 建议 `>=` 门控 + 读一次标量后比对 |
| `test_player_integration.cpp:1913-1930` | `positionValues()`（callback vector，持锁拷贝） | `player.position()`（`Player::Impl::m_position`，另一把 `m_mutex`） | 否（**不同源**） | **无**：适配器先写 `m_position`（`player_impl.cpp:63`）再回调（`:66`）⇒ 序列有新元素时标量必不旧 | 假绿（`player.position() < target`，`target = duration+1000`，该式近乎恒真，本身不承担判别力） | 可删该行或改为对 `values[]` 的断言（后者已存在） |
| `test_player_integration.cpp:2554-2566` | `error_count`（原子） | `error_count`（**同一个**原子，再读一次） | **是**（同一原子） | 无跨源窗口 | 假红（`== before+1` 等值门控；两次到达则超时） | 保留双读（第二读正是「不得连发两条」的判据），门控可改 `>=` |
| `test_player_integration.cpp:2250-2253` | `position_change_count`（原子） | `last_position`（原子；同回调内先写，`:146` → `:147`） | 否（两个独立原子），发布序有序 | **无跨源窗口**，但 AND 要求两个方向同时前进 | **假红**：换曲后位置归零 / 重复值时 `last_position > lastAfterRemove` 永不成立，报「位置不再推进」 | 建议拆开：以计数为门控，值只做「不落后于旧值」的单向断言 |
| `test_scan_thread.cpp:407/423` | `getMusicCount()` → `m_count` 原子（`MusicPlayList.cpp:445`），与 `state()==Playing` 无 happened-before | `last_current_index` 原子（`:423`）与 `index_change_count`（`:424`，**后**读） | 否（**不同源**：`m_count` vs 播放状态；标量与计数为两次独立读） | **有**：①`:417` 用 `m_count<8` 猜「扫描未完成」；②`:423` 读标量、`:424` 读计数，顺序与发布序相反 | ①假红（扫描在 `state→Playing` 与读 count 的间隙完成）；②假红（间隙内到达一次 TC 则标量旧、计数新，`:429` 必红） | ①改判「play 生效时列表未满」为对同一快照的断言或直接删；②先读计数、或把两者包进同一把锁读 |
| `test_playlist_advance.cpp:176-177` | `advanceToNextTrack()` 返回值（控制线程同步结果） | `callback.lastCurrentIndex`（`TestPlayListCallback` 的**裸 int**，无锁，`:12`） | 否（**不同源**，且 B 非原子） | **有**：open 超 `kSwitchOpenWaitMs = 50`（`MusicPlayList.h:197`）时 `beginSwitch` 走 Pending（`MusicPlayList.cpp:1608-1614`）并返回 true，而回调尚未发；同步路径下 `publishSelection`（`:1717`）在返回前调用，故常态无窗口 | 假红（`lastCurrentIndex` 仍是旧值）+ **数据竞争**（裸 int 被另一线程写） | 改为 `waitFor(lastCurrentIndex == 0)`；顺带把裸 int 换原子 |
| `test_playlist_advance.cpp:311-315` | 同上 `skipToNextPlayable()` 返回值 | 同上裸 int | 同上 | 同上 | 同上 | 同上 |

### 2.1 关键代码（2–4 行）

```cpp
// sdk/test/mocks/PlayerMocks.hpp:66-69 —— #336 后的发布序：序列 → 标量 → 计数，全在锁内
state_sequence.push_back(state);
event_sequence.push_back("state");
last_state.store(state);
state_change_count.fetch_add(1);
```

```cpp
// sdk/MusicPlayList.cpp:1658-1664 —— 门闩先落，TC 后发
m_pendingSwitch.reset();
m_switchPending.store(false);
...
    publishSelection(state->properties);
```

```cpp
// sdk/player_impl.cpp:61-66 —— 适配器标量先写、回调后发（与 #336 相反方向）
{ std::lock_guard<std::mutex> lock(m_mutex); m_position = position; }
if (m_callbacks) { m_callbacks->onPositionChanged(position); }
```

```cpp
// sdk/test/unit/test_scan_thread.cpp:423-424 —— 先读标量、后读计数，与发布序相反
const int indexAtPlay        = listener.last_current_index.load();
const int indexChangesAtPlay = listener.index_change_count.load();
```

```cpp
// sdk/MusicPlayList.cpp:1608-1614 —— 超窗即返回 true，此时代回调一次都还没发
Metrics::RecordCount("switch_open_pending_total", 1, ...);
m_pendingSwitch = state;
m_switchPending.store(true);
return SwitchStart::Pending;
```

### 2.2 「同源」判定的依据（给复核者）

- `snapshotIndexes()`（`test_switch_pending.cpp:71-75`）持 `mutex` 返回 `currentIndexes` 的**整份拷贝**；`size()` 与 `back()` 因此读的是同一容器，拷贝内部自洽。⇒ 不存在「谓词看到 A、断言看到 A 的另一半」这种窗口。
- `positionValues()`（`PlayerMocks.hpp:84-88`）同形；`track_change_count` / `last_track_index` / `error_count` 都是 `MockPlayerCallbacks` 的成员原子（`:13-21`），**不是** vector 派生 —— 所以「计数」与「内容」确属不同源，安全性来自发布序而非同源。
- `m_count`（`MusicPlayList.cpp:445`）是独立原子，写点是 `:1050`、`:1230`（`m_count.store(m_musicListProperties.size())`，控制线程），因此它是 vector 大小的**镜像**而非同一份存储 —— `getMusicCount()` 与 `state()` 之间没有任何 happens-before。

---

## 3. 「同源规则」候选表述

### 规则 A（首选，覆盖 2236/2554/2250）：**门控量与断言量必须有序，或取自同一快照**

> 形如 `waitFor(pred); CHECK(断言)` 的判据，`pred` 读的量必须**不晚于**断言读的量发布；否则门控通过不代表断言量已就位。
> 可 grep 的形态：`waitFor\(` 里出现 `count`、随后 3 行内出现 `last_`；
> 即 `waitFor\([^)]*_count` … `CHECK[^\n]*last_`。
> **反例**（若存在则违规）：`waitFor([&]{ return cb.state_change_count == n+1; }); CHECK(cb.stateSequence().size() == n+1);`
> —— 序列若在计数之后入列，就会读到短一截的序列。

### 规则 B：**同一断言组禁止「计数 + 内容」双源，除非内容由计数派生**

> 可 grep 的形态：`assert`/`CHECK` 同一语句或相邻两行里同时出现 `.size()` 与 `.back()`、`== .*Before \+ 1` 与 `last_`。
> 合规写法只有两种：取一次快照再同时断（`auto v = snapshot(); CHECK(v.size()==n+1); CHECK(v.back()==k);`），或改断言派生关系（`count == v.size()`）。
> **反例**：`CHECK(cb.snapshotIndexes().size() == base+1); CHECK(cb.snapshotIndexes().back() == 1);`
> —— 两行独立合法、合起来是两次快照，中间可能插入第三个元素。

### 规则 C：**不得用另一个量猜阶段；阶段必须由被断言的那个量自己表达**

> 可 grep 的形态：`CHECK.*getMusicCount\(\) *[<>]`、`CHECK.*_count *[<>] *[0-9]`（出现在 `waitFor(state …)` 之后）。
> **反例**：`CHECK(player.getMusicCount() < 8, "play() 等到扫描结束才生效")` —— 用列表长度代理「控制面是否被探测占住」，
> 两量无 happens-before，扫描恰在读数前完成即假红。
> 合规替代：直接断言「play 生效时刻的列表快照」或「play 请求的入队序」。

---

## 4. 证据清单（读过的位置）

- `sdk/test/mocks/PlayerMocks.hpp:13-21`（计数/标量均为独立原子）、`:23-31`（mutex + 三个 vector）、`:66-69`、`:125-131`、`:141-148`、`:161-172`、`:72-88`（持锁拷贝访问器）、`:190-198`、`:231-261`。
- `sdk/test/unit/test_switch_pending.cpp:37-86`（`SwitchRecordingCallback`，`snapshotIndexes()` 持锁拷贝）、`:88-98`（`waitFor`）、`:148-171`、`:229-242`、`:267-285`、`:304-318`、`:339-361`。
- `sdk/test/unit/test_player_integration.cpp:1892-1932`、`:2205-2264`、`:2537-2575`。
- `sdk/test/unit/test_scan_thread.cpp:394-433`。
- `sdk/test/unit/test_playlist_advance.cpp:10-20`（`lastCurrentIndex` 为裸 int）、`:78-92`、`:148-178`、`:300-316`。
- `sdk/test/unit/test_mock_publish_order.cpp:1-90`（`Mock Publish Order` 的可判定性论证）。
- `sdk/MusicPlayList.cpp:443-446`（`getMusicCount` 读 `m_count`）、`:498-530`（`advanceToNextTrack`）、`:710-741`（`tryCandidates` 同步 `publishSelection`）、`:1525-1615`（`beginSwitch`，`Completed` → 同步 commit；`Pending` → 返回 true 而未发回调）、`:1636-1681`（`commitSwitch` / `onSwitchOpenCompleted`，`:1659` 先于 `:1664`）、`:1709-1718`（`publishSelection` 同步回调）。
- `sdk/MusicPlayList.h:197`（`kSwitchOpenWaitMs = 50`）。
- `sdk/player_impl.cpp:40-68`（`m_position`/`m_currentIndex` 先写、回调后发）、`:104-110`、`:325-327`。
