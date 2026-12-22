#include "subtitlestate.h"

SubtitleState::SubtitleState()
    : m_status(QStringLiteral("NOW PLAYING"))
{
    /* 与首帧渲染前的界面初值一致（原 musicLayout 写死在 subtitle 上的文案）。 */
}

void SubtitleState::beginSwitch()
{
    m_pinnedActive = false;
    m_pinnedText.clear();
    /* 已上屏的 SWITCHING 保留（仍在切歌中）：新命令只重启窗口计时，不改状态。 */
    if (m_guard != Guard::Visible) {
        m_guard = Guard::Waiting;
    }
}

void SubtitleState::switchTimedOut()
{
    if (m_guard == Guard::Waiting) {
        m_guard = Guard::Visible;
    }
}

void SubtitleState::switchSettled()
{
    m_guard = Guard::None;
}

void SubtitleState::renderFrame(bool noCurrentTrack, const QString &status)
{
    m_status = status;
    if (noCurrentTrack && m_guard != Guard::None) {
        m_guard = Guard::None;
    }
}

void SubtitleState::error(const QString &status)
{
    /* 错误优先（#289 / §5.2 注记 2）：清常驻提示并撤回守卫，错误文案随状态上屏。 */
    m_pinnedActive = false;
    m_pinnedText.clear();
    m_guard  = Guard::None;
    m_status = status;
}

void SubtitleState::showPinned(const QString &text)
{
    m_pinnedActive = true;
    m_pinnedText   = text;
}

void SubtitleState::clearPinned()
{
    m_pinnedActive = false;
    m_pinnedText.clear();
}

QString SubtitleState::text() const
{
    if (m_guard == Guard::Visible) {
        return QStringLiteral("SWITCHING");
    }
    if (m_pinnedActive) {
        return m_pinnedText;
    }
    return m_status;
}

bool SubtitleState::guardActive() const
{
    return m_guard != Guard::None;
}
