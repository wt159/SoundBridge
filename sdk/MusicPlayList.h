#pragma once

#include "AudioBuffer.h"
#include "AudioCommon.hpp"
#include "AudioRingBuffer.h"
#include "AudioStreamDecoder.h"
#include "ErrorCode.hpp"
#include "ExtractorHelper.hpp"
#include "FileSource.h"
#include "NonCopyable.hpp"
#include "PlaybackMode.h"
#include "RandomBag.h"
#include "ScanExecutor.h"
#include "SwitchOpenExecutor.h"
#include "SwitchSession.h"
#include "WorkQueue.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace sdk {

// 派生曲目身份键（ADR 0014）：绝对化 → 词法归一（消 `.` 与 `..`）→ 分隔符统一 `/`
// → Windows 下按宽字符折叠大小写。`http(s)://` 原样返回、不做归一化。
// 只做词法处理，不碰文件系统（不解析符号链接、不要求路径存在），因此文件删除后
// 同一路径的键不变。**不保证列表内唯一**：`addMusic` 无去重。
std::string deriveMusicId(const std::string &path);

struct FileProperties {
    std::string fullPath;
    // fullPath 的归一化形式，入列时由 deriveMusicId() 计算（唯一 choke point）。
    std::string musicId;
    std::string fileName;
    std::string extensionName;
    std::string fileDir;
    // 来源是 http(s) URL（契约 §4.4）：此时 fileDir 是 URL 前缀而非文件系统目录，
    // 因此 `Player::trackDirectory()` 对它一律返回空串。判定与 parseFileName 内的
    // 扩展名剥离共用同一处前缀检查，不另开分类点。
    bool urlSource = false;

    // 三个字段的口径（2026-12-06，裁决 #430 / 规格 app-ui-spec.md §3.1 注记）：
    //   fileDir       = 目录部分，分隔符统一 '/'，含末尾 '/'
    //   fileName      = **真实文件名，含最后一个扩展名**（不再剥，展示层要它来显示格式）
    //   extensionName = 最后一个点段（含点），无扩展名时为空
    void parseFileName()
    {
        if (fullPath.empty())
            return;
        // 分隔符必须两种都认：recursiveFileSearch() 返回 native 形态（Windows 为 '\'），
        // 而 Qt 侧注入的曲库根是 '/' 形式，fullPath 因此可能混用两者。只认 '/' 时
        // find_last_of 会落在根的父目录上，fileName 吞进根的末段（零信息前缀
        // "music\"），这正是列表文本长期带前缀的根因。
        size_t lastSlashPos    = fullPath.find_last_of("/\\");
        // 无分隔符（纯文件名）也要有落点：原实现整块跳过 ⇒ 三字段全空 ⇒
        // extensionName 为空 ⇒ createExtractor 选不到提取器。结构缺口，不是边界情况。
        const size_t nameStart = (lastSlashPos == std::string::npos) ? 0 : lastSlashPos + 1;
        if (lastSlashPos != std::string::npos) {
            fileDir = fullPath.substr(0, nameStart);
            // 与 id 的口径一致：目录部分的分隔符统一成 '/'。
            for (size_t i = 0; i < fileDir.size(); ++i) {
                if (fileDir[i] == '\\') {
                    fileDir[i] = '/';
                }
            }
        }
        fileName = fullPath.substr(nameStart);
        // 仅 URL 可能带 query / fragment：切扩展名之前先去掉，避免被 "?token=..." /
        // "#frag" 污染。本地 POSIX 文件名可合法包含 '#'，不能被误剥离，
        // 因此只在 http:// / https:// 前缀时才剥离。
        const bool isUrl
            = fullPath.compare(0, 7, "http://") == 0 || fullPath.compare(0, 8, "https://") == 0;
        urlSource = isUrl;
        if (isUrl) {
            const size_t queryOrFragment = fileName.find_first_of("?#");
            if (queryOrFragment != std::string::npos) {
                fileName = fileName.substr(0, queryOrFragment);
            }
        }
        // 扩展名单独给出供提取器选择；fileName 不再剥掉它。
        size_t lastDotPos = fileName.find_last_of(".");
        if (lastDotPos != std::string::npos) {
            extensionName = fileName.substr(lastDotPos);
        }
    }
};

struct SignalProperties {
    AudioSpec spec;
    uint64_t durationMs;
    // 唯一位置口径：来自 AudioStreamDecoder::positionMs()（段基准 + ring 段内读计数）。
    std::atomic<uint64_t> curPositionMs;
    off64_t dataSize;
};

