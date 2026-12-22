#pragma once

#include "playlistview.h"

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSlider;

// 浮层定位（规格 §8.7）：水平居中于锚点、垂直优先在上方、上方放不下翻转、
// 最后钳制到可用区域。纯算式，不碰 QWidget / QScreen，几何判据可直接按矩断言。
struct PopupPlacement {
    QPoint topLeft;
    // true = 上方放不下，翻到了锚点下方。
    bool flippedBelow;
};

PopupPlacement placeNearAnchor(const QRect &anchorGlobal, const QRect &availableArea,
                               const QSize &panelSize, int gap);

// 可用高度适配：取锚点上下较大一侧，可用高度不足时压缩到 preferredHeight 以下，
// 但不低于 min(minHeight, preferredHeight)。
int fitPopupHeight(const QRect &anchorGlobal, const QRect &availableArea, int preferredHeight,
                   int minHeight, int gap);

// 浮层底座（ADR 0015）：自绘 QWidget + Qt::Popup。
//
// - 点外部关闭由 popup grab 提供；Esc 显式处理；关闭后焦点回到触发按钮。
// - 定位见规格 doc/app-ui-spec.md §8.7：水平居中于触发按钮，垂直优先在上方，
//   上方空间不足时翻转到下方，并钳制到屏幕可用区域。
// - 打开顺序固定：解析一次屏幕与锚点 → 定尺寸 → placeNearAnchor → show() →
//   把初始焦点交给 initialFocusWidget()。子类只回答「打开后谁拿焦点」，
//   不重写 popup()，也不在 showEvent 里抢焦点。
class PopupPanel : public QWidget {
    Q_OBJECT

public:
    PopupPanel(const QString &panelObjectName, QWidget *anchor);
    ~PopupPanel() override;

    // 按可用空间定尺寸、定位、显示并取初始焦点。
    void popup();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void hideEvent(QHideEvent *event) override;

    void setPreferredSize(int width, int height);
    QWidget *anchor() const;
    // 打开后拿初始焦点的控件；nullptr 表示由浮层自身取焦点。
    virtual QWidget *initialFocusWidget() const;

private:
    QWidget *m_anchor;
    int m_preferredWidth;
    int m_preferredHeight;
};

// 音量浮层：滑杆 0–100 + 独立静音开关（规格 §8.5）。
class VolumePopup : public PopupPanel {
    Q_OBJECT

public:
    explicit VolumePopup(QWidget *anchor);

    // 从当前状态回填控件；不回发信号（避免渲染触发写盘）。
    void syncFromState(int volume, bool muted);

signals:
    void volumeChanged(int volume);
    void mutedChanged(bool muted);

protected:
    QWidget *initialFocusWidget() const override;

private slots:
    void sliderValueChanged(int value);
    void muteButtonToggled(bool checked);

private:
    QSlider *m_slider;
    QPushButton *m_muteButton;
};

// 播放列表面板：主列表的第二个只读视图（规格 §8.6），并承载列表编辑的两个入口
// （§8.9：面板内 Delete、CLEAR + 内嵌确认条）。
class PlaylistPopup : public PopupPanel {
    Q_OBJECT

public:
    explicit PlaylistPopup(QWidget *anchor);

    /* preferredRow ≥ 0 时把面板选中行放到 min(preferredRow, n-1)：列表编辑命令之后的
       第一次全量重建用（§8.9 选中落点），其余刷新传 -1 = 跟播放行。
       `rows` 来自列表投影的全量行（与主列表同一份发布点快照），缺项按 0 = 未知 /
       空串（§3.1 / §8.6 注记：两处显示同一时长槽、同一 toolTip 口径）。
       `musicRoot` 只用于把绝对目录剥成相对路径（相对化归呈现层，契约 §4.4）。 */
    void setTracks(const QVector<PlaylistRow> &rows, const QString &musicRoot, int currentIndex,
                   int preferredRow);
    void updateCurrentIndex(int index);

signals:
    void trackActivated(int index);
    /* 面板内 Delete：删单条，面板不关闭（可以接着连删）。 */
    void trackRemoveRequested(int index);
    /* 上移 / 下移一行（规格 §8.14）：`to` 是移动完成后的最终下标。面板不关闭。 */
    void trackMoveRequested(int from, int to);
    /* 确认条点确认：一条命令，面板随即关闭。 */
    void clearPlaylistRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    QWidget *initialFocusWidget() const override;

private slots:
    void listItemClicked(QListWidgetItem *item);
    void clearButtonClicked();
    void confirmClearClicked();
    void cancelClearClicked();
    void moveUpClicked();
    void moveDownClicked();
    void updateMoveButtons();

private:
    void setConfirmVisible(bool visible);
    void updateConfirmText();

private:
    QListWidget *m_list;
    /* 底部操作条：MOVE UP / MOVE DOWN 在左、CLEAR 靠右（§8.14）。确认态整行顶替。 */
    QWidget *m_actionRow;
    QPushButton *m_moveUp;
    QPushButton *m_moveDown;
    /* 常态入口与确认条占同一格，同时只显示一个（§8.9）。 */
    QPushButton *m_clearButton;
    QWidget *m_confirm;
    /* 确认条提示文案：§1.3 不登记锚点，故不设 objectName（UI-A1 的集合比对）。 */
    QLabel *m_confirmText;
    QPushButton *m_confirmButton;
    QPushButton *m_cancelButton;
};

// 添加音乐菜单（规格 §8.10 / §8.11）：四个动作的容器，不承载设置项。
// 点击任一项都先关浮层再发信号——与 §8.9 确认条同一纪律，一次点击只发一条命令。
class AddPopup : public PopupPanel {
    Q_OBJECT

public:
    explicit AddPopup(QWidget *anchor);

signals:
    void openFilesRequested();
    void setLibraryFolderRequested();
    void rescanRequested();
    void openUrlRequested();

protected:
    QWidget *initialFocusWidget() const override;

private slots:
    void openFilesClicked();
    void setLibraryFolderClicked();
    void rescanClicked();
    void openUrlClicked();

private:
    QPushButton *m_openFiles;
    QPushButton *m_setLibraryFolder;
    QPushButton *m_rescan;
    QPushButton *m_openUrl;
};

// URL 输入浮层（规格 §8.11）：QLineEdit + OPEN / CANCEL，一次提交一个终态。
// 提交与取消都由本类先关浮层，命令与文案判定留给 MainWindow（§8.11 提交表）。
class UrlPopup : public PopupPanel {
    Q_OBJECT

public:
    explicit UrlPopup(QWidget *anchor);

    // 当前输入的已剥空白值；提交槽用它做预检（§8.11）。
    QString url() const;

signals:
    // 已关闭浮层后发出；空串表示用户提交了空输入（等同 CANCEL）。
    void urlSubmitted(const QString &url);

protected:
    void showEvent(QShowEvent *event) override;
    QWidget *initialFocusWidget() const override;

private slots:
    void submitClicked();
    void cancelClicked();

private:
    QLineEdit *m_edit;
    QPushButton *m_confirm;
    QPushButton *m_cancel;
};
