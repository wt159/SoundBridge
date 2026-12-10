#pragma once

// 歌词区（规格 §8.12 / 执行票 #438、#462）。
//
// 占原封面位（右栏 320×320 方框），三态自绘：无曲目（空白）/ 无歌词（NO LYRICS）/
// 有词（当前行居中加粗高亮）。只读单向——**不接受点击 / 选中 / 滚动 / 键盘**，
// 不做滚动条：滚动是「当前行居中 + 上下按可见行数展开」的实现细节。
// 悬停仅用于补全被 `ElideRight` 截断的文本（规格 §8.12 注记，裁决 #460 / #461），
// 不改变任何状态——它不构成「响应鼠标」意义上的交互。
//
// 不注册 qss 选择器：文本色与字重是行状态（当前行 / 其余行），由本类的常量给出。
//
// 行几何只有一份：`lineLayout()` 同时喂给绘制与命中，禁止各写一套算式——两套漂移时
// 浮层会指向隔壁行，属目视最难发现的缺陷（裁决 #461 Q2）。

#include "lyrics.h"

#include <QColor>
#include <QFont>
#include <QStringList>
#include <QWidget>

class LyricsView : public QWidget {
    Q_OBJECT

public:
    /* 三态。`Empty` = 无当前曲目；`NoLyrics` = 有曲目但定位/读取/解析落空。 */
    enum Mode {
        Empty    = 0,
        NoLyrics = 1,
        Lines    = 2,
    };

    /* 行布局的唯一结果（§8.12 注记 / 裁决 #461）。非 `Lines` 档 `count == 0`。 */
    struct LineLayout {
        int lineHeight; /* 每行占高 = 字体行高 + 行间距 */
        int first;      /* 首个参与布局的行下标 */
        int count;      /* 参与布局的行数 = min(总行数, first + 可见行 + 1) - first */
        int originY;    /* `first` 行的上沿 y；可为负（当前行居中后上方留白越界） */
    };

    explicit LyricsView(QWidget *parent = nullptr);

    void setEmpty();
    void setNoLyrics();
    void setLyrics(const Lyrics &lyrics);

    /* 由唯一状态事实驱动（ADR 0012 单向口径）：只改当前行下标，不触发重载。 */
    void setPositionMs(qulonglong positionMs);

    int mode() const { return m_mode; }
    int currentLine() const { return m_currentLine; }
    QStringList lines() const;
    /* `Empty` / `NoLyrics` 的占位文案（`Lines` 时为空串），供判据逐字断言。 */
    QString statusText() const;
    /* 当前行原文；无高亮行时为空串。 */
    QString currentText() const;

    /* 行布局（绘制与命中共用，见文件头）。 */
    LineLayout lineLayout() const;
    /* y 落在哪一行；行间空白、上下越界、非 `Lines` 档一律 `-1`。 */
    int lineIndexAt(int y) const;
    /* 该行在当前宽度下是否被 `ElideRight` 改变（当前行按加粗字体量测）。 */
    bool isLineElided(int index) const;
    /* 提示文案：仅被截断的行返回该行原文，其余（含越界）为空串（裁决 #460 Q2）。 */
    QString toolTipFor(int index) const;

    static const QColor kActiveColor;
    static const QColor kIdleColor;

protected:
    void paintEvent(QPaintEvent *event) override;
    /* 悬停提示（裁决 #461 Q1）：接管 `QEvent::ToolTip`，不接管时交回基类。 */
    bool event(QEvent *event) override;
    void leaveEvent(QEvent *event) override;
    QSize sizeHint() const override;

private:
    QFont lineFont() const;
    QFont activeLineFont() const;

    Mode m_mode          = Empty;
    Lyrics m_lyrics;
    int m_currentLine    = -1;
};