struct ProcessProperties {
    std::shared_ptr<DataSource> source;
    std::shared_ptr<ExtractorHelper> extractor;
};

struct MusicProperties {
    size_t index;
    // 进程内曲目身份（ADR 0018）：只在对象生命周期内唯一，不跨启动、不进公开面。
    // index 会因 compaction 而变化，但要判「是不是同一曲」的地方一律比 uid。
    // 0 永远不是有效 uid（从 1 起分配）。
    uint64_t uid;
    FileProperties fileProperties;
    SignalProperties signalProperties;
    ProcessProperties processProperties;
    // 探测期解析并统一归一后的内嵌歌词原文（#655 / #657 / 执行票 #659）：与 spec / durationMs
    // 同批从 extractor->getLyrics() 拷出；无标签 / 空白 / 被拒为空串。发布点经 MusicIndex
    // 进入 PlayerCallbacksAdapter 快照，供 Player::trackLyrics() 读取。
    std::string lyrics;
};

using MusicPropertiesPtr = std::shared_ptr<MusicProperties>;

// 一次播放任务：ring 与 decoder 由**当前曲目独占**，跨曲目不复用（规格 #55 第 4.3 节）。
//
// - 创建者：播放列表在做「这次要播哪首」的决定时造；消费者只借指针，不持有所有权。
// - 销毁时机：切歌时旧任务移入退役槽（abort 不 join），join 交给退役线程退出后的消费拍
//   （`reapRetiredTaskIfFinished()`）或下一次切歌 / stop / 析构（规格
//   doc/buffering-switching-spec.md §5）；旧 ring 保活到 join 完成。
// - 成员声明顺序决定析构顺序：decoder 声明在 ring 之后，所以先析构 decoder（其析构函数
//   join 掉自己的解码线程），再释放它只持有裸指针的 ring。`owner` 声明在最前，因此最后
//   析构——解码线程只持有 extractor 的裸指针，条目必须活到线程退出。
struct PlaybackTask {
    PlaybackTask(const std::shared_ptr<AudioRingBuffer> &ringBuffer,
                 const std::shared_ptr<AudioStreamDecoder> &streamDecoder, uint64_t trackIdentity,
                 const MusicPropertiesPtr &owningProperties, SourceLease &&sourceLease)
        : owner(owningProperties)
        , lease(std::move(sourceLease))
        , ring(ringBuffer)
        , decoder(streamDecoder)
        , trackUid(trackIdentity)
    {
    }

    // extractor 的保活引用（#268 实证的 UAF）：decoder 只拿 `extractor.get()` 的裸指针，
    // 以前靠「条目一直留在 m_musicListProperties 里」这个偶然事实续命。removeTrack 把这个
    // 前提打破了——条目一 erase，extractor 立刻析构，而退役任务只 abort 不 join，解码线程
    // 还在读它。MinGW 上释放的堆块仍映射所以没崩，glibc 直接 SIGSEGV。
    // 与 ring 同一策略：保活到 join 完成。
    MusicPropertiesPtr owner;
    // 数据源租约（规格 streaming-playback-spec.md §4.5）：声明在 ring / decoder 之前，
    // 析构逆序 ⇒ decoder 先 stop()（内含 join）、租约后 release()。「关闭晚于 join」
    // 由声明顺序结构性保证，三个收尾点不需要显式 close，也不需要同一性守卫。
    SourceLease lease;
    std::shared_ptr<AudioRingBuffer> ring;
    std::shared_ptr<AudioStreamDecoder> decoder;
    // 曲目身份（ADR 0018）：位置会因 compaction 变化，uid 不变。所有「这个任务是不是
    // 当前曲目的」判据都只认它，不再比较 index。
    uint64_t trackUid;
};

using PlaybackTaskPtr = std::shared_ptr<PlaybackTask>;

// 列表编辑的结果（ADR 0018 / 契约 §4.1）：播放器层据此决定「补位后是否恢复播放」「是否停机」。
// 列表层只做「删条目 + 重编号 + 发布载荷 + 选落点」，状态机仍归 MusicPlayer。
enum class PlaylistEditOutcome {
    Dropped, // 非法下标 / 空列表：丢弃，零回调、零查询值变化（契约 §4.1）
    RemovedOther, // 删的不是当前曲目；当前曲目的 index 可能已变（R2 由播放器层补 TC）
    CurrentReplaced, // 删的是当前曲目，已补位到新落点（当前曲目已换、已发 TC）
    CurrentCleared, // 删的是当前曲目，列表为空或全部不可播：当前曲目已置空
};

