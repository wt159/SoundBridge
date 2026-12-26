#include "SwitchSession.h"

namespace sdk {

SwitchSession::SwitchSession()
    : m_phase(Phase::Idle)
    , m_generation(0)
    , m_opSeq(0)
    , m_activeOpId(0)
    , m_everPending(false)
    , m_origin(SwitchOrigin::User)
    , m_candidateUids()
    , m_cursor(0)
    , m_randomBag(false)
    , m_randomAllowReshuffle(true)
    , m_playOverride(PlayOverride::None)
    , m_failureTerminal(SwitchFailureTerminal::NotApplicable)
    , m_pendingFlag(false)
{
}

void SwitchSession::transitionTo(Phase next)
{
    // 唯一允许改写 m_pendingFlag 的地方：与 m_phase 成对迁移。
    m_phase = next;
    m_pendingFlag.store(next == Phase::Pending, std::memory_order_release);
}

bool SwitchSession::isPending() const
{
    return m_pendingFlag.load(std::memory_order_acquire);
}

uint64_t SwitchSession::generation() const
{
    return m_generation;
}

bool SwitchSession::isStaleFeedback(const Event &event) const
{
    const bool isFeedback = (event.kind == Event::Kind::CandidateSkipped
                             || event.kind == Event::Kind::BoundedOpenFinished
                             || event.kind == Event::Kind::CommitFinished
                             || event.kind == Event::Kind::FailureReported
                             || event.kind == Event::Kind::CandidateDrawn);
    if (!isFeedback) {
        return false; // Request / PlayOverrideEvent / Cancel 是外部命令，不带 opId 守卫
    }
    if (event.opId != m_activeOpId) {
        return true;
    }
    if (m_phase == Phase::Idle) {
        return true;
    }
    // BoundedOpenFinished 只对在途有界 open（Opening 同步窗口内 / Pending 超窗等待期）有效。
    if (event.kind == Event::Kind::BoundedOpenFinished && m_phase != Phase::Opening
        && m_phase != Phase::Pending) {
        return true;
    }
    return false;
}

SwitchSession::Decision SwitchSession::makeFeedbackDecision(Decision::Kind kind)
{
    Decision d(kind);
    d.opId       = ++m_opSeq;
    m_activeOpId = d.opId;
    d.info       = SwitchSettlementInfo(SwitchSettlement::Committed, m_origin, PlayOverride::None,
                                        m_failureTerminal);
    return d;
}

SwitchSession::Decision SwitchSession::emitResolveCandidate(uint64_t uid)
{
    transitionTo(Phase::Opening);
    Decision d     = makeFeedbackDecision(Decision::Kind::ResolveCandidate);
    d.uid          = uid;
    d.skipIfFailed = (m_origin != SwitchOrigin::User);
    return d;
}

SwitchSession::Decision SwitchSession::emitDrawRandom()
{
    transitionTo(Phase::Opening);
    Decision d       = makeFeedbackDecision(Decision::Kind::DrawRandomCandidate);
    d.allowReshuffle = m_randomAllowReshuffle;
    return d;
}

SwitchSession::Decision SwitchSession::emitCandidateAtCursor()
{
    return emitResolveCandidate(m_candidateUids[m_cursor]);
}

SwitchSession::Decision SwitchSession::nextCandidateOrExhausted()
{
    if (m_randomBag) {
        // Random 不推进数组游标（决策 3）：继续取下一张；m_randomAllowReshuffle 由
        // CandidateDrawn（置 false）与 BoundedOpenFinished 离开 Pending（重置 true）维护 burst
        // 边界。
        return emitDrawRandom();
    }
    ++m_cursor;
    if (m_cursor < m_candidateUids.size()) {
        return emitCandidateAtCursor();
    }
    return exhaustedFailure();
}

SwitchSession::Decision SwitchSession::exhaustedFailure()
{
    const SwitchOrigin origin            = m_origin;
    const bool everPending               = m_everPending;
    const PlayOverride consumedOverride  = everPending ? m_playOverride : PlayOverride::None;
    const SwitchFailureTerminal terminal = m_failureTerminal;

    m_playOverride    = PlayOverride::None;
    m_failureTerminal = SwitchFailureTerminal::NotApplicable;
    m_everPending     = false;
    m_candidateUids.clear();
    m_cursor               = 0;
    m_randomAllowReshuffle = true;
    transitionTo(Phase::Idle);

    Decision d(everPending ? Decision::Kind::EmitSettlement : Decision::Kind::Done);
    d.accepted = false;
    d.pending  = false;
    d.info     = SwitchSettlementInfo(SwitchSettlement::Failed, origin, consumedOverride, terminal);
    d.clearSeatSelection = (origin == SwitchOrigin::SeatReplacement);
    return d;
}

SwitchSession::Decision SwitchSession::step(const Event &event)
{
    // Q15：5 种回喂事件第一行守卫——过期 opId / 非在途阶段不改任何状态，直接返回 Done 终止外层泵。
    if (isStaleFeedback(event)) {
        Decision d(Decision::Kind::Done);
        d.info.origin = m_origin;
        return d;
    }

    switch (event.kind) {
    case Event::Kind::Request: {
        // 外部新切歌意图永不丢弃：仅当旧会话在 pending 时继承 playOverride；被顶替旧 pending
        // 静默作废。
        const bool wasPending        = (m_phase == Phase::Pending);
        const PlayOverride inherited = wasPending ? m_playOverride : PlayOverride::None;
        ++m_generation;
        m_everPending          = false;
        m_origin               = event.request.origin;
        m_failureTerminal      = event.request.failureTerminal;
        m_playOverride         = inherited;
        m_randomBag            = event.request.randomBag;
        m_candidateUids        = event.request.candidateUids;
        m_cursor               = 0;
        m_randomAllowReshuffle = true;
        transitionTo(Phase::Idle);

        if (m_candidateUids.empty() && !m_randomBag) {
            // 空候选非 Random 与「同步候选耗尽」同义：统一走 exhaustedFailure 清全部会话字段
            // （everPending 刚置 false，故返回 Done 且零 settlement）。
            return exhaustedFailure();
        }
        if (m_randomBag) {
            return emitDrawRandom();
        }
        return emitCandidateAtCursor();
    }

    case Event::Kind::CandidateSkipped:
        // 外层已解析并判定跳过（uid 不存在 / skipIfFailed 且已失败 / extractor==nullptr 已上报）：
        // 不触发 reportPlaybackOpenFailure，直接下一候选或耗尽。
        return nextCandidateOrExhausted();

    case Event::Kind::BoundedOpenFinished: {
        const bool fromPending = (m_phase == Phase::Pending);
        if (fromPending) {
            // 离开超窗 pending 回到续做循环 = 新一轮续做 burst（对应旧 settlePendingFailure
            // 调 tryRandomCandidates 的 allowReshuffle 初值 true）。
            m_randomAllowReshuffle = true;
        }
        if (event.outcome == WaitOutcome::TimedOut) {
            m_everPending = true;
            transitionTo(Phase::Pending);
            Decision d(Decision::Kind::Done);
            d.accepted = true;
            d.pending  = true;
            d.info = SwitchSettlementInfo(SwitchSettlement::Committed, m_origin, PlayOverride::None,
                                          m_failureTerminal);
            return d;
        }
        transitionTo(Phase::Settling);
        if (event.outcome == WaitOutcome::Completed && event.leaseValid) {
            return makeFeedbackDecision(Decision::Kind::CommitTask);
        }
        // Completed 但租约无效，或执行器 Stopped：走重开失败上报（ReportOpenFailure 内部含
        // markTrackFailed）。
        return makeFeedbackDecision(Decision::Kind::ReportOpenFailure);
    }

    case Event::Kind::CommitFinished: {
        if (event.ok) {
            const bool everPending              = m_everPending;
            const SwitchOrigin origin           = m_origin;
            const PlayOverride consumedOverride = everPending ? m_playOverride : PlayOverride::None;
            const SwitchFailureTerminal terminal = m_failureTerminal;

            // 状态先落定再出决策：发 PublishSelection 之前 pending 标志已清、会话归 Idle、override
            // 已消费。
            m_playOverride    = PlayOverride::None;
            m_failureTerminal = SwitchFailureTerminal::NotApplicable;
            m_everPending     = false;
            m_candidateUids.clear();
            m_cursor               = 0;
            m_randomAllowReshuffle = true;
            transitionTo(Phase::Idle);

            Decision d(Decision::Kind::PublishSelection);
            d.accepted           = true;
            d.pending            = false;
            d.thenEmitSettlement = everPending;
            d.info = SwitchSettlementInfo(SwitchSettlement::Committed, origin, consumedOverride,
                                          terminal);
            return d;
        }
        // ok=false：open 成功但 installSwitchTask 失败（decoder start 等）——不上报
        // reportPlaybackOpenFailure；外层已按 origin!=User 记账
        // markTrackFailed，这里走下一候选或耗尽。
        return nextCandidateOrExhausted();
    }

    case Event::Kind::FailureReported:
        // 外层已完成 reportPlaybackOpenFailure（内部 markTrackFailed + onPlaybackOpenFailed）。
        return nextCandidateOrExhausted();

    case Event::Kind::CandidateDrawn:
        if (!event.drew) {
            return exhaustedFailure();
        }
        m_randomAllowReshuffle = false;
        return emitResolveCandidate(event.uid);

    case Event::Kind::PlayOverrideEvent: {
        Decision d(Decision::Kind::Done);
        if (m_phase == Phase::Pending) {
            // 只置 handled：不得置 d.pending（泵在 Done && d.pending 记一次
            // switch_open_pending_total，override 覆盖不是转 pending）。
            m_playOverride = event.playOverride;
            d.handled      = true;
        }
        d.info.origin = m_origin;
        return d;
    }

    case Event::Kind::Cancel: {
        if (m_phase != Phase::Pending) {
            // 非 pending 幂等早退：不递增代际、不发 settlement、不改任何会话字段。
            Decision d(Decision::Kind::Done);
            d.info.origin = m_origin;
            return d;
        }
        const SwitchOrigin origin            = m_origin;
        const SwitchFailureTerminal terminal = m_failureTerminal;

        ++m_generation;
        m_playOverride    = PlayOverride::None;
        m_failureTerminal = SwitchFailureTerminal::NotApplicable;
        m_everPending     = false;
        m_candidateUids.clear();
        m_cursor               = 0;
        m_randomAllowReshuffle = true;
        transitionTo(Phase::Idle);

        if (event.notify) {
            Decision d(Decision::Kind::EmitSettlement);
            d.info = SwitchSettlementInfo(SwitchSettlement::Cancelled, origin, PlayOverride::None,
                                          terminal);
            return d;
        }
        Decision d(Decision::Kind::Done);
        d.info = SwitchSettlementInfo(SwitchSettlement::Cancelled, origin, PlayOverride::None,
                                      terminal);
        return d;
    }
    }

    return Decision(Decision::Kind::Done);
}

CommitDirective SwitchSession::decideCommit(SwitchOrigin origin, PlayOverride playOverride,
                                            bool hadPending, bool playingNow, bool deviceOpen)
{
    CommitDirective directive(false, false);

    if (playOverride == PlayOverride::Play) {
        directive.autoPlay = true;
    } else if (playOverride == PlayOverride::Pause) {
        directive.autoPlay = false;
    } else {
        directive.autoPlay = (origin == SwitchOrigin::AutoSkip)
            || (origin == SwitchOrigin::SeatReplacement && playingNow);
    }

    bool clearQueue = false;
    if (origin == SwitchOrigin::User) {
        clearQueue = true;
    } else if (origin == SwitchOrigin::SeatReplacement) {
        clearQueue = hadPending ? true : playingNow;
    }
    if (playOverride == PlayOverride::Play) {
        clearQueue = true;
    }
    directive.clearQueue = hadPending ? (clearQueue && deviceOpen) : clearQueue;
    return directive;
}

TerminalAction SwitchSession::decideTerminal(SwitchSettlement settlement, SwitchOrigin origin,
                                             PlayOverride playOverride,
                                             SwitchFailureTerminal failureTerminal)
{
    if (settlement != SwitchSettlement::Failed) {
        // Cancelled 一律 None（零设备动作）；Committed 由 decideCommit 负责。
        return TerminalAction::None;
    }
    if (origin == SwitchOrigin::SeatReplacement) {
        // Q14-3：补位候选耗尽时列表层 m_selectMusicProperties 已置空，必须清空收口，
        // 不被 override==Pause 豁免（防列表当前空而播放器残留旧指针）。
        return TerminalAction::ClearAndStopPlayback;
    }
    if (origin == SwitchOrigin::User) {
        return TerminalAction::Keep;
    }
    if (playOverride == PlayOverride::Pause) {
        // Q14-3：Pause 只豁免 AutoSkip 恢复终态与 EndOfStream 的 _stop()，严格零状态写入。
        return TerminalAction::Keep;
    }
    if (origin == SwitchOrigin::AutoSkip) {
        return failureTerminal == SwitchFailureTerminal::Stopped ? TerminalAction::RestoreStopped
                                                                 : TerminalAction::RestorePaused;
    }
    // origin == EndOfStream
    return TerminalAction::StopPlayback;
}

} // namespace sdk
