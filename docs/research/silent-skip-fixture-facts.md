# 静默跳过：150 处裸 return 的素材依赖分类（票 #340）

范围：`sdk/test/unit/*.cpp`（32 个文件，未做全仓递归搜索）。
口径：`^\s*return;\s*$` 计一处裸 return；「静默跳」= 守卫条件成立后直接 `return`，
不调 `skipCase`、不 `FAIL_CHECK`、不 `REQUIRE`。行号以本文件写作时的磁盘内容为准。

## 1. 结论

- 裸 `return;` 全量 **273 处**；其中 **126 处**在 `test_player_integration.cpp` 已是
  `skipCase(...)` 配套（合规），未受保护的裸 return 只有 **147 处**，此前「约 150」的盘点成立。
- 147 处里 **141 处是「守卫 + 静默返回」**（真问题），另 6 处是回调/闭包里的合法早退。
- 141 处分布：**可自造 54（38.3%）/ 需真实素材 81（57.4%）/ 环境能力缺口 6（4.3%）**。
- 依赖分类：素材（`music/` 或 `SB_MEDIA_DIR`）**132**、真实设备 **4**、网络 **0**、
  临时目录 **0**、其他 **5**（CWD 签入素材 2 + 素材属性 2 + 读取失败 1）。
- 最该先改：**`test_playlist_advance.cpp`（16 处）+ `test_random_bag.cpp`（12 处）**。
  两者 100% 只依赖 `music.wav`，且同一文件被复用两份（`:81`/`:89`），换 1 个合成 wav 即全绿，
  无风险拆除 28 处——改完这批就能在 CI 里加严而不红。

## 2. 逐文件表格

| 文件 | 处数 | 主要依赖 | 可自造 | 需素材 | 环境缺口 |
|---|---:|---|---:|---:|---:|
| `test_player_integration.cpp` | 0 | 已全量 `skipCase`（126 对） | 0 | 0 | 0 |
| `test_bad_input.cpp` | 50 | `music/` 47、设备 1、素材属性 2 | 13 | 36 | 1 |
| `test_stream_decoder.cpp` | 19 | `music/`（11 种格式） | 6 | 13 | 0 |
| `test_streaming_budget.cpp` | 17 | `music/`（ogg/flac/mp3/aac/mkv/wma） | 2 | 15 | 0 |
| `test_playlist_advance.cpp` | 16 | `music.wav` | 16 | 0 | 0 |
| `test_random_bag.cpp` | 12 | `music.wav` | 12 | 0 | 0 |
| `test_extractor_isolated.cpp` | 12 | `music/`（12 种格式） | 1 | 11 | 0 |
| `test_packet_factory.cpp` | 6 | `music/`（ape/flac/mp3/mkv/aac/ogg） | 0 | 6 | 0 |
| `test_playback_lifecycle.cpp` | 3 | `music.wav` | 3 | 0 | 0 |
| `test_player.cpp` | 1 | `music.wav`（扫目录） | 1 | 0 | 0 |
| `test_audio_device_lifecycle.cpp` | 3 | 真实音频设备 | 0 | 0 | 3 |
| `test_audio_common.cpp` | 2 | CWD 下 `./1-44100_s16le_2.pcm`、`./6-48000_fltp_1.aac` | 0 | 0 | 2 |
| **合计** | **141** | | **54** | **81** | **6** |

`test_playback_lifecycle.cpp` 第 4 处（`:475`）在 `FAIL_CHECK` 之后，不算静默，未计入。

### 2.1 按依赖分类（票面 ①~⑥）

| 类别 | 处数 | 代表行 |
|---|---:|---|
| ① `music/` + ② `SB_MEDIA_DIR` | 132 | `test_packet_factory.cpp:199`、`test_playlist_advance.cpp:101` |
| ③ 真实音频设备 | 4 | `test_audio_device_lifecycle.cpp:52,62,112`、`test_bad_input.cpp:989` |
| ④ 网络 | **0** | 全部走 `MockHttpServer`（`127.0.0.1:0`），见 §3 |
| ⑤ 临时目录可写 | **0** | 合成失败一律 `FAIL_CHECK`（`test_playback_lifecycle.cpp:475`）或 `skipCase` |
| ⑥ 其他 | 5 | `test_audio_common.cpp:60,123`、`test_bad_input.cpp:1632,1779`、`test_streaming_budget.cpp:438` |

①②无法按处数机械拆分：`RealMediaFixture::mediaDir()` 先读 `SB_MEDIA_DIR`，缺失才回退
`<repo>/music`（`sdk/test/fixtures/RealMediaFixture.hpp:13-36`）。所以 132 处是「二选一」，
同一个守卫在 CI（不设 `SB_MEDIA_DIR`）与实际取值都落回仓库 `music/`。

