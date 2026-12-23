// ABI 面编译期守卫（地图 #590 / 裁决 #592；事实底见 docs/research/abi-guard-facts.md）。
//
// 本 TU 只含 static_assert，不定义函数/对象、不生成符号（libsdk.a 符号面不变）：
//   1) 布局/偏移：ErrorInfo / TrackInfo / PlayerConfig / LogConfig 的 sizeof 与 offsetof；
//   2) 枚举：公开枚举 sizeof == 4，PlayerState / PlaybackMode / LogLevel 的隐式值；
//   3) 形态 traits：Player / PlayerCallbacks 的抽象、虚析构、多态、标准布局、可拷贝性；
//   4) PlayerCallbacks 纯虚集合：6 个虚函数的签名钉子 + 本 TU 内 ProbeCallbacks 全 override；
//   5) Player 公开签名：31 个公开成员函数逐项 is_same + 构造函数 is_constructible；
//   6) 公开自由函数：7 个非重载函数签名。
// 审计层见 scripts/audit_invariants.py 的 audit_abi()（version.h 宏 ↔ 文档不变式锚）。
//
// 升版纪律（改 ABI 时同一提交）：改 sdk/include/soundbridge/version.h 的
// SOUNDBRIDGE_ABI_VERSION，并在 doc/error-and-instrumentation-spec.md 末尾追加
// 纯新增注记使「`SOUNDBRIDGE_ABI_VERSION` **N**」形态的最后一条匹配为新值
// （既有不变式行原文不动），并按需更新本文件断言。文档闸与审计脚本均不硬编码值。
// 已知局限：宏与文档锚同边一起漏改不会报；PlayerCallbacks 虚表槽位顺序对调抓不到。

#include "soundbridge/sdk.h"

#include <cstddef>
#include <list>
#include <string>
#include <type_traits>
#include <vector>

namespace soundbridge {
namespace {

    // ---------------------------------------------------------------- 布局 / 偏移

    static_assert(sizeof(ErrorInfo) == 24, "ABI: sizeof(ErrorInfo) changed");
    static_assert(std::is_standard_layout<ErrorInfo>::value,
                  "ABI: ErrorInfo must be standard layout");
    static_assert(offsetof(ErrorInfo, module) == 0, "ABI: ErrorInfo::module offset changed");
    static_assert(offsetof(ErrorInfo, severity) == 4, "ABI: ErrorInfo::severity offset changed");
    static_assert(offsetof(ErrorInfo, recoverable) == 8,
                  "ABI: ErrorInfo::recoverable offset changed");
    static_assert(offsetof(ErrorInfo, action) == 12, "ABI: ErrorInfo::action offset changed");
    static_assert(offsetof(ErrorInfo, message) == 16, "ABI: ErrorInfo::message offset changed");

    static_assert(sizeof(TrackInfo) == 72, "ABI: sizeof(TrackInfo) changed");
    static_assert(std::is_standard_layout<TrackInfo>::value,
                  "ABI: TrackInfo must be standard layout");
    static_assert(offsetof(TrackInfo, index) == 0, "ABI: TrackInfo::index offset changed");
    static_assert(offsetof(TrackInfo, name) == 8, "ABI: TrackInfo::name offset changed");
    static_assert(offsetof(TrackInfo, id) == 40, "ABI: TrackInfo::id offset changed");

    static_assert(sizeof(PlayerConfig) == 40, "ABI: sizeof(PlayerConfig) changed");
    static_assert(sizeof(LogConfig) == 72, "ABI: sizeof(LogConfig) changed");

    // ---------------------------------------------------------------- 枚举

    static_assert(sizeof(ErrorModule) == 4, "ABI: sizeof(ErrorModule) changed");
    static_assert(sizeof(ErrorSeverity) == 4, "ABI: sizeof(ErrorSeverity) changed");
    static_assert(sizeof(ErrorAction) == 4, "ABI: sizeof(ErrorAction) changed");
    static_assert(sizeof(ErrorCode) == 4, "ABI: sizeof(ErrorCode) changed");
    static_assert(sizeof(LogLevel) == 4, "ABI: sizeof(LogLevel) changed");
    static_assert(sizeof(PlayerState) == 4, "ABI: sizeof(PlayerState) changed");
    static_assert(sizeof(PlaybackMode) == 4, "ABI: sizeof(PlaybackMode) changed");

