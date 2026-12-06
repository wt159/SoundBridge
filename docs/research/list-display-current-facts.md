# 列表渲染与条目可辨识性（#428 取证）

> 取证票：GitHub issue #428（`wt159/SoundBridge`，地图 #427 的 research 票）。
> 勘察日期：**2026-12-06**；基线 commit：**`acf33c106`**（master，2026-12-06）。
> 取证方式：**只读源码 + 实机运行观察**（`build/app/SoundBridge.exe`，曲库根 `music/`，21 个素材；截图与坐标量测用 `scripts/ui.py`）。
> 遵循一手来源优先：事实与推断分开标注，每条事实附「路径 + 符号名（+ 行号辅助）」。行号会漂移，引用以**路径 + 符号**为准。
> 本次**未修改任何生产代码 / 用例 / 规格 / CI**；唯一的写操作是向 `HKCU\Software\SoundBridge\SoundBridge\library` 写入 `music_root` 以便让列表出内容（取证后已恢复原状）。

---

## 结论

**条目文本的「带目录前缀」不是随机现象，是一个已被两次记录、两次被绕开、从未被修复的缺陷。** 根因单一而明确：

`FileProperties::parseFileName()`（`sdk/MusicPlayList.h:43`）只按正斜杠 `/` 切目录，而 `recursiveFileSearch()`（`sdk/extractor/FileSearch.cpp:12`）返回的是 `boost::filesystem::path` 的 **native 形式**——Windows 上子项用反斜杠。Qt 侧注入的曲库根却是 `/` 形式的绝对路径（`QDir::absolutePath()`），两者拼出来的 `fullPath` 混合了两种分隔符，于是 `find_last_of("/")` 落在**根的父目录**上，`fileName` 把根的最后一段一并吞进去。

四条可以直接落地的事实：

1. 这与规格 §3.1 的「现状形如 `music\48000_fltp_1`，属预期，不是缺陷」**冲突**。规格把实现缺陷表述成了预期行为，因此改展示文本必须先改规格，不能当 bug 修。
2. **ADR 0014 的取证（#237，2026-11-21）早已记录该缺陷**，当时的处置是「否决沿用 `name` 当键、新增 `id`」——问题被绕开了，展示层从未修。物证在 `docs/research/track-identity-key.md` 的「否决『沿用 `name` 当键』」段与 `sdk/test/unit/test_player_integration.cpp:1003-1004` 的注释。
3. **同一曲目多格式在列表里出现完全相同文本**（实测 `music\小镇姑娘-陶喆` 两行、一条残留 `.128` 伪扩展名）。这是「格式/时长不可见」的直接后果，也是本次诉求的起点。

> **本条所述「完全相同文本」已更正，见文末「更正（2026-12-06）」段**；成立的是「格式不可见」与「比特率伪后缀」，不是「文本重复」。
4. 渲染由**三处叠加**（delegate 自绘 + `style.qss` + 内联 `setStyleSheet`），且 hover 与 selected 共用同一文字色；`UI-V6` 只约束 `style.qss`，内联表在纪律之外。

---

## 1. 条目文本的生成链与根因

### 1.1 链路（已确证）

