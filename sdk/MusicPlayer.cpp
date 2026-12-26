#include "MusicPlayer.h"
#include "AudioBuffer.h"
#include "AudioDevice.h"
#include "IAudioDevice.h"
#include "LogApi.h"
#include "LogWrapper.h"
#include "MusicPlayList.h"
#include "PcmGain.hpp"
#include "PositionSession.h"
#include "PrefillGate.h"
#include "WorkQueue.hpp"
#include <chrono>
#include <cstring>
#include <functional>
#include <list>
#include <mutex>
#include <sstream>
#include <utility>

namespace sdk {

#define LOG_TAG "MusicPlayer"

namespace {

    // 当前播放会话：唯一持有当前曲目（加锁）并回答「当前曲目 / 属于它的任务 / uid 是否当前」。
    // 取代散落在 Impl 里的环境锁拷贝与各处手写的 task->trackUid == cur->uid 判据。
    class CurrentPlayback {
    public:
        CurrentPlayback()
            : m_mutex()
            , m_track()
        {
        }

        // 取当前曲目快照；无当前曲目返回空指针。
        MusicPropertiesPtr track() const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_track;
        }

        // 发布点写入当前曲目（空指针等价清空）。
        void publish(const MusicPropertiesPtr &track)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_track = track;
        }

        void clear() { publish(MusicPropertiesPtr()); }

        // 当前曲目 uid；无当前曲目返回 0（uid 从 1 起分配）。
        uint64_t currentUid() const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_track != nullptr ? m_track->uid : 0;
        }

        // 任务是否属于当前曲目：只比 uid（index 会被压缩重排就地改掉）。
        bool ownsTask(const PlaybackTaskPtr &task) const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_track != nullptr && task != nullptr && task->trackUid == m_track->uid;
        }

        // 取属于当前曲目的任务；不属于或为空时返回空。
        PlaybackTaskPtr ownedTask(const PlaybackTaskPtr &task) const
        {
            return ownsTask(task) ? task : PlaybackTaskPtr();
        }

        // uid 是否仍是当前曲目。
        bool isCurrentTrack(uint64_t uid) const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_track != nullptr && m_track->uid == uid;
        }

    private:
        mutable std::mutex m_mutex;
        MusicPropertiesPtr m_track;
    };

} // namespace

class MusicPlayer::Impl : public MusicPlayListCallback {
public:
    Impl(MusicPlayerListener *listener, std::string &logDir);
    ~Impl();
    // player
    void addMusicDir(const std::string &dir);
    void play();
    void pause();
    void stop();
    MusicPlayerState state();
    void setPosition(uint64_t pos);

    // list
    void next();
    void previous();
    void setCurrentIndex(int index);
    int getMusicCount();
    void addTrack(const std::string &path);
    void removeTrack(int index);
    void clearPlaylist();
    void moveTrack(int from, int to);
    void setPlaylistOrder(const std::vector<int> &order);
    void setPlaybackMode(MusicPlaybackMode mode);
    MusicPlaybackMode playbackMode() const;
    void setAutoSkipOnError(bool enabled);
    bool autoSkipOnError() const;
    // 音量（软件增益，ADR 0013）：0–100，100 = 原样输出；静音与取值正交。
    void setVolume(int percent);
    int volume() const;
    void setMuted(bool muted);
    bool muted() const;
    size_t queuedBytesForTest() const;
    StreamMetrics metricsForTest() const;
    bool retiredTaskExpiredForTest() const;
    bool setAudioDeviceForTest(std::shared_ptr<IAudioDevice> device);

protected:
    void _addMusic(const std::string &musicPath);
    void _play();
    void _pause();
    void _stop();
    // 关闭音频设备的唯一出口：_stop 与析构都走这里。调用方必须保证控制队列已静止
    // （析构先 m_workQueue.shutdown()），否则会与队列线程中的 _stop 并发关同一个设备。
    void _releaseAudio();
    void _setPosition(uint64_t pos);
    void _next();
    void _previous();
    void _setCurrentIndex(int index);
    void _addTrack(const std::string &path);
    void _removeTrack(int index);
    void _clearPlaylist();
    void _moveTrack(int from, int to);
    void _setPlaylistOrder(const std::vector<int> &order);
    // 列表变空（或无落点可补）后的终态：停消费线程、丢任务、关设备、清当前曲目、
    // 落 Stopped。不能复用 _stop()——后者要求当前曲目非空。
    void _stopAfterPlaylistEmptied();

protected:
    virtual void putMusicPlayListCurBuf(MusicPropertiesPtr property);
    virtual void updateMusicList(std::vector<MusicPropertiesPtr> &list);
    virtual void onMusicPlayListError(ErrorCode code, const std::string &detail, int index,
                                      const std::string &path);
    // #276：播放期重开失败仅上报，不动设备与状态机（旧任务仍在播）。
    virtual void onPlaybackOpenFailed(ErrorCode code, const std::string &detail, int index,
                                      const std::string &path);
    // ADR 0020 决策 2/3/4：pending 切换的终态。只在控制队列线程被调用（列表层
    // 全部经 WorkQueue 回投）；门闩与设备收尾的次序见各分支注释。
    virtual void onPendingSwitchSettled(SwitchSettlement settlement, SwitchOrigin origin);

private:
    void updatePlayState(MusicPlayerState state);
    void reportPosition(uint64_t positionMs, uint64_t trackUid, bool resetFloor, uint64_t epoch);
    std::string newTraceId();
    void bumpTraceId(const char *reason);
    bool shouldAutoSkipOnError() const;
    bool isShuttingDown() const;
    void fillSilence(void *data, int len) const;

