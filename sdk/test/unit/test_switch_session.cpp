// 切歌会话纯状态机接缝判据（候选 04 Q11 / Q13 / Q15）。
// 纯内存：零 IO、零 sleep、零真实线程，直接驱动 SwitchSession::step 并断言 Decision 序列、
// isPending() 与两个静态真值表（decideCommit / decideTerminal）。
// 只 include <SwitchSession.h>（不 include MusicPlayList.h），验证头文件零重依赖自包含。
// 判据 1..13 与共识 Q13 12 组 + Q15 判据 13 一一对应；变异矩阵 M1–M7 锚点见各 TEST_CASE 注释。
#include <SwitchSession.h>
#include <cstdint>
#include <doctest/doctest.h>
#include <vector>

using namespace sdk;

namespace {

SwitchSession::Event makeRequest(SwitchOrigin origin, const std::vector<uint64_t> &uids,
                                 bool randomBag           = false,
                                 SwitchFailureTerminal ft = SwitchFailureTerminal::NotApplicable)
{
    SwitchSession::Event e(SwitchSession::Event::Kind::Request);
    e.request = SwitchRequest(origin, uids, randomBag, ft);
    return e;
}

SwitchSession::Event makeOpenFinished(uint64_t opId, WaitOutcome outcome, bool leaseValid)
{
    SwitchSession::Event e(SwitchSession::Event::Kind::BoundedOpenFinished);
    e.opId       = opId;
    e.outcome    = outcome;
    e.leaseValid = leaseValid;
    return e;
}

SwitchSession::Event makeCommitFinished(uint64_t opId, bool ok)
{
    SwitchSession::Event e(SwitchSession::Event::Kind::CommitFinished);
    e.opId = opId;
    e.ok   = ok;
    return e;
}

SwitchSession::Event makeFeedback(SwitchSession::Event::Kind kind, uint64_t opId)
{
    SwitchSession::Event e(kind);
    e.opId = opId;
    return e;
}

SwitchSession::Event makeCandidateDrawn(uint64_t opId, bool drew, uint64_t uid)
{
    SwitchSession::Event e(SwitchSession::Event::Kind::CandidateDrawn);
    e.opId = opId;
    e.drew = drew;
    e.uid  = uid;
    return e;
}

SwitchSession::Event makeOverride(PlayOverride value)
{
    SwitchSession::Event e(SwitchSession::Event::Kind::PlayOverrideEvent);
    e.playOverride = value;
    return e;
}

SwitchSession::Event makeCancel(bool notify)
{
    SwitchSession::Event e(SwitchSession::Event::Kind::Cancel);
    e.notify = notify;
    return e;
}

const SwitchOrigin kAllOrigins[4] = { SwitchOrigin::User, SwitchOrigin::AutoSkip,
                                      SwitchOrigin::EndOfStream, SwitchOrigin::SeatReplacement };
const PlayOverride kAllOverrides[3]
    = { PlayOverride::None, PlayOverride::Play, PlayOverride::Pause };
const SwitchFailureTerminal kAllTerminals[3]
    = { SwitchFailureTerminal::NotApplicable, SwitchFailureTerminal::Paused,
        SwitchFailureTerminal::Stopped };

} // namespace