    static_assert(static_cast<int>(PlayerState::Playing) == 0, "ABI: PlayerState::Playing changed");
    static_assert(static_cast<int>(PlayerState::Paused) == 1, "ABI: PlayerState::Paused changed");
    static_assert(static_cast<int>(PlayerState::Stopped) == 2, "ABI: PlayerState::Stopped changed");

    static_assert(static_cast<int>(PlaybackMode::Sequential) == 0,
                  "ABI: PlaybackMode::Sequential changed");
    static_assert(static_cast<int>(PlaybackMode::Loop) == 1, "ABI: PlaybackMode::Loop changed");
    static_assert(static_cast<int>(PlaybackMode::Random) == 2, "ABI: PlaybackMode::Random changed");
    static_assert(static_cast<int>(PlaybackMode::SingleOnce) == 3,
                  "ABI: PlaybackMode::SingleOnce changed");
    static_assert(static_cast<int>(PlaybackMode::SingleLoop) == 4,
                  "ABI: PlaybackMode::SingleLoop changed");

    static_assert(static_cast<int>(LogLevel::Info) == 0, "ABI: LogLevel::Info changed");
    static_assert(static_cast<int>(LogLevel::Warning) == 1, "ABI: LogLevel::Warning changed");
    static_assert(static_cast<int>(LogLevel::Error) == 2, "ABI: LogLevel::Error changed");
    static_assert(static_cast<int>(LogLevel::Fatal) == 3, "ABI: LogLevel::Fatal changed");
    static_assert(static_cast<int>(LogLevel::Debug) == 4, "ABI: LogLevel::Debug changed");
    static_assert(static_cast<int>(LogLevel::Verbose) == 5, "ABI: LogLevel::Verbose changed");

    // ---------------------------------------------------------------- 类型形态

    static_assert(std::is_abstract<PlayerCallbacks>::value,
                  "ABI: PlayerCallbacks must stay abstract");
    static_assert(std::has_virtual_destructor<PlayerCallbacks>::value,
                  "ABI: PlayerCallbacks virtual destructor changed");
    static_assert(!std::has_virtual_destructor<Player>::value,
                  "ABI: Player must not have a virtual destructor");
    static_assert(!std::is_polymorphic<Player>::value, "ABI: Player must not become polymorphic");
    static_assert(std::is_standard_layout<Player>::value, "ABI: Player must stay standard layout");
    static_assert(!std::is_copy_constructible<Player>::value,
                  "ABI: Player must stay non-copy-constructible");
    static_assert(!std::is_copy_assignable<Player>::value,
                  "ABI: Player must stay non-copy-assignable");
    static_assert(sizeof(Player) == sizeof(void *), "ABI: Player must stay one pointer (pimpl)");
    static_assert(std::is_constructible<Player, PlayerCallbacks *, const PlayerConfig &>::value,
                  "ABI: Player constructor signature changed");

    // ---------------------------------------------------------------- PlayerCallbacks 纯虚集合

    typedef void (PlayerCallbacks::*OnStateChanged)(PlayerState);
    typedef void (PlayerCallbacks::*OnTrackChanged)(int);
    typedef void (PlayerCallbacks::*OnU64)(uint64_t);
    typedef void (PlayerCallbacks::*OnPlaylistChanged)(const std::list<TrackInfo> &);
    typedef void (PlayerCallbacks::*OnError)(ErrorCode, const std::string &, int,
                                             const std::string &, const std::string &);

    static_assert(std::is_same<decltype(&PlayerCallbacks::onStateChanged), OnStateChanged>::value,
                  "ABI: PlayerCallbacks::onStateChanged signature changed");
    static_assert(std::is_same<decltype(&PlayerCallbacks::onTrackChanged), OnTrackChanged>::value,
                  "ABI: PlayerCallbacks::onTrackChanged signature changed");
    static_assert(std::is_same<decltype(&PlayerCallbacks::onDurationChanged), OnU64>::value,
                  "ABI: PlayerCallbacks::onDurationChanged signature changed");
    static_assert(std::is_same<decltype(&PlayerCallbacks::onPositionChanged), OnU64>::value,
                  "ABI: PlayerCallbacks::onPositionChanged signature changed");
    static_assert(
        std::is_same<decltype(&PlayerCallbacks::onPlaylistChanged), OnPlaylistChanged>::value,
        "ABI: PlayerCallbacks::onPlaylistChanged signature changed");
    static_assert(std::is_same<decltype(&PlayerCallbacks::onError), OnError>::value,
                  "ABI: PlayerCallbacks::onError signature changed");

