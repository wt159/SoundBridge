# 测试完整性欠账与 TestSdkSuite 双轨现状 · 事实快照（票 #564 / 地图 #561）

> **时点**：2026-12-16。**基线**：`master @ c3603f7c3a80471b2ca6abba36674e7d9c59fee7`（2026-12-15 09:28:02 +0800，`Merge pull request #560 from wt159/implement/error-instrumentation-spec`；`git rev-parse HEAD` 与 `origin/master` 一致，起点工作区干净）。
> **取证方式**：只读仓库源码 / 文档 / CMake / workflow，只读 `git log` / `git show` / `git diff`，CI 日志取 `gh run view 49438634485 --log`（工作流 `sdk-windows`，run URL `https://github.com/wt159/SoundBridge/actions/runs/49438634485`，`headSha=c3603f7c…`，`conclusion=success`，创建 `2026-12-15T01:29:13Z`）。本快照经 git plumbing 写入独立分支 `research/test-integrity-facts` 的 `docs/research/test-integrity-facts.md`，未改主工作树中任何 tracked 文件；未在本机跑构建 / 测试 / 覆盖率。
> **性质**：本文件是**时点快照**，不是登记册、不是规格。行号会漂移，以 `文件:行` + 原句 / 命令复核为准；`docs/research/` 下旧快照（如 `testsdksuite-migration-eval.md`、`silent-skip-fixture-facts.md`、`coverage-baseline-facts.md`）均为各自时点值，本文已按当前 `master` 重核。
> **符号约定**：`【事实】` 为命令 / 日志 / 源码直接可见；`【推断】` 为由事实推出但未直接打印，已在文中标注。

---

## 0. 方法与计数口径（所有数字可复现）

| # | 命令（只读） | 输出 |
|---|---|---|
| C1 | `git rev-parse HEAD` / `git branch --show-current` / `git status --short` | `c3603f7c3a80471b2ca6abba36674e7d9c59fee7` / `master` / 空 |
| C2 | `git grep -E "^[[:space:]]*TEST_CASE\(" -- 'sdk/test/unit/*.cpp' \| wc -l` | **702**（当前）；同命令 `git grep … 7912e9aaf` = **670**（规格 §1.1 基线） |
| C3 | 有 `TEST_CASE(` 的 `sdk/test/unit/*.cpp` 文件数（`UNIT_TEST_SOURCES` 中 `unit/test_*.cpp` 同样计数） | **32** 个 doctest 文件（另有 `UnitTestsMain.cpp`）；`7912e9aaf` 时 30 个（后新增 `test_file_search.cpp`、`test_log_housekeeping.cpp` 各 5 例） |
| C4 | 排除 `//` 注释行后按词法匹配 `CHECK\|REQUIRE\|FAIL_CHECK\|CHECK_MESSAGE\|CHECK_FALSE\|REQUIRE_FALSE\|CHECK_THROWS\|CHECK_NOTHROW\|WARN` | **3292**（当前）/ **3017**（`7912e9aaf`）；若按 `grep -rEho "\b(CHECK\|REQUIRE\|…)\b"` 子串口径为 3303（含注释 / 字符串，口径不同，勿混用） |
| C5 | `grep -c "check(" sdk/test/TestSdkSuite.cpp` / `grep -c "^bool test_" …` / `wc -l …` | **144** / **9** / **1161** 行；`check(bool,const char*)` 定义行 `:132` + `init_logger()` 1 处 + 各业务函数 142 处 = 144 次子串命中；调用点 = **143** |
| C6 | `grep -rn "skipCase(" sdk/test/unit --include=*.cpp \| wc -l` | **214** 处（8 个文件）；其中 `real-media` 原因 / `// real-media:` 对应 **87** 处（7 个文件） |
| C7 | `grep -rn "no usable audio device\|audio device did not start\|device queue never accumulated" sdk/test/unit --include=*.cpp \| wc -l` | **30** 处（`test_bad_input.cpp:995` 1 处 + `test_player_integration.cpp` 29 处） |
| C8 | `gh run view 49438634485 --log` 过滤 `Test project / Test # / tests passed / Total Test time` | `100% tests passed, 0 tests failed out of 15`、`Total Test time (real) = 71.34 sec` |
| C9 | `git ls-files music \| wc -l` | **27**（`7912e9aaf` 时 21；增量 6 个新素材 + 1 个内容更新） |
| C10 | `grep -rn "env-dep" -- sdk/test app sdk .github scripts`（tracked） | **0** 命中 |

---

## 1. 总览（关键事实）

1. **doctest 规模已从规格基线的 670 例长到 702 例**：`7912e9aaf` 的 30 文件 / 670 例 → 当前 32 文件 / **702** 例（+32，+4.8%）；新增主要来自 `test_extractor_isolated.cpp`（12→19）、新增 `test_file_search.cpp`（0→5）、`test_log_housekeeping.cpp`（0→5）、`test_playlist.cpp`（44→50）等（逐文件增量见 §2.1）。规格 §1.1 / §8.3 的“670 例”是历史盘点值，**不是现值**。
2. **`TestSdkSuite.cpp` 已是 1161 行 / 9 个 `test_*` 定义 / 143 处 `check()` 调用点**（`grep -c "check("` = 144），比 #359 评估基线（`000d3d191`：1042 行 / 9 函数 / 131 调用点 / grep 132）多 **+12 处断言**，全部来自 `test_player_api()`（46→58）；`extractor_spec` 仍 58 处但内容被 #527 收紧（AMR 换真素材与精确断言）。
3. **#367 的建议 1 已落地且当前仍成立**：`sdk/test/CMakeLists.txt:117-124` 是 `sdk_extractor_iso_tests`（`COMMAND … TestSdkSuite extractor_iso`），`sdk_all_tests` 只剩注释（`:113` 提及）；CI run `49438634485` 中该目标 0.08 s 通过。7 个 legacy ctest 目标 + `all` 手动组共 8 个 group；`all` 未注册。
4. **§8.3 各项现状**：670 例逐例变异取证仍是 **D 维持登记**（无清单、无 harness，D-2 的 3 个文件各已有 1 条“能红变异”文件级记录）；真实容器依赖现为 **87 处 `skipCase` 站点**（规格 81 处是 11-29 口径），依赖素材现已全部随 `music/` 入库（27 个文件），CI 本轮 15/15 绿 ⇒【推断】0 次跳过；6 处环境能力缺口已消除 5 处，ENV-4 仍活跃（`test_bad_input.cpp:995`），另发现 `test_player_integration.cpp` 有 29 处设备能力 `skipCase` 未登记在 §4.4；3 例弱判保持 `// weak:`；`test_player_integration.cpp` 的 `==` 门控**未改**（现值 `:2246`）；`test_random_bag.cpp` 仅剩 1 例依赖真实洗牌的检出概率（J1，旧实现假通过率 0.094%），且有 J2 确定性兜底；legacy `TIMEOUT 1500s` 仍全部 1500，实测最慢 `sdk_media_smoke` 3.85 s（约 390 倍余量）。
5. **`TestSdkSuite` 双轨保留有实证理由**：仍有 doctest 未覆盖的独有面（整目录 `test_media_smoke` 的 `SB_MEDIA_DIR/FILTER/LIMIT` 冒烟、公开层 `Player::moveTrack/setPlaylistOrder` 调用链仅在此文件测、legacy `test_extractor_spec` 的 `bitsPerSample`/`format` 字段断言），删除或迁移都不是“判据补齐”而是口径重构；#359 结论未变。

---

## 2. `doc/test-integrity-spec.md` §8.3 逐项现状

### 2.1 ① 670 例存量逐例变异取证

**规模变化（事实）**：基线 670 例（`7912e9aaf`，30 个文件）→ 当前 702 例（32 个文件）。逐文件 `TEST_CASE` 增量：

