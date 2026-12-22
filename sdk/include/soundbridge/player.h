#pragma once

#include "error.h"
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace soundbridge {

enum class PlayerState { Playing, Paused, Stopped };

enum class PlaybackMode { Sequential, Loop, Random, SingleOnce, SingleLoop };

struct TrackInfo {
    int index;
    std::string name;
    // 派生身份键：由 fullPath 归一化而来（绝对化 + 词法归一 + 分隔符统一 '/' +
    // Windows 大小写折叠），跨扫描稳定，用于收藏等跨会话标注（ADR 0014）。
    // 允许为空：没有路径的来源（将来的流式条目）为空。**不保证列表内唯一**——
    // addMusic 无去重，同一路径入列两次会得到两条同 id 记录，不得当唯一键做索引。
    std::string id;
};

// 发布点快照里一条曲目的全字段只读拷贝（契约 §4.7）：字段口径与 onPlaylistChanged
// 发布点同批构建的 MusicIndex 快照一一对应。越界读取返回默认记录
// （index == -1、空串、durationMs == 0）。
struct TrackRecord {
    int index           = -1;
    std::string name;
    std::string id;
    uint64_t durationMs = 0;
    std::string directory;
    std::string lyrics;
};

struct PlayerConfig {
    std::string logDirectory;
    bool autoSkipOnError = true;
};

// 回调在 SDK 内部单一串行线程上同步发出，不在调用者线程、不并发。
// 调用方自行 marshal 到自己的线程。回调内禁止调用 Player 的任何控制命令，
// 禁止析构 Player，禁止抛异常。callbacks 由调用方持有，须活过 Player 析构；
// 停机期间不保证也不发送任何回调。
//
// 完整契约（状态取值、回调顺序、控制命令语义、错误先后）见
// doc/player-state-contract.md。
class PlayerCallbacks {
public:
    virtual ~PlayerCallbacks()                                         = default;
    virtual void onStateChanged(PlayerState state)                     = 0;
    virtual void onTrackChanged(int index)                             = 0;
    virtual void onDurationChanged(uint64_t durationMs)                = 0;
    virtual void onPositionChanged(uint64_t positionMs)                = 0;
    virtual void onPlaylistChanged(const std::list<TrackInfo> &tracks) = 0;
    virtual void onError(ErrorCode code, const std::string &detail, int trackIndex,
                         const std::string &path, const std::string &traceId)
        = 0;
};

class Player {
public:
    explicit Player(PlayerCallbacks *callbacks, const PlayerConfig &config);
    ~Player();

    Player(const Player &)            = delete;
    Player &operator=(const Player &) = delete;

    // Playback control
    void addMusicDirectory(const std::string &path);
    void play();
    void pause();
    void stop();
    void seek(uint64_t positionMs);

    // Playlist navigation
    void next();
    void previous();
    void setCurrentTrack(int index);
    int trackCount() const;

    // Playlist editing（ADR 0018，契约见 doc/player-state-contract.md §4.1）
    // 三条命令都是 `void` + 纯入队：结果经回调与查询可见，调用者线程不做文件系统访问。
    // - addTrack：单个文件（传目录丢弃）；允许重复路径；只在列表原本为空时设为当前曲目，
    //   不自动播放。失败发一次 onError(index == -1)，列表不变。
    // - removeTrack：下标按「执行时刻」解释；越界丢弃。删的是当前曲目时按播放模式补位
    //   （列表非空就一定有当前曲目），Playing 保持 Playing，变空则停止。
    // - clearPlaylist：空列表上为幂等丢弃；非空则变为「无当前曲目」，Playing/Paused → Stopped。
    // 回调顺序：onPlaylistChanged 先于同一命令引发的 onTrackChanged；当前曲目未换、
    // 仅其 index 因压缩重排而改变时，也会补发一次 onTrackChanged(新下标)。
    void addTrack(const std::string &path);
    void removeTrack(int index);
    void clearPlaylist();

    // 重排与整序（契约 §4.5）：同为 `void` + 纯入队，静默丢弃零回调。
    // - moveTrack：`to` 以「移除该条之后」的序列解释，即移动完成后的最终下标；
    //   `[A,B,C]` 上 moveTrack(0, 2) ⇒ `[B,C,A]`。空列表 / 越界 / from == to 丢弃。
    // - setPlaylistOrder：入参必须是「现有下标的排列」（长度 == trackCount()、每个下标
    //   恰出现一次），否则丢弃。只能改顺序，不能改成员或条目内容。
    // 成功各发一次 onPlaylistChanged；当前曲目下标因此变化时补发 onTrackChanged，PL 在前。
    // 两者都不中断播放、不重开解码、位置不回零；无失败分支（零文件系统访问）。
    void moveTrack(int from, int to);
    void setPlaylistOrder(const std::vector<int> &order);

    // State queries
    PlayerState state() const;
    uint64_t duration() const;
    uint64_t position() const;
    std::string currentTrackName() const;
    // 列表里第 index 条的**标称时长**（毫秒）。**非虚成员函数**，ABI 不变
    // （契约见 doc/player-state-contract.md §4.3）：
    // - 读的是 onPlaylistChanged 发布点建的快照，**不**活读内部条目；不入队、
    //   不碰 WorkQueue，属纯读取，可从回调内调用。
    // - index 越界、或该条标称时长未知，均返回 0（0 的语义见同文档 §7：
    //   SDK 不区分「未知时长」与「零长度素材」）。
    // - 列表变化后旧下标即失效；调用方以 onPlaylistChanged 为准刷新快照。
    uint64_t trackDuration(int index) const;
    // 列表里第 index 条所在的**目录**。**非虚成员函数**，ABI 不变
    // （契约见 doc/player-state-contract.md §4.4）：
    // - 返回 SDK 归一化的绝对目录（分隔符 '/'、含末尾 '/'），与内部 fileDir 同形；
    //   SDK 不返回相对路径——它不保存扫描根，相对化归调用方。
    // - 读的是 onPlaylistChanged 发布点建的同一批快照；不入队、可从回调内调用。
    // - index 越界、来源是 http(s) URL（fileDir 此时只是 URL 前缀）、
    //   或无路径来源，均返回**空串**。
    std::string trackDirectory(int index) const;
    // 列表里第 index 条的**内嵌歌词原文**。**非虚成员函数**，ABI 不变
    // （契约见 doc/player-state-contract.md §4.6）：
    // - 返回探测期从容器文本歌词标签解析并归一化后的**原文**（合法 UTF-8、
    //   无前导 BOM / 无 NUL、≤ 64 KiB、≤ 2048 行）；SDK 不解析 LRC、不按来源合并，
    //   优先级（同目录 `.lrc` 优先、内嵌兜底）归调用方（app）。
    // - 读的是 onPlaylistChanged 发布点建的同一批快照，**不**活读内部条目；不入队、
    //   不碰 WorkQueue，属纯读取，可从回调内调用。
    // - index 越界、未知、无标签、仅空白、被拒（畸形 / 编码 / 超限）一律返回**空串**；
    //   被拒时 SDK 在探测期对每文件至多发一条 WARN 日志（带 path / reason / bytes，
    //   不打印歌词正文），探测与入列不受影响。
    // - 列表变化后旧下标即失效；调用方以 onPlaylistChanged 为准刷新快照。
    std::string trackLyrics(int index) const;
    // 发布点快照里第 index 条的**整条曲目记录**。**非虚成员函数**，ABI 不变
    // （契约见 doc/player-state-contract.md §4.7）：
    // - 一次返回 index / name / id / durationMs / directory / lyrics；字段取值与
    //   trackDuration / trackDirectory / trackLyrics 及 TrackInfo 出自同一份快照。
    // - 读的是 onPlaylistChanged 发布点建的快照，**不**活读内部条目；不入队、
    //   不碰 WorkQueue，属纯读取，可从回调内调用。
    // - index 越界返回默认记录（index == -1、空串、0）；列表变化后旧下标即失效。
    TrackRecord trackRecord(int index) const;
    // 发布点快照的**全部曲目记录**（按列表顺序；每条的 index 即其位置）。
    // **非虚成员函数**，ABI 不变（契约见 doc/player-state-contract.md §4.7）：
    // - 一次读取整表；尚未发布或列表为空时返回空表。纯读取，可从回调内调用。
    // - 字段口径与 trackRecord(index) 逐项相同；旧单字段查询是同一快照上的薄委托。
    std::vector<TrackRecord> trackRecords() const;

    // Settings
    void setPlaybackMode(PlaybackMode mode);
    PlaybackMode playbackMode() const;
    void setAutoSkipOnError(bool enabled);
    bool autoSkipOnError() const;

    // 音量（软件增益，ADR 0013）：0–100 整数，100 = 增益 1.0 原样输出，
    // 0 = 输出全零 PCM；越界按端点钳制，不报错。不支持 >100（不做软件放大）。
    // 静音是与取值正交的独立布尔：静音不改 volume()，取消静音回到原值。
    // 生效有排队延迟——稳态设备队列约 256 KiB，改动在已排队 PCM 播完后才可听
    // （≈1.5 s 量级），不承诺毫秒级上限。跨曲目 / stop-play / 设备重开保持。
    void setVolume(int percent);
    int volume() const;
    void setMuted(bool muted);
    bool muted() const;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace soundbridge
