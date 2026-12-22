cmake_minimum_required(VERSION 3.5)

project(SoundBridge)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOMOC ON)   # moc转换支持
set(CMAKE_AUTOUIC ON)   # ui转换支持
set(CMAKE_AUTORCC ON)   # 资源文件转换支持

set(QT_MESSAGELOGCONTEXT TRUE) # Qt消息日志打开
add_definitions(-DQT_MESSAGELOGCONTEXT) # Qt消息日志打开
# add_compile_definitions(-DQT_MESSAGELOGCONTEXT)

# ADR 0017（地图 #248 / 执行票 #257）：app 层生产源（不含 main.cpp）编进
# app_core STATIC，SoundBridge.exe 与 UI 测试宿主共用一份编译产物、一份 moc。
set(APP_CORE_SOURCES
    listrow.cpp
    listrow.h
    lyrics.cpp
    lyrics.h
    lyricssession.cpp
    lyricssession.h
    lyricsview.cpp
    lyricsview.h
    mainwindow.cpp
    mainwindow.h
    playercontroller.cpp
    playercontroller.h
    playerport.h
    playlistview.cpp
    playlistview.h
    popuppanel.cpp
    popuppanel.h
    subtitlestate.cpp
    subtitlestate.h
    viewstate.cpp
    viewstate.h
    res.qrc
    # 运行期形态（便携 / 安装）判定：main.cpp 与 MainWindow 共用同一份判定，
    # UI 测试宿主也链这份实现（doc/distribution-spec.md §4.1）。
    runtimeshape.cpp
    runtimeshape.h
)

set(APP_SOURCES
    main.cpp
)

include_directories(${QT_LIB_PATH}/../include/QtWidgets)
include_directories(${QT_LIB_PATH}/../include/QtCore)
include_directories(${QT_LIB_PATH}/../include/QtGui)
# include_directories(${CMAKE_CURRENT_LIST_DIR}/../sdk)
link_directories(${3RDPARTY_DIST_DIR}/lib)
link_directories(${3RDPARTY_DIST_DIR}/bin)

# Qt5Config.cmake 位于 <Qt安装目录>/lib/cmake/Qt5，因此前缀要指向 Qt 的 mingw 根目录，
# 而不是它的 lib 子目录（保留 QT_LIB_PATH 以兼容已有缓存配置）。
set(CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH} ${QT_MINGW_PATH} ${QT_LIB_PATH})
# ADR 0017：QtTest 组件随 UI 测试宿主引入（qtbase 归档已含，双端 CI 无需新装包）。
find_package(Qt5 COMPONENTS Widgets Test REQUIRED)

add_library(app_core STATIC ${APP_CORE_SOURCES})
target_link_libraries(app_core PUBLIC Qt5::Widgets sdk)
# 曲库入口的格式白名单直接查 ExtractorFactory 注册表（规格 §8.10「不留第二套白名单」）：
# sdk/extractor 与 sdk/audio/common 由 Extractor 的 PUBLIC include 传递过来，
# 只有 cosmos 是 sdk 目录级 include，需要在这里补一条（仅编译期可见，不改 SDK 源码/ABI）。
target_include_directories(app_core PRIVATE ${SDK_DIR}/cosmos)

# ---- 版本真源 → exe 元数据（doc/distribution-spec.md §2.2 / ADR 0023）----
# version.rc 由 cmake/version.cmake 从根 VERSION 生成；CMAKE_RC_COMPILER（windres）
# 由 CMake 自动解析，不需要手工指定。
# --codepage=65001 不可省：同一份 UTF-8 .rc，不加时 windres 按 GBK 读，中文
# FileDescription 静默乱码（不报错）。作用域只在本子目录，不进共享工具链。
if(WIN32)
    enable_language(RC)
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} --codepage=65001")
endif()

add_executable(${PROJECT_NAME} WIN32 ${APP_SOURCES} ${SB_VERSION_RC})

# include 目录与 SB_BUILD_TYPE 必须在 **WIN32 之外**：main.cpp 无条件使用
# SB_VERSION（setApplicationVersion + 启动日志）与 SB_BUILD_TYPE（启动日志），
# 而 Linux 侧也会编这个目标（sdk-coverage 工作流装 qtbase 后 add_subdirectory(app)）。
# 放进 if(WIN32) 的后果是非 Windows 配置缺头文件、缺宏，编译期就断。
target_include_directories(${PROJECT_NAME} PRIVATE "${SB_GENERATED_DIR}")
target_compile_definitions(${PROJECT_NAME} PRIVATE
    SB_BUILD_TYPE="${CMAKE_BUILD_TYPE}")

