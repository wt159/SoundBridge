# 歌词能力的可落地路径与高频位置通道（#429 取证）

> 取证票：GitHub issue #429（`wt159/SoundBridge`，地图 #427 的 research 票）。
> 勘察日期：**2026-12-06**；基线 commit：**`acf33c106`**（master，2026-12-06）。
> 取证方式：**只读源码 + 实机观察**（`build/app/SoundBridge.exe`，曲库根 `music/`，21 个素材）。
> 事实与推断分开标注，每条附「路径 + 符号名（+ 行号辅助）」。行号会漂移，引用以**路径 + 符号**为准。
> 本次**未修改任何生产代码 / 用例 / 规格 / CI**。

---

## 结论

**歌词是一条从零开始的路径，但它的三个关键前提都比预期宽松：**

1. **读取面确实为零**，且这不是「漏了某个格式」——逐格式核对，五类容器完全没有元数据读取代码，mp3 只读封面帧、flac 只读 STREAMINFO（§1）。
2. **`.lrc` 是唯一零 SDK 改动的路径**，前提已具备（`TrackInfo::id` 就是归一化绝对路径），唯一硬约束是**归一化丢失原始大小写**，因此挂载必须走目录枚举而非拼路径（§2）。
3. **「禁止新增位置通道」这条规则不存在**。ADR 0012 正文只锁方向（界面不得反向写播放状态），「唯一状态事实」这句措辞出自 `app/playerport.h:6` 的注释，不是 ADR 条款。真正需要裁决的是**一致性口径**而非是否允许（§3）。

布局上只有一个可行让位点：封面位（固定 320×320），其余位置要么撞 `UI-V2` 的最小尺寸判据，要么宽度不足（§4）。

---

## 1. 歌词读取面：逐格式为零（已确证）

| 容器 | 是否读元数据 | 证据 |
|---|---|---|
| MP3（ID3v2） | **只读封面帧** | `sdk/extractor/mp3/ID3.cpp:895`——唯一的帧迭代 `Iterator it(*this, ... "APIC" : "PIC")`；无 `TIT2` / `TPE1` / `USLT` / `SYLT` 任何文本帧 |
| FLAC | **只读 STREAMINFO** | `sdk/audio/decode/FLACDecode.cpp:425`——`metadata_callback` 只有一个 `if (metadata->type == FLAC__METADATA_TYPE_STREAMINFO)` 分支，`VORBIS_COMMENT` / `PICTURE` 不处理 |
| M4A / MP4 | **无** | `sdk/extractor/m4a/` 下检索 `lyr` / `ilst` / `©` / `metadata` / `tag` 零命中 |
| ASF / WMA | **无**（只有编解码 ID 映射） | `sdk/extractor/asf/ASFExtractor.cpp:78` 的 `tag` 是 `formatTag2AudioCodecID` 参数，与元数据无关 |
| APE / OGG / AIFF | **无** | 三个目录下同上检索零命中 |

推论（已确证）：**任何内嵌歌词的实现都必须先在各格式提取器里新增读取路径**，没有一条能复用现有代码。这是「内嵌 tag 路径工程量高」的具体含义。

`PlayerViewState::artist` / `album`（`app/playerport.h:41-42`）是**死字段**实锤：`app/` 全目录检索 `viewState.artist` / `.artist` / `viewState.album` 零命中（`app/mainwindow.cpp` 只在 `PlayerController` 内部赋值）。规格 §10 注记 2 提到的「删除 `artist` / `album` 死字段」因此是成立的清理项，与歌词无因果关系。

---

## 2. `.lrc` 挂载：可行，但必须走目录枚举（已确证 + 推断）

**前提已具备**：`TrackInfo::id = deriveMusicId(fullPath)`（`sdk/MusicPlayList.cpp:253`），产出为**绝对路径**形态——绝对化 → 词法归一 → 分隔符统一 `/` → Windows 宽字符小写折叠。

