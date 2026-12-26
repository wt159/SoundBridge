#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sdk {

// pending 切歌的最终结果（ADR 0020，地图 #285 / #287）。从未建立 pending 的同步切换不产生
// 本事件；已建立 pending 的会话（含失败后续做候选）恰有一次终态事件——Committed 时 TC
// 先发、本事件随后收口。
enum class SwitchSettlement {
    Committed, // 已 commit：TC / DC / PC 已按既有次序发出
    Failed, // 重开失败：已按 #276 上报，终态由 decideTerminal 给出
    Cancelled, // 被 stop / clearPlaylist / 删除目标曲目作废：零设备动作
};

// 切换意图的来源。失败终态：User 不改播放状态；AutoSkip 按 SwitchFailureTerminal 落
// Paused / Stopped；EndOfStream 落 Stopped；SeatReplacement 耗尽清空收口——由
// SwitchSession::decideTerminal 统一给出，与既有同步路径一致。
enum class SwitchOrigin {
    User,
    AutoSkip,
    EndOfStream,
    SeatReplacement,
};

// 切歌等待期的用户播放/暂停覆盖（候选 04 Q2）：pending 期最后一次 play/pause 胜；
// None 表示等待期用户未表态，起播完全按 origin 既有默认规则。跨新切歌意图顶替保留
// （仅当旧会话在 pending），commit / 失败 / 作废终态消费清零。
enum class PlayOverride {
    None,
    Play,
    Pause,
};

// AutoSkip 恢复终态来源（候选 04 Q8/Q11）：解码恢复 = Paused，播放列表 / 设备恢复 = Stopped。
// NotApplicable 用于非 AutoSkip 或未指定（AutoSkip 下按 Paused 处理，等于旧默认 PausedState）。
enum class SwitchFailureTerminal {
    NotApplicable,
    Paused,
    Stopped,
};

// 播放器终态动作（候选 04 Q11 + Q14-3 真值表，纯枚举无嵌套载荷）。
enum class TerminalAction {
    None, // Cancelled / 非失败终态调用：零动作
    Keep, // 严格零状态写入：User 失败，以及 override==Pause 豁免的 AutoSkip / EndOfStream 失败
    RestorePaused, // updatePlayState(PausedState)：AutoSkip 失败且 override!=Pause 且
                   // terminal!=Stopped
    RestoreStopped, // updatePlayState(StoppedState)：AutoSkip 失败且 override!=Pause 且
                    // terminal==Stopped
    StopPlayback, // _stop()：EndOfStream 失败且 override!=Pause
    ClearAndStopPlayback, // _stopAfterPlaylistEmptied()：SeatReplacement 失败（不被 Pause 豁免）
};

// 有界等待结果纯枚举（与 SwitchOpenExecutor::WaitResult
// 一一对应，由泵映射；本头文件不依赖执行器）。
enum class WaitOutcome {
    Completed,
    TimedOut,
    Stopped,
};

// commit 指令（候选 04 Q11 decideCommit）：clearQueue / autoPlay
// 由唯一执行器在控制队列读取本地事实后执行。
struct CommitDirective {
    bool clearQueue;
    bool autoPlay;
    CommitDirective(bool clearQueue_ = false, bool autoPlay_ = false)
        : clearQueue(clearQueue_)
        , autoPlay(autoPlay_)
    {
    }
};

// settlement 回调与决策共用的载荷快照（候选 04 Q11/Q15）：纯值字段，不含 shared_ptr。
struct SwitchSettlementInfo {
    SwitchSettlement settlement;
    SwitchOrigin origin;
    PlayOverride playOverride;
    SwitchFailureTerminal failureTerminal;

    SwitchSettlementInfo(SwitchSettlement s = SwitchSettlement::Cancelled,
                         SwitchOrigin o = SwitchOrigin::User, PlayOverride p = PlayOverride::None,
                         SwitchFailureTerminal f = SwitchFailureTerminal::NotApplicable)
        : settlement(s)
        , origin(o)
        , playOverride(p)
        , failureTerminal(f)
    {
    }
};

// 一次切歌会话请求（候选 04 Q11）：User 单目标即 1 个元素 uid；空候选且不取袋直接返回未接受。
struct SwitchRequest {
    SwitchOrigin origin;
    std::vector<uint64_t> candidateUids;
    bool randomBag;
    SwitchFailureTerminal failureTerminal;

    SwitchRequest(SwitchOrigin o                    = SwitchOrigin::User,
                  const std::vector<uint64_t> &uids = std::vector<uint64_t>(), bool bag = false,
                  SwitchFailureTerminal f = SwitchFailureTerminal::NotApplicable)
        : origin(o)
        , candidateUids(uids)
        , randomBag(bag)
        , failureTerminal(f)
    {
    }
};

// 切歌会话纯状态机（候选 04 Q1/Q6/Q11/Q15）。
//
// - 纯内存状态迁移：除唯一原子 m_pendingFlag 外不碰任何外部对象、不做 IO、不发回调。
// - 重入安全模型（Q15）：状态先落定再返回决策（清 pending 标志 / 归 Idle / 快照 origin 与
//   override 均在 step 内完成）+ 单调 m_opSeq / m_activeOpId 守卫 5 种回喂事件 +
//   PublishSelection / EmitSettlement 自携带快照，泵执行完外部回调后不回喂直接退出。
class SwitchSession {
public:
    // Event 终稿：恰好 8 种。
    struct Event {
        enum class Kind {
            Request,
            CandidateSkipped,
            BoundedOpenFinished,
            CommitFinished,
            FailureReported,
            CandidateDrawn,
            PlayOverrideEvent,
            Cancel,
        };