// SwitchOrigin / SwitchSettlement / PlayOverride / SwitchFailureTerminal 统一定义在
// SwitchSession.h（候选 04 Q11，避免 SwitchSession 反向包含 MusicPlayList.h 形成循环依赖），
// sdk:: 命名空间下名字对旧代码不变。

// 切歌富结果入口返回值（候选 04 Q8）：播放器据此与 SwitchSession 静态真值表统一收尾，
// 不再在调用后事后轮询 switchPending()。editOutcome 仅 removeTrackCall 使用，其余入口忽略。
struct SwitchCallResult {
    bool accepted;
    bool pending;
    SwitchOrigin origin;
    PlayOverride playOverride;
    SwitchFailureTerminal failureTerminal;
    bool clearedSelection;
    bool handled;
    PlaylistEditOutcome editOutcome;

    SwitchCallResult()
        : accepted(false)
        , pending(false)
        , origin(SwitchOrigin::User)
        , playOverride(PlayOverride::None)
        , failureTerminal(SwitchFailureTerminal::NotApplicable)
        , clearedSelection(false)
        , handled(false)
        , editOutcome(PlaylistEditOutcome::Dropped)
    {
    }
};

class MusicPlayListCallback {
public:
    virtual ~MusicPlayListCallback()                                    = default;
    virtual void putMusicPlayListCurBuf(MusicPropertiesPtr property)    = 0;
    virtual void updateMusicList(std::vector<MusicPropertiesPtr> &list) = 0;
    virtual void onMusicPlayListError(ErrorCode code, const std::string &detail, int index,
                                      const std::string &path)
        = 0;
    // pending 切歌的最终结果（ADR 0020 决策 2/3/5 + 候选 04 Q8：载荷升级为 SwitchSettlementInfo）。
    // 默认空实现，既有回调无需改动；MusicPlayListCallback 回调总数仍为 5 个。
    virtual void onPendingSwitchSettled(const SwitchSettlementInfo & /*info*/) { }

    // 播放期重开失败（规格 player-state-contract.md §4.1，地图 #273 / #276）：与入列失败分开，
    // 因为播放器层对后者的处置是「停设备 + 置 Stopped」，而重开失败要求**不改播放状态**。
    // 默认转发到 onMusicPlayListError，既有回调实现无需改动。
    virtual void onPlaybackOpenFailed(ErrorCode code, const std::string &detail, int index,
                                      const std::string &path)
    {
        onMusicPlayListError(code, detail, index, path);
    }
};

class MusicPlayList : public NonCopyable, public std::enable_shared_from_this<MusicPlayList> {
public:
    // 控制线程等待 open 的上限（ADR 0020 决策 1）：100 ms 控制预算的一半留给
    // 「退役旧任务 + 建 decoder + 清设备队列」，stop 恰逢等待起点时最坏 50 ms 生效。
    static const int kSwitchOpenWaitMs            = 50;
    // 扫描回投背压（ADR 0021 决策 3）：控制队列中「已回投未插入」的条数上限。
    // 目的不是防阻塞（单条插入 O(1)），而是防千条结果一次性涌入把 10 ms 消费节拍挤后。
    static const size_t kScanInsertOutstandingMax = 8;

private:
    MusicPlayListCallback *m_callback;
    // 条目数镜像（恒等于 m_musicListProperties.size()），只在队列线程写、任意线程读。
    // 原来的名字 m_curIndex 会诱导人把它当「当前下标」，它就是计数。
    std::atomic<size_t> m_count;
    WorkQueue *m_workQueue;
    AudioSpec m_devSpec;
    MusicPropertiesPtr m_selectMusicProperties;
    std::vector<MusicPropertiesPtr> m_musicListProperties;
    mutable std::mutex m_traceMutex;
    std::string m_traceId;

public:
    MusicPlayList() = delete;
    MusicPlayList(MusicPlayListCallback *callback, WorkQueue *wq, AudioSpec &devSpec);
    ~MusicPlayList();

