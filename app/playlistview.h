#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <vector>

/* 列表行投影的只读产物：可见行 → 全局下标 + 显示名 + 时长 + 目录。
   主列表与面板共用同一结构，界面只负责把它写进 QListWidgetItem。 */
struct PlaylistRow {
    int globalIndex = -1;
    QString name;
    qulonglong durationMs = 0;
    QString directory;
};

/* 列表投影（纯模型，不依赖 QWidget / QObject）：曲目列表的过滤、可见行 ↔ 全局下标
   两张映射表、一次性编辑锚点与排序态的单一持有者。输入是 SDK 发布点快照
   （名称 / 时长 / 目录）与过滤查询；输出是 PlaylistRow 与坐标换算。 */
class PlaylistView {
public:
    /* 排序态（§8.16）：三态循环 `SORT → SORT ASC → SORT DESC → SORT ASC …`，
       没有第四态（回不到 `SORT`：扫描序在会话内已不存在）。只表达**已下发的整序**。 */
    enum class SortState { None, Ascending, Descending };

    /* 渲染帧一次性消费的锚点落点（-1 = 无 / 作废）：
       - selectRow 是主列表的可见行号（已按重建后的条数钳过）；
       - panelRow 是面板的全局下标。 */
    struct AnchorFrame {
        int selectRow = -1;
        int panelRow  = -1;
    };

    PlaylistView();

    /* 过滤查询是否生效（空 / 纯空白 = 全量匹配）。 */
    static bool isQueryActive(const QString &query);

    /* 全量快照与上次重建的比较（§3.8 / §8.15）。 */
    bool isPlaylistChanged(const QStringList &names, const QStringList &directories) const;

    /* 唯一重建入口：按 query 计算命中集并写两张映射表，同时记下全量快照。
       `names` / `durationsMs` / `directories` 同序，缺项按 0 / 空串。 */
    void rebuild(const QStringList &names, const QVector<qulonglong> &durationsMs,
                 const QStringList &directories, const QString &query);

    /* 命中集行数据（按可见行序）。 */
    QVector<PlaylistRow> visibleRows() const;

    /* 全量行数据（面板不参与过滤，用同一投影结构）。 */
    static QVector<PlaylistRow> allRows(const QStringList &names,
                                        const QVector<qulonglong> &durationsMs,
                                        const QStringList &directories);

    int visibleCount() const;
    bool isEmpty() const;

    /* 唯一一对行号 ↔ 全局下标映射；非法参数返回 -1。 */
    int rowToGlobal(int row) const;
    int globalToRow(int global) const;

    /* 当前曲目下标（上次渲染应用的值）与变化判定。 */
    void setRenderedTrackIndex(int index);
    bool isTrackChanged(int index) const;

    /* 一次性编辑锚点：写入口在编辑命令下发前，消费只在 playlistChanged 的重建帧。
       - select：主列表删除落点（可见行号 / 删除前可见条数，条数 0 时用全量条数）；
       - panel：面板落点（全局下标；重排不设条数守卫）。 */
    void armSelectAfterRemove(int row, int visibleCountBefore, int totalCountBefore);
    void armPanelAfterRemove(int global);
    void armPanelAfterMove(int to);

    /* 重建后消费全部锚点：清空并返回本帧落点。selectRow 仅在可见条数恰好等于
       删除前可见条数 - 1 时有效（命令被丢弃或期间重扫都让锚点作废）。 */
    AnchorFrame consumeAnchors();

    /* 排序态（§8.16）：空列表复位；整序排列按 `name` 的 `toCaseFolded()` 码点序稳定
       排序，降序在比较器层取反（不得 reverse 升序结果）。 */
    SortState sortState() const;
    bool resetSortIfEmpty(bool playlistEmpty);
    std::vector<int> nextSortOrder(const QStringList &names);

private:
    QStringList m_renderedNames;
    QStringList m_renderedDirectories;
    QVector<qulonglong> m_renderedDurationsMs;
    int m_renderedTrackIndex = -1;
    QVector<int> m_visibleGlobals;
    QVector<int> m_globalRows;
    int m_pendingSelectRow   = -1;
    int m_pendingSelectCount = -1;
    int m_pendingPanelRow    = -1;
    SortState m_sortState    = SortState::None;
};
