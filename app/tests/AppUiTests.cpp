// AppUiTests —— app 层 UI 判据自动化（地图 #248 / 执行票 #257）。
//
// 判据真源：doc/app-ui-spec.md §9.7.2。**不在此复制条数与分级计数**——本行曾两度
// 落后于该节现行注记（#453 后停在 97、#466 后停在 99），是同一数据的第二副本，
// 需要时回该节注记读，不据本注释判断在册条数。
// 本文件按判据编号命名用例；`UI-VOL1` / `UI-VOL2` 由既有 MusicPlayerVolume +
// PcmGain 单测承担，本目标不重复（§9.7.2）；永久人工三条（UI-E2 呈现半边 /
// UI-V3 / UI-P4）不写用例（§9.7.5）。
//
// 环境纪律（规格 §9.7.3）：
// - offscreen 平台插件由 CMake POST_BUILD 部署到 exe 旁 platforms/；
// - 日志目录与 QSettings 路径全部 pid 化（ctest -j4 的前提，见 TestProcess.hpp）；
// - 不依赖像素宽度/文本像素度量；不做任何人耳/目测判断；
// - 任何会弹 QMessageBox 的路径不得在 offscreen 下执行（Windows 必崩）——
//   错误呈现走纯函数 buildErrorMessageBoxText 断言（UI-E2 文案半边）。

#include "FakeCommandPort.hpp"
#include "TestProcess.hpp"
#include "listrow.h"
#include "lyrics.h"
#include "lyricssession.h"
#include "lyricsview.h"
#include "mainwindow.h"
#include "runtimeshape.h"
#include "subtitlestate.h"
#include "viewstate.h"

#include "ExtractorFactory.h"

#include "soundbridge/logging.h"

#include <QtTest>

#include <QApplication>
#include <QCheckBox>
#include <QDeadlineTimer>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QToolTip>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>
#include <memory>

namespace {

// mainwindow.cpp 匿名命名空间 kRolePlaying 的对齐值（Qt::UserRole + 1）。
constexpr int kPlayingRole = Qt::UserRole + 1;

/* 行装饰三元组的逐项相等（§7 更正八的 `UI-M2` ② 与 `UI-M7`）。菜单式比对：
   漏一项就等于给「两处呈现不同」留一条缝，故不用字段子集。 */
bool sameRowVisual(const listrow::RowVisual &a, const listrow::RowVisual &b)
{
    return a.paintBackground == b.paintBackground && a.background == b.background
        && a.paintBar == b.paintBar && a.bar == b.bar && a.boldText == b.boldText;
}

// 规格 §1.3 锚点集（mListMask 随死代码删除作废，§7 更正四，不入集）。
const QStringList kAnchors = {
    "mListWidget",    "mDurationSlider",  "mAutoSkipCheck",   "btn_previous",
    "btn_play",       "btn_next",         "btn_favorite",     "btn_mode",
    "btn_menu",       "btn_volume",       "mNowPlayingTitle", "mNowPlayingSubtitle",
    "mPositionLabel", "mDurationLabel",   "mVolumePopup",     "mVolumeSlider",
    "btn_mute",       "mPlaylistPopup",   "mPanelList",       "btn_clear",
    "mPanelConfirm",  "btn_confirmClear", "btn_cancelClear",  "btn_add",
    "mAddPopup",      "btn_addFiles",     "btn_addDir",       "btn_rescan",
    "btn_addUrl",     "mUrlPopup",        "mUrlEdit",         "btn_urlConfirm",
    "btn_urlCancel",  "mLyricsView",      "mEmptyHint",       "btn_moveUp",
    "btn_moveDown",   "mSearchEdit",      "btn_sort",
};

// UI-E6 表驱动：十三个非 Ok 码的文案（9 条可达专属 + 4 条零上报共用 PLAYBACK ERROR），
// 与 PlayerController::errorReasonText 逐字一致（app/playercontroller.cpp，措辞归 app 层）。
const QMap<int, QString> kReasonTexts = {
    { static_cast<int>(soundbridge::ErrorCode::ExtractorUnsupported), "FORMAT NOT SUPPORTED" },
    { static_cast<int>(soundbridge::ErrorCode::ExtractorInitFailed),
      "FILE IS DAMAGED - CANNOT PLAY" },
    { static_cast<int>(soundbridge::ErrorCode::FileOpenFailed), "FILE CANNOT BE OPENED" },
    { static_cast<int>(soundbridge::ErrorCode::DecodeInitFailed), "FILE CANNOT BE DECODED" },
    { static_cast<int>(soundbridge::ErrorCode::DataCorrupted), "FILE IS CORRUPTED" },
    { static_cast<int>(soundbridge::ErrorCode::DataTruncated), "FILE MAY BE INCOMPLETE" },
    { static_cast<int>(soundbridge::ErrorCode::PlayerNoCurrent), "NO TRACK SELECTED" },
    { static_cast<int>(soundbridge::ErrorCode::AudioDeviceOpenFailed),
      "AUDIO DEVICE CANNOT BE OPENED" },
    { static_cast<int>(soundbridge::ErrorCode::AudioDeviceStartFailed),
      "AUDIO DEVICE CANNOT BE STARTED" },
    { static_cast<int>(soundbridge::ErrorCode::ResampleInitFailed), "PLAYBACK ERROR" },
    { static_cast<int>(soundbridge::ErrorCode::ResampleFailed), "PLAYBACK ERROR" },
    { static_cast<int>(soundbridge::ErrorCode::PlaylistEmpty), "PLAYBACK ERROR" },
    { static_cast<int>(soundbridge::ErrorCode::Unknown), "PLAYBACK ERROR" },
};

// 四个不可恢复错误码（ErrorInfo.recoverable == false，UI-E4）。
const QList<int> kUnrecoverableCodes = {
    static_cast<int>(soundbridge::ErrorCode::FileOpenFailed),
    static_cast<int>(soundbridge::ErrorCode::ExtractorUnsupported),
    static_cast<int>(soundbridge::ErrorCode::ExtractorInitFailed),
    static_cast<int>(soundbridge::ErrorCode::DecodeInitFailed),
};

QString g_musicDir; // 存在的空曲库根（scanSongs 会下发 addMusicDirectory）
QString g_missingDir; // 不存在的曲库根（UI-L6）
QString g_lyricsDir; // 歌词素材根（UI-LYR*），与曲库根分开以免被扫描计入

/* LYR 区素材：建临时子目录并返回路径（统一 '/' 分隔符，与 TrackInfo::id 同形态）。 */
QString makeLyricsDir(const QString &name)
{
    const QString dir = g_lyricsDir + "/" + name;
    QDir().mkpath(dir);
    return dir;
}

/* 素材文件只需存在与内容可控：LR 区不播放，只走「定位 → 读取 → 解析」。 */
void writeTextFile(const QString &path, const QString &content)
{
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    file.write(content.toUtf8());
    file.close();
}

QPushButton *btnOf(MainWindow *w, const char *name)
{
    return w->findChild<QPushButton *>(name);
}

MainWindow *makeWindow(FakeCommandPort *port, const QString &musicDir = g_musicDir)
{
    AppUiPorts ports;
    ports.player         = port;
    ports.playerSignals  = port;
    ports.musicDirectory = musicDir;
    return new MainWindow(ports);
}

/* LIB 区用：在默认注入之上再带选择器（§8.10 测试接缝）。 */
MainWindow *makeWindowWithPorts(FakeCommandPort *port, const AppUiPorts &basePorts)
{
    AppUiPorts ports    = basePorts;
    ports.player        = port;
    ports.playerSignals = port;
    return new MainWindow(ports);
}

/* 拖放判据的直投口（规格 §9.7.2「合成 QDropEvent 直投」）：把两个 protected
   处理器提升为 public。不依赖平台层拖放会话——offscreen 下 QApplication::sendEvent
   不会把 QDropEvent 派发到 dropEvent（无 QDragManager 会话），直投才是判据要锁的那一层。 */
class DropTestWindow : public MainWindow {
public:
    explicit DropTestWindow(const AppUiPorts &ports)
        : MainWindow(ports)
    {
    }
    using MainWindow::dragEnterEvent;
    using MainWindow::dropEvent;
};

DropTestWindow *makeDropWindow(FakeCommandPort *port, const QString &musicDir = g_musicDir)
{
    AppUiPorts ports;
    ports.player         = port;
    ports.playerSignals  = port;
    ports.musicDirectory = musicDir;
    return new DropTestWindow(ports);
}

void removeIni(const QString &key)
{
    QSettings settings;
    settings.remove(key);
    settings.sync();
}

/* 测试注入与生产同源：先把原始事实（下标 / 时长 / 位置）派生为视图字段，再渲染。
   测试只操纵原始事实，不再手填 title / formattedDuration / formattedPosition。 */
void inject(MainWindow *w, FakeCommandPort *port)
{
    deriveViewState(port->state);
    w->renderPlayerViewState(port->state);
}

void seedIni(const QString &key, const QVariant &value)
{
    QSettings settings;
    settings.setValue(key, value);
    settings.sync();
}

/* 形态（§4.1）：marker 在 AppUiTests.exe 旁边，与 product 侧同一判定路径。
   路径直接取 sb_app::portableMarkerPath()，不在这里重写拼接——测试若自己拼一份，
   产品侧改了文件名/位置（kPortableMarkerName）测试不会跟着红，等于没测。 */
QString portableMarkerPath()
{
    return sb_app::portableMarkerPath();
}

bool seedPortableMarker()
{
    QFile file(portableMarkerPath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write("portable\n");
    return true;
}

void removePortableMarker()
{
    QFile::remove(portableMarkerPath());
}

/* 用例中途 QVERIFY 失败会提前返回，靠析构清 marker，避免污染后续用例。 */
struct PortableMarkerGuard {
    PortableMarkerGuard() { seedPortableMarker(); }
    ~PortableMarkerGuard() { removePortableMarker(); }
};

/* 同理：本次创建的目录由析构删掉。用 RAII 而不是「用例末尾手动删」——断言失败会
   提前 return，手动删除那行永远走不到，残留目录会污染后续用例。 */
struct TempDirGuard {
    explicit TempDirGuard(const QString &path)
        : m_path(path)
        , m_created(!QDir(path).exists())
    {
        if (m_created) {
            QDir().mkpath(path);
        }
    }
    ~TempDirGuard()
    {
        if (m_created) {
            QDir(m_path).removeRecursively();
        }
    }
    QString m_path;
    bool m_created;
};

int topLevelCount()
{
    return QApplication::topLevelWidgets().size();
}

QString pidLogRoot()
{
    return QCoreApplication::applicationDirPath()
        + QString("/app_ui_tests_log/%1").arg(sb_test::processId());
}

/* g3log 经异步 worker 落盘：轮询 pid 日志目录直到命中文本或超时。 */
bool waitForLogText(const QString &needle, int timeoutMs = 7000)
{
    const QByteArray needleUtf8 = needle.toUtf8();
    const QDeadlineTimer deadline(timeoutMs);
    while (!deadline.hasExpired()) {
        const QDir dir(pidLogRoot());
        const QFileInfoList logs = dir.entryInfoList({ "*.log" }, QDir::Files);
        for (const QFileInfo &fi : logs) {
            QFile file(fi.absoluteFilePath());
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)
                && file.readAll().contains(needleUtf8)) {
                return true;
            }
        }
        QTest::qWait(200);
    }
    return false;
}

QString qssText()
{
    QFile file(":/style.qss");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(file.readAll());
    }
    return QString();
}

/* 本套件默认不装载 style.qss（生产环境由 main.cpp 装载），因此任何「样式是否生效」
   的断言都得先自己装一次。作用域结束即复位，其它用例的基线不受影响。 */
class StyleSheetScope {
public:
    explicit StyleSheetScope(const QString &qss)
        : m_previous(qApp->styleSheet())
    {
        qApp->setStyleSheet(qss);
        QTest::qWait(30);
    }
    ~StyleSheetScope() { qApp->setStyleSheet(m_previous); }

private:
    QString m_previous;
};

} // namespace

class AppUiTests : public QObject {
    Q_OBJECT

private slots:
    // ---- S 区（状态）----
    void s1_play_pause_stop_checked_and_subtitle();
    void s2_stopped_keeps_title_and_duration();
    void s3_error_subtitle_clears_on_track_change();
    void s4_duration_65s_label_and_slider();
    void s5_zero_duration_floor();
    void s6_dragging_slider_freezes_position_value();
    void s7_release_seeks_and_position_updates();
    void s8_empty_list_defaults();
    void s9_switching_subtitle_hysteresis_and_settle();
    void s10_switching_subtitle_cleared_by_empty_and_error();
    void s11_position_frames_only_advance_position();
    void s12_position_frames_keep_duration_snapshot();
    void s13_subtitle_state_pure_events_and_priority();

    // ---- L 区（列表，含半自动 UI-L6 / UI-L12）----
    void l1_list_rows_match_injected_playlist();
    void l2_second_row_selected_and_playing_marker();
    void l3_click_current_row_issues_select_track();
    void l4_list_click_forwards_index_without_side_effects();
    void l5_far_row_scrolled_into_view();
    void l6_missing_music_dir_no_scan_no_modal();
    void l7_main_list_anchor_unique();
    void l8_duration_slot_format_and_layout();
    void l9_duration_snapshot_drives_slot_and_tooltip();
    void l10_same_name_rows_differ_by_tooltip_directory();
    void l11_panel_scrollbar_narrower_than_main();
    void l12_empty_hint_three_tiers();

    // ---- T 区（传输，7 条）----
    void t1_play_click_sends_playpause();
    void t2_pause_click_unchecks_but_keeps_subtitle();
    void t3_empty_list_transport_clicks_no_change();
    void t4_three_next_clicks_recorded();
    void t5_mode_button_tooltip_cycle();
    void t6_mode_and_autoskip_survive_restart();
    void t7_autoskip_single_call_discipline();

    // ---- E 区（错误，7 条）----
    void e1_autoskip_error_logs_trace_and_no_modal();
    void e2_message_box_fields_and_stopped_subtitle();
    void e3_recoverable_error_carries_position();
    void e4_unrecoverable_codes_never_carry_position();
    void e5_batch_summary_is_uppercase_detail_only();
    void e6_reason_texts_are_distinct_and_exact();
    void e7_error_subtitle_restored_after_next_track();

    // ---- P 区（持久化，5 条；UI-P4 永久人工）----
    void p1_first_run_window_size_and_centering();
    void p2_geometry_mode_autoskip_roundtrip();
    void p3_illegal_mode_falls_back_and_rewrites();
    void p5_settings_key_set_is_exact();
    void p6_minimum_size_no_overlap_and_scrollable();

    // ---- V 区（视觉，9 条；UI-V3 永久人工，UI-V4 半自动）----
    void v1_two_columns_ordered_and_visible();
    void v2_minimum_size_scrollbar_and_bounds();
    void v4_state_channels_pairwise_distinct();
    void v5_every_transport_button_has_qss_icon();
    void v6_qss_selectors_stay_within_anchors();
    void v7_qrc_files_exist_on_disk();
    void v9_popup_geometry_within_bounds_and_off_anchor();
    void v10_popup_flags_esc_and_focus_return();
    void v11_popup_placement_pure_and_initial_focus();
    void v12_view_state_derivation_pure();

    // ---- F 区（收藏，4 条）----
    void f1_favorite_checkable_and_two_qss_branches();
    void f2_favorite_survives_restart();
    void f3_favorite_marker_follows_track_switch();
    void f4_empty_id_disables_and_does_not_write();

    // ---- VOL 区（音量，2 条；VOL1/VOL2 由既有单测承担）----
    void vol3_volume_persisted_and_restored();
    void vol4_mute_toggle_keeps_volume_value();

    // ---- M 区（播放列表面板）----
    void m1_menu_enabled_follows_playlist();
    void m2_panel_rows_and_bold_current();
    void m3_panel_row_click_selects_and_closes();
    void m4_panel_highlight_follows_next();
    void m5_both_popups_are_qt_popup_and_esc_closes();
    void m6_panel_shares_duration_slot();
    void m7_panel_row_visual_matches_main_list();
    void m8_panel_arrow_keys_move_current_row();

    /* D 区：列表编辑（规格 §8.9 / §9.7.2）。 */
    void d1_main_list_delete_removes_current_row();
    void d2_delete_without_selection_is_a_no_op();
    void d3_panel_delete_keeps_panel_visible();
    void d4_clear_shows_confirm_bar_without_command();
    void d5_cancel_restores_normal_state();
    void d6_confirm_clears_once_and_closes_panel();
    void d7_empty_playlist_closes_panel();
    void d8_selection_follows_removed_row_once();
    void d9_panel_move_down_moves_row_and_keeps_panel_open();
    void d10_move_buttons_disable_at_boundaries();
    void d11_confirm_state_hides_whole_action_row();

    /* L 区（续）：列表过滤 / 搜索（规格 §8.15，地图 #535 / 裁决 #540 / #542）。 */
    void l13_filter_matches_name_substring_case_insensitive();
    void l14_filtered_click_and_next_use_global_index();
    void l15_no_matches_uses_view_state_hint();
    void l16_clearing_query_restores_full_list();
    void l17_search_edit_stays_visible_and_idle_settext_is_noop();

    /* L 区（续）：列表排序（规格 §8.16，地图 #535 / 裁决 #539）。 */
    void l18_sort_ascending_orders_once_and_rebuilds_rows();
    void l19_sort_toggle_descending_keeps_tie_order();
    void l20_sort_button_disabled_below_two_tracks();
    /* L 区（续）：排序指示在列表被整体替换后复位（规格 §8.16 注，缺陷票 #548）。 */
    void l21_sort_indicator_resets_when_list_is_replaced();

    /* LIB 区：曲库入口与文件接入（规格 §8.10 / §9.7.2，地图 #374）。 */
    void lib1_add_button_enabled_and_menu_visible();
    void lib2_open_files_injects_add_track_in_order();
    void lib3_cancel_zero_commands();
    void lib4_first_track_becomes_current_row_zero();
    void lib5_set_folder_chains_clear_then_scan_and_writes_key();
    void lib6_empty_list_set_folder_scans_without_clear();
    void lib7_drop_files_then_dirs_order();
    void lib8_drop_prefilter_notice_text();
    void lib9_drop_all_ignored_zero_commands();
    void lib10_root_resolution_three_levels();
    void lib11_explicit_failure_subtitle_has_no_suffix();
    void lib12_url_entry_and_focus();
    void lib13_url_success_adds_track_exactly_once();
    void lib14_url_precheck_table();
    void lib15_url_cancel_and_escape();
    void lib16_drop_mixed_order_files_dirs_urls();
    void lib17_drop_rejects_https_or_mpd();

    /* LYR 区：歌词显示（规格 §8.12 / §9.7.2，执行票 #438）。 */
    void lyr1_empty_state_has_no_text();
    void lyr2_no_lrc_yields_no_lyrics();
    void lyr3_parse_table();
    void lyr4_current_line_follows_position();
    void lyr5_track_switch_clears_and_reloads();
    void lyr6_locate_is_case_insensitive_and_variant_aware();
    void lyr7_lyrics_view_takes_cover_slot();
    /* LYR 区：长行全文可及（规格 §8.12 注记 / §9.7.2，地图 #459 / 执行票 #462）。 */
    void lyr8_line_hit_test_and_elide_rule();
    void lyr9_tooltip_follows_elided_line();
    /* LYR 区：内嵌歌词第二来源（规格 §8.12 注记 / §9.7.2，地图 #655 / 执行票 #659）。 */
    void lyr12_embedded_lyrics_sources_and_priority();
    void lyr13_lyrics_session_pure_priority_bom_reload();

    /* 形态区：运行期形态（便携 / 安装）的 app 侧前提（地图 #390 / 执行票 #406）。
       不是新的 UI 判据，落的是 `PKG-M7` 的自动化半边：安装态不扫进程工作目录。 */
    void shape1_install_state_skips_default_probe();

    // ---- 生命周期 ----
    void initTestCase();
    void init();
    void cleanup();

private:
    QPointer<MainWindow> m_lastWindow;
};

void AppUiTests::initTestCase()
{
    const QString pid = QString::number(sb_test::processId());
    g_musicDir        = QDir::tempPath() + "/app_ui_tests_music_" + pid;
    QDir().mkpath(g_musicDir);
    g_missingDir = g_musicDir + "_does_not_exist";
    g_lyricsDir  = QDir::tempPath() + "/app_ui_tests_lyrics_" + pid;
    QDir().mkpath(g_lyricsDir);
}

void AppUiTests::init()
{
    /* 每用例清空 QSettings（IniFormat 已在 main() 指到 pid 化目录）。 */
    QSettings settings;
    settings.clear();
    settings.sync();
    QFile::remove(settings.fileName());
}

void AppUiTests::cleanup()
{
    if (m_lastWindow != nullptr) {
        delete m_lastWindow;
    }
}

// ============ S 区 ============

void AppUiTests::s1_play_pause_stop_checked_and_subtitle()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Playing);
    fake.state.subtitle    = "NOW PLAYING";
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), true);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("NOW PLAYING"));

    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Paused);
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), false);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("NOW PLAYING"));

    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Stopped);
    fake.state.subtitle    = "IDLE";
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), false);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("IDLE"));
}

void AppUiTests::s2_stopped_keeps_title_and_duration()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "Song A");
    fake.state.trackIds          = (QStringList() << "id-a");
    fake.state.currentTrackIndex = 0;
    fake.state.durationMs        = 120000;
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Playing);
    fake.state.subtitle          = "NOW PLAYING";
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingTitle")->text(), QString("Song A"));
    QCOMPARE(w->findChild<QLabel *>("mDurationLabel")->text(), QString("02:00"));

    /* 停止：标题与时长保持上一首的值（规格 UI-S2），只有状态与副标题变。 */
    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Stopped);
    fake.state.subtitle    = "IDLE";
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), false);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingTitle")->text(), QString("Song A"));
    QCOMPARE(w->findChild<QLabel *>("mDurationLabel")->text(), QString("02:00"));
}

void AppUiTests::s3_error_subtitle_clears_on_track_change()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "Bad" << "Good");
    fake.state.trackIds          = (QStringList() << "id-bad" << "id-good");
    fake.state.currentTrackIndex = 0;
    fake.state.subtitle          = "FILE IS DAMAGED - CANNOT PLAY - SKIPPED";
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(),
             QString("FILE IS DAMAGED - CANNOT PLAY - SKIPPED"));

    fake.state.currentTrackIndex = 1;
    fake.state.subtitle          = "NOW PLAYING";
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Playing);
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("NOW PLAYING"));
}

void AppUiTests::s4_duration_65s_label_and_slider()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.durationMs = 65000;
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mDurationLabel")->text(), QString("01:05"));
    QCOMPARE(w->findChild<QSlider *>("mDurationSlider")->maximum(), 65);
}

void AppUiTests::s5_zero_duration_floor()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mDurationLabel")->text(), QString("00:00"));
    QCOMPARE(w->findChild<QLabel *>("mPositionLabel")->text(), QString("00:00"));
    QSlider *slider = w->findChild<QSlider *>("mDurationSlider");
    QCOMPARE(slider->maximum(), 0);
    QCOMPARE(slider->value(), 0);
}

void AppUiTests::s6_dragging_slider_freezes_position_value()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.durationMs = 100000;
    fake.state.positionMs = 40000;
    inject(w.get(), &fake);

    QSlider *slider = w->findChild<QSlider *>("mDurationSlider");
    slider->setSliderDown(true);
    fake.state.positionMs = 60000;
    inject(w.get(), &fake);
    /* 按住期间：滑块不跟随位置回调（渲染守卫 isSliderDown），位置标签仍更新。 */
    QCOMPARE(slider->value(), 40);
    QCOMPARE(w->findChild<QLabel *>("mPositionLabel")->text(), QString("01:00"));
    slider->setSliderDown(false);
}

void AppUiTests::s7_release_seeks_and_position_updates()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.durationMs = 100000;
    inject(w.get(), &fake);

    QSlider *slider = w->findChild<QSlider *>("mDurationSlider");
    slider->setValue(30);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "durationSliderReleased"));
    QCOMPARE(fake.countOf("seekSeconds"), 1);
    QCOMPARE(fake.lastArgOf("seekSeconds"), QString("30"));

    /* 位置回调随后到达：标签更新（UI-S7 后半）。 */
    fake.state.positionMs = 30000;
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mPositionLabel")->text(), QString("00:30"));
}

void AppUiTests::s8_empty_list_defaults()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    /* 曲库根存在：构造即下发一次扫描（UI-L1 的启动半边）。 */
    QCOMPARE(fake.countOf("addMusicDirectory"), 1);

    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingTitle")->text(), QString("—"));
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("IDLE"));
    QCOMPARE(w->findChild<QLabel *>("mDurationLabel")->text(), QString("00:00"));
    QCOMPARE(w->findChild<QLabel *>("mPositionLabel")->text(), QString("00:00"));
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), false);
}

// UI-S9（#289）：切歌命令 150 ms 内 subtitle 不变（迟滞）；超窗 SWITCHING；
// TC 到达（含同曲重播）撤回恢复状态文案；新命令重新计时。
void AppUiTests::s9_switching_subtitle_hysteresis_and_settle()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.trackIds          = (QStringList() << "id-a" << "id-b");
    fake.state.currentTrackIndex = 0;
    fake.state.subtitle          = "NOW PLAYING";
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Playing);
    inject(w.get(), &fake);

    QLabel *subtitle = w->findChild<QLabel *>("mNowPlayingSubtitle");
    btnOf(w.get(), "btn_next")->click();
    QCOMPARE(fake.countOf("nextTrack"), 1);
    /* 迟滞半边：150 ms 内保持原文案。 */
    QTest::qWait(60);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
    /* 超窗（累计 260 ms > 150 ms）：SWITCHING 上屏。 */
    QTest::qWait(200);
    QCOMPARE(subtitle->text(), QString("SWITCHING"));
    /* TC 到达（同曲重播也发 TC）：撤回，状态帧恢复状态文案。 */
    fake.emitSwitchSettled();
    inject(w.get(), &fake);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
    /* 新命令取代旧计时：重新计满 150 ms 才上屏，不会立即切换文案。 */
    btnOf(w.get(), "btn_next")->click();
    QCOMPARE(fake.countOf("nextTrack"), 2);
    QTest::qWait(60);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
    QTest::qWait(200);
    QCOMPARE(subtitle->text(), QString("SWITCHING"));
}