    void startConsumerThread();
    void stopConsumerThread();
    void consumeAudioData();
    bool shouldFillSilence();
    // 当前生效增益：静音优先于取值。只读两个原子量，可在任意线程调用。
    float effectiveGain() const;
    // 首播门槛（规格 doc/buffering-switching-spec.md §2）：设备 start 前等 ring
    // 攒够 prefillMs；超时记仪表后照常起播。sourceSpec 是设备 spec 不可用时的回退来源。
    size_t prefillTargetBytes(const AudioSpec &sourceSpec) const;
    sdk_utils::PrefillResult waitForPrefill(const PlaybackTaskPtr &task,
                                            const AudioSpec &sourceSpec);
    // 用户发起的段切换：begin 记 trace + 落 switching 门闩；end 只在切换真的发生时净空
    // 设备队列（规格 §3.2）。切换失败（无下一首 / 索引越界）保留正在播的 PCM。
    void beginSegmentSwitch(const char *reason);
    void endSegmentSwitch(bool switched);
    // 两种错误入口（解码错误 / 播放列表错误）的共用自动跳过恢复，见 GLOSSARY「错误恢复」。
    // 差异只有恢复终态与入口既有口径：解码错误先持切歌门闩、落 Paused；播放列表错误
    // 计入跳过失败预算、无候选时记 Warning、落 Stopped。
    enum class ErrorRecoveryKind {
        Decode,
        Playlist,
    };
    bool canAutoSkipError(ErrorCode code) const;
    // guardUid 由入口在错误发生时确定：解码取触发错误的是哪首（cur->uid），
    // 列表取当时当前曲目（0 = 无当前曲目）；异步推进前用它校验曲目未被换掉。
    void recoverFromError(ErrorRecoveryKind kind, bool canAutoSkip, uint64_t guardUid);
    void handleDecodeError();
    // 用户切歌（_next / _previous / _setCurrentIndex）共用的段切换入口：记 trace、
    // 落门闩、校验当前曲目、调用列表层同步切换，等待期保持门闩到 settlement。
    void performSegmentSwitch(const char *reason, const std::function<bool()> &switchAction);
    // 编辑命令（删除 / 重排 / 整序）后当前曲目没换但下标被就地改写 ⇒ 补发一次 TC。
    void notifyCurrentIndexIfShifted(const MusicPropertiesPtr &cur, int indexBefore);

private:
    std::shared_ptr<IAudioDevice> m_audioDev;
    // 仅供测试（ADR 0011）：被 setAudioDeviceForTest 替换掉的真实设备。必须保留它——
    // AudioDevice 的析构会无条件 SDL_Quit()，一旦被换下的设备当场销毁，替身的内层设备
    // 再 open 就会拿到「Audio subsystem is not initialized」。
    std::shared_ptr<IAudioDevice> m_replacedAudioDev;
    AudioSpec m_devSpec;
    MusicPlayerListener *m_listener;
    std::atomic<MusicPlayerState> m_state;
    CurrentPlayback m_currentPlayback;
    std::string m_traceId;
    std::atomic<uint64_t> m_traceSeq;
    std::atomic<bool> m_autoSkipOnError;
    // 音量（ADR 0013）：控制线程写、消费者线程读，只用 relaxed——单值、无跨变量次序要求。
    std::atomic<int> m_volumePercent;
    std::atomic<bool> m_muted;
    // 消费线程独占：上一块实际使用的增益，用作下一块线性渐变的起点（消 zipper）。
    float m_appliedGain;
    // 格式不支持的告警只发一次，否则每 10 ms 一条会刷屏（ADR 0013）。
    bool m_gainFormatWarned;
    std::atomic<int> m_skipFailures;
    std::atomic<bool> m_switching;
    // 首播门槛「同一任务内只等一次」的身份标记（规格 §2.3）：暂停后恢复、重复 play()
    // 复用同一个 PlaybackTask，不再等第二次门闩（设备已在跑时再等只会超时）。
    // weak_ptr 比较任务身份：任务销毁后自动失效，不会把新任务误判成旧任务。
    // 读写只在 WorkQueue 线程（_play / consumeAudioData 同线程），不加锁。
    std::weak_ptr<PlaybackTask> m_prefillWaitedTask;
    std::atomic<bool> m_shuttingDown;
    // 本次播放（一次 _play）里本次曲目的解码失败只上报一次，避免 10ms 消费循环刷屏
    std::atomic<bool> m_decodeErrorHandled;
    // 位置会话（规格 §3 / §5 / #88）：归属 uid、单调基准与会话代际收在 PositionSession，
    // 这里只做通知侧的钳制，不回写 signalProperties.curPositionMs，也不影响 position() 的实时查询。
    PositionSession m_positionSession;
    // 状态通知去重以「最近真正发出去的事件」为键，而不是 m_state 的初值：
    // 初值 Stopped 从未对外发过，首播失败 / skip 失败时仍必须通知一次。
    bool m_stateNotified;
    MusicPlayerState m_lastReportedState;
    // ADR 0020 决策 3 + 候选 04 Q2/Q3：等待期的用户 play/pause 覆盖（三态，最后一次操作胜），
    // commit 兑现（Play 先清失败集再 _play；Pause 不起播）、失败/作废丢弃。
    // 只在控制队列 m_workQueue 线程读写（play/pause 任务、_removeTrack、settlement
    // 回调均在该队列），普通枚举字段即可，不需原子量。
    PlayOverride m_pendingPlayOverride;
    // 等待期自动跳轨失败的终态（pending 落地时写、settlement Failed 读）：
    // 解码错误路径落 Paused、设备错误路径落 Stopped——与两条同步路径逐字一致。
    std::atomic<MusicPlayerState> m_pendingSkipTerminal;
    // 声明在 m_musicList 之前：逆序析构时 MusicPlayList 先亡、控制队列后亡——
    // 切歌执行器的晚到回投以 weak_ptr 判活（self 存活 ⇒ 队列对象存活），
    // 不会把完成任务投进已析构的 WorkQueue（ADR 0020 决策 5 的退场安全）。
    WorkQueue m_workQueue;
    std::shared_ptr<MusicPlayList> m_musicList;
    WorkQueue::TaskID m_consumerTaskID;
};

MusicPlayer::Impl::Impl(MusicPlayerListener *lister, std::string &logDir)
    : m_audioDev(nullptr)
    , m_listener(lister)
    , m_state(MusicPlayerState::StoppedState)
    , m_traceSeq(0)
    , m_autoSkipOnError(true)
    , m_volumePercent(100)
    , m_muted(false)
    , m_appliedGain(1.0f)
    , m_gainFormatWarned(false)
    , m_skipFailures(0)
    , m_switching(false)
    , m_shuttingDown(false)
    , m_decodeErrorHandled(false)
    , m_stateNotified(false)
    , m_lastReportedState(MusicPlayerState::StoppedState)
    , m_pendingPlayOverride(PlayOverride::None)
    , m_pendingSkipTerminal(MusicPlayerState::PausedState)
    , m_workQueue()
    , m_musicList(nullptr)
    , m_consumerTaskID(WorkQueue::TaskID_Error)
{
    SdkLogConfig logConfig;
    logConfig.directory           = logDir;
    logConfig.filePrefix          = "soundbridge";
    logConfig.singleFileSizeBytes = 10 * 1024 * 1024;
    logConfig.maxFileCount        = 20;
    InitializeLogging(logConfig);
    LOG_INFO(LOG_TAG, "Log init success");

    m_audioDev = std::make_shared<AudioDevice>();
    // 会话内不变量：AudioDevice 以 allowed_changes = 0 请求固定 PCM 规格，open() 也拒绝
    // obtained 偏离请求规格；因此这里构造期取一次即可，重采样目标 / 增益格式 / 预填充换算
    // 共用同一份 m_devSpec。若将来允许 SDL 变更格式，必须改成 open 后刷新并同步给当前任务。
    m_audioDev->getDeviceSpec(m_devSpec);
    m_musicList = std::make_shared<MusicPlayList>(this, &m_workQueue, m_devSpec);
    m_musicList->setPlaybackMode(MusicPlaybackMode::Sequential);
    m_traceId = newTraceId();
    m_musicList->setTraceId(m_traceId);
    LOG_INFO(LOG_TAG, "Impl construct");
}

MusicPlayer::Impl::~Impl()
{
    m_shuttingDown.store(true);
    m_switching.store(true);
    stopConsumerThread();
    // 先静止控制队列再动设备。m_workQueue 是成员，自身析构里的 stop()+join 发生在
    // 本函数体之后；若不等它退出，函数体里的关设备会与队列线程中尚未执行完的 _stop
    // 并发进入 SDL_CloseAudioDevice，同一个 m_deviceID 被释放两次（issue #70）。
    // 这也是规格 4.4「析构是 join 唯一例外」的落点：函数体内完成 join，
    // 之后不会再有任何控制任务，_releaseAudio 成为唯一执行者。
    m_workQueue.shutdown();
    _releaseAudio();
}

void MusicPlayer::Impl::addMusicDir(const std::string &dir)
{
    LOG_INFO(LOG_TAG, "addMusicDir : %s", dir.data());
    if (isShuttingDown()) {
        return;
    }
    // ADR 0021 决策 1/2：提交扫描请求即返回。遍历与逐文件探测都在扫描线程上，
    // 结果经控制队列按到达序增量插入；调用线程（生产路径 = UI 线程）零文件系统访问。
    m_musicList->scanDirectory(dir);
}

void MusicPlayer::Impl::play()
{
    LOG_INFO(LOG_TAG, "play");
    if (isShuttingDown()) {
        return;
    }
    // 候选 04 Q3：无条件投递到控制队列，在队列内判 switchPending()——消除 UI 线程直读
    // 镜像与队列内 stop 取消之间的时间线竞态（例如先 stop 后 play 必须按顺序生效）。
    m_workQueue.asyncRunTask([this]() {
        if (m_musicList != nullptr && m_musicList->switchPending()) {
            // ADR 0020 决策 3：等待期 play 只登记会话 Play 覆盖——不作用于旧任务、
            // 不取消切换、不改当前播放状态；commit 时兑现、失败/作废丢弃。
            // 不在此处提前 clearFailedTracks()（留到 commit 兑现时清，见 Q14-1）。
            m_pendingPlayOverride = PlayOverride::Play;
            return;
        }
        // 用户主动播放 = 新的播放会话：上次因坏数据失败的曲目可以重新尝试
        m_musicList->clearFailedTracks();
        _play();
    });
}

void MusicPlayer::Impl::pause()
{
    LOG_INFO(LOG_TAG, "pause");
    if (isShuttingDown()) {
        return;
    }

    m_workQueue.asyncRunTask([this]() {
        if (m_musicList != nullptr && m_musicList->switchPending()) {
            // 候选 04 Q2：等待期收到用户 pause，登记 Pause 覆盖（最后一次用户操作胜），
            // 防止残留 Play 意图或 AutoSkip/补位默认起播在 commit 时违背用户暂停。
            // 只在 pending 时登记，避免内部非切歌路径的 _pause() 污染会话意图。
            m_pendingPlayOverride = PlayOverride::Pause;
        }
        _pause();
    });
}