**硬约束**：末一步折叠丢掉了原始大小写。实测 id 形如 `d:/workspace/soundbridge/music/小镇姑娘-陶喆.flac`，而磁盘上是 `D:\workspace\SoundBridge\music\小镇姑娘-陶喆.flac`。因此：

- `QFileInfo(id).exists()` 在 Windows 上**恰好能work**（NTFS 大小写不敏感），但不可依赖——一旦将来支持大小写敏感的卷或跨平台复用同一段代码即失效。
- 正确做法：取 `id` 的目录部分 → 枚举该目录 → 忽略大小写匹配基名 → 拼接候选扩展名。同时这也覆盖 `.lrc` / `.LRC` / `歌曲名.zh.lrc` 三种变体。

**已确证的失败面**：
- 网络曲目（`id` 为原始 URL）无同目录概念，挂载必须显式排除；
- `music/` 下当前 **0 个 `.lrc` 素材**（`ls music/*.lrc` 为空），任何实测都需自造样本。

**未实测**：目录枚举的实际耗时（单目录百文件量级，预期亚毫秒）、非 ASCII 路径（`俱乐部音乐循环-Freesound.aiff`）在 `id` 折叠后的目录段还原是否正确。

---

## 3. 高频位置通道：规则不存在，风险在一致性（已确证）

### 3.1 现有机制

| 事实 | 位置 |
|---|---|
| 契约不承诺固定频率，只承诺「同一曲目会话内单调不回退、新曲归零」 | `doc/player-state-contract.md:65` |
| 实现节拍为 **10 ms**（明示为实现细节，非契约） | 同上 |
| `PlayerController` 同时继承 `QObject` 与 `PlayerCallbacks`，**不 moveToThread** | `app/playercontroller.h:14-21` |
| 每次位置回调 → `publishViewState()` → `emit viewStateChanged(m_viewState)`（**值传递**） | `app/playercontroller.cpp:249-294` |
| `PlayerViewState` 含 `QStringList playlist` + `QStringList trackIds` | `app/playerport.h:37-39` |

### 3.2 线程与拷贝（已确证机制，估算成本）

SDK 回调在**其内部串行线程**调用 `onPositionChanged`；`emit` 时当前执行线程是 SDK 线程，接收者 `MainWindow` 属主线程 → `Qt::AutoConnection` 解析为 **Queued**，Qt 会**拷贝一份 `PlayerViewState`** 入事件队列。因此渲染仍在主线程、无数据竞争，机制是安全的。

成本的性质要说准：`QString` 是隐式共享，拷贝 `QStringList` 是 **O(N) 元素拷贝 + 每项原子引用计数递增，不复制字符数据**。千曲时每次 emit ≈ 2000 次原子操作 + 两次堆分配，量级在 10 µs 以内（**估算，未实测**）；按 100 Hz 计约每秒 1 ms CPU 与 100 次事件循环唤醒。**这不是灾难，但是「用全量状态搬运高频标量」的结构性浪费。**

### 3.3 「唯一状态事实」的出处（重要）

`app/playerport.h:6` 的注释写「三层真相源的唯一状态事实（ADR 0012）」。而 **ADR 0012 正文实际规定的是方向**：

> 三层真相源：播放器事实（SDK 回调）→ UI 缓存（`PlayerViewState`）→ 控件外观（`renderPlayerViewState`）。只允许单向：控件点击表达意图，结果以回调为准；界面不得反向写播放状态。（`docs/adr/0012-app-ui-contract.md:19`）

ADR 正文**没有**「不得新增只读派生通道」的条款，同文件第 18 行还明确「不锁 `PlayerViewState` 字段结构」。因此：

- 新增一条只读、可重算、单向的 `positionChanged(qulonglong)` **不违反 ADR 0012**；
- 真正的风险是**一致性**：若歌词用窄信号、其余 UI 用 `viewState.positionMs`，两者在同一时刻可能差一拍。裁决必须写明谁是唯一权威、允许的偏差量级，否则等于埋两套时间源。

---

## 4. 布局量纲（已确证）