// UI-S10（#289）：清空列表的渲染帧撤回（清空不产生 TC，渲染帧发现空列表）；
// 错误到达覆盖切换中（错误优先于已到达的状态；autoSkip 路径不弹窗，offscreen 安全）。
void AppUiTests::s10_switching_subtitle_cleared_by_empty_and_error()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.trackIds          = (QStringList() << "id-a" << "id-b");
    fake.state.currentTrackIndex = 0;
    fake.state.subtitle          = "NOW PLAYING";
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Playing);
    inject(w.get(), &fake);

    QLabel *subtitle = w->findChild<QLabel *>("mNowPlayingSubtitle");
    btnOf(w.get(), "btn_next")->click();
    QTest::qWait(200);
    QCOMPARE(subtitle->text(), QString("SWITCHING"));

    /* 清空撤回：空列表渲染帧（播放器清空后落 Stopped，无 TC）。 */
    fake.state.playlist.clear();
    fake.state.trackIds.clear();
    fake.state.currentTrackIndex = -1;
    fake.state.subtitle          = "IDLE";
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Stopped);
    inject(w.get(), &fake);
    QCOMPARE(subtitle->text(), QString("IDLE"));

    /* 错误覆盖：重新进入切换中，错误到达撤回守卫并显示错误文案。 */
    btnOf(w.get(), "btn_next")->click();
    QTest::qWait(200);
    QCOMPARE(subtitle->text(), QString("SWITCHING"));
    fake.state.subtitle = "FILE CANNOT BE OPENED - SKIPPED";
    fake.emitError(static_cast<int>(soundbridge::ErrorCode::FileOpenFailed), "open failed", 0,
                   "a.wav", "trace-x", true);
    QCOMPARE(subtitle->text(), QString("FILE CANNOT BE OPENED - SKIPPED"));
}

// UI-S9 / S10 的模型半边：`SubtitleState` 纯状态无时钟断言——迟滞、超窗、撤回、
// 优先级（SWITCHING > 常驻提示 > 状态文案）与错误 / 清除的寿命规则。
void AppUiTests::s13_subtitle_state_pure_events_and_priority()
{
    SubtitleState s;
    QCOMPARE(s.text(), QString("NOW PLAYING")); /* 首帧渲染前的界面初值 */
    QCOMPARE(s.guardActive(), false);

    /* 渲染帧：状态文案上屏。 */
    s.renderFrame(false, "IDLE");
    QCOMPARE(s.text(), QString("IDLE"));
    s.renderFrame(false, "NOW PLAYING");
    QCOMPARE(s.text(), QString("NOW PLAYING"));

    /* 切歌命令：等待期（150 ms 迟滞内）保持状态文案，守卫活跃；渲染帧不抢跑。 */
    s.beginSwitch();
    QCOMPARE(s.guardActive(), true);
    QCOMPARE(s.text(), QString("NOW PLAYING"));
    s.renderFrame(false, "NOW PLAYING");
    QCOMPARE(s.text(), QString("NOW PLAYING"));

    /* 超窗：SWITCHING 上屏；新命令重启等待不改已上屏文案。 */
    s.switchTimedOut();
    QCOMPARE(s.text(), QString("SWITCHING"));
    s.beginSwitch();
    QCOMPARE(s.guardActive(), true);
    QCOMPARE(s.text(), QString("SWITCHING"));
    s.switchTimedOut();
    QCOMPARE(s.text(), QString("SWITCHING"));

    /* TC 落地：撤回守卫，回落最近状态文案。 */
    s.switchSettled();
    QCOMPARE(s.guardActive(), false);
    QCOMPARE(s.text(), QString("NOW PLAYING"));

    /* 常驻提示：高于状态文案、随渲染帧保留；显式清除后回落到状态文案。 */
    s.showPinned("ONLY HTTP:// URLS ARE SUPPORTED");
    QCOMPARE(s.text(), QString("ONLY HTTP:// URLS ARE SUPPORTED"));
    s.renderFrame(false, "NOW PLAYING");
    QCOMPARE(s.text(), QString("ONLY HTTP:// URLS ARE SUPPORTED"));
    s.clearPinned();
    QCOMPARE(s.text(), QString("NOW PLAYING"));

    /* 优先级：SWITCHING > 常驻提示——切歌命令清旧提示；切换中上新提示仍不盖 SWITCHING。 */
    s.showPinned("1 FILES IGNORED - UNSUPPORTED FORMAT");
    s.beginSwitch();
    QCOMPARE(s.text(), QString("NOW PLAYING"));
    s.switchTimedOut();
    QCOMPARE(s.text(), QString("SWITCHING"));
    s.showPinned("DASH IS NOT SUPPORTED");
    QCOMPARE(s.text(), QString("SWITCHING"));
    s.switchSettled();
    QCOMPARE(s.text(), QString("DASH IS NOT SUPPORTED"));
    s.clearPinned();
    QCOMPARE(s.text(), QString("NOW PLAYING"));

    /* 空列表 / 无当前曲目的渲染帧：等待期与已上屏都撤回守卫，回落本帧状态文案。 */
    s.beginSwitch();
    s.renderFrame(true, "IDLE");
    QCOMPARE(s.guardActive(), false);
    QCOMPARE(s.text(), QString("IDLE"));
    s.beginSwitch();
    s.switchTimedOut();
    s.renderFrame(true, "IDLE");
    QCOMPARE(s.guardActive(), false);
    QCOMPARE(s.text(), QString("IDLE"));

    /* 错误到达：清常驻提示、撤回守卫，错误文案立即上屏（错误优先）。 */
    s.renderFrame(false, "NOW PLAYING");
    s.showPinned("DASH IS NOT SUPPORTED");
    s.beginSwitch();
    s.switchTimedOut();
    s.error("FILE CANNOT BE OPENED - SKIPPED");
    QCOMPARE(s.guardActive(), false);
    QCOMPARE(s.text(), QString("FILE CANNOT BE OPENED - SKIPPED"));
    s.showPinned("DASH IS NOT SUPPORTED");
    s.error("FORMAT NOT SUPPORTED");
    QCOMPARE(s.text(), QString("FORMAT NOT SUPPORTED"));
}

// UI-S11（#439）：位置帧只推行位置。裁决#439 裁定「保持单帧」依赖的不变量是
// 「位置帧不重建列表、不改身份」——单帧发布之所以不必拆窄信号，正因为每帧成本
// 与列表规模无关（§2.4 注记的实测表）。这里用 1000 曲把「规模」这一维拉满，
// 连续位置帧之后列表实例、行标记、选中、标题与 subtitle 必须原样。
void AppUiTests::s11_position_frames_only_advance_position()
{
    FakeCommandPort fake;
    for (int i = 0; i < 1000; ++i) {
        fake.state.playlist << QString("Track %1").arg(i);
        fake.state.trackIds << QString("id-%1").arg(i);
    }
    fake.state.currentTrackIndex = 0;
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Playing);
    fake.state.durationMs        = 300000;
    fake.state.positionMs        = 0;
    fake.state.subtitle          = "NOW PLAYING";

    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    inject(w.get(), &fake); // 首帧：列表在这一帧建成

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(list != nullptr);
    QCOMPARE(list->count(), 1000);

    QListWidgetItem *firstItem = list->item(0);
    QVERIFY(firstItem != nullptr);
    /* 「未重建」的观测面：重建会丢掉测试写入的自定义角色标记。实例地址可能被
       分配器复用，故指针只作辅证，标记才是主证。 */
    const int kProbeRole = Qt::UserRole + 600;
    firstItem->setData(kProbeRole, QStringLiteral("probe"));

    QLabel *titleLabel    = w->findChild<QLabel *>("mNowPlayingTitle");
    QLabel *subtitleLabel = w->findChild<QLabel *>("mNowPlayingSubtitle");
    QLabel *positionLabel = w->findChild<QLabel *>("mPositionLabel");
    QSlider *slider       = w->findChild<QSlider *>("mDurationSlider");
    QVERIFY(titleLabel != nullptr && subtitleLabel != nullptr);
    QVERIFY(positionLabel != nullptr && slider != nullptr);
    const QString titleBefore    = titleLabel->text();
    const QString subtitleBefore = subtitleLabel->text();
    QCOMPARE(list->currentRow(), 0);
    QCOMPARE(list->item(0)->data(kPlayingRole).toBool(), true);

    /* 身份不变、只推进位置的连续帧。 */
    for (int second = 1; second <= 50; ++second) {
        fake.state.positionMs = qulonglong(second) * 1000;
        inject(w.get(), &fake);
    }

    /* 位置半边：跟随。 */
    QCOMPARE(positionLabel->text(), QString("00:50"));
    QCOMPARE(slider->value(), 50);

    /* 身份与列表半边：原样。 */
    QCOMPARE(titleLabel->text(), titleBefore);
    QCOMPARE(subtitleLabel->text(), subtitleBefore);
    QCOMPARE(list->count(), 1000);
    QCOMPARE(list->item(0)->data(kProbeRole).toString(), QStringLiteral("probe"));
    QCOMPARE(list->item(0), firstItem);
    QCOMPARE(list->currentRow(), 0);
    QCOMPARE(list->item(0)->data(kPlayingRole).toBool(), true);
}

void AppUiTests::s12_position_frames_keep_duration_snapshot()
{
    FakeCommandPort fake;
    for (int i = 0; i < 1000; ++i) {
        fake.state.playlist << QString("Track %1").arg(i);
        fake.state.playlistDurationsMs << qulonglong(i + 1) * 1000;
    }
    fake.state.currentTrackIndex = 0;
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Playing);
    fake.state.subtitle          = "NOW PLAYING";

    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(list != nullptr);
    QCOMPARE(list->count(), 1000);
    QListWidgetItem *firstItem = list->item(0);
    QVERIFY(firstItem != nullptr);
    const int kProbeRole = Qt::UserRole + 600;
    firstItem->setData(kProbeRole, QStringLiteral("probe"));

    /* UI-S12：位置帧不得重取时长、不得重建列表。观测面与 UI-S11 同构
       （首项实例 + 测试写入的自定义角色标记双证），另把载荷本身纳进断言。 */
    const QVector<qulonglong> durationsBefore = fake.state.playlistDurationsMs;
    bool payloadStable                        = true;
    for (int second = 1; second <= 1000; ++second) {
        fake.state.positionMs = qulonglong(second) * 1000;
        inject(w.get(), &fake);
        payloadStable = payloadStable && (fake.state.playlistDurationsMs == durationsBefore)
            && (list->item(0) == firstItem) && (list->count() == 1000);
    }
    QVERIFY(payloadStable);

    QCOMPARE(list->item(0)->data(kProbeRole).toString(), QStringLiteral("probe"));
    QCOMPARE(list->item(0)->data(listrow::kRoleDuration).toULongLong(), qulonglong(1000));
    QCOMPARE(list->item(999)->data(listrow::kRoleDuration).toULongLong(), qulonglong(1000000));
}

// ============ L 区 ============

void AppUiTests::l1_list_rows_match_injected_playlist()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist = (QStringList() << "a.mp3" << "sub dir/b.flac" << "c.wav");
    inject(w.get(), &fake);
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QCOMPARE(list->count(), 3);
    QCOMPARE(list->item(0)->text(), QString("a.mp3"));
    QCOMPARE(list->item(1)->text(), QString("sub dir/b.flac"));
    QCOMPARE(list->item(2)->text(), QString("c.wav"));
}

void AppUiTests::l2_second_row_selected_and_playing_marker()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "Row 0" << "Row 1" << "Row 2");
    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QCOMPARE(list->item(1)->data(kPlayingRole).toBool(), true);
    QCOMPARE(list->item(1)->isSelected(), true);
    QCOMPARE(list->item(0)->data(kPlayingRole).toBool(), false);
    QCOMPARE(list->currentRow(), 1);
}

void AppUiTests::l3_click_current_row_issues_select_track()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "Row 0" << "Row 1");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(QMetaObject::invokeMethod(w.get(), "listItemClicked",
                                      Q_ARG(QListWidgetItem *, list->item(0))));
    QCOMPARE(fake.countOf("selectTrack"), 1);
    QCOMPARE(fake.lastArgOf("selectTrack"), QString("0"));
}

void AppUiTests::l4_list_click_forwards_index_without_side_effects()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "Row 0" << "Row 1" << "Row 2");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QListWidget *list          = w->findChild<QListWidget *>("mListWidget");
    const int baselineTopLevel = topLevelCount();

    QVERIFY(QMetaObject::invokeMethod(w.get(), "listItemClicked",
                                      Q_ARG(QListWidgetItem *, list->item(1))));
    QCOMPARE(fake.countOf("selectTrack"), 1);
    QCOMPARE(fake.lastArgOf("selectTrack"), QString("1"));
    /* 未注入新状态：界面无可见变化（注入帧派生的标题仍是当前曲目 Row 0）、无弹窗。 */
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingTitle")->text(), QString("Row 0"));
    QCOMPARE(topLevelCount(), baselineTopLevel);
}

void AppUiTests::l5_far_row_scrolled_into_view()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QStringList rows;
    for (int i = 0; i < 100; ++i) {
        rows.append(QString("Track %1").arg(i, 3, 10, QLatin1Char('0')));
    }
    fake.state.playlist          = rows;
    fake.state.currentTrackIndex = 90;
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    w->show();
    QTest::qWait(50);
    QVERIFY(list->visualItemRect(list->item(90)).intersects(list->viewport()->rect()));
    QCOMPARE(list->item(0)->data(kPlayingRole).toBool(), false);
    QCOMPARE(list->item(90)->data(kPlayingRole).toBool(), true);
}

void AppUiTests::l6_missing_music_dir_no_scan_no_modal()
{
    FakeCommandPort fake;
    const int baselineTopLevel = topLevelCount();
    std::unique_ptr<MainWindow> w(makeWindow(&fake, g_missingDir));
    m_lastWindow = w.get();

    /* 目录不存在：不下发扫描、列表为空、无弹窗（Warning 见日志断言）。
       基线在窗口建完后重取，排除 QApplication 惰性顶层件。 */
    QCOMPARE(fake.countOf("addMusicDirectory"), 0);
    QCOMPARE(w->findChild<QListWidget *>("mListWidget")->count(), 0);
    const int afterWindowTopLevel = topLevelCount();
    QVERIFY(waitForLogText("dir not exist"));
    QCOMPARE(topLevelCount(), afterWindowTopLevel);
    QVERIFY(baselineTopLevel <= afterWindowTopLevel);
}

void AppUiTests::l7_main_list_anchor_unique()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QCOMPARE(w->findChildren<QListWidget *>("mListWidget").size(), 1);
    QVERIFY(w->findChild<QListWidget *>("mListWidget") != nullptr);
}

void AppUiTests::l8_duration_slot_format_and_layout()
{
    /* 口径（§3.1 注 3）：0 = 未知 ⇒ `--:--`，其余与 formatTime 同一方言。 */
    QCOMPARE(listrow::formatListDuration(0), QString("--:--"));
    QCOMPARE(listrow::formatListDuration(1000), QString("00:01"));
    QCOMPARE(listrow::formatListDuration(215000), QString("03:35"));
    QCOMPARE(listrow::formatListDuration(3600000), QString("60:00"));

    /* 布局与「行内格式段可读」（§3.7 / §3.1 注第 1 条 / §9.7.2 的 `UI-L8` 注记）。
       判据必须绑**生产字体 × 生产行宽 × 生产内边距**：旧版本用
       `QApplication::font()`（9 pt 默认）加写死 288，两者都不是生产值，
       于是它测的是「用例自己造的那条行」，这类回归它测不到。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *const mainList  = w->findChild<QListWidget *>("mListWidget");
    QListWidget *const panelList = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(mainList != nullptr);
    QVERIFY(panelList != nullptr && panelList->isVisible());

    /* 样本批一：`music/` 的现役素材（`TrackInfo.name` = 基名 + 最后一个扩展名）。 */
    const QDir mediaDir(QCoreApplication::applicationDirPath() + "/../../music");
    QVERIFY2(mediaDir.exists(), qPrintable("regression media dir missing: " + mediaDir.path()));
    const QStringList mediaFiles = mediaDir.entryList(QDir::Files, QDir::Name);
    /* 31 条 = 27 条（#527 时点：17 条与格式面无关的既有素材 + 10 条格式面覆盖素材
       （`music-aif.aif` / `music-aif-24bit.aif` / `music-mka.mka` / `music-au.au` /
       `music-w64.w64` / `music-nsp.nsp` / `music-wwsig.wsig` / `music-s24.wav` /
       `music-amr.amr` / `music-opus.opus`））
       + 4 个文件 = 2 首带 LRC 的演示曲目各一份 `.mp3` + `.lrc`
       （`将进酒-李白.mp3` / `将进酒-李白.lrc` /
       `水调歌头·明月几时有.mp3` / `水调歌头·明月几时有.lrc`，f4c3c4e5a）。
       注意 `小镇姑娘-陶喆.96.amr` 算在「既有」那一侧：它是 ASF/WMA 改名，从来不是 AMR 素材。 */
    QCOMPARE(mediaFiles.size(), 31);

    /* 样本批二：已注册扩展名。清单**不在此另写一份**（§8.10「不留第二套白名单」），
       取注册表快照；条数按 §9.7.2 注记第 4 条锁定为 19（2026-12-13 #527 起；此前 17，
       #523 前 13，再前 12）——注册表增减时这条会红，须按 §3.1 注第 4 条重估不变量（这是**特性**，
       不是维护负担）。
       三次重估同一结论：本不变量对扩展名集合的依赖只是「逐个跑一遍省略路径」，不改变任何
       宽度算法、行宽、字号或内边距 —— #518 的 `.aif` 是同容器别名扩展名，#523 的
       `.mka`/`.au`/`.w64`/`.nsp` 是同提取器（`MKVExtractor`）的四个 avformat 容器，
       #527 的 `.amr`/`.opus` 是同一提取器的另外两个 avformat 容器。 */
    const std::vector<std::string> registered = ExtractorFactory::registeredExtensions();
    QCOMPARE(static_cast<int>(registered.size()), 19);

    /* 基名必须长到**一定**触发省略：整条 fit 时不进入省略路径，「尾部包含格式段」
       会退化成恒真（§3.1 注第 1 条；研究快照实测 `music.wav` 最小保全宽 78 px
       小于闭式 81 px，正是这一形态）。故下面对每个扩展名都先断言「确实被省略」。 */
    const QString longBase = QString(160, QChar('W'));

    /* 两处各自成立，**不**比较可见串逐字相同（行宽 236 / 218、字号 16 / 13 本就不同，
       逐字相同不可达，§3.1 注第 7 条）。 */
    const QList<QListWidget *> sides = QList<QListWidget *>() << mainList << panelList;
    for (QListWidget *list : sides) {
        const QString tag = QString("[%1] ").arg(list->objectName());
        const listrow::RowDelegate *delegate
            = dynamic_cast<const listrow::RowDelegate *>(list->itemDelegate());
        QVERIFY2(delegate != nullptr, qPrintable(tag + "list must use the shared row delegate"));

        /* 下面三条「自取即断言」是本用例四条变异的抓手：把行宽换成常量、把内边距
           写死 8、把字体换成 `QApplication::font()`，任一发生都会在这里红。 */
        const QFontMetrics metrics(list->font()); // 生产字体，不是 qApp 默认值
        const int padding = delegate->padding(); // 生产内边距，不在用例里写 8 / 6
        const int rowW    = list->viewport()->width(); // 生产行宽，不写 310 / 288
        QCOMPARE(metrics.height(), QFontMetrics(list->font()).height());
        QCOMPARE(padding, delegate->padding());
        QCOMPARE(rowW, list->viewport()->width());

        const int gutter = listrow::gutterWidth(metrics, padding);
        const QRect rowRect(0, 0, rowW, 30); // 行高不参与宽度计算，取任意正值
        const QRect nameArea = listrow::nameRect(rowRect, gutter, padding);
        const QRect slotArea = listrow::gutterRect(rowRect, gutter, padding);
        const int nameW      = nameArea.width();
        QVERIFY2(nameW > 0 && slotArea.width() > 0,
                 qPrintable(tag + "name and slot areas must both have positive width"));
        /* 名称区宽度只由「行宽 − 槽宽 − 内边距」决定，不含数据项（§3.7 分区）。 */
        QCOMPARE(nameW, rowW - padding - gutter);
        /* 三件原样保留的布局事实（§9.7.2 `UI-L8` 行原文）：槽宽按字体量测且大于占位
           `--:--`；槽右边界按内边距对齐行右边界；两区不重叠。 */
        QVERIFY(gutter > metrics.horizontalAdvance(QStringLiteral("--:--")));
        QCOMPARE(listrow::gutterWidth(metrics, padding), gutter);
        QCOMPARE(slotArea.right(), rowRect.right() - padding);
        QVERIFY(nameArea.right() < slotArea.left());

        /* 批一：现役素材不要求被省略（今天最紧一条余 8 px），只要求格式段可见。 */
        for (const QString &fileName : mediaFiles) {
            const QFileInfo info(fileName);
            const QString format = info.suffix();
            const QString name   = info.completeBaseName() + "." + format;
            const QString shown  = listrow::elidedName(metrics, name, nameW);
            QVERIFY2(
                shown.endsWith("." + format),
                qPrintable(tag + "format segment lost for media '" + name + "' → '" + shown + "'"));
        }

        /* 批二：每个已注册扩展名配超长基名 ⇒ 必然省略，且尾部仍保住格式段。 */
        for (const std::string &extension : registered) {
            const QString format = QString::fromStdString(extension);
            QVERIFY2(format.startsWith('.') && format.size() > 1,
                     qPrintable(tag + "unexpected registry entry '" + format + "'"));
            const QString name  = longBase + format;
            const QString shown = listrow::elidedName(metrics, name, nameW);
            QVERIFY2(shown.size() < name.size(),
                     qPrintable(tag + "sample must actually be elided for '" + format
                                + "' (otherwise the tail assertion is vacuous)"));
            QVERIFY2(shown.endsWith(format),
                     qPrintable(tag + "format segment lost for '" + name + "' → '" + shown + "'"));
        }
    }
}

void AppUiTests::l9_duration_snapshot_drives_slot_and_tooltip()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist            = (QStringList() << "a.flac" << "b.mp3" << "c.wav" << "d.ogg");
    /* 三态：正常值 / 0 = 未知 / 快照短于列表（缺项按 0）。 */
    fake.state.playlistDurationsMs = QVector<qulonglong>() << 215000 << 0 << 65000;
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(list != nullptr);
    QCOMPARE(list->count(), 4);
    /* 文本半边：条目文本仍 = name 原样（UI-L1 口径不受影响）。 */
    QCOMPARE(list->item(0)->text(), QString("a.flac"));
    QCOMPARE(list->item(1)->text(), QString("b.mp3"));
    /* 行内角色：与快照同序，缺项按 0。 */
    QCOMPARE(list->item(0)->data(listrow::kRoleDuration).toULongLong(), qulonglong(215000));
    QCOMPARE(list->item(1)->data(listrow::kRoleDuration).toULongLong(), qulonglong(0));
    QCOMPARE(list->item(2)->data(listrow::kRoleDuration).toULongLong(), qulonglong(65000));
    QCOMPARE(list->item(3)->data(listrow::kRoleDuration).toULongLong(), qulonglong(0));
    /* tooltip 两行（§3.1 注记二）：第一行原文、第二行时长或占位。 */
    QCOMPARE(list->item(0)->toolTip(), QString("a.flac\n03:35"));
    QCOMPARE(list->item(1)->toolTip(), QString("b.mp3\n--:--"));
    QCOMPARE(list->item(2)->toolTip(), QString("c.wav\n01:05"));
    QCOMPARE(list->item(3)->toolTip(), QString("d.ogg\n--:--"));

    /* 目录快照同批注入 ⇒ 追加第三行；空目录仍为两行（§3.1 注记第 3 条）。 */
    fake.state.playlistDirectories = QStringList()
        << (g_musicDir + "/A/") << QString() << (g_musicDir + "/B/") << QString();
    inject(w.get(), &fake);
    QCOMPARE(list->item(0)->toolTip(), QString("a.flac\n03:35\nA/"));
    QCOMPARE(list->item(1)->toolTip(), QString("b.mp3\n--:--"));
    QCOMPARE(list->item(2)->toolTip(), QString("c.wav\n01:05\nB/"));

    /* 空快照：整表按未知渲染，不越界、不抛异常。 */
    fake.state.playlist            = (QStringList() << "e.mp3" << "f.mp3");
    fake.state.playlistDurationsMs = QVector<qulonglong>();
    fake.state.playlistDirectories = QStringList();
    inject(w.get(), &fake);
    QCOMPARE(list->count(), 2);
    QCOMPARE(list->item(0)->data(listrow::kRoleDuration).toULongLong(), qulonglong(0));
    QCOMPARE(list->item(0)->toolTip(), QString("e.mp3\n--:--"));
}

void AppUiTests::l10_same_name_rows_differ_by_tooltip_directory()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    /* UI-L10：同名不同目录 ⇒ 文本相同、toolTip 第三行不同（§3.1 注记第 1/2 条）。
       与 UI-L9 共用同一注入夹具，差异只在目录快照。 */
    fake.state.playlist            = (QStringList() << "same.mp3" << "same.mp3");
    fake.state.playlistDurationsMs = QVector<qulonglong>() << 120000 << 120000;
    fake.state.playlistDirectories = QStringList() << (g_musicDir + "/A/") << (g_musicDir + "/B/");
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(list != nullptr);
    QCOMPARE(list->count(), 2);
    /* 文本半边：两行逐字相同——行内不引入目录，UI-L1 口径不动。 */
    QCOMPARE(list->item(0)->text(), list->item(1)->text());
    QCOMPARE(list->item(0)->text(), QString("same.mp3"));
    /* toolTip 半边：第三行把两者区分开。 */
    QCOMPARE(list->item(0)->toolTip(), QString("same.mp3\n02:00\nA/"));
    QCOMPARE(list->item(1)->toolTip(), QString("same.mp3\n02:00\nB/"));
    QVERIFY(list->item(0)->toolTip() != list->item(1)->toolTip());

    /* 相对化的三条边界（纯函数，§3.1 注记第 2/4 条）。 */
    QCOMPARE(listrow::relativeDirectory(g_musicDir + "/A/", g_musicDir), QString("A/"));
    /* 根外条目剥根失败 ⇒ 回落绝对目录，不丢信息。 */
    const QString outside = QDir::tempPath() + "/app_ui_tests_outside/";
    QCOMPARE(listrow::relativeDirectory(outside, g_musicDir), outside);
    /* 空目录（URL 来源 / 越界）⇒ 空串，toolTip 退回两行。 */
    QCOMPARE(listrow::relativeDirectory(QString(), g_musicDir), QString());
    QCOMPARE(listrow::composeToolTip("x.mp3", 0, QString()), QString("x.mp3\n--:--"));
    QCOMPARE(listrow::composeToolTip("x.mp3", 0, "A/"), QString("x.mp3\n--:--\nA/"));
}