void MusicPlayer::Impl::stop()
{
    LOG_INFO(LOG_TAG, "stop");
    if (isShuttingDown()) {
        return;
    }

    m_workQueue.asyncRunTask([this]() { _stop(); });
}

MusicPlayerState MusicPlayer::Impl::state()
{
    return m_state.load();
}

void MusicPlayer::Impl::setPosition(uint64_t pos)
{
    LOG_INFO(LOG_TAG, "setPosition : %llu", pos);
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this, pos]() { _setPosition(pos); });
}

void MusicPlayer::Impl::next()
{
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this]() { _next(); });
}

void MusicPlayer::Impl::previous()
{
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this]() { _previous(); });
}

void MusicPlayer::Impl::setCurrentIndex(int index)
{
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this, index]() { _setCurrentIndex(index); });
}

int MusicPlayer::Impl::getMusicCount()
{
    return m_musicList->getMusicCount();
}

void MusicPlayer::Impl::addTrack(const std::string &path)
{
    LOG_INFO(LOG_TAG, "addTrack : %s", path.data());
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this, path]() { _addTrack(path); });
}

void MusicPlayer::Impl::removeTrack(int index)
{
    LOG_INFO(LOG_TAG, "removeTrack : %d", index);
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this, index]() { _removeTrack(index); });
}

void MusicPlayer::Impl::clearPlaylist()
{
    LOG_INFO(LOG_TAG, "clearPlaylist");
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this]() { _clearPlaylist(); });
}

void MusicPlayer::Impl::moveTrack(int from, int to)
{
    LOG_INFO(LOG_TAG, "moveTrack : %d -> %d", from, to);
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this, from, to]() { _moveTrack(from, to); });
}

void MusicPlayer::Impl::setPlaylistOrder(const std::vector<int> &order)
{
    LOG_INFO(LOG_TAG, "setPlaylistOrder : %zu indices", order.size());
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this, order]() { _setPlaylistOrder(order); });
}

void MusicPlayer::Impl::setPlaybackMode(MusicPlaybackMode mode)
{
    if (m_musicList != nullptr) {
        m_musicList->setPlaybackMode(mode);
    }
}

MusicPlaybackMode MusicPlayer::Impl::playbackMode() const
{
    if (m_musicList != nullptr) {
        return m_musicList->playbackMode();
    }
    return MusicPlaybackMode::Sequential;
}

void MusicPlayer::Impl::setAutoSkipOnError(bool enabled)
{
    m_autoSkipOnError.store(enabled);
}

bool MusicPlayer::Impl::autoSkipOnError() const
{
    return m_autoSkipOnError.load();
}

void MusicPlayer::Impl::setVolume(int percent)
{
    // 越界钳制到端点而不是报错：音量是连续调节量，调用方（滑杆）不会刻意越界，
    // 真越界多半是持久化里的脏值，钳制比让整条命令失败更合适（规格 §8.5）。
    if (percent < 0) {
        percent = 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    m_volumePercent.store(percent, std::memory_order_relaxed);
}

int MusicPlayer::Impl::volume() const
{
    return m_volumePercent.load(std::memory_order_relaxed);
}

void MusicPlayer::Impl::setMuted(bool muted)
{
    m_muted.store(muted, std::memory_order_relaxed);
}

bool MusicPlayer::Impl::muted() const
{
    return m_muted.load(std::memory_order_relaxed);
}

float MusicPlayer::Impl::effectiveGain() const
{
    if (m_muted.load(std::memory_order_relaxed)) {
        return 0.0f;
    }
    return static_cast<float>(m_volumePercent.load(std::memory_order_relaxed)) / 100.0f;
}

size_t MusicPlayer::Impl::queuedBytesForTest() const
{
    // getQueuedBytes() 在设备未 open 时本身返回 0，这里不特判。
    return m_audioDev != nullptr ? m_audioDev->getQueuedBytes() : 0;
}

StreamMetrics MusicPlayer::Impl::metricsForTest() const
{
    if (m_musicList == nullptr) {
        return StreamMetrics {};
    }
    PlaybackTaskPtr task = m_currentPlayback.ownedTask(m_musicList->currentTask());
    if (task == nullptr || task->decoder == nullptr) {
        return StreamMetrics {};
    }
    return task->decoder->metrics();
}

bool MusicPlayer::Impl::retiredTaskExpiredForTest() const
{
    if (m_musicList == nullptr) {
        return true;
    }
    return m_musicList->retiredTaskForTest().expired();
}

bool MusicPlayer::Impl::setAudioDeviceForTest(std::shared_ptr<IAudioDevice> device)
{
    if (device == nullptr) {
        LOG_ERROR(LOG_TAG, "reject null audio device");
        return false;
    }
    if (m_audioDev != nullptr && m_audioDev->isOpen()) {
        LOG_ERROR(LOG_TAG, "audio device is already open, reject test device");
        return false;
    }
    m_replacedAudioDev = m_audioDev;
    m_audioDev         = std::move(device);
    return true;
}

void MusicPlayer::Impl::_addMusic(const std::string &) { }

void MusicPlayer::Impl::_play()
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    m_decodeErrorHandled.store(false);
    if (m_state == MusicPlayerState::StoppedState) {
        bumpTraceId("play");
        // 一次 _play 从停机起步 = 新的播放会话：递增代际并归零基准，
        // 让在途旧任务失效，且重播同曲（不经过 putMusicPlayListCurBuf）不被上一轮 floor 钳住。
        m_positionSession.begin();
    }
    MusicPropertiesPtr cur = m_currentPlayback.track();
    if (cur == nullptr) {
        LOG_ERROR(LOG_TAG, "current track is nullptr");
        if (m_listener != nullptr) {
            m_listener->onMusicPlayerError(ErrorCode::PlayerNoCurrent, "no current track", -1, "",
                                           m_traceId);
        }
        return;
    }
    // play 负责备好本次播放任务：stop 之后 ring / decoder 已被丢弃，这里必须建新的；
    // 暂停后恢复则沿用还活着的那个任务（缓冲不白扔）。顺序遵循规格 4.1：
    // 任务先就绪，再开设备、再起消费线程。
    if (!m_musicList->startCurrentTask()) {
        // #276：重开失败已由列表层发过一次 onError 并记账，这里不再补第二条
        // （否则 play() 会连发 FileOpenFailed + DecodeInitFailed）。
        if (!m_musicList->isTrackFailed(cur->uid)) {
            onMusicPlayListError(ErrorCode::DecodeInitFailed, "failed to start playback task",
                                 static_cast<int>(cur->index), cur->fileProperties.fullPath);
        }
        return;
    }
    // 设备可能已经打开：暂停只 stop 不 close（恢复时沿用同一个 SDL 设备），
    // 这里若再 open 一次会以 "already open" 失败，把恢复误判成 AudioDeviceOpenFailed
    // 并触发自动跳过（表现为「继续播放变成跳下一首」）。
    if (!m_audioDev->isOpen() && m_audioDev->open() != 0) {
        onMusicPlayListError(ErrorCode::AudioDeviceOpenFailed, "audio device open failed",
                             static_cast<int>(cur->index), cur->fileProperties.fullPath);
        return;
    }
    // 首播门槛（规格 §2.2 第 3 步）：open 之后、start 之前等 ring 攒够一段 PCM。
    // 超时不报错：照常起播，SDL 用静音补齐；网络源首帧慢时这是常态。
    const PlaybackTaskPtr gateTask         = m_musicList->currentTask();
    const sdk_utils::PrefillResult prefill = waitForPrefill(gateTask, cur->signalProperties.spec);
    if (prefill == sdk_utils::PrefillResult::Aborted && gateTask != nullptr
        && gateTask->decoder != nullptr
        && gateTask->decoder->state() == StreamDecoderState::ERROR) {
        // 等待期解码线程已进 ERROR：设备不必起，交给既有失败分支（§2.3）。
        handleDecodeError();
        return;
    }
    if (m_audioDev->start() != 0) {
        // #625：start 失败先回收播放任务（停解码线程并释放 ring / decoder / 租约），
        // 再走既有错误收尾（onMusicPlayListError 负责 stop()+close() 设备、回调、
        // StoppedState）；失败后不再残留后台解码线程与 m_prefillWaitedTask 命中。
        m_musicList->stopCurrentTask();
        onMusicPlayListError(ErrorCode::AudioDeviceStartFailed, "audio device start failed",
                             static_cast<int>(cur->index), cur->fileProperties.fullPath);
        return;
    }
    startConsumerThread();
    updatePlayState(MusicPlayerState::PlayingState);
}