    struct ProbeCallbacks : PlayerCallbacks {
        void onStateChanged(PlayerState) override { }
        void onTrackChanged(int) override { }
        void onDurationChanged(uint64_t) override { }
        void onPositionChanged(uint64_t) override { }
        void onPlaylistChanged(const std::list<TrackInfo> &) override { }
        void onError(ErrorCode, const std::string &, int, const std::string &,
                     const std::string &) override
        {
        }
    };

    static_assert(!std::is_abstract<ProbeCallbacks>::value,
                  "ABI: PlayerCallbacks pure-virtual set / signature changed");

    // ---------------------------------------------------------------- Player 公开成员签名（31）

    typedef void (Player::*PlayerVoid)();
    typedef void (Player::*PlayerSetString)(const std::string &);
    typedef void (Player::*PlayerSetInt)(int);
    typedef void (Player::*PlayerSetBool)(bool);
    typedef void (Player::*PlayerSetU64)(uint64_t);
    typedef void (Player::*PlayerMoveTrack)(int, int);
    typedef void (Player::*PlayerSetOrder)(const std::vector<int> &);
    typedef void (Player::*PlayerSetMode)(PlaybackMode);
    typedef int (Player::*PlayerIntConst)() const;
    typedef uint64_t (Player::*PlayerU64Const)() const;
    typedef uint64_t (Player::*PlayerU64IntConst)(int) const;
    typedef std::string (Player::*PlayerStringConst)() const;
    typedef std::string (Player::*PlayerStringIntConst)(int) const;
    typedef TrackRecord (Player::*PlayerTrackRecordIntConst)(int) const;
    typedef std::vector<TrackRecord> (Player::*PlayerTrackRecordsConst)() const;
    typedef PlayerState (Player::*PlayerStateConst)() const;
    typedef PlaybackMode (Player::*PlayerModeConst)() const;
    typedef bool (Player::*PlayerBoolConst)() const;

