#include "engine.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QUrl>

#ifdef Q_OS_WIN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00 // GetIfTable2 / FreeMibTable need Vista+ headers
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

namespace {
const QString kInterface = QStringLiteral("zuby0");

QString defaultDelayUrl()
{
    // Neutral 204 endpoint: fast, reachable from any exit, not itself blocked
    // in RU (discord.com is filtered on the client side, so probing through
    // the proxy only measures the exit's reachability).
    return QStringLiteral("https://www.gstatic.com/generate_204");
}

QString ipRegex() { return QStringLiteral("^[0-9a-fA-F:.]{3,45}$"); }

void runDetached(const QString &program, const QStringList &args)
{
    QProcess::startDetached(program, args);
}
} // namespace

Engine::Engine(const QString &binaryPath, const QString &workDir, QObject *parent)
    : QObject(parent), m_bin(binaryPath), m_workDir(workDir)
{
    m_readyTimer.setSingleShot(false);
    m_readyTimer.setInterval(150);
    m_wsRetry.setSingleShot(true);
    m_wsRetry.setInterval(2500);
    m_tunTimer.setSingleShot(false);
    m_tunTimer.setInterval(120);

    connect(&m_ws, &QWebSocket::textMessageReceived, this, [this](const QString &msg) {
        const QJsonObject o = QJsonDocument::fromJson(msg.toUtf8()).object();
        emit traffic(static_cast<quint64>(qMax(0.0, o.value("up").toDouble())),
                     static_cast<quint64>(qMax(0.0, o.value("down").toDouble())));
    });
    connect(&m_ws, &QWebSocket::disconnected, this, [this]() {
        if (mainRunning())
            m_wsRetry.start();
    });
    connect(&m_ws, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (mainRunning())
            m_wsRetry.start();
    });
    connect(&m_wsRetry, &QTimer::timeout, this, [this]() {
        if (mainRunning())
            connectTraffic();
    });
    connect(&m_readyTimer, &QTimer::timeout, this, &Engine::pollClashReady);
    connect(&m_tunTimer, &QTimer::timeout, this, &Engine::onTunTick);
}

Engine::~Engine()
{
    stopTun();
    stopMain();
}

QString Engine::shQuote(const QString &s) const
{
    QString out = s;
    out.replace('\'', QStringLiteral("'\\''"));
    return '\'' + out + '\'';
}

QString Engine::psQuote(const QString &s) const
{
    QString out = s;
    out.replace('\'', QStringLiteral("''"));
    return '\'' + out + '\'';
}

QString Engine::pidFilePath() const
{
    // User-writable location: the sudo helper runs as root and can write here,
    // while the client can read and unlink it without blocking on sudo.
    return QDir(m_workDir).filePath(QStringLiteral("zuby-tun.pid"));
}

bool Engine::interfaceExists() const
{
#ifdef Q_OS_WIN
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table)
        return false;
    bool found = false;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        if (QString::fromWCharArray(table->Table[i].Alias) == kInterface) {
            found = true;
            break;
        }
    }
    FreeMibTable(table);
    return found;
#else
    return QFile::exists(QStringLiteral("/sys/class/net/") + kInterface);
#endif
}

bool Engine::processElevated() const
{
#ifdef Q_OS_WIN
    BOOL elevated = FALSE;
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION te{};
        DWORD size = 0;
        if (GetTokenInformation(token, TokenElevation, &te, sizeof(te), &size))
            elevated = te.TokenIsElevated;
        CloseHandle(token);
    }
    return elevated == TRUE;
#else
    return geteuid() == 0;
#endif
}

QString Engine::cfgPath(const QString &name) const
{
    return QDir(m_workDir).filePath(name);
}

void Engine::writeConfig(const QString &name, const QJsonObject &config) const
{
    QDir().mkpath(m_workDir);
    QFile f(cfgPath(name));
    // Configs carry server credentials and the local API secret: owner-only.
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(config).toJson(QJsonDocument::Compact));
        f.close();
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
}

