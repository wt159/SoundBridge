cmake_minimum_required(VERSION 3.5)

project(sdk_tests)

find_package(Threads REQUIRED)

# ============================================================
# Doctest Integration (Header-only, local copy)
# ============================================================
set(DOCTEST_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/doctest/doctest.h")
if(NOT EXISTS "${DOCTEST_HEADER}")
    message(FATAL_ERROR "doctest.h not found at ${DOCTEST_HEADER}")
endif()
message(STATUS "Using local doctest: ${DOCTEST_HEADER}")

# ============================================================
# Link Directories
# ============================================================
link_directories(${3RDPARTY_DIST_DIR}/lib)
link_directories(${3RDPARTY_DIST_DIR}/bin)

# ============================================================
# Shared Test Library Configuration
# ============================================================
set(SDK_TEST_COMMON_LIBS
    sdk
    LogWrapper
    Extractor
    AudioResample
    AudioDecode
    utils
)

set(SDK_TEST_COMMON_INCLUDES
    ${SDK_ROOT_DIR}
    ${SDK_ROOT_DIR}/extractor
    ${SDK_ROOT_DIR}/utils
    ${SDK_ROOT_DIR}/audio/common
    ${SDK_ROOT_DIR}/audio/resample
    ${SDK_ROOT_DIR}/audio/decode
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks
)

# ============================================================
# Legacy TestSdkSuite (deprecated - for backward compatibility)
# ============================================================
set(SDK_TEST_SOURCES
    TestSdkSuite.cpp
    fixtures/TestProcess.cpp
)

add_executable(TestSdkSuite ${SDK_TEST_SOURCES})

target_link_libraries(TestSdkSuite
    PRIVATE
    ${SDK_TEST_COMMON_LIBS}
)

target_include_directories(TestSdkSuite
    PRIVATE
    ${SDK_TEST_COMMON_INCLUDES}
)

set(SDK_TEST_PATH "${3RDPARTY_DIST_DIR}/bin;$ENV{PATH}")

if(WIN32 AND DEFINED SOUNDBRIDGE_QT_TEST_BIN_DIR AND NOT "${SOUNDBRIDGE_QT_TEST_BIN_DIR}" STREQUAL "")
    set(SDK_TEST_PATH "${3RDPARTY_DIST_DIR}/bin;${SOUNDBRIDGE_QT_TEST_BIN_DIR};$ENV{PATH}")
endif()

if(UNIX)
    set(SDK_TEST_LD_PATH "${3RDPARTY_DIST_DIR}/lib")
endif()

# 2026-11-15（#169）：下面 7 个 TestSdkSuite 老目标此前未显式设 TIMEOUT，依赖 CTest
# 默认 1500 s；此处显式化为同一数值，零行为变更、不放宽，便于逐目标审计。
# 2026-12-16（#567）：7 个 legacy 目标 TIMEOUT 1500 → 60。CI run 49438634485 实测最慢
# sdk_media_smoke 3.85 s、sdk_player_tests 2.13 s（1500 s 约 390× / 704× 余量，等于无挂死保护）；
# 60 s ≈ 15.6× 余量，与 badinput 档一致。
add_test(
    NAME sdk_core_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" $<TARGET_FILE:TestSdkSuite> core
)
set_tests_properties(sdk_core_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

add_test(
    NAME sdk_resample_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" $<TARGET_FILE:TestSdkSuite> resample
)
set_tests_properties(sdk_resample_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

add_test(
    NAME sdk_decode_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" $<TARGET_FILE:TestSdkSuite> decode
)
set_tests_properties(sdk_decode_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

add_test(
    NAME sdk_player_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" $<TARGET_FILE:TestSdkSuite> player
)
set_tests_properties(sdk_player_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

# #367：原来的 sdk_all_tests 跑的是 core + resample + decode + extractor + player 的
# 并集，与上面五个目标逐条重复——运行时 121 条 [PASS] 里有 120 条完全相同，零新增覆盖。
# 改为 extractor_iso：该分组一直存在于 run_group 里却从未注册，test_extractor_isolated()
# 在 CI 从未执行。目标数仍是 15（ADR 0017 的钉数不变）。
add_test(
    NAME sdk_extractor_iso_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" $<TARGET_FILE:TestSdkSuite> extractor_iso
)
set_tests_properties(sdk_extractor_iso_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

set(SB_MEDIA_DIR "${SDK_ROOT_DIR}/../music")
add_test(
    NAME sdk_media_smoke
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" "SB_MEDIA_DIR=${SB_MEDIA_DIR}" $<TARGET_FILE:TestSdkSuite> media
)
set_tests_properties(sdk_media_smoke PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

add_test(
    NAME sdk_extractor_spec_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" "SB_MEDIA_DIR=${SB_MEDIA_DIR}" $<TARGET_FILE:TestSdkSuite> extractor
)
set_tests_properties(sdk_extractor_spec_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    TIMEOUT 60)

# ============================================================
# New Unit Tests (Doctest-based)
# ============================================================
set(UNIT_TEST_SOURCES
    unit/UnitTestsMain.cpp
    fixtures/TestProcess.cpp
    unit/test_cosmos.cpp
    unit/test_utils.cpp
    unit/test_audio.cpp
    unit/test_audio_device.cpp
    unit/test_audio_device_lifecycle.cpp
    unit/test_audio_common.cpp
    unit/test_extractor.cpp
    unit/test_extractor_isolated.cpp
    unit/test_file_search.cpp
    unit/test_decode.cpp
    unit/test_stream_decoder.cpp
    unit/test_stream_decoder_contract.cpp
    unit/test_playback_position.cpp
    unit/test_playback_lifecycle.cpp
    unit/test_playlist.cpp
    unit/test_playlist_advance.cpp
    unit/test_random_bag.cpp
    unit/test_scan_thread.cpp
    unit/test_switch_pending.cpp
    unit/test_switch_session.cpp
    unit/test_mock_publish_order.cpp
    unit/test_player.cpp
    unit/test_player_teardown.cpp
    unit/test_lyrics.cpp
    unit/test_player_integration.cpp
    unit/test_error.cpp
    unit/test_resample_formats.cpp
    unit/test_media_coverage.cpp
    unit/test_packet_factory.cpp
    unit/test_packet_supply.cpp
    unit/test_bad_input.cpp
    unit/test_avformat_init_probe.cpp
    unit/test_streaming_budget.cpp
    unit/test_http_source.cpp
    unit/test_live_source.cpp
    unit/test_log_housekeeping.cpp
)

add_executable(UnitTests ${UNIT_TEST_SOURCES})

target_link_libraries(UnitTests
    PRIVATE
    ${SDK_TEST_COMMON_LIBS}
    AudioDevice
    Threads::Threads
)

if(WIN32)
    target_link_libraries(UnitTests PRIVATE ws2_32)
endif()

target_include_directories(UnitTests
    PRIVATE
    ${SDK_TEST_COMMON_INCLUDES}
    ${SDK_ROOT_DIR}/audio/device
    ${CMAKE_CURRENT_SOURCE_DIR}/unit
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty
)

# 套件分组：单个 ctest 目标的墙钟时间必须给 TIMEOUT 留出真实余量，否则「挂死检测」
# 会退化成「正常跑完也超时」。2026-11-06 实测（Windows / mingw，全量 184 s）：
#   StreamingBudget                 59 s / 24 例
#   其余全部套件合计                30 s / 413 例（其中 MusicPlayer Interactive Paths 2 s）
# 坏输入 55 例曾占 94 s，2026-11-07 按实测耗时（`UnitTests -d`）切成四段。
# 2026-11-29 复测（`ctest -R sdk_ -j4` 连跑 5 次）四段各自的 -j4 最坏值：
#   duration 17.14 s / frames 28.65 s / tags 25.38 s / rejection 28.88 s
# 2026-11-07 的「单段约 24 / 27 / 15 / 28 s」与「关键路径钉在 95 s」的旧记载作废。
# 分组只影响 ctest 的调度与超时口径，`ctest -R sdk_` 仍把全部套件跑完，
# `coverage` target 的覆盖面不变。
# 目标数口径（ADR 0017，地图 #248）：14 → 15 一次性显式例外，第 15 个目标
# `sdk_app_ui_tests`（app 层 UI 自动化，TIMEOUT 120）注册在 app/CMakeLists.txt
# （app_core 之后），不在本文件；此后任何新增目标仍需另开例外，不自动延展。
# 2026-12-16（#567）：下面 7 个 UnitTests ctest 目标补 SB_MEDIA_DIR 注入（与上面 2 个
# legacy 目标同形态），使真实容器素材解析不依赖 __FILE__ 绝对路径兜底、任意 CWD /
# 构建目录可预测；sdk_app_ui_tests 不涉及真实媒体路径，不改。
set(SB_TEST_BAD_INPUT_SUITES
    "BadInput Rejection"
    "BadInput Frames"
    "BadInput Duration"
    "BadInput Tags")
# doctest 的 -ts/-tse 用逗号分隔过滤器，CMake 列表用分号，这里显式转一次。
string(REPLACE ";" "," SB_TEST_BAD_INPUT_FILTER "${SB_TEST_BAD_INPUT_SUITES}")
set(SB_TEST_STREAMING_SUITES "StreamingBudget")
set(SB_TEST_INTERACTION_SUITES
    "MusicPlayer Interactive Paths,PublicPlayer Interactive Paths")

add_test(
    NAME sdk_unit_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" "SB_MEDIA_DIR=${SB_MEDIA_DIR}" $<TARGET_FILE:UnitTests>
            "-tse=${SB_TEST_BAD_INPUT_FILTER},${SB_TEST_STREAMING_SUITES},${SB_TEST_INTERACTION_SUITES}"
)
set_tests_properties(sdk_unit_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    # 快集实测：本地 77–81 s（2026-11-29 复测 81.0 s），180 s 约 2.2–2.3 倍余量。
    TIMEOUT 180)

# 四段坏输入各注册一个 ctest 目标，好让 ctest -j 把它们摊到不同核上。
# TIMEOUT 按 5 次 -j4 实测的最坏值 28.88 s × 2 = 57.76 取整为 60 s（#369）。
# #367 时 rejection 段曾有一次 >120 s 超时（相邻两轮 27.75 s 与 >120 s，4.3 倍波动），
# 本次 5 轮复测未复现、来源未查明，登记为观察项；按票面要求不靠调大 TIMEOUT 掩盖，
# 反而把 120 收到 60，让异常更快暴露，也避免挂死检测退化成两分钟后才失败。
foreach(_badinput_suite IN LISTS SB_TEST_BAD_INPUT_SUITES)
    string(TOLOWER "${_badinput_suite}" _badinput_slug)
    string(REPLACE " " "_" _badinput_slug "${_badinput_slug}")
    add_test(
        NAME sdk_${_badinput_slug}_tests
        COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" "SB_MEDIA_DIR=${SB_MEDIA_DIR}" $<TARGET_FILE:UnitTests>
                "-ts=${_badinput_suite}")
    set_tests_properties(sdk_${_badinput_slug}_tests PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
        TIMEOUT 60)
endforeach()

add_test(
    NAME sdk_streaming_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" "SB_MEDIA_DIR=${SB_MEDIA_DIR}" $<TARGET_FILE:UnitTests>
            "-ts=${SB_TEST_STREAMING_SUITES}"
)
set_tests_properties(sdk_streaming_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    # 2026-12 复核：CI 16.67 s（原「实测 59 s」为旧时点数据），180 s 余量充足。
    TIMEOUT 180)

add_test(
    NAME sdk_interaction_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${SDK_TEST_PATH}" "SB_MEDIA_DIR=${SB_MEDIA_DIR}" $<TARGET_FILE:UnitTests>
            "-ts=${SB_TEST_INTERACTION_SUITES}"
)
set_tests_properties(sdk_interaction_tests PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    ENVIRONMENT "LD_LIBRARY_PATH=${SDK_TEST_LD_PATH}"
    # 真实音频设备 + 真实文件，单独一组：设备打不开或播放卡住都不连累快集。
    # 2026-12 复核：CI 35 例 / 20.02 s，180 s 余量充足（含播放位置推进对真实时间的等待；原「14 例 / 11.8 s」为 2026-11-07 旧时点数据）。
    TIMEOUT 180)

# ============================================================
# LiveSmoke（票 #159 / live-source-spec.md §10.2 D23）：P3 直播源手工冒烟。
# 独立可执行，**不注册 add_test**（D23：本地 LIVE/ICY 正路径不进 CI 门禁，
# 不新增 ctest 目标与耗时 gate）；由人在本机运行，判据 = 事件计数 + 回调
# 序列 + stop() 有限时间返回。素材全本地 mock，公网零依赖。
# ============================================================
add_executable(LiveSmoke
    LiveSmoke.cpp
)

target_link_libraries(LiveSmoke
    PRIVATE
    # 顺序敏感：LiveSmoke.cpp 不直接引用 AudioResample，静态库单遍扫描下
    # AudioResample.a 必须排在 AudioDecode.a 之后（AudioStreamDecoder 的
    # createResampler/resample 符号由它满足）。
    sdk
    LogWrapper
    Extractor
    AudioDecode
    AudioResample
    utils
    Threads::Threads
)

if(WIN32)
    target_link_libraries(LiveSmoke PRIVATE ws2_32)
endif()

target_include_directories(LiveSmoke
    PRIVATE
    ${SDK_TEST_COMMON_INCLUDES}
)


# ============================================================
# Coverage Report Targets (Linux only, gated by root CMakeLists.txt)
# ============================================================
if(COVERAGE_ENABLED)
    add_custom_target(coverage
        COMMAND ${CMAKE_COMMAND} -E env "SB_BUILD_DIR=${CMAKE_BINARY_DIR}" "SB_COVERAGE_MIN_PERCENT=33" "${SDK_ROOT_DIR}/../scripts/coverage/run_linux.sh"
        DEPENDS TestSdkSuite UnitTests
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Generate SDK coverage report"
    )

    add_custom_target(coverage_clean
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/coverage
        COMMAND find ${CMAKE_BINARY_DIR} -name "*.gcda" -delete
        COMMAND find ${CMAKE_BINARY_DIR} -name "*.gcno" -delete
        COMMAND find ${CMAKE_BINARY_DIR} -name "*.info" -delete
        COMMENT "Clean coverage files"
    )
endif()