void AppUiTests::l11_panel_scrollbar_narrower_than_main()
{
    /* 口径（§8.6 的 [#476](https://github.com/wt159/SoundBridge/issues/476) 注记第 4 条 /
       §7 更正九第 6–7 条 / 执行票 [#493](https://github.com/wt159/SoundBridge/issues/493)）：
       判的是两处**生产控件之间**的相对关系——面板滚动条比主列表窄，这就是 §8.6 登记的
       「有意密度差异」。不判 `6` / `8` 这两个字面值：滚动条宽度是样式偏好不是契约
       （§7 更正九第 3 条），钉死字面值会让「密度调一次、判据改一次」成为常态。 */

    /* **样式表必须包住构造**，不能只包住断言。本套件默认不装 `style.qss`
       （见 `StyleSheetScope` 的注释）；而运行期**重新** `setStyleSheet` 会对既有控件
       重新 polish，把「构造时有没有父」这个缺陷一起抹平——#492 的探针 E 阶段实测：
       有父构造的面板在重装样式表后也变成 6 px。作用域若只包断言，缺陷态 `17 vs 8`
       会变成 `6 vs 8` 而恒绿，这条判据就白写了。 */
    StyleSheetScope styled(qssText());
    /* 顺序断言（不是注释）：样式表必须在窗口**构造之前**已装载。作用域一旦下移到
       断言处，运行期重装样式表会重新 polish 并把缺陷抹平——那时这条判据恒绿。
       用一条断言钉住作用域位置，改法一错就红，而不是悄悄失效。 */
    QVERIFY2(!qApp->styleSheet().isEmpty(),
             "style sheet must already be loaded before the window is constructed");

    FakeCommandPort fake;
    QStringList rows;
    for (int i = 0; i < 40; ++i) {
        rows.append(QString("Track %1").arg(i, 3, 10, QLatin1Char('0')));
    }
    fake.state.playlist          = rows;
    fake.state.currentTrackIndex = 0;

    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    QTest::qWait(30);

    QListWidget *const mainList  = w->findChild<QListWidget *>("mListWidget");
    QListWidget *const panelList = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(mainList != nullptr);
    QVERIFY2(panelList != nullptr && panelList->isVisible(),
             "playlist panel must be open: the criterion compares two live scrollbars");

    QScrollBar *const mainSb  = mainList->verticalScrollBar();
    QScrollBar *const panelSb = panelList->verticalScrollBar();
    /* 两条都得真的在滚：都压着 40 行，滚动条不可见时它的宽度不是生产取值。 */
    QVERIFY2(mainSb->isVisible() && panelSb->isVisible(),
             qPrintable(QString("both lists must scroll (main %1 / panel %2)")
                            .arg(mainSb->isVisible())
                            .arg(panelSb->isVisible())));

    /* 关系式对字体、DPI 与密度微调都不敏感，只在「面板不再比主列表窄」时红——
       即面板的 qss 规则没匹配上、退回原生 extent。 */
    QVERIFY2(panelSb->width() < mainSb->width(),
             qPrintable(QString("panel scrollbar %1 px must stay narrower than the main list's "
                                "%2 px (§8.6 registered density difference). A wider panel bar "
                                "means the qss rule never applied — check the construct order "
                                "contract, §7 更正九第 6 条")
                            .arg(panelSb->width())
                            .arg(mainSb->width())));
}

void AppUiTests::l12_empty_hint_three_tiers()
{
    /* 口径（§8.13 / `UI-L12`；地图 [#498](https://github.com/wt159/SoundBridge/issues/498)
       的裁决 [#499](https://github.com/wt159/SoundBridge/issues/499) /
       [#501](https://github.com/wt159/SoundBridge/issues/501) /
       [#502](https://github.com/wt159/SoundBridge/issues/502)）：空列表的文案只述
       **配置层事实**——未配置根 / 目录不可用；数据态（根存在但零行）一律沉默，
       因为「扫描中点」与「真的没有音频」在可见层面不可区分（零文件时
       `onFilesIgnored` 永不触发，没有「扫描完成」这一事实可用）。

       三档各开一个窗口，逐档断言可见性 + 逐字文案 + 三条关系式。**不判**像素色值，
       也不判文案的字面宽度（offscreen 字体库 0 族，§9.7.3 第 5 条）——宽度只判
       「不超视口」这层相对关系。 */

    /* 样式表必须包住**构造**（§7 更正九第 6–7 条 /
       [#493](https://github.com/wt159/SoundBridge/issues/493)）： 运行期重装样式表会重新
       polish，把「子控件在祖先命名前被 polish」这类缺陷整平；
       作用域若只包断言，缺陷态与正常态在判据里长得一样。 */
    StyleSheetScope styled(qssText());
    QVERIFY2(!qApp->styleSheet().isEmpty(),
             "style sheet must already be loaded before the window is constructed");

    /* 档 1 要真的是空根：便携态会探测 `<exe>/music` 与 `<exe>/../../music`，
       后者在本仓库工作区里存在（源码根的 `music/`），会把档 1 变成「根存在」。 */
    removePortableMarker();

    struct TierCase {
        QString name;
        QString root;
        bool visible;
        QString text;
    };
    QList<TierCase> cases;
    cases << TierCase { QStringLiteral("tier 1: no library root"), QString(), true,
                        QStringLiteral("NO LIBRARY FOLDER") }
          << TierCase { QStringLiteral("tier 2: library root missing"), g_missingDir, true,
                        QStringLiteral("LIBRARY FOLDER MISSING") }
          << TierCase { QStringLiteral("data state: root exists but zero rows"), g_musicDir, false,
                        QString() };

    for (const TierCase &c : cases) {
        FakeCommandPort fake;
        std::unique_ptr<MainWindow> w(makeWindow(&fake, c.root));
        m_lastWindow = w.get();
        w->show();
        QTest::qWait(30);

        QListWidget *const list = w->findChild<QListWidget *>("mListWidget");
        QLabel *const hint      = w->findChild<QLabel *>("mEmptyHint");
        QVERIFY2(list != nullptr && hint != nullptr, qPrintable(c.name));
        /* 三档的共同前提：列表零行——档位只在零行时成立（§8.13 能力边界首句）。 */
        QCOMPARE(list->count(), 0);

        /* ① 可见性与逐字文案。隐藏档同时要求空串：只清文本、不隐藏会在
            视口中央留一块看不见的布局项，改法一错就读不出来。 */
        QVERIFY2(hint->isVisible() == c.visible,
                 qPrintable(QString("%1: hint visible=%2, expected %3")
                                .arg(c.name)
                                .arg(hint->isVisible())
                                .arg(c.visible)));
        QVERIFY2(hint->text() == c.text,
                 qPrintable(QString("%1: hint text \"%2\", expected \"%3\"")
                                .arg(c.name)
                                .arg(hint->text())
                                .arg(c.text)));

        /* ② 不接管鼠标（§8.13「呈现」）：点击与拖放都不该被这层吃掉。 */
        QVERIFY2(hint->testAttribute(Qt::WA_TransparentForMouseEvents), qPrintable(c.name));

        if (c.visible) {
            /* ③ 宽度关系式（字体度量式，不是像素阈值——#487 的纪律）：
                  两句在本套件环境实测 156 / 198 px，视口 308 px，故不触发省略。 */
            QVERIFY2(hint->sizeHint().width() <= list->viewport()->width(),
                     qPrintable(QString("%1: hint needs %2 px, viewport only %3 px")
                                    .arg(c.name)
                                    .arg(hint->sizeHint().width())
                                    .arg(list->viewport()->width())));

            /* ④ 居中关系式：label 的父就是视口，`geometry()` 已是视口坐标系，
                  不需要坐标换算（换算正是这条判据最容易写错的地方）。 */
            const QPoint hintCenter = hint->geometry().center();
            const QPoint viewCenter = list->viewport()->rect().center();
            QVERIFY2(qAbs(hintCenter.x() - viewCenter.x()) <= 1
                         && qAbs(hintCenter.y() - viewCenter.y()) <= 1,
                     qPrintable(QString("%1: hint center (%2,%3) vs viewport center (%4,%5)")
                                    .arg(c.name)
                                    .arg(hintCenter.x())
                                    .arg(hintCenter.y())
                                    .arg(viewCenter.x())
                                    .arg(viewCenter.y())));
        }

        /* ⑤ 列表非空 ⇒ 一律隐藏。档 1 完全可能与满列表共存——`Open files` 与拖入
              都不写 `mMusicDirectory`，用户可以是「没配曲库根但有 20 首」。少了这条，
              文案会叠在行上，而这正是「档位只看配置层」最容易漏掉的反面。 */
        fake.state.playlist = QStringList() << QStringLiteral("Only Track");
        inject(w.get(), &fake);
        QTest::qWait(20);
        QCOMPARE(list->count(), 1);
        QVERIFY2(!hint->isVisible(),
                 qPrintable(QString("%1: hint must hide once the list has rows").arg(c.name)));

        w->close();
    }
}

// ============ T 区 ============

void AppUiTests::t1_play_click_sends_playpause()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QTest::mouseClick(btnOf(w.get(), "btn_play"), Qt::LeftButton);
    QCOMPARE(fake.countOf("playPause"), 1);

    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Playing);
    fake.state.subtitle    = "NOW PLAYING";
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), true);
}

void AppUiTests::t2_pause_click_unchecks_but_keeps_subtitle()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Playing);
    fake.state.subtitle    = "NOW PLAYING";
    inject(w.get(), &fake);
    QTest::mouseClick(btnOf(w.get(), "btn_play"), Qt::LeftButton);
    QCOMPARE(fake.countOf("playPause"), 1);

    fake.state.playerState = static_cast<int>(soundbridge::PlayerState::Paused);
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), false);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("NOW PLAYING"));
}

void AppUiTests::t3_empty_list_transport_clicks_no_change()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow               = w.get();
    const int baselineTopLevel = topLevelCount();

    QTest::mouseClick(btnOf(w.get(), "btn_previous"), Qt::LeftButton);
    QTest::mouseClick(btnOf(w.get(), "btn_next"), Qt::LeftButton);
    QTest::mouseClick(btnOf(w.get(), "btn_play"), Qt::LeftButton);
    QCOMPARE(fake.countOf("previousTrack"), 1);
    QCOMPARE(fake.countOf("nextTrack"), 1);
    QCOMPARE(fake.countOf("playPause"), 1);
    /* 命令已下发但状态未被替身改变：无曲目变化、无弹窗。 */
    QCOMPARE(fake.state.currentTrackIndex, -1);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingTitle")->text(), QString("—"));
    QCOMPARE(topLevelCount(), baselineTopLevel);
}

void AppUiTests::t4_three_next_clicks_recorded()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    for (int i = 0; i < 3; ++i) {
        QTest::mouseClick(btnOf(w.get(), "btn_next"), Qt::LeftButton);
    }
    QCOMPARE(fake.countOf("nextTrack"), 3);
    QVERIFY(w->isVisible()); /* 进程存活、窗口在（不崩溃） */
}

void AppUiTests::t5_mode_button_tooltip_cycle()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    const QStringList expected
        = { "Playback mode: Loop", "Playback mode: Random", "Playback mode: Single Once",
            "Playback mode: Single Loop", "Playback mode: Sequential" };
    QPushButton *mode = btnOf(w.get(), "btn_mode");
    for (const QString &tip : expected) {
        QTest::mouseClick(mode, Qt::LeftButton);
        inject(w.get(), &fake);
        QCOMPARE(mode->toolTip(), tip);
    }
    /* 5 次点击回到起点（§4.4 顺序）。 */
    QCOMPARE(fake.state.playbackMode, static_cast<int>(soundbridge::PlaybackMode::Sequential));
}

void AppUiTests::t6_mode_and_autoskip_survive_restart()
{
    FakeCommandPort fake1;
    {
        std::unique_ptr<MainWindow> w1(makeWindow(&fake1));
        w1->show();
        QTest::qWait(30);
        QTest::mouseClick(btnOf(w1.get(), "btn_mode"), Qt::LeftButton);
        w1->findChild<QCheckBox *>("mAutoSkipCheck")
            ->click(); /* 几何无关激活（Linux runner 字体度量下中心点击会脱靶） */
        QCOMPARE(fake1.state.playbackMode, static_cast<int>(soundbridge::PlaybackMode::Loop));
        QCOMPARE(fake1.state.autoSkipOnError, false);
        w1->close(); /* closeEvent 落盘（§6.1） */
    }

    FakeCommandPort fake2;
    std::unique_ptr<MainWindow> w2(makeWindow(&fake2));
    m_lastWindow = w2.get();
    QCOMPARE(fake2.countOf("setPlaybackMode"), 1);
    QCOMPARE(fake2.lastArgOf("setPlaybackMode"),
             QString::number(static_cast<int>(soundbridge::PlaybackMode::Loop)));
    QCOMPARE(fake2.countOf("setAutoSkipOnError"), 1);
    QCOMPARE(fake2.state.autoSkipOnError, false);
    QCOMPARE(w2->findChild<QCheckBox *>("mAutoSkipCheck")->isChecked(), false);
}

void AppUiTests::t7_autoskip_single_call_discipline()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    /* 构造期 restoreWindowState 调过一次（ini 默认 true）。 */
    QCOMPARE(fake.countOf("setAutoSkipOnError"), 1);

    w->show();
    QTest::qWait(30);
    w->findChild<QCheckBox *>("mAutoSkipCheck")
        ->click(); /* 几何无关激活（Linux runner 字体度量下中心点击会脱靶） */
    QCOMPARE(fake.countOf("setAutoSkipOnError"), 2);

    /* SDK 回写同值（blockSignals 守卫）：不产生第二次 setAutoSkipOnError。 */
    inject(w.get(), &fake);
    QCOMPARE(fake.countOf("setAutoSkipOnError"), 2);
}

// ============ E 区 ============

void AppUiTests::e1_autoskip_error_logs_trace_and_no_modal()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow               = w.get();
    const int baselineTopLevel = topLevelCount();

    fake.emitError(static_cast<int>(soundbridge::ErrorCode::ExtractorInitFailed), "detail", 0,
                   "bad.wav", "trace-e1", true);
    QCOMPARE(topLevelCount(), baselineTopLevel); /* autoSkip 开：无弹窗 */
    QVERIFY(waitForLogText("auto-skip error trace=trace-e1"));
}

void AppUiTests::e2_message_box_fields_and_stopped_subtitle()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    /* 文案半边（纯函数）：六个字段齐全。呈现半边永久人工（§9.7.5）。 */
    const QString text = MainWindow::buildErrorMessageBoxText(
        static_cast<int>(soundbridge::ErrorCode::FileOpenFailed), "detail-x", 7, "C:/music/x.wav",
        "t-9");
    QVERIFY2(text.startsWith("Message: "), qPrintable(text));
    QVERIFY(text.contains("Module: "));
    QVERIFY(text.contains("Severity: "));
    QVERIFY(text.contains("Action: "));
    QVERIFY(text.contains("Index: 7"));
    QVERIFY(text.contains("File: C:/music/x.wav"));
    QVERIFY(text.contains("Trace: t-9"));

    /* subtitle 半边：autoSkip 关的后缀文案。 */
    fake.state.subtitle = "FILE IS DAMAGED - CANNOT PLAY - STOPPED";
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(),
             QString("FILE IS DAMAGED - CANNOT PLAY - STOPPED"));
}

void AppUiTests::e3_recoverable_error_carries_position()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    const QString subtitle = PlayerController::composeErrorSubtitle(
        soundbridge::ErrorCode::DataTruncated, true, 3000, 0, QString(), QString());
    QCOMPARE(subtitle, QString("FILE MAY BE INCOMPLETE AT 00:03 - SKIPPED"));

    // 规则 1 的合取项 action != None（§5.2 2026-12-14 注）：PlayerNoCurrent 的
    // recoverable 为 true 但 action 为 None，即使用户位置残留也不得拼位置。
    const QString noPosition = PlayerController::composeErrorSubtitle(
        soundbridge::ErrorCode::PlayerNoCurrent, false, 5000, 0, QString(), QString());
    QCOMPARE(noPosition, QString("NO TRACK SELECTED"));
    QVERIFY2(!noPosition.contains(" AT "), qPrintable(noPosition));

    fake.state.subtitle = subtitle;
    inject(w.get(), &fake);
    QVERIFY(w->findChild<QLabel *>("mNowPlayingSubtitle")->text().contains(" AT 00:03"));
}

void AppUiTests::e4_unrecoverable_codes_never_carry_position()
{
    for (const int codeValue : kUnrecoverableCodes) {
        const QString subtitle = PlayerController::composeErrorSubtitle(
            static_cast<soundbridge::ErrorCode>(codeValue), true, 5000, 0, QString(), QString());
        QVERIFY2(!subtitle.contains(" AT "),
                 qPrintable(QString("code %1: %2").arg(codeValue).arg(subtitle)));
    }
}

void AppUiTests::e5_batch_summary_is_uppercase_detail_only()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    const QString subtitle
        = PlayerController::composeErrorSubtitle(soundbridge::ErrorCode::ExtractorUnsupported, true,
                                                 0, -1, "3 files cannot be played", QString());
    QCOMPARE(subtitle, QString("3 FILES CANNOT BE PLAYED"));

    fake.state.subtitle = subtitle;
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(),
             QString("3 FILES CANNOT BE PLAYED"));
}

void AppUiTests::e6_reason_texts_are_distinct_and_exact()
{
    QSet<QString> distinct;
    QMapIterator<int, QString> it(kReasonTexts);
    while (it.hasNext()) {
        it.next();
        const QString actual
            = PlayerController::errorReasonText(static_cast<soundbridge::ErrorCode>(it.key()));
        QCOMPARE(actual, it.value());
        distinct.insert(actual);
    }
    QCOMPARE(distinct.size(), 10);

    // 4 个零上报枚举值共用 PLAYBACK ERROR，且与 9 条可达文案两两不同。
    QCOMPARE(PlayerController::errorReasonText(soundbridge::ErrorCode::ResampleInitFailed),
             QString("PLAYBACK ERROR"));
    QCOMPARE(PlayerController::errorReasonText(soundbridge::ErrorCode::ResampleFailed),
             QString("PLAYBACK ERROR"));
    QCOMPARE(PlayerController::errorReasonText(soundbridge::ErrorCode::PlaylistEmpty),
             QString("PLAYBACK ERROR"));
    QCOMPARE(PlayerController::errorReasonText(soundbridge::ErrorCode::Unknown),
             QString("PLAYBACK ERROR"));
    QVERIFY(!distinct.contains(QString()));
    // Ok 不是错误：不产出文案（规格注记登记的例外）。
    QCOMPARE(PlayerController::errorReasonText(soundbridge::ErrorCode::Ok), QString());
}

void AppUiTests::e7_error_subtitle_restored_after_next_track()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    fake.state.playlist          = (QStringList() << "Bad" << "Next");
    fake.state.trackIds          = (QStringList() << "id-bad" << "id-next");
    fake.state.currentTrackIndex = 0;
    fake.state.subtitle          = "FORMAT NOT SUPPORTED - SKIPPED";
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(),
             QString("FORMAT NOT SUPPORTED - SKIPPED"));

    fake.state.currentTrackIndex = 1;
    fake.state.subtitle          = "IDLE";
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Stopped);
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("IDLE"));
}

// ============ P 区 ============

void AppUiTests::p1_first_run_window_size_and_centering()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QCOMPARE(w->size(), QSize(1200, 720));
    QScreen *screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);
    const QRect area = screen->availableGeometry();
    /* restoreWindowState 用 rect().center()：QRect::center() 是整型除法取整，
       期望值必须用同一公式，不能手算 600/360。 */
    const QRect initialRect(QPoint(0, 0), QSize(1200, 720));
    QCOMPARE(w->geometry().topLeft(), area.center() - initialRect.center());
}

void AppUiTests::p2_geometry_mode_autoskip_roundtrip()
{
    FakeCommandPort fake1;
    {
        std::unique_ptr<MainWindow> w1(makeWindow(&fake1));
        w1->show();
        QTest::qWait(30);
        w1->resize(1100, 720);
        QTest::mouseClick(btnOf(w1.get(), "btn_mode"), Qt::LeftButton);
        w1->findChild<QCheckBox *>("mAutoSkipCheck")
            ->click(); /* 几何无关激活（Linux runner 字体度量下中心点击会脱靶） */
        w1->close();
    }

    FakeCommandPort fake2;
    std::unique_ptr<MainWindow> w2(makeWindow(&fake2));
    m_lastWindow = w2.get();
    w2->show();
    QTest::qWait(30);
    /* 三项均恢复（UI-P2）。 */
    QCOMPARE(w2->size(), QSize(1100, 720));
    QCOMPARE(fake2.lastArgOf("setPlaybackMode"),
             QString::number(static_cast<int>(soundbridge::PlaybackMode::Loop)));
    QCOMPARE(fake2.state.autoSkipOnError, false);
}

void AppUiTests::p3_illegal_mode_falls_back_and_rewrites()
{
    seedIni("playback/mode", 99);

    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QCOMPARE(fake.countOf("setPlaybackMode"), 1);
    QCOMPARE(fake.lastArgOf("setPlaybackMode"),
             QString::number(static_cast<int>(soundbridge::PlaybackMode::Sequential)));

    QSettings settings;
    QCOMPARE(settings.value("playback/mode").toInt(),
             static_cast<int>(soundbridge::PlaybackMode::Sequential));
}

void AppUiTests::p5_settings_key_set_is_exact()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    w->close(); /* closeEvent → persistWindowState 写全部键 */

    const QStringList allKeys = QSettings().allKeys();
    const QSet<QString> keys(allKeys.cbegin(), allKeys.cend());
    const QSet<QString> expected = {
        "window/geometry", "window/maximized", "playback/auto_skip_on_error", "playback/mode",
        "playback/volume", "playback/muted",   "library/favorites",
    };
    QCOMPARE(keys, expected);
}

void AppUiTests::p6_minimum_size_no_overlap_and_scrollable()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QStringList rows;
    for (int i = 0; i < 100; ++i) {
        rows.append(QString("Track %1").arg(i, 3, 10, QLatin1Char('0')));
    }
    fake.state.playlist          = rows;
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    w->resize(960, 540);
    w->show();
    QTest::qWait(80);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QSlider *slider   = w->findChild<QSlider *>("mDurationSlider");
    QVERIFY(list->verticalScrollBar()->isVisible());
    QCOMPARE(list->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);

    const QRect frame       = w->rect();
    const auto insideWindow = [&w, &frame](QWidget *widget) {
        const QPoint topLeft = widget->mapTo(w.get(), QPoint(0, 0));
        return frame.contains(topLeft)
            && frame.contains(topLeft + QPoint(widget->width(), widget->height()));
    };
    QVERIFY(insideWindow(list));
    QVERIFY(insideWindow(slider));
    QVERIFY(insideWindow(btnOf(w.get(), "btn_play")));
    QVERIFY(insideWindow(btnOf(w.get(), "btn_volume")));
    /* §8.10：第 8 个按钮（btn_add）在 960×540 下不得裁切——UI-V2 复验。 */
    QVERIFY(insideWindow(btnOf(w.get(), "btn_add")));
    QVERIFY(insideWindow(w->findChild<QLabel *>("mDurationLabel")));

    /* 两栏不重叠。 */
    const QRect listRect(list->mapTo(w.get(), QPoint(0, 0)), list->size());
    const QRect sliderRect(slider->mapTo(w.get(), QPoint(0, 0)), slider->size());
    QVERIFY2(!listRect.intersects(sliderRect), "left column and right column overlap");
}

// ============ V 区 ============

void AppUiTests::v1_two_columns_ordered_and_visible()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(50);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QSlider *slider   = w->findChild<QSlider *>("mDurationSlider");
    QVERIFY(list->isVisible());
    QVERIFY(slider->isVisible());
    QVERIFY(list->mapTo(w.get(), QPoint(0, 0)).x() < slider->mapTo(w.get(), QPoint(0, 0)).x());
    QLabel *position = w->findChild<QLabel *>("mPositionLabel");
    QLabel *duration = w->findChild<QLabel *>("mDurationLabel");
    QVERIFY(position->isVisible());
    QVERIFY(duration->isVisible());
    QVERIFY(position->mapTo(w.get(), QPoint(0, 0)).x()
            < duration->mapTo(w.get(), QPoint(0, 0)).x());
}