void MusicPlayer::Impl::_pause()
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    MusicPropertiesPtr cur = m_currentPlayback.track();
    if (cur == nullptr) {
        LOG_ERROR(LOG_TAG, "current track is nullptr");
        return;
    }
    stopConsumerThread();
    m_audioDev->stop();
    updatePlayState(MusicPlayerState::PausedState);
}

void MusicPlayer::Impl::_stop()
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    if (m_musicList != nullptr) {
        // 候选 04 Q5 / ADR 0020 命令表 stop 行：无条件先取消在途 pending（幂等，非 pending
        // 立即返回、零回调），不受下方 cur == nullptr 早退影响，堵住漏取消窗口。
        // 正常停止路径下方 stopCurrentTask() 内的第二次调用幂等空转，不会重复发 Cancelled。
        m_musicList->cancelPendingSwitch();
    }
    // Q2：stop 是显式终止边界（pending 取消回调内已清一次，这里幂等兜底），覆盖 EOS
    // 同步失败等不经 settlement 直接进 _stop() 的出口，维持非 pending ⇒ override==None。
    m_pendingPlayOverride  = PlayOverride::None;
    MusicPropertiesPtr cur = m_currentPlayback.track();
    if (cur == nullptr) {
        LOG_ERROR(LOG_TAG, "current track is nullptr");
        return;
    }
    stopConsumerThread();
    _releaseAudio();
    updatePlayState(MusicPlayerState::StoppedState);
}

void MusicPlayer::Impl::_releaseAudio()
{
    // 停止时整个播放任务被丢弃：解码线程在这里 join，旧 PCM 随 ring 一起消失，
    // 不 drain、不播完（规格 4.1 stop 行）。
    if (m_musicList != nullptr) {
        m_musicList->stopCurrentTask();
    }
    if (m_audioDev != nullptr) {
        m_audioDev->clearQueue();
        m_audioDev->stop();
        m_audioDev->close();
    }
}

void MusicPlayer::Impl::_setPosition(uint64_t pos)
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    if (m_musicList != nullptr && m_musicList->switchPending()) {
        // ADR 0020 命令表 seek 行 / player-state-contract §4.1：切换等待期 seek 显式丢弃。
        // 等待期旧任务仍是当前任务（无任务 / ownsTask 两条旧检查都会放行），不拦就会
        // seek 旧 decoder、改旧曲位置并清设备队列。丢弃必须零副作用（不清队列、不上报位置）；
        // 同步切歌在 WorkQueue 内当场完成，排在之后的 seek 看到 switchPending()==false 正常执行。
        LOG_INFO(LOG_TAG, "seek dropped: switch pending");
        return;
    }
    MusicPropertiesPtr cur = m_currentPlayback.track();
    PlaybackTaskPtr task   = m_musicList->currentTask();
    if (cur == nullptr || task == nullptr || task->decoder == nullptr) {
        // 停止 / 切歌窗口里没有可 seek 的任务：显式丢弃这一次 seek（规格 4.1 seek 行），
        // 不能让它在下一个任务上「迟到生效」。
        LOG_INFO(LOG_TAG, "seek dropped: no playback task");
        return;
    }
    if (!m_currentPlayback.ownsTask(task)) {
        LOG_INFO(LOG_TAG, "seek dropped: task belongs to another track");
        return;
    }
    if (pos > cur->signalProperties.durationMs) {
        return;
    }

    // 位置只有一个来源：解码器的段基准 + ring 段内读计数（见 AudioStreamDecoder::positionMs）。
    // 消费端不再自己维护字节偏移，避免 seek 目标与播放进度两套口径互相打架。
    cur->signalProperties.curPositionMs = pos;
    // 净空设备队列：里面最多还有 256 KB 旧位置的 PCM（≈1.49 s @44.1k/2ch/S16），
    // 不清就会先播完旧位置才听到新位置（规格 §3.1）。seek 不设 m_switching：
    // SEEKING 已有独立静默窗口，叠加会改变 shouldFillSilence() 的既有口径。
    if (m_audioDev != nullptr) {
        m_audioDev->clearQueue();
    }
    task->decoder->seekToMs(pos);
    // seek 是合法回退：开新会话（重置单调基准）并立即上报一次（规格 §3 / §7）。
    const uint64_t epoch = m_positionSession.begin();
    reportPosition(pos, cur->uid, true, epoch);
}

void MusicPlayer::Impl::_next()
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    performSegmentSwitch("next", [this]() { return m_musicList->nextSync(); });
}

void MusicPlayer::Impl::_previous()
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    performSegmentSwitch("previous", [this]() { return m_musicList->previousSync(); });
}

void MusicPlayer::Impl::_setCurrentIndex(int index)
{
    LOG_INFO(LOG_TAG, "%s", __func__);
    performSegmentSwitch("setIndex",
                         [this, index]() { return m_musicList->setCurrentIndexSync(index); });
}

void MusicPlayer::Impl::performSegmentSwitch(const char *reason,
                                             const std::function<bool()> &switchAction)
{
    beginSegmentSwitch(reason);
    if (m_currentPlayback.track() == nullptr) {
        LOG_ERROR(LOG_TAG, "current track is nullptr");
        m_switching.store(false);
        return;
    }
    const bool accepted = switchAction();
    if (accepted && m_musicList->switchPending()) {
        // ADR 0020 决策 2：等待期门闩保持 true（旧曲继续出声），净空与收尾由
        // onPendingSwitchSettled 在 commit / 失败 / 作废时补齐。
        return;
    }
    if (!m_musicList->switchPending()) {
        // Q2 生命周期收口：新意图顶替旧 pending 后在窗口内同步 commit / 失败（无 settlement
        // 消费 override），旧覆盖不得跨非 pending 区间残留。若 accepted==false 但旧 pending
        // 仍在（未调 beginSwitch），上面 !switchPending() 为 false，不误清活跃会话的覆盖。
        m_pendingPlayOverride = PlayOverride::None;
    }
    endSegmentSwitch(accepted);
}

void MusicPlayer::Impl::notifyCurrentIndexIfShifted(const MusicPropertiesPtr &cur, int indexBefore)
{
    // 编辑命令就地改写当前曲目的 index：变了才补发一次 TC——TC 是公开面唯一的
    // 「当前是谁」载体，索引没变则不得发。
    if (cur != nullptr && static_cast<int>(cur->index) != indexBefore) {
        m_listener->onMusicPlayerListCurrentIndexChanged(static_cast<int>(cur->index));
    }
}

void MusicPlayer::Impl::_addTrack(const std::string &path)
{
    // 入列、载荷发布、（空列表首发时）设当前都在列表层完成；状态机不动：
    // addTrack 不自动播放（契约 §4.1）。
    m_musicList->addTrackSync(path);
}

void MusicPlayer::Impl::_removeTrack(int index)
{
    MusicPropertiesPtr cur = m_currentPlayback.track();
    // index 是就地重写的字段（compaction 会改同一个 shared_ptr 指向的对象），
    // 所以「删前」的值必须在调用列表层之前取。
    const int indexBefore  = (cur != nullptr) ? static_cast<int>(cur->index) : -1;

    const PlaylistEditOutcome outcome = m_musicList->removeTrackSync(index);
    if (outcome == PlaylistEditOutcome::Dropped) {
        return;
    }
    if (outcome == PlaylistEditOutcome::RemovedOther) {
        // R2（契约 §4.1）：当前曲目没换，但它上方的条目被删了 ⇒ index 变了，补发 TC。
        notifyCurrentIndexIfShifted(cur, indexBefore);
        return;
    }
    if (outcome == PlaylistEditOutcome::CurrentCleared) {
        _stopAfterPlaylistEmptied();
        return;
    }

    // CurrentReplaced：补位已完成（新任务已建、TC/DC/PC 已由列表层发出）。
    // 只有 Playing 需要把新任务接进本次播放会话——与 auto-skip 成功路径完全同构；
    // Paused / Stopped 一律不调 _play()：那会把暂停变成擅自恢复播放（#264 §2）。
    if (m_musicList->switchPending()) {
        // ADR 0020 决策 2/4 + 候选 04 Q2：补位重开进入等待期——旧任务继续出声；
        // 不在这里预写 play 意图：commit 时起播与净空由 onPendingSwitchSettled 按
        // origin == SeatReplacement + 当时 Playing 状态 + playOverride 三态统一裁决，
        // 这样等待期用户按 pause 能压住自动起播。
        return;
    }
    // Q2：同步补位完成（CurrentReplaced 且非 pending）无 settlement 消费 override，
    // 清零跨新意图可能残留的覆盖（此处 switchPending() 已必为 false）。
    m_pendingPlayOverride = PlayOverride::None;
    if (m_state.load() == MusicPlayerState::PlayingState) {
        if (m_audioDev != nullptr) {
            // 队列里可能还压着被删曲目最多 256 KB 的 PCM（≈1.5 s），
            // 不清就会先听见一首已经不存在的歌。
            m_audioDev->clearQueue();
        }
        _play();
    }
}

