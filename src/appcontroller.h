#pragma once

#include "engine.h"
#include "servermodel.h"
#include "singbox.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <functional>

class AppController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(int mode READ mode NOTIFY modeChanged)
    Q_PROPERTY(bool engineReady READ engineReady NOTIFY engineReadyChanged)
    Q_PROPERTY(bool tunAvailable READ tunAvailable NOTIFY tunAvailableChanged)

    Q_PROPERTY(int currentRow READ currentRow NOTIFY currentChanged)
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY currentChanged)
    Q_PROPERTY(QString currentFlag READ currentFlag NOTIFY currentChanged)
    Q_PROPERTY(QString currentHostPort READ currentHostPort NOTIFY currentChanged)
    Q_PROPERTY(QString currentScheme READ currentScheme NOTIFY currentChanged)
    Q_PROPERTY(int currentPingMs READ currentPingMs NOTIFY currentPingChanged)
    Q_PROPERTY(int currentPingState READ currentPingState NOTIFY currentPingChanged)

    Q_PROPERTY(QString exitIp READ exitIp NOTIFY exitIpChanged)
    Q_PROPERTY(qreal downSpeed READ downSpeed NOTIFY trafficChanged)
    Q_PROPERTY(qreal upSpeed READ upSpeed NOTIFY trafficChanged)
    Q_PROPERTY(qulonglong totalDown READ totalDown NOTIFY trafficChanged)
    Q_PROPERTY(qulonglong totalUp READ totalUp NOTIFY trafficChanged)

    Q_PROPERTY(bool pingActive READ pingActive NOTIFY pingStatusChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countsChanged)
    Q_PROPERTY(int checkedCount READ checkedCount NOTIFY countsChanged)
    Q_PROPERTY(int aliveCount READ aliveCount NOTIFY countsChanged)
    Q_PROPERTY(qreal pingProgress READ pingProgress NOTIFY countsChanged)

    Q_PROPERTY(bool autoSelect READ autoSelect WRITE setAutoSelect NOTIFY settingsChanged)
    Q_PROPERTY(bool tunEnabled READ tunEnabled WRITE setTunEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool fragmentEnabled READ fragmentEnabled WRITE setFragmentEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool muxEnabled READ muxEnabled WRITE setMuxEnabled NOTIFY settingsChanged)
    Q_PROPERTY(int proxyPort READ proxyPort CONSTANT)

    Q_PROPERTY(QVariantList subscriptions READ subscriptions NOTIFY subscriptionsChanged)
    Q_PROPERTY(QVariantList topServers READ topServers NOTIFY topServersChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    AppController(const QString &configDir, QObject *parent = nullptr);
    ~AppController() override;

    ServerModel *model() const { return m_model; }
    ServerFilterModel *filterModel() const { return m_filter; }

    int state() const { return m_state; }
    int mode() const { return m_mode; }
    bool engineReady() const { return m_engineReady; }
    bool tunAvailable() const { return m_tunAvailable; }
    int currentRow() const { return m_currentRow; }
    QString currentTitle() const;
    QString currentFlag() const;
    QString currentHostPort() const;
    QString currentScheme() const;
    int currentPingMs() const;
    int currentPingState() const;
    QString exitIp() const { return m_exitIp; }
    qreal downSpeed() const { return m_downSpeed; }
    qreal upSpeed() const { return m_upSpeed; }
    qulonglong totalDown() const { return m_totalDown; }
    qulonglong totalUp() const { return m_totalUp; }
    bool pingActive() const { return m_pingActive; }
    int totalCount() const { return m_model->rowCount(); }
    int checkedCount() const { return m_checkedCount; }
    int aliveCount() const { return m_aliveCount; }
    qreal pingProgress() const;
    bool autoSelect() const { return m_autoSelect; }
    bool tunEnabled() const { return m_tunEnabled; }
    bool fragmentEnabled() const { return m_fragmentEnabled; }
    bool muxEnabled() const { return m_muxEnabled; }
    int proxyPort() const { return m_opts.mixedPort; }
    QVariantList subscriptions() const { return m_subscriptions; }
    QVariantList topServers() const { return m_topServers; }
    QString lastError() const { return m_lastError; }

    void setAutoSelect(bool v);
    void setTunEnabled(bool v);
    void setFragmentEnabled(bool v);
    void setMuxEnabled(bool v);

    Q_INVOKABLE void selectProxyRow(int proxyRow);
    Q_INVOKABLE void selectSourceRow(int row);
    Q_INVOKABLE void pingAll();
    Q_INVOKABLE void pingOne(int proxyRow);
    Q_INVOKABLE void toggleConnection();
    Q_INVOKABLE void addSubscription(const QString &url, const QString &title);
    Q_INVOKABLE void removeSubscription(const QString &id);
    Q_INVOKABLE void setSubscriptionEnabled(const QString &id, bool on);
    Q_INVOKABLE void refreshSubscriptions();
    Q_INVOKABLE void probeIp();
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void minimizeWindow();
    Q_INVOKABLE void quitApp();
    Q_INVOKABLE QString proxyAddress() const;

signals:
    void stateChanged();
    void modeChanged();
    void engineReadyChanged();
    void tunAvailableChanged();
    void currentChanged();
    void currentPingChanged();
    void exitIpChanged();
    void trafficChanged();
    void pingStatusChanged();
    void countsChanged();
    void settingsChanged();
    void subscriptionsChanged();
    void topServersChanged();
    void lastErrorChanged();
    void toast(const QString &text);

private:
    struct Sub {
        QString id;
        QString title;
        QString url;
        bool enabled = true;
        bool builtin = false;
        qint64 updatedAt = 0;
        QString status; // idle | loading | ok | error
        QString error;
    };
    struct PendingDelay {
        QString tag;
        int row = -1;
        int gen = 0;
    };

    void loadSettings();
    void saveSettings();
    void ensureDefaultSubs();
    void readSubCache(const Sub &sub, QStringList *outUris) const;
    QString cachePath(const Sub &sub) const;
    void rebuildEntries();
    void startEngine();
    void onEngineReady();
    void onEngineError(const QString &msg);
    void provisionLocalEndpoint();
    int pickPort(int preferred) const;
    void armHealthWatch();
    void disarmHealthWatch();
    void onHealthTick();
    void handleDeadServer();
    void applySelector(int row);
    void setState(int s);
    void setMode(int m);
    void setError(const QString &text);

    void setPing(int row, int state, int ms);
    void pumpTcp();
    void pumpDelay();
    void abortPings();
    void finishEndpoint(const QString &key, bool reachable, int gen);
    void startTcpCheck(const QString &key, int gen);
    void startDelayCheck(const PendingDelay &p);
    void checkAllDone();
    void selectRow(int row, bool byUser);
    void connectNow();
    void disconnectNow();
    void restartTun();
    void onConnectedReady();
    void restartEngineForOptions();
    void tickTraffic();
    void fetchSubs(bool force);
    void fetchOne(int index, const std::function<void()> &done);
    void finishFetch();
    void updateSubsProperty();
    void rebuildTop();
    void onTunStarted();
    void onTunFailed(const QString &msg);

    QString m_configDir;
    QVector<Sub> m_subs;
    QVariantList m_subscriptions;
    QVariantList m_topServers;
    ServerModel *m_model = nullptr;
    ServerFilterModel *m_filter = nullptr;
    Engine *m_engine = nullptr;
    BuildOptions m_opts;
    QNetworkAccessManager m_net;

    QString m_binPath;
    bool m_tunAvailable = false;
    bool m_engineReady = false;
    int m_state = 0; // 0 disconnected, 1 connecting, 2 connected, 3 disconnecting
    int m_mode = 0;  // 0 none, 1 tun, 2 proxy
    int m_currentRow = -1;
    QString m_selectedRaw;

    bool m_autoSelect = true;
    bool m_tunEnabled = true;
    bool m_fragmentEnabled = false;
    bool m_muxEnabled = false;
    bool m_firstLoadDone = false;
    int m_fetching = 0;
    bool m_manualRefresh = false;
    bool m_fetchChanged = false;
    int m_fetchOk = 0;
    int m_fetchErr = 0;
    QHash<QString, int> m_subCounts;

    // ping pipeline
    int m_pingGen = 0;
    bool m_pingActive = false;
    int m_checkedCount = 0;
    int m_aliveCount = 0;
    int m_bestRow = -1;
    int m_bestMs = 1 << 30;
    QHash<QString, QVector<int>> m_endpointRows;
    QQueue<QString> m_tcpQueue;
    QHash<QString, QPointer<QTcpSocket>> m_tcpSockets;
    QHash<QString, int> m_tcpActiveByGen;
    int m_tcpActive = 0;
    QQueue<PendingDelay> m_delayQueue;
    QList<QPointer<QNetworkReply>> m_delayReplies;
    int m_delayActive = 0;
    int m_delayTotalOutstanding = 0;

    // connection
    bool m_disconnecting = false;
    bool m_restartingTun = false;
    QString m_exitIp;
    qreal m_downSpeed = 0, m_upSpeed = 0;
    qulonglong m_totalDown = 0, m_totalUp = 0;
    quint64 m_lastRx = 0, m_lastTx = 0;
    bool m_haveTrafficBase = false;
    QTimer m_trafficTimer;
    QTimer m_subTimer;
    bool m_feedPending = false;
    bool m_seekingAlive = false;
    bool m_pendingTunStart = false;
    bool m_connectWhenReady = false;

    // engine resilience
    QSet<QString> m_badRaws;
    bool m_recovering = false;
    int m_recoveryCount = 0;
    qint64 m_recoveryWindowStart = 0;

    // connection health watch
    QTimer m_healthTimer;
    bool m_healthBusy = false;
    int m_healthFails = 0;

    QString m_lastError;
};