void AppUiTests::v2_minimum_size_scrollbar_and_bounds()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QStringList rows;
    for (int i = 0; i < 100; ++i) {
        rows.append(QString("Track %1").arg(i, 3, 10, QLatin1Char('0')));
    }
    fake.state.playlist          = rows;
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    w->resize(960, 540);
    w->show();
    QTest::qWait(80);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(list->verticalScrollBar()->isVisible());
    /* 滚动条可读性（§7 更正五第 2 条）：8 px 只有在 qss 真的匹配上时才成立——
       选择器落空会退回 Qt 默认宽度，肉眼在深色底上仍看不出「还剩多少」。 */
    {
        StyleSheetScope styled(qssText());
        QCOMPARE(list->verticalScrollBar()->width(), 8);
    }
    const QRect frame = w->rect();
    const QRect listRect(list->mapTo(w.get(), QPoint(0, 0)), list->size());
    QVERIFY(frame.contains(listRect)); /* 列表完整落在最小窗口内 */

    /* 搜索行（§8.15 的 `mSearchEdit` / §8.16 的 `btn_sort`）在最小尺寸下的几何：
       「零垂直增量」不是免检理由——搜索行吃掉的是**列表**高度，控件自己若被裁掉，
       列表反而更「完整」，上面那条断言看不出来。这里把三个量分别锁住：
       整行在窗口内、同一行内互不重叠、整行在列表之上且不压列表。 */
    QLineEdit *search = w->findChild<QLineEdit *>("mSearchEdit");
    QPushButton *sort = w->findChild<QPushButton *>("btn_sort");
    QVERIFY(search != nullptr && sort != nullptr);
    QVERIFY(search->isVisible() && sort->isVisible());
    const QRect searchRect(search->mapTo(w.get(), QPoint(0, 0)), search->size());
    const QRect sortRect(sort->mapTo(w.get(), QPoint(0, 0)), sort->size());
    QVERIFY2(frame.contains(searchRect),
             qPrintable(QString("search box clipped: %1x%2+%3+%4 in %5x%6")
                            .arg(searchRect.width())
                            .arg(searchRect.height())
                            .arg(searchRect.x())
                            .arg(searchRect.y())
                            .arg(frame.width())
                            .arg(frame.height())));
    QVERIFY2(frame.contains(sortRect),
             qPrintable(QString("sort button clipped: %1x%2+%3+%4 in %5x%6")
                            .arg(sortRect.width())
                            .arg(sortRect.height())
                            .arg(sortRect.x())
                            .arg(sortRect.y())
                            .arg(frame.width())
                            .arg(frame.height())));
    /* 同一行：竖向区间相交即可（两者高度不必相等），横向不得相交。 */
    QVERIFY2(searchRect.top() <= sortRect.bottom() && sortRect.top() <= searchRect.bottom(),
             "search box and sort button must share one row");
    QVERIFY2(!searchRect.intersects(sortRect), "search box and sort button overlap");
    /* `btn_sort` 在右端：它的右边缘不得落在搜索框内。 */
    QVERIFY2(sortRect.right() >= searchRect.right(),
             "sort button must sit right of the search box");
    /* 整行在列表之上，且不与列表相交（否则「无重叠」不成立）。 */
    QVERIFY2(searchRect.bottom() <= listRect.top(), "search row must sit above the list");
    QVERIFY2(!searchRect.intersects(listRect) && !sortRect.intersects(listRect),
             "search row must not overlap the list");

    /* 同时也是「这真的是最小尺寸」的自检：若新增控件把布局最小尺寸顶过 960×540，
       `resize` 会被夹住，上面所有 contains 断言就会在**更大的窗口**里通过——
       那就成了用「窗口没缩到位」证明「缩到位也没裁切」。 */
    QVERIFY2(frame.width() == 960 && frame.height() == 540,
             qPrintable(QString("window clamped to %1x%2 by minimum size")
                            .arg(frame.width())
                            .arg(frame.height())));
}

void AppUiTests::v4_state_channels_pairwise_distinct()
{
    /* 半自动口径（§9.7.2 注记 / §7 更正五）：判通道三元组 (背景, 竖条, 字重)，
       不判「三种状态色两两不同」——选中与播放中共用背景是设计，不是回归。 */
    const MainWindow::ListRowStyle none          = MainWindow::listRowStyle(false, false, false);
    const MainWindow::ListRowStyle hover         = MainWindow::listRowStyle(true, false, false);
    const MainWindow::ListRowStyle select        = MainWindow::listRowStyle(false, true, false);
    const MainWindow::ListRowStyle playing       = MainWindow::listRowStyle(false, false, true);
    const MainWindow::ListRowStyle selectPlaying = MainWindow::listRowStyle(false, true, true);

    /* ① 无状态不画任何东西；hover 只动背景（不改字重、不出竖条）。 */
    QVERIFY(!none.paintBackground);
    QVERIFY(hover.paintBackground && !hover.paintBar && !hover.boldText);

    /* ② 选中与 hover 的背景必须不同——这是两个状态唯一的分野。 */
    QVERIFY(hover.background != select.background);

    /* ③ 播放中的两项原文证据（背景变化 + 竖条）都在，字重是第三项。 */
    QVERIFY(playing.paintBackground && playing.paintBar && playing.boldText);
    QVERIFY(!select.paintBar && !select.boldText);

    /* ④ 选中与播放中叠加：播放通道不因叠加而消失（§3.2 同处一行两种标记都要可见）。 */
    QVERIFY(selectPlaying.paintBar && selectPlaying.boldText);
    QVERIFY(selectPlaying.background == playing.background);

    /* ⑤ 三态两两可区分：按三元组判等，任两者不得三通道全同。 */
    auto sameTriple = [](const MainWindow::ListRowStyle &a, const MainWindow::ListRowStyle &b) {
        return a.background == b.background && a.paintBackground == b.paintBackground
            && a.paintBar == b.paintBar && a.boldText == b.boldText;
    };
    QVERIFY(!sameTriple(hover, select));
    QVERIFY(!sameTriple(hover, playing));
    QVERIFY(!sameTriple(select, playing));

    /* ⑥ hover 与任一状态的叠加都不得退化成该状态本身之外的样子：hover+选中 = 选中，
       hover+播放中 = 播放中（hover 只在「什么都没有」时提供反馈）。 */
    QVERIFY(sameTriple(MainWindow::listRowStyle(true, true, false), select));
    QVERIFY(sameTriple(MainWindow::listRowStyle(true, false, true), playing));

    /* ---- 渲染实证：直接调委托绘制同一行，三态在像素上两两不同 ----
       不走真实光标：本环境（锁屏会话）无法注入鼠标，`QTest::mouseMove` 也不产生
       `State_MouseOver`（2026-12-06 归因实验：连 `::item:hover` 背景都不上色）。
       因此把状态注入 `QStyleOptionViewItem` 后调 `itemDelegate()->paint()`——
       委托的判定式与生产完全同一条路径，只是状态来源不同。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    fake.state.playlist.clear();
    fake.state.playlist << "Track" << "Track" << "Track"; /* 同文本，排除字串差异干扰取色 */
    fake.state.currentTrackIndex = 0; /* 第 0 行 = 播放中 */
    inject(w.get(), &fake);
    w->resize(1200, 720);
    w->show();
    QTest::qWait(80);

    StyleSheetScope styled(qssText());
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(list != nullptr);

    QFont rowFont = list->font();
    rowFont.setPixelSize(16);
    rowFont.setWeight(QFont::Medium);

    auto paintRow = [&](int rowIndex, QStyle::State extra) {
        QPixmap canvas(list->viewport()->size());
        canvas.fill(QColor(37, 36, 42)); /* qss 的 QWidget 底色，委托直接叠在其上 */
        QPainter painter(&canvas);
        QStyleOptionViewItem opt;
        opt.initFrom(list);
        opt.rect  = list->visualItemRect(list->item(rowIndex));
        opt.font  = rowFont;
        opt.state = QStyle::State_Enabled | extra;
        list->itemDelegate()->paint(&painter, opt, list->model()->index(rowIndex, 0));
        painter.end();
        return canvas.toImage();
    };

    auto bgPoint = [&](int rowIndex) {
        const QRect r = list->visualItemRect(list->item(rowIndex));
        return QPoint(r.right() - 8, r.center().y()); /* 行右侧空白，避开文字 */
    };
    auto bgOf = [](const QImage &img, const QPoint &pt) { return img.pixelColor(pt); };

    const QImage plainImg   = paintRow(1, QStyle::State_None);
    const QImage hoverImg   = paintRow(1, QStyle::State_MouseOver);
    const QImage selectImg  = paintRow(1, QStyle::State_Selected);
    const QImage playingImg = paintRow(0, QStyle::State_None);

    const QColor plainPixel  = bgOf(plainImg, bgPoint(1));
    const QColor hoverPixel  = bgOf(hoverImg, bgPoint(1));
    const QColor selectPixel = bgOf(selectImg, bgPoint(1));
    QVERIFY2(hoverPixel != plainPixel, "hover 未改变背景");
    QVERIFY2(selectPixel != plainPixel, "选中未改变背景");
    QVERIFY2(selectPixel != hoverPixel, "选中与 hover 背景相同");

    /* 灰度化后仍需可辨（§3.2 注记：不靠「色相差异」单独成立）。 */
    QVERIFY2(hoverPixel.lightness() != plainPixel.lightness(), "hover 与常态明度相同");
    QVERIFY2(selectPixel.lightness() != hoverPixel.lightness(), "选中与 hover 明度相同");

    /* 播放行：强调背景 + 左侧竖条。竖条与**同一行**的背景比，才判得出它在不在。 */
    const QRect playRect = list->visualItemRect(list->item(0));
    const QPoint barPoint(playRect.left() + 1, playRect.center().y());
    /* 竖条要跟**同一行**的背景比：跟常态行比会被「播放行背景已变」这条通过，判不出竖条在不在。 */
    QVERIFY2(playingImg.pixelColor(barPoint) != bgOf(playingImg, bgPoint(0)), "播放行竖条未出现");
    QVERIFY2(bgOf(playingImg, bgPoint(0)) != plainPixel, "播放行背景未变化");

    /* 字重是播放中的第三项证据，但不在此判：离屏平台（CI 与 ctest 都用
       QT_QPA_PLATFORM=offscreen）的字体引擎不合成粗体，着墨像素数与常规字重相同——
       2026-12-06 实测该判据会假红。字重由 ① 的 boldText 断言覆盖，渲染效果归目视。 */
}

void AppUiTests::v5_every_transport_button_has_qss_icon()
{
    const QStringList names = { "btn_previous", "btn_play", "btn_next",  "btn_favorite",
                                "btn_mode",     "btn_menu", "btn_volume" };
    const QString qss       = qssText();
    QVERIFY(!qss.isEmpty());
    for (const QString &name : names) {
        QVERIFY2(qss.contains(QString("QPushButton#%1").arg(name)),
                 qPrintable(QString("missing qss rule for %1").arg(name)));
    }
    QVERIFY(qss.contains("border-image"));
}

void AppUiTests::v6_qss_selectors_stay_within_anchors()
{
    const QString qss = qssText();
    QVERIFY(!qss.isEmpty());

    /* ① 每个 id 选择器都必须是 §1.3 锚点。 */
    QRegularExpression idPattern("#([A-Za-z_][A-Za-z0-9_]*)");
    QRegularExpressionMatchIterator it = idPattern.globalMatch(qss);
    QSet<QString> ids;
    while (it.hasNext()) {
        ids.insert(it.next().captured(1));
    }
    const QSet<QString> anchors(kAnchors.cbegin(), kAnchors.cend());
    QVERIFY2((ids - anchors).isEmpty(),
             qPrintable("selectors outside anchors: "
                        + QStringList((ids - anchors).values()).join(", ")));

    /* ② mListMask 已随死代码删除作废（§7 更正四），不得回流。 */
    QVERIFY(!qss.contains("listMask"));
    /* ③ 已知拼写错误不得回流（§UI-V6 现状偏差记录）。 */
    QVERIFY(!qss.contains("QListWidgetlistWidget"));
    /* ④ 子控件伪元素必须双冒号。 */
    QRegularExpression singleColon("(?<!:):(handle|sub-page|add-line|sub-line)\\b");
    QVERIFY2(!singleColon.match(qss).hasMatch(), "single-colon pseudo element found");

    /* ⑤ 全部锚点都落在实际窗口树里（§1.3 增补后 34 个）。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    for (const QString &anchor : kAnchors) {
        QVERIFY2(w->findChild<QObject *>(anchor.toUtf8().constData()) != nullptr,
                 qPrintable(QString("anchor missing in window: %1").arg(anchor)));
    }

    /* ⑥ 样式来源唯一（§7 更正五第 3 条）：除 main.cpp 的装载点外，app 层不得出现
       运行期 setStyleSheet——它绕过 qss，选择器约束与锚点扫描都管不到。 */
    QDirIterator sources(QString(SB_APP_SOURCE_DIR), { "*.cpp", "*.h" }, QDir::Files);
    while (sources.hasNext()) {
        const QString path = sources.next();
        if (path.endsWith("/main.cpp")) {
            continue; /* 唯一合法装载点：qApp->setStyleSheet(styleSheet)。 */
        }
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString text = QString::fromUtf8(file.readAll());
        /* 判「调用」而不是「出现该词」：注释里提到 setStyleSheet 不违规（规格 §7
           更正五写的就是 `setStyleSheet(` 这个调用形态）。 */
        QVERIFY2(!text.contains("setStyleSheet("),
                 qPrintable(QString("runtime setStyleSheet in %1").arg(path)));
    }
}

void AppUiTests::v7_qrc_files_exist_on_disk()
{
    QFile qrc(QString(SB_APP_SOURCE_DIR) + "/res.qrc");
    QVERIFY(qrc.open(QIODevice::ReadOnly | QIODevice::Text));
    QXmlStreamReader xml(&qrc);
    QStringList files;
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::StartElement
            && xml.name() == QLatin1String("file")) {
            files.append(xml.readElementText());
        }
    }
    QVERIFY(!files.isEmpty());
    for (const QString &relative : files) {
        QVERIFY2(QFileInfo(QString(SB_APP_SOURCE_DIR) + "/" + relative).exists(),
                 qPrintable(QString("qrc file missing on disk: %1").arg(relative)));
    }
}

void AppUiTests::v9_popup_geometry_within_bounds_and_off_anchor()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(50);

    QScreen *screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);
    const QRect area = screen->availableGeometry();

    auto checkPopup = [&](VolumePopup *popup) {
        QVERIFY(popup != nullptr && popup->isVisible());
        const QRect global(popup->mapToGlobal(QPoint(0, 0)), popup->size());
        QVERIFY2(area.contains(global), "popup escapes available geometry");
        QWidget *anchor = btnOf(w.get(), "btn_volume");
        const QRect anchorGlobal(anchor->mapToGlobal(QPoint(0, 0)), anchor->size());
        QVERIFY2(!global.intersects(anchorGlobal), "popup covers its anchor button");
    };

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    VolumePopup *popup = w->findChild<VolumePopup *>("mVolumePopup");
    checkPopup(popup);
    QTest::keyClick(popup, Qt::Key_Escape);
    QTest::qWait(20);
    QVERIFY(!popup->isVisible());

    /* 960×540 复跑（UI-V9 判定列）。 */
    w->resize(960, 540);
    QTest::qWait(30);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    checkPopup(popup);
    popup->hide();
    QTest::qWait(20);
}

void AppUiTests::v10_popup_flags_esc_and_focus_return()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(50);

    VolumePopup *volume  = w->findChild<VolumePopup *>("mVolumePopup");
    PlaylistPopup *panel = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QVERIFY(volume->windowFlags().testFlag(Qt::Popup));
    QVERIFY(panel->windowFlags().testFlag(Qt::Popup));

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    QVERIFY(volume->isVisible());
    QTest::keyClick(volume, Qt::Key_Escape);
    QTest::qWait(50);
    QVERIFY(!volume->isVisible());
    /* 关闭后焦点回到触发按钮（ADR 0015 / UI-V10）。offscreen 无活动窗口，
       用窗口内焦点链（QWidget::focusWidget）而不是 QApplication 全局焦点。 */
    QCOMPARE(w->focusWidget(), static_cast<QWidget *>(btnOf(w.get(), "btn_volume")));
}

void AppUiTests::v11_popup_placement_pure_and_initial_focus()
{
    /* 纯定位算式（§8.7）：只吃矩形与尺寸，不碰 QWidget / QScreen。 */
    const QRect area(0, 0, 1920, 1080);
    const QSize panel(200, 130);

    /* 上方放得下：水平居中、贴在锚点上方 gap 处、不翻转。 */
    PopupPlacement above = placeNearAnchor(QRect(900, 600, 100, 40), area, panel, 8);
    QCOMPARE(above.topLeft, QPoint(850, 462));
    QCOMPARE(above.flippedBelow, false);

    /* 上方放不下：翻到锚点下方。 */
    PopupPlacement flipped = placeNearAnchor(QRect(900, 100, 100, 40), area, panel, 8);
    QCOMPARE(flipped.topLeft, QPoint(850, 148));
    QCOMPARE(flipped.flippedBelow, true);

    /* 水平钳制：右侧越界拉回可用区域，左侧越界贴左。 */
    QCOMPARE(placeNearAnchor(QRect(1880, 600, 100, 40), area, panel, 8).topLeft, QPoint(1719, 462));
    QCOMPARE(placeNearAnchor(QRect(-50, 600, 100, 40), area, panel, 8).topLeft, QPoint(0, 462));

    /* 垂直钳制：翻到下方后底部越界，拉回到可用区域底边。 */
    const QRect shortArea(0, 0, 300, 200);
    PopupPlacement clamped = placeNearAnchor(QRect(0, 100, 100, 40), shortArea, panel, 8);
    QCOMPARE(clamped.topLeft, QPoint(0, 69));
    QCOMPARE(clamped.flippedBelow, true);

    /* 可用高度适配：上下较大一侧够用则取首选高度，不足则压缩，但不低于下限。 */
    QCOMPARE(fitPopupHeight(QRect(900, 600, 100, 40), area, 260, 120, 8), 260);
    QCOMPARE(fitPopupHeight(QRect(100, 10, 100, 40), QRect(0, 0, 300, 300), 260, 120, 8), 241);
    QCOMPARE(fitPopupHeight(QRect(100, 10, 100, 40), QRect(0, 0, 300, 100), 260, 120, 8), 120);
    QCOMPARE(fitPopupHeight(QRect(100, 10, 100, 40), QRect(0, 0, 300, 100), 56, 120, 8), 56);

    /* 初始焦点钩子：四个浮层打开后焦点落在各自的初始控件，而不是被底座收回自身。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    VolumePopup *volume       = w->findChild<VolumePopup *>("mVolumePopup");
    PlaylistPopup *panelPopup = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QWidget *addPopup         = w->findChild<QWidget *>("mAddPopup");
    QWidget *urlPopup         = w->findChild<QWidget *>("mUrlPopup");
    QVERIFY(volume != nullptr && panelPopup != nullptr && addPopup != nullptr
            && urlPopup != nullptr);

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    QCOMPARE(volume->focusWidget(),
             static_cast<QWidget *>(volume->findChild<QWidget *>("mVolumeSlider")));
    volume->hide();
    QTest::qWait(20);

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    QCOMPARE(panelPopup->focusWidget(),
             static_cast<QWidget *>(panelPopup->findChild<QWidget *>("mPanelList")));
    panelPopup->hide();
    QTest::qWait(20);

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_add_clicked"));
    QCOMPARE(addPopup->focusWidget(), static_cast<QWidget *>(btnOf(w.get(), "btn_addFiles")));
    addPopup->hide();
    QTest::qWait(20);

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QCOMPARE(urlPopup->focusWidget(),
             static_cast<QWidget *>(urlPopup->findChild<QWidget *>("mUrlEdit")));
    urlPopup->hide();
    QTest::qWait(20);
}

// ============ F 区 ============

void AppUiTests::f1_favorite_checkable_and_two_qss_branches()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QPushButton *favorite = btnOf(w.get(), "btn_favorite");
    QVERIFY(favorite->isCheckable());
    const QString qss = qssText();
    QVERIFY(qss.contains("QPushButton#btn_favorite")); /* 默认分支 */
    QVERIFY(qss.contains("QPushButton#btn_favorite:checked")); /* 已收藏分支 */
    QVERIFY(qss.contains("btn_favorite_no.png"));
    QVERIFY(qss.contains("btn_favorite_yes.png"));
}

void AppUiTests::f2_favorite_survives_restart()
{
    FakeCommandPort fake1;
    {
        std::unique_ptr<MainWindow> w1(makeWindow(&fake1));
        w1->show();
        QTest::qWait(30);
        fake1.state.playlist          = (QStringList() << "Track A");
        fake1.state.trackIds          = (QStringList() << "track-a");
        fake1.state.currentTrackIndex = 0;
        inject(w1.get(), &fake1);
        QVERIFY(btnOf(w1.get(), "btn_favorite")->isEnabled());
        QTest::mouseClick(btnOf(w1.get(), "btn_favorite"), Qt::LeftButton);
        QCOMPARE(btnOf(w1.get(), "btn_favorite")->isChecked(), true);
        QSettings settings;
        QVERIFY(settings.value("library/favorites").toStringList().contains("track-a"));
        w1->close();
    }

    FakeCommandPort fake2;
    std::unique_ptr<MainWindow> w2(makeWindow(&fake2));
    m_lastWindow                  = w2.get();
    fake2.state.playlist          = (QStringList() << "Track A");
    fake2.state.trackIds          = (QStringList() << "track-a");
    fake2.state.currentTrackIndex = 0;
    inject(w2.get(), &fake2);
    QCOMPARE(btnOf(w2.get(), "btn_favorite")->isChecked(), true);
}

void AppUiTests::f3_favorite_marker_follows_track_switch()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.trackIds          = (QStringList() << "id-a" << "id-b");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QTest::mouseClick(btnOf(w.get(), "btn_favorite"), Qt::LeftButton);
    QCOMPARE(btnOf(w.get(), "btn_favorite")->isChecked(), true);

    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_favorite")->isChecked(), false);

    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_favorite")->isChecked(), true);
}

void AppUiTests::f4_empty_id_disables_and_does_not_write()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    /* 无当前曲目（index -1）：禁用 + 未勾选。 */
    QVERIFY(!btnOf(w.get(), "btn_favorite")->isEnabled());
    QVERIFY(!btnOf(w.get(), "btn_favorite")->isChecked());

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_favorite_clicked"));
    QSettings settings;
    QVERIFY(!settings.contains("library/favorites"));
}

// ============ VOL 区 ============

void AppUiTests::vol3_volume_persisted_and_restored()
{
    seedIni("playback/volume", 60);

    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QCOMPARE(fake.countOf("setVolume"), 1);
    QCOMPARE(fake.lastArgOf("setVolume"), QString("60"));
    QCOMPARE(btnOf(w.get(), "btn_volume")->toolTip(), QString("Volume: 60%"));

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    QCOMPARE(w->findChild<QSlider *>("mVolumeSlider")->value(), 60);
    w->findChild<VolumePopup *>("mVolumePopup")->hide();
    QTest::qWait(20);

    w->close();
    QCOMPARE(QSettings().value("playback/volume").toInt(), 60);
}

void AppUiTests::vol4_mute_toggle_keeps_volume_value()
{
    seedIni("playback/volume", 87);

    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    QCOMPARE(fake.countOf("setVolume"), 1);
    QCOMPARE(fake.lastArgOf("setVolume"), QString("87"));
    const int volumeCallsAtStart = fake.countOf("setVolume");
    const int mutedCallsAtStart = fake.countOf("setMuted"); /* 构造期 restoreWindowState 调过一次 */

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    QPushButton *mute = w->findChild<QPushButton *>("btn_mute");
    QVERIFY(mute != nullptr);
    mute->setChecked(true); /* mutedChanged(true) → persistVolumeState 立即写盘 */
    QTest::qWait(20);
    QCOMPARE(fake.countOf("setMuted"), mutedCallsAtStart + 1);
    QCOMPARE(fake.muted(), true);
    QCOMPARE(QSettings().value("playback/muted").toBool(), true);
    /* 静音全程不改音量。 */
    QCOMPARE(fake.countOf("setVolume"), volumeCallsAtStart);
    QCOMPARE(fake.volume(), 87);

    mute->setChecked(false);
    QTest::qWait(20);
    QCOMPARE(fake.countOf("setVolume"), volumeCallsAtStart);
    QCOMPARE(fake.countOf("setMuted"), mutedCallsAtStart + 2);
    QCOMPARE(QSettings().value("playback/muted").toBool(), false);
    QCOMPARE(QSettings().value("playback/volume").toInt(), 87);
}

// ============ M 区 ============

void AppUiTests::m1_menu_enabled_follows_playlist()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    QCOMPARE(btnOf(w.get(), "btn_menu")->isEnabled(), false);
    fake.state.playlist = (QStringList() << "A" << "B");
    inject(w.get(), &fake);
    QCOMPARE(btnOf(w.get(), "btn_menu")->isEnabled(), true);
}

void AppUiTests::m2_panel_rows_and_bold_current()
{
    /* `UI-M2`（§9.7.2 / §7 更正八第 1 条）：播放行的行装饰三元组（背景 / 竖条 /
       加粗）与主列表**同一行逐项相同**，非播放行三项皆无。三层断言 + 两条否证：
       ① 数据层：角色位与播放下标一致；
       ② 映射层：面板委托 `visualFor` 与主列表 `listRowStyle` 逐项相等；
       ③ 像素层：把面板委托 `paint()` 渲进 `QImage`，采样行左边界 +1 px。
       否证一（角色位逐行）：全量置假后再置真，列表缩短后不得留陈旧位；
       否证二（前景默认）：`foreground()` 必须是样式默认值——没有这条，
       「恢复 `setForeground`」这一变异不会变红。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(panelList != nullptr && panelList->isVisible());
    QCOMPARE(panelList->count(), w->findChild<QListWidget *>("mListWidget")->count());

    /* ① 数据层：只有播放行带角色位。 */
    for (int i = 0; i < panelList->count(); ++i) {
        QCOMPARE(panelList->item(i)->data(listrow::kRolePlaying).toBool(), i == 1);
    }

    /* ② 映射层：面板委托给播放行的三元组与主列表同一行逐项相等。 */
    const listrow::RowDelegate *panelDelegate
        = dynamic_cast<const listrow::RowDelegate *>(panelList->itemDelegate());
    QVERIFY(panelDelegate != nullptr);
    const listrow::RowVisual panelPlaying = panelDelegate->visualFor(false, false, true);
    QVERIFY(sameRowVisual(panelPlaying, listrow::rowVisual(false, false, true)));
    const MainWindow::ListRowStyle mainPlaying = MainWindow::listRowStyle(false, false, true);
    QCOMPARE(panelPlaying.paintBackground, mainPlaying.paintBackground);
    QCOMPARE(panelPlaying.background, mainPlaying.background);
    QCOMPARE(panelPlaying.paintBar, mainPlaying.paintBar);
    QCOMPARE(panelPlaying.bar, mainPlaying.bar);
    QCOMPARE(panelPlaying.boldText, mainPlaying.boldText);
    QVERIFY2(panelPlaying.paintBar && panelPlaying.boldText, "播放行缺竖条或加粗");

    /* ② 的实刀一半：两边**各自的委托**必须给出同一组值。只比映射函数会漏掉
       「委托转换时另派生一项」这类漂移（主列表委托把 bar 重新贴一个色值）。 */
    const listrow::RowDelegate *mainDelegate = dynamic_cast<const listrow::RowDelegate *>(
        w->findChild<QListWidget *>("mListWidget")->itemDelegate());
    QVERIFY(mainDelegate != nullptr);
    QVERIFY2(sameRowVisual(mainDelegate->visualFor(false, false, true), panelPlaying),
             "主列表委托与面板委托的播放行装饰不同");

    /* 非播放行三项皆无（同一映射的另一端）。 */
    const listrow::RowVisual panelPlain = panelDelegate->visualFor(false, false, false);
    QVERIFY(!panelPlain.paintBackground);
    QVERIFY(!panelPlain.paintBar);
    QVERIFY(!panelPlain.boldText);

    /* ③ 像素层：委托 `paint()` 直接渲进 `QImage`——不经 `viewport()->grab()`，
       故不受 §8.6 注记第 5 条「offscreen 取不到 qss 背景」的限制（`UI-V4` 同一手法）。 */
    auto paintRow = [&](int rowIndex) {
        const QRect rect = panelList->visualItemRect(panelList->item(rowIndex));
        QImage canvas(panelList->viewport()->size(), QImage::Format_ARGB32);
        canvas.fill(QColor(30, 29, 35)); /* qss 的 `#1e1d23` 浮层底色 */
        QPainter painter(&canvas);
        QStyleOptionViewItem opt;
        opt.initFrom(panelList);
        opt.rect  = rect;
        opt.font  = panelList->font();
        opt.state = QStyle::State_Enabled;
        panelDelegate->paint(&painter, opt, panelList->model()->index(rowIndex, 0));
        painter.end();
        return qMakePair(canvas, rect);
    };

    const QPair<QImage, QRect> playingRow = paintRow(1);
    /* 右边界 −2 px 落在 `padding: 2px 6px` 的右留白里，不会压到时长槽字形
       （−8 会压到 `--:--`，字体或 DPI 一变就假红）。 */
    const QPoint barPoint(playingRow.second.left() + 1, playingRow.second.center().y());
    const QPoint bgPoint(playingRow.second.right() - 2, playingRow.second.center().y());
    QVERIFY2(playingRow.first.pixelColor(barPoint) != playingRow.first.pixelColor(bgPoint),
             "面板播放行没有竖条（左边界 +1 px 与同行背景同色）");

    /* 非播放行同一采样点必须等于画布底色（不复用「右侧背景」做参照——
       那一点可能是字形，判据会跟着字体变）。 */
    const QPair<QImage, QRect> plainRow = paintRow(0);
    const QPoint plainBarPoint(plainRow.second.left() + 1, plainRow.second.center().y());
    QVERIFY2(plainRow.first.pixelColor(plainBarPoint) == QColor(30, 29, 35),
             "非播放行出现了竖条或背景");

    /* 否证二：item 级前景写入已退出——`foreground()` 回到未设置态（NoBrush）。 */
    for (int i = 0; i < panelList->count(); ++i) {
        QVERIFY2(panelList->item(i)->foreground().style() == Qt::NoBrush,
                 "panel item foreground must stay unset (text color carries no row state)");
    }
}

