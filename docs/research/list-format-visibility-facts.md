# 列表行内格式当前是否可读（时点事实）

> 研究票 [#488](https://github.com/wt159/SoundBridge/issues/488)，地图 [#487](https://github.com/wt159/SoundBridge/issues/487)。
> **时点快照**：2026-12-11，master `c222b5930`（Windows 10/11 x64，96 DPI，Qt 5.14.2 MinGW730 动态库，实物为 `build/app/SoundBridge.exe`）。
> 前提：判据不以字面像素 / 色值为通过条件（`doc/app-ui-spec.md` §7 首行 + §7 更正七）。本文据此只给**闭式与量测结果**，不提议任何像素阈值。
> 行号为时点值，冲突以源码为准；本文件只记事实与指针，不含裁定。

> **归档时补注（2026-12-11，随规格 PR 进 master，裁决 [#492](https://github.com/wt159/SoundBridge/issues/492)）**：§8 第 1 条的「6 px 规则失效的根因未定位」已在同日结清——机制是**构造时有无父**而非对象名（`QAbstractScrollArea` 构造期即建滚动条子控件，此时尚未 `setObjectName`，祖先选择器 `QListWidget#mPanelList QScrollBar:vertical` 匹配失败且结果被 `QStyleSheetStyle` 缓存；主列表恰好无父构造，首次 polish 推迟到 `show()`）。§8 第 2 条问的「288 / 6 / 17 应取哪个」同批裁定：行宽取 `viewport()->width()`，滚动条宽度是样式偏好、不是契约。现行口径以 [`doc/app-ui-spec.md`](../../doc/app-ui-spec.md) §7 更正九为准；本文其余量测值不变。

## 摘要（一句话版）

**今天格式完整可见**：`music/` 现 21 条素材在主列表（名称区 236 px）与播放列表面板（名称区 218 px）下**一条都没有被截断**，最紧的一条只余 8 px。原因不是"槽很窄"，而是这批素材本身就短（最长 228 px）；`ElideMiddle` 并不保证保住扩展名——它是"头尾各加一个字素簇"的**字数对半**，不是像素对半。

## 1. 量测入口：字体到底来自哪里

| 元素 | 字号来源（唯一） | 字体族来源 |
|---|---|---|
| 主列表 `#mListWidget` | `app/mainwindow.cpp:349-352` `setPixelSize(16)` + `QFont::Medium`；**qss 副本已在 `ebccf65af`（#475 / 审计 #474）删除**，现 `app/style.qss` 的 `#mListWidget` 段无 `font-size` | `app/main.cpp:129-162` `initCJKFont()` 的**方案 B** |
| 面板 `#mPanelList` | `app/style.qss:154` `font-size: 13px`；`app/popuppanel.cpp:212-229` **没有** `setFont` ⇒ 面板的字号唯一来源仍在 qss，不在代码 | 同左 |

**更正一处流传的前提**：`initCJKFont()` 是"先找系统 CJK 族，找不到才加载 qrc 内 `NotoSansCJK-Regular.ttc`"。本机 `QFontDatabase().families()` 命中 `Microsoft YaHei UI`（方案 B 在第 5 个候选 `Microsoft YaHei` 上就 return），**实际渲染字体不是捆绑 ttc**。因此"探针必须用同一 ttc"只对 `UI-P4` 环境成立；生产环境的度量必须用 `Microsoft YaHei UI`，否则度量偏差可达数 px（§5 给两组数）。捆包 ttc 的 `families.first()` 是 `Noto Sans CJK JP`（不是 SC），属既有时点事实，与本题无关但影响 `UI-P4` 的可复现性。

探针构造与 app 同序：`QApplication` → `setFont`（方案 B）→ `setStyleSheet(qrc 内 style.qss 的同一份字节）` → `MainWindow(AppUiPorts{player=fake})`。

## 2. Q1 名称区宽度的闭式与实测

行内几何**全部**在委托里算（`app/listrow.cpp:79-99`），行矩形 = `opt.rect`：

```
gutter  = max(adv("--:--"), adv("99:59")) + 2·padding        // listrow::gutterWidth
nameRect = [row.left + padding, row.right − gutter]           // listrow::nameRect
⇒ nameW  = rowW − padding − gutter = rowW − 3·padding − adv
slotW   = gutter − 2·padding = adv                            // listrow::gutterRect
```

**竖条不参与这个减法**：`opt.rect.left()+0..3` 画 `kBarWidth=3`（`app/listrow.h:68`、`app/listrow.cpp:141-145`），名称区从 `left+8` 起 —— 竖条吃掉的是 8 px 内边距里的 3 px，名称区一点不让。因此票面公式里的"− 竖条"实际是 **0**；把它算进去会低估名称区 3 px。

| 场景 | rowW | padding | adv(`99:59`) | gutter | **nameW** | 依据 |
|---|---|---|---|---|---|---|
| 主列表，有滚动条（现状，21 条必出） | 300 = 310 − 2×1 border − 8 | 8 | 40 | 56 | **236** | 实测 `visualItemRect(0).width()=300`、`viewport=300` |
| 主列表，无滚动条 | 308 | 8 | 40 | 56 | **244** | 同上减 8 |
| 面板，有滚动条（现状） | 271 = 300 − 12 边距 − 17 | 6 | 35 | 47 | **218** | 实测 `list=288`、`viewport=271` |
| 面板，qss 的 6 px 真生效时 | 282 | 6 | 35 | 47 | **229** | §5 |
| 面板，无滚动条 | 288 | 6 | 35 | 47 | **235** | 实测 4 条时 `viewport=288` |

实测复核（探针输出，主列表）：

```
rowWidth=300  adv("--:--")=32  adv("99:59")=40  gutter=56  slot=40
nameWidth = rowW-padding-gutter = 236   nameWidth = rowW-3*padding-slot = 236
visualItemRect[0] = x=0 y=0 w=300 h=32   line step=31   gridSize=(0,31)
```

- 行高 31 = `QFontMetrics(16px YaHei).height()`(21) + 10（`app/mainwindow.cpp:356`）；条目矩形高 32。
- `adv("99:59")` 恒大于 `adv("--:--")`（40>32 / 41>32 / 40>28 / 35>27 / 32>24 五组全如此）⇒ 槽宽实际由**最长口径** `99:59` 决定，`--:--` 从不设限。
- `uniformItemSizes`、`spacing=0`、`gridSize` 都不参与宽度：宽度只等于 viewport 宽（§5）。

## 3. Q2 逐名截断落点（21 条，`TrackInfo.name` = 去目录的完整文件名）

`name` 形态按 §3.1 #430 注：`FileProperties::fileName` 不再剥扩展名（`sdk/MusicPlayList.h:51-84`），故 `小镇姑娘-陶喆.96.amr` 的 `name` 就是 `小镇姑娘-陶喆.96.amr`（不是 `.amr`，也不是 `小镇姑娘-陶喆`）。

主列表 `nameWidth=236`（YaHei 16 px Medium）：

| name | 宽 px | 余量 px | ElideRight 结果 | 末尾可见字符 |
|---|---|---|---|---|
| 48000_fltp_1.aac | 124 | 112 | 不截断 | `c` |
| Ringtones-耳聆网.ogg | 165 | 71 | 不截断 | `g` |
| WavinFlag.aac | 109 | 127 | 不截断 | `c` |
| music-alac.m4a | 118 | 118 | 不截断 | `a` |
| music-ape.ape | 111 | 125 | 不截断 | `e` |
| music-au.au | 93 | 143 | 不截断 | `u` |
| music-mkv.mkv | 119 | 117 | 不截断 | `v` |
| music-nsp.nsp | 109 | 127 | 不截断 | `p` |
| music-w64.w64 | 117 | 119 | 不截断 | `4` |
| music-wwsig.wsig | 136 | 100 | 不截断 | `g` |
| music.wav | 78 | 158 | 不截断 | `v` |
| ring.wav | 64 | 172 | 不截断 | `v` |
| **俱乐部音乐循环-Freesound.aiff** | **228** | **8** | 不截断 | `f` |
| **像我这样的人-毛不易.128.mp3** | **220** | **16** | 不截断 | `3` |
| 十七岁-陶喆.96.wma | 150 | 86 | 不截断 | `a` |
| **小镇姑娘-陶喆.128.mp3** | **172** | **64** | 不截断 | `3` |
| **小镇姑娘-陶喆.96.amr** | **159** | **77** | 不截断 | `r` |
| **小镇姑娘-陶喆.flac** | **134** | **102** | 不截断 | `c` |
| 摇滚乐_Freesound.m4a | 172 | 64 | 不截断 | `a` |
| **消愁-毛不易.320.mp3** | **156** | **80** | 不截断 | `3` |
| 萨克斯机.asf | 90 | 146 | 不截断 | `f` |

面板 `nameWidth=218`（YaHei 13 px）：同上 21 条**全部不截断**，最紧 34 px（`俱乐部音乐循环-Freesound.aiff` 184 px）。

结论口径：**今天不存在"截断后末尾可见字符"这一列**——没有任何一条被 `ElideRight` 动过。三首同曲变体（`.flac` / `.128.mp3` / `.96.amr`）与另两条（`像我这样的人…128.mp3`、`消愁…320.mp3`）的**格式段全部原样可见**。

余量的真实含义（裁决可引）：主列表最紧 **8 px**。槽宽 ×2（+16）或行宽 −9 px 就会开始吃掉 `aiff` 的尾巴；`像我这样的人-毛不易.128.mp3` 的余量是 16 px。面板的余量 ≥ 34 px，比主列表宽裕得多。

## 4. Q3 `Qt::ElideMiddle` 在 Qt 5.14.2 的真实行为

源码（primary source，逐行核对 v5.14.2 tag）：

- `QFontMetrics::elidedText` 是薄封装：`QStackTextEngine engine(_text, QFont(d.data())); return engine.elidedText(mode, width, flags);`（`src/gui/text/qfontmetrics.cpp`）。
- 真正的算法在 `QTextEngine::elidedText`（`src/gui/text/qtextengine.cpp`）：

```cpp
// 省略号宽度取自主字体引擎（Multi 时强制 engine(0)），不走 fallback
QFixed availableWidth = width - ellipsisWidth;
if (availableWidth < 0) return QString();
...
} else if (mode == Qt::ElideMiddle) {
    QFixed leftWidth, rightWidth;  int leftPos = from, nextLeftBreak = from;
    int rightPos = to, nextRightBreak = to;
    do {
        leftPos = nextLeftBreak;  rightPos = nextRightBreak;
        ++nextLeftBreak;  …  --nextRightBreak;  …
        leftWidth  += this->width(leftPos, nextLeftBreak - leftPos);
        rightWidth += this->width(nextRightBreak, rightPos - nextRightBreak);
    } while (nextLeftBreak < to && nextRightBreak > from
             && leftWidth + rightWidth < availableWidth);
    return …midRef(from, leftPos - from) + ellipsisText + …midRef(rightPos, to - rightPos);
}
```

由此得到四条可直接引用的结论：

1. **既不是按字符也不纯按像素，而是"像素判停 + 字素簇递增"**：每轮左侧加**一个字素簇**、右侧加**一个字素簇**，`leftWidth + rightWidth` 只用来判停。**没有 `availableWidth/2` 这种对半**，所以"头尾各占一半像素"是错的——是**头尾各占等量字符**。CJK 头 + 拉丁尾时，尾部因此获得更多像素效率。
2. **退化为单个省略号的阈值 = `adv(U+2026)`**：`width < adv("…")` 返回**空串**（不是 `…`）。本机 16 px YaHei `adv("…")=13`，实测 `w=12→''`、`w=13→'…'`、`w=14→'…'`（源码里 `availableWidth<0` 才返回空，等号继续走一遍循环）。**这个阈值随字体漂**：同一台机器上不钉族（落到默认族 + fallback）时 `adv("…")=16`，`w=13` 就是空串、`w=40` 才刚出 `'…'`——所以它也不能写字面像素。
3. **落点对"最后一个字素簇"是排他的**：循环里 `leftPos/rightPos` 指向"刚加进去的那一对"的起点，返回时用它们做切片 ⇒ 保留部分宽度**严格 < 可用宽度**，被挤出的那一对不出现。
4. 实测形状（YaHei 16，`nameWidth=236`）：

```
w=40   M='像…3'            R='像…'
w=60   M='像…3'            R='像我…'
w=120  M='小镇姑娘….amr'    R='小镇姑娘-陶喆…'
w=236  M='像我这样的人-毛不易.128.mp3'（全量，未截断）
```

`w=40` 的 `'像…3'` 是"头尾各 1 个字素簇"的直观证据：尾部只留 1 个字符，与扩展名无关。

**`QFontMetrics::elidedText` vs `QStyle::drawItemText` 口径**：一致到"同一个决策函数"，但**本仓库不经过 QStyle 那条路**。

- `QCommonStyle::calculateElidedText` 也构造 `QStackTextEngine` 并调用 `elidedText(textElideMode, textRect.width(), flags)`，与 `QFontMetrics::elidedText` 同为 **`QTextEngine::elidedText`**；差别只在"给它的矩形"——QStyle 侧用 `textRect`，会先内缩 `PM_FocusFrameHMargin`(=2) 等装饰边距，且用 `line.naturalTextWidth() > textRect.width()` 决定是否需要省略、按行处理。
- 本仓委托**把 `opt.text` 清空**再进 `CE_ItemViewItem`（`app/listrow.cpp:153-159`），QStyle 只画块与焦点框、不画字；文字由 `metrics.elidedText(name, Qt::ElideRight, nameArea.width())` 画（`listrow.cpp:179-180`）。⇒ 生产路径上**只有一处省略口径**，不存在两处漂移。
- 实测对照（同字体、同宽 236、`ElideRight`）：QStyle 路径墨迹 218 px、`fm.elidedText` 路径 219 px，**文本相同**，差 1 px 来自文本矩形原点（QStyle 从 x=4 起画）。`ElideMiddle` 的像素对照未取到干净值（底色/焦点框污染墨迹），故只给源码级结论，不给像素结论。

**`ElideMiddle` 能不能保住扩展名？** 能，但门槛是**像素**而不是"自动"：保住"最后一个扩展名"所需的最小名称区宽度（逐 px 扫描，YaHei 16）：

| name | 全宽 | `ElideMiddle` 保扩展名门槛 | `ElideRight` 保扩展名门槛 |
|---|---|---|---|
| 像我这样的人-毛不易.128.mp3 | 220 | **116** | 220（= 不截断） |
| 小镇姑娘-陶喆.128.mp3 | 172 | **116** | 172 |
| 小镇姑娘-陶喆.96.amr | 159 | **112** | 159 |
| 小镇姑娘-陶喆.flac | 134 | **116** | 134 |
| 消愁-毛不易.320.mp3 | 156 | **107** | 156 |
| 俱乐部音乐循环-Freesound.aiff | 228 | **123** | 228 |

即：`ElideMiddle` 在**约 107–123 px** 以上就能保住 4 字扩展名（现状 236 px 远超），代价是**中间段整段丢失**、头部可见字数比 `ElideRight` 少（同宽 236，对一个 381 px 的长名：`ElideRight` 显 19 字、`ElideMiddle` 显 21 字但挖掉中段：`像我这样的人-毛不易….2026.flac`）。**布局代价 0 px**（`ElideMode` 不改行宽，只改绘制的字符串），**退化代价**是 `width < 13 px` 时整行**什么都不显示**（连省略号都没有）。

## 5. Q4 `UI-P4`（无 CJK 字体）与现有断言

无 CJK 字体环境走 `initCJKFont()` 方案 C ⇒ 加载 qrc ttc，`families.first()` = `Noto Sans CJK JP`。四组量的对照（同一份代码、同一 `padding`）：

| 环境 / 字号 | adv(`--:--`) | adv(`99:59`) | gutter | nameW（现状行宽） | 最紧余量 |
|---|---|---|---|---|---|
| YaHei 16 px（本机生产） | 32 | 40 | 56 | 236（rowW 300） | 8 |
| Noto CJK 16 px（UI-P4） | 28 | 40 | 56 | 236（rowW 300） | 11 |
| YaHei 13 px（面板） | 27 | 35 | 47 | 218（rowW 271） | 34 |
| Noto CJK 13 px（UI-P4 面板） | 24 | 32 | 44 | 221（rowW 271，gutter 变小） | 38 |

- 槽宽随字体变（`--:--` 32→28、`99:59` 40→40、13 px 档 35→32），**nameW 在 16 px 档一模一样（236）**，13 px 档 +3 px。⇒ "槽宽按字体量测、不写字面像素"这条设计（§3.7）在 `UI-P4` 下是**成立**的：格式可见性不受无 CJK 字体影响，还更宽裕。
- 缩放：`QT_SCALE_FACTOR=1.5` 复跑同一探针，主列表 `adv("99:59")` 40→41 ⇒ nameW 236→**235**（Δ1，advance 取整）；面板滚动条 17→11（逻辑 px）、viewport 271→277、nameW 218→**225**。逻辑像素几何基本不随 DPI 漂移，**唯一例外是面板滚动条**（§6）。

现有断言（`app/tests/AppUiTests.cpp`，逐行核对）：

| 判据 | 实际断言 | 是否断言"名称区宽度/格式可见" |
|---|---|---|
| `UI-L1`（`:802-816`） | `list->item(i)->text() == 注入串`（`a.mp3` / `sub dir/b.flac` / `c.wav`） | **否**。判的是条目**文本**，不是绘制后的可见串；不涉及 `Elide`、不涉及行宽 |
| `UI-L8`（`:919-941`） | `formatListDuration(0/1000/215000/3600000)`；`gutter > adv("--:--")`；`gutterWidth` 幂等；`QRect row(0,0,**288**,30)` 下 `nameArea.width()>0`、`slotArea.right()==row.right()-8`、`nameArea.right()<slotArea.left()`、`nameArea.width()==row.width()-gutter-8` | **部分**：断言了闭式本身，但用的字体是 `QApplication::font()`（**默认 9 pt，不是列表的 16 px Medium**），行宽写死 **288**（§9.7.2 的该行原文写"在 310 px 下"） |

⇒ 结论两条：(a) `UI-L1` / `UI-L8` **没有任何一条**把"名称区宽度"绑到生产字体 × 生产行宽的组合上，因此**检测不到**"名称开始被截断"这类回归；(b) `UI-L8` 的 288 与 §9.7.2 描述的 310 不一致，属时点口径漂移（`QApplication::font()` 下 `adv("99:59")=31`、gutter=47、nameW=233，与生产 236 恰好接近，掩盖了字体不同这一事实）。

## 6. Q5 面板滚动条、行宽差与 `setUniformItemSizes`

- 面板宽 300（`app/popuppanel.cpp:206`），布局四边 6 px ⇒ `#mPanelList` **288**（§8.6 的 288 推算值指的是**列表控件宽**，不是行宽）。
- **`QScrollBar:vertical { width: 6px }`（`app/style.qss:168-172`）在运行期不生效**：面板滚动条实测 **17 px**（原生宽度，`sb->sizeHint()` 也是 17），viewport 271，`qss` 的 6 px 只在**重新装载样式表之后**才变成 6（viewport 282）。复现：同一进程内 A 阶段首次 `popup()` → 17；B/C 阶段反复关/开 → 仍 17；D 阶段 `qApp->setStyleSheet(同一份字节)` → 6。主列表的 `width: 8px`（`style.qss:30-34`）**首次即生效**（viewport 300），对比说明不是选择器拼写错，是面板那条规则在首次 polish 时没被取用。
- 因此**"面板垂直滚动条出现时的行宽差"今天不是 6 也不是 8，而是 17**：有滚动条 271、无滚动条 288，Δ=17（占面板宽 5.7%）。若该规则生效则为 282 / Δ=6。
- `setUniformItemSizes(true)`（两处都开：`mainwindow.cpp:354`、`popuppanel.cpp:214`）**不参与宽度**：开/关两态实测 `viewport=267`、`itemRect=267x21`、行步长 21（同字体同条目，一字不差）。它只是跳过逐行 `sizeHint` 的高度缓存优化；行矩形宽永远取 viewport 宽 ⇒ **滚动条一出现，所有行的名称区同时变窄并重绘**，不存在"按旧宽度缓存的省略结果"。
- 面板行高：13 px 下实测行步长 25（`visualItemRect` 高 25），与主列表 31 不同；两处 `gridSize` 只主列表设置。

## 7. 复现方法

环境（缺一即 `0xc0000135`）：

```bash
export PATH="/d/Qt/5.14.2/mingw73_64/bin:/d/Qt/Tools/mingw730_64/bin:/d/workspace/SoundBridge/sdk/3rdparty/dist/windows_x86_64_gcc_debug/bin:$PATH"
```

探针**不入库**：建在 `build/probe/`（`build/` 已在 `.gitignore:4`），链接 `build/app/libapp_core.a` + `build/sdk/libsdk.a`，复用**同一份** `listrow` / `MainWindow` / `PlaylistPopup`，因此量测与渲染同源。链接命令直接复用 `build/app/CMakeFiles/AppUiTests.dir/linkLibs.rsp`。

最小可复现探针（只依赖 Qt；公式照抄 `app/listrow.cpp:79-99`，不链 `app_core` 也可编译）：

```cpp
#include <QApplication>
#include <QFontMetrics>
#include <cstdio>
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QFont f = QApplication::font();          // 本机 = Microsoft YaHei UI（initCJKFont 方案 B）
    f.setFamily(QStringLiteral("Microsoft YaHei UI"));   // 显式钉住族：不设则落到默认族
    f.setPixelSize(16); f.setWeight(QFont::Medium);   // mainwindow.cpp:349-352
    const QFontMetrics fm(f);
    const int padding = 8, rowW = 300;       // 310 栏 − 2×1 border − 8 scrollbar
    const int adv = qMax(fm.horizontalAdvance("--:--"), fm.horizontalAdvance("99:59"));
    const int gutter = adv + 2 * padding;    // listrow::gutterWidth
    const int nameW = rowW - padding - gutter;
    printf("adv(--:--)=%d adv(99:59)=%d gutter=%d nameW=%d adv(ellipsis)=%d\n",
           fm.horizontalAdvance("--:--"), fm.horizontalAdvance("99:59"), gutter, nameW,
           fm.horizontalAdvance("\u2026"));
    const QString s = "像我这样的人-毛不易.128.mp3";
    for (int w : {12, 13, 14, 40, 60, nameW})
        printf("w=%-4d M='%s' R='%s'\n", w,
               qPrintable(fm.elidedText(s, Qt::ElideMiddle, w)),
               qPrintable(fm.elidedText(s, Qt::ElideRight, w)));
}
```

实测输出（本机）：

```
adv(--:--)=32 adv(99:59)=40 gutter=56 nameW=236 adv(ellipsis)=13
w=12   M=''                         R=''
w=13   M='…'                        R='…'
w=14   M='…'                        R='…'
w=40   M='像…3'                     R='像…'
w=60   M='像…3'                     R='像我…'
w=236  M='像我这样的人-毛不易.128.mp3'  R='像我这样的人-毛不易.128.mp3'
```

编译/运行（`build.sh <src>` 封装了下列三步；`probe*.cpp` 全部为一次性、取完证即删）：

```bash
g++.exe -c -std=gnu++11 -DQT_WIDGETS_LIB ... build/probe/probe.cpp -o build/probe/probe.o
cd build/app && g++.exe -g ../probe/probe.o @CMakeFiles/AppUiTests.dir/linkLibs.rsp -o ../probe/probe.exe
SDL_AUDIODRIVER=dummy ./build/probe/probe.exe      # 注入 fake PlayerCommandPort，零 SDL
```

截图取证（取证后随探针一并删除，不入库）：主列表抓图 21 行逐行完整、行尾时长槽齐全、**无省略号**；面板抓图右侧为 17 px 原生滚动条（实心槽 + 点状纹理，与主列表 8 px 细槽明显不同）、行内同样**无省略号**。

## 8. 残余不确定（登记而非忽略）

1. **面板 6 px 规则失效的根因未定位**。已证：同进程主列表 8 px 生效、面板 17 px 不生效；`qApp->setStyleSheet()` 重装后面板变 6 px。因此"首次 polish 的规则缓存"是最贴近的解释，但**未读到 Qt 侧对应代码**，也没有在 `SoundBridge.exe` 上做点开面板的真机截图对照（探针复用同一 `app_core`，但宿主是我写的 `main()`，不是 `app/main.cpp`）。
2. **面板现状 271 与 §8.6 的 288 差 17 px**，本文只给量测值，不给"应取哪个"的裁定——§8.6 注记 4 曾把"滚动条 8 vs 6 px"登记为允许差异，今天的实物是 8 vs 17。
3. `ElideMiddle` 的 QStyle 像素对照未取到干净值（§4 末），该半边只到源码级。
4. 素材只有 21 条、单根单层，"千曲量级 + 多级目录"下的名称宽度分布未测；`sdk` 侧 `name` 形态若再变（#430 的后继），本文的"全宽"列需重测。