    static_assert(std::is_same<decltype(&Player::addMusicDirectory), PlayerSetString>::value,
                  "ABI: Player::addMusicDirectory signature changed");
    static_assert(std::is_same<decltype(&Player::play), PlayerVoid>::value,
                  "ABI: Player::play signature changed");
    static_assert(std::is_same<decltype(&Player::pause), PlayerVoid>::value,
                  "ABI: Player::pause signature changed");
    static_assert(std::is_same<decltype(&Player::stop), PlayerVoid>::value,
                  "ABI: Player::stop signature changed");
    static_assert(std::is_same<decltype(&Player::seek), PlayerSetU64>::value,
                  "ABI: Player::seek signature changed");
    static_assert(std::is_same<decltype(&Player::next), PlayerVoid>::value,
                  "ABI: Player::next signature changed");
    static_assert(std::is_same<decltype(&Player::previous), PlayerVoid>::value,
                  "ABI: Player::previous signature changed");
    static_assert(std::is_same<decltype(&Player::setCurrentTrack), PlayerSetInt>::value,
                  "ABI: Player::setCurrentTrack signature changed");
    static_assert(std::is_same<decltype(&Player::trackCount), PlayerIntConst>::value,
                  "ABI: Player::trackCount signature changed");
    static_assert(std::is_same<decltype(&Player::addTrack), PlayerSetString>::value,
                  "ABI: Player::addTrack signature changed");
    static_assert(std::is_same<decltype(&Player::removeTrack), PlayerSetInt>::value,
                  "ABI: Player::removeTrack signature changed");
    static_assert(std::is_same<decltype(&Player::clearPlaylist), PlayerVoid>::value,
                  "ABI: Player::clearPlaylist signature changed");
    static_assert(std::is_same<decltype(&Player::moveTrack), PlayerMoveTrack>::value,
                  "ABI: Player::moveTrack signature changed");
    static_assert(std::is_same<decltype(&Player::setPlaylistOrder), PlayerSetOrder>::value,
                  "ABI: Player::setPlaylistOrder signature changed");
    static_assert(std::is_same<decltype(&Player::state), PlayerStateConst>::value,
                  "ABI: Player::state signature changed");
    static_assert(std::is_same<decltype(&Player::duration), PlayerU64Const>::value,
                  "ABI: Player::duration signature changed");
    static_assert(std::is_same<decltype(&Player::position), PlayerU64Const>::value,
                  "ABI: Player::position signature changed");
    static_assert(std::is_same<decltype(&Player::currentTrackName), PlayerStringConst>::value,
                  "ABI: Player::currentTrackName signature changed");
    static_assert(std::is_same<decltype(&Player::trackDuration), PlayerU64IntConst>::value,
                  "ABI: Player::trackDuration signature changed");
    static_assert(std::is_same<decltype(&Player::trackDirectory), PlayerStringIntConst>::value,
                  "ABI: Player::trackDirectory signature changed");
    static_assert(std::is_same<decltype(&Player::trackLyrics), PlayerStringIntConst>::value,
                  "ABI: Player::trackLyrics signature changed");
    static_assert(std::is_same<decltype(&Player::trackRecord), PlayerTrackRecordIntConst>::value,
                  "ABI: Player::trackRecord signature changed");
    static_assert(std::is_same<decltype(&Player::trackRecords), PlayerTrackRecordsConst>::value,
                  "ABI: Player::trackRecords signature changed");
    static_assert(std::is_same<decltype(&Player::setPlaybackMode), PlayerSetMode>::value,
                  "ABI: Player::setPlaybackMode signature changed");
    static_assert(std::is_same<decltype(&Player::playbackMode), PlayerModeConst>::value,
                  "ABI: Player::playbackMode signature changed");
    static_assert(std::is_same<decltype(&Player::setAutoSkipOnError), PlayerSetBool>::value,
                  "ABI: Player::setAutoSkipOnError signature changed");
    static_assert(std::is_same<decltype(&Player::autoSkipOnError), PlayerBoolConst>::value,
                  "ABI: Player::autoSkipOnError signature changed");
    static_assert(std::is_same<decltype(&Player::setVolume), PlayerSetInt>::value,
                  "ABI: Player::setVolume signature changed");
    static_assert(std::is_same<decltype(&Player::volume), PlayerIntConst>::value,
                  "ABI: Player::volume signature changed");
    static_assert(std::is_same<decltype(&Player::setMuted), PlayerSetBool>::value,
                  "ABI: Player::setMuted signature changed");
    static_assert(std::is_same<decltype(&Player::muted), PlayerBoolConst>::value,
                  "ABI: Player::muted signature changed");

    // ---------------------------------------------------------------- 公开自由函数签名（7
    // 个非重载）

    typedef const ErrorInfo &(*GetErrorInfoFn)(ErrorCode);
    typedef std::string (*FormatErrorFn)(ErrorCode, const std::string &);
    typedef bool (*InitializeLoggingFn)(const LogConfig &);
    typedef bool (*IsLoggingInitializedFn)();
    typedef void (*LogMessageFn)(LogLevel, const char *, const std::string &);
    typedef void (*LogPrintfFn)(LogLevel, const char *, const char *, ...);
    typedef void (*LogPrintfWithTraceFn)(LogLevel, const char *, const std::string &, const char *,
                                         ...);

    static_assert(std::is_same<decltype(&GetErrorInfo), GetErrorInfoFn>::value,
                  "ABI: GetErrorInfo signature changed");
    static_assert(std::is_same<decltype(&FormatError), FormatErrorFn>::value,
                  "ABI: FormatError signature changed");
    static_assert(std::is_same<decltype(&InitializeLogging), InitializeLoggingFn>::value,
                  "ABI: InitializeLogging signature changed");
    static_assert(std::is_same<decltype(&IsLoggingInitialized), IsLoggingInitializedFn>::value,
                  "ABI: IsLoggingInitialized signature changed");
    static_assert(std::is_same<decltype(&LogMessage), LogMessageFn>::value,
                  "ABI: LogMessage signature changed");
    static_assert(std::is_same<decltype(&LogPrintf), LogPrintfFn>::value,
                  "ABI: LogPrintf signature changed");
    static_assert(std::is_same<decltype(&LogPrintfWithTrace), LogPrintfWithTraceFn>::value,
                  "ABI: LogPrintfWithTrace signature changed");

} // namespace
} // namespace soundbridge
