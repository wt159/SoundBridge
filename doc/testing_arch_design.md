# SoundBridge SDK 测试框架设计文档

## 1. 概述

### 1.1 测试框架现状

| 框架 | 用途 | 状态 |
|------|------|------|
| **Doctest** | 单元测试主力（新用例默认） | ✅ 现行主入口 |
| **TestSdkSuite** | 遗留自定义测试（7 个 ctest 目标） | ✅ 双轨之一（#568 裁维持：不迁移、不删除） |

### 1.2 测试目标

1. **双轨测试体系**：新用例默认写 doctest；legacy `TestSdkSuite` 按 #568 裁决维持（不迁移、不删除）
2. **提升测试覆盖率**：2026-04 首测为 33.17%（现值见 CI），通过 Linux-only 覆盖率门禁持续改善
3. **支持代码覆盖率**：集成 lcov/genhtml
4. **简化维护**：新用例统一 doctest 断言风格；legacy 分组保留向后兼容

---

## 2. 测试架构

### 2.1 整体架构

```
                        ┌──────────────────────┐
                        │   CMake + CTest      │
                        └──────────────────────┘
                                       │
                    ┌───────────────────┼───────────────────┐
                    ▼                   ▼                   ▼
             ┌───────────┐       ┌───────────┐       ┌───────────┐
              │  Build    │       │   Test    │       │ Coverage │
              │ (cmake)   │──────▶│ (ctest)   │──────▶│ lcov/genhtml │
             └───────────┘       └───────────┘       └───────────┘
                                          │
                          ┌────────────────┴────────────────┐
                          ▼                                 ▼
                   ┌───────────────┐               ┌─────────────────┐
                   │ UnitTests     │               │ TestSdkSuite    │
                   │ doctest(新用例)│               │ 双轨之一(#568)  │
                   │ 新用例主入口    │               │ 向后兼容        │
                   └───────────────┘               └─────────────────┘
                          │
              ┌───────────┼───────────┬─────────────┐
              ▼           ▼           ▼             ▼
          Cosmos      Utils      Audio          Player
```

### 2.2 目录结构

```
sdk/test/
├── CMakeLists.txt                 # 测试入口配置 (双轨)
├── TestSdkSuite.cpp              # 遗留入口 (双轨之一,保留兼容)
├── UnitTestsMain.cpp             # doctest main + LogWrapper 初始化
├── unit/
│   ├── test_cosmos.cpp              # Cosmos 组件测试
│   ├── test_utils.cpp                # Utils 组件测试
│   ├── test_audio.cpp                # AudioResample 模块测试
│   ├── test_audio_device.cpp         # AudioDevice 模块测试
│   ├── test_audio_common.cpp         # AudioCommon 迁移测试
│   ├── test_extractor.cpp            # Extractor 模块测试
│   ├── test_extractor_isolated.cpp   # Extractor 隔离测试
│   ├── test_decode.cpp               # AudioDecode 模块测试
│   ├── test_playlist.cpp             # MusicPlayList 测试
│   ├── test_player.cpp               # Player API 测试
│   └── test_media_coverage.cpp       # 媒体覆盖率测试
├── fixtures/
│   ├── RealMediaFixture.hpp          # 真实媒体测试固件
│   └── TestProcess.hpp               # 进程号 / 建目录：并行测试的路径隔离
├── mocks/
│   └── PlayerMocks.hpp               # Player API Mock (新增)
└── thirdparty/
    └── doctest/doctest.h             # Doctest header
```

---

## 3. 运行测试

### 3.1 构建测试

```bash
# 配置
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/toolchain.linux_x86_64_gcc.cmake

# 构建 UnitTests
cmake --build build --target UnitTests
```

### 3.2 运行测试

```bash
# 运行所有 SDK 测试 (15 个 sdk_* 目标，含 sdk_app_ui_tests)
ctest --test-dir build -R sdk_ --output-on-failure

# 快集单元测试 (sdk_unit_tests 经 -tse= 排除坏输入四段 / StreamingBudget / 交互套件，不是全量)
ctest --test-dir build -R sdk_unit_tests --output-on-failure

# 运行覆盖率报告
cmake --build build --target coverage
```

---

## 4. 模块覆盖率

### 4.1 当前覆盖率（2026-04 快照，现值见 CI）

| 模块 | 实际覆盖率 |
|------|-----------|
| Audio Decode | 40.63% |
| Audio Resample | 44.70% |
| Audio Device | 43.56% |
| Extractor Core | 46.05% |
| Extractors | 27.25% |
| SDK Core | 31.98% |
| Utils | 45.95% |
| Log | 55.63% |
| **整体 SDK** | **33.17%** |

### 4.2 覆盖率目标（2026-04 快照，现值见 CI）

| 模块 | 当前覆盖率 | 备注 |
|------|-----------|------|
| cosmos | 91.89% | 当前覆盖率 |
| log | ~55% | 当前覆盖率 |
| utils | 45.95% | 当前覆盖率 |
| audio/resample | 44.70% | 当前覆盖率 |
| audio/decode | 40.63% | 当前覆盖率 |
| audio/device | 43.56% | 当前覆盖率 |
| extractor | 27.25% | 当前覆盖率 |
| **整体 SDK** | **33.17%** | 2026-04 快照；门禁现值见脚本 |

