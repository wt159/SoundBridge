# 观测与判定契约规格

> 地图「观测指标、drift 判定与契约漂移守护」（[#94](https://github.com/wt159/SoundBridge/issues/94)）的收口产物，2026-11-08。
> 本规格只裁一件事：**观测数值如何变成判定，以及不参与判定时该怎么写才不会被误读成门禁**。不改任何代码、用例、CI 配置与既有判据数值。
> 事实基线见 [CI 观测现状与数值基线的事实核对](https://github.com/wt159/SoundBridge/issues/95) 产出的 [`docs/research/observability-facts.md`](../docs/research/observability-facts.md)（2026-11-08 由研究分支归档进 `master`，来源提交 `85f93970`）；凡本规格与旧文档冲突，以该实测为准（更正清单见 §9）。该文是当时的事实快照，与现行规格冲突处以本规格为准，见文首归档说明。

## 1. 目的地与范围

两张已关闭地图留下的观测尾巴，在这里一次说清：

- [本地文件真·边解边播的规格与架构决策](https://github.com/wt159/SoundBridge/issues/42) / [T13 CI 观测与端到端 drift 记录](https://github.com/wt159/SoundBridge/issues/68)：四个仪表、三个独立指标、跨素材峰值差判据、稳态欠流判据假定、`TIMEOUT` 疑问，以及 §12.4 五条「后续 effort 输入」。
- [地图：播放器状态与公开 API 契约](https://github.com/wt159/SoundBridge/issues/75)：`doc/player-state-contract.md` §10.3 的「契约漂移的长期观测口径」，以及 §10.4 登记的 C1 / C5 端到端判据缺口。

合并成一张图的理由是它们问的是同一个问题：**哪些量能红能绿、哪些只能看、只看的那些怎么标注**。走到这里，接手 [#8 support stream programme](https://github.com/wt159/SoundBridge/issues/8) 的 E1–E15 实现 effort 不必再为观测口径做决定。（**2026-11-08 时点说明**：本句写于 #94 起图时，当时把 E1–E15 当作尚未执行的未来 effort；实际该 effort 已由 #55–#69 于 2026-11-06 全部完成，见 §8.3 事实更正。保留原句作为当时动机的留痕。）

**界外**（详见地图 Out of scope）：#8 的 E1–E15 实现（**写于起图时；该 effort 已完成，见 §8.3**）、网络流 / URL 数据源（**2026-11-11 补充**：已由 [地图：网络音频源（URL）接入规格与全谱系架构决策](https://github.com/wt159/SoundBridge/issues/118) 单独收口，见 [`doc/network-audio-source-spec.md`](network-audio-source-spec.md)；本规格「不新增记录面 / 不设数值阈值」的裁决继续适用于网络量）、播放器状态机与公开 API 签名演进、新增可注入错误接缝（**2026-11-08 例外**：[#109](https://github.com/wt159/SoundBridge/issues/109) 单开 effort 重审后批准**一个**默认关闭的设备错误注入点，[#110](https://github.com/wt159/SoundBridge/issues/110) 落地 C1/C5 判据；该例外不推广到其它接缝、不新增判据数值，见 `doc/player-state-contract.md` §10.4）、补素材矩阵 / 合成长音频、改既有判据数值。

**一次性批量授权（2026-11-08）**：用户以「继续」推进到本图，此前已明确「需要我拍板的问题都选择你的推荐」；九张票按各自推荐答案连续收口，完整依据留在各票 resolution comment，地图只留 gist + 链接。与 2026-11-05 / 2026-11-07 的两次批量授权同构。

**不可推翻前提**：四个仪表与三个独立指标现状只记录、不设阈值；`StreamingBudget` 观测 step 是 `continue-on-error` 纯观测、非门禁；端到端 drift 在 `StreamMetrics` 里没有现成仪表；公开契约保持三态、错误不进状态面、控制入口保持 `void`；C1 / C5 判据缺口因「不新造接缝」保持登记状态（**起图时的历史前提**）。**2026-11-08 更新（已收口）**：[#109](https://github.com/wt159/SoundBridge/issues/109) 重审该前提并批准一次限定例外、[#110](https://github.com/wt159/SoundBridge/issues/110) 落地判据，PR [#111](https://github.com/wt159/SoundBridge/pull/111) 合并且 **PR 阶段** Linux / Windows CI 双绿（合并后 push run 的偶发 SIGSEGV 与 rerun 取证见 `doc/player-state-contract.md` §10.4）；「不设数值阈值」与 §3.2 第 5 步永久生效不变。撤掉注入点的反悔通道见该规格 §10.4。

## 2. 术语与对象分类

「观测」在本规格里指三类互不混用的对象：

| 词 | 定义 | 不用来指 |
|---|---|---|
| **观测仪表** | 测试进程内由 `StreamingBudget` suite 经 `MESSAGE(...)` 输出的字段：`peakHeldBytes` / `silenceFills` / `startToFirstPcmUs` / `initScanUs`，及 `boundaryMicros` / `packets` / `packetsPulled` 等辅助字段 | 生产链日志里的量、任何判定结果 |
| **独立指标** | 生产链经 `Metrics::RecordTiming` 记录的量（`open_file_ms` / `track_switch_ms`），或口径已定义、取数点尚待落地的量（端到端 drift） | §5 的四条判据、测试仪表字段 |
| **契约漂移** | 公开 API 的签名 / 取值集合 / 事件序列相对 `doc/player-state-contract.md` 的可观察偏离，跨版本或跨运行 | 内部状态写入时机、ring 水位、WorkQueue 优先级等实现细节；单次偶发测试失败 |

「判据 / 观测 / 门禁」三者正交，不按同一维度切分：

- **判据** = 可红可绿的断言：§5 四条（常驻上界 / 并行 / 首播延迟 / 稳态欠流）、seek 精度、覆盖度 15 行、BadInput 55 例、播放器契约四条既有断言。
- **观测** = 只记录数值与事实、不参与红绿。
- **门禁** = 能让 CI 失败的检查。判据必然构成门禁的一部分；观测可以是非门禁，但不能因此说「观测没用」。

**播放时钟与源时钟**：源时钟 `S` 是当前已交付 PCM 对应的源时间轴位置（由包时间轴 / 标称时长给出）；播放时钟 `P` 是消费端累计 PCM 换算的 `positionMs = (segmentBaseBytes + m_readPos) / bytesPerMs`（沿用 #49 定义）。两者都不等于墙钟，也不等于「已听到的声音」——取的是**已消费**，ring 深度与 SDL 缓冲的恒定差额归偏置 `D₀`，不进 drift。

`GLOSSARY.md` 新增「观测与判定」章节收四个词条：观测仪表、独立指标、契约漂移、播放时钟与源时钟。「非门禁」是 CI 措辞而非领域概念，只在本规格定义。

## 3. 量 × 等级总纲与非门禁措辞

| 等级 | 含义 | 成员 | CI 可见性（实测） |
|---|---|---|---|
| **L0 已有判据（门禁）** | 可红可绿，数值一字不动 | `doc/streaming-playback-spec.md` §5 四条、seek 精度、覆盖度 15 行 `max(1%,150ms)`、BadInput 55 例 / 396 断言、播放器契约的三连 / 幂等 / 单调 / 无相邻重复 / `ErrorAction` 表 | 14/14 全绿 |
| **L1 已可见、只记录（非门禁）** | 有数值、无阈值 | 四个观测仪表 + `boundaryMicros` / `packets` / `packetsPulled` | **可见且带数值**：两个成功 run 各 24 / 7 / 12 / 11 行；例 `initScanUs 20, startToFirstPcmUs 837, peakHeldBytes 4608, silenceFills 0` |
| **L2 口径已定、无 CI 数值（非门禁）** | 代码有埋点或定义，CI 取不到 | `open_file_ms` / `track_switch_ms`、端到端 drift、契约漂移的跨版本记录 | `metric=` 及两指标名 **0 匹配**；CI 只跑测试二进制 / ctest，不跑播放器生产链 |
| **L3 待验校验（非门禁）** | 现有素材不足以做**增强**校验，不影响 L0 | 同格式长短配对的峰值交叉校验（§6） | 非门禁，不注册 `add_test` |

### 3.1 非门禁的标准措辞（硬性）

每个 L1 / L2 / L3 项在规格、CI step 注释与文档里必须带这句，不得省略或改写：

> 本节数值只作观测记录，**不作为失败门禁**；记录失败（素材缺失 / 命令异常 / 无输出）不得让 CI 失败，也不得被解读为判据通过。

这句约束的是**失败语义**，不是「数值可以不看」。`continue-on-error: true` 与命令末尾 `|| true` **双保险都保留**：前者管 GitHub 步骤级失败，后者管 shell 命令级失败（`grep` 无匹配返回 1），覆盖的不是同一个失败面，去掉任一都会让观测 step 在某些失败形态下把 CI 染红。

### 3.2 定标 → 立判据的升级流程

地图已定「不为缺基线的指标拍数值阈值」。把这句写成可执行步骤：

1. **取数**：从连续不少于 10 次成功的、push 到 master 的 `sdk-coverage` run 里取 L1 / L2 数值，覆盖冷 / 热 runner 状态。这是**定标样本量，不是判据阈值**，不受「判据不新造」约束。
2. **归档**：按格式分组写入 `docs/research/` 下的事实基线，附 run id 与日志行号。
3. **看分布**：记 min / max / 中位数，逐个解释离群（冷启动、素材差异、runner 负载）。结构与时间值要分开看——实测结构值稳定（`peakHeldBytes 4608` 两轮一致），而 µs 时间值跨运行波动明显（`boundaryMicros 6541` vs `417`）。
4. **单开票拍板**：阈值、量纲与失败语义必须在一张独立 issue 里提出并留依据，不在规格里偷渡数字。
5. **生效前禁止**：阈值被拍板前，不得写入任何断言、不得注册 `add_test` 分组、不得把观测 step 改成门禁。

### 3.3 `TIMEOUT` 与 CI 分档

维持不动，归界外。#68 §12.4 第 4 条把「`sdk_unit_tests` 约 191 s 命中 `TIMEOUT 180`、是否调整交用户决策」留下，事实基线已推翻其前提：该目标现已拆分，CI 实测 14 个 `sdk_*` 目标全绿、总测试时间 67–97 s，`TIMEOUT` 未命中。本图按批量授权裁「不动」，不拆快集 / 全量集、不新增耗时 gate、不改覆盖度矩阵报告步骤。

### 3.4 稳态欠流判据的触发条件清单

`doc/streaming-playback-spec.md` §12.3 的假定今天仍成立（消费端不按实时墙钟节流；`shouldFillSilence()` 不读 ring 空条件、`got == 0` 不计数，判据实为「稳态窗口内静音填充为零」而非「无欠流」）。本图**不重开该判据**，但要求实现 effort 在下列任一条件出现时回来显式重审：

1. 消费模型改为水位驱动；
2. 出现真实解码慢于消费的用例；
3. `silenceFills` 的计数语义或豁免窗口发生变化。

4. `underrunTicks` / `deviceWriteFailures` 的计数语义或豁免窗口发生变化。

### 3.5 数值阈值的最终裁决（2026-11-08，[#104](https://github.com/wt159/SoundBridge/issues/104)）

§3.2 第 4 步的单开票拍板由 #104 承接，按用户 2026-11-08 的一次性批量授权（「需要我拍板的问题都选择你的推荐」，见 #94 Notes）逐项裁决。**五项结论全部落在「维持只记录、不设任何数值阈值」**——这不是推迟决策，而是 13 run 实测数据支持的确定性结论：有样本的两类证明不适合设门禁，无样本的两类被硬约束禁止拍板，结构值已有 L0 判据覆盖。

| 量 | 裁决 | 依据 |
|---|---|---|
| drift `ρ` / `R` | **维持只记录，`R` 不拍** | O1 最小取数点**已裁决不落地**（[#105](https://github.com/wt159/SoundBridge/issues/105)，依据见 §4.4），无 `S(t)` / `P(t)` 实测序列，§3.2 第 1 步的取数前提根本不成立；任何数值都是凭空拍板 |
| `initScanUs` / `startToFirstPcmUs` | **维持只记录，不设上界** | 13 run 波动 1.5–1.9× 且取值互不相同，冷 / 热 runner 混杂（11.3–29.1 min）；设上界会把「runner 慢」误判为「产品回归」，与已登记的 Linux coverage 偶发 flake 同源 |
| `boundaryMicros` | **永久只记录** | 78 样本 25–7887 µs、极差 315×、77/78 互异；它测的是逐包边界重算的一次墙钟耗时，受 runner 负载 / 页缓存 / CPU 调度 / 素材包数共同影响，不是被测对象的稳定属性。任何上界要么宽松到无意义、要么必然 flaky |
| `peakHeldBytes` / `packets` / `delivered` / `upper` | **不需要新阈值** | 13 run 完全恒定（`distinct=1`），由素材与包契约决定；§6 的跨格式峰值差判据已通过、#48 常驻上界以单素材实测为准。再设上界是重复计量，还会制造第二个真相源 |
| `open_file_ms` / `track_switch_ms` | **维持只记录，禁止拍板**；原写「先做 O2」，O2 已由 [#106](https://github.com/wt159/SoundBridge/issues/106) 裁为**不实现、维持 CI 不可见**（见 §8.3） | CI 0 匹配、无样本；且 §5 明写 `initScanUs`(µs) 与 `open_file_ms`(ms) 不是同一量的两次测量、禁止跨源比较，不能拿 µs 基线给 ms 指标定标 |

**第 5 步的状态**：本次未拍板任何阈值，故「生效前禁止」由暂时生效转为**永久生效**——不得写入断言、不得注册 `add_test` 分组、不得把观测 step 改成门禁。§3.1 的非门禁标准措辞、`continue-on-error: true` + `|| true` 双保险、14 个 `sdk_*` 目标与全部既有判据数值一字不动。

**反悔通道**：若将来 O1 / O2 落地并确实要设阈值，**另开一张新票**（不重开 #104）重走 §3.2 五步：新证据需要新的定标样本与独立拍板，#104 的结论只覆盖「当前无样本 / 样本不适配」这一状态。新票在阈值被拍板前同样受第 5 步约束。**2026-11-08 O 链收口后**：O1（[#105](https://github.com/wt159/SoundBridge/issues/105)）/ O2（[#106](https://github.com/wt159/SoundBridge/issues/106)）均已裁为不落地，故「若将来 O1 / O2 落地」不再有现成路径；新票须同时重审 §4.4 的取数点方案（不得扰动判据主循环，并给出跨平台 `-j4` 稳定性证据）与 §5 的两条硬约束（后者须由人拍板）。

**授权说明**：#104 开票时打的是 `ready-for-human`，按「数值阈值须由人确认」的保守理解留给人。用户此前已明确给出「需要我拍板的问题都选择你的推荐」的批量授权（11-08 第三次写入 #94 Notes），且本次结论是**不新增任何门禁**的保守方向、零代码 / 零 CI / 零判据改动，故按该授权收口。若用户希望改为设具体数值，另开新票即可，不与本节冲突。

## 4. 端到端 drift 的定义、判定式与定标

### 4.1 取数点与量纲

- `S(t)`：源时钟，当前已交付 PCM 对应的源时间轴位置，**ms**。
- `P(t)`：播放时钟，消费端累计 PCM 换算的 `positionMs`，**ms**。
- `W(t)`：墙钟，仅用于标记采样时刻，**不进偏差式**（§3.4 的假定）。
- 偏置 `D(t) = P(t) − S(t)`；恒定部分 `D₀` 由 ring 深度与设备缓冲造成，**不是 drift**。drift 只量 `D` 随播放推进的变化量。

量纲用毫秒记录 `D`，判定用**相对漂移率** `ρ = ΔD / ΔP`（无量纲，可以 ppm 记）。理由：长时播放下绝对偏差会随时长线性放大，给绝对值设上界等于给「播多久」设上界，没有意义。

### 4.2 判定式（阈值待定标，本规格不拍）

```
ΔD = | D(t₂) − D(t₁) |
ρ  = ΔD / ( P(t₂) − P(t₁) )
判据形状：ρ ≤ R        （R 留空，按 §3.2 流程定标后单开票拍板）
```

采样在**稳态窗口**（首帧后 → EOS 前，排除启动 / seek / 切歌，沿用 §5 欠流窗口定义）按固定播放进度间隔取点（每 10% 标称时长一点，至少 5 点），不按墙钟采样。

**不复用 `max(1%,150ms)`**：那个是单次 seek 的定位误差容差，量的是「一次定位偏了多少」，绝对项与相对项混用且以标称值为基准；drift 量的是两条时钟随播放推进的**相对发散率**，量纲与统计对象都不同。复用会制造「每小时漂 1% 也算合格」这种规格从未承诺过的结论。这是「判据不新造」要求的显式理由：不新增数值，也不假借既有数值。

### 4.3 与既有判据的边界

首播延迟 `startToFirstPcmUs`、稳态欠流 `silenceFills == 0`、seek 精度三者都不量累计偏差。drift 若将来立判据，进**独立观测集**（L2 → L0 升级），不并入 §5 判据集，也不改 §5 任何一个数字。

### 4.4 最小取数点（图外 O1）

现状 `StreamMetrics` 无 drift 仪表。实现 effort 需要的最小改动是：在消费端提供 `S(t)` 与 `P(t)` 的**同一时刻同步快照**，禁止两值异步各取一次（会凭空造出抖动）。不新增同步解码入口、不改 `positionMs` 归消费端的归属、不改 10 ms push 节奏。

**2026-11-08 O1 最终裁决（[#105](https://github.com/wt159/SoundBridge/issues/105)）：不落地生产代码，只保留取数点设计与实测证据**。

本轮按一次性批量授权确实实现过一版最小取数点（`AudioStreamDecoder::clockSnapshot()` + 解码线程写的原子 `m_sourceClockMs`；`sourceMs` 复用 EOS 汇总 `measuredMs` 的公式、`playMs` 取 `positionMs()`；判据套件的稳态消费循环按 10% 进度只记录序列），但本机 `ctest -j4` 对照实验否掉了它：

| 形态 | `-j4` 全量 14 目标结果 |
|---|---|
| `master` 基线（无本轮改动） | **9 / 9 轮全绿** |
| O1 周期采样 + 逐行打印 | 2 / 4 轮假红 |
| O1 周期采样 + 单行汇总 | 1 / 4 轮假红 |
| O1 收尾单次快照、主循环零额外调用 | 1 / 5 轮假红 |

假红点全是**既有**时序敏感断言（`test_player_integration.cpp:1297` 的 seek 后位置单调、`test_streaming_budget.cpp:963` 的 SEEKING 12 ms 窗口 `silenceFills > 0`），单目标串行 3/3 绿；失败目标不在本次新增判据里，但假红率从 0 升到约 30%，说明落在解码线程 / 判据主循环上的额外写会放大本机 `-j4` 的调度抖动。按「不改任何既有判据、不放宽既有时序窗口」的硬约束，不能靠改判据消化。

结合 [#104](https://github.com/wt159/SoundBridge/issues/104)「维持只记录、不设任何数值阈值」且 §3.2 第 5 步永久生效：稳态快照序列没有下游消费方，为它承担回归风险不成立，故裁 **O1 不落地**，`sdk/` 与 `.github/` 零改动。本节的取数点定义与「同一时刻同步快照」要求继续有效，作为将来真要定标时的设计输入。

**反悔通道**：若将来要为 drift 设阈值，另开一张新票（不重开 #105 / #104）重走 §3.2 五步，并在同一张票里用「不扰动判据主循环」的方式实现取数点（例如独立于解码线程的低频发布 + 独立观测进程），且必须给出跨平台 `-j4` 稳定性证据。

### 4.5 定标流程

按 §3.2 五步；素材只用现有 15 行里时长最长的若干首，不合成长音频；冷 / 热 runner 各取一组；`ρ` 的分布稳定之前不谈 `R`。

## 5. 启动开销与切换开销的口径

| 量 | 单位 | 取数点 / 落点 | 判不判 | CI 可见性 |
|---|---|---|---|---|
| `initScanUs` | µs | init 期只读扫描，`StreamMetrics.h`，`StreamingBudget` 的 `MESSAGE` | 只记录 | 有数值（L1） |
| `open_file_ms` | ms | 生产链 `sdk/MusicPlayList.cpp:288-290` → `sdk/Metrics.cpp:46-49` | 只记录 | **不可见**（L2） |
| `track_switch_ms` | ms | `sdk/MusicPlayList.cpp:431`，起止沿用 #51：新任务 `start()` 之前销毁旧任务（stop+join 旧线程、旧 ring 引用计数归零、建新 ring / decoder） | 只记录 | **不可见**（L2） |

- `initScanUs` 与 `open_file_ms` **不是同一个量的两次测量**：前者测扫描 / 建索引，后者测「打开文件到可用」的更宽路径。规格禁止跨源相减、比较或互相换算；各自只能纵向跟自己的历史比。记录时保留原单位，比较前显式注明单位。
- 维持「只记录、不设阈值」并写入规格条款（含 §3.1 非门禁措辞）。理由是硬事实：两个生产链指标在 CI 里 0 匹配、连定标样本都没有，此时设阈值等于凭空拍板。
- 区分两种状态：`initScanUs` 属「已可见但不定标」；`open_file_ms` / `track_switch_ms` 属「代码已记录但 CI 不可见」。让后者在 CI 可见是图外 O2，且**不得为可见性去跑播放器生产链、不得新增耗时 gate**。
- 与 §5 判据不重叠：首播从 `AudioStreamDecoder::start()` 起算到设备首次 `write()`，**不含** init 只读扫描；切歌窗口也不进首播判据。将来若给这两项设阈值，须先证明不与「首播长短差 ≤150ms」重复计量。

> **`track_switch_ms` 取数窗口时点注记（2026-11-16，地图 #173）**：上表该行「起止沿用 #51：新任务 `start()` 之前销毁旧任务（stop+join 旧线程、旧 ring 引用计数归零、建新 ring / decoder）」是定稿时点口径。软取消落地后切歌路径不再 join，实测窗口改为「旧任务退役（只置取消位）→ 新任务 `start()` 返回」；指标名、单位、`Metrics::RecordTiming` 落点、CI 可见性（L2 不可见）与「只记录、不设阈值」全部不变。**本节既有行一字不动**。

### 5.1 数据源句柄预算与失败成因（2026-11-22，地图 [#273](https://github.com/wt159/SoundBridge/issues/273) / [#278](https://github.com/wt159/SoundBridge/issues/278)）

上表不新增行、不改口径。数据源可关闭可重开（[`streaming-playback-spec.md`](streaming-playback-spec.md) §4.5）之后，需要两件 L2 观测，**只记录、不设阈值**（措辞按 §3.1）：

| 量 | 单位 | 取数点 / 落点 | 判不判 | CI 可见性 |
|---|---|---|---|---|
| `datasource_open_handles` | count | `FileSource` 的打开句柄当前值，在扫描汇总与切歌完成两个边界由 `Metrics::RecordGauge` 记录 | 只记录 | **不可见**（L2） |
| `datasource_open_peak` | count | 进程内打开句柄峰值，与当前值在同样两个边界一起记录 | 只记录 | **不可见**（L2） |

- 两个量都是**进程级**口径（不是 per-playlist、不是 per-file），因为要约束的是「千曲条目数不再映射到句柄数」这件事本身。
- **失败成因分级**只落在文本面，不落在错误码面：`addMusicInternal` 的重开 / 打开失败按内部 `status_t` 映射为 `open failed: too many open files`（`NO_MEMORY`）、`open failed: permission denied`（`PERMISSION_DENIED`）、`open failed: not found`（`NO_INIT`）、`open failed`（其余）。对外错误码仍是既有的 `FileOpenFailed`，**不新增 `ErrorCode`**。
- `reportScanSummary` 的既有文案与聚合键（`ErrorCode`）**不变**；成因拆分以一条**追加**的汇总日志表达（`scan summary causes <cause>=<n> ...`，仅在有打开失败时输出），不改既有那行。
- 判据可断言的部分：`1000` 条入列后 `datasource_open_peak == 1`、切歌窗口内 `datasource_open_handles <= 2`。成因文案只能人工看日志，**不作为门禁**。
- **2026-11-25 扫描窗口判据追加（[地图：扫描不阻塞控制面](https://github.com/wt159/SoundBridge/issues/313) 收口，ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md)）**：上条「`1000` 条入列后 `datasource_open_peak == 1`」**原文保留、判定不变**（该用例不启扫描线程，仍是串行探测的正对照）。**追加**扫描窗口的构成与上界：扫描探测改由专用扫描线程串行执行（不进控制队列），无并发单条添加时峰值为 1；扫描线程与控制线程各处理一条时上界为 **2**（扫描线程 1 + 控制线程 1），对应判据 `CHECK(FileSource::peakOpenHandleCount() <= 2)`。取数点**不新增**，判据直接读进程内静态 gauge；`Metrics` 仍是 L2「只记录、CI 不可见」，§8.3 的 O2 裁决不变。

- **2026-12-18 慢介质千曲扫描取证回填（地图 [#596](https://github.com/wt159/SoundBridge/issues/596) 收口；取证 [#602](https://github.com/wt159/SoundBridge/issues/602) / 裁决 [#603](https://github.com/wt159/SoundBridge/issues/603) / 落地 [#604](https://github.com/wt159/SoundBridge/issues/604)）**：上两条判据原文与判定一字不动（`1000` 条入列 `datasource_open_peak == 1`、`peakOpenHandleCount() <= 2` 仍由既有自动化用例锁住）。本注记只回填事实、**不新增指标行、不设阈值、不进 CI**（#104 / O2 不变）。可采信 SMB 介质（用户 2026-12-18 采信；同机 WSL2 Samba 4.19.5 SMB2/3 共享 `Z:`，非远端主机、非机械盘）1000 曲 / 11 格式自动扫描：`addMusicDir → 第 1000 曲入列` 13,992.5 ms（首曲 41.4 ms，1000/1000 无剔除），`open_file_ms` n=1000 / 中位 11 / p95 25 / max 62 ms（sum 13,389 ms），句柄 gauge 最大 `datasource_open_handles = 2`、`datasource_open_peak = 2`（切歌与扫描汇总边界采样）；补充边界同曲库 WSL2 9P UNC 两轮 21,941.1 / 21,662.5 ms（中位 11 / p95 82、81 ms）；NVMe 对照 10,362.8 ms（中位 9 / p95 17 ms、峰值 1）。裁决：维持串行扫描、句柄峰值上界 1 / 2 为终态，反悔条件未命中；重开条件与口径见 [ADR 0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md) 末条 2026-12-18 注记。
### 5.2 切歌 open 段与等待期的口径（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / [#290](https://github.com/wt159/SoundBridge/issues/290)）

切歌重开经专用 IO 执行器（ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md)）后，等待窗口与收尾是两段，需要分开看。沿用 §5.1 模式：**不新增主表行、只加小节；只记录、不设阈值**（措辞按 §3.1）；`switch_open_ms` / `switch_open_pending_total` 与 `open_file_ms` / `track_switch_ms` 同属「代码已记录但 CI 不可见」（L2），O2 的既有裁决（不实现可见性）对它们同样适用。

| 量 | 单位 | 取数点 / 落点 | 判不判 | CI 可见性 |
|---|---|---|---|---|
| `switch_open_ms` | ms | IO 执行器 job 内单独计时：`acquire()` 进入 → 返回（**不含**等待窗口与 commit 收尾）；`Metrics::RecordTiming`，标签 `traceId` / 路径 / 下标 | 只记录 | **不可见**（L2） |
| `switch_open_pending_total` | count | `beginSwitch` 超窗（> 50 ms）时记 1，标签同上；控制面「有界等待生效了」的计数 | 只记录 | **不可见**（L2） |

- **`track_switch_ms` 口径不变**：两阶段化后同步 commit 与 pending commit 共用同一收尾出口（`installSwitchTask`），取数窗口仍按上面 2026-11-16 时点注记的口径——「旧任务退役 → 新任务 `start()` 返回」。pending 路径上等待期不计入（已由 `switch_open_ms` 单独覆盖），两量相加不等于端到端切歌耗时，禁止跨量相减或换算（§5 既有规则）。
- **介质分类不做**：本图不实测（无网络盘 / 机械盘环境），分类只能依赖目标介质的现场数据——与前提矛盾。两个指标带路径标签，将来若需分类由日志面事后聚合，不新增运行时自适应逻辑。
- **等待期命令响应延迟不单独设指标**：控制面预算由线程模型保证（`kSwitchOpenWaitMs = 50` 是常量不是测量值），等待期内的命令在控制队列上照常排队执行，其延迟就是既有 WorkQueue 的延迟，不重复计量。
- **确定性判据（自动化）**：`FileSource::setOpenDelayForTest(uint32_t ms)` 注入慢 open——落在 `acquire()` 入口、拿锁**之前**（对生产开销严格为 0：原子读一个默认为 0 的静态值），进程级生效、默认 0、只在测试显式设置。`sdk_unit_tests` 的 `MusicPlayList Pending Switch` 组 8 例用它驱动 pending 路径：50 ms 等待窗与 300 ms 注入延迟两侧断言，判据不依赖真实慢盘。
- **真机慢盘判据（人工 / 待验证，验证环境 = 真机网盘或机械盘）**：切歌到出声 ≤ 300 ms 的预算在慢介质上**无自动化入口**（本机不实测，图内四裁之一）；登记为待验证，取证依赖真实慢盘上的 `switch_open_pending_total` 与日志时间戳，不作为门禁。
- **2026-12-18 慢介质切歌延迟取证回填（地图 [#595](https://github.com/wt159/SoundBridge/issues/595) 收口；取证 [#598](https://github.com/wt159/SoundBridge/issues/598) / 裁决 [#599](https://github.com/wt159/SoundBridge/issues/599) / 落地 [#600](https://github.com/wt159/SoundBridge/issues/600)）**：上条待验证条目原文与「不作为门禁、不设数值阈值」的判定一字不动，本注记只回填事实（#104 / O2 不变）。可采信 SMB 介质（用户 2026-12-18 采信；同机 WSL2 Samba 4.19.5 SMB2/3 共享 `Z:`，非远端主机、非机械盘；`SDL_AUDIODRIVER=dummy`、无人工秒表）1000 曲 / 11 格式：35 次用户切歌动作 `switch_open_ms` 0–27 ms（中位 17 / p95 22，全在 50 ms 窗内）、用户动作 `switch_open_pending_total = 0`；全量 43 条切歌 trace 仅 1 条 pending（`Z:/track_0950.aif`，51 ms，trace `1797523935405-72`，曲终自动推进，非用户切歌）；`track_switch_ms` 0–1 ms、同 trace `trace start → putMusicPlayListCurBuf` 近似 1–30 ms、句柄 gauge 最大 2。补充边界：WSL2 9P UNC 两轮 35 次用户切歌 8–47 ms、pending 0；NVMe 对照 35 次全 0 ms。裁决：反悔条件两条均未命中，维持「不做预取」，重开条件见 [ADR 0020](../docs/adr/0020-switch-open-bounded-wait.md) 末条 2026-12-18 注记。
- **数值来源（预算，不是门禁）**：控制面 100 ms / 出声 300 ms 在 [`doc/buffering-switching-spec.md`](buffering-switching-spec.md) §5 与 ADR 0020 登记；`150 ms` 是 UI 迟滞常量（[`doc/app-ui-spec.md`](app-ui-spec.md) §2.7），**不与首播门槛 300 ms 复用同一常量**——首播是 `AudioStreamDecoder::start()` 起算到设备首次 `write()`，切歌出声窗口含重开与收尾，两者不是同一个量。

## 6. 跨素材峰值差判据的状态（含一处事实更正）

### 6.1 更正

`doc/streaming-playback-spec.md` §12.4 第 3 条写「跨素材峰值差判据（`|peak_long − peak_short| ≤ P`）因素材矩阵缺口（ogg / wma 各仅 1 首、无同格式长短配对）不可验，#67 已如实标注」，**与事实冲突**：

- §5 原文要求的是「15 行**任意**长短素材对 `|peak_long − peak_short| ≤ P`」，从不要求同格式；#67 票面验收项明写「长短配对（3.7 s ogg ↔ 259 s wma）峰值差 ≤ P」，其 resolution comment 明写「StreamingBudget 四条判据全绿」。
- 事实基线下两个成功 CI run 都有 `peakHeldBytes` 数值（两轮均出现 `4608` 等），判据实跑过。

### 6.2 裁决

- 峰值差判据状态 = **已通过（按 §5 的跨格式长短配对）**，归入 L0，不是「不可验」、不是「未设立」。
- `P`（15 行实测最大包字节数 ×2）、15 行矩阵、判据表达式**一字不动**；**不降级为「只记录」** —— 把已有的可红可绿判据改成观测，等于改判据状态，违反「不改既有判据」。
- 「无同格式长短配对」只是**格式内交叉校验**没做，是增强项而不是判据成立的前置条件。事实基线显示 `.aac`（10 / 221 s）与 `.m4a`（69.9 / 12 s）其实已有同格式长短对，可做有限交叉校验；ogg / wma 各 1 首仍缺。
- 格式内交叉校验登记为 **L3 待验（非门禁）**：验证步骤归图外 O3，不补素材、不改 `P`、不重开 #48 常驻上界判据。上界仍以单素材实测为准，峰值差是交叉校验，两者不互相连累。
- 与 §4 drift 共享的长短配对依赖合并进 O3 一条，不另立清单项。

## 7. 播放器公开契约漂移的长期观测

### 7.1 观测对象与漂移定义

**契约面（必须观测）**：`PlayerState` 三态取值集合与迁移、六个回调及其顺序（曲目三连 `track → duration → position`、错误统一 `error → state`）、七个控制入口的 `void` 签名、`ErrorCode × ErrorAction` 表、`duration() == 0` 的空操作、「有码不承诺上报」三码清单。

**不观测**：内部 `MusicPlayerState` 写入时机、ring 水位、WorkQueue 优先级等实现细节。

漂移只指两类：① 跨版本：公开契约相对本规格 / `doc/player-state-contract.md` 的可观察偏离；② 跨运行：同一版本两次运行的事件序列契约不一致。文档措辞差异属文档维护，单次偶发失败属回归缺陷（由既有判据管），都不是漂移。

### 7.2 记录面：不新增任何东西

`sdk/test/mocks/PlayerMocks.hpp` 的 `event_sequence` / `position_values` 是**测试内记录器**，不跨运行留存；事实基线确认没有跨版本 / 跨运行的漂移记录面。**本图决定不补这个面**：不加 CI step、不加日志摘要、不新增耗时 gate、不加第二个真相源。

理由是契约面已有可红可绿判据在 14 个 ctest 目标里长期跑着（三连、幂等、position 单调、状态序列无相邻重复、`ErrorAction` 表）。**长期观测 = 规格 + ADR 的版本化记录 + 既有判据**：每次公开契约变更必须同步更新 `doc/player-state-contract.md`（§10）、`GLOSSARY.md` 词条与（必要时）`docs/adr/0004`，并在 PR 里引用；这就是「口径」，不需要新仪表。

### 7.3 非门禁措辞与既有判据并存（关键）

> 本节的**观测记录**不作为失败门禁；但契约本身仍由既有可红可绿判据门禁覆盖，二者不互替，也不得据此解读为「契约可以不测」。

这句与 §3.1 的标准措辞并列写进规格，专门防「只记录不设门槛」被读成「撤销测试」。

### 7.4 ADR 与判据缺口

**不开 `docs/adr/0005`**。三条判据逐条不成立：不改公开 API、不改变状态集合，没有难反悔的架构决策；「只记录 + 非门禁」是 #68 先例的直接沿用，无背景也不会惊讶；唯一的真实权衡「不为缺基线指标拍阈值」是地图前提，不是新架构决策。与 `docs/adr/0004-player-state-three-values.md` 是引用关系，不新增 ADR。

§10.4 登记的 **C1 error→state 顺序 / C5 设备错误不跳轨缺端到端判据** 保持原状，本图**不收口**：界外已排除「新增可注入错误接缝」，只观测不注入覆盖不到带状态变化的错误路径。规格留此指针，避免后来者误以为漂移观测已经补上了这个洞。**2026-11-08 收口**：用户拍板单开 effort，[#109](https://github.com/wt159/SoundBridge/issues/109) 重审「不新造接缝」、[#110](https://github.com/wt159/SoundBridge/issues/110) 落地判据，PR [#111](https://github.com/wt159/SoundBridge/pull/111) 合并且 **PR 阶段** Linux / Windows CI 双绿，**本洞已补齐**（合并后 push run 的偶发 SIGSEGV 与 rerun 取证见 `doc/player-state-contract.md` §10.4）。本段「保持原状 / 本图不收口」是 #94 起图时的历史结论，保留作留痕；#94 的观测口径本身未变。反悔通道（撤掉注入点须另开新票并同时处理两条判据的归属）见该规格 §10.4。

## 8. 验收判据与回归基线

### 8.1 零改动声明

本图**不改代码、不改用例、不改 CI 配置、不改任何既有数值**。以下一字不动：14 个 `sdk_*` ctest 目标（含 `sdk_streaming_tests`）、挂在 7 组上的 `TIMEOUT`（快集 / streaming / interaction 180，坏输入四段 120）、快集 / 全量集划分、`max(1%,150ms)`、`r × good`、5pp、零容差差分、BadInput 55 例 / 396 断言、覆盖度 15 行、`sdk-coverage.yml` 观测 step 的 `continue-on-error` + `|| true`。

### 8.2 契约 × 判据 × 落点

| 条款 | 判据形态 | 落点 |
|---|---|---|
| §3 等级总纲与非门禁措辞 | 规格内条款 + review checklist；非门禁 step 的失败语义 | `doc/observability-contract.md` §3、CI step 注释 |
| §3.2 定标流程 | 流程可执行性检查（取数 → 归档 → 分布 → 单开票 → 生效） | 规格 §3.2 |
| §4 drift 定义与判定式 | **无判据**（`R` 未定标）；只锁取数点与量纲 | 规格 §4 + 图外 O1（[#105](https://github.com/wt159/SoundBridge/issues/105) 已裁不落地，见 §4.4 / §8.3） |
| §5 两个开销口径 | 只记录条款；不含阈值 | 规格 §5 + 图外 O2（[#106](https://github.com/wt159/SoundBridge/issues/106) 已裁不实现，见 §8.3） |
| §6 峰值差状态 | 沿用既有 L0 判据，数值不动；L3 交叉校验待验 | `doc/streaming-playback-spec.md` §5 / §12.4、图外 O3 |
| §7 契约漂移 | 既有可红可绿判据 + 规格 / GLOSSARY 版本化记录 | `doc/player-state-contract.md`、`GLOSSARY.md`、图外 O6 |
| §8.1 零改动 | 与 `git diff` / 14 目标全绿对照 | 本规格、各票 resolution |

**不为「可判定」去造数值**：本图能红能绿的对象本来就少，其余靠规格条款与 review checklist 约束，这是刻意取舍，不是遗漏。

### 8.3 图外实现清单 O1–O6

编号与 #42 的 E1–E15、#75 的 C1–C6 **不重号、不混入那两条链**。全部「图外、不进本图验收」：

| 编号 | 内容 | 与 E 链接口 |
|---|---|---|
| **O1** | drift 最小取数点：`S(t)` / `P(t)` 同步快照（§4.4；**2026-11-08 已裁不落地，见 §4.4 对照表**） | 原写「须在 E 链涉及时钟改造之前落地」，该前置前提已失效（见下方事实更正），终态以下方状态核对表为准 |
| **O2** | 让 `open_file_ms` / `track_switch_ms` 在 CI 可见（可选，不新增耗时 gate） | 可与 E 链并行 |
| **O3** | 格式内长短配对峰值交叉校验的验证步骤（含 drift 共用素材依赖） | 可与 E 链并行，不补素材 |
| **O4** | §3.4 稳态欠流三条触发条件清单落进规格 / 测试注释 | **E 链改消费模型之前必须落地** |
| **O5** | 按 §3.2 采集 ≥10 次成功 CI run 的定标样本（**2026-11-08 已完成**，见 `docs/research/observability-calibration.md`） | 与 E 链并行，纯观测 |
| **O6** | 公开契约变更时的规格 / GLOSSARY 回填 checklist（§7.2） | 随任何改公开头的 effort 执行 |

**2026-11-08 事实更正（E 链接口）**：本表 O1 / O4 的「须在 E 链之前落地」写于 #94 起图时，当时假设 #42 第 10 章的 E1–E15 实现 effort 尚未执行。实际该 effort **早已由 Spec [#55](https://github.com/wt159/SoundBridge/issues/55)、执行票 #56–#68 与 PR [#69](https://github.com/wt159/SoundBridge/pull/69) 全部落地**（#67 明写 StreamingBudget 四条判据全绿），其中 #58 已改播放位置单轨化、#65 已改 seek 精度。因此 O1 / O4 的「前置」前提已失效，两项现应理解为**回溯补做**：若未来再有时钟 / 消费模型改动，按 O1 / O4 的口径先补取数点与触发条件清单；本表其余行的「与 E 链并行」不受影响。[#8](https://github.com/wt159/SoundBridge/issues/8) **当时**按约定只作目的地锚点、不重开 E 链（**2026-11-08 终态：该票已由用户拍板 CLOSED，锚点约定终止**，见 [resolution](https://github.com/wt159/SoundBridge/issues/8#issuecomment-6720428994)；本段保留作当时状态的留痕）。

**2026-11-08 O 清单状态核对（#104 收口时）**：六项在起图时统称「图外、不发射」，容易让后来者误以为全都没做。逐条核对实际状态：

| 编号 | 规格层 | 实现层 | 剩余动作与约束 |
|---|---|---|---|
| O1 | 已定义（§4.4 同步快照） | **已裁决不落地**（[#105](https://github.com/wt159/SoundBridge/issues/105)，已关闭） | 实现过一版后由 `ctest -j4` 对照实验否掉（**完整对照表见 §4.4**）；#104 永久不设阈值后无消费方。取数点设计与反悔通道见 §4.4 |
| O2 | 已定义 | **已裁决不实现**（[#106](https://github.com/wt159/SoundBridge/issues/106)，已关闭） | §5 两条硬约束与「CI 只跑测试二进制 / ctest」互斥；#104 永久不设阈值后可见性无消费方。反悔须另开新票重审约束并重走 §3.2 五步 |
| O3 | 已定义（L3 待验） | **已落地**（[#107](https://github.com/wt159/SoundBridge/issues/107)，已关闭，纯文档） | [`docs/research/peak-gap-crosscheck.md`](../docs/research/peak-gap-crosscheck.md) 给验证步骤与已归档数值；不补素材、不改 `P`、不加断言；口径限制已显式登记 |
| O4 | **已落地**（§3.4 三条触发条件） | 规格层完成 | 仅剩「测试注释」可选；不重开稳态欠流判据 |
| O5 | **已完成**（`docs/research/observability-calibration.md`） | 完成 | 第 4 步已由 #104 裁决，见 §3.5 |
| O6 | **已落地**（§7.2 回填要求） | 规格层完成 | 「每次公开契约变更须同步更新规格 §10 / GLOSSARY / 必要时 ADR 0004 并在 PR 引用」已成规格条款；独立 checklist 文件可选 |

因此（**2026-11-08 O 链收口之前的状态**）真正剩余的只有 **O1 / O2 / O3**：O1 需动生产代码、O2 需先重审自身约束、O3 为纯校验。三者当时都**需要新 effort 授权**，本图与 #104 均不发射。此前把 O 项笼统记作「O1–O4 / O6 全未做」不准确，已在项目记忆中更正。**收口后的终态以下一段与状态核对表为准。**

**2026-11-08 O 链收口（[#105](https://github.com/wt159/SoundBridge/issues/105) / [#106](https://github.com/wt159/SoundBridge/issues/106) / [#107](https://github.com/wt159/SoundBridge/issues/107)）**：用户给出一次性批量授权后按最保守方案发射并收口。O1 实现一版后由 `ctest -j4` 对照实验否掉，裁为不落地并留下取数点设计与实测证据（§4.4）；O2 重审后裁「不实现、维持 CI 不可见」并写明反悔通道；O3 以纯研究笔记落地 L3 验证步骤。**三票最终均未改动 `sdk/` / `.github/` 与任何既有判据数值 / 用例断言**，#104「不设数值阈值」与 §3.2 第 5 步永久生效的裁决不变。至此 **O1–O6 全部有终态**，图外清单无剩余可发射项；[#8](https://github.com/wt159/SoundBridge/issues/8) **当时**按约定只作目的地锚点（**2026-11-08 终态：已 CLOSED、锚点约定终止**，见 [resolution](https://github.com/wt159/SoundBridge/issues/8#issuecomment-6720428994)）。

### 8.4 回归影响

本图零代码改动 → 回归零影响。若将来按 O 清单动代码，须重跑 `ctest -j4` 全部 14 个 `sdk_*` 目标、`MediaCoverage` 15 行、`BadInput` 四段，且**跨平台改动必须等 Linux `sdk-coverage` 绿**（本地 Windows 全绿不算完成）。注意 Linux coverage 存在低概率单目标 flake（2026-11-08 实测 `sdk_badinput_rejection_tests` 的 20 s 等待偶发超时），判定成败只认 `gh run view --json conclusion`，用 rerun 取证，不为此放宽任何判据。

## 9. 文档接缝与事实更正

### 9.1 回填清单（本次落地）

- `doc/streaming-playback-spec.md` §12.4：五条「后续 effort 输入」逐条标注「已裁决 / 已闭合 / 已过时」，指针指向本规格；第 3 条按 §6 更正。
- `doc/streaming-playback-spec.md` §12.5：更正「8 组 CTest」为 14 组、更正「四个仪表数值仍不可见」；补 `MESSAGE` 的真实落点。
- `doc/player-state-contract.md` §10.3：删除已闭合的「契约漂移长期观测口径」fog，改为指向本规格 §7；§10.4 的 C1 / C5 缺口按 §7.4 加指针。
- `GLOSSARY.md`：新增「观测与判定」章节，收四个词条（§2）。
- `doc/开发方向建议.md`：方向里「在长时播放中实现 drift 检测」加指针到本规格 §4。
- #42 / #75 两张已关闭地图：Not yet specified 各加一行「已由本地图收口」的指针，**不改历史结论**；#8 当时保持 OPEN、不并入（**2026-11-08 终态：该票已 CLOSED，本条是起图时的历史记录**）。

### 9.2 事实更正（来自事实基线，以实测为准）

1. **四个仪表在 CI 里可见且带数值**：两个成功 run（`42442116861` attempt 2 / job `128617560798`、`42442016087` / job `128613044475`）分别出现 24 / 7 / 12 / 11 行，`boundaryMicros` 7 行、`packetsPulled` 39 行。§12.4 第 5 条「未在真实 CI 验证」**已闭合**。
2. **两个生产链指标在 CI 完全不可见**：`metric=` 与两个指标名 0 匹配。§12.4 第 1 条「三个独立指标只有数值与口径」对其中两个**不成立**，已在 §5 分开处理。
3. **§12.4 第 4 条已过时**：`sdk_unit_tests` 已拆分，191 s / `TIMEOUT 180` 命中不再发生，CI 实测 14/14、67–97 s。
4. **§12.5「8 组 CTest」已过时**：现在是 14 个 `sdk_*` 目标，`TIMEOUT` 挂 7 组；`StreamingBudget` 有独立目标 `sdk_streaming_tests`（`sdk/test/CMakeLists.txt:223`，TIMEOUT 180），且被 `sdk_unit_tests` 的 `-tse` 排除。
5. **`MESSAGE` 落点不在 `sdk/test/TestSdkSuite.cpp`**：实际在 `sdk/test/unit/test_streaming_budget.cpp` 与 `test_media_coverage.cpp`。
6. **§12.3 稳态欠流假定仍成立**，本图不重开判据，只登记 §3.4 触发条件。
7. **素材矩阵 15 行**：同格式长短配对仅 `.aac`（10 / 221 s）与 `.m4a`（69.9 / 12 s）；wav 两短、mp3 两长；ogg / wma 各 1 首。跨格式长短配对（3.7 s ogg ↔ 259 s wma）一直在，坐实 §6 的更正。

## 10. 从决策到实现

本图九张票已于 2026-11-08 一次性批量收口：[CI 观测现状与数值基线的事实核对](https://github.com/wt159/SoundBridge/issues/95) → [观测对象的术语边界](https://github.com/wt159/SoundBridge/issues/96) → [门禁策略总纲](https://github.com/wt159/SoundBridge/issues/97) → drift / 开销 / 峰值差 / 契约漂移四张口径票（[#98](https://github.com/wt159/SoundBridge/issues/98)–[#101](https://github.com/wt159/SoundBridge/issues/101)）→ [观测契约的验收判据与回归基线](https://github.com/wt159/SoundBridge/issues/102) → [汇总成观测与判定契约规格及 ADR](https://github.com/wt159/SoundBridge/issues/103)。完整依据在各票 resolution comment，地图只留 gist + 链接。

图外路线沿用 #53 第 10 章：`/to-spec` 折叠 linked decisions → `/to-tickets` 拆 O1–O6 执行票 + 原生阻塞边 → `/implement-spec` 在 integration branch 上实现、一次 `/code-review`。**本图不发射该 effort**（2026-11-08 起图时的状态；该 effort 已由下方 O 链收口，终态见 §8.3），与 #75 的 C 链处理保持一致。

曾明确交后续 effort 的只有一件事：**L1 / L2 的数值阈值**（`R`、`ρ` 分布稳定后的门槛、两个开销是否设限）。该项已于 2026-11-08 由 [#104](https://github.com/wt159/SoundBridge/issues/104) 按 §3.2 五步走完，裁决为「**不设任何数值阈值、维持只记录**」，见 §3.5。本图、O5 与 #104 均不为缺基线的指标拍任何数值，也未改代码 / 用例 / CI 配置 / 任何既有判据数值。

**2026-11-08 图外 O 链**：按一次性批量授权发射 #105–#107（一票一决策 + 原生阻塞边 O2 → O3），在 integration branch 上逐票提交并做一次 `code-review`；三票终态见 §8.3，O1 的 `ctest -j4` 对照实验完整依据见 §4.4。最终净改动只有 `doc/` / `docs/` 文档，按 workflow `paths` 过滤不触发 CI。

**2026-11-08 定标进度**：§3.2 第 1–3 步（取数 / 归档 / 看分布）已由图外 O5 完成，产出 [`docs/research/observability-calibration.md`](../docs/research/observability-calibration.md)：13 个成功 master push `sdk-coverage` run、每个 24 行 `MESSAGE`，结构值跨运行完全恒定、µs 时间值波动 1.5–315×，并登记了「源码行号漂移」与「连续样本口径」两个取数坑。第 4 步的 [#104 数值阈值拍板票](https://github.com/wt159/SoundBridge/issues/104) 已于 2026-11-08 按五步裁决完毕并关闭（结论：不设任何数值阈值，见 §3.5），第 5 步「生效前禁止」转为永久生效。本图、O5 与 #104 均未改代码、用例、CI 配置与任何既有判据数值。

## 时点注记（2026-11-15，#167）

本文所有「55 用例 / 396 断言」表述均为 2026-11-04 时点计数；2026-11-06 起实跑为
**55 用例 / 398 断言**（`7e85f5f13` 新增 2 条断言，四段 201+36+57+104，见 #22 / #118 的
时点更正 comment）。本注记只登记时点口径：**55 用例基线、所有既有数值与判定结论一字不动**；
裁定与逐处落点见 #167 resolution，事实真源见 #165 resolution。

## 时点注记（2026-12-13，收口后审计 [#533](https://github.com/wt159/SoundBridge/issues/533)）

1. **坏输入断言数 398 → 400**：`71a1bf037`（2026-11-22，播放列表编辑契约）在 `BadInput Rejection` 的
   `auto skip skips tracks that already failed in this session` 新增 `REQUIRE(uid0 != 0)` /
   `REQUIRE(uid2 != 0)` 两条断言（同一提交把 `isTrackFailed` 改成按 uid 查）。四段实跑
   **203+36+57+104 = 400**，用例数仍 55、`ctest` 仍拆四个目标（2026-12-13 复测）。
2. **覆盖度矩阵 15 行 → 24 行 / 18 扩展名**：2026-11-08 时点确为 15 行 / 11 扩展名（`429a616a9`）；
   其后 #518 16 行 → #523 20 行 → #520 21 行 → #521 22 行 → #527 24 行。行数与扩展名真源见
   `doc/format-support.md` 的覆盖度基线注记。
3. **`sdk_*` ctest 目标 14 → 15**：第 15 个是 `sdk_app_ui_tests`（#257 的一次性显式例外，见
   `sdk/test/AGENTS.md`）；`ctest -N` 现列 15 个，全部以 `sdk_` 开头。

以上均为时点计数口径的接续，**判据数值、阈值、`TIMEOUT`、快 / 全量集划分、用例数与全部结论一字不动**；
原行保留不改。逐处落点见 #533 resolution。


## 时点注记（2026-12-15，地图 [#549](https://github.com/wt159/SoundBridge/issues/549) / 裁决 [#554](https://github.com/wt159/SoundBridge/issues/554)）

1. **§5 表落点行号更正**：`open_file_ms` 行写 `sdk/MusicPlayList.cpp:288-290`、`track_switch_ms` 行写 `sdk/MusicPlayList.cpp:431` 是定稿时点指针；实测现行落点为 `:1044-1046` 与 `:1573-1575`。原文与原行一字不动，以本注为准。
2. **观测出口口径**：`metric=` 行的必打点清单（6 指标）、字段集冻结、离线消费者 `scripts/metrics_report.py` 与审计项 `audit_metrics()` 见 `doc/error-and-instrumentation-spec.md` §4。该规格不重裁本规格的 L0–L3 / §3.1 措辞 / §3.2 五步 / §3.5 不设阈值 / O 链裁决；`scripts/metrics_report.py` 只在离线运行、不接 CI（O2 维持「CI 不可见」）。
3. `docs/research/observability-facts.md` 是 2026-11-08 快照，不回填、不加注。