QString Engine::checkConfig(const QJsonObject &config, const QString &name) const
{
    writeConfig(name, config);
    QString err;
    const QString res = validateConfig(m_bin, cfgPath(name), &err);
    return res.isEmpty() ? QString() : err;
}

QString Engine::validateConfig(const QString &bin, const QString &path, QString *error)
{
    QProcess p;
    p.start(bin, {QStringLiteral("check"), QStringLiteral("-c"), path});
    if (!p.waitForStarted(2000)) {
        if (error)
            *error = QStringLiteral("не удалось запустить sing-box check");
        return QStringLiteral("spawn");
    }
    if (!p.waitForFinished(8000)) {
        p.kill();
        p.waitForFinished(500);
        if (error)
            *error = QStringLiteral("sing-box check завис");
        return QStringLiteral("timeout");
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        if (error)
            *error = QString::fromUtf8(p.readAllStandardError()).trimmed().left(400);
        return QStringLiteral("invalid");
    }
    return QString();
}

bool Engine::mainRunning() const
{
    return m_main && m_main->state() != QProcess::NotRunning;
}

QString Engine::mainLogTail() const
{
    return m_mainLog.right(600).trimmed();
}

QString Engine::m_tunLogTail() const
{
    return m_tunLog.right(600).trimmed();
}

void Engine::detectTun()
{
#ifdef Q_OS_WIN
    // TUN on Windows needs elevation; if already admin we run sing-box directly,
    // otherwise the tunnel is started through a UAC prompt.
    QFileInfo fi(m_bin);
    m_tunAvailable = fi.exists() && !QStandardPaths::findExecutable(QStringLiteral("powershell")).isEmpty();
    emit tunAvailabilityChanged(m_tunAvailable);
#else
    // Non-blocking: a passworded sudo can take seconds to refuse -n.
    auto *p = new QProcess(this);
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            p->deleteLater();
            m_tunAvailable = false;
            emit tunAvailabilityChanged(false);
        }
    });
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, p](int code, QProcess::ExitStatus st) {
                p->deleteLater();
                m_tunAvailable = st == QProcess::NormalExit && code == 0;
                emit tunAvailabilityChanged(m_tunAvailable);
            });
    p->start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("true")});
#endif
}

bool Engine::startMain(const QJsonObject &config, int clashPort, const QString &secret)
{
    stopMain();
    m_clashPort = clashPort;
    m_secret = secret;
    writeConfig(QStringLiteral("engine.json"), config);
    QString checkErr;
    if (validateConfig(m_bin, cfgPath(QStringLiteral("engine.json")), &checkErr) == QStringLiteral("invalid")) {
        emit engineError(QStringLiteral("Конфиг движка отклонён: %1").arg(checkErr));
        return false;
    }

    m_main = new QProcess(this);
    m_main->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_main, &QProcess::readyReadStandardOutput, this, [this]() {
        m_mainLog += QString::fromUtf8(m_main->readAllStandardOutput());
        if (m_mainLog.size() > 8192)
            m_mainLog = m_mainLog.right(4096);
    });
    connect(m_main, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        if (!m_stoppingMain)
            emit engineError(QStringLiteral("Движок завершился (код %1): %2").arg(code).arg(mainLogTail()));
        emit engineStopped();
    });
    m_main->start(m_bin, {QStringLiteral("run"), QStringLiteral("-c"),
                          QDir(m_workDir).filePath(QStringLiteral("engine.json")),
                          QStringLiteral("-D"), m_workDir});
    if (!m_main->waitForStarted(2500)) {
        emit engineError(QStringLiteral("Не удалось запустить sing-box: %1").arg(m_bin));
        return false;
    }
    m_readyEmitted = false;
    m_readyAttempts = 0;
    m_readyTimer.start();
    return true;
}

