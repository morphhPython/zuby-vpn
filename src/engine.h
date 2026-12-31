#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QWebSocket>

class Engine : public QObject
{
    Q_OBJECT
public:
    explicit Engine(const QString &binaryPath, const QString &workDir, QObject *parent = nullptr);
    ~Engine() override;

    QString binaryPath() const { return m_bin; }
    QString workDir() const { return m_workDir; }
    bool tunAvailable() const { return m_tunAvailable; }
    bool mainRunning() const;
    bool tunRunning() const;
    QString mainLogTail() const;

    void detectTun();
    static QString validateConfig(const QString &bin, const QString &cfgPath, QString *error);
    // Writes the config and runs `sing-box check`; empty result means valid,
    // otherwise the sing-box stderr is returned.
    QString checkConfig(const QJsonObject &config, const QString &name) const;
    bool startMain(const QJsonObject &config, int clashPort, const QString &secret);
    void stopMain();
    void startTun(const QJsonObject &config);
    void stopTun();
    QNetworkReply *delayTest(const QString &tag, int timeoutMs);
    QNetworkReply *selectProxy(const QString &tag, const QString &name);
    void probeExitIp(int socksPort);
    bool tunBytes(quint64 &rx, quint64 &tx) const;

signals:
    void engineReady();
    void engineError(const QString &message);
    void engineStopped();
    void tunAvailabilityChanged(bool available);
    void tunStarted();
    void tunFailed(const QString &message);
    void tunStopped();
    void traffic(quint64 up, quint64 down);
    void probeFinished(bool ok, const QString &ip);

private:
    void pollClashReady();
    void connectTraffic();
    void writeConfig(const QString &name, const QJsonObject &config) const;
    QString cfgPath(const QString &name) const;
    void onTunTick();
    QString m_tunLogTail() const;
    QString pidFilePath() const;
    bool interfaceExists() const;
    bool processElevated() const;
    QString shQuote(const QString &s) const;
    QString psQuote(const QString &s) const;

    QString m_bin;
    QString m_workDir;
    QProcess *m_main = nullptr;
    QProcess *m_tun = nullptr;
    QNetworkAccessManager m_nam;
    QNetworkAccessManager m_api;
    QWebSocket m_ws;
    QTimer m_readyTimer;
    QTimer m_wsRetry;
    QTimer m_tunTimer;
    int m_clashPort = 0;
    QString m_secret;
    QString m_mainLog;
    QString m_tunLog;
    bool m_tunAvailable = false;
    bool m_stoppingTun = false;
    bool m_tunRunningFlag = false;
    bool m_tunStarting = false;
    bool m_tunDirect = false;   // TUN child runs as our own child (no UAC/sudo shim)
    bool m_stoppingMain = false;
    bool m_readyEmitted = false;
    int m_readyAttempts = 0;
    int m_tunAttempts = 0;
};