        Kind kind;
        SwitchRequest request; // Request
        uint64_t opId; // 5 种回喂事件：CandidateSkipped / BoundedOpenFinished / CommitFinished /
                       // FailureReported / CandidateDrawn
        WaitOutcome outcome; // BoundedOpenFinished
        bool leaseValid; // BoundedOpenFinished（outcome==Completed 时判读）
        bool ok; // CommitFinished
        bool drew; // CandidateDrawn
        uint64_t uid; // CandidateDrawn（drew==true 时有效）
        PlayOverride playOverride; // PlayOverrideEvent
        bool notify; // Cancel

        explicit Event(Kind k = Kind::Cancel)
            : kind(k)
            , request()
            , opId(0)
            , outcome(WaitOutcome::Completed)
            , leaseValid(false)
            , ok(false)
            , drew(false)
            , uid(0)
            , playOverride(PlayOverride::None)
            , notify(true)
        {
        }
    };

    // Decision 终稿：恰好 7 种。
    struct Decision {
        enum class Kind {
            Done,
            ResolveCandidate,
            DrawRandomCandidate,
            CommitTask,
            ReportOpenFailure,
            PublishSelection,
            EmitSettlement,
        };

        Kind kind;
        uint64_t
            opId; // 仅需要回喂的决策分配非零 opId；Done / PublishSelection / EmitSettlement 为 0
        bool accepted; // Done / PublishSelection 终态返回用
        bool pending; // Done 返回用：仅 TimedOut 转 pending 的 Done 为 true（泵据此记一次
                      // switch_open_pending_total）；其余 Done（含 PlayOverrideEvent）恒 false
        SwitchSettlementInfo
            info; // PublishSelection / EmitSettlement 的 settlement 快照；其他决策携带当前 origin
        bool thenEmitSettlement; // 仅 PublishSelection：本会话是否曾 pending（决定是否发 Committed
                                 // settlement）
        bool clearSeatSelection; // EmitSettlement / 同步耗尽 Done：外层是否先
                                 // m_selectMusicProperties.reset()
        bool handled; // PlayOverrideEvent 是否被 pending 会话消费；Done 其他场景忽略
        uint64_t uid; // ResolveCandidate 目标 uid
        bool skipIfFailed; // ResolveCandidate：是否跳过已失败 uid（origin != User）
        bool allowReshuffle; // DrawRandomCandidate：本次取牌是否允许袋空重洗

        explicit Decision(Kind k = Kind::Done)
            : kind(k)
            , opId(0)
            , accepted(false)
            , pending(false)
            , info()
            , thenEmitSettlement(false)
            , clearSeatSelection(false)
            , handled(false)
            , uid(0)
            , skipIfFailed(false)
            , allowReshuffle(false)
        {
        }
    };

    SwitchSession();
    SwitchSession(const SwitchSession &)            = delete;
    SwitchSession &operator=(const SwitchSession &) = delete;

    Decision step(const Event &event);
    bool isPending() const;
    uint64_t generation() const;

    // 唯一提交真值表（候选 04 Q11）：同步与 pending 共用；deviceOpen 门仅在 hadPending 时生效。
    static CommitDirective decideCommit(SwitchOrigin origin, PlayOverride playOverride,
                                        bool hadPending, bool playingNow, bool deviceOpen);
    // 唯一终态真值表（候选 04 Q11 + Q14-3）：Cancelled 一律 None；SeatReplacement 耗尽不被 Pause
    // 豁免。
    static TerminalAction decideTerminal(SwitchSettlement settlement, SwitchOrigin origin,
                                         PlayOverride playOverride,
                                         SwitchFailureTerminal failureTerminal);

private:
    // Opening：有界 open / 取牌 / 候选解析在泵内进行中（对外 isPending()==false，与 ADR 0020
    // 同步窗口一致）； Pending：已超窗返回调用方、等待异步 open 回投（isPending()==true）；
    // Settling：open 结果已接受，正在 commit / 上报失败 / 回喂推进（isPending()==false）。
    enum class Phase {
        Idle,
        Opening,
        Pending,
        Settling,
    };

    void transitionTo(Phase next);
    bool isStaleFeedback(const Event &event) const;
    Decision makeFeedbackDecision(Decision::Kind kind);
    Decision emitResolveCandidate(uint64_t uid);
    Decision emitDrawRandom();
    Decision emitCandidateAtCursor();
    Decision nextCandidateOrExhausted();
    Decision exhaustedFailure();

    Phase m_phase;
    uint64_t m_generation;
    uint64_t m_opSeq;
    uint64_t m_activeOpId;
    bool m_everPending;
    SwitchOrigin m_origin;
    std::vector<uint64_t> m_candidateUids;
    size_t m_cursor;
    bool m_randomBag;
    bool m_randomAllowReshuffle;
    PlayOverride m_playOverride;
    SwitchFailureTerminal m_failureTerminal;
    // 唯一原子成员：只在私有 transitionTo(...) 内与 m_phase 成对改写，isPending() 读它。
    std::atomic<bool> m_pendingFlag;
};

} // namespace sdk