void AppUiTests::m3_panel_row_click_selects_and_closes()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C" << "D");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    PlaylistPopup *panel = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QVERIFY(panel->isVisible());

    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(QMetaObject::invokeMethod(panel, "listItemClicked",
                                      Q_ARG(QListWidgetItem *, panelList->item(2))));
    QCOMPARE(fake.countOf("selectTrack"), 1);
    QCOMPARE(fake.lastArgOf("selectTrack"), QString("2"));
    QTest::qWait(20);
    QVERIFY(!panel->isVisible());

    /* 主列表选中同步（UI-M3）。 */
    fake.state.currentTrackIndex = 2;
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QListWidget *>("mListWidget")->currentRow(), 2);
}

void AppUiTests::m4_panel_highlight_follows_next()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QStringList rows;
    for (int i = 0; i < 40; ++i) {
        rows.append(QString("Track %1").arg(i, 2, 10, QLatin1Char('0')));
    }
    fake.state.playlist          = rows;
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");

    fake.state.currentTrackIndex = 30;
    inject(w.get(), &fake); /* 面板可见时跟随（§8.6）：updateCurrentIndex */
    /* 高亮的载体是角色位（§8.6 注记 / §7 更正八）：item 级字重与前景已退出，
       读 `font().bold()` 等于读常量，判不出跟随。 */
    QVERIFY(panelList->item(30)->data(listrow::kRolePlaying).toBool());
    QVERIFY(!panelList->item(0)->data(listrow::kRolePlaying).toBool());
    QVERIFY(
        panelList->visualItemRect(panelList->item(30)).intersects(panelList->viewport()->rect()));
}

void AppUiTests::m5_both_popups_are_qt_popup_and_esc_closes()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    VolumePopup *volume  = w->findChild<VolumePopup *>("mVolumePopup");
    PlaylistPopup *panel = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QVERIFY(volume->windowFlags().testFlag(Qt::Popup));
    QVERIFY(panel->windowFlags().testFlag(Qt::Popup));

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_volume_clicked"));
    QVERIFY(volume->isVisible());
    QTest::keyClick(volume, Qt::Key_Escape);
    QTest::qWait(20);
    QVERIFY(!volume->isVisible());

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    QVERIFY(panel->isVisible());
    QTest::keyClick(panel, Qt::Key_Escape);
    QTest::qWait(20);
    QVERIFY(!panel->isVisible());
}

void AppUiTests::m6_panel_shares_duration_slot()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist            = (QStringList() << "A.flac" << "B.mp3" << "C.wav");
    fake.state.playlistDurationsMs = QVector<qulonglong>() << 215000 << 0 << 65000;
    fake.state.playlistDirectories = QStringList()
        << (g_musicDir + "/x/") << QString() << (g_musicDir + "/y/");
    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *panel    = w->findChild<QListWidget *>("mPanelList");
    QListWidget *mainList = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(panel != nullptr && panel->isVisible());
    QCOMPARE(panel->count(), mainList->count());

    /* 同一份快照、同一时长口径：逐行槽文本一致（含占位档）。 */
    for (int i = 0; i < panel->count(); ++i) {
        const qulonglong panelMs = panel->item(i)->data(listrow::kRoleDuration).toULongLong();
        const qulonglong mainMs  = mainList->item(i)->data(listrow::kRoleDuration).toULongLong();
        QCOMPARE(panelMs, mainMs);
        QCOMPARE(listrow::formatListDuration(panelMs), listrow::formatListDuration(mainMs));
    }
    /* UI-M6 追加半边：面板 toolTip 与主列表逐字一致（§8.6 注记）。 */
    for (int i = 0; i < panel->count(); ++i) {
        QCOMPARE(panel->item(i)->toolTip(), mainList->item(i)->toolTip());
    }
    /* 行装饰**不在此判**（§7 更正八第 2 条）：装饰归 `UI-M2`/`UI-M7`。
       同一件事在两条判据里各写一份，正是 #474 查出的双副本缺陷形态。 */

    /* 共用绘制单元：两边都是同一委托类型，不是各写一份。 */
    QVERIFY(dynamic_cast<listrow::RowDelegate *>(panel->itemDelegate()) != nullptr);
    QVERIFY(dynamic_cast<listrow::RowDelegate *>(mainList->itemDelegate()) != nullptr);
}

void AppUiTests::m7_panel_row_visual_matches_main_list()
{
    /* 面板档三态映射表（§9.7.2 `UI-M7`，§7 更正八第 3 条**整条反转**）。锁的是
       **确定取值**而不是像素：offscreen 下 `viewport()->grab()` 取不到 QSS 绘制的
       背景（实测选中行与未选中行的采样点全等、基色为白），像素断言会假绿；
       「看得见」的目视半边走 §9.3 冒烟（步骤 29）。
       反转口径：竖条不再是主列表独有——8 组合 `paintBar == playing`，且面板委托
       与 `listrow::rowVisual` **8 组逐项全等**。 */

    const listrow::RowVisual none    = listrow::rowVisual(false, false, false);
    const listrow::RowVisual hover   = listrow::rowVisual(true, false, false);
    const listrow::RowVisual cursor  = listrow::rowVisual(false, true, false);
    const listrow::RowVisual playing = listrow::rowVisual(false, false, true);
    const listrow::RowVisual both    = listrow::rowVisual(false, true, true);

    /* 静默行：不画背景、不加粗、不画竖条。 */
    QVERIFY(!none.paintBackground);
    QVERIFY(!none.boldText);
    QVERIFY(!none.paintBar);

    /* hover 弱档、当前行与播放行共用强调档。 */
    QVERIFY(hover.paintBackground);
    QCOMPARE(hover.background, QColor(255, 255, 255, 10));
    QVERIFY(!hover.boldText);
    QVERIFY(!hover.paintBar);
    QVERIFY(cursor.paintBackground);
    QCOMPARE(cursor.background, QColor(94, 220, 243, 56));
    QVERIFY(!cursor.boldText);
    QVERIFY(!cursor.paintBar);
    QVERIFY(playing.paintBackground);
    QCOMPARE(playing.background, QColor(94, 220, 243, 56));
    QVERIFY(playing.boldText);
    QVERIFY(playing.paintBar);
    QCOMPARE(playing.bar, QColor(94, 220, 243, 200));

    /* 叠加态：背景来自「当前行」，字重与竖条来自「播放」，语义各占一个通道。 */
    QVERIFY(sameRowVisual(both, cursor) == false); /* bold 与 bar 不同 */
    QCOMPARE(both.background, cursor.background);
    QVERIFY(both.boldText);
    QVERIFY(both.paintBar);

    /* 竖条不再属于某一个宿主：8 组合一律 `paintBar == playing`（更正八第 3 条）。 */
    for (int mask = 0; mask < 8; ++mask) {
        const bool h = (mask & 1) != 0;
        const bool s = (mask & 2) != 0;
        const bool p = (mask & 4) != 0;
        QVERIFY2(listrow::rowVisual(h, s, p).paintBar == p,
                 "row visual must paint the bar exactly when playing");
    }

    /* 主列表转调后与共享映射**逐项同一**（不再是「只多一条竖条」）。 */
    for (int mask = 0; mask < 8; ++mask) {
        const bool h                     = (mask & 1) != 0;
        const bool s                     = (mask & 2) != 0;
        const bool p                     = (mask & 4) != 0;
        const listrow::RowVisual shared  = listrow::rowVisual(h, s, p);
        const MainWindow::ListRowStyle m = MainWindow::listRowStyle(h, s, p);
        QCOMPARE(m.paintBackground, shared.paintBackground);
        QCOMPARE(m.background, shared.background);
        QCOMPARE(m.paintBar, shared.paintBar);
        QCOMPARE(m.bar, shared.bar);
        QCOMPARE(m.boldText, shared.boldText);
    }

    /* 面板**真的**转调了这份映射：曾经的缺陷形态是给委托传 `nullptr`，
       此时 `visualFor` 返回全默认——映射表本身断言不出这一条，故必须查实活对象。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *panel = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(panel != nullptr && panel->isVisible());
    const listrow::RowDelegate *panelDelegate
        = dynamic_cast<const listrow::RowDelegate *>(panel->itemDelegate());
    QVERIFY(panelDelegate != nullptr);
    /* 8 组逐项全等：面板喂进去的必须**就是**这份共享映射，不是各写一份。 */
    for (int mask = 0; mask < 8; ++mask) {
        const bool h = (mask & 1) != 0;
        const bool s = (mask & 2) != 0;
        const bool p = (mask & 4) != 0;
        QVERIFY2(sameRowVisual(panelDelegate->visualFor(h, s, p), listrow::rowVisual(h, s, p)),
                 "panel delegate must be fed the shared tri-state mapping (not nullptr)");
    }
    QVERIFY2(panelDelegate->visualFor(false, false, true).paintBar,
             "panel playing row must paint the bar (same channel as the main list)");
}

void AppUiTests::m8_panel_arrow_keys_move_current_row()
{
    /* `UI-M8`（§9.7.2，裁决 [#468]）：方向键必须作用在 `Delete` 会读的那个量
       （`mPanelList->currentRow()`）上，而不是「界面看着变了」。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *panel = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(panel != nullptr && panel->isVisible());
    QCOMPARE(panel->count(), 3);
    QCOMPARE(panel->currentRow(), 0);

    /* 方向键在面板层显式处理（`PlaylistPopup::keyPressEvent`），不依赖焦点是否
       真的落进列表——实测 offscreen 下 `QApplication::focusWidget()` 是浮层自身，
       靠焦点的写法在两种宿主上行为不同。这里按键投给浮层，锁的是它的契约。 */
    PlaylistPopup *popup = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QVERIFY(popup != nullptr && popup->isVisible());

    QTest::keyClick(popup, Qt::Key_Down);
    QCOMPARE(panel->currentRow(), 1);
    QTest::keyClick(popup, Qt::Key_Down);
    QCOMPARE(panel->currentRow(), 2);

    /* 末行按下：停在原行，不越界（越界会让 `Delete` 删到别的行或什么都不删）。 */
    QTest::keyClick(popup, Qt::Key_Down);
    QCOMPARE(panel->currentRow(), 2);

    QTest::keyClick(popup, Qt::Key_Up);
    QCOMPARE(panel->currentRow(), 1);
    QTest::keyClick(popup, Qt::Key_Up);
    QTest::keyClick(popup, Qt::Key_Up);
    QCOMPARE(panel->currentRow(), 0);

    /* `Enter` 没有动作（§8.6 注记）：面板内不构成第二条选曲入口。 */
    QTest::keyClick(popup, Qt::Key_Return);
    QCOMPARE(fake.countOf("selectTrack"), 0);
}

// ============ D 区（列表编辑，规格 §8.9） ============

void AppUiTests::d1_main_list_delete_removes_current_row()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    list->setCurrentRow(1);
    /* 焦点必须在主列表上：焦点在其它控件时按 Delete 不得删曲目（§8.9 的作用视图）。 */
    list->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);
    /* QListWidget 不处理 Delete，事件上抛到 MainWindow（§8.9 的接线方式）。 */
    QTest::keyClick(list, Qt::Key_Delete);

    QCOMPARE(fake.countOf("removeTrack"), 1);
    QCOMPARE(fake.lastArgOf("removeTrack"), QString("1"));
    QCOMPARE(fake.countOf("clearPlaylist"), 0);

    /* 作用视图之外零命令：焦点在播放键上按 Delete 不得删曲目（§8.9 的「作用视图」
       只有主列表与面板列表两处）。 */
    btnOf(w.get(), "btn_play")->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);
    QTest::keyClick(btnOf(w.get(), "btn_play"), Qt::Key_Delete);
    QCOMPARE(fake.countOf("removeTrack"), 1);
}

void AppUiTests::d2_delete_without_selection_is_a_no_op()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    list->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);

    /* 空列表：零命令、不崩。 */
    QTest::keyClick(list, Qt::Key_Delete);
    QCOMPARE(fake.countOf("removeTrack"), 0);

    /* 有条目但无选中：同样零命令。 */
    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = -1;
    inject(w.get(), &fake);
    list->setCurrentRow(-1);
    QCOMPARE(list->currentRow(), -1);
    QTest::keyClick(list, Qt::Key_Delete);
    QCOMPARE(fake.countOf("removeTrack"), 0);
}

void AppUiTests::d3_panel_delete_keeps_panel_visible()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    PlaylistPopup *panel   = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");
    QVERIFY(panel->isVisible());

    panelList->setCurrentRow(2);
    QTest::keyClick(panelList, Qt::Key_Delete);

    QCOMPARE(fake.countOf("removeTrack"), 1);
    QCOMPARE(fake.lastArgOf("removeTrack"), QString("2"));
    QVERIFY(panel->isVisible());

    /* 连删前提：面板里的选中落到邻居（§8.9 的 min(p, n-1)），不是播放行。 */
    fake.state.playlist = (QStringList() << "A" << "B");
    inject(w.get(), &fake);
    QCOMPARE(panelList->currentRow(), 1);
    QVERIFY(panelList->item(0)->data(listrow::kRolePlaying).toBool());
    QVERIFY(panel->isVisible());
}

void AppUiTests::d4_clear_shows_confirm_bar_without_command()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QPushButton *clear = w->findChild<QPushButton *>("btn_clear");
    QWidget *confirm   = w->findChild<QWidget *>("mPanelConfirm");
    QVERIFY(confirm != nullptr);
    QVERIFY(!confirm->isVisible());
    QVERIFY(clear->isVisible());

    clear->click();
    QTest::qWait(10);

    QVERIFY(confirm->isVisible());
    QVERIFY(!clear->isVisible());
    QCOMPARE(fake.countOf("clearPlaylist"), 0);

    /* 文案逐字取 §1.4：`Clear all <n> tracks?`。 */
    QLabel *hint = confirm->findChild<QLabel *>();
    QVERIFY(hint != nullptr);
    QCOMPARE(hint->text(), QString("Clear all 3 tracks?"));
}

void AppUiTests::d5_cancel_restores_normal_state()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QPushButton *clear  = w->findChild<QPushButton *>("btn_clear");
    QWidget *confirm    = w->findChild<QWidget *>("mPanelConfirm");
    QPushButton *cancel = w->findChild<QPushButton *>("btn_cancelClear");

    clear->click();
    QVERIFY(confirm->isVisible());
    cancel->click();
    QTest::qWait(10);

    QVERIFY(!confirm->isVisible());
    QVERIFY(clear->isVisible());
    QCOMPARE(fake.countOf("clearPlaylist"), 0);

    /* 关闭即复位的另一条路径（§8.9：Esc / 点外 / 点条目 / 再点 btn_menu）：Esc 关面板后
       重新打开必然是常态。 */
    clear->click();
    QVERIFY(confirm->isVisible());
    QTest::keyClick(w->findChild<PlaylistPopup *>("mPlaylistPopup"), Qt::Key_Escape);
    QTest::qWait(20);
    QVERIFY(!w->findChild<PlaylistPopup *>("mPlaylistPopup")->isVisible());
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    QVERIFY(!confirm->isVisible());
    QVERIFY(clear->isVisible());
    QCOMPARE(fake.countOf("clearPlaylist"), 0);
}

void AppUiTests::d6_confirm_clears_once_and_closes_panel()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    PlaylistPopup *panel = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QPushButton *clear   = w->findChild<QPushButton *>("btn_clear");
    QWidget *confirm     = w->findChild<QWidget *>("mPanelConfirm");
    QPushButton *ok      = w->findChild<QPushButton *>("btn_confirmClear");

    clear->click();
    ok->click();

    QCOMPARE(fake.countOf("clearPlaylist"), 1);
    QCOMPARE(fake.countOf("removeTrack"), 0);
    QTest::qWait(20);
    QVERIFY(!panel->isVisible());

    /* 复位规则（§8.9）：再次打开必然是常态。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));
    QVERIFY(panel->isVisible());
    QVERIFY(!confirm->isVisible());
    QVERIFY(clear->isVisible());
}

void AppUiTests::d7_empty_playlist_closes_panel()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    PlaylistPopup *panel = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QVERIFY(panel->isVisible());

    fake.state.playlist.clear();
    fake.state.currentTrackIndex = -1;
    inject(w.get(), &fake);
    QTest::qWait(20);

    QCOMPARE(btnOf(w.get(), "btn_menu")->isEnabled(), false);
    QVERIFY(!panel->isVisible());
}

void AppUiTests::d8_selection_follows_removed_row_once()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C" << "D" << "E");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    list->setCurrentRow(4);
    list->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);
    QTest::keyClick(list, Qt::Key_Delete);
    QCOMPARE(fake.lastArgOf("removeTrack"), QString("4"));

    /* 删的不是当前曲目：播放行仍是 0，选中落到 min(4, 4-1) = 3。 */
    fake.state.playlist = (QStringList() << "A" << "B" << "C" << "D");
    inject(w.get(), &fake);
    QCOMPARE(list->currentRow(), 3);
    QVERIFY(list->item(3)->isSelected());
    QVERIFY(list->item(0)->data(kPlayingRole).toBool());
    QVERIFY(!list->item(0)->isSelected());

    /* 其余刷新仍取播放行（§8.9）：只有删完那一帧按删除行。 */
    fake.state.currentTrackIndex = 2;
    inject(w.get(), &fake);
    QCOMPARE(list->currentRow(), 2);

    /* 锚点失效条件（§9.7.7 第 3 条）：命令还没生效就发生重扫——条数不是「恰好少一条」
       ⇒ 锚点作废，选中仍跟播放行，不被劫持到与编辑无关的行。 */
    list->setCurrentRow(0);
    list->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);
    QTest::keyClick(list, Qt::Key_Delete); /* pending(0, 预期 3 条) */
    fake.state.playlist          = (QStringList() << "A" << "B" << "C" << "D" << "E" << "F");
    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);
    QCOMPARE(list->currentRow(), 1);
}

// ============ D 区（续）：面板重排（规格 §8.14，地图 #535 / 裁决 #541） ============

namespace {

/* moveTrack 是双参命令，FakeCommandPort 的 lastArgOf 只取首个参数。 */
QStringList lastMoveArgs(const FakeCommandPort &fake)
{
    for (int i = fake.calls.size() - 1; i >= 0; --i) {
        if (fake.calls.at(i).name == "moveTrack") {
            return fake.calls.at(i).args;
        }
    }
    return QStringList();
}

/* 排序命令口按「逗号串」记录排列（`FakeCommandPort::setPlaylistOrder`）：逐值比对的
   两个小工具，替代人眼读串。 */
QStringList orderArgs(const FakeCommandPort &fake)
{
    QStringList orders;
    for (const FakeCall &call : fake.calls) {
        if (call.name == "setPlaylistOrder") {
            orders.append(call.args.value(0));
        }
    }
    return orders;
}

int positionOfIndex(const QString &orderArg, int index)
{
    return orderArg.split(',').indexOf(QString::number(index));
}

/* 模拟 SDK 半边「按排列重建」：还原下标序列并重排，用来断言重建后的行文本。
   不做越界/重复校验——本测试只喂 app 算出来的排列。 */
QStringList applyOrder(const QStringList &playlist, const QString &orderArg)
{
    QStringList result;
    const QStringList parts = orderArg.split(',', Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const int index = part.toInt();
        if (index >= 0 && index < playlist.size()) {
            result.append(playlist.at(index));
        }
    }
    return result;
}

} // namespace

void AppUiTests::d9_panel_move_down_moves_row_and_keeps_panel_open()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C" << "D" << "E");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    PlaylistPopup *panel   = w->findChild<PlaylistPopup *>("mPlaylistPopup");
    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");
    QListWidget *list      = w->findChild<QListWidget *>("mListWidget");
    QPushButton *up        = btnOf(w.get(), "btn_moveUp");
    QPushButton *down      = btnOf(w.get(), "btn_moveDown");
    QVERIFY(panel->isVisible());
    QVERIFY(up != nullptr && down != nullptr);
    QCOMPARE(up->text(), QString("MOVE UP"));
    QCOMPARE(down->text(), QString("MOVE DOWN"));

    panelList->setCurrentRow(1);
    QTest::qWait(10);
    down->click();

    QCOMPARE(fake.countOf("moveTrack"), 1);
    QCOMPARE(lastMoveArgs(fake), QStringList() << "1" << "2");
    QVERIFY(panel->isVisible());

    /* SDK 帧：B 落到第 2 行；播放行仍是 0，面板落点 = to（连点的前提）。 */
    fake.state.playlist = (QStringList() << "A" << "C" << "B" << "D" << "E");
    inject(w.get(), &fake);
    QCOMPARE(panelList->currentRow(), 2);
    QCOMPARE(panelList->item(2)->text(), QString("B"));
    QVERIFY(panelList->item(0)->data(listrow::kRolePlaying).toBool());
    /* 主列表不参与落点：光标仍在播放行，不跟着跳。 */
    QCOMPARE(list->currentRow(), 0);

    /* 连点：落点已复位到 2 ⇒ 第二次是 (2,3)，不是「原来那一行的邻居」。 */
    down->click();
    QCOMPARE(fake.countOf("moveTrack"), 2);
    QCOMPARE(lastMoveArgs(fake), QStringList() << "2" << "3");
    QVERIFY(panel->isVisible());
}

void AppUiTests::d10_move_buttons_disable_at_boundaries()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");
    QPushButton *up        = btnOf(w.get(), "btn_moveUp");
    QPushButton *down      = btnOf(w.get(), "btn_moveDown");

    panelList->setCurrentRow(0);
    QTest::qWait(10);
    QVERIFY(!up->isEnabled());
    QVERIFY(down->isEnabled());
    up->click();
    QCOMPARE(fake.countOf("moveTrack"), 0);

    panelList->setCurrentRow(2);
    QTest::qWait(10);
    QVERIFY(up->isEnabled());
    QVERIFY(!down->isEnabled());
    down->click();
    QCOMPARE(fake.countOf("moveTrack"), 0);

    /* 无选中：两条都禁用（不代选、不环绕）。 */
    panelList->setCurrentRow(-1);
    QVERIFY(!up->isEnabled());
    QVERIFY(!down->isEnabled());

    /* 条数 3 → 1 而 row 仍是 0：`currentRowChanged` 不发信号，靠 `setTracks` 末尾重算。 */
    panelList->setCurrentRow(0);
    fake.state.playlist = (QStringList() << "A");
    inject(w.get(), &fake);
    QCOMPARE(panelList->count(), 1);
    QVERIFY(!up->isEnabled());
    QVERIFY(!down->isEnabled());
}

void AppUiTests::d11_confirm_state_hides_whole_action_row()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B" << "C");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_playList_clicked"));

    QListWidget *panelList = w->findChild<QListWidget *>("mPanelList");
    QPushButton *up        = btnOf(w.get(), "btn_moveUp");
    QPushButton *down      = btnOf(w.get(), "btn_moveDown");
    QPushButton *clear     = btnOf(w.get(), "btn_clear");
    QWidget *confirm       = w->findChild<QWidget *>("mPanelConfirm");
    QPushButton *cancel    = btnOf(w.get(), "btn_cancelClear");

    QVERIFY(up->isVisible() && down->isVisible() && clear->isVisible());
    panelList->setCurrentRow(1);
    QTest::qWait(10);

    clear->click();
    QTest::qWait(10);
    QVERIFY(confirm->isVisible());
    /* 整行顶替（§8.14）：`<n>` 过期后不再能点移动。 */
    QVERIFY(!up->isVisible());
    QVERIFY(!down->isVisible());
    QVERIFY(!clear->isVisible());
    up->click();
    down->click();
    QCOMPARE(fake.countOf("moveTrack"), 0);
    QCOMPARE(fake.countOf("clearPlaylist"), 0);

    cancel->click();
    QTest::qWait(10);
    QVERIFY(!confirm->isVisible());
    QVERIFY(up->isVisible() && down->isVisible() && clear->isVisible());
}

// ============ L 区（续）：列表过滤（规格 §8.15） ============