`fixture.exists()` 的语义是「能被 `FileSource` 打开」，不是「磁盘上有文件」
（`RealMediaFixture.hpp:98-105`），因此中文名素材的守卫在 Windows 上等价于编码可用性判据。

## 3. 合成资产先例清单

| 先例 | 手法 | 生成成本 |
|---|---|---|
| `test_bad_input.cpp:46-105`（`TempFileSet`） | 「坏输入素材一律字节手术合成到系统临时目录，不入库」；读源走 `FileSource` 与生产线同路径；析构删净 | 一次性类，已存在 |
| `test_bad_input.cpp:929,965,1121…` | 对 `music/` 真素材做截断/改字节（`keepPercent`、改采样率、改块长）后再喂 | 每例 5~10 行 |
| `sdk/test/fixtures/SyntheticWav.hpp:13-64` | 44 字节 RIFF 头 + PCM16/44.1k/双声道；`makeSilentWavBytes`（全零，EOS/欠流）、`makeToneWavBytes`（方波，防「全零即静音」误判） | 1 行调用，内存内生成 |
| `test_playback_lifecycle.cpp:56-74,190-196`（`PatternPcmExtractor`） | 纯内存假 extractor，内容带位置指纹；`30000 ms × 96 B/ms = 2.88 MB ≈ 11×256 KB`，正好是「≥10×ring」的 seek 素材，零文件 | 类已存在，改字节数即可 |
| `test_player_integration.cpp:1625-1626` | `makeSilentWavBytes(20)` = 3.53 MB ≈ 13.8×256 KB，双轨长素材 | 1 行 |
| `sdk/test/fixtures/TempMediaDir.hpp:19-64` | 临时目录带 pid（`ctest -j4` 不互撞），`file()` 登记、析构删除 | 1 行 |
| `sdk/test/fixtures/` 目录 | 仅 4 个头：`RealMediaFixture.hpp`、`SyntheticWav.hpp`、`TempMediaDir.hpp`、`TestProcess.hpp`；**无音频二进制** | — |
| `sdk/test/mocks/HttpMocks.hpp:1-20` | `MockHttpServer` 在 `127.0.0.1` 的 `bind :0` 私有端口，含断流注入与 ICY 端点；`test_http_source.cpp:41`、`test_live_source.cpp:161` 复用 | 类已存在 |

网络之所以记 0：`HttpMocks.hpp:9-10` 明确「素材来自 `RealMediaFixture::mediaPath("music.wav")`
的固定本地副本」——mock 解决了网络，但仍继承 `music.wav` 的依赖。若 `music.wav` 换成合成 wav，
HTTP/LIVE 套件可整体脱离真素材。

`256 KB` 是播放队列高水位（`test_player_integration.cpp:55,1321,1375`）；
`AudioRingBuffer::kDefaultCapacity` 为同量级（`test_playback_lifecycle.cpp:192,359`）。

### 3.1 结论分类

- **可自造 54**：`test_playlist_advance` 16、`test_random_bag` 12、`test_bad_input` 13、
  `test_stream_decoder` 6、`test_playback_lifecycle` 3、`test_streaming_budget` 2、
  `test_extractor_isolated` 1、`test_player` 1。全部是「要一段能解码的 WAV/PCM」。
- **需真实素材 81**：ape/flac/mp3/ogg/aac/m4a/asf/wma/amr/aiff/mkv 等容器与编码形态，
  仓库没有编码器也没有签入样本，只能靠 `SB_MEDIA_DIR` 外部供给。
- **环境能力缺口 6**：3 处需真实声卡（`test_audio_device_lifecycle`）、1 处设备（`test_bad_input:989`）、
  2 处依赖 CWD 恰好是 `sdk/test` 的签入 PCM/AAC（`test_audio_common:60,123`）。

## 4. `ciStrict()` 语义

`test_player_integration.cpp:78-107`（原样）：

```cpp
// 素材缺失 / 设备打不开时，用例必须走这条路径：本地打印原因并计入 skipped，CI 里
// 直接判失败。以前用裸 return 当通过，绿色用例里藏着一批什么都没验证的路径。
int g_skipped = 0;

bool ciStrict()
{
    const char *ci = std::getenv("CI");
    return ci != nullptr && (std::strcmp(ci, "true") == 0 || std::strcmp(ci, "1") == 0);
}

void skipCase(const char *reason)
{
    std::printf("SKIP: %s\n", reason);
    ++g_skipped;
    if (ciStrict()) {
        FAIL_CHECK("skip not allowed in CI: " << reason);
    }
}
```

- 生效条件只有一个：环境变量 `CI` 精确等于 `"true"` 或 `"1"`。没有 CI 自动探测、
  没有编译期开关、没有 CMake 注入。
