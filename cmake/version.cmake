# 版本真源派生（doc/distribution-spec.md §2.2，ADR 0023）。
#
# 真源是仓库根的纯文本 `VERSION`（单行、无前导 v、LF 结尾）。本模块是**唯一**读取
# 它的地方：解析一次，派生出两个生成物（都落构建目录，不入库）：
#   <build>/generated/sb_version.h  → C++ 与 windres 共用
#   <build>/generated/version.rc    → 仅 Windows 生成，由 windres 编进 exe 的 .rsrc
# 除本文件与生成物外，任何位置出现第二份版本字面量都算失败（PKG-A10）。
#
# 不用 project(... VERSION) 的理由见 ADR 0023：app/CMakeLists.txt 又调用了一次
# project(SoundBridge)，子目录内 PROJECT_VERSION 会被那次调用重置。

get_filename_component(_SB_ROOT_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(SB_VERSION_FILE "${_SB_ROOT_DIR}/VERSION")

if(NOT EXISTS "${SB_VERSION_FILE}")
    message(FATAL_ERROR "VERSION 真源缺失：${SB_VERSION_FILE}")
endif()

file(STRINGS "${SB_VERSION_FILE}" _SB_VERSION_LINES)
list(LENGTH _SB_VERSION_LINES _SB_VERSION_LINE_COUNT)
if(NOT _SB_VERSION_LINE_COUNT EQUAL 1)
    message(FATAL_ERROR "VERSION 必须是单行文件，实际 ${_SB_VERSION_LINE_COUNT} 行")
endif()

string(REGEX REPLACE "\r$" "" _SB_VERSION_RAW "${_SB_VERSION_LINES}")
string(STRIP "${_SB_VERSION_RAW}" SB_VERSION)

# SemVer 2.0.0；预发布只允许 -rc.N（不引 +build：不参与排序、还会污染文件名字符集）。
if(NOT SB_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)(-rc\\.[0-9]+)?$")
    message(FATAL_ERROR
        "VERSION 必须是 MAJOR.MINOR.PATCH 或 MAJOR.MINOR.PATCH-rc.N，实际 '${SB_VERSION}'")
endif()

set(SB_VER_MAJOR "${CMAKE_MATCH_1}")
set(SB_VER_MINOR "${CMAKE_MATCH_2}")
set(SB_VER_PATCH "${CMAKE_MATCH_3}")
# 第四段只服务 VERSIONINFO 的数值字段（FILEVERSION 必须是四段整数），tweak 恒 0：
# 预发布信息只出现在字符串字段里。
set(SB_VER_TWEAK "0")

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SB_VER_RC_FILEFLAGS "0x1L")  # VS_FF_DEBUG
else()
    set(SB_VER_RC_FILEFLAGS "0x0L")
endif()

set(SB_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${SB_GENERATED_DIR}")

configure_file("${CMAKE_CURRENT_LIST_DIR}/sb_version.h.in"
               "${SB_GENERATED_DIR}/sb_version.h" @ONLY)

if(WIN32)
    configure_file("${CMAKE_CURRENT_LIST_DIR}/../app/version.rc.in"
                   "${SB_GENERATED_DIR}/version.rc" @ONLY)
    set(SB_VERSION_RC "${SB_GENERATED_DIR}/version.rc")
endif()

message(STATUS "SoundBridge version: ${SB_VERSION} "
               "(${SB_VER_MAJOR}.${SB_VER_MINOR}.${SB_VER_PATCH}.${SB_VER_TWEAK})")
