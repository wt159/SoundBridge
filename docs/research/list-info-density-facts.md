# 列表信息密度：时长 / 格式能否透出（时点事实）

> 研究票 [#443](https://github.com/wt159/SoundBridge/issues/443)，地图 [#442](https://github.com/wt159/SoundBridge/issues/442)。
> **时点快照**：2026-12-06，master `ac52cc067`。行号为时点值，冲突以源码为准。
> 本文件只记事实与指针，不含裁定。

## 摘要（一句话版）

时长在 SDK 内部**已按条存着**（`m_musicListProperties[i]->signalProperties.durationMs`），公开面缺的是一个**读取方法**而不是一个字段；而 `Player` 是 pimpl 具体类、加非虚成员函数**不破坏 ABI**，这条先例已由 ADR 0018 走过一次（加 3 个方法、`SOUNDBRIDGE_ABI_VERSION` 仍为 2）。因此「透出时长必须 ABI 2 → 3」这个前提**不成立**。

## 1. 公开面能力边界

| 项 | 事实 | 位置 |
|---|---|---|
| `TrackInfo` 字段 | `int index` / `std::string name` / `std::string id`，**无 format、无 durationMs** | `sdk/include/soundbridge/player.h:15-23` |
| `Player` 类形态 | **具体类 + pimpl**：无虚成员、析构非虚、唯一数据成员 `std::unique_ptr<Impl> m_impl` | `sdk/include/soundbridge/player.h:49-52, 113-115` |
| 时长查询接口 | 只有 `uint64_t duration() const`，语义是**当前曲目**，无按 index 取时长的入口 | `sdk/include/soundbridge/player.h:86` |
| 列表条目获取 | `onPlaylistChanged(const std::list<TrackInfo>&)`，一次性交付整表 | `sdk/include/soundbridge/player.h:45` |
| 时长回调 | `onDurationChanged(uint64_t durationMs)`，只在**当前曲目**变化时发 | `sdk/include/soundbridge/player.h:42` |
| 列表长度 | `int trackCount() const` | `sdk/include/soundbridge/player.h:69` |

结论：按 index 取任意条目时长，公开面**没有**入口。`setCurrentTrack(index)` + `duration()` 组合不可用（会真实切歌）。

## 2. 时长在 SDK 内部的存放与获取代价

- `SignalProperties` 含 `uint64_t durationMs`（`sdk/MusicPlayList.h:88-95`）。
- `MusicProperties` 内嵌 `SignalProperties signalProperties`（`sdk/MusicPlayList.h:101-110`）。
- 列表本体是 `std::vector<MusicPropertiesPtr> m_musicListProperties`（`sdk/MusicPlayList.h:220`）——**每一条都带自己的时长**。
- 填充点：`signalProperties.durationMs = signalProperties.spec.durationMs`（`sdk/MusicPlayList.cpp:1011`），发生在**扫描探测期**，与 `LOG_INFO("durationMs")` 同处（`:1016`）。
- 因此读取代价是 `vector` 下标 + `shared_ptr` 取值，**O(1)、无 IO**；不存在「为显示时长再解码一遍」的需要。

## 3. `SOUNDBRIDGE_ABI_VERSION` 的真实消费面

- 定义：`sdk/include/soundbridge/version.h:9`，值 **2**；同文件 `:7-8` 注释原文是「increment only when binary compatibility is broken」。
- 唯一读点：同文件 `abiVersion()` 内联返回宏值（`version.h:28-32`）。
- **`sdk/` 与 `app/` 内零消费**：全仓库（排除 `3rdparty/`）再无第二处读取或断言；测试不校验、打包脚本不读、运行时不检查。
- `doc/` 与 `docs/` 内大量「保持 2」的表述是**纪律性承诺**（多张图的定向声明），不是代码契约；`docs/research/datasource-reopen-facts.md` 已记「ABI 宏定义在 version.h:9，当前值 2」。

## 4. ABI 变更的两种形态与先例

| 形态 | 是否破坏 ABI | 先例 |
|---|---|---|
| 给 `TrackInfo` 加字段 | **是**：结构体尺寸变化 | ADR [0014](https://github.com/wt159/SoundBridge/blob/master/docs/adr/0014-track-identity-and-favorites-ownership.md)——加 `id` 使尺寸 40 → 72，`SOUNDBRIDGE_ABI_VERSION` 1 → 2；`docs/research/track-identity-key.md` 记「已编译的第三方调用方必须重编」 |
| 给 `Player` 加**非虚**成员函数 | **否**：不改对象布局、不改 vtable、不改既有符号修饰名 | ADR [0018](https://github.com/wt159/SoundBridge/blob/master/docs/adr/0018-playlist-edit-contract.md)——加 `addTrack` / `removeTrack` / `clearPlaylist` 三个方法，ABI 仍为 2 |

形态二的依据写在规格散文里：`doc/player-state-contract.md`「**ABI**」段原文——「`Player` 无虚成员、析构非虚、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员函数不改对象布局、不改 vtable、不改任何既有符号的修饰名；`PlayerCallbacks` 与 `TrackInfo` 一字未动」。同段还写明「ADR 0014 的 1 → 2 由 `TrackInfo` 加字段（布局变化）驱动，同批加入的四个音量方法并未单独成为升版理由」。

**推论（事实层，非裁定）**：若只新增一个读取方法，ABI 版本号**没有**必须递进的依据；若要扩 `TrackInfo`，则必须递进。

## 5. `durationMs == 0` 的既有语义

`0` 不是「零长度」，而是被占用为「未知 / LIVE」信号，且被运行期逻辑依赖：

- `AudioStreamDecoder.h` 的 LIVE 判定：`return m_durationMs == 0 && m_extractor != nullptr && ...`——**单一信号**判定 LIVE 直通。
- `AudioStreamDecoder.cpp` 多处依此分支（EOS 前诊断旁路、拖回 0 与曲目结束的区分）。
- 测试侧硬断言至少 6 处：`test_audio.cpp`（`spec.durationMs == 0`）、`test_live_source.cpp`（×3）、`LiveSmoke.cpp`、`test_bad_input.cpp`、`test_player_integration.cpp`（`player.duration() == 0`）、`test_media_coverage.cpp`（「`durationMs == 0` 的语义是『未知』」）。
- `MusicPlayList.cpp` 注释亦写明「UrlSource 直通路径放行，`durationMs==0`」。

**对列表显示的约束**：任何把时长搬进列表的方案，都必须让 UI 把 `0` 渲染成占位（`--:--` 或空），不得渲染成 `00:00`，否则本地「探测失败」与「LIVE 流」两件事会被显示成同一个错误事实。

## 6. 格式：`name` 尾段与既有解析先例

- `FileProperties::extensionName` 在探测期已单独给出（`sdk/MusicPlayList.h:79-86`），且 `fileName` **不再**剥掉扩展名（`sdk/MusicPlayList.h:84-86` 注释原文「扩展名单独给出供提取器选择；fileName 不再剥掉它」）。
- 公开面 `TrackInfo::name` 自 [#430](https://github.com/wt159/SoundBridge/issues/430) 起 = 基名 + 最后一个扩展名，大小写保留源文件原样。
- app 层**已有**「从字符串判扩展名」的先例：`UrlSource::isMpdExtensionUrl(url.toStdString())`（`app/mainwindow.cpp`，注释写明「剥 `?#`、大小写不敏感」）。
- 冲突点：`doc/app-ui-spec.md` §3.1 的口径是「条目文本 = `TrackInfo.name` 原样」，且判据 `UI-L1` 逐字断言 `item(i)->text() == playlist[i]`（`app/tests/AppUiTests.cpp`，`l1_list_rows_match_injected_playlist` 三条 `QCOMPARE`）。**把时长或格式拼进行文本会直接打红 `UI-L1`**，因此任何形态都必须走委托绘制或第二字段，而不是改行文本。

## 7. 布局容量与受影响判据

现状（时点）：

- 左栏固定宽 **310 px**（`app/mainwindow.cpp:355` `resize(310,265)`、`:408-409` min/max 均 310、`:432` `setMinimumSize(310, kListMinHeight)`）。
- 行高 = `QFontMetrics(16px Medium).height() + 10`（`mainwindow.cpp:369`），`setUniformItemSizes(true)`（`:367`）。
- 委托 `MusicItemDelegate` 只画背景 / 左侧 3 px 竖条 / 加粗（`mainwindow.cpp:50-87`），文本由 `drawControl(CE_ItemViewItem)` 画，**单行**。

会受影响的既有判据（按机制分类）：

| 判据 | 受影响机制 |
|---|---|
| `UI-L1` | 逐字断言行文本；任何改行文本的方案直接打红 |
| `UI-L4` | `scrollToItem` 后断言目标行落在 `visualItemRect` 可见区；行高变化会改可见条数 |
| `UI-L7` | 全窗口 `findChild<QListWidget*>()` 计数为 1；若改用 model/view 或加第二列表会破 |
| `UI-V1` | 双栏结构与内容划分；右对齐字段若撑宽左栏则破 |
| `UI-V2` | 960×540 下无重叠、无裁切、列表可滚动；行高增大可能压缩可见条数 |
| `UI-LYR7` | 断言右栏歌词宽 ≥ 320 且落在窗口内；与左栏宽度耦合 |

未实测项（诚实标注）：

- 16 px Medium 字体下 `QFontMetrics::height()` 的确切像素值**未在本轮实测**；行高、可见条数、`uniformItemSizes` 的开销均未取数。
- 第二行文本若采用，行高翻倍对 960×540 最小尺寸下的可见条数影响**未量化**。

## 8. 播放列表面板的口径分裂

`PlaylistPopup`（`app/popuppanel.cpp`）与主列表共用同一份数据但**两套绘制**；面板列表亦为 `QListWidget`（`popuppanel.cpp:246-247` 连接 `itemClicked`）。若只给主列表加信息、面板不加，同一个曲目在两处显示不同信息量。此项在 [#427](https://github.com/wt159/SoundBridge/issues/427) 收口 comment 里已记为「两套 delegate 未收敛」。

## 9. 未核实 / 留给后续

- 扫描期「逐步变长」时（ADR 0021 增量插入），新插入条目在插入那一刻 `durationMs` 是否已就绪——`MusicPlayList.cpp:1011` 在探测期赋值，推断成立，但**未逐条验证增量插入路径**。
- 网络条目的 `id` 为 URL、`durationMs` 为 0；列表要不要区分「LIVE 流」与「本地探测失败」两种 0，涉及呈现口径，属裁定量而非事实。
- `PlayerCommandPort`（app 层命令口，现 20 方法）若加读取方法，`AppUiPorts` 四字段与 `FakeCommandPort` 的改动面**未清点**。