    void addMusic(const std::string &musicPath);
    void addMusicWithNotify(const std::string &musicPath, std::function<void()> onDone);
    // 目录扫描（ADR 0021 决策 1/2/5）：提交请求即返回。遍历与逐文件探测都在
    // ScanExecutor 的线程上顺序执行，结果经控制队列按到达序增量插入。
    // 第二次调用取消旧请求（后者胜）；被取消的请求不产汇总、零回调。
    void scanDirectory(const std::string &rootPath);
    // 列表编辑（ADR 0018 / 契约 §4.1）：三个命令都是**纯入队**，调用者线程零文件系统访问。
    void addTrack(const std::string &musicPath);
    void removeTrack(int index);
    void clearPlaylist();
    // 同步版本只在 WorkQueue 线程上执行（测试可直接调用）。语义与异步版本一致。
    bool addTrackSync(const std::string &musicPath);
    PlaylistEditOutcome removeTrackSync(int index);
    bool clearPlaylistSync();
    // 重排 / 整序（契约 §4.5）：合法则改序、重编 index、发一次 PL 并返回 true；
    // 入参不合法、空列表、from == to 一律丢弃（零回调、返回 false）。
    // 不碰当前曲目对象、不碰洗牌袋成员；TC 由 MusicPlayer 层按 before/after 下标补发。
    bool moveTrackSync(int from, int to);
    bool setPlaylistOrderSync(const std::vector<int> &order);
    void next();
    void pervious();
    void setCurrentIndex(int index);
    void updateList();
    int getMusicCount();
    void setPlaybackMode(MusicPlaybackMode mode);
    MusicPlaybackMode playbackMode() const;
    bool nextSync();
    bool previousSync();
    bool setCurrentIndexSync(int index);
    void setTraceId(const std::string &traceId);
    bool advanceToNextTrack();
    bool skipToNextPlayable();
    // 富结果具名入口（候选 04 Q8）：内部各自拼 SwitchRequest 走同一个 SwitchSession + 泵，
    // 返回 SwitchCallResult 供 MusicPlayer 统一收尾；上方 bool / PlaylistEditOutcome
    // 旧签名保留为薄包装。
    SwitchCallResult nextCall();
    SwitchCallResult previousCall();
    SwitchCallResult setCurrentIndexCall(int index);
    SwitchCallResult advanceCall();
    SwitchCallResult skipCall(SwitchFailureTerminal failureTerminal);
    SwitchCallResult removeTrackCall(int index);
    // pending 等待期登记 playOverride 三态覆盖（候选 04 Q11）：仅在 isPending() 时写入并返回 true。
    bool setSwitchPlayOverride(PlayOverride value);

    // 当前播放任务（ring + decoder + 曲目号）。没有任务时返回空：停止状态、切歌窗口、
    // 以及扫描阶段都属于这一类。调用方拿到的是快照，持有期间任务不会被销毁。
    PlaybackTaskPtr currentTask() const;
    // 是否处于「已接受切换意图、重开结果尚未回来」的等待期（ADR 0020）。等待期
    // 当前曲目与当前任务都还是旧的；commit / 失败 / 作废 / 被新意图顶替之后归 false
    // （被顶替后若新意图又转 pending，则随新 pending 重新为 true）。直接读
    // SwitchSession 的唯一原子 m_pendingFlag（经 isPending()），不再另存镜像。
    bool switchPending() const;
    // 仅供测试（ADR 0011）：退役槽的弱引用快照。不延长任务生命周期，任务销毁后自动过期；
    // 用于观察「切换窗口是否关闭」，不暴露可操作句柄。
    std::weak_ptr<PlaybackTask> retiredTaskForTest() const;
    // 为「当前曲目」准备播放任务。已经有一个活着的任务（暂停后恢复）就复用；
    // 没有 / 已结束 / 已失败则把旧任务移入退役槽（只置取消位，不 join），再建新 ring
    // 与新 decoder（规格 §5.1）。
    bool startCurrentTask();
    // 丢弃当前任务：先回收退役任务，再 join 当前解码线程，然后销毁 ring
    // （旧 PCM 一律丢弃、不 drain）。stop 是终态，两个槽都同步 join。
    void stopCurrentTask();
    // 作废 pending 并发 Cancelled settlement（ADR 0020 决策 3 stop 行：stop / clearPlaylist /
    // 删除目标曲目 / 析构；Cancelled 在播放器侧零设备动作）。幂等：非 pending
    // 时立即返回、不递增代际、不发 settlement。 析构路径传
    // notify=false：回调对象可能已半析构，只作废不通知。
    void cancelPendingSwitch(bool notify = true);
    // 非阻塞回收：退役任务的解码线程已退出时 join 并释放。消费定时任务每拍调用，
    // 让「切换窗口」在旧线程退出后立即结束，而不是拖到下一次控制事件（规格 §5.3）。
    void reapRetiredTaskIfFinished();