void MusicPlayer::Impl::_clearPlaylist()
{
    if (!m_musicList->clearPlaylistSync()) {
        return; // 空列表上幂等：零回调、零查询值变化
    }
    _stopAfterPlaylistEmptied();
}

void MusicPlayer::Impl::_moveTrack(int from, int to)
{
    MusicPropertiesPtr cur = m_currentPlayback.track();
    // compaction 就地重写 index：before 值必须在调用列表层之前取（同 _removeTrack）。
    const int indexBefore  = (cur != nullptr) ? static_cast<int>(cur->index) : -1;
    if (!m_musicList->moveTrackSync(from, to)) {
        return; // 丢弃：零回调
    }
    // R1/R2：PL 已由列表层先发；当前下标因此变化（含移动的正是当前曲目）才补 TC。
    // 不调 _play()、不清设备队列 ⇒ 播放不中断、不重开解码、位置不回零（契约 §4.5）。
    notifyCurrentIndexIfShifted(cur, indexBefore);
}

void MusicPlayer::Impl::_setPlaylistOrder(const std::vector<int> &order)
{
    MusicPropertiesPtr cur = m_currentPlayback.track();
    const int indexBefore  = (cur != nullptr) ? static_cast<int>(cur->index) : -1;
    if (!m_musicList->setPlaylistOrderSync(order)) {
        return;
    }
    notifyCurrentIndexIfShifted(cur, indexBefore);
}

void MusicPlayer::Impl::_stopAfterPlaylistEmptied()
{
    // 列表当前已清空的终态：会话 playOverride 一并失效（全调用点均在控制队列线程）。
    m_pendingPlayOverride = PlayOverride::None;
    stopConsumerThread();
    _releaseAudio();
    m_currentPlayback.clear();
    // 契约 §3.1：状态序列无相邻重复——原本已是 Stopped 时不补发。
    updatePlayState(MusicPlayerState::StoppedState);
}

void MusicPlayer::Impl::beginSegmentSwitch(const char *reason)
{
    bumpTraceId(reason);
    m_switching.store(true);
}

void MusicPlayer::Impl::endSegmentSwitch(bool switched)
{
    if (!switched) {
        // 切换没发生（无下一首 / 索引越界）：设备队列里正在播的 PCM 必须留着，
        // 否则「点了下一首但列表到头」会变成一次人为欠流（规格 §3.2）。
        m_switching.store(false);
        return;
    }
    // 净空时机：切换是同步完成的，消费拍与本函数同处一条 WorkQueue 线程，
    // 两者之间插不进任何写入，所以「切换后净空」与「切换前净空」对设备队列等价；
    // 而失败路径因此不再白白清空。队列里最多是旧位置的 256 KB（≈1.49 s，§3.1）。
    if (m_audioDev != nullptr) {
        m_audioDev->clearQueue();
    }
}

size_t MusicPlayer::Impl::prefillTargetBytes(const AudioSpec &sourceSpec) const
{
    // 规格 §2.1 的算式：max(4096, rate × channels × bytesPerSample ÷ 1000 × 150)。
    // 必须先乘后除：44100/2/S16 得 26 460 B，与规格落点逐字节一致；先除后乘会把
    // 44100/1000 截成 44，少算 60 B。
    const uint64_t kPrefillMs = 150;
    const size_t kFloor       = 4096;
    auto bytesFor             = [kPrefillMs](const AudioSpec &spec) -> size_t {
        int bytesPerSample = spec.bytesPerSample;
        if (bytesPerSample <= 0) {
            bytesPerSample = getBytePreSampleByAudioFormat(spec.format);
        }
        if (spec.sampleRate <= 0 || spec.numChannel <= 0 || bytesPerSample <= 0) {
            return 0;
        }
        const uint64_t bytes = static_cast<uint64_t>(spec.sampleRate)
            * static_cast<uint64_t>(spec.numChannel) * static_cast<uint64_t>(bytesPerSample)
            * kPrefillMs / 1000;
        return static_cast<size_t>(bytes);
    };
    // 设备 spec 先算；设备没给出可用 PCM 格式时退回源 spec 同式换算；
    // 两者都不可用才用下限（§2.1 的三级回退）。
    size_t target = bytesFor(m_devSpec);
    if (target == 0) {
        target = bytesFor(sourceSpec);
    }
    return target > kFloor ? target : kFloor;
}

sdk_utils::PrefillResult MusicPlayer::Impl::waitForPrefill(const PlaybackTaskPtr &task,
                                                           const AudioSpec &sourceSpec)
{
    if (task == nullptr || task->ring == nullptr || task->decoder == nullptr) {
        return sdk_utils::PrefillResult::Aborted;
    }
    // 同一任务内不重复等待（§2.3）：暂停→恢复、重复 play() 都复用同一个任务，
    // ring 里的 PCM 还在，再等一次只会白等到 300 ms 超时并误计 prefillTimeouts。
    if (m_prefillWaitedTask.lock() == task) {
        return sdk_utils::PrefillResult::Reached;
    }
    const size_t target = prefillTargetBytes(sourceSpec);
    const sdk_utils::PrefillResult result
        = sdk_utils::waitForPrefill(*task->ring, target, 300, [&task]() {
              const StreamDecoderState st = task->decoder->state();
              return st == StreamDecoderState::ERROR || st == StreamDecoderState::IDLE;
          });
    if (result == sdk_utils::PrefillResult::TimedOut) {
        // 每个任务最多记一次：上面的身份标记保证同一任务不会走进这里第二次。
        task->decoder->notePrefillTimeout();
    }
    m_prefillWaitedTask = task;
    return result;
}

bool MusicPlayer::Impl::shouldFillSilence()
{
    // m_switching 不是静音窗口：它只是「在途切换 / EOS 前进已投递」的去重标记。
    // 同步切歌在 WorkQueue 单线程内当场完成，消费拍插不进来；pending 等待期旧任务未退役、
    // ownsTask 仍成立，必须继续读旧 ring 让旧曲出声（ADR 0020 决策 2）——灌静音既让旧曲
    // 失声，又绕过下方 256 KB 背压以每 10 ms 4096 B 的固定速率往设备队列塞静音（高于实时码率）。
    // 无旧任务（Stopped 起点等待期 / 已 stop）与任务不属于当前曲仍由下面两条返回 true。
    if (isShuttingDown()) {
        return true;
    }
    PlaybackTaskPtr task = m_musicList->currentTask();
    if (task == nullptr || task->ring == nullptr || task->decoder == nullptr) {
        // 没有播放任务 = stop 之后 / 切歌窗口：这一拍只能出静音。
        return true;
    }
    if (task->decoder->state() == StreamDecoderState::SEEKING) {
        return true;
    }
    // 任务与「当前曲目」对不上：切歌通知还没走完，读 ring 就会把上一首的 PCM 送出去。
    // 只比 uid：index 会被 compaction 改掉，比它等于在「删了别的曲目」时误判成切歌。
    if (!m_currentPlayback.ownsTask(task)) {
        return true;
    }
    return false;
}

