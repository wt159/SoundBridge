#pragma once

// 歌词区（规格 §8.12 / 执行票 #438）。
//
// 占原封面位（右栏 320×320 方框），三态自绘：无曲目（空白）/ 无歌词（NO LYRICS）/
// 有词（当前行居中加粗高亮）。只读单向——不接管键盘、不可选中、不响应鼠标、
// 不做滚动条：滚动是「当前行居中 + 上下按可见行数展开」的实现细节。
//
// 不注册 qss 选择器：文本色与字重是行状态（当前行 / 其余行），由本类的常量给出。

#include "lyrics.h"

#include <QColor>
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

    static const QColor kActiveColor;
    static const QColor kIdleColor;

protected:
    void paintEvent(QPaintEvent *event) override;
    QSize sizeHint() const override;

private:
    Mode m_mode          = Empty;
    Lyrics m_lyrics;
    int m_currentLine    = -1;
};