| 文件 | 7912e9aaf | HEAD |
|---|---:|---:|
| `test_extractor.cpp` | 49 | 50 |
| `test_extractor_isolated.cpp` | 12 | 19 |
| `test_file_search.cpp`（新增） | 0 | 5 |
| `test_log_housekeeping.cpp`（新增） | 0 | 5 |
| `test_player.cpp` | 14 | 17 |
| `test_player_integration.cpp` | 50 | 51 |
| `test_playlist.cpp` | 44 | 50 |
| `test_resample_formats.cpp` | 20 | 22 |
| `test_stream_decoder.cpp` | 42 | 44 |
| 其余 23 文件 | — | 不变 |
| **合计** | **670** | **702** |

- **清单在哪**：【事实】仓库内**没有**逐例变异清单，也没有 `docs/research/*` 之外的判据表副本；`doc/test-integrity-spec.md` §6.2 只列 D-2 三个“触碰即补”文件（`test_switch_pending.cpp` 9 例、`test_playlist_advance.cpp` 19 例、`test_random_bag.cpp` 12 例）。全仓 `scripts/` / `tools/` / `.github/` 中 `git grep -lE "变异|mutation"` 为空（0 个文件）；`git ls-files | grep -iE "mutat|变异"` 只命中 `sdk/3rdparty/boost…` 的 `permutation` 文件，与变异测试无关。
- **有无 harness**：【事实】无 C++ 变异框架 / 驱动脚本。`scripts/` 现有文件：`audit_invariants.py`、`audit_src_deps.py`、`coverage/run_linux.sh`、`metrics_report.py`、`run_player.ps1`、`run_sdk_tests.ps1`、`setup_linux_env.sh`、`setup_windows_env.ps1`、`smoke_install.ps1`、`ui.py`、`verify_package.ps1`；均不做源码变异。工具链是 MinGW g++ 7.3 + Qt 5.14.2（`.github/workflows/sdk-windows.yml`），无 Mull/LLVM 适配（规格 §6.1 已否决）。
- **自动化可行性与成本**：【事实】全量 = 702 例 × 至少 1 变异点；规格 §6.1 的“77 s/轮、以周计”估算在用例 +32 后只会更高；本轮 CI 全量 `ctest -R sdk_ -j4` 实测 71.34 s（仅跑一次正常绿，非变异）。【推断】无专门 harness 时，每变异点需改生产源码 + 重编译 + 重跑目标并用 `git checkout --` 还原，人工成本以周计，现状下不具可行性。
- **是否已被 CI 反复验证**：【事实】CI 只证明“当前实现下正常绿”（run `49438634485` 15/15 通过）；不打印每例的变异杀伤记录。仓库内现有可审计的“必红”记录只有 **10 条源码注释**（5 个文件）：`sdk/test/fixtures/SyntheticWavFixture.hpp:32`、`test_extractor_isolated.cpp:286/381/433`、`test_live_source.cpp:337/386/436`、`test_playlist_advance.cpp:153`、`test_random_bag.cpp:121`、`test_switch_pending.cpp:129`。
- **D-2「触碰即补」现状**：【事实】三文件已由提交 `f1d7975e2`（“test: 消除 ENV-5/6 的 CWD 依赖 + 三个零痕迹文件补必红取证（#354 / #357）”）补了**文件级**变异注释，各 1 条：
  - `test_switch_pending.cpp:129-130`：`switchPending() 改成恒返回 false ⇒ 本套件 8 例 / 10 断言判红，消息 CHECK( false == true )（#357 res）`；
  - `test_playlist_advance.cpp:153-155`：`advanceToNextTrack() 的 Sequential 候选循环 for (size_t index = currentIndex + 1; ...) 改成 currentIndex ⇒ 末尾/单曲两条 CHECK(advanceToNextTrack() == false) 判红（#357 res，实测 2 例 / 2 断言）`；
  - `test_random_bag.cpp:121-123`：`reshuffleRandomBag() 把 if (entry == nullptr || entry->uid == currentUid) 改成只判 nullptr ⇒ 本套件 9 例 / 21 断言判红（#357 res，消息含 CHECK( 9 == 8 )）`。
  - 这些是每文件 1 个变异点的记录，**不是**逐例补齐；三文件仍分别有 9 / 19 / 12 个 `TEST_CASE`。
- **可清等级**：**D（维持登记）**。D-2 继续“触碰即补”；全量 670（现 702）例一次性补齐被 §6.2 否决，且无工具支撑。

### 2.2 ② 真实容器依赖（规格 81 处 → 当前 87 处）

**【事实】当前 `real-media` 相关的 `skipCase` 站点共 87 处、分布在 7 个文件**（注释 `// real-media:` 86 处 + `test_stream_decoder.cpp:440` 在循环内动态构造 reason 的 1 处）：

| 文件 | 处数 | 具体 `skipCase` 行号（`sdk/test/unit/…`） | 依赖素材 / 编码形态 |
|---|---:|---|---|
| `test_bad_input.cpp` | 34 | 930, 968, 1118, 1147, 1177, 1204, 1232, 1251, 1549, 1583, 1617, 1658, 1712, 1806, 1825, 1841, 1860, 1877, 1893, 1913, 1958, 2011, 2028, 2051, 2082, 2122, 2155, 2238, 2286, 2339, 2399, 2453, 2483, 2529 | 字面：`像我这样的人-毛不易.128.mp3`、`Ringtones-耳聆网.ogg`、`小镇姑娘-陶喆.flac`、`萨克斯机.asf`、`十七岁-陶喆.96.wma`、`WavinFlag.aac`；循环：`file` / `name` / `item.name` / `wavName+mp3Name+aacName`（mp3/flac/aac/m4a/ape/amr/asf/ogg/mkv/aiff 等） |
| `test_extractor_isolated.cpp` | 12 | 38, 60, 82, 104, 126, 148, 170, 191, 213, 235, 261, 527 | aiff、flac、mp3、ogg、aac、m4a、asf、ape、mkv、wma、amr、wsig |
| `test_media_coverage.cpp` | 1 | 92（循环内 `name`） | 24 行覆盖矩阵 / 18 扩展名（aac、aif、aiff、amr、ape、asf、au、flac、m4a、mka、mkv、mp3、nsp、ogg、opus、w64、wav、wma），另含 `music.wav`、`ring.wav`、`music-s24.wav`、`music-aif-24bit.aif`、`music-alac.m4a` 等 |
| `test_packet_factory.cpp` | 7 | 202, 254, 339, 417, 498, 567, 614 | ape、flac、mp3、mkv、aac、ogg、aiff |
| `test_packet_supply.cpp` | 1 | 79 | mp3（`像我这样的人-毛不易.128.mp3` 派生） |
| `test_stream_decoder.cpp` | 14 | 334, 440, 614, 641, 668, 695, 722, 749, 776, 803, 830, 857, 886, 914 | flac、asf、ogg、aiff、mp3、aac、m4a、ape、mkv、wma、amr；`:440` 的 `item.fileName` 为 `music-opus.opus` / `music-amr.amr`（`:430-431`） |
| `test_streaming_budget.cpp` | 18 | 271, 493, 533, 579, 621, 672, 723, 763, 803, 863, 892, 920, 954, 1027, 1161, 1240, 1322, 1373 | `kShortOgg=Ringtones-耳聆网.ogg`、`kLongWma=十七岁-陶喆.96.wma`、`kFlac=小镇姑娘-陶喆.flac` 及循环 `name`/`fileName`（ogg/wma/flac/mp3/aac/mkv/aiff 等） |
| **合计** | **87** | — | — |

