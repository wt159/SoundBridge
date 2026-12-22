#include "playlistview.h"

#include <algorithm>

namespace {

QVector<PlaylistRow> rowsForGlobals(const QVector<int> &globals, const QStringList &names,
                                    const QVector<qulonglong> &durationsMs,
                                    const QStringList &directories)
{
    QVector<PlaylistRow> rows;
    rows.reserve(globals.size());
    for (int i = 0; i < globals.size(); ++i) {
        const int global = globals.at(i);
        PlaylistRow row;
        row.globalIndex = global;
        row.name        = names.value(global);
        row.durationMs  = durationsMs.value(global, 0);
        row.directory   = directories.value(global);
        rows.append(row);
    }
    return rows;
}

} // namespace

PlaylistView::PlaylistView()
{
}

bool PlaylistView::isQueryActive(const QString &query)
{
    return !query.trimmed().isEmpty();
}

bool PlaylistView::isPlaylistChanged(const QStringList &names,
                                     const QStringList &directories) const
{
    return m_renderedNames != names || m_renderedDirectories != directories;
}

void PlaylistView::rebuild(const QStringList &names, const QVector<qulonglong> &durationsMs,
                           const QStringList &directories, const QString &query)
{
    /* 匹配只认 `name`、子串、大小写不敏感（§3.8.2）。不复用 `id` 的 Windows 折叠：
       那是平台条件行为，同一查询会在两端命中不同集合。空 / 纯空白 = 不过滤。 */
    const QString needle = query.trimmed();
    m_visibleGlobals.clear();
    m_visibleGlobals.reserve(names.size());
    m_globalRows.fill(-1, names.size());
    for (int i = 0; i < names.size(); ++i) {
        if (needle.isEmpty() || names.at(i).contains(needle, Qt::CaseInsensitive)) {
            m_globalRows[i] = m_visibleGlobals.size();
            m_visibleGlobals.append(i);
        }
    }
    /* 快照取**全量**：`isPlaylistChanged` 判的是 SDK 列表，不是命中集——过滤变化不能
       伪装成列表变化，否则面板 / 空态会跟着误判。 */
    m_renderedNames       = names;
    m_renderedDirectories = directories;
    m_renderedDurationsMs = durationsMs;
}

QVector<PlaylistRow> PlaylistView::visibleRows() const
{
    return rowsForGlobals(m_visibleGlobals, m_renderedNames, m_renderedDurationsMs,
                          m_renderedDirectories);
}

QVector<PlaylistRow> PlaylistView::allRows(const QStringList &names,
                                           const QVector<qulonglong> &durationsMs,
                                           const QStringList &directories)
{
    QVector<int> globals;
    globals.reserve(names.size());
    for (int i = 0; i < names.size(); ++i) {
        globals.append(i);
    }
    return rowsForGlobals(globals, names, durationsMs, directories);
}

int PlaylistView::visibleCount() const
{
    return m_visibleGlobals.size();
}

bool PlaylistView::isEmpty() const
{
    return m_renderedNames.isEmpty();
}

int PlaylistView::rowToGlobal(int row) const
{
    if (row < 0 || row >= m_visibleGlobals.size()) {
        return -1;
    }
    return m_visibleGlobals.at(row);
}

int PlaylistView::globalToRow(int global) const
{
    if (global < 0 || global >= m_globalRows.size()) {
        return -1;
    }
    return m_globalRows.at(global);
}

void PlaylistView::setRenderedTrackIndex(int index)
{
    m_renderedTrackIndex = index;
}

bool PlaylistView::isTrackChanged(int index) const
{
    return m_renderedTrackIndex != index;
}

void PlaylistView::armSelectAfterRemove(int row, int visibleCountBefore, int totalCountBefore)
{
    m_pendingSelectRow   = row;
    m_pendingSelectCount = (visibleCountBefore > 0 ? visibleCountBefore : totalCountBefore) - 1;
}

void PlaylistView::armPanelAfterRemove(int global)
{
    m_pendingPanelRow = global;
}

void PlaylistView::armPanelAfterMove(int to)
{
    m_pendingPanelRow = to;
}

PlaylistView::AnchorFrame PlaylistView::consumeAnchors()
{
    AnchorFrame frame;
    if (m_pendingSelectRow >= 0) {
        const int pendingRow = m_pendingSelectRow;
        const int expected   = m_pendingSelectCount;
        m_pendingSelectRow   = -1;
        m_pendingSelectCount = -1;
        /* 条数不是「恰好少一条」⇒ 这次重建不是本命令的结果（命令被丢弃或期间重扫），
           不做落点，避免选中跳到与编辑无关的行。 */
        if (m_visibleGlobals.size() == expected && pendingRow >= 0
            && m_visibleGlobals.size() > 0) {
            frame.selectRow = qMin(pendingRow, m_visibleGlobals.size() - 1);
        }
    }
    if (m_pendingPanelRow >= 0) {
        frame.panelRow    = m_pendingPanelRow;
        m_pendingPanelRow = -1;
    }
    return frame;
}

PlaylistView::SortState PlaylistView::sortState() const
{
    return m_sortState;
}

bool PlaylistView::resetSortIfEmpty(bool playlistEmpty)
{
    if (playlistEmpty && m_sortState != SortState::None) {
        m_sortState = SortState::None;
        return true;
    }
    return false;
}

std::vector<int> PlaylistView::nextSortOrder(const QStringList &names)
{
    const bool descending = (m_sortState == SortState::Ascending);
    m_sortState = descending ? SortState::Descending : SortState::Ascending;

    const int count = names.size();
    QVector<QString> folded;
    folded.reserve(count);
    for (int i = 0; i < count; ++i) {
        folded.append(names.at(i).toCaseFolded());
    }

    std::vector<int> order(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        order[static_cast<size_t>(i)] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&folded, descending](int a, int b) {
        const int cmp = QString::compare(folded.at(a), folded.at(b), Qt::CaseSensitive);
        if (cmp == 0) {
            return false; /* 同键：稳定排序保持入列序，两个方向都是 */
        }
        return descending ? (cmp > 0) : (cmp < 0);
    });
    return order;
}