| 环节 | 位置 | 事实 |
|---|---|---|
| 路径诞生 | `sdk/extractor/FileSearch.cpp:33` | `fileVec.push_back(sdk_utils::toUtf8String(iter->path()))`——`boost::filesystem::path` 的字符串形式，Windows 上分隔符为 `\` |
| 入列 | `sdk/MusicPlayList.cpp:907` 一带 | `fileProperties.musicId = deriveMusicId(musicPath)`；`fileProperties.parseFileName()` |
| 剥名 | `sdk/MusicPlayList.h:43-74` | `fileName = fullPath.substr(lastSlashPos + 1)`，**只在 `find_last_of("/") != npos` 时执行**；随后在 `fileName` 内切最后一个 `.` 得到 `extensionName` |
| 上卷 | `sdk/MusicPlayer.cpp:1118` | `index.name = property->fileProperties.fileName` |
| 出公开面 | `sdk/player_impl.cpp:75-80` | `info.name = item.name`；`TrackInfo::name` 即 `fileName` |
| 入 app | `app/mainwindow.cpp:1285` | `mListWidget->addItem(name)`——`viewState.playlist` 的每个元素原样成为行文本 |

### 1.2 根因（已确证，附实测对照）

曲库根由 app 侧给出：`app/mainwindow.cpp:946` 的 `scanLibraryRoot()` 取 `QDir(root).absolutePath()`，Windows 上形如 `D:/workspace/SoundBridge/music`（**正斜杠**）。SDK 侧 `recursiveFileSearch` 用该字符串构造 `fs::path`，再对子项取 `iter->path()`——子项部分由 boost 用 native 分隔符拼接，于是 `fullPath` 形如：

```
D:/workspace/SoundBridge/music\48000_fltp_1.aac
```

`find_last_of("/")` 命中 `SoundBridge/` 之后的位置，`fileName` 得到 `music\48000_fltp_1.aac`，切掉 `.aac` 后即 **`music\48000_fltp_1`**——与实机截图逐字一致。

**该分支的另一个后果（推断，待实测）**：若根以反斜杠结尾（例如用户通过注册表或 `addMusicDirectory` 直接传 `D:\...\music\`），`fullPath` 将完全不含 `/`，`lastSlashPos == npos` 会让整个 `if` 块被跳过——`fileName`、`extensionName`、`fileDir` **全部保持空串**。此时列表行文本为空、格式判定失败。`parseFileName()` 对「无斜杠」没有兜底分支，这是结构缺口而非边界情况。

### 1.3 双扩展名的表现（已实测）

`小镇姑娘-陶喆.128.mp3` 显示为 `music\小镇姑娘-陶喆.128`：只切**最后一个**点，`.128` 作为名字的一部分保留。于是它看起来像扩展名却不是，而真正的扩展名（`.mp3`）不可见。与此同名不同格式的 `小镇姑娘-陶喆.flac`、`小镇姑娘-陶喆.96.amr` 分别显示为 `music\小镇姑娘-陶喆` 与 `music\小镇姑娘-陶喆.96` —— 两者**不同**（原文「文本完全相同」是误读，见文末更正段）。

---

## 2. `name` 与 `id` 的语义差

| 维度 | `TrackInfo::name` | `TrackInfo::id` |
|---|---|---|
| 生成 | `FileProperties::parseFileName()`，**依赖分隔符形态** | `deriveMusicId()`（`sdk/MusicPlayList.cpp:253`） |
| 形态 | 相对/半路径片段，**无保证**（见 §1.2 的空串分支） | 绝对化 → 词法归一（消 `.`/`..`）→ 分隔符统一 `/` → Windows 宽字符小写折叠 |
| 唯一性 | 不唯一（同名文件、同曲多格式） | **不保证列表内唯一**（`addMusic` 无去重，同路径入列两次得两条同 `id`） |
| 稳定性 | 随分隔符/根形态变化 | 只做词法处理、不碰文件系统，文件删除后同一路径的键不变 |
| 可否反推磁盘路径 | 否（已丢目录语义） | **可以，但大小写已丢失** |

`id` 反推路径的直接后果：Windows 大小写折叠后 `d:/workspace/soundbridge/music/小镇姑娘-陶喆.flac` 与实际文件大小写不一致，**不能**用它直接 `QFileInfo::exists()`，必须按目录枚举后忽略大小写比较。这一点对「挂 `.lrc`」是同一条约束（见 #429）。

---

## 3. 渲染的三处叠加

### 3.1 三个来源（已确证）

| 来源 | 位置 | 管什么 |
|---|---|---|
| `MusicItemDelegate::paint` | `app/mainwindow.cpp:47-81` | 选中/播放背景块、左侧 3 px 竖条；`opt.state &= ~State_Selected` 后交给 `style->drawControl()` 画文字 |
| `style.qss` | `app/style.qss:6-25` | `#mListWidget` 的 `color` / `font-size: 15px` / `border: none`；`::item` 透明背景；`::item:selected` 与 `::item:hover` 文字色均为 `#5edcf3` |
| 内联表 | `app/mainwindow.cpp:352-361` | `QListWidget{background:transparent;border:1px solid rgba(255,255,255,32)}`、`::item{padding:4px 8px;border-bottom:1px solid rgba(255,255,255,16)}`、`::item:hover{background:rgba(255,255,255,8)}`、滚动条全套 |

### 3.2 优先级（静态推理，**未做单处改动实测**）

Qt 5 的规则是：同一属性有多条匹配时，**选择器特异性高者胜**；特异性相同时，**离 widget 更近的样式表胜**（widget 自有 > 祖先 > 应用）。据此：

- `QListWidget#mListWidget::item`（ID + 类型 + 伪元素）**特异性高于**内联表的 `QListWidget::item`（类型 + 伪元素），因此 `background: transparent` 与 `color` 由 qss 侧生效。
- 内联表的 `padding` / `border-bottom` **没有 qss 竞争者**，因此生效。
- `::item:hover` 在两边都有：qss 侧写文字色，内联侧写背景——**属性不冲突，两条都生效**。这正是「hover 与选中同为青色文字」的来源。