TEST_SUITE("SwitchSession")
{
    // 判据 1：同步 50 ms 窗口内 commit —— ResolveCandidate → CommitTask → PublishSelection，
    // 全程零 EmitSettlement，isPending() 恒为 false，thenEmitSettlement == false。
    // 能红变异：step 空候选分支 → 返回裸 Done 不走 exhaustedFailure
    TEST_CASE("01 sync commit publishes without settlement")
    {
        SwitchSession session;
        CHECK(session.isPending() == false);
        CHECK(session.generation() == 0);

        const auto d1 = session.step(makeRequest(SwitchOrigin::User, { 101 }, false));
        REQUIRE(d1.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(d1.uid == 101);
        CHECK(d1.skipIfFailed == false); // User 单目标不跳过失败集
        CHECK(d1.opId != 0);
        CHECK(session.isPending() == false);

        const auto d2 = session.step(makeOpenFinished(d1.opId, WaitOutcome::Completed, true));
        REQUIRE(d2.kind == SwitchSession::Decision::Kind::CommitTask);
        CHECK(d2.opId != d1.opId);
        CHECK(d2.info.origin == SwitchOrigin::User);
        CHECK(session.isPending() == false);

        const auto d3 = session.step(makeCommitFinished(d2.opId, true));
        REQUIRE(d3.kind == SwitchSession::Decision::Kind::PublishSelection);
        CHECK(d3.info.settlement == SwitchSettlement::Committed);
        CHECK(d3.info.origin == SwitchOrigin::User);
        CHECK(d3.info.playOverride == PlayOverride::None);
        CHECK(d3.thenEmitSettlement == false);
        CHECK(d3.accepted == true);
        CHECK(d3.pending == false);
        // Q15 状态先落定：PublishSelection 返回时 pending 标志已是 false（M1 同步锚点）。
        CHECK(session.isPending() == false);
        // 全程 Decision::Kind 只出现 ResolveCandidate / CommitTask / PublishSelection，零
        // EmitSettlement。 泵语义：PublishSelection 后不回喂，会话保持非 pending。
        CHECK(session.isPending() == false);

        // 空候选且非 Random：直接 Done{accepted=false}，不建立 pending，不进 ResolveCandidate。
        SwitchSession emptySession;
        const auto de = emptySession.step(makeRequest(SwitchOrigin::User, {}, false));
        REQUIRE(de.kind == SwitchSession::Decision::Kind::Done);
        CHECK(de.accepted == false);
        CHECK(de.pending == false);
        CHECK(de.clearSeatSelection == false); // User 不清当前选中项
        CHECK(emptySession.isPending() == false);

        SwitchSession emptySeat;
        const auto des = emptySeat.step(makeRequest(SwitchOrigin::SeatReplacement, {}, false));
        REQUIRE(des.kind == SwitchSession::Decision::Kind::Done);
        CHECK(des.accepted == false);
        CHECK(des.clearSeatSelection == true); // 与 SeatReplacement 耗尽同口径
        CHECK(des.info.settlement == SwitchSettlement::Failed);
        CHECK(emptySeat.isPending() == false);
    }

    // 判据 2：超窗转 pending 后 commit —— ArmPending(Done{pending=true}) → 异步 BoundedOpenFinished
    // → CommitTask → PublishSelection(thenEmitSettlement=true)，在 PublishSelection 返回时即断言
    // isPending()==false（钉死发布序不变量；M1 判据）。
    // 能红变异：pending 失败续做 d.thenEmitSettlement = everPending → false
    TEST_CASE("02 pending commit clears isPending before PublishSelection")
    {
        SwitchSession session;
        const auto r = session.step(
            makeRequest(SwitchOrigin::AutoSkip, { 201 }, false, SwitchFailureTerminal::Paused));
        REQUIRE(r.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(r.skipIfFailed == true);

        const auto timedOut = session.step(makeOpenFinished(r.opId, WaitOutcome::TimedOut, false));
        REQUIRE(timedOut.kind == SwitchSession::Decision::Kind::Done);
        CHECK(timedOut.accepted == true);
        CHECK(timedOut.pending == true);
        CHECK(session.isPending() == true);
        CHECK(session.generation() == 1);

        // 超窗后异步回投 Completed：离开 Pending 进入 Settling，isPending() 归 false。
        const auto commitTask
            = session.step(makeOpenFinished(r.opId, WaitOutcome::Completed, true));
        REQUIRE(commitTask.kind == SwitchSession::Decision::Kind::CommitTask);
        CHECK(session.isPending() == false);

        const auto pub = session.step(makeCommitFinished(commitTask.opId, true));
        REQUIRE(pub.kind == SwitchSession::Decision::Kind::PublishSelection);
        // 发布序不变量（M1 精确锚点）：泵发 TC 前 isPending() 已必为 false。
        CHECK(session.isPending() == false);
        // Q15 终稿：PublishSelection 自带 thenEmitSettlement + info —— 泵在 TC 后紧接着发这
        // 一次 Committed settlement 且不回喂；因此 thenEmitSettlement==true
        // 即本次会话唯一终态回调。
        CHECK(pub.thenEmitSettlement == true);
        CHECK(pub.info.settlement == SwitchSettlement::Committed);
        CHECK(pub.info.origin == SwitchOrigin::AutoSkip); // origin 原样带回
        CHECK(pub.info.failureTerminal == SwitchFailureTerminal::Paused);
        CHECK(pub.accepted == true);
        CHECK(pub.pending == false);
        CHECK(session.generation() == 1);
    }

    // 判据 3：迟到/重复回投去重 —— 同步重复消费、Cancel 后迟到回投（Idle 守卫）、旧 opId 在
    // 新尝试 Opening / Pending 进行中到达（opId 守卫）全部返回 Done 且不改任何状态（M3、M7 判据）。
    // 能红变异：isStaleFeedback 的 !isFeedback → 额外放行 BoundedOpenFinished
    TEST_CASE("03 late and duplicate feedback is ignored")
    {
        // A. 同步 BoundedOpenFinished 已消费后重复喂同 opId + 旧 CommitFinished 干扰：
        //    当前在途 CommitTask 的 op2 必须完好无损。
        {
            SwitchSession session;
            const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, { 101, 102 }, false));
            REQUIRE(r.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            const uint64_t op1 = r.opId;
            const auto ct      = session.step(makeOpenFinished(op1, WaitOutcome::Completed, true));
            REQUIRE(ct.kind == SwitchSession::Decision::Kind::CommitTask);
            const uint64_t op2 = ct.opId;

            const auto dup1 = session.step(makeOpenFinished(op1, WaitOutcome::Completed, true));
            CHECK(dup1.kind == SwitchSession::Decision::Kind::Done);
            CHECK(dup1.pending == false);
            const auto dup2 = session.step(makeCommitFinished(op1, true)); // 旧 opId 非 Idle 期
            CHECK(dup2.kind == SwitchSession::Decision::Kind::Done);
            const auto dup3 = session.step(makeCommitFinished(op1, false));
            CHECK(dup3.kind == SwitchSession::Decision::Kind::Done);
            CHECK(session.isPending() == false);

            const auto pub = session.step(makeCommitFinished(op2, true));
            REQUIRE(pub.kind == SwitchSession::Decision::Kind::PublishSelection);
            CHECK(pub.info.origin == SwitchOrigin::AutoSkip);
            CHECK(pub.thenEmitSettlement == false);
            CHECK(session.isPending() == false);
        }

        // B. Cancel 后迟到回投：m_activeOpId 仍等于被取消的 op1，靠 m_phase == Idle 挡住。
        {
            SwitchSession session;
            const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, { 101, 102 }, false));
            const uint64_t op1 = r.opId;
            REQUIRE(session.step(makeOpenFinished(op1, WaitOutcome::TimedOut, false)).pending);
            CHECK(session.isPending() == true);
            const auto cancelled = session.step(makeCancel(true));
            REQUIRE(cancelled.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(cancelled.info.settlement == SwitchSettlement::Cancelled);
            CHECK(session.isPending() == false);
            const uint64_t genAfterCancel = session.generation();

            const auto late1 = session.step(makeOpenFinished(op1, WaitOutcome::Completed, true));
            CHECK(late1.kind == SwitchSession::Decision::Kind::Done);
            CHECK(session.isPending()
                  == false); // M3：BoundedOpenFinished 去掉守卫会在此复活 Pending！
            CHECK(session.step(makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, op1)).kind
                  == SwitchSession::Decision::Kind::Done);
            CHECK(session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, op1)).kind
                  == SwitchSession::Decision::Kind::Done);
            CHECK(session.step(makeCommitFinished(op1, true)).kind
                  == SwitchSession::Decision::Kind::Done);
            CHECK(session.isPending() == false);
            CHECK(session.generation() == genAfterCancel);
        }

        // C. 旧 opId 在新会话 Opening 进行中到达（5 种回喂事件全覆盖）→ 全部 Done 且不改状态；
        //    随后用新会话当前正确 opId 推进游标仍精确落到新会话第 2 个候选（M7 判据）。
        {
            SwitchSession session;
            const auto oldR
                = session.step(makeRequest(SwitchOrigin::AutoSkip, { 11, 12, 13 }, false));
            const uint64_t oldOp = oldR.opId;
            session.step(makeOpenFinished(oldOp, WaitOutcome::TimedOut, false));
            CHECK(session.isPending() == true);

            // 新意图顶替：进入新会话 Opening，分配新 opId。
            const auto newR = session.step(makeRequest(SwitchOrigin::User, { 21, 22 }, false));
            REQUIRE(newR.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            CHECK(newR.uid == 21);
            CHECK(newR.opId != oldOp);
            CHECK(session.isPending() == false);

            const SwitchSession::Event staleEvents[] = {
                makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, oldOp),
                makeFeedback(SwitchSession::Event::Kind::FailureReported, oldOp),
                makeCommitFinished(oldOp, true),
                makeCommitFinished(oldOp, false),
                makeCandidateDrawn(oldOp, true, 999),
            };
            for (size_t i = 0; i < sizeof(staleEvents) / sizeof(staleEvents[0]); ++i) {
                CAPTURE(i);
                const auto d = session.step(staleEvents[i]);
                CHECK(d.kind == SwitchSession::Decision::Kind::Done);
                CHECK(d.pending == false);
                CHECK(session.isPending() == false);
            }
            // 旧 BoundedOpenFinished{TimedOut} 在新会话 Opening 到达：守卫同样拒绝且不置 pending。
            const auto staleTimeout
                = session.step(makeOpenFinished(oldOp, WaitOutcome::TimedOut, false));
            CHECK(staleTimeout.kind == SwitchSession::Decision::Kind::Done);
            CHECK(staleTimeout.pending == false);
            CHECK(session.isPending() == false);

            // 新会话游标未被上述旧事件推进：跳过 21 后精确落到 22。
            const auto next = session.step(
                makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, newR.opId));
            REQUIRE(next.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            CHECK(next.uid == 22);
        }

        // D. 旧 opId 的 BoundedOpenFinished 在新会话已处 Pending 时到达：phase 守卫（允许 Pending）
        //    放行，必须只靠 opId 守卫拒绝（M7 的 opId 移除在此必红）。
        {
            SwitchSession session;
            const auto a = session.step(makeRequest(SwitchOrigin::User, { 31 }, false));
            session.step(makeOpenFinished(a.opId, WaitOutcome::TimedOut, false));
            const auto b = session.step(makeRequest(SwitchOrigin::User, { 41 }, false));
            session.step(makeOpenFinished(b.opId, WaitOutcome::TimedOut, false));
            CHECK(session.isPending() == true);

            const auto stale = session.step(makeOpenFinished(a.opId, WaitOutcome::Completed, true));
            CHECK(stale.kind == SwitchSession::Decision::Kind::Done);
            CHECK(session.isPending() == true); // 新会话仍在 pending，未被旧回投带离

            const auto valid = session.step(makeOpenFinished(b.opId, WaitOutcome::Completed, true));
            REQUIRE(valid.kind == SwitchSession::Decision::Kind::CommitTask);
        }
    }

    // 判据 4：pending 失败续做再 pending —— 中间候选零 settlement；ReportOpenFailure →
    // FailureReported → 下一候选 TimedOut 再回 Done(pending=true) → 最终命中恰一次 Committed。
    // 能红变异：transitionTo 的 m_pendingFlag 判等 → 宽化含 Settling
    TEST_CASE("04 pending failure resumes and can go pending again")
    {
        SwitchSession session;
        const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, { 301, 302, 303 }, false));
        REQUIRE(r.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(r.uid == 301);

        const auto t1 = session.step(makeOpenFinished(r.opId, WaitOutcome::TimedOut, false));
        REQUIRE(t1.kind == SwitchSession::Decision::Kind::Done);
        CHECK(t1.pending == true);
        CHECK(session.isPending() == true);

        // 异步 open 失败：离开 pending 相，ReportOpenFailure 不产生 settlement。
        const auto rep1 = session.step(makeOpenFinished(r.opId, WaitOutcome::Completed, false));
        REQUIRE(rep1.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
        CHECK(rep1.info.origin == SwitchOrigin::AutoSkip);
        CHECK(session.isPending() == false);

        const auto next1
            = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep1.opId));
        REQUIRE(next1.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(next1.uid == 302); // 中间候选零 settlement（返回的是继续解析而非 EmitSettlement）

        // 第二候选再次超窗转 pending（本次会话第二次进 pending）。
        const auto t2 = session.step(makeOpenFinished(next1.opId, WaitOutcome::TimedOut, false));
        REQUIRE(t2.kind == SwitchSession::Decision::Kind::Done);
        CHECK(t2.pending == true);
        CHECK(session.isPending() == true);

        const auto ct = session.step(makeOpenFinished(next1.opId, WaitOutcome::Completed, true));
        REQUIRE(ct.kind == SwitchSession::Decision::Kind::CommitTask);
        const auto pub = session.step(makeCommitFinished(ct.opId, true));
        REQUIRE(pub.kind == SwitchSession::Decision::Kind::PublishSelection);
        CHECK(pub.thenEmitSettlement == true);
        CHECK(pub.info.settlement == SwitchSettlement::Committed);
        CHECK(pub.info.origin == SwitchOrigin::AutoSkip);
        CHECK(session.isPending() == false);
    }

    // 判据 5：续做同步 commit —— pending 失败后 ReportOpenFailure → 下一候选在窗口内同步完成
    // → PublishSelection 仍带 thenEmitSettlement=true 与 Committed（M2 判据）；补
    // CommitFinished{ok=false}。
    // 能红变异：pending 续做提交 d.thenEmitSettlement = everPending → false
    TEST_CASE("05 pending failure then sync commit still settles once")
    {
        SwitchSession session;
        const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, { 401, 402 }, false));
        session.step(makeOpenFinished(r.opId, WaitOutcome::TimedOut, false));
        CHECK(session.isPending() == true);

        const auto rep = session.step(makeOpenFinished(r.opId, WaitOutcome::Completed, false));
        REQUIRE(rep.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
        const auto next
            = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep.opId));
        REQUIRE(next.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(next.uid == 402);

        // 续做候选同步 open 成功（Opening 窗口内 Completed）：
        const auto ct = session.step(makeOpenFinished(next.opId, WaitOutcome::Completed, true));
        REQUIRE(ct.kind == SwitchSession::Decision::Kind::CommitTask);
        const auto pub = session.step(makeCommitFinished(ct.opId, true));
        REQUIRE(pub.kind == SwitchSession::Decision::Kind::PublishSelection);
        // M2 精确锚点：本轮曾 pending，续做同步 commit 也必须发恰一次 Committed settlement。
        CHECK(pub.thenEmitSettlement == true);
        CHECK(pub.info.settlement == SwitchSettlement::Committed);
        CHECK(pub.info.origin == SwitchOrigin::AutoSkip); // info.origin 不变
        CHECK(session.isPending() == false);

        // CommitFinished{ok=false} 分支（installSwitchTask 失败）：不上报 ReportOpenFailure，
        // 直接走下一候选 / 耗尽；曾 pending 的会话耗尽时发一次 Failed（SeatReplacement clear
        // 标志另测）。
        {
            SwitchSession s2;
            const auto r2 = s2.step(makeRequest(SwitchOrigin::User, { 501, 502 }, false));
            s2.step(makeOpenFinished(r2.opId, WaitOutcome::TimedOut, false));
            const auto ct1 = s2.step(makeOpenFinished(r2.opId, WaitOutcome::Completed, true));
            REQUIRE(ct1.kind == SwitchSession::Decision::Kind::CommitTask);
            const auto next2 = s2.step(makeCommitFinished(ct1.opId, false)); // install 失败
            REQUIRE(next2.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            CHECK(next2.uid == 502); // 跳过 ReportOpenFailure 直接下一候选
            const auto ct2 = s2.step(makeOpenFinished(next2.opId, WaitOutcome::Completed, true));
            const auto end = s2.step(makeCommitFinished(ct2.opId, false));
            REQUIRE(end.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(end.info.settlement == SwitchSettlement::Failed);
            CHECK(end.info.origin == SwitchOrigin::User);
            CHECK(s2.isPending() == false);
        }
    }

    // 判据 6：候选耗尽只一次失败终态 —— 中间 N 个候选失败零 settlement，最后候选失败恰一次
    // EmitSettlement(Failed)；SeatReplacement clearSeatSelection==true、其他 origin 为 false；
    // 从未 pending 的同步耗尽返回 Done{accepted=false} 零 settlement 且带 clearSeatSelection。
    // 能红变异：transitionTo 的 m_pendingFlag 判等 → 宽化含 Settling
    TEST_CASE("06 exhaustion emits Failed at most once and honors clearSeatSelection")
    {
        const SwitchOrigin origins[3]
            = { SwitchOrigin::AutoSkip, SwitchOrigin::EndOfStream, SwitchOrigin::SeatReplacement };
        for (size_t k = 0; k < 3; ++k) {
            CAPTURE(k);
            SwitchSession session;
            const SwitchOrigin origin = origins[k];
            const auto r              = session.step(makeRequest(origin, { 601, 602, 603 }, false));
            CHECK(r.skipIfFailed == true);

            // 第 1 候选：窗口内同步失败 → 下一候选（零 settlement）。
            const auto rep1 = session.step(makeOpenFinished(r.opId, WaitOutcome::Completed, false));
            REQUIRE(rep1.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
            const auto n1 = session.step(
                makeFeedback(SwitchSession::Event::Kind::FailureReported, rep1.opId));
            REQUIRE(n1.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            CHECK(n1.uid == 602);

            // 第 2 候选：转 pending（登记 PlayOverride 便于验证 Failed 快照），随后异步失败。
            session.step(makeOpenFinished(n1.opId, WaitOutcome::TimedOut, false));
            const auto ov = session.step(makeOverride(PlayOverride::Pause));
            CHECK(ov.handled == true);
            const auto rep2
                = session.step(makeOpenFinished(n1.opId, WaitOutcome::Completed, false));
            REQUIRE(rep2.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
            const auto n2 = session.step(
                makeFeedback(SwitchSession::Event::Kind::FailureReported, rep2.opId));
            REQUIRE(n2.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            CHECK(n2.uid == 603); // 候选未耗尽前绝不提前发 Failed settlement

            // 第 3 候选失败 → 候选耗尽：恰一次 EmitSettlement(Failed)。
            const auto rep3
                = session.step(makeOpenFinished(n2.opId, WaitOutcome::Completed, false));
            REQUIRE(rep3.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
            const auto fin = session.step(
                makeFeedback(SwitchSession::Event::Kind::FailureReported, rep3.opId));
            REQUIRE(fin.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(fin.info.settlement == SwitchSettlement::Failed);
            CHECK(fin.info.origin == origin);
            CHECK(fin.info.playOverride == PlayOverride::Pause);
            CHECK(fin.clearSeatSelection == (origin == SwitchOrigin::SeatReplacement));
            CHECK(session.isPending() == false);

            // 已归 Idle：旧 opId 迟到回喂不得再触发第二次 EmitSettlement。
            const auto again = session.step(
                makeFeedback(SwitchSession::Event::Kind::FailureReported, rep3.opId));
            CHECK(again.kind == SwitchSession::Decision::Kind::Done);
        }

        // 从未建立 pending 的同步耗尽：返回 Done{accepted=false} 而非 EmitSettlement。
        for (size_t k = 0; k < 3; ++k) {
            CAPTURE(k);
            SwitchSession session;
            const SwitchOrigin origin = origins[k];
            auto cur                  = session.step(makeRequest(origin, { 701, 702 }, false));
            for (int i = 0; i < 2; ++i) {
                CAPTURE(i);
                const auto rep
                    = session.step(makeOpenFinished(cur.opId, WaitOutcome::Completed, false));
                REQUIRE(rep.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
                cur = session.step(
                    makeFeedback(SwitchSession::Event::Kind::FailureReported, rep.opId));
            }
            REQUIRE(cur.kind == SwitchSession::Decision::Kind::Done);
            CHECK(cur.accepted == false);
            CHECK(cur.pending == false);
            CHECK(cur.clearSeatSelection == (origin == SwitchOrigin::SeatReplacement));
            CHECK(session.isPending() == false);
        }
    }

    // 判据 7：playOverride 三态 —— 仅 Pending 相消费且后到覆盖先到；非 Pending 返回 handled=false
    // 不写状态；decideCommit 全 96 组合真值表断言（M5 判据之一）。
    // 能红变异：PlayOverrideEvent 分支末尾 → 补写 d.pending = true
    TEST_CASE("07 playOverride three states and decideCommit full table")
    {
        SwitchSession session;
        // Idle 非 pending：不消费。
        CHECK(session.step(makeOverride(PlayOverride::Play)).handled == false);

        const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, { 801 }, false));
        // Opening（50 ms 同步窗口内）不是 Pending：也不消费（与播放器仅 switchPending
        // 时登记一致）。
        CHECK(session.step(makeOverride(PlayOverride::Play)).handled == false);
        CHECK(session.isPending() == false);

        session.step(makeOpenFinished(r.opId, WaitOutcome::TimedOut, false));
        CHECK(session.isPending() == true);
        // Pending 期连续两次覆盖：Play 后 Pause → Pause 胜。
        // 指标回归守卫：PlayOverrideEvent 返回 Done{pending=false, accepted=false}，仅
        // handled=true—— 若误置 pending=true，泵在 Done && d.pending 会把每次 pending 期 play/pause
        // 多记成一次 switch_open_pending_total（超窗指标虚增）。
        const auto ov1 = session.step(makeOverride(PlayOverride::Play));
        CHECK(ov1.handled == true);
        CHECK(ov1.kind == SwitchSession::Decision::Kind::Done);
        CHECK(ov1.pending == false);
        CHECK(ov1.accepted == false);
        const auto ov2 = session.step(makeOverride(PlayOverride::Pause));
        CHECK(ov2.handled == true);
        CHECK(ov2.kind == SwitchSession::Decision::Kind::Done);
        CHECK(ov2.pending == false);
        CHECK(ov2.accepted == false);
        CHECK(session.isPending() == true); // PlayOverrideEvent 本身不改 pending 状态

        // PlayOverrideEvent 不改 m_activeOpId：异步 open 完成仍用原 open opId 回投。
        const auto ct = session.step(makeOpenFinished(r.opId, WaitOutcome::Completed, true));
        REQUIRE(ct.kind == SwitchSession::Decision::Kind::CommitTask);
        // Settling 相（已非 pending）：不再接受新 override，且已锁定的快照不被污染。
        CHECK(session.step(makeOverride(PlayOverride::Play)).handled == false);
        const auto pub = session.step(makeCommitFinished(ct.opId, true));
        REQUIRE(pub.kind == SwitchSession::Decision::Kind::PublishSelection);
        CHECK(pub.info.playOverride == PlayOverride::Pause); // 后到 Pause 覆盖先到 Play

        // decideCommit 96 组合全量独立真值表（M5：删 Pause 分支 → AutoSkip/SeatReplacement+Pause
        // 红）。
        for (int o = 0; o < 4; ++o) {
            for (int p = 0; p < 3; ++p) {
                for (int hp = 0; hp < 2; ++hp) {
                    for (int pl = 0; pl < 2; ++pl) {
                        for (int dopen = 0; dopen < 2; ++dopen) {
                            const SwitchOrigin origin  = kAllOrigins[o];
                            const PlayOverride ovValue = kAllOverrides[p];
                            const bool hadPending      = (hp != 0);
                            const bool playingNow      = (pl != 0);
                            const bool deviceOpen      = (dopen != 0);
                            CAPTURE(o);
                            CAPTURE(p);
                            CAPTURE(hp);
                            CAPTURE(pl);
                            CAPTURE(dopen);

                            bool expectedAutoPlay = false;
                            if (ovValue == PlayOverride::Play) {
                                expectedAutoPlay = true;
                            } else if (ovValue == PlayOverride::Pause) {
                                expectedAutoPlay = false;
                            } else {
                                expectedAutoPlay = (origin == SwitchOrigin::AutoSkip)
                                    || (origin == SwitchOrigin::SeatReplacement && playingNow);
                            }

                            bool baseClear = false;
                            if (origin == SwitchOrigin::User) {
                                baseClear = true;
                            } else if (origin == SwitchOrigin::SeatReplacement) {
                                baseClear = hadPending ? true : playingNow;
                            }
                            if (ovValue == PlayOverride::Play) {
                                baseClear = true;
                            }
                            const bool expectedClear
                                = hadPending ? (baseClear && deviceOpen) : baseClear;

                            const CommitDirective got = SwitchSession::decideCommit(
                                origin, ovValue, hadPending, playingNow, deviceOpen);
                            CHECK(got.autoPlay == expectedAutoPlay);
                            CHECK(got.clearQueue == expectedClear);
                        }
                    }
                }
            }
        }
    }

    // 判据 8：playOverride 跨顶替继承与清零 —— pending 期的 Play/Pause 在新 Request 顶替后保留到
    // 新会话的 Committed / Failed 终态快照；终态与 Cancel 后清零；被顶替旧 pending 不发
    // Cancelled（M4 判据）。
    // 能红变异：Request 的 inherited 三元两臂 → 对调 None 与 m_playOverride
    TEST_CASE("08 playOverride inherits on supersede and clears on terminal or cancel")
    {
        // A. Pause 跨顶替保留到新 pending commit → info.playOverride==Pause；消费后下轮不残留。
        {
            SwitchSession session;
            const auto a = session.step(makeRequest(SwitchOrigin::User, { 901 }, false));
            session.step(makeOpenFinished(a.opId, WaitOutcome::TimedOut, false));
            CHECK(session.step(makeOverride(PlayOverride::Pause)).handled == true);
            const uint64_t gen1 = session.generation();

            const auto b = session.step(makeRequest(SwitchOrigin::User, { 902 }, false));
            // 被顶替旧 pending 静默作废：返回新会话 ResolveCandidate 而非
            // EmitSettlement(Cancelled)。
            REQUIRE(b.kind == SwitchSession::Decision::Kind::ResolveCandidate);
            CHECK(b.uid == 902);
            CHECK(session.generation() == gen1 + 1);
            CHECK(session.isPending() == false);

            // 新会话再进 pending 后同步完成：终态快照携带继承的 Pause。
            session.step(makeOpenFinished(b.opId, WaitOutcome::TimedOut, false));
            const auto ct  = session.step(makeOpenFinished(b.opId, WaitOutcome::Completed, true));
            const auto pub = session.step(makeCommitFinished(ct.opId, true));
            REQUIRE(pub.kind == SwitchSession::Decision::Kind::PublishSelection);
            CHECK(pub.thenEmitSettlement == true);
            CHECK(pub.info.playOverride == PlayOverride::Pause); // M4 精确锚点

            // 上一轮 Commit 已消费 override：新会话不再按 override 时 info.playOverride 为 None。
            const auto c = session.step(makeRequest(SwitchOrigin::User, { 903 }, false));
            session.step(makeOpenFinished(c.opId, WaitOutcome::TimedOut, false));
            const auto rep = session.step(makeOpenFinished(c.opId, WaitOutcome::Completed, false));
            const auto fin
                = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep.opId));
            REQUIRE(fin.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(fin.info.settlement == SwitchSettlement::Failed);
            CHECK(fin.info.playOverride == PlayOverride::None);
        }

        // B. Play 跨顶替保留到新会话的 Failed 终态快照（证明继承活到失败终态而非只活 Commit）。
        {
            SwitchSession session;
            const auto a = session.step(makeRequest(SwitchOrigin::User, { 911 }, false));
            session.step(makeOpenFinished(a.opId, WaitOutcome::TimedOut, false));
            CHECK(session.step(makeOverride(PlayOverride::Play)).handled == true);

            const auto b = session.step(makeRequest(SwitchOrigin::AutoSkip, { 912 }, false));
            REQUIRE(b.kind == SwitchSession::Decision::Kind::ResolveCandidate); // 零 Cancelled
            session.step(makeOpenFinished(b.opId, WaitOutcome::TimedOut, false));
            const auto rep = session.step(makeOpenFinished(b.opId, WaitOutcome::Completed, false));
            const auto fin
                = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep.opId));
            REQUIRE(fin.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(fin.info.settlement == SwitchSettlement::Failed);
            CHECK(fin.info.origin == SwitchOrigin::AutoSkip);
            CHECK(fin.info.playOverride == PlayOverride::Play); // M4 锚点
        }

        // C. Cancel 后 override 清零：Cancel 结算后开启新会话且未按 override，Failed 快照为 None。
        {
            SwitchSession session;
            const auto a = session.step(makeRequest(SwitchOrigin::User, { 921 }, false));
            session.step(makeOpenFinished(a.opId, WaitOutcome::TimedOut, false));
            CHECK(session.step(makeOverride(PlayOverride::Pause)).handled == true);
            const auto cancelled = session.step(makeCancel(true));
            REQUIRE(cancelled.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(cancelled.info.settlement == SwitchSettlement::Cancelled);

            const auto b = session.step(makeRequest(SwitchOrigin::AutoSkip, { 922 }, false));
            session.step(makeOpenFinished(b.opId, WaitOutcome::TimedOut, false));
            const auto rep = session.step(makeOpenFinished(b.opId, WaitOutcome::Completed, false));
            const auto fin
                = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep.opId));
            REQUIRE(fin.kind == SwitchSession::Decision::Kind::EmitSettlement);
            CHECK(fin.info.playOverride == PlayOverride::None);
        }
    }

    // 判据 9：uid 游标抗下标漂移 —— 候选 [u1,u2,u3] 在 u1 pending 失败后推进到 u2；外层模拟
    // u2 已被 compaction 删除回 CandidateSkipped → 直接 ResolveCandidate u3，绝不回退 u1 或错位。
    // 能红变异：nextCandidateOrExhausted 的 ++m_cursor → m_cursor += 0
    TEST_CASE("09 uid cursor skips removed candidates without backtracking")
    {
        SwitchSession session;
        const uint64_t u1 = 11;
        const uint64_t u2 = 22;
        const uint64_t u3 = 33;
        const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, { u1, u2, u3 }, false));
        REQUIRE(r.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(r.uid == u1);
        std::vector<uint64_t> resolvedOrder;
        resolvedOrder.push_back(r.uid);

        // u1 先转 pending（建立 m_everPending）再异步 open 失败 → 游标推进到 u2。
        session.step(makeOpenFinished(r.opId, WaitOutcome::TimedOut, false));
        const auto rep1 = session.step(makeOpenFinished(r.opId, WaitOutcome::Completed, false));
        const auto n1
            = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep1.opId));
        REQUIRE(n1.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(n1.uid == u2);
        resolvedOrder.push_back(n1.uid);

        // 等待期 compaction：u2 已被删除 → 外层按 uid 解析失败后回 CandidateSkipped → 直接 u3。
        const auto n2
            = session.step(makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, n1.opId));
        REQUIRE(n2.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(n2.uid == u3);
        resolvedOrder.push_back(n2.uid);

        // 游标绝不回退：u3 也被删（CandidateSkipped）→ 耗尽 Failed，而不是回到 u1 或错位。
        const auto end
            = session.step(makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, n2.opId));
        REQUIRE(end.kind == SwitchSession::Decision::Kind::EmitSettlement);
        CHECK(end.info.settlement == SwitchSettlement::Failed);
        CHECK(end.info.origin == SwitchOrigin::AutoSkip);

        REQUIRE(resolvedOrder.size() == 3);
        CHECK(resolvedOrder[0] == 11);
        CHECK(resolvedOrder[1] == 22);
        CHECK(resolvedOrder[2] == 33);
    }

    // 判据 10：Random 取牌与 allowReshuffle 纪律 —— 同 burst 取到一张后即 false（候选跳过 / 同步
    // open 失败续取均不重洗）；跨 pending 回投新一轮续做 burst 重置回 true；drew=false 走耗尽（M6
    // 判据）。
    // 能红变异：取牌后 m_randomAllowReshuffle = false → true
    TEST_CASE("10 random draw and allowReshuffle burst discipline")
    {
        SwitchSession session;
        const auto r = session.step(makeRequest(SwitchOrigin::AutoSkip, {}, true));
        REQUIRE(r.kind == SwitchSession::Decision::Kind::DrawRandomCandidate);
        CHECK(r.allowReshuffle == true); // 首轮 burst 允许重洗

        const auto d1 = session.step(makeCandidateDrawn(r.opId, true, 1001));
        REQUIRE(d1.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(d1.uid == 1001);
        CHECK(d1.skipIfFailed == true);

        // 同 burst 候选被外层跳过（CandidateSkipped）→ 再取牌 allowReshuffle=false。
        const auto d2
            = session.step(makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, d1.opId));
        REQUIRE(d2.kind == SwitchSession::Decision::Kind::DrawRandomCandidate);
        CHECK(d2.allowReshuffle == false); // M6 锚点 1

        // 同 burst 抽中后同步 open 失败（从未进 Pending）→ ReportOpenFailure → FailureReported
        // → 再取牌仍 allowReshuffle=false（对齐旧 tryRandomCandidates 内层 while 续取）。
        const auto d3 = session.step(makeCandidateDrawn(d2.opId, true, 1002));
        REQUIRE(d3.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        const auto rep = session.step(makeOpenFinished(d3.opId, WaitOutcome::Completed, false));
        REQUIRE(rep.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
        const auto d4
            = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep.opId));
        REQUIRE(d4.kind == SwitchSession::Decision::Kind::DrawRandomCandidate);
        CHECK(d4.allowReshuffle == false); // M6 锚点 2

        // 跨 pending：本轮抽到 1003 后超窗转 pending → 异步失败 → 续做开启新一轮 burst，
        // allowReshuffle 重置回 true（对齐旧 settlePendingFailure → tryRandomCandidates 初值）。
        const auto d5 = session.step(makeCandidateDrawn(d4.opId, true, 1003));
        REQUIRE(d5.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(d5.uid == 1003);
        const auto to = session.step(makeOpenFinished(d5.opId, WaitOutcome::TimedOut, false));
        REQUIRE(to.kind == SwitchSession::Decision::Kind::Done);
        CHECK(session.isPending() == true);
        const auto rep2 = session.step(makeOpenFinished(d5.opId, WaitOutcome::Completed, false));
        REQUIRE(rep2.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
        const auto d6
            = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, rep2.opId));
        REQUIRE(d6.kind == SwitchSession::Decision::Kind::DrawRandomCandidate);
        CHECK(d6.allowReshuffle == true); // 新一轮 burst 重置

        // drew=false：曾 pending → EmitSettlement(Failed)；从未 pending → Done{accepted=false}。
        const auto bagEmpty = session.step(makeCandidateDrawn(d6.opId, false, 0));
        REQUIRE(bagEmpty.kind == SwitchSession::Decision::Kind::EmitSettlement);
        CHECK(bagEmpty.info.settlement == SwitchSettlement::Failed);
        CHECK(bagEmpty.clearSeatSelection == false);
        CHECK(session.isPending() == false);

        SwitchSession syncBag;
        const auto sr = syncBag.step(makeRequest(SwitchOrigin::EndOfStream, {}, true));
        REQUIRE(sr.kind == SwitchSession::Decision::Kind::DrawRandomCandidate);
        const auto sEmpty = syncBag.step(makeCandidateDrawn(sr.opId, false, 0));
        REQUIRE(sEmpty.kind == SwitchSession::Decision::Kind::Done);
        CHECK(sEmpty.accepted == false);
        CHECK(sEmpty.pending == false);
        CHECK(syncBag.isPending() == false);
    }

    // 判据 11：Cancel 语义 —— pending 中 notify=true 发一次 EmitSettlement(Cancelled) 并增代际、清
    // pending；再次与非 pending Cancel 幂等不增代际零 settlement；notify=false 零 EmitSettlement
    // 但增代际。
    // 能红变异：Cancel settlement 的 override 实参 → 改传清零前的 beforeClear
    TEST_CASE("11 cancel semantics and idempotence")
    {
        SwitchSession session;
        // 初始 Idle 上 Cancel 幂等：不增代际、不发 settlement。
        const auto c0 = session.step(makeCancel(true));
        REQUIRE(c0.kind == SwitchSession::Decision::Kind::Done);
        CHECK(session.generation() == 0);

        const auto r = session.step(makeRequest(SwitchOrigin::EndOfStream, { 1101 }, false));
        session.step(makeOpenFinished(r.opId, WaitOutcome::TimedOut, false));
        CHECK(session.isPending() == true);
        CHECK(session.step(makeOverride(PlayOverride::Pause)).handled == true);
        const uint64_t genPending = session.generation();

        const auto c1 = session.step(makeCancel(true));
        REQUIRE(c1.kind == SwitchSession::Decision::Kind::EmitSettlement);
        CHECK(c1.info.settlement == SwitchSettlement::Cancelled);
        CHECK(c1.info.origin == SwitchOrigin::EndOfStream);
        CHECK(c1.info.playOverride == PlayOverride::None); // Cancelled 快照不携带未消费 override
        CHECK(c1.clearSeatSelection == false);
        CHECK(c1.accepted == false);
        CHECK(c1.pending == false);
        CHECK(session.isPending() == false);
        CHECK(session.generation() == genPending + 1);

        // 再次 Cancel 幂等：不增代际、不再发 settlement。
        const auto c2 = session.step(makeCancel(true));
        REQUIRE(c2.kind == SwitchSession::Decision::Kind::Done);
        CHECK(session.generation() == genPending + 1);

        // notify=false：pending 中取消不发 settlement（返回 Done），但代际递增、状态作废。
        const auto r2 = session.step(makeRequest(SwitchOrigin::User, { 1102 }, false));
        session.step(makeOpenFinished(r2.opId, WaitOutcome::TimedOut, false));
        CHECK(session.isPending() == true);
        CHECK(session.step(makeOverride(PlayOverride::Play)).handled == true);
        const uint64_t genBeforeSilent = session.generation();
        const auto cs                  = session.step(makeCancel(false));
        REQUIRE(cs.kind == SwitchSession::Decision::Kind::Done);
        CHECK(cs.pending == false);
        CHECK(cs.info.playOverride == PlayOverride::None);
        CHECK(session.isPending() == false);
        CHECK(session.generation() == genBeforeSilent + 1);
    }

    // 判据 12：decideTerminal 与 playOverride==Pause 优先 —— 108 组合笛卡尔积断言（Q14-3 含
    // SeatReplacement 不被 Pause 豁免、Cancelled 一律 None、Keep 严格语义）+ Pause 对 decideCommit
    // 的压制优先断言（使 M5「删 decideCommit Pause 分支」按 Q13 约定判据 7 与判据 12 双红）。
    // 能红变异：decideTerminal 去掉 Pause 分支 → Pause 落入 else 默认
    TEST_CASE("12 decideTerminal full table and Pause precedence")
    {
        const SwitchSettlement settlements[3]
            = { SwitchSettlement::Committed, SwitchSettlement::Failed,
                SwitchSettlement::Cancelled };
        for (int s = 0; s < 3; ++s) {
            for (int o = 0; o < 4; ++o) {
                for (int p = 0; p < 3; ++p) {
                    for (int f = 0; f < 3; ++f) {
                        CAPTURE(s);
                        CAPTURE(o);
                        CAPTURE(p);
                        CAPTURE(f);
                        const SwitchSettlement st      = settlements[s];
                        const SwitchOrigin origin      = kAllOrigins[o];
                        const PlayOverride ov          = kAllOverrides[p];
                        const SwitchFailureTerminal ft = kAllTerminals[f];

                        TerminalAction expected = TerminalAction::None;
                        if (st == SwitchSettlement::Failed) {
                            if (origin == SwitchOrigin::SeatReplacement) {
                                expected = TerminalAction::ClearAndStopPlayback; // Q14-3 不豁免
                            } else if (origin == SwitchOrigin::User) {
                                expected = TerminalAction::Keep;
                            } else if (ov == PlayOverride::Pause) {
                                expected = TerminalAction::Keep; // Pause 豁免 AutoSkip 与 EOS
                            } else if (origin == SwitchOrigin::AutoSkip) {
                                expected = (ft == SwitchFailureTerminal::Stopped)
                                    ? TerminalAction::RestoreStopped
                                    : TerminalAction::RestorePaused; // NotApplicable 同 Paused
                            } else {
                                expected = TerminalAction::StopPlayback; // EndOfStream
                            }
                        }
                        CHECK(SwitchSession::decideTerminal(st, origin, ov, ft) == expected);
                    }
                }
            }
        }

        // playOverride==Pause 优先（对 commit 起播压制 + 对失败终态豁免边界）：
        // 所有 origin / hadPending / playingNow / deviceOpen 下 Pause 的 autoPlay 恒 false（即使
        // AutoSkip 或 Playing 下的 SeatReplacement 默认会起播），而 Play 恒 true 且 clearQueue
        // 置位； Pause 的 clearQueue 与 None 完全一致（Pause 不额外清队列也不删
        // User/SeatReplacement 净空）。
        for (int o = 0; o < 4; ++o) {
            for (int hp = 0; hp < 2; ++hp) {
                for (int pl = 0; pl < 2; ++pl) {
                    for (int dopen = 0; dopen < 2; ++dopen) {
                        CAPTURE(o);
                        CAPTURE(hp);
                        CAPTURE(pl);
                        CAPTURE(dopen);
                        const SwitchOrigin origin = kAllOrigins[o];
                        const bool hadPending     = (hp != 0);
                        const bool playingNow     = (pl != 0);
                        const bool deviceOpen     = (dopen != 0);

                        const CommitDirective cPause = SwitchSession::decideCommit(
                            origin, PlayOverride::Pause, hadPending, playingNow, deviceOpen);
                        const CommitDirective cPlay = SwitchSession::decideCommit(
                            origin, PlayOverride::Play, hadPending, playingNow, deviceOpen);
                        const CommitDirective cNone = SwitchSession::decideCommit(
                            origin, PlayOverride::None, hadPending, playingNow, deviceOpen);

                        CHECK(cPause.autoPlay == false); // M5 判据 12 锚点
                        CHECK(cPlay.autoPlay == true);
                        CHECK(cPause.clearQueue == cNone.clearQueue);
                        CHECK(cPlay.clearQueue == (hadPending ? deviceOpen : true));
                    }
                }
            }
        }
    }

    // 判据 13（Q15 专属）：opId 守卫抗新会话扰动 —— 外层收到 ReportOpenFailure 后故意不喂
    // FailureReported 而改喂新 Request 开启新会话，随后补喂旧 opId 的 FailureReported → 旧事件返回
    // Done 且新会话游标 / 目标 / origin / pending 状态零扰动（M7 判据）。
    // 能红变异：isStaleFeedback 的 opId 不等守卫 → 加 false && 屏蔽
    TEST_CASE("13 stale FailureReported after superseding Request cannot perturb new session")
    {
        SwitchSession session;
        // 旧会话 origin=AutoSkip，首候选 1001 超窗 pending 后异步失败 → 停在 ReportOpenFailure
        // 决策。
        const auto oldR
            = session.step(makeRequest(SwitchOrigin::AutoSkip, { 1001, 1002, 1003 }, false));
        session.step(makeOpenFinished(oldR.opId, WaitOutcome::TimedOut, false));
        const auto repOld
            = session.step(makeOpenFinished(oldR.opId, WaitOutcome::Completed, false));
        REQUIRE(repOld.kind == SwitchSession::Decision::Kind::ReportOpenFailure);
        const uint64_t withheldOp = repOld.opId; // 外层故意压着不喂的 FailureReported opId
        CHECK(session.isPending() == false);

        // 外层不喂 FailureReported{withheldOp}，改喂新 Request（origin=User，候选 [2001,
        // 2002]）开启新会话。
        const auto newR = session.step(makeRequest(SwitchOrigin::User, { 2001, 2002 }, false));
        REQUIRE(newR.kind == SwitchSession::Decision::Kind::ResolveCandidate);
        CHECK(newR.uid == 2001);
        CHECK(newR.skipIfFailed == false); // 新会话 origin=User
        CHECK(newR.opId != withheldOp);
        const uint64_t newGen = session.generation();

        // 现在补喂旧 opId 的 FailureReported（以及更早的 BoundedOpenFinished / CandidateSkipped
        // 旧回喂）。
        const auto lateFailure
            = session.step(makeFeedback(SwitchSession::Event::Kind::FailureReported, withheldOp));
        REQUIRE(lateFailure.kind == SwitchSession::Decision::Kind::Done); // M7 精确锚点 1
        CHECK(lateFailure.pending == false);

        const auto lateSkip
            = session.step(makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, withheldOp));
        CHECK(lateSkip.kind == SwitchSession::Decision::Kind::Done);
        CHECK(session.generation() == newGen);
        CHECK(session.isPending() == false);

        // 新会话状态零扰动证明：现在喂新会话当前正确 opId 的 CandidateSkipped（模拟 2001
        // 解析不到）， 因游标仍在 0，推进后必须精确解析到新会话第 2 个候选 2002，且 origin
        // 仍是新会话的 User。
        const auto advanceNew
            = session.step(makeFeedback(SwitchSession::Event::Kind::CandidateSkipped, newR.opId));
        REQUIRE(advanceNew.kind == SwitchSession::Decision::Kind::ResolveCandidate); // M7 锚点 2
        CHECK(advanceNew.uid == 2002);
        CHECK(advanceNew.skipIfFailed == false);
        CHECK(session.isPending() == false);
    }
}