void MusicPlayer::Impl::consumeAudioData()
{
    // 退役槽非阻塞回收（规格 §5.1 / §5.3）：旧解码线程已经退出时立刻 join 并释放，
    // 让切换窗口在旧线程退出后即结束（窗口外回落到单任务峰值），而不是拖到下一次
    // 控制事件。线程还在跑（例如卡在网络读）时这里什么都不做——消费拍上绝不等。
    if (m_musicList != nullptr) {
        m_musicList->reapRetiredTaskIfFinished();
    }

    if (shouldFillSilence()) {
        const size_t len = 4096;
        std::vector<char> silence(len, 0);
        const int silenceWriteRet = m_audioDev->write(silence.data(), len);
        // 观测点（规格第 5 节 / 票面 #56）：静音填充次数记在当前曲目的解码器上。
        // 只记账、不改任何分支；解码器只统计静默窗口内的调用，
        // 所以稳态播放期间这个数恒为 0（判据的口径是「稳态窗口静音填充为零」）。
        PlaybackTaskPtr task      = m_currentPlayback.ownedTask(m_musicList->currentTask());
        if (task != nullptr && task->decoder != nullptr) {
            task->decoder->noteSilenceFill();
            if (silenceWriteRet < 0) {
                // 规格 §4.1 对 deviceWriteFailures 的定义是无条件「write() 返回 < 0 的次数」，
                // 没有把静音分支排除在外：静音写失败同样说明设备侧出了问题，照记。
                task->decoder->noteDeviceWriteFailure();
            }
        }
        return;
    }

    MusicPropertiesPtr cur = m_currentPlayback.track();
    PlaybackTaskPtr task   = m_currentPlayback.ownedTask(m_musicList->currentTask());
    if (cur == nullptr || task == nullptr || task->ring == nullptr || task->decoder == nullptr) {
        return;
    }

    AudioRingBuffer *ring = task->ring.get();

    const size_t kQueueThreshold = 256 * 1024;
    if (m_audioDev->getQueuedBytes() > kQueueThreshold) {
        return;
    }

    const size_t kChunkSize = 4096;
    std::vector<char> buf(kChunkSize);
    size_t got = ring->read(buf.data(), kChunkSize);

    if (got > 0) {
        // 软件增益（ADR 0013）：只在这一段做，覆盖全部设备写入点；默认 100% + 未静音时
        // 整段跳过，既有判据看到的字节与顺序完全不变。
        const float targetGain = effectiveGain();
        if (targetGain != 1.0f || m_appliedGain != 1.0f) {
            const bool applied
                = applyGainRamp(buf.data(), got, m_devSpec.format, m_appliedGain, targetGain);
            if (applied) {
                m_appliedGain = targetGain;
            } else if (!m_gainFormatWarned) {
                // 违背约格式：宁可音量失效，也不把字节解释错。
                m_gainFormatWarned = true;
                LOG_WARNING(LOG_TAG, "volume gain skipped: unsupported device format %d",
                            static_cast<int>(m_devSpec.format));
            }
        }
        if (m_audioDev->write(buf.data(), got) < 0) {
            task->decoder->noteDeviceWriteFailure();
        }

        // 单一位置来源：解码器按「段基准 + ring 段内已读字节」换算。
        // 消费端只负责告知时间，不再累计自己的字节偏移（seek / 切歌时两套计数会漂移）。
        SignalProperties &signalProperties = cur->signalProperties;
        const uint64_t curPositionMs       = task->decoder->positionMs();
        signalProperties.curPositionMs     = curPositionMs;

        if (!isShuttingDown()) {
            const uint64_t trackUid = cur->uid;
            const uint64_t epoch    = m_positionSession.epoch();
            m_workQueue.asyncRunTask([this, curPositionMs, trackUid, epoch]() {
                // 迟到 / 乱序 / 旧曲的样本由位置会话在 commit 内整体丢弃。
                reportPosition(curPositionMs, trackUid, false, epoch);
            });
        }
    }

    if (got == 0) {
        // 欠流一拍：DECODING 且非静默窗口（shouldFillSilence() 已在函数开头返回 false）。
        // 只有 0 字节才算；不足 4096 B 时照常送出，仍有声音（规格 §4.1）。
        if (task->decoder->state() == StreamDecoderState::DECODING) {
            task->decoder->noteUnderrun();
        }
    }

    StreamDecoderState st = task->decoder->state();
    if (st == StreamDecoderState::ERROR) {
        // 已解出的 PCM 先播完再上报：报出来的位置必须是用户实际听到的位置（基石 B4）
        if (ring->availableRead() == 0) {
            handleDecodeError();
        }
        return;
    }

    if (st == StreamDecoderState::EOS && ring->availableRead() == 0) {
        if (!isShuttingDown() && !m_switching.load() && !m_switching.exchange(true)) {
            const uint64_t guardUid = cur->uid;
            m_workQueue.asyncRunTask([this, guardUid]() {
                // 前提校验：排队期间当前曲目可能已被删除 / 被补位替换。那时「前进」
                // 是多余的（补位已经选过落点），照做会让用户删一首歌却连带跳过下一首。
                if (!isShuttingDown() && m_currentPlayback.isCurrentTrack(guardUid)) {
                    if (!m_musicList->advanceToNextTrack()) {
                        _stop();
                        m_switching.store(false);
                        return;
                    }
                    if (m_musicList->switchPending()) {
                        // ADR 0020 决策 4：段末前进进入等待期——门闩保持 true；
                        // 终态由 onPendingSwitchSettled 决定（Committed 继续播 /
                        // Failed 落 Stopped，与同步路径逐字一致）。
                        return;
                    }
                    // Q2：EOS 段末前进已同步终结且无 settlement，清零可能残留的覆盖。
                    m_pendingPlayOverride = PlayOverride::None;
                }
                m_switching.store(false);
            });
        }
    }
}

bool MusicPlayer::Impl::canAutoSkipError(ErrorCode code) const
{
    // 规格 §6.3 / #90：两条错误入口统一，自动跳过以 SkipTrack 为准；
    // 设备错误是 StopPlayback，不该靠跳轨绕过。
    return GetErrorInfo(code).action == ErrorAction::SkipTrack && shouldAutoSkipOnError();
}

void MusicPlayer::Impl::recoverFromError(ErrorRecoveryKind kind, bool canAutoSkip,
                                         uint64_t guardUid)
{
    const MusicPlayerState terminalState = kind == ErrorRecoveryKind::Decode
        ? MusicPlayerState::PausedState
        : MusicPlayerState::StoppedState;
    if (!canAutoSkip) {
        // 不跳轨：落到恢复终态（解码错误停在坏处 Paused，播放列表错误 Stopped）；
        // 原因事件已由入口先于本调用发出（error → state，契约 §3 / #87）。
        updatePlayState(terminalState);
        return;
    }
    if (kind == ErrorRecoveryKind::Decode) {
        m_switching.store(true);
    } else {
        m_skipFailures.fetch_add(1);
    }
    m_workQueue.asyncRunTask([this, kind, guardUid, terminalState]() {
        if (isShuttingDown()) {
            return;
        }
        // 前提校验（#264 §4）：当前曲目已被删除 / 被补位替换时放弃本次前进，
        // 否则补位已经选过落点还会被再跳一次。
        if (guardUid != 0 && !m_currentPlayback.isCurrentTrack(guardUid)) {
            m_switching.store(false);
            return;
        }
        const bool advanced = (m_musicList != nullptr) && m_musicList->skipToNextPlayable();
        if (advanced && m_musicList->switchPending()) {
            // ADR 0020 决策 4：候选重开进入等待期——门闩保持 true；失败终态落
            // terminalState（与同步路径一致），由 onPendingSwitchSettled 落地。
            m_pendingSkipTerminal.store(terminalState);
            return;
        }
        // Q2：自动跳过同步收尾（或返回 false 但仍有别的活跃 pending 时不清）后，
        // 非 pending 状态不保留旧覆盖，防跨非 pending 区间残留到下一次 pending。
        if (m_musicList != nullptr && !m_musicList->switchPending()) {
            m_pendingPlayOverride = PlayOverride::None;
        }
        m_switching.store(false);
        if (advanced) {
            _play();
        } else {
            if (kind == ErrorRecoveryKind::Playlist) {
                LogPrintfWithTrace(SdkLogLevel::Warning, LOG_TAG, m_traceId,
                                   "auto-skip failed: no playable track");
            }
            updatePlayState(terminalState);
        }
    });
}