    // 本次播放会话内因坏数据失败过的曲目：自动跳过不再回头重试（同一曲不重试第二次）。
    // 用户按播放（MusicPlayer::play）时清空，视为新会话。
    void markTrackFailed(uint64_t uid);
    bool isTrackFailed(uint64_t uid) const;
    void clearFailedTracks();
    // 仅供测试（ADR 0011/0018）：第 index 条曲目的进程内 uid；越界返回 0。
    // 失败集合按 uid 记账，测试要用它把「第几条」翻译成身份。
    uint64_t trackUidForTest(size_t index) const;
    // 仅供测试：第 index 条条目的弱引用；越界返回空。
    // 用途是断言**所有权**而非「值」——删除当前曲目后，退役任务必须仍持有该条目，
    // 否则解码线程读的就是已释放的 extractor（#268 在 glibc 上的 SIGSEGV）。
    std::weak_ptr<MusicProperties> trackRefForTest(size_t index) const;

    // 仅供测试（ADR 0022 D2/D3）：洗牌注入器与袋的三态观测面。
    // 传 nullptr / 空 function 即复位，默认走 std::shuffle；只在测试设、测完归零。
    void setShuffleForTest(std::function<void(std::vector<uint64_t> &)> fn);
    // 未建 / 已建（含已抽空）。模式快照与当前模式不一致时按「丢弃」处理并真正落地。
    bool randomBagBuiltForTest() const;
    // 剩余条目（[cursor, end) 的拷贝，保序）；未建时为空。互斥量下拷贝，不返回内部引用。
    std::vector<uint64_t> randomBagForTest() const;

    // 批量扫描汇总：被拒文件不进播放列表，永远不会成为「当前曲目」，
    // 只能靠这份按错误码分桶的汇总把它们报给 UI（规格 5.4 H6）。
    void reportScanSummary();

protected:
    void _addMusic(const std::string &musicPath);
    void _addTrack(const std::string &musicPath);
    void _removeTrack(int index);
    void _clearPlaylist();
    void _next();
    void _pervious();
    void _setCurrentIndex(int index);
    void _updateList();

private:
    // 扫描请求（ADR 0021 决策 6）：每次 scanDirectory 一个，自带取消位、未完结果
    // 计数与回投队列。请求指针只在控制线程读写；扫描线程只碰请求自身，不碰列表。
    struct ScanRequest;
    // 一次探测的自包含结果（ADR 0021 决策 5）：路径、已填好 extractor / spec /
    // durationMs 的条目、成功与否 + 错误码 + detail + 成因 + 耗时。
    struct ScanProbeOutcome;
    // 一次有界 open 的资源槽（候选 04 Q11）：job 只捕获其 weak_ptr，列表持 shared_ptr
    // （m_activeJobSlot），作废/顶替后弱引用失效使排队 job 直接退出，句柄峰值 <=2。
    struct OpenJobSlot;
    // 当前尝试的外层快照（只在控制线程泵内读写；含 MusicPropertiesPtr / 租约，不进
    // SwitchSession）。
    struct ActiveAttempt {
        uint64_t opId;
        MusicPropertiesPtr target;
        std::shared_ptr<SourceLease> lease;
        sdk_utils::status_t status;
        SwitchOrigin origin;
        std::string traceId;
        std::string path;
        int index;

