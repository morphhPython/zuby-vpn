#pragma once

#include "configparser.h"

#include <QAbstractListModel>
#include <QSortFilterProxyModel>
#include <QVector>

struct ServerEntry {
    QString raw;
    QString sourceId;
    QString sourceTitle;
    ParsedConfig cfg;
};

class ServerModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        TitleRole = Qt::UserRole + 1,
        FlagRole,
        CcRole,
        HostRole,
        PortRole,
        SchemeRole,
        SchemeRawRole,
        SourceIdRole,
        SourceTitleRole,
        PingRole,
        PingStateRole,
        SelectedRole,
        RowRole,
    };
    enum PingState { Unknown = 0, Checking = 1, Ok = 2, Dead = 3 };

    explicit ServerModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setEntries(const QVector<ServerEntry> &entries);
    const QVector<ServerEntry> &entries() const { return m_entries; }
    const ServerEntry *entryAt(int row) const;

    void setPing(int row, int state, int ms);
    void resetPings();
    void setSelectedRow(int row);
    int selectedRow() const { return m_selected; }
    int rowForRaw(const QString &raw) const;
    int pingAt(int row) const;
    int pingStateAt(int row) const;

signals:
    void pingChanged(int row);

private:
    struct RowState {
        int ping = -1;
        PingState state = Unknown;
    };
    QVector<ServerEntry> m_entries;
    QVector<RowState> m_state;
    int m_selected = -1;
};

class ServerFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterChanged)
    Q_PROPERTY(QString sourceId READ sourceId WRITE setSourceId NOTIFY filterChanged)
public:
    explicit ServerFilterModel(QObject *parent = nullptr);

    QString filterText() const { return m_filterText; }
    void setFilterText(const QString &text);
    QString sourceId() const { return m_sourceId; }
    void setSourceId(const QString &id);

signals:
    void filterChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    QString m_filterText;
    QString m_sourceId;
};