void MusicPlayer::Impl::handleDecodeError()
{
    MusicPropertiesPtr cur = m_currentPlayback.track();
    PlaybackTaskPtr task   = m_currentPlayback.ownedTask(m_musicList->currentTask());
    if (cur == nullptr || task == nullptr || task->decoder == nullptr) {
        return;
    }
    if (m_decodeErrorHandled.exchange(true)) {
        return;
    }

    const ErrorCode code      = task->decoder->errorCode();
    const std::string detail  = task->decoder->errorDetail();
    const uint64_t positionMs = cur->signalProperties.curPositionMs.load();
    const bool canAutoSkip    = canAutoSkipError(code);
    LogPrintfWithTrace(SdkLogLevel::Error, LOG_TAG, m_traceId,
                       "decode error code=%d detail=%s index=%d positionMs=%llu path=%s",
                       static_cast<int>(code), detail.c_str(), static_cast<int>(cur->index),
                       static_cast<unsigned long long>(positionMs),
                       cur->fileProperties.fullPath.c_str());

    // 本次播放会话内不再自动重试这一曲（规格 8.2 / 实现清单 21）
    m_musicList->markTrackFailed(cur->uid);
    if (m_listener != nullptr) {
        m_listener->onMusicPlayerError(code, detail, static_cast<int>(cur->index),
                                       cur->fileProperties.fullPath, m_traceId);
    }

    stopConsumerThread();
    m_audioDev->stop();
    m_audioDev->clearQueue();
    m_audioDev->close();

    recoverFromError(ErrorRecoveryKind::Decode, canAutoSkip, cur->uid);
}

void MusicPlayer::Impl::startConsumerThread()
{
    if (m_consumerTaskID != WorkQueue::TaskID_Error) {
        return;
    }
    m_consumerTaskID = m_workQueue.startTimerTask(true, 10, [this]() { this->consumeAudioData(); });
    LOG_INFO(LOG_TAG, "Consumer thread started, taskID=%zu", m_consumerTaskID);
}

void MusicPlayer::Impl::stopConsumerThread()
{
    if (m_consumerTaskID == WorkQueue::TaskID_Error) {
        return;
    }
    m_workQueue.stopTimerTask(m_consumerTaskID);
    m_consumerTaskID = WorkQueue::TaskID_Error;
    LOG_INFO(LOG_TAG, "Consumer thread stopped");
}

void MusicPlayer::Impl::putMusicPlayListCurBuf(MusicPropertiesPtr property)
{
    if (isShuttingDown() || property == nullptr) {
        return;
    }
    LogPrintfWithTrace(SdkLogLevel::Info, LOG_TAG, m_traceId, "putMusicPlayListCurBuf : %d(%s)",
                       property->index, property->fileProperties.fileName.data());
    m_skipFailures.store(0);
    m_decodeErrorHandled.store(false);
    m_currentPlayback.publish(property);
    m_switching.store(false);
    if (isShuttingDown()) {
        return;
    }
    m_listener->onMusicPlayerListCurrentIndexChanged(property->index);
    m_listener->onMusicPlayerDurationChanged(property->signalProperties.durationMs);
    // 新曲会话：开新会话（递增代际、重置单调基准），位置从该曲的 curPositionMs
    // （通常 0）重新起算。
    const uint64_t epoch = m_positionSession.begin();
    reportPosition(property->signalProperties.curPositionMs, property->uid, true, epoch);
}

void MusicPlayer::Impl::updateMusicList(std::vector<MusicPropertiesPtr> &list)
{
    if (isShuttingDown()) {
        return;
    }
    LOG_INFO(LOG_TAG, "updateMusicList list size:%d", list.size());
    // 发布点整批构建的曲目列表快照（GLOSSARY「发布点」）：只在本次回调里成形，
    // 交给监听方作为唯一一份有序条目表，不在播放器侧另留一份成员副本。
    std::list<MusicIndex> snapshot;
    for (auto &property : list) {
        MusicIndex index;
        index.index      = property->index;
        index.name       = property->fileProperties.fileName;
        index.id         = property->fileProperties.musicId;
        /* 发布点快照（契约 §4.3）：此刻仍在串行线程上、列表结构稳定，时长已是探测期
           终值；下游 PlayerCallbacksAdapter 原样收下，供 Player::trackDuration() 读。 */
        index.durationMs = property->signalProperties.durationMs;
        /* 目录快照与时长同批（契约 §4.4）：URL 来源的 fileDir 是 URL 前缀，置空。 */
        index.directory
            = property->fileProperties.urlSource ? std::string() : property->fileProperties.fileDir;
        /* 内嵌歌词快照与时长 / 目录同批（契约 §4.6）：探测期已解析归一化；
           网络源内嵌歌词恒空串（规格 §8.12 注记），此处按同一来源标记纵深门控。 */
        index.lyrics = property->fileProperties.urlSource ? std::string() : property->lyrics;
        snapshot.push_back(index);
    }
    m_listener->onMusicPlayerMusicListChanged(std::move(snapshot));
}

void MusicPlayer::Impl::onPlaybackOpenFailed(ErrorCode code, const std::string &detail, int index,
                                             const std::string &path)
{
    if (isShuttingDown()) {
        return;
    }
    std::string message = FormatError(code, detail);
    LogPrintfWithTrace(SdkLogLevel::Error, LOG_TAG, m_traceId,
                       "playback open failed code=%d message=%s index=%d path=%s",
                       static_cast<int>(code), message.c_str(), index, path.c_str());
    // #276 / player-state-contract.md §4.1：只上报。不动 m_audioDev、不动 m_state、
    // 不清设备队列——列表层在 acquire 失败时没有退役旧任务，当前曲目仍在播。
    if (m_listener != nullptr) {
        m_listener->onMusicPlayerError(code, detail, index, path, m_traceId);
    }
}

// ADR 0020 决策 2/3/4：pending 切换的终态。只在控制队列线程被调用（列表层的回投
// 与续做结算都在 WorkQueue）；从未建立 pending 的当场同步切换不产生本事件（由调用方
// 当场 endSegmentSwitch 收尾）；已建立 pending 后的续做同步 commit 属本轮 pending
// 终态，照常走这里。
void MusicPlayer::Impl::onPendingSwitchSettled(SwitchSettlement settlement, SwitchOrigin origin)
{
    // playOverride 无论终态都只消费一次：commit 按三态兑现，失败 / 作废清零丢弃（Q2）。
    const PlayOverride playOverride = m_pendingPlayOverride;
    m_pendingPlayOverride           = PlayOverride::None;
    switch (settlement) {
    case SwitchSettlement::Committed: {
        if (isShuttingDown()) {
            return;
        }
        // TC 已由 publishSelection 发出（putMusicPlayListCurBuf 已清 m_switching）。
        // 这里补齐延后的净空（决策 2）与起播（Q2 playOverride 三态裁决）：
        // - Play：起播（并在兑现前先 clearFailedTracks()，Q14-1——仅用户显式 play 清失败集）；
        // - Pause：不起播，保持用户刚选的暂停；
        // - None（等待期未按 play/pause）：严格沿用旧默认（AutoSkip 起播、SeatReplacement
        //   看当前 Playing、User/EOS 不额外 _play），无干预路径行为逐字不变。
        const bool needPlay = playOverride == PlayOverride::Play
            || (playOverride == PlayOverride::None
                && (origin == SwitchOrigin::AutoSkip
                    || (origin == SwitchOrigin::SeatReplacement
                        && m_state.load() == MusicPlayerState::PlayingState)));
        // 净空口径与旧实现一致：User / SeatReplacement / Play 覆盖清已打开设备队列
        // （Pause 不改变既有按 origin 清空的口径，但不触发 _play）。
        if ((origin == SwitchOrigin::User || origin == SwitchOrigin::SeatReplacement
             || playOverride == PlayOverride::Play)
            && m_audioDev != nullptr && m_audioDev->isOpen()) {
            m_audioDev->clearQueue();
        }
        if (needPlay) {
            if (playOverride == PlayOverride::Play && m_musicList != nullptr) {
                // 仅在 commit 兑现时清（不在 pending 期按 play 时提前清），且只限用户
                // Play 覆盖：AutoSkip / SeatReplacement 的自动起播绝不清失败集，防坏曲循环。
                m_musicList->clearFailedTracks();
            }
            _play();
        }
        break;
    }
    case SwitchSettlement::Failed:
        // 失败不改当前曲目、不清设备队列（#276）；门闩在这里清——同步路径由
        // endSegmentSwitch(false) 清，pending 路径没有这一次调用。
        m_switching.store(false);
        if (origin == SwitchOrigin::SeatReplacement) {
            // Q14-3：补位候选耗尽时列表层 m_selectMusicProperties 已无条件置空，必须
            // 执行 _stopAfterPlaylistEmptied() 清掉播放器残留旧指针并落 Stopped——
            // 不被 playOverride == Pause 豁免（防列表当前已空而播放器残留旧曲）。
            _stopAfterPlaylistEmptied();
        } else if (playOverride == PlayOverride::Pause) {
            // Q2/Q14-2/Q14-3：等待期用户最后按了 pause，AutoSkip / EndOfStream / User
            // 失败一律保持真实原状态（严格零 updatePlayState、零 _stop）。
        } else if (origin == SwitchOrigin::AutoSkip) {
            updatePlayState(m_pendingSkipTerminal.load());
        } else if (origin == SwitchOrigin::EndOfStream) {
            // 与同步 EOS 前进失败逐字一致：落 Stopped。
            _stop();
        }
        // User（override 非 Pause）：不改播放状态（与 endSegmentSwitch(false) 一致）。
        break;
    case SwitchSettlement::Cancelled:
        // stop / clearPlaylist / 删除目标曲目作废：零设备动作，只清门闩（playOverride
        // 上面已清零）。
        m_switching.store(false);
        break;
    }
}

