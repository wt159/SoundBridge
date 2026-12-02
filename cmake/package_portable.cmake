# 便携包生成（doc/distribution-spec.md §3.1 / §3.5 / §3.6）
#
# 本脚本只做「按数据表拷贝」，决策全在 cmake/package_whitelist.txt 里：
#   - 不调 windeployqt（它的默认集含 32.25 MB 可证无用项，且会改写 Qt5Core.dll 的
#     二进制前缀；旧版本把它指向 build/app，直接把包做成不可运行）
#   - 不做 `file(GLOB *.dll)` 全量拷贝（boost 26 个零引用 DLL 由此进包）
#   - 不放 music/ 回归素材（74 MB），改一个 README.txt 占位
# 校验不在这里做：它挂在 package_portable 目标的最后一条 COMMAND 上
# （scripts/verify_package.ps1），打包与校验因此不可分离（§8.4）。

if(NOT WIN32)
    message(FATAL_ERROR "package_portable is supported only on Windows")
endif()

foreach(_var APP_EXE PACKAGE_DIR WHITELIST_FILE THIRD_PARTY_DLL_DIR
             QT_BIN_DIR QT_PLUGIN_DIR MINGW_BIN_DIR CMAKE_BUILD_TYPE ROOT_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "${_var} not set")
    endif()
endforeach()

if(NOT EXISTS "${APP_EXE}")
    message(FATAL_ERROR "APP_EXE not found: ${APP_EXE}")
endif()
if(NOT EXISTS "${WHITELIST_FILE}")
    message(FATAL_ERROR "WHITELIST_FILE not found: ${WHITELIST_FILE}")
endif()

# flavor 只由构建配置决定（§3.4）：不按文件名过滤，也不提供覆盖开关。
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SDL2_NAME "SDL2d.dll")
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(SDL2_NAME "SDL2.dll")
else()
    message(FATAL_ERROR "CMAKE_BUILD_TYPE must be Debug or Release, got '${CMAKE_BUILD_TYPE}'")
endif()

message(STATUS "Packaging to: ${PACKAGE_DIR} (${CMAKE_BUILD_TYPE})")
file(REMOVE_RECURSE "${PACKAGE_DIR}")
file(MAKE_DIRECTORY "${PACKAGE_DIR}")

file(STRINGS "${WHITELIST_FILE}" _whitelist_lines)
set(_entries "")
foreach(_line IN LISTS _whitelist_lines)
    string(STRIP "${_line}" _entry)
    if(_entry STREQUAL "" OR _entry MATCHES "^#")
        continue()
    endif()
    # `${SDL2_NAME}` 占位符：string(CONFIGURE) 的 @ONLY 只管 @VAR@，这里显式替换。
    string(REPLACE "\${SDL2_NAME}" "${SDL2_NAME}" _entry "${_entry}")
    list(APPEND _entries "${_entry}")
endforeach()

foreach(_entry IN LISTS _entries)
    if(_entry STREQUAL "SoundBridge.exe")
        file(COPY "${APP_EXE}" DESTINATION "${PACKAGE_DIR}")
        continue()
    endif()

    if(_entry STREQUAL "qt.conf")
        # 插件根 = exe 目录：明文、可 diff、包内可直接读（§3.3）。
        file(WRITE "${PACKAGE_DIR}/qt.conf" "[Paths]\nPlugins=.\n")
        continue()
    endif()

    set(_subdir "")
    if(_entry MATCHES "/")
        # 带子目录的条目只来自 Qt plugins，且保留目录结构。
        set(_source "${QT_PLUGIN_DIR}/${_entry}")
        get_filename_component(_subdir "${_entry}" DIRECTORY)
        file(MAKE_DIRECTORY "${PACKAGE_DIR}/${_subdir}")
    else()
        set(_source "")
        foreach(_root IN ITEMS "${THIRD_PARTY_DLL_DIR}" "${QT_BIN_DIR}" "${MINGW_BIN_DIR}")
            if(_source STREQUAL "" AND EXISTS "${_root}/${_entry}")
                set(_source "${_root}/${_entry}")
            endif()
        endforeach()
        if(_source STREQUAL "")
            message(FATAL_ERROR
                "whitelist entry not found in any root: ${_entry}\n"
                "  searched: ${THIRD_PARTY_DLL_DIR}, ${QT_BIN_DIR}, ${MINGW_BIN_DIR}")
        endif()
    endif()

    if(NOT EXISTS "${_source}")
        message(FATAL_ERROR "whitelist entry missing: ${_entry} (looked for ${_source})")
    endif()
    file(COPY "${_source}" DESTINATION "${PACKAGE_DIR}/${_subdir}")
endforeach()

# 曲库占位（§4.4）：便携包必须让一级探测（<exe>/music）必然命中，
# 用户把音乐放进该目录即开箱可用，不必赌解压后 <exe>/../../music 恰好存在。
file(MAKE_DIRECTORY "${PACKAGE_DIR}/music")
file(WRITE "${PACKAGE_DIR}/music/README.txt"
"把音乐文件放进本目录，下次启动即会被扫描。\n\n"
"本目录不是示例曲目：仓库 music/ 下是 SDK 回归素材（.nsp / .wsig / .mkv），\n"
"体积 74 MB，因此不随包分发。\n")

# ---- 许可随包（§6.2）----
# 三处布局，逐字复制：LICENSE（MIT 正文）、THIRD-PARTY-NOTICES.txt（唯一人类可读入口）、
# licenses/ 10 份全文。不合并单文件：分文件才能做「逐文件存在 + 逐文件哈希」校验。
foreach(_file IN ITEMS "LICENSE" "THIRD-PARTY-NOTICES.txt")
    if(NOT EXISTS "${ROOT_DIR}/${_file}")
        message(FATAL_ERROR "license artifact missing: ${ROOT_DIR}/${_file}")
    endif()
    file(COPY "${ROOT_DIR}/${_file}" DESTINATION "${PACKAGE_DIR}")
endforeach()
if(NOT IS_DIRECTORY "${ROOT_DIR}/licenses")
    message(FATAL_ERROR "license texts directory missing: ${ROOT_DIR}/licenses")
endif()
file(COPY "${ROOT_DIR}/licenses" DESTINATION "${PACKAGE_DIR}")

message(STATUS "package_portable done: ${PACKAGE_DIR}")