- **相对 81 处的变化**：【事实】规格 §13 记 `E-B4（#361）` 票面 81 / 实改 85 处已落地（PR #373）；当前 87 处是 #518–#528 新增格式/用例后的现值。`git diff --name-status 7912e9aaf..HEAD -- music` 实测：新增 `music/music-aif-24bit.aif`、`music/music-aif.aif`、`music/music-amr.amr`、`music/music-mka.mka`、`music/music-opus.opus`、`music/music-s24.wav`；修改 `music/music-w64.w64`（21 → 27 个 tracked 文件）。`test_media_coverage.cpp` 的 `kMediaCases` 现为 24 行 / 18 扩展名（`:36-83`）。
- **仓内是否可替代 / 素材是否到位**：【事实】`sdk/3rdparty/dist/windows_x86_64_gcc_{debug,release}/bin/` 只有 `avcodec-58.dll` / `avformat-58.dll` / `avutil-56.dll` 等 DLL，**没有 `ffmpeg.exe` 或编码 CLI**（`find sdk/3rdparty/dist -iname "*ffmpeg*"` 只命中共享目录 `share/ffmpeg`）；仓内无编码器，无法离线合成真实容器静态帧（规格 §4.4 的 AAC 评估同结论）。因此这 87 处仍是真实容器/编解码器路径依赖，不能像 WAV/PCM 那样用 `SyntheticWav.hpp` / `TempMediaDir.hpp` 替代。
- **素材覆盖核对**：【事实】全部 15 个 `fixture.exists("字面名")` 的字面素材均在 working tree 的 `music/` 中存在（逐名核对 `PRESENT`，无 `MISSING`）；动态素材亦都被 CI 运行成功穿过（见下）。`music/` 由 git 跟踪的 27 个文件组成（`git ls-files music` = 27）。
- **`SB_MEDIA_DIR` 注入机制**：【事实】`sdk/test/fixtures/RealMediaFixture.hpp:13-36`：`mediaDir()` **先读环境变量 `SB_MEDIA_DIR`**（非空即返回，`:15-18`）；否则用 `__FILE__` 找 marker `/sdk/test/fixtures/RealMediaFixture.hpp` 并取仓库根 + `/music`（`:20-25`）；再回退候选 `../../music` / `../music` / `music`（`:27-33`）。`exists()` 的语义是 `FileSource probe(path).initCheck() == OK`（`:98-105`），不是纯磁盘存在。
  - CMake 只在 **2 个 legacy 目标**注入 `SB_MEDIA_DIR=${SDK_ROOT_DIR}/../music`：`sdk/test/CMakeLists.txt:126-134`（`sdk_media_smoke`）与 `:136-143`（`sdk_extractor_spec_tests`）。
  - `UnitTests` 相关 8 个目标（`sdk_unit_tests` + 4 个 badinput + streaming + interaction + app_ui 的文本用例）**没有**设置 `SB_MEDIA_DIR`，靠编译期 `__FILE__` 定位仓库 `music/`。机制本身可用：手动 `SB_MEDIA_DIR=<abs music>` 即可覆盖。
- **CI 上的真实命中情况**：【事实】run `49438634485` 15/15 全绿；`sdk/test/fixtures/SkipGuard.hpp:34-37` 只在 `CI ∈ {"true","1"}` 时让 `skipCase` 走 `FAIL_CHECK`（`:52-61`），GitHub Actions 注入 `CI=true`。ctest 通过时 `--output-on-failure` 不打印测试 stdout，因此日志里没有 `skipped=N` 行（`grep -i skip` 只命中构建脚本 / CMake 的 skip 文案）。【推断】既然任何 `skipCase` 命中都会让对应 test case 变红，15/15 全绿 ⇒ 本轮 CI **0 次 `skipCase` 命中**（含这 87 处真实素材守卫与全部设备守卫）；同理 `test_media_coverage` 的 `coverage matrix covered 24/24 file(s)`（CI 日志原文）也表明 24 份矩阵素材全部走完了真实解码路径。
- **可清等级**：**B（需工具或配置；当前缺陷面已清，剩余为配置/素材约束）**。理由：87 处已全部显式 `skipCase`、素材已随仓库入库、CI 实测通过；若要让构建目录脱离源码树 / 任意 CWD 也可预测运行，只需在 CMake 给 `UnitTests` 目标补 `SB_MEDIA_DIR` 注入（配置级）。若要“彻底消除”对真实容器的依赖需引入编码器，属 **C（外部条件）**，规格 §4.4 已裁定 AAC 合成不引入。

### 2.3 ③ 6 处环境能力缺口（§4.4）

**规格的 6 处来源**：`docs/research/silent-skip-fixture-facts.md` §2 表（环境缺口 6 = `test_audio_device_lifecycle.cpp` 3 + `test_bad_input.cpp:989` 1 + `test_audio_common.cpp:60,123` 2）。当前逐项：

| 编号 | 原位置 / 能力 | 当前状态（事实） | 现落点 / 证据 |
|---|---|---|---|
| **ENV-1..3** | 真实音频设备（`test_audio_device_lifecycle.cpp`） | **已消除**（#355 / PR #364） | 文件已无 `skipCase`；12 例改为分支断言：`open()` 失败支断 `ret == -1` 且 `!isOpen()`（如 `:26-40`），成功支断 `isOpen()` / `start()` / 重复 `start()` 幂等 / `close()`；`test_audio_device_lifecycle.cpp` 12 例 / 42 处 `CHECK` |
| **ENV-4** | 真实音频设备（`test_bad_input.cpp`） | **活跃（1 处）** | `test_bad_input.cpp:988-996`：`player.play()` 后 3000 ms 未到 `PlayingState` → `:995 skipCase("audio device did not start (ENV-4)")`；§4.4 仍列此条 |
| **ENV-5** | CWD=`sdk/test` + 签入 `./1-44100_s16le_2.pcm` | **已消除**（#354 / PR #372） | `test_audio_common.cpp:74-80` 用 `TempMediaDir` + 合成 PCM；注释 `:76-77` 明写“ENV-5 已消除” |
| **ENV-6** | CWD=`sdk/test` + 签入 `./6-48000_fltp_1.aac` | **已消除（仅 CWD 依赖；真实 AAC 帧仍保留）** | `test_audio_common.cpp:147-154`：`checkedInTestAsset("6-48000_fltp_1.aac")`（`__FILE__` 推导，`:14-25`）+ `TempMediaDir`；注释 `:149-152` 说明无 `ffmpeg.exe`、保留真实帧，两处均不再 `skipCase` |

**额外发现（规格 §4.4 未登记的设备能力 skip 站点）**：
- 【事实】`grep -rn "no usable audio device\|audio device did not start\|device queue never accumulated" sdk/test/unit` = **30 处**：`test_bad_input.cpp:995`（ENV-4）+ `test_player_integration.cpp` **29 处**（`:578, 619, 664, 745, 901, 967, 1084, 1131, 1196, 1284, 1325, 1373, 1417, 1469, 1510, 1557, 1655, 1722, 1781, 1904, 2021, 2227, 2332, 2386, 2447, 2502, 2571` 为 `no usable audio device…`；`:1288, 1331` 为 `device queue never accumulated enough PCM`）。这些是测试替身 / 真实设备的运行时能力守卫，不是 §4.4 的 6 处初始清单，但也属于“环境能力依赖”。
- 【事实】§4.4 要求代码注释写 `// env-dep: ENV-<n>`；`git grep -n "env-dep" -- sdk/test app sdk .github scripts` = **0** 命中（仅 `doc/test-integrity-spec.md:131,147` 有规则原文）。ENV-4 只在 `skipCase` reason 字符串里带 `(ENV-4)`（`test_bad_input.cpp:995`）。
- 【事实】CI 用 `SDL_AUDIODRIVER=dummy`：`.github/workflows/sdk-windows.yml:73`、`.github/workflows/sdk-coverage.yml:94`、`.github/workflows/release-windows.yml:104`、`app/CMakeLists.txt:128`（`QT_QPA_PLATFORM=offscreen;SDL_AUDIODRIVER=dummy`）。run `49438634485` 全绿 ⇒【推断】本轮 dummy 驱动下 `open()`/播放路径可用，30 处设备守卫均未命中；真实 Linux 无 dummy 的宿主是否命中需另测，本快照无该日志。
- **可清等级**：**C（需外部条件：真实声卡 / 专用 runner）为主，其中 5/6 已清**。剩余可立刻做的是文档/注册层面：把 `test_player_integration.cpp` 的 29 处设备守卫与 ENV-4 统一纳入 §4.4 / `// env-dep:` 口径（若按 B-4 规则严格执行，这是规格登记缺口，另开文档票即可，不改行为）。CI 侧已由 `SDL_AUDIODRIVER=dummy` 提供确定性可用设备，但“真实声卡链路”的覆盖仍需专用 runner（C）。