**未实测项**：以上为按 Qt 文档规则的推理，本票未做「临时改一处、观察另一处是否失效」的验证。裁决票若要以「并回 qss」为落点，应先做这一次单变量验证（成本约 10 分钟，改 `mainwindow.cpp:352` 一行后重建 app）。

### 3.3 现象对齐（已实测）

实机点击第 5 行后截图：播放行有竖条 + 背景块，而**另一行的文字呈青色**。按 §3.2 的推理，该青色只能来自 `::item:hover`（真光标位置）或 `::item:selected`——两者视觉完全相同，**从截图无法归因**。这本身就是「同一视觉通道承载两种语义」的直接证据，与 §3.2 的「两个标记必须同时可区分」相悖。

---

## 4. 状态通道的数值

`app/mainwindow.cpp:193-196` 定义，`QWidget` 底色为 `#25242a`（`app/style.qss:1-3`）。

| 常量 | RGBA | 合成到 `#25242a` 后 | G 通道 |
|---|---|---|---|
| `kSelectBg` | (94,220,243,48) | `#304750` | 71 |
| `kPlayBg` | (94,220,243,70) | `#355761` | 87 |
| `kPlayBgSelected` | (94,220,243,90) | `#396571` | 101 |
| `kPlayBar`（竖条） | (94,220,243,200) | 接近实色 | 220 |

相邻两档的 **G 通道差为 16 与 14**（满量程 255 的 6.3% / 5.5%）。G 是人眼最敏感的通道，但这是**整行大面积色块**的差异，不是细线——在 §3.2 要求「同屏同时可区分」的场景下，实际可区分性主要落在 3 px 竖条上，背景色贡献很弱。**§7 `UI-V4`（选中、播放中、hover 三种视觉状态可区分）按截图目测是「勉强通过」，靠的是竖条而非背景。**

---

## 5. 尺寸与量纲（已实测）

| 项 | 值 | 出处 |
|---|---|---|
| 字号 | `pixelSize 16`、`QFont::Medium` | `app/mainwindow.cpp:343-346` |
| 行高 | `QFontMetrics(16px Medium).height() + 10`，实测 ≈ 26 px | `:350-351` |
| 列表宽度 | 310 px（最小同值） | `:336`、`:421` |
| 可见行数 | 默认 1200×720 下约 13–14 行 | 截图量测 |
| 省略 | `ElideRight`，**无 tooltip** | `:349` |
| 长名实测 | `music\俱乐部音乐循环-Freesound` 恰好不省略；再加 4–5 个汉字即触发省略 | 截图量测 |
| 滚动条 | 6 px 宽、handle `rgba(255,255,255,60)`、无槽背景、`min-height 24` | `:357-361` |

滚动条在 21 曲时几乎不可见（列表 13–14 行即满，滚动条出现但极细）；千曲时用户无法从 handle 长度判断总量级。

---

## 6. 两套视觉语言（已确证）

| 维度 | 主列表 `mListWidget` | 播放列表面板 `mPanelList` |
|---|---|---|
| 字号 | 16 px Medium | 13 px（`app/style.qss:124`） |
| 播放中标记 | delegate 自绘背景 + 3 px 竖条，文字粗体由 `drawControl` 决定 | `item->setFont(bold)` + `setForeground(QColor(94,220,243))`（`app/popuppanel.cpp:434-440`） |
| 行内边距 | `4px 8px` + 行底 1 px 分隔线 | `2px 6px`，无分隔线（`:127-129`） |
| hover | 内联表 `rgba(255,255,255,8)` | qss `rgba(255,255,255,12)` |
| 渲染机制 | 自绘 delegate | 纯 qss + item 属性 |

同一份 `viewState.playlist` 在两类视图上是两种外观，维护与判据成本各一套。

---

## 7. 判据影响面