void Engine::stopMain()
{
    m_stoppingMain = true;
    m_readyTimer.stop();
    m_wsRetry.stop();
    m_ws.close();
    if (m_main) {
        m_main->disconnect(this);
        if (m_main->state() != QProcess::NotRunning) {
            m_main->terminate();
            if (!m_main->waitForFinished(1200)) {
                m_main->kill();
                m_main->waitForFinished(600);
            }
        }
        m_main->deleteLater();
        m_main = nullptr;
    }
    m_stoppingMain = false;
}

void Engine::pollClashReady()
{
    if (!mainRunning()) {
        m_readyTimer.stop();
        if (!m_readyEmitted)
            emit engineError(QStringLiteral("Движок не запущен: %1").arg(mainLogTail()));
        return;
    }
    if (++m_readyAttempts > 45) {
        m_readyTimer.stop();
        emit engineError(QStringLiteral("Движок не ответил: %1").arg(mainLogTail()));
        return;
    }
    QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/version").arg(m_clashPort)));
    if (!m_secret.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + m_secret.toUtf8());
    req.setTransferTimeout(600);
    QNetworkReply *reply = m_nam.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();
        if (code == 200 && !m_readyEmitted) {
            m_readyEmitted = true;
            m_readyTimer.stop();
            connectTraffic();
            emit engineReady();
        }
    });
}

void Engine::connectTraffic()
{
    m_ws.close();
    const QUrl url(QStringLiteral("ws://127.0.0.1:%1/traffic?token=%2")
                       .arg(m_clashPort)
                       .arg(QString::fromLatin1(QUrl::toPercentEncoding(m_secret))));
    m_ws.open(url);
}

QNetworkReply *Engine::delayTest(const QString &tag, int timeoutMs)
{
    const QString path = QStringLiteral("/proxies/%1/delay?timeout=%2&url=%3")
                             .arg(QString::fromLatin1(QUrl::toPercentEncoding(tag)))
                             .arg(timeoutMs)
                             .arg(QString::fromLatin1(QUrl::toPercentEncoding(defaultDelayUrl())));
    QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(m_clashPort).arg(path)));
    if (!m_secret.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + m_secret.toUtf8());
    req.setTransferTimeout(timeoutMs + 1500);
    return m_api.get(req);
}

QNetworkReply *Engine::selectProxy(const QString &tag, const QString &name)
{
    QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/proxies/%2")
                                 .arg(m_clashPort)
                                 .arg(QString::fromLatin1(QUrl::toPercentEncoding(tag)))));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (!m_secret.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + m_secret.toUtf8());
    req.setTransferTimeout(2500);
    return m_api.put(req, QJsonDocument(QJsonObject{{"name", name}}).toJson(QJsonDocument::Compact));
}