### 2.4 ④ 3 例弱判（#4 / #6 / #11）

【事实】对象 `sdk/test/unit/test_audio_device_lifecycle.cpp` 共 **12 例 / 42 处 `CHECK` 宏 / 3 处 `// weak:`**（`:9` 注释规则；`git grep -n "weak:" -- sdk/test` 仅命中本文件 :9/:59/:77/:155）：

| 编号 | 用例（当前行） | 现状断言 | 为何仍弱 / 契约变更后可重判 |
|---|---|---|---|
| **#4** | `close without open is safe`（`:59`，`// weak:`） | `:64 CHECK(device.close() == 0)`、`:65 CHECK(!device.isOpen())` | 未 open 时 `close()` 走早退恒返回 0，可观测面只剩 `isOpen()` 为 false；若契约赋予 `close()` 可区分错误码或 `isOpen()` 更细状态，可加强 |
| **#6** | `stop without start is safe`（`:77`，`// weak:`） | 先 `open()`；失败支 `:81-83 CHECK_MESSAGE(ret == -1)` 并早退；成功支 `:86 CHECK(device.stop() == 0)`、`:87 CHECK(device.isOpen())`、`:88 device.close()` | 未 start 时 `stop()` 恒 0；只能判“仍保持 open”；成功支在无设备时退化成只判 `open` 失败值（`ret == -1`），并非覆盖 `stop()` 语义 |
| **#11** | `getQueuedBytes returns 0 initially`（`:155`，`// weak:`） | `:160 CHECK(device.getQueuedBytes() == 0)`；`open()` 成功后 `:166 CHECK_MESSAGE(device.getQueuedBytes() == 0, "新 open 的设备队列应为空")`；open 失败支 `:163-165 CHECK_MESSAGE(ret == -1)` 并早退 | 未 open 的 0 与 open 后 0 同值；E-C1 已“补一次 open 判新设备队列为空”，但 `open()` 失败时仍只落到 `ret == -1`，且“open 后队列初始为空”仍只是单个 0 读数；若能观测队列容量 / 字节计数或 `getQueuedBytes()` 区分状态，可重判 |

- **落点说明**：§5.5 把 #4/#6 列为永久不判（公开包装恒 0），§8.3 把“3 例弱判 #4/#6/#11”的未补齐理由写为“公开返回值不携带信息，可观测面只剩 `isOpen()`”，未来条件是“契约变更后重判（§5.5）”。当前实现与 E-C1（#355 / PR #364）后一致，未见契约变更。
- **可清等级**：**C（需契约变更）**；不改契约则维持 `// weak:` 登记（D 性质）。#8/#9 的契约修正（未 open 返回 −1、open 后 NULL 未定义）已在 `test_audio_device_lifecycle.cpp:113-131` 落地，不计入这 3 例弱判。

### 2.5 ⑤ `test_player_integration.cpp:2236-2244` 的 `==` 门控

- **规格时点（7912e9aaf）原文**（行号 2236-2244 对应块，`git show 7912e9aaf:sdk/test/unit/test_player_integration.cpp`）：
  - `:2235-2241`：`CHECK_MESSAGE(waitFor([&callbacks, trackChangesBefore]() { return callbacks.track_change_count.load() == trackChangesBefore + 1; }, 3000), "删掉当前曲目上方的条目后没有补发 onTrackChanged（R2）");`（等值表达式在基线 `:2238`）。
- **当前 HEAD（行号漂移 +10）**：同一用例 `removing a track above the current one keeps playback audible`（`TEST_CASE` 在 `:2184`），等值块移到 **`:2243-2249`**，等值表达式在 **`:2246`**：
  ```cpp
  // sdk/test/unit/test_player_integration.cpp:2243-2249
  CHECK_MESSAGE(
      waitFor(
          [&callbacks, trackChangesBefore]() {
              return callbacks.track_change_count.load() == trackChangesBefore + 1;
          },
          3000),
      "删掉当前曲目上方的条目后没有补发 onTrackChanged（R2）");
  ```
  ⇒ **仍是 `==`，尚未按规格附注改为 `>=`**（`doc/test-integrity-spec.md:95` 的附注：若一次到达 2 会超时，触碰该文件时按 A-T1 顺手改 `>=` 并计入 §8.3）。
- **同类门控（同一文件，当前行）**：`:2457`（`playlist_change_count == playlistsBefore + 1`）、`:2520`（同上 addTrack）、`:2525`（`track_change_count == tracksBefore + 1`）、`:2585`（`error_count == errorsBefore + 1`）也是“等待回调到达”的 `waitFor` 里使用 `== before + 1`；`:2033/2042/2050/2059` 是 `waitFor` 之后的 `CHECK`（期望恰为 +1 的断言，非门控）。`test_switch_pending.cpp:163,279,352` 的 `== tcBaseline + 1` 亦是门控，但该文件另有“恰好一次 TC”的语义，是否改需按 A-T1 单独判断（本快照不裁决）。
- **可清等级**：**A（可直接低成本清）**。单行把 `== trackChangesBefore + 1` 改为 `>= trackChangesBefore + 1`（并评估同文件另外 4 处）即可；不新增目标、不改生产代码、不享 AC。当前尚未落地。

### 2.6 ⑥ 概率型判据（§6.5）

【事实】当前 `MusicPlaybackMode::Random` 在 `sdk/test/unit` 的出现分布：`test_random_bag.cpp` 14 次、`test_playlist.cpp` 3 次、`test_playlist_advance.cpp` 1 次、`test_player.cpp` 2 次、`test_player_integration.cpp` 2 次。逐个性质：

| 位置 | 判据性质（事实） |
|---|---|
| `test_random_bag.cpp` 12 例 | J1 `random bag visits every other track once before repeating`（`:129`）：直接使用真实 `std::shuffle`（未开注入；注释 `:125-128` 明写“不开注入（票面禁区）… 旧实现的假通过率只有 (9)!/9^9 ≈ 0.094%”），断言 9 次前进落点集合 == `{0..8}`。J2 `random bag shrinks by one on each advance`（`:159`）：断言每次前进后袋余量严格按 `{8,7,…,0}` 递减；注释 `:157-158` 明写“即使 J1 因概率侥幸未变红（0.094%），M1 在这里必然变红”。其余 10 例（J3–J12）经 `ScopedShuffle` 注入（`:198,235,320,366,408,442,485`）把洗牌固定为恒等 / 捕获序列，按确定性断言。 |
| `test_playlist_advance.cpp:224-240` | `Random selects different track` 已结构化：两曲列表、当前在 index 1 ⇒ 洗牌袋集合只剩 index 0，注释 `:234-235` 明写“这一次段末前进的落点是确定的，不是概率断言”。 |
| `test_playlist.cpp:393-403` | `Random advanceToNextTrack returns true` 只断言返回 `true`，无随机落点比较（弱但不依赖概率）。 |
| `test_player.cpp:73-74,125-126`；`test_player_integration.cpp:536-537` | 只断言 `setPlaybackMode(Random)` 后 getter 读回 `Random`，与洗牌无关。 |

- **结论**：【事实】剩余“概率型检出”仅 **1 例**：`test_random_bag.cpp` J1 对旧实现 M1 的假通过率 0.094%；该用例在正确实现上**不 flaky**（正确实现 9 次访问集合恒为 `{0..8}`），风险是“若旧缺陷回归，J1 有 0.094% 概率没抓住”，且 J2 为确定性兜底。【事实】§6.5 的“结构性不变量优先”在 `test_playlist_advance` 的 Random 例已落地（`:224-235`）；`test_random_bag` 仍保留真实 `std::shuffle` 用例。
- **可清等级**：**A（可直接低成本清 / 或维持并登记）**。若要彻底消除概率检出，可把 J1 也改为 `ScopedShuffle` 恒等/固定序列（保留 J2 与其余结构化用例），改动仅本文件；即使保留，当前 J2 已使旧实现的整体检出确定性成立，建议登记“残留概率检出 1 例（J1 / 0.094%）”而非继续算未补齐。