### 4.3 生成覆盖率报告

```bash
# 重新配置并编译（Linux only，启用 coverage 目标）
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/toolchain.linux_x86_64_gcc.cmake \
  -DENABLE_COVERAGE=ON -G "Unix Makefiles"

# 构建并运行 coverage 目标
cmake --build build --target coverage

# HTML 报告：build/coverage/html/index.html
# Summary：build/coverage/summary.txt
```

### 4.4 已知限制

- **覆盖率采样限制**：SDL 等第三方库未直接纳入 coverage 目标，AudioDevice 的 `audioCallback` 仍可能出现采样盲区
- **覆盖率较低原因**：当前测试主要覆盖核心路径，边界条件和异常路径覆盖不足

### 4.5 判据写法与覆盖率的权威口径（指针）

- **判据写法**（同源 A-T1–A-T4 / 跳过 / 零断言 / 变异取证）以 [`test-integrity-spec.md`](test-integrity-spec.md) 为准，本文件不重复条款。
- **覆盖率门禁**的唯一真源是 `scripts/coverage/run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:327`（两处必须同时改）；本文件 §4.1 表内数字是 2026-04 时点快照，不作基线。

---

## 5. 测试用例统计

| 测试套件 | 用例数 | 说明 |
|----------|--------|------|
| Cosmos::Optional | 12 | 空状态、构造、拷贝、移动、赋值、比较 |
| Cosmos::Lazy | 2 | 延迟初始化、引用返回 |
| Cosmos::ScopeGuard | 2 | 创建、Dismiss |
| Cosmos::Range | 6 | 步长、大小、索引访问 |
| Cosmos::Timer | 7 | 构造、elapsed、timestamp、Date |
| Cosmos::type_name | 5 | 类型名模板 |
| AudioRingBuffer | 9 | 读写、环绕、reset、容量 |
| ByteUtils | 8 | 字节序、U16/U32/U64、FourCC |
| AudioResample | 6 | 构造、init、resample |
| AudioCommon | 4 | 格式映射、字节计算 |
| AudioDevice | 22 | open/close、start/stop、callback |
| DataSource/Extractor | ~50 | 接口测试、工厂模式、真实媒体 |
| AudioDecode | ~30 | 管线、解码、FLAC、Vorbis |
| AudioStreamDecoder | ~20 | 流解码、seek、position、边界条件 |
| Chunked Decode | 3 | AAC/MP3/M4A 分块解码一致性 |
| MusicPlayList | ~27 | 播放列表操作 |
| Player API | ~15 | MusicPlayer、Public Player |
| MediaCoverage | 2 | 全格式解码覆盖度与时长基线（见 `doc/format-support.md`） |
| **总计** | **~280** | 双轨（新用例 doctest） |

### 5.1 本次新增测试

- **AudioStreamDecoder 边界测试**：
  - seek while decoding / in IDLE state / in ERROR state
  - position while decoding / before start
  - zero bytesPerMs 边界条件
  
- **Chunked Decode 一致性测试**：
  - AAC 分块解码与全文件解码一致性
  - MP3 分块解码与全文件解码一致性  
  - M4A 分块解码与全文件解码一致性

---

## 6. RealMediaFixture 使用规范

### 6.1 目的
统一管理测试用真实媒体文件路径，避免硬编码路径导致跨平台/跨环境测试失败。

### 6.2 使用方法

```cpp
#include "fixtures/RealMediaFixture.hpp"

// 获取完整媒体路径
RealMediaFixture fixture;
std::string mediaPath = fixture.mediaPath("music.wav");  // 完整路径
std::string mediaDir = fixture.mediaDir();              // 媒体目录

// 检查文件是否存在
if (fixture.exists("music.wav")) {
    // 执行测试
}

// 配合 Extractor 测试
std::shared_ptr<FileSource> source;
std::unique_ptr<ExtractorHelper> extractor = fixture.create("music.wav", ".wav", source);
```

### 6.3 规则
- **禁止**硬编码路径（如 `"../../music"` 或绝对路径）
- **必须**使用 `RealMediaFixture` 获取所有媒体文件路径
- `TestSdkSuite.cpp` 中的测试也已修复为使用 `RealMediaFixture`

---

## 7. 迁移进度

### 7.1 已完成

- [x] Phase 1: CMake 配置统一
- [x] Phase 2: Legacy 测试按 #568 裁维持双轨（不迁移、不删除）
- [x] PlayerMocks.hpp 创建
- [x] test_player.cpp (Player API 测试)
- [x] test_media_coverage.cpp (媒体覆盖率测试)
- [x] test_audio_common.cpp (AudioCommon 测试)
- [x] test_extractor_isolated.cpp (Extractor 隔离测试)
- [x] 修复 TestSdkSuite player 测试使用 RealMediaFixture
- [x] 新增 AudioStreamDecoder 边界测试
- [x] 新增 Chunked Decode 一致性测试

### 7.2 下一步

1. **覆盖率提升**：通过持续测试改进，保持并逐步提升 Linux-only 33% 门禁（阈值见 `scripts/coverage/run_linux.sh`）之上
2. **边界测试**：完善 Extractor 边界情况
3. **异常路径覆盖**：增加异常输入、错误恢复测试