void AppUiTests::l13_filter_matches_name_substring_case_insensitive()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    /* 同名不同目录两条：证明匹配键是 `name`，不是 `id`（后者在 Windows 上会折叠）。 */
    fake.state.playlist = (QStringList() << "Alpha.flac" << "alpha song.mp3" << "Beta.wav"
                                         << "same.flac" << "same.flac");
    fake.state.playlistDirectories
        = (QStringList() << "C:/a" << "C:/a" << "C:/a" << "C:/one" << "C:/two");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QLineEdit *search = w->findChild<QLineEdit *>("mSearchEdit");
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(search != nullptr);
    QCOMPARE(list->count(), 5);

    search->setText(QStringLiteral("alp"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 2);
    QCOMPARE(list->item(0)->text(), QString("Alpha.flac"));
    QCOMPARE(list->item(1)->text(), QString("alpha song.mp3"));

    /* 大小写混写命中一致（同一集合，顺序仍按全量序）。 */
    search->setText(QStringLiteral("ALP"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 2);
    QCOMPARE(list->item(0)->text(), QString("Alpha.flac"));
    QCOMPARE(list->item(1)->text(), QString("alpha song.mp3"));

    /* 同名不同路径的两条同进同出。 */
    search->setText(QStringLiteral("same"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 2);
    QCOMPARE(list->item(0)->text(), QString("same.flac"));
    QCOMPARE(list->item(1)->text(), QString("same.flac"));
}

void AppUiTests::l14_filtered_click_and_next_use_global_index()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    /* 命中集 = 全局 0 / 1 / 3；全局 2（"three"）与 4（"five"）被过滤掉。 */
    fake.state.playlist          = (QStringList() << "one" << "two" << "three" << "four" << "five");
    fake.state.currentTrackIndex = 0;
    fake.state.playbackMode      = static_cast<int>(soundbridge::PlaybackMode::Sequential);
    inject(w.get(), &fake);

    QLineEdit *search = w->findChild<QLineEdit *>("mSearchEdit");
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    search->setText(QStringLiteral("o"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 3);

    /* 点第 3 行（"four"）⇒ 命令口拿到的是**全局** 3，不是行号 2。 */
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
                      list->visualItemRect(list->item(2)).center());
    QCOMPARE(fake.countOf("selectTrack"), 1);
    QCOMPARE(fake.lastArgOf("selectTrack"), QString("3"));

    /* SDK 自动推进（渲染帧）不得被改写成命中集内跳转：零新命令。 */
    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);
    QCOMPARE(fake.countOf("selectTrack"), 1);

    /* 显式「下一首」在命中集内推进：1 → 3。 */
    QTest::mouseClick(btnOf(w.get(), "btn_next"), Qt::LeftButton);
    QCOMPARE(fake.countOf("selectTrack"), 2);
    QCOMPARE(fake.lastArgOf("selectTrack"), QString("3"));

    /* 命中集末尾（全局 3，行 2）+ Sequential ⇒ 停在末尾，零新命令（不绕回）。 */
    fake.state.currentTrackIndex = 3;
    inject(w.get(), &fake);
    QTest::mouseClick(btnOf(w.get(), "btn_next"), Qt::LeftButton);
    QCOMPARE(fake.countOf("selectTrack"), 2);
    QCOMPARE(fake.countOf("nextTrack"), 0);

    /* 过滤态删除同样先过映射（§8.9 / §8.15 五处之一）：删的是全局 3，不是行 0。 */
    search->setText(QStringLiteral("four"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 1);
    list->setCurrentRow(0);
    list->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);
    QTest::keyClick(list, Qt::Key_Delete);
    QCOMPARE(fake.countOf("removeTrack"), 1);
    QCOMPARE(fake.lastArgOf("removeTrack"), QString("3"));
}

void AppUiTests::l15_no_matches_uses_view_state_hint()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A" << "B");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QLineEdit *search = w->findChild<QLineEdit *>("mSearchEdit");
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QLabel *hint      = w->findChild<QLabel *>("mEmptyHint");

    search->setText(QStringLiteral("zzz"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 0);
    QVERIFY(hint->isVisible());
    QCOMPARE(hint->text(), QString("NO MATCHES"));
    QCOMPARE(fake.countOf("selectTrack"), 0);
    QCOMPARE(fake.countOf("removeTrack"), 0);

    /* 全量为空 + 任意查询 ⇒ 仍是配置档，不得写成 NO MATCHES（假陈述）。 */
    fake.state.playlist.clear();
    fake.state.currentTrackIndex = -1;
    inject(w.get(), &fake);
    QTest::qWait(10);
    QVERIFY(hint->text() != QString("NO MATCHES"));
}

void AppUiTests::l16_clearing_query_restores_full_list()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "one" << "two" << "three");
    fake.state.currentTrackIndex = 1;
    inject(w.get(), &fake);

    QLineEdit *search = w->findChild<QLineEdit *>("mSearchEdit");
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QLabel *hint      = w->findChild<QLabel *>("mEmptyHint");

    search->setText(QStringLiteral("two"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 1);
    QCOMPARE(list->currentRow(), 0);

    search->setText(QString());
    QTest::qWait(10);
    QCOMPARE(list->count(), 3);
    /* 任何重建后按 currentTrackIndex 恢复并居中（§3.4 注）。 */
    QCOMPARE(list->currentRow(), 1);
    QVERIFY(list->item(1)->isSelected());
    QVERIFY(!hint->isVisible());
}

void AppUiTests::l17_search_edit_stays_visible_and_idle_settext_is_noop()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "one" << "two");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QLineEdit *search = w->findChild<QLineEdit *>("mSearchEdit");
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");

    /* 恒可见、在列表之上（几何门槛只有这一条 + UI-V2 的整窗不裁切）。 */
    QVERIFY(search->isVisible());
    const QPoint searchBottom = search->mapTo(w.get(), QPoint(0, search->height()));
    const QPoint listTop      = list->mapTo(w.get(), QPoint(0, 0));
    QVERIFY2(searchBottom.y() <= listTop.y(), "search box must sit above the list");

    /* 空文本上再 setText("") 不发信号 ⇒ 不重建（item 指针不变）。 */
    QListWidgetItem *before = list->item(0);
    search->setText(QString());
    QTest::qWait(10);
    QCOMPARE(list->item(0), before);

    /* Esc 清空查询并恢复全量；清空后同一指针断言。 */
    search->setText(QStringLiteral("two"));
    QTest::qWait(10);
    QCOMPARE(list->count(), 1);
    search->setFocus(Qt::OtherFocusReason);
    QTest::qWait(10);
    QTest::keyClick(search, Qt::Key_Escape);
    QTest::qWait(10);
    QCOMPARE(search->text(), QString());
    QCOMPARE(list->count(), 2);
}

// ============ L 区（续）：列表排序（规格 §8.16） ============

/* UI-L18：一次点击 = 一次排列命令，升序排列逐值正确，重建后逐行文本对得上。
   素材含同键对（`A.flac` / `a.flac` 折叠后同键）与大小写混写（`b` / `C`）。 */
void AppUiTests::l18_sort_ascending_orders_once_and_rebuilds_rows()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "b.flac" << "A.flac" << "a.flac" << "C.mp3");
    fake.state.currentTrackIndex = 0; /* 播的是 b.flac ⇒ 排完落到第 3 行 */
    inject(w.get(), &fake);

    QPushButton *sort = btnOf(w.get(), "btn_sort");
    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QVERIFY(sort != nullptr);
    QVERIFY(sort->isEnabled());
    QCOMPARE(sort->text(), QString("SORT"));

    sort->click();

    /* 恰一次命令，且参数就是稳定升序排列：A / a 同键，按入列序 1 → 2；`C.mp3` 折成 `c` 收尾。 */
    QCOMPARE(fake.countOf("setPlaylistOrder"), 1);
    QCOMPARE(fake.lastArgOf("setPlaylistOrder"), QString("1,2,0,3"));
    /* 指示随命令走，不需要等 SDK 帧（命令被丢弃的窗口不存在：入参是本帧全量）。 */
    QCOMPARE(sort->text(), QString("SORT ASC"));
    QCOMPARE(fake.trackCount(), 4);

    /* SDK 帧：按排列重建（模拟 `onPlaylistChanged` 的一次全量），逐行文本断言。 */
    fake.state.playlist          = applyOrder(fake.state.playlist, QString("1,2,0,3"));
    fake.state.currentTrackIndex = 2; /* b.flac 的新下标 */
    inject(w.get(), &fake);

    QCOMPARE(list->count(), 4);
    QCOMPARE(list->item(0)->text(), QString("A.flac"));
    QCOMPARE(list->item(1)->text(), QString("a.flac"));
    QCOMPARE(list->item(2)->text(), QString("b.flac"));
    QCOMPARE(list->item(3)->text(), QString("C.mp3"));
    /* 播放标记与 currentRow 按全局下标重算（§3.4 注），不是沿用旧行号。 */
    QCOMPARE(list->currentRow(), 2);
    /* 重建不重发命令（排序不是「每次刷新都做一次」的口径）。 */
    QCOMPARE(fake.countOf("setPlaylistOrder"), 1);
    QCOMPARE(sort->text(), QString("SORT ASC"));
}

/* UI-L19：三态循环 ASC → DESC → ASC，且**同键对在两个方向下的相对序一致**。
   后者是本判据的全部意义：`reverse()` 实现会把同键组内部序一起翻掉，在这里红。 */
void AppUiTests::l19_sort_toggle_descending_keeps_tie_order()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "b.flac" << "A.flac" << "a.flac" << "C.mp3");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QPushButton *sort = btnOf(w.get(), "btn_sort");
    QVERIFY(sort != nullptr);

    /* 同一份未重建的全量连点两次：两次排列可直接逐值对比（不掺 SDK 帧的影响）。 */
    sort->click();
    sort->click();

    const QStringList orders = orderArgs(fake);
    QCOMPARE(orders.size(), 2);
    QCOMPARE(orders.at(0), QString("1,2,0,3")); /* 升序 */
    QCOMPARE(orders.at(1), QString("3,0,1,2")); /* 降序：C, b, A, a */
    QCOMPARE(sort->text(), QString("SORT DESC"));

    /* 同键对（A.flac = 1 / a.flac = 2）：两个方向下都是 1 在前。 */
    QVERIFY(positionOfIndex(orders.at(0), 1) < positionOfIndex(orders.at(0), 2));
    QVERIFY(positionOfIndex(orders.at(1), 1) < positionOfIndex(orders.at(1), 2));

    /* 反面判别：把升序结果整体反转会得到 3,0,2,1 —— 与实测降序不同。 */
    QStringList reversedOrder = orders.at(0).split(',');
    std::reverse(reversedOrder.begin(), reversedOrder.end());
    QVERIFY(reversedOrder.join(',') != orders.at(1));

    /* 第三次点击回到升序（三态循环；没有第四态、回不到 `SORT`）。 */
    sort->click();
    QCOMPARE(fake.countOf("setPlaylistOrder"), 3);
    QCOMPARE(fake.lastArgOf("setPlaylistOrder"), QString("1,2,0,3"));
    QCOMPARE(sort->text(), QString("SORT ASC"));
}

/* UI-L20：`count < 2` 一律禁用（单条排序是恒等排列，SDK 会静默丢弃），
   禁用态程序化 `click()` 必须零命令；`count == 2` 恢复可用。SDK 半边在 `sdk_player_tests`。 */
void AppUiTests::l20_sort_button_disabled_below_two_tracks()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QPushButton *sort = btnOf(w.get(), "btn_sort");
    QVERIFY(sort != nullptr);

    /* 空列表。 */
    inject(w.get(), &fake);
    QVERIFY(!sort->isEnabled());
    sort->click();
    QCOMPARE(fake.countOf("setPlaylistOrder"), 0);

    /* 单条：恒等排列，禁用而不下发。 */
    fake.state.playlist          = (QStringList() << "only.flac");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QVERIFY(!sort->isEnabled());
    sort->click();
    QCOMPARE(fake.countOf("setPlaylistOrder"), 0);
    QCOMPARE(sort->text(), QString("SORT")); /* 禁用期间指示不得前移 */

    /* 两条：可用，且排列就是这一次反转。 */
    fake.state.playlist = (QStringList() << "b.flac" << "a.flac");
    inject(w.get(), &fake);
    QVERIFY(sort->isEnabled());
    sort->click();
    QCOMPARE(fake.countOf("setPlaylistOrder"), 1);
    QCOMPARE(fake.lastArgOf("setPlaylistOrder"), QString("1,0"));
}

/* UI-L21：列表被整体替换（换根 / 重扫 / 删到空）后，`SORT` 指示必须复位。
   §8.16 否定第四态的论证前提是「扫描序在会话内已不可恢复」——换根与重扫造出的是一个
   **新列表实例**，它的顺序恰好就是扫描序；此时保持 `SORT ASC` 才是假陈述（#548）。 */
void AppUiTests::l21_sort_indicator_resets_when_list_is_replaced()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "b.flac" << "A.flac" << "a.flac" << "C.mp3");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);

    QPushButton *sort = btnOf(w.get(), "btn_sort");
    QVERIFY(sort != nullptr);
    QCOMPARE(sort->text(), QString("SORT"));

    sort->click();
    QCOMPARE(sort->text(), QString("SORT ASC"));
    QCOMPARE(fake.countOf("setPlaylistOrder"), 1);

    /* 清空帧（§8.10 的换根 / 重扫链必经点；逐条删到空同样经过）：
       指示写回 `SORT`，按钮同时因空列表禁用。 */
    fake.state.playlist.clear();
    fake.state.playlistDirectories.clear();
    fake.state.currentTrackIndex = -1;
    inject(w.get(), &fake);
    QCOMPARE(sort->text(), QString("SORT"));
    QVERIFY(!sort->isEnabled());

    /* 新列表（扫描序，故意与上一次排序结果不同）：指示仍是 `SORT`——
       此时它就是扫描序，保持 `SORT ASC` 会是假陈述。 */
    fake.state.playlist          = (QStringList() << "C.mp3" << "b.flac" << "A.flac" << "a.flac");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    QCOMPARE(sort->text(), QString("SORT"));
    QVERIFY(sort->isEnabled());
    /* 复位到 `None` ⇒ 下一次点击回到升序，而不是接着上一次的降序。 */
    sort->click();
    QCOMPARE(sort->text(), QString("SORT ASC"));
    QCOMPARE(fake.countOf("setPlaylistOrder"), 2);
    /* 新列表上的升序：A / a 同键按入列序 2 → 3，`b` 次之，`C` 收尾。 */
    QCOMPARE(fake.lastArgOf("setPlaylistOrder"), QString("2,3,1,0"));
}

// ============ LIB 区（曲库入口与文件接入，规格 §8.10） ============

void AppUiTests::lib1_add_button_enabled_and_menu_visible()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QPushButton *add = btnOf(w.get(), "btn_add");
    QVERIFY(add != nullptr);
    /* 空列表恰是最需要入口的场景：恒 enabled（§8.10）。 */
    QVERIFY(add->isEnabled());
    QCOMPARE(add->text(), QString("Add music"));
    QCOMPARE(add->toolTip(), QString("Add music"));
    /* 追加半边（`UI-LIB1` / §8.13 判据，地图
       [#498](https://github.com/wt159/SoundBridge/issues/498)）：**空列表帧**下这个入口
       必须可见、可用、文案逐字——空态的可发现性由这个常驻可见的文字入口兑现，
       不由空态文案里的动作指向兑现（§10 第 9 条不解除，故不为同一件事另立判据）。
       窗口已 `show()`，`isVisible()` 才反映实际呈现而不是 `setVisible` 的意图。 */
    QVERIFY(add->isVisible());

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_add_clicked"));
    QTest::qWait(20);
    QPushButton *files = btnOf(w.get(), "btn_addFiles");
    QPushButton *dir   = btnOf(w.get(), "btn_addDir");
    QPushButton *scan  = btnOf(w.get(), "btn_rescan");
    QVERIFY(files != nullptr && dir != nullptr && scan != nullptr);
    QVERIFY(files->isVisible());
    QVERIFY(dir->isVisible());
    QVERIFY(scan->isVisible());
    QCOMPARE(files->text(), QString("Open files"));
    QCOMPARE(dir->text(), QString("Set library folder"));
    QCOMPARE(scan->text(), QString("Rescan library"));

    QWidget *popup = w->findChild<QWidget *>("mAddPopup");
    QVERIFY(popup != nullptr);
    QTest::keyClick(popup, Qt::Key_Escape);
    QTest::qWait(20);
    QVERIFY(!popup->isVisible());
    /* 关闭后焦点回到触发按钮（§8.7）。 */
    QCOMPARE(w->focusWidget(), static_cast<QWidget *>(add));
}

void AppUiTests::lib2_open_files_injects_add_track_in_order()
{
    FakeCommandPort fake;
    AppUiPorts ports;
    ports.musicDirectory       = g_musicDir;
    ports.selector.selectFiles = []() { return QStringList() << "/p/a.wav" << "/p/b.mp3"; };
    std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
    m_lastWindow = w.get();
    fake.calls.clear();

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenFiles"));
    QCOMPARE(fake.countOf("addTrack"), 2);
    QCOMPARE(fake.calls.size(), 2);
    /* 按返回顺序逐个下发（§8.10）。 */
    QCOMPARE(fake.calls.at(0).name, QString("addTrack"));
    QCOMPARE(fake.calls.at(0).args.first(), QString("/p/a.wav"));
    QCOMPARE(fake.calls.at(1).name, QString("addTrack"));
    QCOMPARE(fake.calls.at(1).args.first(), QString("/p/b.mp3"));
    /* 不复制、不改根、不持久化：无扫描与清空命令。 */
    QCOMPARE(fake.countOf("addMusicDirectory"), 0);
    QCOMPARE(fake.countOf("clearPlaylist"), 0);
    QVERIFY(!QSettings().contains("library/music_root"));
}

void AppUiTests::lib3_cancel_zero_commands()
{
    FakeCommandPort fake;
    AppUiPorts ports;
    ports.musicDirectory           = g_musicDir;
    ports.selector.selectFiles     = []() { return QStringList(); };
    ports.selector.selectDirectory = []() { return QString(); };
    std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
    m_lastWindow = w.get();
    fake.calls.clear();

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenFiles"));
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestSetLibraryFolder"));
    /* 取消 / 空返回 ⇒ 零命令、零可见变化（§8.10）。 */
    QCOMPARE(fake.calls.size(), 0);
    QVERIFY(!QSettings().contains("library/music_root"));
}

void AppUiTests::lib4_first_track_becomes_current_row_zero()
{
    FakeCommandPort fake;
    AppUiPorts ports;
    ports.musicDirectory       = g_musicDir;
    ports.selector.selectFiles = []() { return QStringList() << "/p/first.wav"; };
    std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenFiles"));
    QCOMPARE(fake.countOf("addTrack"), 1);

    /* 空列表首条 → 该条成为当前曲目（SDK 发 TC），按 §3.4 选中并居中、状态仍 Stopped。 */
    fake.state.playlist          = (QStringList() << "first.wav");
    fake.state.trackIds          = (QStringList() << "id-first");
    fake.state.currentTrackIndex = 0;
    fake.state.playerState       = static_cast<int>(soundbridge::PlayerState::Stopped);
    fake.state.subtitle          = "IDLE";
    inject(w.get(), &fake);

    QListWidget *list = w->findChild<QListWidget *>("mListWidget");
    QCOMPARE(list->currentRow(), 0);
    QVERIFY(list->item(0)->isSelected());
    QCOMPARE(btnOf(w.get(), "btn_play")->isChecked(), false);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(), QString("IDLE"));
}

void AppUiTests::lib5_set_folder_chains_clear_then_scan_and_writes_key()
{
    const QString target
        = QDir::tempPath() + "/app_ui_tests_lib_a_" + QString::number(sb_test::processId());
    QDir().mkpath(target);

    FakeCommandPort fake;
    AppUiPorts ports;
    ports.musicDirectory           = g_musicDir;
    ports.selector.selectDirectory = [target]() { return target; };
    std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.playlist          = (QStringList() << "A");
    fake.state.trackIds          = (QStringList() << "id-a");
    fake.state.currentTrackIndex = 0;
    inject(w.get(), &fake);
    fake.calls.clear();

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestSetLibraryFolder"));
    /* 第一步：只清空；键在目录确认后立即写（§8.10 / §6.1）。 */
    QCOMPARE(fake.countOf("clearPlaylist"), 1);
    QCOMPARE(fake.countOf("addMusicDirectory"), 0);
    QCOMPARE(QSettings().value("library/music_root").toString(), target);

    /* 第二步：空帧到达后才提交扫描——clearPlaylistSync 内置 cancelScan（ADR 0021 决策 6）。 */
    fake.state.playlist.clear();
    fake.state.currentTrackIndex = -1;
    inject(w.get(), &fake);
    QCOMPARE(fake.countOf("addMusicDirectory"), 1);
    QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(target).absolutePath());
    QCOMPARE(fake.calls.size(), 2);
    QCOMPARE(fake.calls.at(0).name, QString("clearPlaylist"));
    QCOMPARE(fake.calls.at(1).name, QString("addMusicDirectory"));
}

void AppUiTests::lib6_empty_list_set_folder_scans_without_clear()
{
    const QString target
        = QDir::tempPath() + "/app_ui_tests_lib_b_" + QString::number(sb_test::processId());
    QDir().mkpath(target);

    FakeCommandPort fake;
    AppUiPorts ports;
    ports.musicDirectory           = g_musicDir;
    ports.selector.selectDirectory = [target]() { return target; };
    std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
    m_lastWindow = w.get();
    fake.calls.clear();

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestSetLibraryFolder"));
    /* 列表已空：不下发 clearPlaylist（空清空是幂等丢弃、不发列表帧），直接扫。 */
    QCOMPARE(fake.countOf("clearPlaylist"), 0);
    QCOMPARE(fake.countOf("addMusicDirectory"), 1);
    QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(target).absolutePath());
}

void AppUiTests::lib7_drop_files_then_dirs_order()
{
    FakeCommandPort fake;
    std::unique_ptr<DropTestWindow> w(makeDropWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.calls.clear();

    const QString file = g_musicDir + "/drop.wav";
    QFile probe(file);
    QVERIFY(probe.open(QIODevice::WriteOnly));
    probe.close();
    const QString directory = g_musicDir + "/dropdir";
    QDir().mkpath(directory);

    /* 混合拖入且目录在前：分派仍必须先文件后目录（§8.10）。 */
    QMimeData mime;
    mime.setUrls(QList<QUrl>() << QUrl::fromLocalFile(directory) << QUrl::fromLocalFile(file));
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    w->dropEvent(&drop);

    QCOMPARE(fake.countOf("addTrack"), 1);
    QCOMPARE(fake.countOf("addMusicDirectory"), 1);
    QCOMPARE(fake.calls.size(), 2);
    QCOMPARE(fake.calls.at(0).name, QString("addTrack"));
    QCOMPARE(fake.lastArgOf("addTrack"), file);
    QCOMPARE(fake.calls.at(1).name, QString("addMusicDirectory"));
    QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(directory).absolutePath());
}

void AppUiTests::lib8_drop_prefilter_notice_text()
{
    FakeCommandPort fake;
    std::unique_ptr<DropTestWindow> w(makeDropWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.calls.clear();

    const QString good = g_musicDir + "/good.wav";
    QFile probe(good);
    QVERIFY(probe.open(QIODevice::WriteOnly));
    probe.close();
    const QString bad = g_musicDir + "/note.txt";
    QFile text(bad);
    QVERIFY(text.open(QIODevice::WriteOnly));
    text.close();

    QMimeData mime;
    mime.setUrls(QList<QUrl>() << QUrl::fromLocalFile(good) << QUrl::fromLocalFile(bad));
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    w->dropEvent(&drop);

    /* 部分剔除：正常下发其余 + 剔除档文案（§5.2 注记 2）。 */
    QCOMPARE(fake.countOf("addTrack"), 1);
    QCOMPARE(fake.lastArgOf("addTrack"), good);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(),
             QString("1 FILES IGNORED - UNSUPPORTED FORMAT"));
}

void AppUiTests::lib9_drop_all_ignored_zero_commands()
{
    FakeCommandPort fake;
    std::unique_ptr<DropTestWindow> w(makeDropWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.calls.clear();

    const QString bad = g_musicDir + "/only.txt";
    QFile text(bad);
    QVERIFY(text.open(QIODevice::WriteOnly));
    text.close();

    QMimeData mime;
    mime.setUrls(QList<QUrl>() << QUrl::fromLocalFile(bad));
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    w->dropEvent(&drop);

    /* 全部剔除 ⇒ 零命令 + 同档文案（§8.10）。 */
    QCOMPARE(fake.calls.size(), 0);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingSubtitle")->text(),
             QString("1 FILES IGNORED - UNSUPPORTED FORMAT"));

    /* 非 file:// ⇒ dragEnter 即拒绝（§8.10）。 */
    QMimeData remote;
    remote.setUrls(QList<QUrl>() << QUrl("https://example.com/a.mp3"));
    QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &remote, Qt::LeftButton, Qt::NoModifier);
    w->dragEnterEvent(&enter);
    QVERIFY(!enter.isAccepted());
}

void AppUiTests::lib10_root_resolution_three_levels()
{
    const QString pid          = QString::number(sb_test::processId());
    const QString injectedRoot = QDir::tempPath() + "/app_ui_tests_root_injected_" + pid;
    const QString keyRoot      = QDir::tempPath() + "/app_ui_tests_root_key_" + pid;
    const QString exeRoot      = QCoreApplication::applicationDirPath() + "/music";
    /* 两个临时根由 RAII 在函数退出（含断言提前 return）时删除。 */
    TempDirGuard injectedGuard(injectedRoot);
    TempDirGuard keyGuard(keyRoot);

    /* ① 注入优先：键同时存在时注入赢，且不改写键（closeEvent 兜底也不写）。 */
    {
        seedIni("library/music_root", keyRoot);
        FakeCommandPort fake;
        AppUiPorts ports;
        ports.musicDirectory = injectedRoot;
        std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
        m_lastWindow = w.get();
        QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(injectedRoot).absolutePath());
        QCOMPARE(QSettings().value("library/music_root").toString(), keyRoot);
        w->close();
        QCOMPARE(QSettings().value("library/music_root").toString(), keyRoot);
    }

    /* ② 键次之：无注入时用键，即便 <exe>/music 存在也不影响。 */
    {
        seedIni("library/music_root", keyRoot);
        TempDirGuard exeMusic(exeRoot);
        QVERIFY(QDir(exeRoot).exists());
        FakeCommandPort fake;
        AppUiPorts ports;
        std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
        m_lastWindow = w.get();
        QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(keyRoot).absolutePath());
    }

    /* ③ 默认探测：仅便携态。<exe>/music 存在则用它，且结果不落盘。 */
    {
        PortableMarkerGuard portable;
        removeIni("library/music_root");
        TempDirGuard exeMusic(exeRoot);
        QVERIFY(QDir(exeRoot).exists());
        FakeCommandPort fake;
        AppUiPorts ports;
        std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
        m_lastWindow = w.get();
        QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(exeRoot).absolutePath());
        QVERIFY(!QSettings().contains("library/music_root"));
    }

    /* ④ 兜底 <exe>/../../music：便携态下存在则扫它，不存在则零命令 + Warning 日志带该路径。 */
    {
        PortableMarkerGuard portable;
        removeIni("library/music_root");
        /* 前提：<exe>/music 不存在。②③ 已在各自作用域析构时删掉；仍存在说明上一轮
           异常退出留了残留，就地清掉后重建前置条件（该目录是构建产物目录，不是用户数据）。 */
        if (QDir(exeRoot).exists()) {
            QDir(exeRoot).removeRecursively();
        }
        const QString fallbackRaw = QCoreApplication::applicationDirPath() + "/../../music";
        const bool fallbackExists = QDir(fallbackRaw).exists();
        FakeCommandPort fake;
        AppUiPorts ports;
        std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
        m_lastWindow = w.get();
        if (fallbackExists) {
            QCOMPARE(fake.lastArgOf("addMusicDirectory"), QDir(fallbackRaw).absolutePath());
        } else {
            QCOMPARE(fake.countOf("addMusicDirectory"), 0);
            QVERIFY(waitForLogText(fallbackRaw));
        }
        QVERIFY(!QSettings().contains("library/music_root"));
    }

    QDir(injectedRoot).removeRecursively();
    QDir(keyRoot).removeRecursively();
    QDir(exeRoot).removeRecursively();
}

