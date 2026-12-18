# 设计文档索引

> 本文档是 `doc/`、`docs/adr/` 与 `docs/research/` 的入口索引，只做导航与范围说明。
> 构建、运行、打包、测试命令以仓库根目录 `README.md` 与 `AGENTS.md` 为准；实现状态与判据真源以各规格与源码为准，避免与实现脱节。

## 规格与契约（现行真源）

| 主题 | 文档 | 说明 |
|------|------|------|
| UI 契约与判据 | [`app-ui-spec.md`](app-ui-spec.md) | 界面状态、锚点模型、§9.7 UI 自动化与判据清单 |
| 播放状态与播放列表 | [`player-state-contract.md`](player-state-contract.md) | `PlayerViewState`、回调契约、播放列表编辑语义 |
| 流式播放 | [`streaming-playback-spec.md`](streaming-playback-spec.md) | 首播门槛、切歌、重采样与流式判据 |
| 在线音频源 | [`network-audio-source-spec.md`](network-audio-source-spec.md) | URL 直通、HttpSource 与嗅探契约 |
| 直播 / HLS / ICY | [`live-source-spec.md`](live-source-spec.md) | LIVE/EVENT、重连状态机与诊断旁路 |
| 缓冲与切歌 | [`buffering-switching-spec.md`](buffering-switching-spec.md) | 缓冲、切歌与等待窗口约束 |
| 坏输入 | [`bad-input-spec.md`](bad-input-spec.md) | 坏数据降级与 BadInput 判据 |
| 错误码与观测 | [`error-and-instrumentation-spec.md`](error-and-instrumentation-spec.md) · [`observability-contract.md`](observability-contract.md) | 公开/内部错误码、指标与日志契约 |
| 格式支持 | [`format-support.md`](format-support.md) | 扩展名、提取器与覆盖度基线 |
| 测试完整性 | [`test-integrity-spec.md`](test-integrity-spec.md) | 测试纪律、计数口径与防回归规则 |
| 构建与分发 | [`distribution-spec.md`](distribution-spec.md) | 便携包、发布门禁 G1–G4 与许可清单 |
| 测试架构 | [`testing_arch_design.md`](testing_arch_design.md) | 测试体系说明（双轨：doctest + legacy `TestSdkSuite`） |
| 并行环境协议 | [`parallel-implementation-env.md`](parallel-implementation-env.md) | 历史归档（2026-11）；现行构建命令以根 `README.md` / `AGENTS.md` 为准 |

## 架构与背景

- 整体架构与目录地图：根 [`README.md`](../README.md) 与 [`AGENTS.md`](../AGENTS.md)，测试分组见 [`sdk/test/CMakeLists.txt`](../sdk/test/CMakeLists.txt) 与 [`sdk/test/AGENTS.md`](../sdk/test/AGENTS.md)。
- SDK 模块边界与验证要求：见根 `AGENTS.md` 及 [`sdk/audio/AGENTS.md`](../sdk/audio/AGENTS.md)、[`sdk/extractor/AGENTS.md`](../sdk/extractor/AGENTS.md)。
- 参考规范原文：[`m4a/ISO_IEC_14496-12_2015.pdf`](m4a/ISO_IEC_14496-12_2015.pdf)、[`wma(asf)/ASF_Specification.doc`](<wma(asf)/ASF_Specification.doc>)。

## ADR

架构决策记录位于 [`docs/adr/`](../docs/adr/)（0001–0024）：覆盖状态三态（0004）、错误码（0001）、播放列表编辑（0018）、随机语义（0022）、版本与分发形态（0023 / 0024）、UI 自动化与注入缝（0012 / 0015 / 0016 / 0017）、软件音量（0013）等。重点：[ADR 0004](../docs/adr/0004-player-state-three-values.md)（状态三值）、[ADR 0012](../docs/adr/0012-app-ui-contract.md)（app UI 契约）、[ADR 0015](../docs/adr/0015-popup-base-and-list-mask-removal.md)（Popup 基类与列表遮罩）、[ADR 0016](../docs/adr/0016-app-ui-test-injection-seams.md)（UI 测试注入缝）、[ADR 0017](../docs/adr/0017-app-ui-test-host-and-target-budget.md)（UI 测试宿主与目标预算）。新决策请先读 [`docs/agents/domain.md`](../docs/agents/domain.md)。

## 历史文档（原文保留，不代表现状）

- [`流式方案介绍.md`](流式方案介绍.md)（2026-11-05 历史文档，现行见 `streaming-playback-spec.md`）
- [`SoundBridge_Complete_Analysis.md`](SoundBridge_Complete_Analysis.md)（2026-11 历史分析报告）
- [`开发方向建议.md`](开发方向建议.md)（2026-11 历史方向建议）
- [`test_coverage_design.md`](test_coverage_design.md)（2026-04 历史覆盖率方案；门禁真源 `scripts/coverage/run_linux.sh` 与 `sdk/test/CMakeLists.txt`）
- [`test_implementation_plan.md`](test_implementation_plan.md)（2026-04 历史测试计划）
- [`2026-04-02-sdl-push-mode-refactor-plan.md`](2026-04-02-sdl-push-mode-refactor-plan.md)（2026-04 历史实施计划；SDL push 模式已落地）

## 类图

[`class-uml.drawio`](class-uml.drawio) / [`class-uml.png`](class-uml.png) 为 2023 年历史类图（反映当时架构，不代表现状）；现行模块边界以 `sdk/` 源码、`doc/player-state-contract.md` 与 `AGENTS.md` 为准。

## 研究快照

`docs/research/` 保存各次调研的时点快照（原文不回填），用于追溯决策依据；不作为现行规格。索引见目录内 26 个文件，例如：

- UI 自动化与 CI：[`app-ui-test-feasibility.md`](../docs/research/app-ui-test-feasibility.md)、[`app-ui-test-ci-capability.md`](../docs/research/app-ui-test-ci-capability.md)
- 设备注入与可观测性：[`audio-device-injection-facts.md`](../docs/research/audio-device-injection-facts.md)、[`device-double-evidence.md`](../docs/research/device-double-evidence.md)、[`observability-facts.md`](../docs/research/observability-facts.md)
- 契约与基线：[`public-api-contract-facts.md`](../docs/research/public-api-contract-facts.md)、[`coverage-baseline-facts.md`](../docs/research/coverage-baseline-facts.md)、[`random-semantics-facts.md`](../docs/research/random-semantics-facts.md)、[`volume-gain-insertion.md`](../docs/research/volume-gain-insertion.md)
- 网络源与数据源：[`network-audio-sources-survey.md`](../docs/research/network-audio-sources-survey.md)、[`network-datasource-facts.md`](../docs/research/network-datasource-facts.md)、[`datasource-reopen-facts.md`](../docs/research/datasource-reopen-facts.md)
- 历史决策与迁移评估：[`testsdksuite-migration-eval.md`](../docs/research/testsdksuite-migration-eval.md)、[`asan-core-channel.md`](../docs/research/asan-core-channel.md)