void Engine::startTun(const QJsonObject &config)
{
    stopTun();
    writeConfig(QStringLiteral("tun.json"), config);
    const QString cfgFile = cfgPath(QStringLiteral("tun.json"));
    const QString pidPath = pidFilePath();

    QString checkErr;
    if (!validateConfig(m_bin, cfgFile, &checkErr).isEmpty()) {
        emit tunFailed(QStringLiteral("TUN-конфиг отклонён: %1").arg(checkErr));
        return;
    }

    m_tunStarting = true;
    m_tunLog.clear();

#ifdef Q_OS_WIN
    if (processElevated()) {
        m_tunDirect = true;
        QFile::remove(pidPath);
        m_tun = new QProcess(this);
        m_tun->setProcessChannelMode(QProcess::MergedChannels);
        connect(m_tun, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
            if (m_stoppingTun)
                return;
            if (!m_tunStarting && m_tunRunningFlag) {
                m_tunRunningFlag = false;
                emit tunFailed(QStringLiteral("TUN-процесс завершился (код %1): %2")
                                   .arg(code).arg(m_tunLogTail()));
                emit tunStopped();
            }
        });
        connect(m_tun, &QProcess::readyReadStandardOutput, this, [this]() {
            m_tunLog += QString::fromUtf8(m_tun->readAllStandardOutput());
            if (m_tunLog.size() > 4096)
                m_tunLog = m_tunLog.right(2048);
        });
        m_tun->start(m_bin, {QStringLiteral("run"), QStringLiteral("-c"), cfgFile,
                             QStringLiteral("-D"), m_workDir});
        if (!m_tun->waitForStarted(2000)) {
            m_tunStarting = false;
            delete m_tun;
            m_tun = nullptr;
            m_tunDirect = false;
            emit tunFailed(QStringLiteral("Не удалось запустить sing-box.exe"));
            return;
        }
    } else {
        m_tunDirect = false;
        QFile::remove(pidPath);
        // Start-Process -ArgumentList joins items verbatim, so any path with a
        // space has to carry its own double quotes.
        auto psArg = [](const QString &s) {
            QString v = s;
            v.replace('"', QStringLiteral("\\\""));
            return QStringLiteral("'\"%1\"'").arg(v);
        };
        const QString cmd = QStringLiteral(
            "$p = Start-Process -FilePath %1 -ArgumentList 'run','-c',%2,'-D',%3 "
            "-Verb RunAs -WindowStyle Hidden -PassThru; Set-Content -Path %4 -Value $p.Id")
                                .arg(psQuote(m_bin), psArg(cfgFile), psArg(m_workDir),
                                     psQuote(pidPath));
        m_tun = new QProcess(this);
        m_tun->setProcessChannelMode(QProcess::MergedChannels);
        connect(m_tun, &QProcess::readyReadStandardOutput, this, [this]() {
            m_tunLog += QString::fromUtf8(m_tun->readAllStandardOutput());
            if (m_tunLog.size() > 4096)
                m_tunLog = m_tunLog.right(2048);
        });
        m_tun->start(QStringLiteral("powershell"),
                     {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"),
                      QStringLiteral("Bypass"), QStringLiteral("-Command"), cmd});
        if (!m_tun->waitForStarted(2500)) {
            m_tunStarting = false;
            delete m_tun;
            m_tun = nullptr;
            emit tunFailed(QStringLiteral("Не удалось запустить PowerShell"));
            return;
        }
    }
#else
    m_tunDirect = false;
    {
        // Stale tunnel from a previous run: read the pid locally, unlink the
        // file so the new child can write it, then signal the old pid off the
        // event loop.
        QFile pf(pidPath);
        if (pf.open(QIODevice::ReadOnly)) {
            const QString oldPid = QString::fromUtf8(pf.readAll()).trimmed();
            pf.close();
            if (!oldPid.isEmpty() && oldPid.toLongLong() > 1)
                runDetached(QStringLiteral("sudo"),
                            {QStringLiteral("-n"), QStringLiteral("kill"), oldPid});
        }
        QFile::remove(pidPath);
    }

    const QString script = QStringLiteral("echo $$ > %1; exec %2 run -c %3 -D %4")
                               .arg(shQuote(pidPath), shQuote(m_bin), shQuote(cfgFile),
                                    shQuote(m_workDir));
    m_tun = new QProcess(this);
    m_tun->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_tun, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        if (m_stoppingTun)
            return;
        if (!m_tunStarting && m_tunRunningFlag) {
            m_tunRunningFlag = false;
            emit tunFailed(QStringLiteral("TUN-процесс завершился (код %1): %2")
                               .arg(code).arg(m_tunLogTail()));
            emit tunStopped();
        }
    });
    connect(m_tun, &QProcess::readyReadStandardOutput, this, [this]() {
        m_tunLog += QString::fromUtf8(m_tun->readAllStandardOutput());
        if (m_tunLog.size() > 4096)
            m_tunLog = m_tunLog.right(2048);
    });
    m_tun->start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("sh"),
                                           QStringLiteral("-c"), script});
    if (!m_tun->waitForStarted(1500)) {
        m_tunStarting = false;
        delete m_tun;
        m_tun = nullptr;
        emit tunFailed(QStringLiteral("sudo недоступен"));
        return;
    }
#endif
    m_tunAttempts = 0;
    m_tunTimer.start();
}