void AppUiTests::lib11_explicit_failure_subtitle_has_no_suffix()
{
    /* 显式命令失败（addTrack）：trackIndex < 0 但 path 非空 ⇒ 基础文案，
       不拼 ` - SKIPPED/STOPPED`、不拼 ` AT mm:ss`（§5.2 注记 1）。 */
    const QString explicitFailure = PlayerController::composeErrorSubtitle(
        soundbridge::ErrorCode::ExtractorInitFailed, true, 42000, -1, "new DataSource failed",
        "/tmp/bad.mp3");
    QCOMPARE(explicitFailure, QString("FILE IS DAMAGED - CANNOT PLAY"));

    /* 对照：批量汇总（path 空）仍是 detail 全大写，规则 3 逐字不变。 */
    const QString batch
        = PlayerController::composeErrorSubtitle(soundbridge::ErrorCode::ExtractorUnsupported, true,
                                                 0, -1, "3 files cannot be played", QString());
    QCOMPARE(batch, QString("3 FILES CANNOT BE PLAYED"));
}

void AppUiTests::lib12_url_entry_and_focus()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    QVERIFY(QMetaObject::invokeMethod(w.get(), "btn_add_clicked"));
    QTest::qWait(20);
    QPushButton *urlItem = btnOf(w.get(), "btn_addUrl");
    QVERIFY(urlItem != nullptr);
    /* 第四项恒可见、文案逐字（§1.4 / §8.11）。 */
    QVERIFY(urlItem->isVisible());
    QCOMPARE(urlItem->text(), QString("Open URL"));

    urlItem->click();
    QTest::qWait(20);

    QWidget *addPopup    = w->findChild<QWidget *>("mAddPopup");
    QWidget *popup       = w->findChild<QWidget *>("mUrlPopup");
    QLineEdit *edit      = w->findChild<QLineEdit *>("mUrlEdit");
    QPushButton *confirm = btnOf(w.get(), "btn_urlConfirm");
    QPushButton *cancel  = btnOf(w.get(), "btn_urlCancel");
    QVERIFY(addPopup != nullptr && popup != nullptr && edit != nullptr);
    QVERIFY(confirm != nullptr && cancel != nullptr);
    /* 菜单先关、URL 浮层再开（§8.11 入口）；输入为空且持焦点。 */
    QVERIFY(!addPopup->isVisible());
    QVERIFY(popup->isVisible());
    QCOMPARE(edit->text(), QString());
    QCOMPARE(popup->focusWidget(), static_cast<QWidget *>(edit));
    QVERIFY(confirm->isVisible());
    QVERIFY(cancel->isVisible());
    QCOMPARE(confirm->text(), QString("OPEN"));
    QCOMPARE(cancel->text(), QString("CANCEL"));
}

void AppUiTests::lib13_url_success_adds_track_exactly_once()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.calls.clear();

    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    QLineEdit *edit = w->findChild<QLineEdit *>("mUrlEdit");
    QVERIFY(edit != nullptr);

    /* ① OPEN：URL 逐字下发（含 query 与 fragment），恰一次，浮层关闭。 */
    const QString verbatim = "http://example.com/a.mp3?token=abc#frag";
    edit->setText(verbatim);
    btnOf(w.get(), "btn_urlConfirm")->click();
    QTest::qWait(20);
    QCOMPARE(fake.calls.size(), 1);
    QCOMPARE(fake.calls.at(0).name, QString("addTrack"));
    QCOMPARE(fake.lastArgOf("addTrack"), verbatim);
    /* 瞬态语义（§8.11）：不自动播放、不写根、不清列表。 */
    QCOMPARE(fake.countOf("playPause"), 0);
    QCOMPARE(fake.countOf("clearPlaylist"), 0);
    QVERIFY(!w->findChild<QWidget *>("mUrlPopup")->isVisible());

    /* ② 回车与 OPEN 同槽；首尾空白在提交前剥掉。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    edit->setText("  http://example.com/b.ogg  ");
    QTest::keyClick(edit, Qt::Key_Return);
    QTest::qWait(20);
    QCOMPARE(fake.countOf("addTrack"), 2);
    QCOMPARE(fake.lastArgOf("addTrack"), QString("http://example.com/b.ogg"));
    QCOMPARE(fake.calls.size(), 2);
    QVERIFY(!w->findChild<QWidget *>("mUrlPopup")->isVisible());

    /* ③ 百分号编码不参与 .mpd 判定（与 UrlSource 的原始子串口径同源）：放行、逐字下发。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    edit->setText("http://example.com/a.mp%64");
    btnOf(w.get(), "btn_urlConfirm")->click();
    QTest::qWait(20);
    QCOMPARE(fake.countOf("addTrack"), 3);
    QCOMPARE(fake.lastArgOf("addTrack"), QString("http://example.com/a.mp%64"));
    QCOMPARE(fake.calls.size(), 3);
}

void AppUiTests::lib14_url_precheck_table()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    /* 基线：subtitle 来自状态帧，用于判断「空白提交零变化」。 */
    fake.state.subtitle = "NOW PLAYING";
    inject(w.get(), &fake);
    fake.calls.clear();
    QLabel *subtitle = w->findChild<QLabel *>("mNowPlayingSubtitle");
    QVERIFY(subtitle != nullptr);

    /* ① 空 / 全空白：零命令、等同 CANCEL，subtitle 不动（§8.11 提交表）。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    QLineEdit *edit = w->findChild<QLineEdit *>("mUrlEdit");
    QVERIFY(edit != nullptr);
    edit->setText("   ");
    btnOf(w.get(), "btn_urlConfirm")->click();
    QTest::qWait(20);
    QCOMPARE(fake.calls.size(), 0);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
    QVERIFY(!w->findChild<QWidget *>("mUrlPopup")->isVisible());

    /* ② 非 http:// 前缀：两条样本（https 与裸域名）都只给唯一文案。 */
    const QStringList notHttp = { "https://example.com/a.mp3", "example.com/a.mp3" };
    for (const QString &input : notHttp) {
        QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
        QTest::qWait(20);
        edit->setText(input);
        btnOf(w.get(), "btn_urlConfirm")->click();
        QTest::qWait(20);
        QCOMPARE(fake.calls.size(), 0);
        QCOMPARE(subtitle->text(), QString("ONLY HTTP:// URLS ARE SUPPORTED"));
        QVERIFY(!w->findChild<QWidget *>("mUrlPopup")->isVisible());
    }

    /* ③ .mpd（大小写不敏感，query/fragment 不参与扩展名判定）：另一条文案。 */
    const QStringList dash = { "http://example.com/a.MPD", "http://example.com/a.mpd?x=1#y" };
    for (const QString &input : dash) {
        QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
        QTest::qWait(20);
        edit->setText(input);
        btnOf(w.get(), "btn_urlConfirm")->click();
        QTest::qWait(20);
        QCOMPARE(fake.calls.size(), 0);
        QCOMPARE(subtitle->text(), QString("DASH IS NOT SUPPORTED"));
        QVERIFY(!w->findChild<QWidget *>("mUrlPopup")->isVisible());
    }

    /* ④ 空白提交等同 CANCEL：不清常驻档，随后一帧仍显示上一条拒绝文案（§5.2 注记 2）。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    edit->setText("  ");
    btnOf(w.get(), "btn_urlConfirm")->click();
    QTest::qWait(20);
    QCOMPARE(fake.calls.size(), 0);
    fake.state.subtitle = "NOW PLAYING";
    inject(w.get(), &fake);
    QCOMPARE(subtitle->text(), QString("DASH IS NOT SUPPORTED"));
}

void AppUiTests::lib15_url_cancel_and_escape()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    fake.state.subtitle = "NOW PLAYING";
    inject(w.get(), &fake);
    fake.calls.clear();
    QLabel *subtitle = w->findChild<QLabel *>("mNowPlayingSubtitle");
    QWidget *popup   = w->findChild<QWidget *>("mUrlPopup");
    QLineEdit *edit  = w->findChild<QLineEdit *>("mUrlEdit");
    QVERIFY(subtitle != nullptr && popup != nullptr && edit != nullptr);

    /* ① CANCEL：零命令、subtitle 不变、浮层关闭。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    edit->setText("http://example.com/cancel.mp3");
    btnOf(w.get(), "btn_urlCancel")->click();
    QTest::qWait(20);
    QCOMPARE(fake.calls.size(), 0);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
    QVERIFY(!popup->isVisible());

    /* ② Esc 在 mUrlEdit 持焦点时同样关闭并丢弃输入（§8.11）。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    edit->setText("http://example.com/escape.mp3");
    edit->setFocus(Qt::PopupFocusReason);
    QCOMPARE(popup->focusWidget(), static_cast<QWidget *>(edit));
    QTest::keyClick(edit, Qt::Key_Escape);
    QTest::qWait(20);
    QCOMPARE(fake.calls.size(), 0);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
    QVERIFY(!popup->isVisible());

    /* ③ 重新打开：上一次的输入不保留（§8.11「每次打开清空」）。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    QVERIFY(popup->isVisible());
    QCOMPARE(edit->text(), QString());
    QCOMPARE(popup->focusWidget(), static_cast<QWidget *>(edit));
    btnOf(w.get(), "btn_urlCancel")->click();
    QTest::qWait(20);
}

void AppUiTests::lib16_drop_mixed_order_files_dirs_urls()
{
    FakeCommandPort fake;
    std::unique_ptr<DropTestWindow> w(makeDropWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);

    /* 先制造一个常驻拒绝档（URL 预检）：成功拖入属显式命令，旧档必须让位（§5.2 注记 2）。 */
    QVERIFY(QMetaObject::invokeMethod(w.get(), "requestOpenUrl"));
    QTest::qWait(20);
    w->findChild<QLineEdit *>("mUrlEdit")->setText("https://example.com/stale.mp3");
    btnOf(w.get(), "btn_urlConfirm")->click();
    QTest::qWait(20);
    QLabel *subtitle = w->findChild<QLabel *>("mNowPlayingSubtitle");
    QVERIFY(subtitle != nullptr);
    QCOMPARE(subtitle->text(), QString("ONLY HTTP:// URLS ARE SUPPORTED"));
    fake.calls.clear();

    const QString file = g_musicDir + "/drop_url.wav";
    QFile probe(file);
    QVERIFY(probe.open(QIODevice::WriteOnly));
    probe.close();
    const QString directory = g_musicDir + "/drop_url_dir";
    QDir().mkpath(directory);
    const QString url = "http://example.com/live.mp3?x=1";

    /* 混合拖入且 URL 在最前：分派顺序仍是文件 → 目录 → URL（§8.10 注记）。 */
    QMimeData mime;
    mime.setUrls(QList<QUrl>() << QUrl(url) << QUrl::fromLocalFile(directory)
                               << QUrl::fromLocalFile(file));
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    w->dropEvent(&drop);

    QVERIFY(drop.isAccepted());
    QCOMPARE(fake.calls.size(), 3);
    QCOMPARE(fake.calls.at(0).name, QString("addTrack"));
    QCOMPARE(fake.calls.at(0).args.first(), file);
    QCOMPARE(fake.calls.at(1).name, QString("addMusicDirectory"));
    QCOMPARE(fake.calls.at(1).args.first(), QDir(directory).absolutePath());
    QCOMPARE(fake.calls.at(2).name, QString("addTrack"));
    QCOMPARE(fake.calls.at(2).args.first(), url);
    /* 不做扩展名白名单与剔除计数（§8.11 代价 3）；旧拒绝档已清，下一帧回到状态文案。 */
    fake.state.subtitle = "NOW PLAYING";
    inject(w.get(), &fake);
    QCOMPARE(subtitle->text(), QString("NOW PLAYING"));
}

void AppUiTests::lib17_drop_rejects_https_or_mpd()
{
    FakeCommandPort fake;
    std::unique_ptr<DropTestWindow> w(makeDropWindow(&fake));
    m_lastWindow = w.get();
    w->show();
    QTest::qWait(30);
    fake.calls.clear();

    const QString good = g_musicDir + "/drop_reject.wav";
    QFile probe(good);
    QVERIFY(probe.open(QIODevice::WriteOnly));
    probe.close();

    /* 混入越界 URL ⇒ 整批拒绝：dragEnter 即 ignore，drop 零命令（同批本地文件也不下发）。 */
    const QStringList rejected = { "https://example.com/a.mp3", "http://example.com/a.mpd" };
    for (const QString &bad : rejected) {
        QMimeData mime;
        mime.setUrls(QList<QUrl>() << QUrl::fromLocalFile(good) << QUrl(bad));
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        w->dragEnterEvent(&enter);
        QVERIFY2(!enter.isAccepted(), qPrintable("dragEnter accepted: " + bad));

        QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        w->dropEvent(&drop);
        QVERIFY2(!drop.isAccepted(), qPrintable("drop accepted: " + bad));
        QCOMPARE(fake.calls.size(), 0);
    }

    /* 正对照：同形批只把越界项换成放行范围内的 http:// ⇒ 接受（拒绝不是恒假）。 */
    QMimeData okMime;
    okMime.setUrls(QList<QUrl>() << QUrl("http://example.com/a.mp3"));
    QDragEnterEvent okEnter(QPoint(5, 5), Qt::CopyAction, &okMime, Qt::LeftButton, Qt::NoModifier);
    w->dragEnterEvent(&okEnter);
    QVERIFY(okEnter.isAccepted());
}

// ============ LYR 区（歌词显示，规格 §8.12 / 执行票 #438）============

void AppUiTests::lyr1_empty_state_has_no_text()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    LyricsView *view = w->findChild<LyricsView *>("mLyricsView");
    QVERIFY(view != nullptr);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Empty));
    QVERIFY(view->statusText().isEmpty());
    QVERIFY(view->lines().isEmpty());

    /* 「列表里有歌」不等于「有当前曲目」：索引 -1 仍是 Empty，且不显示任何文案
       （对齐 §2.5 的沉默口径，不给空状态加引导）。 */
    fake.state.playlist          = (QStringList() << "a.wav");
    fake.state.trackIds          = (QStringList() << (g_musicDir + "/a.wav"));
    fake.state.currentTrackIndex = -1;
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Empty));
    QVERIFY(view->statusText().isEmpty());
}

void AppUiTests::lyr2_no_lrc_yields_no_lyrics()
{
    /* 三个素材同目录：零 `.lrc` / 空文件 / 只有元数据行。三档都落「无歌词」——
       错误只说这一件事，不区分原因（§8.12）。 */
    const QString dir = makeLyricsDir("no_lrc");
    writeTextFile(dir + "/bare.wav", "RIFF");
    writeTextFile(dir + "/empty.wav", "RIFF");
    writeTextFile(dir + "/empty.lrc", "");
    writeTextFile(dir + "/meta.wav", "RIFF");
    writeTextFile(dir + "/meta.lrc", "[ti:Title]\n[ar:Artist]\n[al:Album]\n[by:someone]\n");

    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake, dir));
    m_lastWindow     = w.get();
    LyricsView *view = w->findChild<LyricsView *>("mLyricsView");
    QVERIFY(view != nullptr);

    fake.state.playlist = (QStringList() << "bare.wav" << "empty.wav" << "meta.wav");
    fake.state.trackIds
        = (QStringList() << (dir + "/bare.wav") << (dir + "/empty.wav") << (dir + "/meta.wav"));

    for (int index = 0; index < 3; ++index) {
        fake.state.currentTrackIndex = index;
        fake.state.positionMs        = 1000;
        inject(w.get(), &fake);
        QCOMPARE(view->mode(), static_cast<int>(LyricsView::NoLyrics));
        QCOMPARE(view->statusText(), QString("NO LYRICS"));
        QVERIFY(view->lines().isEmpty());
    }
}

void AppUiTests::lyr3_parse_table()
{
    /* 表驱动：每种形态一条。全部是纯函数断言，不需要窗口。 */
    {
        /* 基本标签 + 三位小数：小数段按秒的小数部分解释。 */
        const Lyrics lyrics = parseLrc("[00:01.500]one\n[00:02.50]two\n[01:00]three");
        QCOMPARE(lyrics.lines.size(), 3);
        QVERIFY(lyrics.timed);
        QCOMPARE(lyrics.lines.at(0).timeMs, qint64(1500));
        QCOMPARE(lyrics.lines.at(1).timeMs, qint64(2500));
        QCOMPARE(lyrics.lines.at(2).timeMs, qint64(60000));
        QCOMPARE(lyrics.lines.at(2).text, QString("three"));
    }
    {
        /* 一行多时间标签：展开为多行，文本相同、时间各一。 */
        const Lyrics lyrics = parseLrc("[00:01.00][00:05.00]chorus");
        QCOMPARE(lyrics.lines.size(), 2);
        QCOMPARE(lyrics.lines.at(0).timeMs, qint64(1000));
        QCOMPARE(lyrics.lines.at(1).timeMs, qint64(5000));
        QCOMPARE(lyrics.lines.at(0).text, QString("chorus"));
        QCOMPARE(lyrics.lines.at(1).text, QString("chorus"));
    }
    {
        /* [offset:] 正负都生效，负偏移把词整体推晚；越零钳到 0。 */
        const Lyrics early = parseLrc("[offset:-300]\n[00:02.00]late");
        QCOMPARE(early.lines.at(0).timeMs, qint64(2300));
        const Lyrics late = parseLrc("[00:02.00]early\n[offset:800]");
        QCOMPARE(late.lines.at(0).timeMs, qint64(1200));
        const Lyrics clamped = parseLrc("[00:00.10]zero\n[offset:5000]");
        QCOMPARE(clamped.lines.at(0).timeMs, qint64(0));
    }
    {
        /* 元数据行整行忽略；不可解析的方括号组连同行尾文本一起丢（不猜）。 */
        const Lyrics lyrics = parseLrc("[ti:Title]\n[ar:Artist]\n[00:01.00]kept\n[xx:junk]dropped");
        QCOMPARE(lyrics.lines.size(), 1);
        QCOMPARE(lyrics.lines.at(0).text, QString("kept"));
    }
    {
        /* 乱序按时间稳定升序；同时间点的两行保持文件内顺序。 */
        const Lyrics lyrics = parseLrc("[00:10.00]b\n[00:02.00]a\n[00:02.00]a2\n[00:06.00]c");
        QCOMPARE(lyrics.lines.size(), 4);
        QCOMPARE(lyrics.lines.at(0).text, QString("a"));
        QCOMPARE(lyrics.lines.at(1).text, QString("a2"));
        QCOMPARE(lyrics.lines.at(2).text, QString("c"));
        QCOMPARE(lyrics.lines.at(3).text, QString("b"));
    }
    {
        /* 纯文本档：零时间标签 ⇒ 逐行保留、timed 为假；有标签时裸文本行被丢弃。 */
        const Lyrics plain = parseLrc("first line\r\nsecond line\rthird line\n");
        QCOMPARE(plain.lines.size(), 3);
        QVERIFY(!plain.timed);
        QCOMPARE(plain.lines.at(2).text, QString("third line"));
        QCOMPARE(plain.lineIndexAt(999999), -1);

        const Lyrics mixed = parseLrc("[00:01.00]timed\nloose text");
        QCOMPARE(mixed.lines.size(), 1);
        QCOMPARE(mixed.lines.at(0).text, QString("timed"));
    }
    {
        /* 边界：空文本与只有空行 ⇒ 零行（调用方据此落「无歌词」）。 */
        QVERIFY(parseLrc(QString()).isEmpty());
        QVERIFY(parseLrc("\n\n  \n").isEmpty());
    }
}

void AppUiTests::lyr4_current_line_follows_position()
{
    const Lyrics lyrics = parseLrc("[00:02.00]first\n[00:04.00]second\n[00:06.00]third");
    QCOMPARE(lyrics.lines.size(), 3);

    LyricsView view;
    view.setLyrics(lyrics);
    QCOMPARE(view.mode(), static_cast<int>(LyricsView::Lines));
    /* 前奏无高亮：首行时间之前 currentLine == -1。 */
    QCOMPARE(view.currentLine(), -1);

    view.setPositionMs(1999);
    QCOMPARE(view.currentLine(), -1);
    view.setPositionMs(2000);
    QCOMPARE(view.currentLine(), 0);
    view.setPositionMs(5999);
    QCOMPARE(view.currentLine(), 1);
    view.setPositionMs(6000);
    QCOMPARE(view.currentLine(), 2);
    /* 只前进、不回退：越过末行后停在末行。 */
    view.setPositionMs(600000);
    QCOMPARE(view.currentLine(), 2);
    QCOMPARE(view.currentText(), QString("third"));

    /* 纯文本档恒无高亮，但行内容照常可读。 */
    view.setLyrics(parseLrc("alpha\nbeta"));
    view.setPositionMs(9000);
    QCOMPARE(view.currentLine(), -1);
    QCOMPARE(view.lines().size(), 2);
    QCOMPARE(view.lines().at(1), QString("beta"));

    /* 无歌词 / 无曲目两档的占位与清空。 */
    view.setNoLyrics();
    QCOMPARE(view.mode(), static_cast<int>(LyricsView::NoLyrics));
    QCOMPARE(view.statusText(), QString("NO LYRICS"));
    view.setEmpty();
    QCOMPARE(view.mode(), static_cast<int>(LyricsView::Empty));
    QVERIFY(view.statusText().isEmpty());
}

void AppUiTests::lyr5_track_switch_clears_and_reloads()
{
    const QString dir = makeLyricsDir("switch");
    writeTextFile(dir + "/withlrc.wav", "RIFF");
    writeTextFile(dir + "/withlrc.lrc", "[00:01.00]alpha\n[00:03.00]beta\n");
    writeTextFile(dir + "/plain.wav", "RIFF");

    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake, dir));
    m_lastWindow     = w.get();
    LyricsView *view = w->findChild<LyricsView *>("mLyricsView");
    QVERIFY(view != nullptr);

    fake.state.playlist = (QStringList() << "withlrc.wav" << "plain.wav");
    fake.state.trackIds = (QStringList() << (dir + "/withlrc.wav") << (dir + "/plain.wav"));

    fake.state.currentTrackIndex = 0;
    fake.state.positionMs        = 0;
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 2);
    QCOMPARE(view->currentLine(), -1);

    fake.state.positionMs = 3500;
    inject(w.get(), &fake);
    QCOMPARE(view->currentLine(), 1);
    QCOMPARE(view->currentText(), QString("beta"));

    /* 切到无 `.lrc` 的曲目：旧词在切走这一帧即消失（不留残影、不留半帧）。 */
    fake.state.currentTrackIndex = 1;
    fake.state.positionMs        = 0;
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::NoLyrics));
    QVERIFY(view->lines().isEmpty());

    /* 切回：重新读盘（同一窗口、同一身份键缓存被换掉），位置按新帧解释。 */
    fake.state.currentTrackIndex = 0;
    fake.state.positionMs        = 3000;
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 2);
    QCOMPARE(view->currentLine(), 1);

    /* 清空列表：无当前曲目 ⇒ 空白。 */
    fake.state.playlist.clear();
    fake.state.trackIds.clear();
    fake.state.currentTrackIndex = -1;
    fake.state.positionMs        = 0;
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Empty));
    QVERIFY(view->statusText().isEmpty());
}

void AppUiTests::lyr6_locate_is_case_insensitive_and_variant_aware()
{
    /* ① 基名与扩展名大小写都不同 ⇒ 必须命中（`id` 已折叠大小写，拼路径 + exists()
       在大小写敏感卷上会失效，故实现走目录枚举）。 */
    const QString exact = makeLyricsDir("locate_exact");
    writeTextFile(exact + "/Track.wav", "RIFF");
    writeTextFile(exact + "/track.LRC", "[00:01.00]a\n");
    QCOMPARE(locateLrcFile(exact + "/Track.wav"), exact + "/track.LRC");

    /* ② 精确匹配优先于 `<基名>.<lang>.lrc` 变体。 */
    const QString both = makeLyricsDir("locate_both");
    writeTextFile(both + "/song.wav", "RIFF");
    writeTextFile(both + "/song.zh.lrc", "[00:01.00]zh\n");
    writeTextFile(both + "/song.lrc", "[00:01.00]plain\n");
    QCOMPARE(locateLrcFile(both + "/song.wav"), both + "/song.lrc");

    /* ③ 只有变体时取变体。 */
    const QString variant = makeLyricsDir("locate_variant");
    writeTextFile(variant + "/song.wav", "RIFF");
    writeTextFile(variant + "/song.zh.lrc", "[00:01.00]zh\n");
    QCOMPARE(locateLrcFile(variant + "/song.wav"), variant + "/song.zh.lrc");

    /* ④ 基名不同的 `.lrc` 不采（不猜「目录里唯一那一个」）；前缀近似也不算命中。 */
    const QString other = makeLyricsDir("locate_other");
    writeTextFile(other + "/song.wav", "RIFF");
    writeTextFile(other + "/other.lrc", "[00:01.00]x\n");
    writeTextFile(other + "/songbook.lrc", "[00:01.00]y\n");
    QVERIFY(locateLrcFile(other + "/song.wav").isEmpty());

    /* ⑤ 网络曲目与无目录段的 id 一律空：前者没有同目录概念，后者不是磁盘绝对路径。 */
    QVERIFY(locateLrcFile("http://example.com/song.mp3").isEmpty());
    QVERIFY(locateLrcFile("https://example.com/song.mp3").isEmpty());
    QVERIFY(locateLrcFile("song.wav").isEmpty());
    QVERIFY(locateLrcFile(QString()).isEmpty());

    /* ⑥ 目录不存在 ⇒ 空，不抛错、不弹窗。 */
    QVERIFY(locateLrcFile(g_missingDir + "/song.wav").isEmpty());
}

