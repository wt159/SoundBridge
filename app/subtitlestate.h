#pragma once

#include <QString>

/* subtitle 文案状态（规格 §2.7 / §5.2 注记 2）：纯状态，无时钟、无 QWidget。
   事件：开始切歌 · 超窗 · 切换落地 · 空帧撤回 · 错误 · 常驻提示 · 清除 · 渲染帧；
   输出：此刻唯一应显示的文案，优先级 `SWITCHING` > 常驻提示 > 状态 / 错误文案。
   150 ms 计时器留在 MainWindow，超窗作为事件喂入，迟滞与撤回可无时钟断言。 */
class SubtitleState {
public:
    SubtitleState();

    /* 切歌命令提交：清常驻提示并进入等待（150 ms 迟滞）；已上屏的 SWITCHING 保留。 */
    void beginSwitch();
    /* 150 ms 超窗：等待转已上屏 SWITCHING。 */
    void switchTimedOut();
    /* 换曲结果到达（TC，含同曲重播）：撤回等待 / 切换中。 */
    void switchSettled();
    /* 渲染帧：空列表 / 无当前曲目撤回守卫；status 是本帧状态 / 错误文案。 */
    void renderFrame(bool noCurrentTrack, const QString &status);
    /* 错误到达：错误优先——清常驻提示、撤回守卫，状态文案更新为错误文案。 */
    void error(const QString &status);
    /* 常驻提示（剔除汇总 / URL 预检拒绝）：保留到下一次显式用户命令或新错误。 */
    void showPinned(const QString &text);
    /* 显式用户命令清除常驻提示。 */
    void clearPinned();

    /* 此刻唯一应显示的文案。 */
    QString text() const;
    /* 守卫仍在等待或已上屏 SWITCHING：窗口据此决定计时器是否该停。 */
    bool guardActive() const;

private:
    enum class Guard { None, Waiting, Visible };

    Guard m_guard       = Guard::None;
    bool m_pinnedActive = false;
    QString m_pinnedText;
    QString m_status;
};