void Engine::stopTun()
{
    m_tunTimer.stop();
    if (!m_tun) {
        m_tunRunningFlag = false;
        m_tunStarting = false;
        return;
    }
    const bool wasActive = m_tunRunningFlag || m_tunStarting;
    m_stoppingTun = true;
    m_tunRunningFlag = false;
    m_tunStarting = false;
    m_tun->disconnect(this);
    const QString pidPath = pidFilePath();
    QFile pf(pidPath);
    QString pid;
    if (pf.open(QIODevice::ReadOnly)) {
        pid = QString::fromUtf8(pf.readAll()).trimmed();
        pf.close();
    }

#ifdef Q_OS_WIN
    if (m_tunDirect) {
        if (m_tun->state() != QProcess::NotRunning) {
            m_tun->terminate();
            if (!m_tun->waitForFinished(1200)) {
                m_tun->kill();
                m_tun->waitForFinished(800);
            }
        }
    } else {
        if (!pid.isEmpty() && pid.toLongLong() > 1) {
            const QString inner = QStringLiteral(
                "Start-Process powershell -Verb RunAs -WindowStyle Hidden -ArgumentList "
                "'-NoProfile','-Command','Stop-Process -Id %1 -Force -ErrorAction SilentlyContinue'")
                                      .arg(pid);
            runDetached(QStringLiteral("powershell"),
                        {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"),
                         QStringLiteral("Bypass"), QStringLiteral("-Command"), inner});
        }
        if (m_tun->state() != QProcess::NotRunning) {
            m_tun->terminate();
            if (!m_tun->waitForFinished(800))
                m_tun->kill();
        }
        QFile::remove(pidPath);
    }
    m_tunDirect = false;
#else
    if (!pid.isEmpty() && pid.toLongLong() > 1) {
        // Detached: sudo must not stall the UI thread while the elevated
        // sing-box shuts down.
        runDetached(QStringLiteral("sudo"),
                    {QStringLiteral("-n"), QStringLiteral("kill"), pid});
        runDetached(QStringLiteral("sh"),
                    {QStringLiteral("-c"),
                     QStringLiteral("sleep 1; sudo -n kill -9 %1 2>/dev/null; true").arg(pid)});
    }
    if (m_tun->state() != QProcess::NotRunning) {
        m_tun->terminate();
        if (!m_tun->waitForFinished(250)) {
            m_tun->kill();
            m_tun->waitForFinished(100);
        }
    }
    QFile::remove(pidPath);
#endif
    m_tun->deleteLater();
    m_tun = nullptr;
    m_stoppingTun = false;
    if (wasActive)
        emit tunStopped();
}

void Engine::onTunTick()
{
    if (!m_tunStarting)
        return;
    if (interfaceExists() && m_tun && m_tun->state() != QProcess::NotRunning) {
        m_tunTimer.stop();
        m_tunStarting = false;
        m_tunRunningFlag = true;
        emit tunStarted();
        return;
    }
    const bool dead = !m_tun || m_tun->state() == QProcess::NotRunning;
    if (dead || ++m_tunAttempts > 80) {
        m_tunTimer.stop();
        m_tunStarting = false;
        const QString tail = m_tunLogTail();
        const QString msg = dead
            ? (tail.isEmpty() ? QStringLiteral("TUN-процесс не запустился") : tail)
            : QStringLiteral("TUN-интерфейс не появился: %1").arg(tail);
        if (m_tun) {
            m_tun->disconnect(this);
            if (m_tun->state() != QProcess::NotRunning) {
                m_tun->kill();
                m_tun->waitForFinished(500);
            }
            m_tun->deleteLater();
            m_tun = nullptr;
        }
        m_tunDirect = false;
        emit tunFailed(msg);
    }
}

bool Engine::tunRunning() const
{
    return m_tunRunningFlag;
}

