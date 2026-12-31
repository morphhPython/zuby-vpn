#include "servermodel.h"

ServerModel::ServerModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ServerModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_entries.size();
}

QVariant ServerModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
        return {};
    const int row = index.row();
    const ServerEntry &e = m_entries.at(row);
    const RowState &st = m_state.at(row);
    switch (role) {
    case TitleRole: return e.cfg.title;
    case FlagRole: return e.cfg.flag;
    case CcRole: return e.cfg.cc;
    case HostRole: return e.cfg.host;
    case PortRole: return e.cfg.port;
    case SchemeRole: return schemeLabel(e.cfg.scheme);
    case SchemeRawRole: return e.cfg.scheme;
    case SourceIdRole: return e.sourceId;
    case SourceTitleRole: return e.sourceTitle;
    case PingRole: return st.ping;
    case PingStateRole: return static_cast<int>(st.state);
    case SelectedRole: return row == m_selected;
    case RowRole: return row;
    default: return {};
    }
}

QHash<int, QByteArray> ServerModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {FlagRole, "flag"},
        {CcRole, "cc"},
        {HostRole, "host"},
        {PortRole, "port"},
        {SchemeRole, "schemeLabel"},
        {SchemeRawRole, "scheme"},
        {SourceIdRole, "sourceId"},
        {SourceTitleRole, "sourceTitle"},
        {PingRole, "ping"},
        {PingStateRole, "pingState"},
        {SelectedRole, "selected"},
        {RowRole, "row"},
    };
}

const ServerEntry *ServerModel::entryAt(int row) const
{
    if (row < 0 || row >= m_entries.size())
        return nullptr;
    return &m_entries.at(row);
}

void ServerModel::setEntries(const QVector<ServerEntry> &entries)
{
    beginResetModel();
    m_entries = entries;
    m_state.resize(m_entries.size());
    for (auto &s : m_state)
        s = RowState{};
    m_selected = -1;
    endResetModel();
}

void ServerModel::setPing(int row, int state, int ms)
{
    if (row < 0 || row >= m_state.size())
        return;
    RowState &s = m_state[row];
    s.state = static_cast<PingState>(state);
    s.ping = ms;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {PingRole, PingStateRole});
    emit pingChanged(row);
}

void ServerModel::resetPings()
{
    if (m_state.isEmpty())
        return;
    for (auto &s : m_state) {
        s.state = Unknown;
        s.ping = -1;
    }
    emit dataChanged(index(0), index(m_state.size() - 1), {PingRole, PingStateRole});
}

void ServerModel::setSelectedRow(int row)
{
    const int old = m_selected;
    if (old == row)
        return;
    m_selected = row;
    if (old >= 0 && old < m_entries.size())
        emit dataChanged(index(old), index(old), {SelectedRole});
    if (row >= 0 && row < m_entries.size())
        emit dataChanged(index(row), index(row), {SelectedRole});
}

int ServerModel::pingAt(int row) const
{
    return row >= 0 && row < m_state.size() ? m_state.at(row).ping : -1;
}

int ServerModel::pingStateAt(int row) const
{
    return row >= 0 && row < m_state.size() ? static_cast<int>(m_state.at(row).state) : 0;
}

int ServerModel::rowForRaw(const QString &raw) const
{
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries.at(i).raw == raw)
            return i;
    return -1;
}

ServerFilterModel::ServerFilterModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setDynamicSortFilter(true);
}

void ServerFilterModel::setFilterText(const QString &text)
{
    if (m_filterText == text)
        return;
    m_filterText = text;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    endFilterChange();
#else
    invalidateFilter();
#endif
    emit filterChanged();
}

void ServerFilterModel::setSourceId(const QString &id)
{
    if (m_sourceId == id)
        return;
    m_sourceId = id;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    endFilterChange();
#else
    invalidateFilter();
#endif
    emit filterChanged();
}

bool ServerFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex &) const
{
    const auto *model = qobject_cast<const ServerModel *>(sourceModel());
    if (!model)
        return true;
    if (!m_sourceId.isEmpty()) {
        const ServerEntry *e = model->entryAt(sourceRow);
        if (!e || e->sourceId != m_sourceId)
            return false;
    }
    const QString q = m_filterText.trimmed();
    if (q.isEmpty())
        return true;
    const ServerEntry *e = model->entryAt(sourceRow);
    if (!e)
        return false;
    const QString hay = e->cfg.title + ' ' + e->cfg.cc + ' ' + e->cfg.host + ' '
                        + schemeLabel(e->cfg.scheme) + ' ' + e->sourceTitle;
    return hay.contains(q, Qt::CaseInsensitive);
}