target_link_libraries(${PROJECT_NAME} app_core)

# ---- UI 测试宿主（ADR 0016 双缝 + ADR 0017 目标预算；判据真源 doc/app-ui-spec.md §9.7）----
set(APP_UI_TEST_SOURCES
    tests/AppUiTests.cpp
    tests/FakeCommandPort.hpp
)

add_executable(AppUiTests ${APP_UI_TEST_SOURCES})
target_include_directories(AppUiTests PRIVATE ${SDK_DIR}/test/fixtures)
# 与 app_core 同配方：`ExtractorFactory.h` 经 Extractor 的 PUBLIC include 可见，但它
# 拖进来的 `NonCopyable.hpp` 只有 sdk 目录级的 cosmos 里才有。`UI-L8` 的扩展名样本
# 直接查注册表快照（§8.10「不留第二套白名单」），故测试宿主也需要这条——仅编译期可见，
# app_core 的 PRIVATE 不会向下传递。
target_include_directories(AppUiTests PRIVATE ${SDK_DIR}/cosmos)
target_compile_definitions(AppUiTests PRIVATE
    SB_APP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(AppUiTests Qt5::Widgets Qt5::Test sdk app_core)

# Windows 下 offscreen 平台插件不在 windeployqt 默认集，必须随测试 exe 部署
# （规格 §9.7.3：缺它进程停在致命对话框、不返回、零日志，timeout 只见 124）。
if(WIN32 AND QT_MINGW_PATH AND EXISTS "${QT_MINGW_PATH}/plugins/platforms/qoffscreen.dll")
    add_custom_command(TARGET AppUiTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:AppUiTests>/platforms"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${QT_MINGW_PATH}/plugins/platforms/qoffscreen.dll"
                "$<TARGET_FILE_DIR:AppUiTests>/platforms/qoffscreen.dll"
        COMMENT "Deploy qoffscreen platform plugin for AppUiTests")
elseif(WIN32)
    message(WARNING "qoffscreen.dll NOT deployed (QT_MINGW_PATH unset or plugin missing); "
        "sdk_app_ui_tests will hang at the fatal dialog with timeout 124, zero logs - spec 9.7.3")
endif()

# 第 15 个 ctest 目标（ADR 0017：14 → 15 一次性显式例外，已登记 sdk/test/AGENTS.md）。
# TIMEOUT 120 沿用坏输入四段档位值；offscreen + dummy 音频保证测试进程零真实设备。
# PATH 烘焙与 sdk/test 的 SDK_TEST_PATH 同配方（dist/bin + Qt bin + 配置期 PATH）：
# app 层拿不到 sdk/test 目录作用域的变量，按同一配方重算；Linux 侧补 LD_LIBRARY_PATH。
set(APP_UI_TEST_PATH "${3RDPARTY_DIST_DIR}/bin;$ENV{PATH}")
if(WIN32 AND DEFINED SOUNDBRIDGE_QT_TEST_BIN_DIR AND NOT "${SOUNDBRIDGE_QT_TEST_BIN_DIR}" STREQUAL "")
    set(APP_UI_TEST_PATH "${3RDPARTY_DIST_DIR}/bin;${SOUNDBRIDGE_QT_TEST_BIN_DIR};$ENV{PATH}")
endif()
add_test(NAME sdk_app_ui_tests
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${APP_UI_TEST_PATH}" $<TARGET_FILE:AppUiTests>)
set_tests_properties(sdk_app_ui_tests PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SDL_AUDIODRIVER=dummy;LD_LIBRARY_PATH=${3RDPARTY_DIST_DIR}/lib")

# 覆盖率门禁（Linux）：coverage 目标及其 DEPENDS 定义在 sdk/test（先于本目录解析，
# 无法直接引用本目录 target），在这里补挂 AppUiTests——否则门禁脚本 ctest 跑到
# 第 15 个目标时可执行文件不存在（"no such file or directory"，0.00 sec 即败）。
if(COVERAGE_ENABLED AND TARGET coverage)
    add_dependencies(coverage AppUiTests)
endif()