| 判据 | 原文要点 | 改条目文本 | 改颜色/通道 | 并回 qss |
|---|---|---|---|---|
| `UI-L1` | 列表条目文本与文件名一致（含相对路径形态） | **必须改写**（现文本是「根片段 + 名」，不是文件名） | — | — |
| `UI-L2` | 第 2 行同时具备选中与播放中标记 | 不受影响 | **需加「两标记独立可辨」的量化口径** | — |
| `UI-L4` | 点击滚动区外/越界无可见变化 | — | — | 需防选择器漏配 |
| `UI-L5` | 新行居中可见、旧行标记清除 | — | 与通道无关 | — |
| `UI-V2` | 960×540 下无重叠无裁切、列表出滚动条 | 若加右侧元信息需重测 310 px 下省略 | — | — |
| `UI-V4` | 选中/播放/hover 三态可区分 | — | **本判据就是目标** | — |
| `UI-V6` | 样式表选择器只能指向 §1.3 锚点 | — | — | **需扩为「含内联表」** |

规格 §3.1 的三条（原样显示、不解析路径、`music\...` 属预期）与 `UI-L1` 是同一套口径，改展示文本需要**同时**改 §3.1、`UI-L1`，并为 §3.2 / `UI-V4` 增补通道分离的口径。按项目纪律，既有行一字不动，全部以注记形式挂载。

---

## 8. 未实测项（供裁决票补齐）

1. **内联表与 qss 的优先级单变量验证**（§3.2）——建议裁决前做，成本约 10 分钟。
2. **千曲量级的重建耗时**：`setUpdatesEnabled(false)` + `clear()` + N×`addItem` + `doItemsLayout()` 在 1000 条下的墙钟。现有代码用批量禁用重绘 + `setUniformItemSizes(true)`，预期线性，但无实测数字。
3. **§1.2 的「全反斜杠根」分支**：用 `addMusicDirectory("D:\\...\\music\\")` 构造一次，确认列表行是否为空串。若为空，则缺陷的严重度高于「前缀难看」。
4. **省略点精确字符数**：310 px 宽下按当前字体能容纳的汉字数，需要逐字实测（截图估读会偏）。

---

## 9. 对裁决的输入（不含裁定）

- 展示文本的可辨识性缺口**无法在不动 SDK 的前提下完整解决**：格式与时长不在 `TrackInfo` 里，`PlayerViewState` 也只有当前曲目的 `durationMs`。
- 但**「去掉目录前缀」这一半可以在 app 侧解决**——`id` 已含完整绝对路径，app 可由 `id` 取基名；代价是 §3.1 与 `UI-L1` 的口径改写，且引入「app 侧解析路径」这一被 §3.1 明文禁止的动作。
- 行状态通道的分离（hover 只动背景、选中占背景块、播放占竖条+字重）**不依赖任何 SDK 改动**，成本集中在 `MusicItemDelegate::paint` 一处 + `style.qss` 一条规则。
- 内联表并回 `style.qss`、`UI-V6` 扩为「含内联表」是纯收敛，不改变任何可见结果。

---

## 更正（2026-12-06）

本节更正上文两处（§「四条事实」第 3 条、§1.3 末句）关于「同名不同格式出现**完全相同**文本」的结论。该结论来自对一张低分辨率截图的目视读数，**与源码推导和原始截图复核不符**，应予撤回。

**源码推导（确定）**：`parseFileName()` 对 `fileName` 只切**最后一个**点段，不做任何格式白名单。于是同一曲三个文件得到三个不同字符串：

| 磁盘文件 | 显示文本 |
|---|---|
| `小镇姑娘-陶喆.128.mp3` | `music\小镇姑娘-陶喆.128` |
| `小镇姑娘-陶喆.96.amr` | `music\小镇姑娘-陶喆.96` |
| `小镇姑娘-陶喆.flac` | `music\小镇姑娘-陶喆` |

**原始截图复核**：`.workbuddy/shot-list3.png` 中可见行为 `…陶喆.128`、`…陶喆`（`.96` 那行当时在滚动区外），无重复行。

**因此修正诉求起点**：本图的真实问题不是「条目文本丢失唯一性」，而是两件独立的事——

1. **格式不可见**：`.flac` 与 `.amr` 两行的区分信息只有 `96` 这个**比特率**伪后缀，无任何格式标签；`.128` 同样冒充扩展名。
2. **零信息前缀占位**：每行以 `music\` 开头（曲库根的末段被 `fullPath` 混合分隔符带进 `fileName`），列表宽 310 px 下稳定占用约 6 字符。

「文本重复」只在**构造情形**下成立（同一 `基名.后缀`、不同真实扩展名，如 `X.128.mp3` 与 `X.128.flac`），当前回归素材中没有该情形。

**对裁决的影响**：可辨识性不再是缺陷级问题，`TrackInfo` 扩 `format`/`durationMs` 的紧迫性相应下降；动机回到「格式与时长是音乐列表的常规字段」这一体验层。`#430` 的裁定据此重写。