        ActiveAttempt()
            : opId(0)
            , target()
            , lease()
            , status(sdk_utils::UNKNOWN_ERROR)
            , origin(SwitchOrigin::User)
            , traceId()
            , path()
            , index(-1)
        {
        }
    };
    // 切歌唯一驱动泵（候选 04 Q6/Q15）：同步与 pending、续做共用同一个 while 循环。
    // 终态/发布决策执行完外部回调后不回喂、不碰成员，直接用栈上 Decision 快照退出。
    SwitchCallResult runSwitchPump(const SwitchSession::Event &initialEvent);
    SwitchCallResult runSwitchRequest(const SwitchRequest &request);
    // 把 IO 结果投回控制队列（IO 执行器线程调用；目标析构则静默丢弃）。
    void postSwitchOpenCompleted(const std::weak_ptr<OpenJobSlot> &slot);
    // 「租约已到手」到任务接管的公共尾部（ADR 0020 决策 2）：同步 commit 与
    // pending commit 两条出口共用，防止漂移。lease 必须已 valid；失败上报归调用方。
    bool installSwitchTask(const MusicPropertiesPtr &musicProperties,
                           std::shared_ptr<SourceLease> &lease, const std::string &traceId);
    // 删除当前曲目 / 重新补位请求（origin == SeatReplacement，Random 走洗牌袋，其余走
    // seatingOrder）。
    SwitchCallResult seatReplacementCall(size_t position);
    // 发布「已切到这条」：位置归零、重置其他条目进度、回调 TC/DC/PC。
    void publishSelection(const MusicPropertiesPtr &musicProperties);
    MusicPropertiesPtr findTrackByUid(uint64_t uid) const;
    // 扫描（ADR 0021）：控制线程提交 / 取消；扫描线程只跑 runScanRequest。
    void cancelScan();
    std::shared_ptr<ScanRequest> currentScan() const;
    static void runScanRequest(const std::weak_ptr<MusicPlayList> &weakSelf,
                               const std::shared_ptr<ScanRequest> &request);
    // 只读文件系统与 ExtractorFactory，不碰任何列表成员（ADR 0021 决策 5）。
    static ScanProbeOutcome probeMusicFile(const std::string &musicPath);
    // 把请求里的就绪结果按到达序取出并插入（只允许在控制线程执行）。
    void onScanResultsReady(const std::shared_ptr<ScanRequest> &request);
    // 全部结果落地后发一次汇总 + 列表载荷（只允许在控制线程执行）。
    void maybeFinishScan(const std::shared_ptr<ScanRequest> &request);
    // 把「有结果可取了」投回控制队列（扫描线程调用；目标析构则静默丢弃）。
    static void postScanResultsReady(const std::weak_ptr<MusicPlayList> &weakSelf,
                                     const std::shared_ptr<ScanRequest> &request);
    // 仍是当前请求？（代际校验的唯一读点：scanDirectory 在调用线程写、控制线程读，
    // 两者可能并发，必须经 m_scanMutex。）
    bool isCurrentScan(const std::shared_ptr<ScanRequest> &request) const;
    // 入列的唯一实体：扫描与 addTrack 共用，差别只在「用户显式命令」这一路上的失败表达
    // 与拒绝累计（契约 §4.1 失败三类）。返回 nullptr 表示该条目没有进列表。
    MusicPropertiesPtr addMusicInternal(const std::string &musicPath, bool userInitiated);
    // 把一次探测结果落成列表状态：index / uid / push_back / 计数 / 首曲登记 /
    // 拒绝记账 / 上报全部在这里（ADR 0021 决策 5，只在控制线程执行）。
    // request 为空表示不来自目录扫描（addMusic / addTrack），不记扫描拒绝。
    MusicPropertiesPtr insertProbedTrack(const ScanProbeOutcome &outcome, bool userInitiated,
                                         const std::shared_ptr<ScanRequest> &request);
    // 请求级拒绝汇总（ADR 0021 决策 6）：数据源是请求自己的 rejects / causes。
    void reportScanSummaryFor(const std::shared_ptr<ScanRequest> &request);
    // 补位序（ADR 0018 §1）：只算候选 uid 序，不产生副作用。
    // Sequential / Loop / 单曲模式 → 从 p 起的环形 uid 序（Random 由 SwitchSession 走
    // DrawRandomCandidate）。
    std::vector<uint64_t> seatingOrder(size_t p);
    // 无条件发布全量列表（列表编辑命令专用）。扫描路径仍走 _updateList() 的空列表守卫。
    void publishPlaylist();
    // 换任务：旧任务只 abort、移入退役槽（不 join），再为新曲造 ring + decoder 并 start()。
    // 退役任务的 join 推迟到退役线程退出后的消费拍 / 下一次切歌 / stop / 析构（规格 §5）。
    bool replacePlaybackTask(const MusicPropertiesPtr &musicProperties);
    // 把当前任务移入退役槽：只置取消位，不 join；槽满时先 join 上一个退役任务。
    void retireCurrentTask();
    // 回收退役槽：同步 join 并释放。调用点：下一次切歌 / stop / 析构，
    // 以及退役线程退出后的消费拍（reapRetiredTaskIfFinished）。
    void joinRetiredTask();
    // 只清位置 / 数据量这类元数据；任务（ring / decoder）不属于曲目，不在遍历范围内。
    void resetTrackProgressExcept(uint64_t keepUid);
    void reportError(ErrorCode code, const std::string &detail,
                     const MusicPropertiesPtr &musicProperties, bool userInitiated = false);
    // 播放期重开失败（规格 player-state-contract.md §4.1）：一次 onError、记账为失败曲目，
    // 不改播放状态、不进扫描汇总。index 用条目在列表中的下标，不是 -1。
    void reportPlaybackOpenFailure(const MusicPropertiesPtr &musicProperties,
                                   sdk_utils::status_t status);
    // 请求级拒绝记账（ADR 0021 决策 6）：只写进该请求自己的 rejects / causes，
    // 扫描被废弃时随请求一起丢弃，不会串到下一批。
    void recordScanRejection(const std::shared_ptr<ScanRequest> &request, ErrorCode code);
    // 打开失败成因（#278）：与 rejects 同一个请求、同一把锁，只在入列期记账。
    void recordScanRejectCause(const std::shared_ptr<ScanRequest> &request, const char *cause);
    std::string currentTraceId() const;

private:
    std::atomic<MusicPlaybackMode> m_playbackMode;
    // 模式代次（ADR 0022 决策 5/7）：每次模式真正变化时递增。setPlaybackMode 不过工作
    // 队列、也无法在 API 线程洗牌，因此袋靠「快照 + 代次」双校验判失效——Random → 其他
    // → Random 之间没有任何袋操作 / 观测时，快照会重新匹配，只有代次能识别出这是新一轮。
    std::atomic<uint64_t> m_modeGeneration;
    // uid 单调递增、不复用；只在队列线程写。
    uint64_t m_nextUid;
    // Random 洗牌袋（ADR 0022）：袋、游标、模式 / 代次快照、RNG 与测试注入器都在
    // RandomBag；本类只按次传入当前列表 uid 快照与模式 / 代次。
    RandomBag m_randomBag;
    // 当前播放任务。只有控制线程写，消费者读快照；锁只保护指针本身，ring 内部无锁。
    mutable std::mutex m_taskMutex;
    PlaybackTaskPtr m_currentTask;
    // 单槽退役：切歌时旧任务在这里等下一次控制事件 join（规格 §5.1）。
    PlaybackTaskPtr m_retiredTask;
    // 切歌重开执行器（ADR 0020）：所有 acquire() 都在这条线程上执行。
    std::unique_ptr<SwitchOpenExecutor> m_openExecutor;
    // 目录扫描执行器（ADR 0021 决策 1）：遍历与探测都在它的线程上，控制面零占用。
    std::unique_ptr<ScanExecutor> m_scanExecutor;
    // 当前扫描请求（控制线程读写）。回投结果先比对身份，不是当前请求即丢弃
    // （ADR 0021 决策 6 的代际校验）。scanDirectory 跑在调用线程、clearPlaylist
    // 跑在控制线程，两者可能并发 ⇒ 指针本身由 m_scanMutex 保护。
    mutable std::mutex m_scanMutex;
    std::shared_ptr<ScanRequest> m_scanRequest;
    // 扫描请求代际：每次 scanDirectory 在 m_scanMutex 保护下递增，插入校验只认它
    // （ADR 0021 决策 6「back 回投只携带请求的 shared_ptr 与结果」的判定依据）。
    uint64_t m_scanGeneration = 0;
    // 切歌会话纯状态机（候选 04 Q7/Q11）：会话状态唯一归它持有；isPending() 原子标志由它内部维护。
    SwitchSession m_switchSession;
    // 当前尝试与在途 job 的外层资源槽（只在控制线程泵内读写，Cancel 作废时同步清理）：
    // 句柄生命周期与旧 PendingSwitch 等价（峰值 <=2，析构安全，job 只捕获 weak_ptr）。
    ActiveAttempt m_activeAttempt;
    std::shared_ptr<OpenJobSlot> m_activeJobSlot;
    mutable std::mutex m_failedMutex;
    // 本次播放会话内失败的**条目**身份（ADR 0018 §2）：按 uid 而不是 index 记账，
    // 压缩重排不会让「已知坏曲」漂移到别人头上；也不能按 TrackInfo::id——
    // id 不唯一，一条坏文件会毒化同路径的所有副本。
    std::set<uint64_t> m_failedUids;
};
}