右栏 `mVBoxLayout[1]` 的构成（`app/mainwindow.cpp:459-479`）：

| 元素 | 尺寸 |
|---|---|
| 顶 spacer | 320 × 40 |
| 封面 `mLabel[1]` | **320×320**（`setMinimumSize`，`QPixmap(":/images/cd.png")` 拉伸填充，`IgnoreAspectRatio`） |
| spacer | 320 × 20 |
| `mDurationSlider` | 最小 300×15 |
| `mVWidget[2]`（时间行 + 次级控制） | 320 × 90（min = max） |
| 底 spacer | 320 × 30 |

合计 515 px，在 720 高度下垂直居中。

**可容纳行数**：若歌词占用封面位 320×320，按主列表行高 26 px 计 ≈ **12 行**；按歌词常用 16–18 px 字号配 1.6 行距（约 28 px）计 ≈ **11 行**。这足以支撑「当前句居中 + 上下各 5 行」的滚动视图。

**三个候选位的否决理由**：
- 封面下方新增：`UI-V2` 要求 960×540 下无重叠无裁切，而右栏已占 515 px，540 高度只剩 25 px 余量——必然挤压。
- 左栏列表下方：310 px 宽，一行约 13–14 个汉字，只够单行「当前句」。
- 独立浮层：与 §8.7 的 `Qt::Popup` 语义冲突（歌词需持续可见，浮层点外部即关）。

---

## 5. 空态与时序先例（已确证）

- **空列表口径**（§2.5）：列表空、标题 `—`、subtitle `IDLE`、时间 `00:00`/`00:00`、播放按钮 unchecked，**无占位提示**（§10 界外）。歌词空态可对齐这一「沉默」口径，但「有曲目但无歌词」与「无曲目」应分档——前者需要一条可辨识的占位（否则用户无法区分「还没加载」与「没有歌词」）。
- **切歌迟滞**（§2.7）：切歌命令后 60 ms 内 subtitle 不变，超 260 ms 未 settle 显示 `SWITCHING`。歌词区若跟随 `trackChanged` 立即清空，会先出现一次空白再出现新词，与既有迟滞口径不一致；若跟随迟滞，则旧歌词在新曲已开始播放后仍停留 ≤260 ms。**两档都有代价，需裁决**。
- **重建口径**（§3.4）：`onPlaylistChanged` 全量重建、`onTrackChanged` 只换标记并居中。歌词挂在 `trackChanged` 一侧，与列表标记同一帧完成才不闪。

---

## 6. 未实测项（供裁决票补齐）

1. `onPositionChanged` 的**实际间隔分布**（P50 / P95 / max）——契约只承诺不固定，10 ms 是注释里的实现细节，需实跑 30 s 素材统计。
2. `viewStateChanged` 每次 emit 的**实际耗时**（21 曲 / 千曲两档）——本文只给了性质分析（隐式共享、O(N) 引用计数），没有数字。
3. **目录枚举挂载 `.lrc` 的耗时**与大小写/非 ASCII 还原正确性——需自造样本。
4. **960×540 下封面位让出后的实际几何**——本文按代码常量推算，未经 `geometry()` 打印或 `ui.py map` 验证。

---

## 7. 对裁决的输入（不含裁定）

- **内嵌歌词**：零基础，五类容器各需新增读取代码，且要在 `TrackInfo` 扩字段（触及 ABI）。工程量与「格式/时长」这一需求**完全重叠**——两者都是「提取阶段就能拿到、但当前不暴露的元数据」。
- **`.lrc` 挂载**：零 SDK 改动，`id` 已足够定位；代价是 app 层引入文件系统访问与一个 LRC 解析器，且必须处理大小写与变体扩展名。
- **位置通道**：ADR 0012 不构成障碍，真正的裁决点是「是否接受第二时间源」及一致性口径。
- **布局**：封面位是唯一不撞 `UI-V2` 的落点。
- 以上四项都不依赖 `sorting` / `searching` 等 #427 明确界外的能力，可以独立成篇。