void AppUiTests::lyr7_lyrics_view_takes_cover_slot()
{
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow = w.get();

    LyricsView *view = w->findChild<LyricsView *>("mLyricsView");
    QSlider *slider  = w->findChild<QSlider *>("mDurationSlider");
    QVERIFY(view != nullptr);
    QVERIFY(slider != nullptr);

    w->resize(960, 540);
    w->show();
    QTest::qWait(80);

    /* ① 占的是原封面位的 320×320 方框：宽度不缩水，双栏结构不变。 */
    QVERIFY(view->width() >= 320);
    QVERIFY(view->height() >= 320);
    const QRect viewRect(view->mapTo(w.get(), QPoint(0, 0)), view->size());
    QVERIFY(w->rect().contains(viewRect));

    /* ② 右栏顺序：歌词在进度条之上（§7 更正六）。 */
    const QRect sliderRect(slider->mapTo(w.get(), QPoint(0, 0)), slider->size());
    QVERIFY2(viewRect.bottom() < sliderRect.top(), "lyrics view must sit above the slider");

    /* ③ 歌词区不是第二个列表控件：自绘控件才可能容下「当前行居中 + ElideRight」
       而不引入新的选择模型。祖先链上出现 QListWidget 即判不过。 */
    QVERIFY(qobject_cast<QListWidget *>(view) == nullptr);
    QVERIFY(view->findChildren<QListWidget *>().isEmpty());
}

void AppUiTests::lyr8_line_hit_test_and_elide_rule()
{
    /* 纯几何与判定（§9.7.2 `UI-LYR8`）：布局、命中、截断、文案四件事都由同一份
       纯函数结果给出——绘制与命中共用 `lineLayout()`，这里断的就是那份契约。 */
    LyricsView emptyView;
    emptyView.resize(320, 320);
    /* 无词时没有行几何：命中恒落空、提示恒为空串。 */
    QCOMPARE(emptyView.lineLayout().count, 0);
    QCOMPARE(emptyView.lineIndexAt(10), -1);
    QVERIFY(emptyView.toolTipFor(0).isEmpty());

    const QString shortLine = QStringLiteral("short");
    const QString longLine(200, QChar('a'));

    LyricsView view;
    view.resize(320, 320);
    view.setLyrics(parseLrc("[00:01.00]" + shortLine + "\n[00:02.00]" + longLine));

    const LyricsView::LineLayout layout = view.lineLayout();
    QVERIFY(layout.lineHeight > 0);
    QCOMPARE(layout.count, 2);
    QCOMPARE(layout.first, 0);

    /* ① 命中映射：逐行验证可见带内的首尾像素都落在本行；完全被裁掉的行不参与。 */
    for (int row = 0; row < layout.count; ++row) {
        const int top    = layout.originY + row * layout.lineHeight;
        const int bottom = top + layout.lineHeight - 1;
        if (bottom < 0 || top >= view.height()) {
            continue;
        }
        QCOMPARE(view.lineIndexAt(qMax(top, 0)), layout.first + row);
        QCOMPARE(view.lineIndexAt(qMin(bottom, view.height() - 1)), layout.first + row);
    }

    /* ② 空白区与越界一律 `-1`：末行之下、首行之上（若有留白）、控件外。 */
    const int belowLast = layout.originY + layout.count * layout.lineHeight;
    if (belowLast < view.height()) {
        QCOMPARE(view.lineIndexAt(belowLast), -1);
    }
    if (layout.originY > 0) {
        QCOMPARE(view.lineIndexAt(0), -1);
    }
    QCOMPARE(view.lineIndexAt(-1), -1);
    QCOMPARE(view.lineIndexAt(view.height()), -1);

    /* ③ 截断判定：短行不截、200 字的长行必截；越界下标一律「不截」。 */
    QVERIFY(!view.isLineElided(0));
    QVERIFY(view.isLineElided(1));
    QVERIFY(!view.isLineElided(-1));
    QVERIFY(!view.isLineElided(2));

    /* ④ 文案：只在被截断时给原文（`B1` 口径）——未截断行返回空串而非原文。 */
    QVERIFY(view.toolTipFor(0).isEmpty());
    QCOMPARE(view.toolTipFor(1), longLine);
    QVERIFY(view.toolTipFor(-1).isEmpty());
    QVERIFY(view.toolTipFor(2).isEmpty());

    /* ⑤ 多行滚动下命中跟随布局：当前行居中后 `first` 前移，同一 y 指向不同行。 */
    QString source;
    for (int line = 0; line < 30; ++line) {
        source += QString("[%1:%2]line%3\n")
                      .arg(line / 60, 2, 10, QChar('0'))
                      .arg(line % 60, 2, 10, QChar('0'))
                      .arg(line);
    }
    view.setLyrics(parseLrc(source));
    view.setPositionMs(15000);
    const LyricsView::LineLayout scrolled = view.lineLayout();
    QVERIFY(scrolled.first > 0);
    QCOMPARE(scrolled.first + scrolled.count <= 30, true);
    for (int row = 0; row < scrolled.count; ++row) {
        const int top    = scrolled.originY + row * scrolled.lineHeight;
        const int bottom = top + scrolled.lineHeight - 1;
        if (bottom < 0 || top >= view.height()) {
            continue;
        }
        QCOMPARE(view.lineIndexAt(qMax(top, 0)), scrolled.first + row);
        QCOMPARE(view.lineIndexAt(qMin(bottom, view.height() - 1)), scrolled.first + row);
    }
}

void AppUiTests::lyr9_tooltip_follows_elided_line()
{
    /* 呈现半边（§9.7.2 `UI-LYR9`，半自动）：真的把 `QEvent::ToolTip` 投给控件，
       断言**接管与否**与**文案**两件事。半自动的理由与真实文件无关：offscreen 宿主下
       `QToolTip` 的浮层窗口既不能可靠显示、`hideText()` 也不生效（实测直接调用
       `hideText()` 后 `isVisible()` 仍为真），故「抬头 / 收回」的目视半边留在
       §9.3 步骤 28 的人工冒烟，这里只锁能机器判定的那一半。 */
    const QString longLine(200, QChar('a'));

    LyricsView view;
    view.resize(320, 320);
    view.setLyrics(parseLrc("[00:01.00]short\n[00:02.00]" + longLine));
    view.show();
    QTest::qWait(30);

    const LyricsView::LineLayout layout = view.lineLayout();
    QCOMPARE(layout.count, 2);
    const int belowLast = layout.originY + layout.count * layout.lineHeight;
    QVERIFY(belowLast < view.height());

    /* 返回「是否接管」：接管 = 本控件决定出提示；不接管 = 交回 Qt（等同无提示）。 */
    auto sendToolTip = [&view](const QPoint &point) {
        QHelpEvent help(QEvent::ToolTip, point, view.mapToGlobal(point));
        QCoreApplication::sendEvent(&view, &help);
        return help.isAccepted();
    };

    /* 短行（未截断）：不接管——这是 `B1` 与「无条件弹」的分界。 */
    QVERIFY2(!sendToolTip(QPoint(10, layout.originY + layout.lineHeight / 2)),
             "unelided line must not take over the tooltip event");

    /* 长行（截断）：接管，且浮层文本 = 该行原文逐字。 */
    QVERIFY2(sendToolTip(QPoint(10, layout.originY + layout.lineHeight + layout.lineHeight / 2)),
             "elided line must take over the tooltip event");
    QCOMPARE(QToolTip::text(), longLine);

    /* 末行之下的空白区：不接管，不残留上一次的文案指代。 */
    QVERIFY2(!sendToolTip(QPoint(10, belowLast)),
             "blank area must not take over the tooltip event");

    QToolTip::hideText();
    view.hide();
}

void AppUiTests::lyr12_embedded_lyrics_sources_and_priority()
{
    /* 两源数据口径（§8.12 注记 / #655 / #659）：`.lrc` 优先、内嵌文本歌词兜底、不合并。
       状态帧里的 `embeddedLyrics` 是 SDK 已归一的原文，优先级只在
       `MainWindow::updateLyrics` 决定；视图不新增来源指示或控件。 */
    const QString dir = makeLyricsDir("embedded_priority");
    writeTextFile(dir + "/lrcwins.wav", "RIFF");
    writeTextFile(dir + "/lrcwins.lrc", "[00:01.00]FILE WINS\n[00:03.00]second file line\n");
    writeTextFile(dir + "/embeddedonly.wav", "RIFF");
    writeTextFile(dir + "/lrcblank.wav", "RIFF");
    writeTextFile(dir + "/lrcblank.lrc", "[ti:OnlyMeta]\n[ar:Artist]\n");
    writeTextFile(dir + "/lrcmissing.wav", "RIFF");
    writeTextFile(dir + "/lrcmissing.lrc", "");
    writeTextFile(dir + "/none.wav", "RIFF");
    writeTextFile(dir + "/embeddedmeta.wav", "RIFF");
    writeTextFile(dir + "/reload.wav", "RIFF");

    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake, dir));
    m_lastWindow     = w.get();
    LyricsView *view = w->findChild<LyricsView *>("mLyricsView");
    QVERIFY(view != nullptr);

    fake.state.playlist
        = (QStringList() << "lrcwins.wav" << "embeddedonly.wav" << "lrcblank.wav"
                         << "lrcmissing.wav" << "none.wav" << "embeddedmeta.wav" << "reload.wav");
    fake.state.trackIds = (QStringList() << (dir + "/lrcwins.wav") << (dir + "/embeddedonly.wav")
                                         << (dir + "/lrcblank.wav") << (dir + "/lrcmissing.wav")
                                         << (dir + "/none.wav") << (dir + "/embeddedmeta.wav")
                                         << (dir + "/reload.wav"));

    /* ① `.lrc` 优先：同目录 `.lrc` 有可读行时，内嵌原文整段忽略（不合并、不追加）。 */
    fake.state.currentTrackIndex = 0;
    fake.state.positionMs        = 0;
    fake.state.embeddedLyrics    = "[00:01.00]EMBEDDED LOSES\n[00:02.00]not appended";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 2);
    QCOMPARE(view->lines().at(0), QString("FILE WINS"));
    QCOMPARE(view->lines().at(1), QString("second file line"));
    QVERIFY(view->statusText().isEmpty());
    QCOMPARE(view->currentLine(), -1);

    fake.state.positionMs = 1500;
    inject(w.get(), &fake);
    QCOMPARE(view->currentLine(), 0);
    QCOMPARE(view->currentText(), QString("FILE WINS"));

    /* ② 切到无 `.lrc` 的曲目：同一帧直接显示内嵌歌词（切走即重载，不留 A 的残影）。 */
    fake.state.currentTrackIndex = 1;
    fake.state.positionMs        = 2500;
    fake.state.embeddedLyrics    = "[00:01.00]embedded line\n[00:02.00]second embedded";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 2);
    QCOMPARE(view->lines().at(0), QString("embedded line"));
    QCOMPARE(view->lines().at(1), QString("second embedded"));
    QCOMPARE(view->currentLine(), 1);
    QCOMPARE(view->currentText(), QString("second embedded"));

    /* ③ `.lrc` 只有零可读行（全元数据）：回退内嵌原文，纯文本档逐行保留、timed=false。 */
    fake.state.currentTrackIndex = 2;
    fake.state.positionMs        = 9000;
    fake.state.embeddedLyrics    = "plain embedded\ntext";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 2);
    QCOMPARE(view->lines().at(0), QString("plain embedded"));
    QCOMPARE(view->lines().at(1), QString("text"));
    QCOMPARE(view->currentLine(), -1);

    /* ④ `.lrc` 为空文件：同样回退内嵌，时间标签照常生效。 */
    fake.state.currentTrackIndex = 3;
    fake.state.positionMs        = 1200;
    fake.state.embeddedLyrics    = "[00:01.00]fallback after empty lrc";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 1);
    QCOMPARE(view->lines().at(0), QString("fallback after empty lrc"));
    QCOMPARE(view->currentLine(), 0);
    QCOMPARE(view->currentText(), QString("fallback after empty lrc"));

    /* ⑤ 两源皆无：落「无歌词」（NO LYRICS），位置帧不改变。 */
    fake.state.currentTrackIndex = 4;
    fake.state.positionMs        = 0;
    fake.state.embeddedLyrics.clear();
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::NoLyrics));
    QCOMPARE(view->statusText(), QString("NO LYRICS"));
    QVERIFY(view->lines().isEmpty());
    fake.state.positionMs = 5000;
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::NoLyrics));

    /* ⑥ 内嵌原文存在但零可读行（仅元数据标签）：等同无歌词，不退回、不留空白态。 */
    fake.state.currentTrackIndex = 5;
    fake.state.positionMs        = 0;
    fake.state.embeddedLyrics    = "[ti:Title]\n[ar:Artist]\n";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::NoLyrics));
    QCOMPARE(view->statusText(), QString("NO LYRICS"));
    QVERIFY(view->lines().isEmpty());

    /* ⑦ 同一身份键、内嵌原文变化：任一变化即重载（缓存键含内嵌原文）。 */
    fake.state.currentTrackIndex = 6;
    fake.state.positionMs        = 777;
    fake.state.embeddedLyrics    = "FIRST EMBEDDED";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 1);
    QCOMPARE(view->lines().at(0), QString("FIRST EMBEDDED"));
    fake.state.embeddedLyrics = "SECOND EMBEDDED";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 1);
    QCOMPARE(view->lines().at(0), QString("SECOND EMBEDDED"));
    QCOMPARE(fake.state.positionMs, qulonglong(777));

    /* ⑧ 切回 A：重新按 `.lrc` 优先加载，不被上一曲的内嵌原文污染。 */
    fake.state.currentTrackIndex = 0;
    fake.state.positionMs        = 500;
    fake.state.embeddedLyrics    = "[00:01.00]EMBEDDED LOSES\n";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QCOMPARE(view->lines().size(), 2);
    QCOMPARE(view->lines().at(0), QString("FILE WINS"));

    /* ⑨ 清空列表：与内嵌清空同帧落空白态（无当前曲目 ⇒ Empty，沉默不显示文案）。 */
    fake.state.playlist.clear();
    fake.state.trackIds.clear();
    fake.state.currentTrackIndex = -1;
    fake.state.positionMs        = 0;
    fake.state.embeddedLyrics.clear();
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Empty));
    QVERIFY(view->statusText().isEmpty());
    QVERIFY(view->lines().isEmpty());

    /* ⑩ 无来源指示、无新增控件：歌词区仍是自绘单控件；窗口任何 QLabel 都不出现
       来源字样或内嵌正文（来源优先级只在解析结果里体现）。 */
    fake.state.playlist          = (QStringList() << "none.wav");
    fake.state.trackIds          = (QStringList() << (dir + "/none.wav"));
    fake.state.currentTrackIndex = 0;
    fake.state.embeddedLyrics    = "CHECK NO SOURCE BADGE";
    inject(w.get(), &fake);
    QCOMPARE(view->mode(), static_cast<int>(LyricsView::Lines));
    QVERIFY(view->statusText().isEmpty());
    QVERIFY2(view->findChildren<QWidget *>().isEmpty(),
             "lyrics view must stay a single self-drawn widget");
    const QList<QLabel *> labels = w->findChildren<QLabel *>();
    for (const QLabel *label : labels) {
        const QString text = label->text();
        QVERIFY2(!text.contains("NO SOURCE BADGE"), qPrintable(text));
        QVERIFY2(!text.contains(QString::fromUtf8("内嵌")), qPrintable(text));
        QVERIFY2(!text.contains(QString::fromUtf8("来源")), qPrintable(text));
    }
}

// `lyr12` 的模型半边：`LyricsSession` 纯加载逻辑——优先级、BOM 剥离、打开失败回退、
// 重载判定与三态结果，不建窗口、不跑完整渲染链；文件读取走假 seam。
void AppUiTests::lyr13_lyrics_session_pure_priority_bom_reload()
{
    const QString dir = makeLyricsDir("lyrics_session");
    /* 真实盘上只需让 `locateLrcFile()` 能定位到 `.lrc`；内容由假 seam 提供。 */
    writeTextFile(dir + "/withlrc.wav", "RIFF");
    writeTextFile(dir + "/withlrc.lrc", "placeholder");
    writeTextFile(dir + "/broken.wav", "RIFF");
    writeTextFile(dir + "/broken.lrc", "placeholder");
    writeTextFile(dir + "/blank.wav", "RIFF");
    writeTextFile(dir + "/blank.lrc", "placeholder");
    writeTextFile(dir + "/embedonly.wav", "RIFF");
    writeTextFile(dir + "/none.wav", "RIFF");

    QStringList reads;
    LyricsSession session([&](const QString &path, QString *content) -> bool {
        reads.append(path);
        if (path.endsWith("broken.lrc")) {
            return false;
        }
        if (path.endsWith("blank.lrc")) {
            *content = "[ti:OnlyMeta]\n[ar:Artist]\n";
            return true;
        }
        if (path.endsWith("withlrc.lrc")) {
            *content = QString(QChar(0xFEFF)) + "[00:01.00]FILE WINS\n[00:03.00]second file line\n";
            return true;
        }
        return false;
    });

    /* ① `.lrc` 优先（内嵌整段忽略）+ 剥 UTF-8 BOM：首行时间标签不丢。 */
    LyricsLoad load = session.update(dir + "/withlrc.wav", "[00:01.00]EMBEDDED LOSES");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Lines));
    QCOMPARE(load.lyrics.lines.size(), 2);
    QCOMPARE(load.lyrics.lines.at(0).text, QString("FILE WINS"));
    QCOMPARE(load.lyrics.lines.at(0).timeMs, qint64(1000));
    QCOMPARE(load.lyrics.lines.at(1).text, QString("second file line"));
    QCOMPARE(load.locatedPath, dir + "/withlrc.lrc");
    QCOMPARE(load.sourcePath, dir + "/withlrc.lrc");
    QCOMPARE(load.openFailed, false);
    QCOMPARE(reads.size(), 1);

    /* ② 身份键与内嵌原文都没变：不重载、不再读文件。 */
    load = session.update(dir + "/withlrc.wav", "[00:01.00]EMBEDDED LOSES");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Unchanged));
    QVERIFY(load.lyrics.isEmpty());
    QCOMPARE(reads.size(), 1);

    /* ③ 同目录无 `.lrc`：内嵌兜底，来源路径为空、不调 reader。 */
    load = session.update(dir + "/embedonly.wav", "[00:02.00]embedded line");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Lines));
    QCOMPARE(load.lyrics.lines.size(), 1);
    QCOMPARE(load.lyrics.lines.at(0).text, QString("embedded line"));
    QCOMPARE(load.sourcePath, QString());
    QCOMPARE(load.locatedPath, QString());
    QCOMPARE(reads.size(), 1);

    /* ④ `.lrc` 打开失败：记 openFailed 并回退内嵌（纯文本档逐行保留）。 */
    load = session.update(dir + "/broken.wav", "plain embedded\ntext");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Lines));
    QCOMPARE(load.openFailed, true);
    QCOMPARE(load.locatedPath, dir + "/broken.lrc");
    QCOMPARE(load.sourcePath, QString());
    QCOMPARE(load.lyrics.lines.size(), 2);
    QCOMPARE(load.lyrics.lines.at(0).text, QString("plain embedded"));
    QCOMPARE(load.lyrics.lines.at(1).text, QString("text"));
    QCOMPARE(load.lyrics.timed, false);

    /* ⑤ `.lrc` 零可读行（仅元数据）：回退内嵌，时间标签照常生效。 */
    load = session.update(dir + "/blank.wav", "[00:01.50]fallback timed");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Lines));
    QCOMPARE(load.openFailed, false);
    QCOMPARE(load.sourcePath, QString());
    QVERIFY(load.lyrics.timed);
    QCOMPARE(load.lyrics.lines.size(), 1);
    QCOMPARE(load.lyrics.lines.at(0).text, QString("fallback timed"));
    QCOMPARE(load.lyrics.lines.at(0).timeMs, qint64(1500));

    /* ⑥ 两源皆无：NoLyrics，定位路径如实带出（供窗口日志）。 */
    load = session.update(dir + "/none.wav", QString());
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::NoLyrics));
    QVERIFY(load.lyrics.isEmpty());
    QCOMPARE(load.locatedPath, QString());

    /* ⑦ 同一身份键、内嵌原文变化：任一变化即重载。 */
    load = session.update(dir + "/none.wav", "first embedded");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Lines));
    QCOMPARE(load.lyrics.lines.at(0).text, QString("first embedded"));
    load = session.update(dir + "/none.wav", "second embedded");
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Lines));
    QCOMPARE(load.lyrics.lines.at(0).text, QString("second embedded"));

    /* ⑧ 无当前曲目：Empty（沉默口径，不碰文件）。 */
    const int readsBefore = reads.size();
    load                  = session.update(QString(), QString());
    QCOMPARE(static_cast<int>(load.outcome), static_cast<int>(LyricsOutcome::Empty));
    QVERIFY(load.lyrics.isEmpty());
    QCOMPARE(reads.size(), readsBefore);
}

// 视图状态派生与测试替身同源：`title` / `formattedDuration` / `formattedPosition`
// 只在 `deriveViewState()` 一处计算，生产发布与测试注入（`inject()`）共用。
void AppUiTests::v12_view_state_derivation_pure()
{
    PlayerViewState state;
    state.playlist          = (QStringList() << "A" << "B");
    state.currentTrackIndex = 1;
    state.durationMs        = 125000;
    state.positionMs        = 65000;
    deriveViewState(state);
    QCOMPARE(state.title, QString("B"));
    QCOMPARE(state.formattedDuration, QString("02:05"));
    QCOMPARE(state.formattedPosition, QString("01:05"));

    /* 越界 / 空列表：标题回落占位符；格式化只看原始毫秒。 */
    state.currentTrackIndex = 2;
    state.durationMs        = 0;
    state.positionMs        = 0;
    deriveViewState(state);
    QCOMPARE(state.title, QString("—"));
    QCOMPARE(state.formattedDuration, QString("00:00"));
    QCOMPARE(state.formattedPosition, QString("00:00"));

    state.currentTrackIndex = -1;
    deriveViewState(state);
    QCOMPARE(state.title, QString("—"));

    /* 生产发布路径与测试注入同源：inject() 先派生再渲染，测试只填原始事实。 */
    FakeCommandPort fake;
    std::unique_ptr<MainWindow> w(makeWindow(&fake));
    m_lastWindow                 = w.get();
    fake.state.playlist          = (QStringList() << "A" << "Song B");
    fake.state.currentTrackIndex = 1;
    fake.state.durationMs        = 125000;
    fake.state.positionMs        = 65000;
    inject(w.get(), &fake);
    QCOMPARE(w->findChild<QLabel *>("mNowPlayingTitle")->text(), QString("Song B"));
    QCOMPARE(w->findChild<QLabel *>("mDurationLabel")->text(), QString("02:05"));
    QCOMPARE(w->findChild<QLabel *>("mPositionLabel")->text(), QString("01:05"));
}

void AppUiTests::shape1_install_state_skips_default_probe()
{
    /* 安装态（无 marker）不做曲库默认探测（§4.4）。判据两条：
       ① 启动期 `addMusicDirectory` 零调用；
       ② 空根下重复触发重扫也不调用 —— 这条锁的是 `scanLibraryRoot()` 的空根守卫：
          缺守卫时 `QDir("").absolutePath()` 会落到进程工作目录且 `exists()` 为真，
          安装态首次启动就会去扫 cwd（PKG-M7）。
       即便 `<exe>/music` 存在也不得被当成默认曲库：安装目录里的 music/ 是用户数据。 */
    removePortableMarker();
    removeIni("library/music_root");

    const QString exeRoot = QCoreApplication::applicationDirPath() + "/music";
    TempDirGuard exeMusic(exeRoot); /* 只在本次创建时于析构删除，不碰用户已有目录 */
    QVERIFY(QDir(exeRoot).exists()); /* 前提：目录确实存在，否则下方断言不成证据 */

    FakeCommandPort fake;
    AppUiPorts ports; /* 不注入曲库根：走 键 > 默认探测 这条解析链 */
    std::unique_ptr<MainWindow> w(makeWindowWithPorts(&fake, ports));
    m_lastWindow = w.get();

    QCOMPARE(fake.countOf("addMusicDirectory"), 0);
    QVERIFY(!QSettings().contains("library/music_root"));

    QPushButton *rescan = btnOf(w.get(), "btn_rescan");
    QVERIFY(rescan != nullptr);
    QVERIFY(rescan->isEnabled()); /* 保证下面这次点击不是空转 */
    rescan->click();
    QCOMPARE(fake.countOf("addMusicDirectory"), 0);
}

int main(int argc, char *argv[])
{
    QCoreApplication::setOrganizationName("SoundBridge");
    QCoreApplication::setApplicationName("SoundBridge");
    QApplication app(argc, argv);

    /* MainWindow 内部会调用 LogPrintf——未初始化时 LogApi 兜底建固定名
       "./log"（ctest -j 撞名 EIO 的老坑），所以测试必须抢先初始化 pid 化目录。 */
    const QString logRoot = pidLogRoot();
    QDir().mkpath(logRoot);
    soundbridge::LogConfig logConfig;
    logConfig.directory  = logRoot.toStdString();
    logConfig.filePrefix = "app_ui_tests";
    soundbridge::InitializeLogging(logConfig);

    /* QSettings 隔离（§9.7.3）：只有 IniFormat 下 setPath 才生效；
       Windows 默认 NativeFormat 会写注册表。 */
    QSettings::setDefaultFormat(QSettings::IniFormat);
    const QString tmpRoot
        = QDir::tempPath() + QString("/app_ui_tests_%1").arg(sb_test::processId());
    QDir().mkpath(tmpRoot);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmpRoot);

    qRegisterMetaType<PlayerViewState>("PlayerViewState");

    AppUiTests tc;
    const int rc = QTest::qExec(&tc, argc, argv);
    QDir(tmpRoot).removeRecursively();
    return rc;
}

#include "AppUiTests.moc"