### 2.7 ⑦ legacy 目标 `TIMEOUT 1500s`

【事实】`sdk/test/CMakeLists.txt` 7 个 `TestSdkSuite` 老目标（`:77-143`）全部显式 `TIMEOUT 1500`（`:84,93,102,111,124,134,143`；注释 `:75-76` 说明 2026-11-15 #169 显式化为 CTest 默认值 1500）；其余目标：`sdk_unit_tests` 180（`:239`）、`sdk_badinput_*` 四段各 60（`:256`，注释 `:242-245` 引 #369 最坏实测 28.88 s）、`sdk_streaming_tests` 180（`:268`）、`sdk_interaction_tests` 180（`:280`）、`sdk_app_ui_tests` 120（`app/CMakeLists.txt:124-127`）。

**CI run `49438634485`（`sdk-windows`，`-j4`，全部通过）实测耗时**：

| 目标 | TIMEOUT (s) | 实测 (s) | 余量倍数（TIMEOUT/实测） |
|---|---:|---:|---:|
| `sdk_core_tests` | 1500 | 0.06 | 约 25000× |
| `sdk_resample_tests` | 1500 | 0.05 | 约 30000× |
| `sdk_decode_tests` | 1500 | 0.06 | 约 25000× |
| `sdk_player_tests` | 1500 | 2.13 | 约 704× |
| `sdk_extractor_iso_tests` | 1500 | 0.08 | 约 18750× |
| `sdk_media_smoke` | 1500 | **3.85（legacy 最慢）** | **约 390×** |
| `sdk_extractor_spec_tests` | 1500 | 0.08 | 约 18750× |
| `sdk_unit_tests` | 180 | 71.19 | 约 2.53× |
| `sdk_badinput_rejection_tests` | 60 | 23.83 | 约 2.52× |
| `sdk_badinput_frames_tests` | 60 | 29.06 | 约 2.06× |
| `sdk_badinput_duration_tests` | 60 | 16.47 | 约 3.64× |
| `sdk_badinput_tags_tests` | 60 | 15.09 | 约 3.98× |
| `sdk_streaming_tests` | 180 | 20.65 | 约 8.72× |
| `sdk_interaction_tests` | 180 | 20.16 | 约 8.93× |
| `sdk_app_ui_tests` | 120 | 8.28 | 约 14.5× |
| **全量 `ctest -R sdk_ -j4`** | — | **71.34（wall）** | — |

- 【事实】legacy 7 目标实测合计约 6.31 s（0.06+0.05+0.06+2.13+0.08+3.85+0.08）；1500 s 对最慢的 `sdk_media_smoke` 仍是 390 倍余量，对 `sdk_player_tests` 704 倍，对毫秒级目标超过万倍。相对 `sdk_unit_tests` 180 s / 71.19 s（2.53 倍）的“保护性余量”口径，legacy 的 1500 s 实际等于无保护（挂死检测退化到 25 分钟）。
- 【事实】#359 评估（`docs/research/testsdksuite-migration-eval.md:54`）早已指出“七个目标 TIMEOUT 都是 1500 s，余量约 176 倍…几乎没有保护作用”；在 `master` 上数值仍未改。
- **可清等级**：**A（可直接低成本清）**。只改 `sdk/test/CMakeLists.txt` 7 个数字即可（例如与现有档位对齐：取 60 s 是最慢 3.85 s 的约 15.6 倍，仍高于 fast-set 的 2× 口径；取 180 s 则约 47 倍），不需要改测试代码 / 目标数 / 其余 CI；需一轮 CI 确认。是否统一到 60 s、120 s 或 180 s 属裁决，不在本快照决定。

### 2.8 §8.3 另两行（范围外备注）

- **覆盖率目标值**：§8.3 写明“属产品覆盖面决策，不是完整性问题；另开规格”。当前仍为 33%（`sdk/test/CMakeLists.txt:321` `"SB_COVERAGE_MIN_PERCENT=33"`；`scripts/coverage/run_linux.sh:17` 未在本票重核细节，按 `coverage-baseline-facts.md` 同值），**不属本票范围**，等级 **D（另开规格）**。
- **`TestSdkSuite` 双轨**：见 §3，等级 **D（维持双轨登记）**。

---

## 3. `TestSdkSuite` 双轨现状

### 3.1 体量、函数与断言（当前 HEAD）

【事实】`sdk/test/TestSdkSuite.cpp`：**1161 行**、`grep -c "^bool test_"` = **9**、`grep -c "check("` = **144**（含定义行 `:132` 与 `init_logger()` 调用 `:151`，业务调用点 **142**，总调用点 **143**）。

| 函数（定义行） | 所在行 | `check()` 调用数 | group | 是否注册 ctest | 对应 target（CMake 行） |
|---|---|---:|---|---|---|
| `test_audio_common()`（:166） | 166-177 | 4 | core | 是 | `sdk_core_tests`（CMake :77-84） |
| `test_file_search()`（:178） | 178-198 | 3 | core | 是 | 同上 |
| `test_resample()`（:199） | 199-246 | 5 | resample | 是 | `sdk_resample_tests`（:86-93） |
| `test_decode()`（:247） | 247-317 | 8 | decode | 是 | `sdk_decode_tests`（:95-102） |
| `test_media_smoke()`（:318） | 318-407 | 6 | media | 是 | `sdk_media_smoke`（:126-134） |
| `test_player_api()`（:408） | 408-745 | 58 | player | 是 | `sdk_player_tests`（:104-111） |
| `test_extractor_single(ext, filename)`（:746） | 746-797 | 0 | —（被 `test_extractor_isolated` 按格式调用的助手） | — | — |
| `test_extractor_isolated()`（:798） | 798-857 | 0 | extractor_iso | 是 | `sdk_extractor_iso_tests`（:117-124） |
| `test_extractor_spec()`（:858） | 858-1068 | 58 | extractor | 是 | `sdk_extractor_spec_tests`（:136-143） |
| `run_group()`（:1069） | 1069-1128 | — | 8 个 group：`core \| resample \| decode \| media \| extractor \| extractor_iso \| player \| all`（Valid groups 提示 `:1123-1124`） | — | — |
| `main()`（:1130） | 1130-1160 | — | — | — | — |
| `init_logger()` 的 `check` | :151 | 1 | — | — | — |
| `check(bool, const char*)` 定义行 | :132 |（不计调用） | — | — | — |

- **分组与 target 对应**（8 个 group、7 个已注册 ctest 目标）：`core` → `sdk_core_tests`；`resample` → `sdk_resample_tests`；`decode` → `sdk_decode_tests`；`media` → `sdk_media_smoke`；`extractor` → `sdk_extractor_spec_tests`；`extractor_iso` → `sdk_extractor_iso_tests`；`player` → `sdk_player_tests`；`all` = `audio_common + file_search + resample + decode + extractor_spec + player_api`（= 136 处 `check()` 调用，不注册 ctest，仅本地手动入口，见 `TestSdkSuite.cpp:1109-1118` 注释与 `run_group` :1109-1118）。`report` 中 `Valid groups` 已含 `extractor_iso`（#367 落地，`sdk/test/TestSdkSuite.cpp:1123`）。
- **目标数**：CI run `49438634485` 的 15 个目标 = 7 个 TestSdkSuite legacy 目标（上表）+ 7 个 UnitTests 目标（`sdk_unit_tests`、`sdk_badinput_{rejection,frames,duration,tags}_tests`、`sdk_streaming_tests`、`sdk_interaction_tests`）+ `sdk_app_ui_tests`（`app/CMakeLists.txt:124-127`）。7 个 legacy 目标的 `WORKING_DIRECTORY` 均为 `sdk/test`（CMake :82,91,100,109,122,132,141），故其 CWD 相对素材（`./1-44100_s16le_2.pcm`、`./6-48000_fltp_1.aac`、`./log`）仍依赖该 CWD。

