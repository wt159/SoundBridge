cmake_minimum_required(VERSION 3.5)

project(SoundBridge_PROJECT)

include(${CMAKE_CURRENT_LIST_DIR}/cmake/utils.cmake)
include(CTest)

# 编译器警告守卫（地图 #561 / #565 / #577 / #580）：首方目标（sdk / app 及测试）把 -Wall -Wextra
# 警告视为错误。2026-12-17 #580 定向推翻 #565 D4 的「不扩 -Wextra」一句（其余保留），
# 存量 11 条已清；口径见 doc/test-integrity-spec.md §7.4 的 #580 注记。
# 刻意放在根工程而不是 toolchain / cmake/utils.cmake：toolchain 也被 sdk/3rdparty 复用
# （会先撞第三方 228 行告警；Windows toolchain 在 3rdparty 缓存 key 内，改动会失效重走
# 约 24 分钟冷构建），utils.cmake 被 sdk/3rdparty/CMakeLists.txt include。
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Werror -Wextra)
endif()

# 版本真源派生（doc/distribution-spec.md §2.2 / ADR 0023）：读根目录 VERSION，
# 生成 <build>/generated/sb_version.h 与（Windows）version.rc。生成物不入库。
include(${CMAKE_CURRENT_LIST_DIR}/cmake/version.cmake)

option(ENABLE_COVERAGE "Enable code coverage reporting (Linux only)" OFF)

if(ENABLE_COVERAGE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(STATUS "Coverage enabled (${CMAKE_SYSTEM_NAME})")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} --coverage -fprofile-arcs -ftest-coverage")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} --coverage -fprofile-arcs -ftest-coverage")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} --coverage")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} --coverage")
    set(COVERAGE_ENABLED TRUE)
endif()

# AddressSanitizer 取证通道（票 #298）：默认关，生产构建与 CI 零影响。
# 只做插桩与链接，不改任何目标定义；用法见 docs/research/asan-core-channel.md。
option(ENABLE_ASAN "Enable AddressSanitizer instrumentation (GCC/Clang, out-of-CI only)" OFF)

if(ENABLE_ASAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "ENABLE_ASAN requires GCC or Clang (current: ${CMAKE_CXX_COMPILER_ID})")
    endif()
    message(STATUS "AddressSanitizer enabled (${CMAKE_CXX_COMPILER_ID})")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsanitize=address -fno-omit-frame-pointer")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=address -fno-omit-frame-pointer")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fsanitize=address")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -fsanitize=address")
endif()

set(ROOT_DIR ${CMAKE_CURRENT_LIST_DIR})
message(STATUS "CMAKE_TOOLCHAIN_FILE: ${CMAKE_TOOLCHAIN_FILE}")
set(SDK_DIR ${CMAKE_CURRENT_LIST_DIR}/sdk)
set(3RDPARTY_DIST_DIR ${SDK_DIR}/3rdparty/dist/${CMAKE_TARGET_3RDPARTY_NAME})

if(IS_DIRECTORY ${3RDPARTY_DIST_DIR})
    message(STATUS "${3RDPARTY_DIST_DIR} exist")
else()
    message(FATAL_ERROR "${3RDPARTY_DIST_DIR} not exist, please build 3rdparty")
endif()

add_subdirectory(${SDK_DIR})

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/app)

if(WIN32)
    set(SOUNDBRIDGE_QT_TEST_BIN_DIR
        "${QT_TOOLS_BIN_PATH}"
        CACHE PATH "Qt bin directory used when running Windows SDK tests"
    )

    set(SOUNDBRIDGE_STAGE_DIR
        "${CMAKE_CURRENT_LIST_DIR}/package/SoundBridge_portable"
        CACHE PATH "Portable package output directory"
    )
    # 校验脚本是 PowerShell（Windows 侧唯一跨版本可用的脚本宿主）。
    find_program(SOUNDBRIDGE_POWERSHELL NAMES powershell pwsh)
    if(NOT SOUNDBRIDGE_POWERSHELL)
        message(FATAL_ERROR "powershell not found; package_portable requires it for verification")
    endif()

    # 打包要从 Qt 安装根取 DLL 与插件。QT_MINGW_PATH 由工具链按 QT_ROOT_PATH 拼出，
    # 指错时不会在这里报错——会在拷贝阶段变成一堆「找不到 qwindows.dll」。
    if(NOT IS_DIRECTORY "${QT_MINGW_PATH}/bin" OR NOT IS_DIRECTORY "${QT_MINGW_PATH}/plugins")
        message(FATAL_ERROR
            "package_portable 需要 Qt 的 bin 与 plugins 目录，当前 QT_MINGW_PATH='${QT_MINGW_PATH}'。"
            "通常是把 QT_ROOT_PATH 指到了 Qt 根目录（应指到版本目录的上层，例如 D:/Qt）")
    endif()

    # 打包与校验不可分离（§8.4）：verify_package.ps1 是最后一条 COMMAND，
    # 它失败则目标失败，因此任何人打出来的包都已被 A1–A10 检查过。
    add_custom_target(package_portable
        COMMAND ${CMAKE_COMMAND}
            "-DAPP_EXE=$<TARGET_FILE:SoundBridge>"
            "-DPACKAGE_DIR=${SOUNDBRIDGE_STAGE_DIR}"
            "-DWHITELIST_FILE=${CMAKE_CURRENT_LIST_DIR}/cmake/package_whitelist.txt"
            "-DTHIRD_PARTY_DLL_DIR=${3RDPARTY_DIST_DIR}/bin"
            "-DQT_BIN_DIR=${QT_MINGW_PATH}/bin"
            "-DQT_PLUGIN_DIR=${QT_MINGW_PATH}/plugins"
            "-DMINGW_BIN_DIR=${QT_TOOLS_BIN_PATH}"
            "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
            "-DROOT_DIR=${CMAKE_CURRENT_LIST_DIR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/package_portable.cmake"
        COMMAND "${SOUNDBRIDGE_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_LIST_DIR}/scripts/verify_package.ps1"
            -Stage "${SOUNDBRIDGE_STAGE_DIR}"
            -AppExe "$<TARGET_FILE:SoundBridge>"
            -Whitelist "${CMAKE_CURRENT_LIST_DIR}/cmake/package_whitelist.txt"
            -VersionFile "${CMAKE_CURRENT_LIST_DIR}/VERSION"
            -BuildType "${CMAKE_BUILD_TYPE}"
            $<$<STREQUAL:${CMAKE_BUILD_TYPE},Release>:-ExpectRelease>
        DEPENDS SoundBridge
        COMMENT "Create and verify portable Windows package"
        VERBATIM
    )
endif()

if(UNIX AND NOT APPLE)
    set(SOUNDBRIDGE_STAGE_DIR
        "${CMAKE_CURRENT_LIST_DIR}/package/SoundBridge_portable"
        CACHE PATH "Portable package output directory"
    )

    add_custom_target(package_portable
        COMMAND ${CMAKE_COMMAND}
            "-DAPP_EXE=$<TARGET_FILE:SoundBridge>"
            "-DPACKAGE_DIR=${SOUNDBRIDGE_STAGE_DIR}"
            "-DTHIRD_PARTY_LIB_DIR=${3RDPARTY_DIST_DIR}/lib"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/package_portable_linux.cmake"
        DEPENDS SoundBridge
        COMMENT "Create portable Linux package"
    )
endif()