- `skipCase` 本地不再静默：打印 `SKIP: <原因>` 并在进程退出时由 `atexit` 打印 `skipped=N`
  （`:89-98`），把「跳过了什么」变成可审计输出。
- 全仓引用确认：`ciStrict` / `skipCase` **只出现在 `test_player_integration.cpp`**
  （在 `sdk/test/**`、`app/`、`sdk/**`、`cmake/`、`.github/` 内 Grep 均无第二处）。
  其余 31 个测试文件完全没有这套机制。
- CI 侧现状：`sdk-windows.yml:46-48` 只注入 `SDL_AUDIODRIVER=dummy`（无头 runner 无声卡），
  未显式设 `CI`——依赖 GitHub Actions 自动注入的 `CI=true`，`ciStrict()` 因此在 CI 内生效。

## 5. 「先加严会打红」的文件清单

把裸 return 统一换成 `skipCase` 语义（CI 下 `FAIL_CHECK`）后，立刻变红的文件：

| 文件 | 会红处数 / 总处数 | 原因 |
|---|---|---|
| `test_packet_factory.cpp` | 6 / 6 | ape、flac、mp3、mkv、aac、ogg 全无合成能力 |
| `test_extractor_isolated.cpp` | 12 / 12 | 同上，且是 12 种格式各一例 |
| `test_bad_input.cpp` | 49 / 50 | 36 处非 WAV + 2 处素材属性（ID3v1 尾、moov 在尾）+ 1 处设备 |
| `test_stream_decoder.cpp` | 13 / 19 | 13 处非 WAV 编解码 EOS 判据 |
| `test_streaming_budget.cpp` | 15 / 17 | 预算判据依赖真实包长/页表，不能换假素材 |
| `test_audio_device_lifecycle.cpp` | 3 / 3 | 需真实声卡；CI 用 dummy 驱动，`open()` 成功才不跳，属「偶发红」 |
| `test_audio_common.cpp` | 2 / 2 | 依赖 CWD=`sdk/test` 与签入的 `1-44100_s16le_2.pcm`、`6-48000_fltp_1.aac` |

**加严后仍绿（只要补合成素材）**：`test_playlist_advance.cpp`（16）、
`test_random_bag.cpp`（12）、`test_playback_lifecycle.cpp`（3）、`test_player.cpp`（1）
——共 32 处，零风险。

## 6. 建议

先补素材、再加严，且分批：第一批只动 100% 合成可替的 4 个文件（32 处），
第二批把 `test_bad_input`/`test_stream_decoder`/`test_streaming_budget` 的 WAV 子集（21 处）
改成 `TempMediaDir` + `makeToneWavBytes`，最后才给「需真实素材 81 处」加 `skipCase` 并
在 CI 里注入 `SB_MEDIA_DIR`（否则直接加严必然打红 §5 前五行）。

## 7. 待复核项（本次未运行 git）

`sdk/test/AGENTS.md:31-46` 仍在教 `if (fixture.exists(...)) { ... }` 写法，是裸 return 的温床，
建议同步改成 `skipCase` 模板。`music/` 是否随仓库下发只有代码文案可证
（`test_packet_factory.cpp:200`「素材未随仓库下发」），需主会话用 `git ls-files music` 复核；
若确实未入库，则 CI 中 132 处素材守卫全部命中，加严前必须先落 `SB_MEDIA_DIR` 方案。

## 8. 主会话补充取证（2026-11-29，含一处对 §7 的更正）

- **`music/` 已随仓库下发**：`git ls-files music | wc -l` = **21**，含 `music.wav`、`music/ring.wav` 与 ape/flac/mkv/wma/asf/amr/aiff/alac/w64 等 11 类形态。§7 的「需 `git ls-files` 复核」到此结案，**结论与 §5 的担心相反**：CI 上这批守卫不会因「文件不存在」而命中。
- 因此 141 处静默跳过的**现实后果被下调**：它不是「CI 上正在藏失败」，而是「一旦 `fixture.exists()` 因非缺文件的原因返回 false，就会静默变绿」。`fixture.exists()` 的语义是「`FileSource` 能打开」（`RealMediaFixture.hpp:98-105`），能触发它的非缺文件原因至少四类：编码路径不可用、非 ASCII 名在 Windows 上的编码退化、素材被截断、读权限。
- **不变的部分**：`ciStrict()` 仍只覆盖 `test_player_integration.cpp` 一个文件（§4 已证）；141 处裸 `return` 仍是「失败即通过」的结构，与素材是否入库无关。
- 对 #344 裁决的影响：可选方案从「先补素材再加严」变为「**先确认 CI 上真实的跳过率（跑一轮打印 `skipped=N`），再决定加严力度**」——因为「加严会打红 §5 前五行」的前提（素材缺失）不成立，直接加严可能代价远低于预估。