### 3.2 #359 评估（`000d3d191`）→ 当前 HEAD 的差异

【事实】基线 `000d3d191` 的 `TestSdkSuite.cpp` 为 1042 行 / 9 个 `test_*` / `grep -c "check("` = 132（131 调用：`audio_common 4 + file_search 3 + resample 5 + decode 8 + media_smoke 6 + player_api 46 + extractor_spec 58 + extractor_isolated 0 + init_logger 1 = 131`，另 1 为定义行）。当前为 1161 行 / 9 函数 / grep 144（143 调用：`player_api` 46→58，其余函数计数不变；`extractor_spec` 仍 58 但 #527 改 AMR 目标与期望）。

| 变化 | 证据 |
|---|---|
| `sdk_all_tests` → `sdk_extractor_iso_tests`，目标数仍 15 | 提交 `442f732a2`（2026-11-29，“test: ctest 槽位换成 extractor_iso，去掉重复的 all（#367）”）；当前 CMake `:113-124` 注释与 `add_test`；CI run `49438634485` 中 `sdk_extractor_iso_tests` 通过（0.08 s）；`git grep "sdk_all_tests"` 仅余注释 / 旧快照 |
| `Valid groups` 补 `extractor_iso` | `sdk/test/TestSdkSuite.cpp:1123-1124` |
| 日志目录启动期回收（#387） | 提交 `26f81b3aa`（2026-11-30）；`TestSdkSuite.cpp:148` `sb_test::prepareLogDir(log_dir); // 建目录 + 回收陈旧日志（#387）`（`init_logger` 内） |
| #527：AMR 用例换真素材并收紧断言 | 提交 `97ad37c71`（2026-12-13）；`TestSdkSuite.cpp:851`（isolated 调用 `test_extractor_single(".amr", "music-amr.amr")`）与 `:1055-1062`（spec 断言 `sampleRate == 8000` / `numChannel == 1` / `durationMs > 0`）；`check()` 总数不变 |
| 新增公开层 `moveTrack` / `setPlaylistOrder` 契约断言（+12 处 `check()`，`player_api` 46→58） | 提交 `0ef19077d`（2026-12-13，落地命令）+ `282f335b2`（2026-12-13，补排列契约断言）：`TestSdkSuite.cpp:497,503,509,511,542-544,570-593` 等，新增 10 条 `[PASS]`（提交信息） |
| 重复执行消除的效果 | #367 评估实测：`sdk_all_tests` 原有 121 条 `[PASS]` 中 120 条与五个分目标逐条相同；改后不再有重复。当前 `all` 未注册（`run_group` `:1109-1118` 注释明说），故 CI 不重复执行。 |

### 3.3 doctest 等价覆盖 vs 独有覆盖（按当前 HEAD）

| TestSdkSuite 函数 | doctest 侧等价覆盖（文件:行 / 用例数） | 是否等价 | 仍为 legacy 独有的覆盖（若有） |
|---|---|---|---|
| `test_audio_common()` 4 断言 | `test_audio_common.cpp:28-46` 4 个同名断言（`Audio format mapping 16-bit/32-bit`、`Audio bytes per sample float/double`） | **等价**（同 4 个表达式） | 无 |
| `test_file_search()` 3 断言 | `test_file_search.cpp` 5 例（大小写扩展名、`.aif`、未注册扩展名、工厂归一化、端到端选提取器；全部用 `TempMediaDir` 合成素材） | **主体等价 / 更强** | legacy 扫真实 `./`（CWD=`sdk/test`）并找 `music.wav` / `6-48000_fltp_1.aac`，是 CWD 依赖冒烟；doctest 不依赖 CWD |
| `test_resample()` 5 断言 | `test_audio_common.cpp:49-125`（`AudioResample initCheck` + `AudioResample resample with valid input`，合成 PCM + `TempMediaDir`）+ `test_resample_formats.cpp` 22 例 | **等价且更广**（doctest 不依赖 CWD 签入 PCM） | 无（legacy 用 CWD 的 `./1-44100_s16le_2.pcm`，属可弃重复） |
| `test_decode()` 8 断言 | `test_audio_common.cpp:127-180`（`AudioDecode initCheck` + `AudioDecode decode AAC`，用 `__FILE__` 定位签入 AAC + `TempMediaDir`）+ `test_decode.cpp` 51 例 | **等价且更广** | 无（legacy 用 CWD 的 `./6-48000_fltp_1.aac`） |
| `test_media_smoke()` 6 断言 | `test_media_coverage.cpp` 2 例：覆盖矩阵固定 24 份素材 / 18 扩展名（`kMediaCases` `:36-83`）+ 声明/实测时长双向容差（`decoded PCM matches advertised duration` `:183`）；`test_extractor.cpp` 11 个格式 spec 例 | **不完整等价**：doctest 的矩阵是固定 24 行，不递归整个 `SB_MEDIA_DIR` 目录，也不读 `SB_MEDIA_FILTER` / `SB_MEDIA_LIMIT`（`TestSdkSuite.cpp:320-328`） | **整目录冒烟**：`recursiveFileSearch(media_dir)` 扫 `SB_MEDIA_DIR`（默认 `../../music`）下全部文件并逐个 open/extractor/decode，`SB_MEDIA_FILTER` 按扩展名过滤、`SB_MEDIA_LIMIT` 限条数（`:320-337`）；可捕获“入库了未注册 / 损坏的新素材” |
| `test_player_api()` 58 断言 | `test_player.cpp` 17 例 + `test_player_integration.cpp` 51 例（模式 setter/getter、无曲目 play 报错、traceId、状态序列、Public Player 加载等；`test_player.cpp:51-153`、`:295-317` 等） | **大部分等价** | **公开层 `Player::moveTrack` / `setPlaylistOrder` 调用链仅 legacy 覆盖**：当前 `sdk/test/unit` 中 `moveTrack(` / `setPlaylistOrder(` 精确搜索 **0 命中**（`test_playlist.cpp:894-992` 只测 `MusicPlayList::moveTrackSync/setPlaylistOrderSync`，`:958-992`）；`TestSdkSuite.cpp:497-593` 的 12 处 `check()` 是唯一走公开 `soundbridge::Player` 的用例。另有 `PublicPlayer::addMusicDirectory` 的 `onPlaylistChanged` 连续索引（`:692-745`）等与 doctest 部分重合 |
| `test_extractor_isolated()` 0 `check()` | `test_extractor_isolated.cpp` 19 例（12 格式初始化 + AIFF 边界 6 例 + wsig 拒绝），其中 12 个 `initialization and lifecycle` 例覆盖 wav/aiff/flac/mp3/ogg/aac/m4a/asf/ape/mkv/wma/amr，断言 spec；AMR 例 `:252-278` 断言 8000/1/duration>0/codec id | **等价且更广**（legacy 无 `check()`，只靠退出码；doctest 有断言与消息） | 无（legacy 的 `test_extractor_spec` 仍单独覆盖部分字段，见下） |
| `test_extractor_spec()` 58 断言 | `test_extractor.cpp`：11 个 `"<fmt> audio spec from checked-in media"` 用例（wav/aac/flac/ogg/mp3/m4a/aiff/asf/wma/ape/mkv）+ `real media extractors report a usable audio spec` 10 文件表（`:843-888`）+ `supported extensions match the registry`（`:926-955`）；`test_extractor_isolated.cpp:252-278` 覆盖 AMR spec | **部分等价** | **逐格式 `bitsPerSample` / `format != Unknown` 断言**：legacy `test_extractor_spec` 有 12 处 `bitsPerSample`/`s.format` 断言（wav/aiff/flac/aac[==16]/ape 及 m4a/asf 的 format 等）；`test_extractor.cpp` 当前 `bitsPerSample` 0 命中、`spec.format` 仅 6 处（`:698,716,734,785,803,821`）；legacy 的 `test_extractor_spec` 还覆盖 12 个格式的开盒字段（含 AMR 精确值；其中 AMR 也被 doctest isolated 覆盖） |