void MusicPlayer::Impl::onMusicPlayListError(ErrorCode code, const std::string &detail, int index,
                                             const std::string &path)
{
    if (isShuttingDown()) {
        return;
    }
    if (index < 0) {
        // 批量扫描汇总：不绑定曲目、不改变播放状态，只是让被拒文件可见
        std::string summary = FormatError(code, detail);
        LogPrintfWithTrace(SdkLogLevel::Warning, LOG_TAG, m_traceId,
                           "scan summary code=%d message=%s", static_cast<int>(code),
                           summary.c_str());
        if (m_listener != nullptr) {
            m_listener->onMusicPlayerError(code, detail, index, path, m_traceId);
        }
        return;
    }
    m_switching.store(false);
    std::string message = FormatError(code, detail);
    LogPrintfWithTrace(SdkLogLevel::Error, LOG_TAG, m_traceId,
                       "playlist error code=%d message=%s index=%d path=%s", static_cast<int>(code),
                       message.c_str(), index, path.c_str());
    if (m_audioDev != nullptr) {
        m_audioDev->stop();
        m_audioDev->close();
    }
    // 契约（规格 §3 / #87）：原因先于结果，onError 在状态变化之前。
    if (m_listener != nullptr) {
        m_listener->onMusicPlayerError(code, detail, index, path, m_traceId);
    }
    const bool canAutoSkip  = canAutoSkipError(code);
    const uint64_t guardUid = m_currentPlayback.currentUid();
    recoverFromError(ErrorRecoveryKind::Playlist, canAutoSkip, guardUid);
}

void MusicPlayer::Impl::reportPosition(uint64_t positionMs, uint64_t trackUid, bool resetFloor,
                                       uint64_t epoch)
{
    if (isShuttingDown() || m_listener == nullptr) {
        return;
    }
    // 迟到 / 乱序 / 不属于当前会话的样本由位置会话丢弃；只上报被接受的样本。
    if (!m_positionSession.commit(epoch, trackUid, positionMs, resetFloor)) {
        return;
    }
    m_listener->onMusicPlayerPositionChanged(positionMs);
}

void MusicPlayer::Impl::updatePlayState(MusicPlayerState state)
{
    if (isShuttingDown()) {
        return;
    }
    // 契约（规格 §3 / §4）：重复控制命令不重复发 onStateChanged，状态序列无相邻重复。
    // 去重键是「最近对外发出的状态」而非 m_state：初值 Stopped 从未发过，
    // 首播即失败 / skip 失败时仍要通知一次，不能静默停在 Stopped。
    if (m_stateNotified && m_lastReportedState == state) {
        return;
    }
    m_state.store(state);
    m_lastReportedState = state;
    m_stateNotified     = true;
    m_listener->onMusicPlayerStateChanged(state);
}

bool MusicPlayer::Impl::shouldAutoSkipOnError() const
{
    if (isShuttingDown()) {
        return false;
    }
    if (!m_autoSkipOnError.load()) {
        return false;
    }
    const int count = m_musicList ? m_musicList->getMusicCount() : 0;
    if (count <= 1) {
        return false;
    }
    const int failures = m_skipFailures.load();
    return failures < count;
}

std::string MusicPlayer::Impl::newTraceId()
{
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    uint64_t seq = m_traceSeq.fetch_add(1) + 1;
    std::ostringstream oss;
    oss << ms << "-" << seq;
    return oss.str();
}

void MusicPlayer::Impl::bumpTraceId(const char *reason)
{
    m_traceId = newTraceId();
    m_musicList->setTraceId(m_traceId);
    LogPrintfWithTrace(SdkLogLevel::Info, LOG_TAG, m_traceId, "trace start reason=%s",
                       reason ? reason : "unknown");
}

bool MusicPlayer::Impl::isShuttingDown() const
{
    return m_shuttingDown.load();
}

void MusicPlayer::Impl::fillSilence(void *data, int len) const
{
    if (data != nullptr && len > 0) {
        std::memset(data, 0, len);
    }
}

MusicPlayer::MusicPlayer(MusicPlayerListener *listener, std::string &logDir)
    : m_impl(new Impl(listener, logDir))
{
}

MusicPlayer::~MusicPlayer() { }

void MusicPlayer::addMusicDir(const std::string &dir)
{
    m_impl->addMusicDir(dir);
}

void MusicPlayer::play()
{
    m_impl->play();
}

void MusicPlayer::pause()
{
    m_impl->pause();
}

void MusicPlayer::stop()
{
    m_impl->stop();
}

MusicPlayerState MusicPlayer::state()
{
    return m_impl->state();
}

void MusicPlayer::setPosition(uint64_t pos)
{
    m_impl->setPosition(pos);
}

void MusicPlayer::next()
{
    m_impl->next();
}

void MusicPlayer::previous()
{
    m_impl->previous();
}

void MusicPlayer::setCurrentIndex(int index)
{
    m_impl->setCurrentIndex(index);
}

void MusicPlayer::addTrack(const std::string &path)
{
    m_impl->addTrack(path);
}

void MusicPlayer::removeTrack(int index)
{
    m_impl->removeTrack(index);
}

void MusicPlayer::clearPlaylist()
{
    m_impl->clearPlaylist();
}

int MusicPlayer::getMusicCount()
{
    return m_impl->getMusicCount();
}

void MusicPlayer::moveTrack(int from, int to)
{
    m_impl->moveTrack(from, to);
}

void MusicPlayer::setPlaylistOrder(const std::vector<int> &order)
{
    m_impl->setPlaylistOrder(order);
}

void MusicPlayer::setPlaybackMode(MusicPlaybackMode mode)
{
    m_impl->setPlaybackMode(mode);
}

MusicPlaybackMode MusicPlayer::playbackMode() const
{
    return m_impl->playbackMode();
}

void MusicPlayer::setAutoSkipOnError(bool enabled)
{
    m_impl->setAutoSkipOnError(enabled);
}

bool MusicPlayer::autoSkipOnError() const
{
    return m_impl->autoSkipOnError();
}

void MusicPlayer::setVolume(int percent)
{
    m_impl->setVolume(percent);
}

int MusicPlayer::volume() const
{
    return m_impl->volume();
}

void MusicPlayer::setMuted(bool muted)
{
    m_impl->setMuted(muted);
}

bool MusicPlayer::muted() const
{
    return m_impl->muted();
}

size_t MusicPlayer::queuedBytesForTest() const
{
    return m_impl->queuedBytesForTest();
}

StreamMetrics MusicPlayer::metricsForTest() const
{
    return m_impl->metricsForTest();
}

bool MusicPlayer::retiredTaskExpiredForTest() const
{
    return m_impl->retiredTaskExpiredForTest();
}

bool MusicPlayer::setAudioDeviceForTest(std::shared_ptr<IAudioDevice> device)
{
    return m_impl->setAudioDeviceForTest(std::move(device));
}
}