bool Engine::tunBytes(quint64 &rx, quint64 &tx) const
{
#ifdef Q_OS_WIN
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table)
        return false;
    bool found = false;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        if (QString::fromWCharArray(table->Table[i].Alias) == kInterface) {
            rx = table->Table[i].InOctets;
            tx = table->Table[i].OutOctets;
            found = true;
            break;
        }
    }
    FreeMibTable(table);
    return found;
#else
    QFile r(QStringLiteral("/sys/class/net/%1/statistics/rx_bytes").arg(kInterface));
    QFile t(QStringLiteral("/sys/class/net/%1/statistics/tx_bytes").arg(kInterface));
    if (!r.open(QIODevice::ReadOnly) || !t.open(QIODevice::ReadOnly))
        return false;
    rx = r.readAll().trimmed().toULongLong();
    tx = t.readAll().trimmed().toULongLong();
    return true;
#endif
}

void Engine::probeExitIp(int socksPort)
{
    auto *sock = new QTcpSocket(this);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    auto buf = QSharedPointer<QByteArray>::create();
    auto state = QSharedPointer<int>::create(0);
    auto done = QSharedPointer<bool>::create(false);
    static const QRegularExpression ipRe(ipRegex());

    auto finish = [this, sock, timer, done](bool ok, const QString &ip) {
        if (*done)
            return;
        *done = true;
        sock->abort();
        timer->stop();
        sock->deleteLater();
        timer->deleteLater();
        emit probeFinished(ok, ip);
    };

    timer->setInterval(7000);
    connect(timer, &QTimer::timeout, this, [finish]() { finish(false, {}); });
    connect(sock, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) {
        finish(false, {});
    });
    connect(sock, &QTcpSocket::readyRead, this, [this, sock, buf, state, finish]() {
        buf->append(sock->readAll());
        auto sendConnect = [sock]() {
            const QByteArray host = "api.ipify.org";
            QByteArray req;
            req.append('\x05').append('\x01').append('\x00').append('\x03');
            req.append(static_cast<char>(host.size()));
            req.append(host);
            req.append('\x00').append('\x50');
            sock->write(req);
        };
        if (*state == 0) {
            if (buf->size() < 2)
                return;
            const bool ok = static_cast<quint8>(buf->at(0)) == 5
                            && static_cast<quint8>(buf->at(1)) == 0;
            if (!ok) {
                finish(false, {});
                return;
            }
            buf->clear();
            *state = 1;
            sendConnect();
        }
        if (*state == 1) {
            if (buf->size() < 4)
                return;
            const int atyp = static_cast<quint8>(buf->at(3));
            int need = 0;
            if (atyp == 1)
                need = 10;
            else if (atyp == 3)
                need = 5 + static_cast<quint8>(buf->at(4)) + 2;
            else if (atyp == 4)
                need = 22;
            else {
                finish(false, {});
                return;
            }
            if (buf->size() < need)
                return;
            if (static_cast<quint8>(buf->at(1)) != 0) {
                finish(false, {});
                return;
            }
            buf->clear();
            *state = 2;
            sock->write("GET / HTTP/1.0\r\nHost: api.ipify.org\r\nUser-Agent: zuby-vpn\r\nConnection: close\r\n\r\n");
        }
        if (*state == 2) {
            const int sep = buf->indexOf("\r\n\r\n");
            if (sep >= 0) {
                const QByteArray body = buf->mid(sep + 4).trimmed();
                if (!body.isEmpty() && ipRe.match(QString::fromLatin1(body)).hasMatch())
                    finish(true, QString::fromLatin1(body));
            }
        }
    });
    connect(sock, &QTcpSocket::disconnected, this, [buf, state, finish]() {
        if (*state == 2) {
            const int sep = buf->indexOf("\r\n\r\n");
            if (sep >= 0) {
                const QString body = QString::fromLatin1(buf->mid(sep + 4).trimmed());
                if (!body.isEmpty() && ipRe.match(body).hasMatch()) {
                    finish(true, body);
                    return;
                }
            }
        }
        finish(false, {});
    });
    timer->start();
    sock->connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(socksPort));
    sock->write(QByteArray::fromHex("050100"));
}