> 说明：以上“独有”按当前 `sdk/test/unit` 与 `TestSdkSuite.cpp` 的实际 grep / 阅读判定；未对每个断言做变异级等价证明（见 §2.1）。

### 3.4 迁移进 doctest / 删除双轨的改动面与计数口径变化

【事实 + 推演，基于当前 144 / 143 / 1161 行读数】

| 方案 | 需改动的文件 / 目标 | 计数口径变化 |
|---|---|---|
| **迁移进 doctest**（#359 的“乙”被否决，但列出成本） | 把 `test_audio_common/file_search/resample/decode/media_smoke/player_api/extractor_spec/extractor_isolated` 的 143 处 `check()` 改为 doctest `CHECK` / `CHECK_MESSAGE`（并保留 1 处 `init_logger` 语义）；新增 `TEST_SUITE` / `TEST_CASE` 落点（需新增单元文件或并入现有 `unit/*.cpp`）；把 7 个 group 映射为套件过滤；删除或保留 7 个 legacy `add_test`（CMake :77-143）与 `TestSdkSuite` 可执行（:48-63） | doctest 用例从 702 增加迁移新增的 `TEST_CASE` 数（取决于拆分；legacy 现有 9 函数 / 8 group，不是 702 的一部分）；doctest 断言宏从 3292 增加约 143 处以上；`TestSdkSuite` 143 调用点从“分开报”中消失；7 个 legacy ctest 目标若删除，总目标 15→8（`sdk_core/resample/decode/player/extractor_iso/media/extractor_spec` 7 个消失），违背 ADR 0017 钉 15（`doc/test-integrity-spec.md` §7.4 / CMake :216-218）；若保留空壳目标则需另造意义。成本：#359 评估 3–5 个 PR（迁移 + 回归风险，尤其 `test_media_smoke` 的 `SB_MEDIA_DIR/FILTER/LIMIT` 分支） |
| **直接删除双轨** | 删除 `TestSdkSuite.cpp`（1161 行）、CMake :48-63 与 :77-143、`SDK_TEST_PATH` / `SB_MEDIA_DIR` 设置；15→8 目标 | 丢覆盖：整目录 `test_media_smoke`、公开层 `moveTrack`/`setPlaylistOrder` 12 处断言、legacy `bitsPerSample`/`format` 12 处字段断言、legacy 的 CWD 签入 PCM/AAC 冒烟；#359 已否决“丙” |
| **维持双轨（当前）** | 无需改动；#367 已去掉 `sdk_all_tests` 的 124 处重复、接上 `extractor_iso`；后续新增用例按规则放入 doctest 或 legacy 对应文件 | doctest 702 例 / 3292 断言宏 与 `TestSdkSuite` 9 函数 / 143 调用点**分开报**（§11.8 口径）；7 个 legacy 目标 + 7 个 UnitTests 目标 + 1 个 app 目标 = 15 |

- **可清等级**：**D（维持双轨登记）**。迁移或删除是计数口径重构，不是判据补齐；#359 的结论（`docs/research/testsdksuite-migration-eval.md` §1 / §4“甲：保留双轨，本轮只做收口（推荐）”）在当前 `master` 上仍有源码证据支持（§3.3 的独有覆盖仍存在），若要迁移则属 **B/C（3–5 PR 成本 + ADR 目标数变更）**，不建议作为“清零欠账”处理。

---

## 4. 可清等级汇总（供裁决票使用）

| 项 | 等级 | 依据（当前 HEAD） | 下一步成本 |
|---|---|---|---|
| ① 670 例逐例变异取证（现 702 例） | **D 维持登记** | 无清单 / 无 harness；仅 10 条源码“能红变异”注释；D-2 三文件各有 1 条文件级记录（`f1d7975e2` / #357）；CI 只证明绿（run 49438634485 15/15） | 全量以周计，§6.2 已否决；继续“触碰即补” |
| ② 真实容器依赖（规格 81 → 现 87 处） | **B 需工具或配置**（彻底消除需编码器属 C） | 87 处均 `skipCase`；`music/` 27 个 tracked 素材覆盖字面与动态依赖；CI 全绿 ⇒【推断】0 跳过；`SB_MEDIA_DIR` 机制可用但仅 2 个 legacy 目标注入 | 给 UnitTests 补 `SB_MEDIA_DIR` 注入属配置；引入编码器属 C，§4.4 已裁定 AAC 不合成 |
| ③ 6 处环境能力缺口 | **C 需外部条件**（其中 5/6 已清） | ENV-1..3 / ENV-5 / ENV-6 已消除；ENV-4 仍活跃 1 处（`test_bad_input.cpp:995`）；另 29 处设备守卫在 `test_player_integration.cpp` 未入 §4.4；`// env-dep:` 0 命中；CI 用 `SDL_AUDIODRIVER=dummy` 全绿 | 真实声卡覆盖需专用 runner（C）；登记 / `// env-dep:` 统一属文档票（B） |
| ④ 3 例弱判（#4 / #6 / #11） | **C 需契约变更** | `test_audio_device_lifecycle.cpp:59/77/155` 均标 `// weak:`；#11 已补 open 后队列空断言但仍为单值；§5.5 将 #4/#6 列永久不判 | 契约变更后重判；不改则维持标注 |
| ⑤ `==` 门控 | **A 可直接低成本清** | `test_player_integration.cpp:2246` 仍 `== trackChangesBefore + 1`（基线 :2238）；同文件 `:2457,2520,2525,2585` 同形；规格附注要求触及时改 `>=` | 单行级改动，需一轮 CI |
| ⑥ 概率型判据 §6.5 | **A 可直接低成本清 / 可维持登记** | 仅 `test_random_bag.cpp:129` J1 残留真实洗牌概率检出（旧实现假通过率 0.094%，`:128`），J2 `:159` 确定性兜底；`test_playlist_advance.cpp:224-235` 已结构化；其余 Random 引用仅测 setter/getter 或返回 true | 若清零：J1 改 `ScopedShuffle` 固定序列（本文件 1 处）；否则登记 1 例 |
| ⑦ legacy `TIMEOUT 1500s` | **A 可直接低成本清** | 7 目标全 1500（CMake :84,93,102,111,124,134,143）；CI 实测 legacy 最慢 `sdk_media_smoke` 3.85 s（约 390×），`sdk_player_tests` 2.13 s（约 704×），其余 ≤0.08 s；全量 71.34 s | 只改 7 个 TIMEOUT 数值，例如 60 s 仍为 15.6×；需一轮 CI |
| §8.3 覆盖率目标值 | **D 另开规格** | §8.3 自述“属产品覆盖面决策，不是完整性问题” | 不在本图范围 |
| `TestSdkSuite` 双轨 | **D 维持双轨登记** | 1161 行 / 9 函数 / 143 `check()` 调用点；7 legacy 目标 + `all` 手动组；#367 已消除重复并接上 `extractor_iso`（CI 0.08 s）；仍有独有覆盖（整目录媒体冒烟、公开层 `moveTrack`/`setPlaylistOrder`、legacy `bitsPerSample`/`format` 12 处断言） | 迁移 3–5 PR 且目标数 15→8 需改 ADR；删除会丢独有覆盖（#359 否决）；维持双轨、计数分开报 |

---

## 5. 逐项证据与命令输出摘要

### 5.1 环境 / 工具链 / 素材事实

- **没有编码器 CLI**：`find sdk/3rdparty/dist -maxdepth 3 -iname "*ffmpeg*" -o -maxdepth 3 -iname "*.exe"` 只输出 `sdk/3rdparty/dist/windows_x86_64_gcc_{debug,release}/share/ffmpeg`（目录，无 `ffmpeg.exe`）；`ls …/bin` 见 `SDL2d.dll`、`avcodec-58.dll`、`avformat-58.dll`、`avutil-56.dll`、`libFLAC*.dll`、boost DLL 等。
- **`music/` 相对基线的增量**（`git diff --name-status 7912e9aaf..HEAD -- music`）：新增 `music/music-aif-24bit.aif`、`music/music-aif.aif`、`music/music-amr.amr`、`music/music-mka.mka`、`music/music-opus.opus`、`music/music-s24.wav`；修改 `music/music-w64.w64`；基线 21 个 tracked，现 27 个。
- **`SkipGuard.hpp`**（`sdk/test/fixtures/SkipGuard.hpp`）：`ciStrict()` 在 `:34-37` 读 `CI ∈ {"true","1"}`；`skipCase()` 在 `:52-61` 打印 `SKIP: <reason>`、计数，CI 下 `FAIL_CHECK("skip not allowed in CI: " << reason)`（`:59`）；`atexit` 打印 `skipped=%d`（`:42-48,66`）。`#include "../fixtures/SkipGuard.hpp"` 的单元文件 8 个：`test_bad_input.cpp`、`test_extractor_isolated.cpp`、`test_media_coverage.cpp`、`test_packet_factory.cpp`、`test_packet_supply.cpp`、`test_player_integration.cpp`、`test_streaming_budget.cpp`、`test_stream_decoder.cpp`（与 `skipCase` 分布的 8 个文件一致）。
- **CI 全绿与跳过**：run `49438634485` 输出 `100% tests passed, 0 tests failed out of 15`；ctest 通过时未打印 `skipped=N`（`grep -i skip` 仅命中构建脚本 / CMake 文案），故“0 次 skipCase 命中”为【推断】（依据 `CI=true` + `FAIL_CHECK` 语义），非日志直接计数。
- **`// env-dep:`**：`git grep -n "env-dep" -- sdk/test app sdk .github scripts` 输出为空（0）；规格 `doc/test-integrity-spec.md:131` 的 B-4 注释约定目前在测试代码中未被执行。`sdk/test/AGENTS.md:33-46` 仍保留旧示例 `if (fixture.exists("music.wav")) { ... }`（与规格 §12 要求 E-B1 改模板不符，属文档遗留；不影响本票事实判断）。

### 5.2 legacy 目标超时与 CI 耗时（原始日志摘要）

- `gh run view 49438634485 --log` 原文片段：
  - `1/15 Test #2: sdk_resample_tests ... Passed 0.05 sec`
  - `2/15 Test #1: sdk_core_tests ... Passed 0.06 sec`
  - `3/15 Test #3: sdk_decode_tests ... Passed 0.06 sec`
  - `4/15 Test #5: sdk_extractor_iso_tests ... Passed 0.08 sec`
  - `5/15 Test #7: sdk_extractor_spec_tests ... Passed 0.08 sec`
  - `6/15 Test #4: sdk_player_tests ... Passed 2.13 sec`
  - `7/15 Test #6: sdk_media_smoke ... Passed 3.85 sec`
  - `8/15 Test #11: sdk_badinput_duration_tests ... Passed 16.47 sec`
  - `9/15 Test #9: sdk_badinput_rejection_tests ... Passed 23.83 sec`
  - `10/15 Test #10: sdk_badinput_frames_tests ... Passed 29.06 sec`
  - `11/15 Test #12: sdk_badinput_tags_tests ... Passed 15.09 sec`
  - `12/15 Test #15: sdk_app_ui_tests ... Passed 8.28 sec`
  - `13/15 Test #13: sdk_streaming_tests ... Passed 20.65 sec`
  - `14/15 Test #14: sdk_interaction_tests ... Passed 20.16 sec`
  - `15/15 Test #8: sdk_unit_tests ... Passed 71.19 sec`
  - `100% tests passed, 0 tests failed out of 15` / `Total Test time (real) = 71.34 sec`
- **TIMEOUT 声明**：`sdk/test/CMakeLists.txt` 行号见 §2.7（legacy 7 个 `:84/:93/:102/:111/:124/:134/:143` = 1500）；`app/CMakeLists.txt:124-127` `sdk_app_ui_tests` `TIMEOUT 120`。
- 说明：本机 `build/` 未重新运行；以上全部为 CI run `49438634485` 原始输出。`#369` 的 60 s 档（`sdk_badinput_*`）在该 run 中最大 29.06 s（frames），仍留约 2.06 倍余量。

### 5.3 真实容器依赖的完整站点（与 §2.2 表相同，补充 4 个动态循环所在用例上下文）

- `test_bad_input.cpp`：34 处 `// real-media:` 均在 `BadInput Rejection / Frames / Duration / Tags` 四个 suite（首个 suite 在 `test_bad_input.cpp:923` 起）；其余 1 处 `skipCase` 为 ENV-4（`:995`），不计入 87。依赖格式覆盖 mp3、ogg、flac、asf、wma、aac、aiff、m4a、ape、amr、mkv、wav 等；字面素材名见 §2.2 表。
- `test_extractor_isolated.cpp`：12 处（aiff、flac、mp3、ogg、aac、m4a、asf、ape、mkv、wma、amr、wsig）；12 处均配 `// real-media:` 注释。
  - `test_media_coverage.cpp`：1 处（循环内 `name`，覆盖 `kMediaCases` 24 行）；`kMediaCases` 定义在 `:36-83`，含 #518/#520/#521/#523/#525/#527 新素材。
- `test_packet_factory.cpp`：7 处（ape/flac/mp3/mkv/aac/ogg/aiff）；`test_packet_supply.cpp`：1 处（mp3 派生）。
- `test_stream_decoder.cpp`：14 处；`:440` 的动态循环覆盖 `music-opus.opus` 与 `music-amr.amr`（`:430-431` 的 `cases[]`），循环前无独立 `// real-media:` 注释（故注释总数 86、站点数 87）。
- `test_streaming_budget.cpp`：18 处；含 `kShortOgg`（`:34`）、`kLongWma`（`:35`）、`kFlac`（`:356`）及 `name`/`fileName` 循环。

### 5.4 `TestSdkSuite` 关键行号复核

- `TestSdkSuite.cpp:132` `bool check(bool condition, const char *message)`；`:138` 打印 `[PASS]`；`:142-157` `init_logger()`（含 `prepareLogDir`、`LogWrapper` 初始化、`:151` 的 `check`）。
- 9 个 `bool test_*` 定义行：`:166`、`:178`、`:199`、`:247`、`:318`、`:408`、`:746`、`:798`、`:858`；`run_group` `:1069-1128`；`main` `:1130-1160`；`Valid groups` `:1123-1124`。
- 各函数 `check()` 行数复核（按函数体切片计 `check(` 出现次数）：`audio_common 4`、`file_search 3`、`resample 5`、`decode 8`、`media_smoke 6`、`player_api 58`、`extractor_single 0`、`extractor_isolated 0`、`extractor_spec 58`、`init_logger 1`；合计业务 142 + init 1 = 143 调用点，`grep -c "check("` 144（含 `:132` 定义行）。

---

## 6. 未确认 / 边界

- 本快照未跑 Linux `sdk-coverage` 工作流，未核对 Linux 侧 `sdk_media_smoke` 是否同为零跳过；本文“0 skipCase 命中”仅基于 Windows run `49438634485` 与 `CI=true` 语义（【推断】）。
- `test_audio_device_lifecycle.cpp` 的 #6 / #11 在 `open()` 失败时只断言 `ret == -1` 并返回；CI 本轮 `SDL_AUDIODRIVER=dummy` 下实际走哪一支、`open()` 返回值是多少，日志未打印（doctest 通过不输出），本快照未在本地复跑确认。
- `test_switch_pending.cpp:163,279,352` 的 `== tcBaseline + 1` 是否属于应改 `>=` 的门控，需结合其“恰好一次 TC”语义单独裁决；本文只列“同形出现”，不替规格下结论。
- 逐例变异取证的“是否已被 CI 反复验证”只能确认当前 run 正常绿，仓库内没有按用例记录的历史变异杀伤率数据。
- 所有行号以 `master @ c3603f7c` 为准，后续提交会漂移；复核请以“`文件:行` + 原句”检索。
