#include "appcontroller.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QHostAddress>
#include <QQuickWindow>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <algorithm>

namespace {

const int kClashPort = 19091;
const int kMixedPort = 2080;
const qint64 kSubMaxAgeSec = 6 * 3600;
const qint64 kFeedMaxAgeSec = 5 * 60;
const int kSubCheckIntervalMs = 2 * 60 * 1000;
const QString kSeedSubId = QStringLiteral("builtin-seed");
const QString kFeedSubId = QStringLiteral("builtin-feed");
const QString kFeedUrl = QStringLiteral("https://raw.githubusercontent.com/morphhPython/zuby-vpn/main/feed/servers.txt");
const qint64 kRecoveryWindowSec = 90;
const int kMaxRecoveryAttempts = 3;
const int kHealthIntervalMs = 10000;

QString sha1hex(const QString &s)
{
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QStringList parseSubBody(const QString &body)
{
    static const QStringList schemes = {
        QStringLiteral("vless://"), QStringLiteral("vmess://"), QStringLiteral("trojan://"),
        QStringLiteral("ss://"),    QStringLiteral("hy2://"),   QStringLiteral("hysteria2://"),
        QStringLiteral("tuic://")};
    QStringList out;
    QSet<QString> seen;
    auto collect = [&](const QString &text) {
        const QStringList lines = text.split('\n');
        for (QString line : lines) {
            line = line.trimmed();
            if (line.startsWith(QChar(0xFEFF)))
                line = line.mid(1);
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            for (const QString &sc : schemes) {
                if (line.startsWith(sc, Qt::CaseInsensitive)) {
                    if (!seen.contains(line)) {
                        seen.insert(line);
                        out.append(line);
                    }
                    break;
                }
            }
        }
    };
    collect(body);
    if (out.isEmpty()) {
        QString compact = body;
        compact.remove(QRegularExpression(QStringLiteral("\\s+")));
        if (compact.size() > 16) {
            QByteArray s = compact.toLatin1();
            s.replace('-', '+');
            s.replace('_', '/');
            while (s.size() % 4 != 0)
                s.append('=');
            const QString decoded = QString::fromUtf8(QByteArray::fromBase64(s));
            if (decoded.contains("://"))
                collect(decoded);
        }
    }
    return out;
}


} // namespace

AppController::AppController(const QString &configDir, QObject *parent)
    : QObject(parent), m_configDir(configDir)
{
    QDir().mkpath(m_configDir);
    QDir().mkpath(m_configDir + QStringLiteral("/cache"));
    QDir().mkpath(m_configDir + QStringLiteral("/engine"));

    m_model = new ServerModel(this);
    m_filter = new ServerFilterModel(this);
    m_filter->setSourceModel(m_model);

    loadSettings();

    provisionLocalEndpoint();
    m_opts.fragment = m_fragmentEnabled;
    m_opts.mux = m_muxEnabled;

    m_binPath = qEnvironmentVariable("ZUBY_SINGBOX");
    if (m_binPath.isEmpty() || !QFile::exists(m_binPath))
        m_binPath = QCoreApplication::applicationDirPath() + QStringLiteral("/bin/sing-box");
    if (!QFile::exists(m_binPath)) {
        const QString installed = m_configDir + QStringLiteral("/bin/sing-box");
        if (QFile::exists(installed))
            m_binPath = installed;
    }

    m_engine = new Engine(m_binPath, m_configDir + QStringLiteral("/engine"), this);
    m_engine->detectTun();
    m_tunAvailable = m_engine->tunAvailable();

    connect(m_engine, &Engine::engineReady, this, &AppController::onEngineReady);
    connect(m_engine, &Engine::engineError, this, &AppController::onEngineError);
    connect(m_engine, &Engine::tunStarted, this, &AppController::onTunStarted);
    connect(m_engine, &Engine::tunFailed, this, &AppController::onTunFailed);
    connect(m_engine, &Engine::tunAvailabilityChanged, this, [this](bool ok) {
        m_tunAvailable = ok;
        emit tunAvailableChanged();
    });
    connect(m_engine, &Engine::traffic, this, [this](quint64 up, quint64 down) {
        if (m_state != 2 || m_mode != 2)
            return;
        m_upSpeed = static_cast<qreal>(up);
        m_downSpeed = static_cast<qreal>(down);
        m_totalUp += up;
        m_totalDown += down;
        emit trafficChanged();
    });
    connect(m_engine, &Engine::probeFinished, this, [this](bool ok, const QString &ip) {
        if (ok && m_state == 2) {
            m_exitIp = ip;
            emit exitIpChanged();
        }
    });

    m_trafficTimer.setInterval(1000);
    connect(&m_trafficTimer, &QTimer::timeout, this, &AppController::tickTraffic);
    m_trafficTimer.start();

    m_healthTimer.setInterval(kHealthIntervalMs);
    connect(&m_healthTimer, &QTimer::timeout, this, &AppController::onHealthTick);

    // The live feed is refreshed in the background while the app is open:
    // check every 5 min, fetch when older than kFeedMaxAgeSec, apply safely.
    m_subTimer.setInterval(kSubCheckIntervalMs);
    connect(&m_subTimer, &QTimer::timeout, this, [this]() {
        if (m_fetching == 0 && m_state != 1 && m_state != 3)
            fetchSubs(false);
    });
    m_subTimer.start();

    rebuildEntries();

    // Kick off the engine if we already have cached configs; otherwise download subs.
    if (m_model->rowCount() > 0) {
        startEngine();
    }
    // Refresh missing or stale subscriptions (also covers the empty-cache case).
    QTimer::singleShot(0, this, [this]() {
        if (m_model->rowCount() == 0) {
            if (m_subs.isEmpty())
                ensureDefaultSubs();
            fetchSubs(true);
        } else {
            fetchSubs(false);
        }
    });
}

AppController::~AppController()
{
    if (m_engine) {
        m_engine->stopTun();
        m_engine->stopMain();
    }
}

void AppController::ensureDefaultSubs()
{
    auto addSeed = [&]() {
        if (!m_subs.isEmpty() && m_subs.first().id == kSeedSubId)
            return;
        for (const Sub &s : std::as_const(m_subs))
            if (s.id == kSeedSubId)
                return;
        Sub seed;
        seed.id = kSeedSubId;
        seed.title = QStringLiteral("Встроенный набор · проверенные серверы");
        seed.url = QStringLiteral("qrc:///assets/seed_servers.txt");
        seed.enabled = true;
        seed.builtin = true;
        m_subs.prepend(seed);
    };
    addSeed();

    auto addFeed = [&]() {
        for (const Sub &s : std::as_const(m_subs))
            if (s.id == kFeedSubId)
                return;
        Sub feed;
        feed.id = kFeedSubId;
        feed.title = QStringLiteral("Живая лента · свежие серверы");
        feed.url = kFeedUrl;
        feed.enabled = true;
        feed.builtin = true;
        const int pos = (!m_subs.isEmpty() && m_subs.first().id == kSeedSubId) ? 1 : 0;
        m_subs.insert(pos, feed);
    };
    addFeed();

    const QString base = QStringLiteral("https://raw.githubusercontent.com/igareck/vpn-configs-for-russia/main/");
    auto add = [&](const QString &title, const QString &file) {
        const QString url = base + file;
        const QString id = QStringLiteral("builtin-") + sha1hex(url).left(8);
        for (const Sub &s : std::as_const(m_subs))
            if (s.id == id)
                return;
        Sub s;
        s.url = url;
        s.id = id;
        s.title = title;
        s.enabled = true;
        s.builtin = true;
        m_subs.append(s);
    };
    add(QStringLiteral("Белые списки · Reality"),
        QStringLiteral("Vless-Reality-White-Lists-Rus-Mobile.txt"));
    add(QStringLiteral("Чёрные списки · VLESS"), QStringLiteral("BLACK_VLESS_RUS.txt"));
    add(QStringLiteral("Чёрные списки · VLESS mobile"), QStringLiteral("BLACK_VLESS_RUS_mobile.txt"));
    add(QStringLiteral("Чёрные списки · VMess"), QStringLiteral("BLACK_SS%2BAll_RUS.txt"));
    add(QStringLiteral("Чёрные списки · SS"), QStringLiteral("BLACK_SS_WEAK_DPI_RUS.txt"));
    updateSubsProperty();
}

void AppController::loadSettings()
{
    m_subs.clear();
    QFile f(m_configDir + QStringLiteral("/settings.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        m_selectedRaw = o.value("selectedRaw").toString();
        m_autoSelect = o.value("autoSelect").toBool(true);
        m_tunEnabled = o.value("tunEnabled").toBool(true);
        m_fragmentEnabled = o.value("fragmentEnabled").toBool(false);
        m_muxEnabled = o.value("muxEnabled").toBool(false);
        for (const QJsonValue &v : o.value("subscriptions").toArray()) {
            const QJsonObject so = v.toObject();
            Sub s;
            s.id = so.value("id").toString();
            s.title = so.value("title").toString();
            s.url = so.value("url").toString();
            s.enabled = so.value("enabled").toBool(true);
            s.builtin = so.value("builtin").toBool(false);
            s.updatedAt = static_cast<qint64>(so.value("updatedAt").toDouble());
            if (!s.id.isEmpty() && !s.url.isEmpty())
                m_subs.append(s);
        }
    }
    ensureDefaultSubs(); // also injects the bundled seed set on older installs
    updateSubsProperty();
}

void AppController::saveSettings()
{
    QJsonArray subs;
    for (const Sub &s : m_subs) {
        subs.append(QJsonObject{{"id", s.id}, {"title", s.title}, {"url", s.url},
                                {"enabled", s.enabled}, {"builtin", s.builtin},
                                {"updatedAt", static_cast<double>(s.updatedAt)}});
    }
    const QJsonObject o{{"selectedRaw", m_selectedRaw},
                        {"autoSelect", m_autoSelect},
                        {"tunEnabled", m_tunEnabled},
                        {"fragmentEnabled", m_fragmentEnabled},
                        {"muxEnabled", m_muxEnabled},
                        {"subscriptions", subs}};
    QFile f(m_configDir + QStringLiteral("/settings.json"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
}

void AppController::updateSubsProperty()
{
    QVariantList list;
    for (const Sub &s : m_subs) {
        list.append(QVariantMap{{"id", s.id},
                                {"title", s.title},
                                {"url", s.url},
                                {"enabled", s.enabled},
                                {"builtin", s.builtin},
                                {"status", s.status.isEmpty() ? QStringLiteral("idle") : s.status},
                                {"error", s.error},
                                {"count", m_subCounts.value(s.id, 0)},
                                {"updatedAt", static_cast<double>(s.updatedAt)}});
    }
    m_subscriptions = list;
    emit subscriptionsChanged();
}

QString AppController::cachePath(const Sub &sub) const
{
    return m_configDir + QStringLiteral("/cache/") + sha1hex(sub.url).left(20) + QStringLiteral(".txt");
}

void AppController::readSubCache(const Sub &sub, QStringList *outUris) const
{
    // The bundled seed set ships inside the qrc so a fresh install has live
    // servers even when every subscription host is unreachable.
    const QString path = sub.id == kSeedSubId ? QStringLiteral(":/assets/seed_servers.txt")
                                             : cachePath(sub);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QStringList uris = parseSubBody(QString::fromUtf8(f.readAll()));
    if (outUris)
        *outUris = uris;
}

void AppController::rebuildEntries()
{
    QVector<ServerEntry> entries;
    QSet<QString> seen;
    m_subCounts.clear();
    for (const Sub &s : m_subs) {
        QStringList uris;
        readSubCache(s, &uris);
        m_subCounts.insert(s.id, uris.size());
        if (!s.enabled)
            continue;
        for (const QString &raw : uris) {
            if (seen.contains(raw) || m_badRaws.contains(raw))
                continue;
            ParsedConfig pc = parseConfigUri(raw);
            if (!pc.ok)
                continue;
            seen.insert(raw);
            ServerEntry e;
            e.raw = raw;
            e.sourceId = s.id;
            e.sourceTitle = s.title;
            e.cfg = pc;
            entries.append(e);
        }
    }
    m_model->setEntries(entries);
    m_topServers.clear();
    emit topServersChanged();
    int row = m_selectedRaw.isEmpty() ? -1 : m_model->rowForRaw(m_selectedRaw);
    if (row < 0 && !entries.isEmpty())
        row = 0;
    m_currentRow = row;
    m_model->setSelectedRow(row);
    emit currentChanged();
    emit currentPingChanged();
    emit countsChanged();
    updateSubsProperty();
}

void AppController::setState(int s)
{
    if (m_state == s)
        return;
    m_state = s;
    emit stateChanged();
}

void AppController::setMode(int m)
{
    if (m_mode == m)
        return;
    m_mode = m;
    emit modeChanged();
}

void AppController::setError(const QString &text)
{
    m_lastError = text;
    emit lastErrorChanged();
}

QString AppController::currentTitle() const
{
    const ServerEntry *e = m_model->entryAt(m_currentRow);
    return e ? e->cfg.title : QStringLiteral("Сервер не выбран");
}

QString AppController::currentFlag() const
{
    const ServerEntry *e = m_model->entryAt(m_currentRow);
    return e ? e->cfg.flag : QString();
}

QString AppController::currentHostPort() const
{
    const ServerEntry *e = m_model->entryAt(m_currentRow);
    return e ? QStringLiteral("%1:%2").arg(e->cfg.host).arg(e->cfg.port) : QString();
}

QString AppController::currentScheme() const
{
    const ServerEntry *e = m_model->entryAt(m_currentRow);
    return e ? schemeLabel(e->cfg.scheme) : QString();
}

int AppController::currentPingMs() const
{
    return m_currentRow >= 0 ? m_model->pingAt(m_currentRow) : -1;
}

int AppController::currentPingState() const
{
    return m_currentRow >= 0 ? m_model->pingStateAt(m_currentRow) : 0;
}

qreal AppController::pingProgress() const
{
    const int total = m_model->rowCount();
    return total > 0 ? static_cast<qreal>(m_checkedCount) / total : 0.0;
}

void AppController::provisionLocalEndpoint()
{
    // Prefer the well-known ports so manual proxy setups keep working; fall
    // back to any free loopback port when something else holds them.
    m_opts.mixedPort = pickPort(kMixedPort);
    m_opts.clashPort = pickPort(m_opts.mixedPort == kClashPort ? kClashPort + 1 : kClashPort);
    // Loopback-only control API: a per-run random secret, not a fixed string.
    m_opts.secret = QStringLiteral("%1%2")
                        .arg(QRandomGenerator::global()->generate64(), 16, 16, QLatin1Char('0'))
                        .arg(QRandomGenerator::global()->generate64(), 16, 16, QLatin1Char('0'));
}

int AppController::pickPort(int preferred) const
{
    {
        QTcpServer probe;
        if (probe.listen(QHostAddress::LocalHost, static_cast<quint16>(preferred)))
            return preferred;
    }
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0))
        return preferred;
    const int port = probe.serverPort();
    probe.close();
    return port;
}

void AppController::startEngine()
{
    if (m_model->rowCount() == 0)
        return;
    m_engineReady = false;
    emit engineReadyChanged();

    // One malformed outbound rejects the whole sing-box config. Validate up
    // front and drop the offending entries one by one instead of leaving the
    // user without a VPN.
    for (int attempt = 0; attempt < 64; ++attempt) {
        const QJsonObject cfg = buildEngineConfig(m_model->entries(), m_opts);
        const QString err = m_engine->checkConfig(cfg, QStringLiteral("engine.json"));
        if (err.isEmpty()) {
            m_engine->startMain(cfg, m_opts.clashPort, m_opts.secret);
            return;
        }
        // sing-box reports the offending outbound as "outbound[N]".
        static const QRegularExpression idxRe(QStringLiteral("outbound\\[(\\d+)\\]"));
        const QRegularExpressionMatch m = idxRe.match(err);
        const int idx = m.hasMatch() ? m.captured(1).toInt() : -1;
        if (idx < 0 || idx >= m_model->rowCount()) {
            setError(QStringLiteral("Движок отклонил конфиг: %1").arg(err.left(200)));
            break;
        }
        const ServerEntry *e = m_model->entryAt(idx);
        if (!e)
            break;
        m_badRaws.insert(e->raw);
        rebuildEntries();
    }
}

void AppController::onEngineReady()
{
    m_engineReady = true;
    emit engineReadyChanged();
    if (m_currentRow >= 0)
        applySelector(m_currentRow);
    pingAll();
}

void AppController::onEngineError(const QString &msg)
{
    m_engineReady = false;
    emit engineReadyChanged();
    setError(msg);
    emit toast(msg);
    if (m_state == 2 || m_state == 1) {
        m_disconnecting = true;
        m_engine->stopTun();
        m_disconnecting = false;
        disarmHealthWatch();
        setMode(0);
        setState(0);
    }
    if (m_recovering || !m_autoSelect || m_model->rowCount() == 0)
        return;
    // Self-heal: engine died (crash, rejected config, clash timeout) - bring
    // it back and reconnect once the fresh ping pass picks a server.
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (now - m_recoveryWindowStart > kRecoveryWindowSec) {
        m_recoveryWindowStart = now;
        m_recoveryCount = 0;
    }
    if (m_recoveryCount >= kMaxRecoveryAttempts)
        return;
    ++m_recoveryCount;
    m_recovering = true;
    m_connectWhenReady = true;
    emit toast(QStringLiteral("Движок упал — перезапускаю…"));
    QTimer::singleShot(1500, this, [this]() {
        m_recovering = false;
        startEngine();
    });
}

void AppController::applySelector(int row)
{
    const ServerEntry *e = m_model->entryAt(row);
    if (!e || !m_engineReady)
        return;
    QNetworkReply *r = m_engine->selectProxy(QStringLiteral("PROXY"), QStringLiteral("s%1").arg(row));
    connect(r, &QNetworkReply::finished, r, &QObject::deleteLater);
}

void AppController::restartEngineForOptions()
{
    m_opts.fragment = m_fragmentEnabled;
    m_opts.mux = m_muxEnabled;
    if (m_model->rowCount() == 0)
        return;
    startEngine();
    if (m_state == 2 && m_mode == 1)
        restartTun();
}

// ---------------------------------------------------------------- settings

void AppController::setAutoSelect(bool v)
{
    if (m_autoSelect == v)
        return;
    m_autoSelect = v;
    saveSettings();
    emit settingsChanged();
    if (v) {
        if (m_pingActive)
            return;
        if (m_bestRow >= 0 && m_bestRow != m_currentRow)
            selectRow(m_bestRow, false);
        else if (m_checkedCount == 0)
            pingAll();
    }
}

void AppController::setTunEnabled(bool v)
{
    if (m_tunEnabled == v)
        return;
    m_tunEnabled = v;
    saveSettings();
    emit settingsChanged();
}

void AppController::setFragmentEnabled(bool v)
{
    if (m_fragmentEnabled == v)
        return;
    m_fragmentEnabled = v;
    saveSettings();
    emit settingsChanged();
    restartEngineForOptions();
}

void AppController::setMuxEnabled(bool v)
{
    if (m_muxEnabled == v)
        return;
    m_muxEnabled = v;
    saveSettings();
    emit settingsChanged();
    restartEngineForOptions();
}

// ---------------------------------------------------------------- ping pipeline

void AppController::setPing(int row, int state, int ms)
{
    m_model->setPing(row, state, ms);
    if (row == m_currentRow) {
        emit currentPingChanged();
        emit currentChanged();
    }
    rebuildTop();
}

void AppController::rebuildTop()
{
    QVector<int> rows;
    for (int i = 0; i < m_model->rowCount(); ++i) {
        if (m_model->pingStateAt(i) == ServerModel::Ok && m_model->pingAt(i) > 0)
            rows.append(i);
    }
    std::sort(rows.begin(), rows.end(),
              [this](int a, int b) { return m_model->pingAt(a) < m_model->pingAt(b); });
    const int n = qMin(4, rows.size());
    QVariantList top;
    for (int k = 0; k < n; ++k) {
        const int r = rows.at(k);
        const ServerEntry *e = m_model->entryAt(r);
        if (!e)
            continue;
        top.append(QVariantMap{{"row", r}, {"title", e->cfg.title}, {"flag", e->cfg.flag},
                               {"host", e->cfg.host}, {"port", e->cfg.port},
                               {"scheme", schemeLabel(e->cfg.scheme)},
                               {"ping", m_model->pingAt(r)}, {"selected", r == m_currentRow}});
    }
    m_topServers = top;
    emit topServersChanged();
}

void AppController::abortPings()
{
    for (auto &sock : std::as_const(m_tcpSockets)) {
        if (sock) {
            sock->disconnect(this);
            sock->abort();
            sock->deleteLater();
        }
    }
    m_tcpSockets.clear();
    m_tcpQueue.clear();
    m_tcpActive = 0;
    for (const auto &r : std::as_const(m_delayReplies)) {
        if (r) {
            r->disconnect(this);
            r->abort();
            r->deleteLater();
        }
    }
    m_delayReplies.clear();
    m_delayQueue.clear();
    m_delayActive = 0;
    m_delayTotalOutstanding = 0;
}

void AppController::pingAll()
{
    if (!m_engineReady) {
        emit toast(QStringLiteral("Движок ещё не готов"));
        return;
    }
    const int rows = m_model->rowCount();
    if (rows == 0)
        return;

    abortPings();
    ++m_pingGen;
    m_pingActive = true;
    m_checkedCount = 0;
    m_aliveCount = 0;
    m_bestRow = -1;
    m_bestMs = 1 << 30;
    m_endpointRows.clear();
    m_model->resetPings();
    emit pingStatusChanged();
    emit countsChanged();
    emit currentPingChanged();

    // While the TUN interface is up, every QTcpSocket from this process is
    // routed into the tunnel itself, so a TCP port probe measures the active
    // server round-trip instead of the candidate. Skip it and let clash's
    // /delay endpoint (which tests from inside the engine) do the work.
    const bool tunUp = m_state == 2 && m_mode == 1;
    for (int i = 0; i < rows; ++i) {
        const ServerEntry *e = m_model->entryAt(i);
        if (!e)
            continue;
        if (tunUp) {
            m_delayQueue.enqueue(PendingDelay{QStringLiteral("s%1").arg(i), i, m_pingGen});
            ++m_delayTotalOutstanding;
            continue;
        }
        const QString key = e->cfg.host + QStringLiteral("|") + QString::number(e->cfg.port);
        m_endpointRows[key].append(i);
    }
    if (tunUp) {
        pumpDelay();
        return;
    }
    for (auto it = m_endpointRows.constBegin(); it != m_endpointRows.constEnd(); ++it)
        m_tcpQueue.enqueue(it.key());
    pumpTcp();
}

void AppController::startTcpCheck(const QString &key, int gen)
{
    const int sep = key.lastIndexOf('|');
    if (sep <= 0) {
        finishEndpoint(key, false, gen);
        return;
    }
    const QString host = key.left(sep);
    const int port = key.mid(sep + 1).toInt();

    ++m_tcpActive;
    auto *sock = new QTcpSocket(this);
    m_tcpSockets.insert(key, sock);
    auto *timer = new QTimer(sock);
    timer->setSingleShot(true);
    auto done = QSharedPointer<bool>::create(false);

    for (int row : m_endpointRows.value(key))
        setPing(row, ServerModel::Checking, -1);

    auto finish = [this, key, gen, sock, timer, done](bool reachable) {
        if (*done)
            return;
        *done = true;
        timer->stop();
        if (gen != m_pingGen) {
            sock->deleteLater();
            return;
        }
        m_tcpSockets.remove(key);
        --m_tcpActive;
        sock->disconnect(this);
        sock->abort();
        sock->deleteLater();
        finishEndpoint(key, reachable, gen);
    };
    connect(sock, &QTcpSocket::connected, this, [finish]() { finish(true); });
    connect(sock, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(false); });
    connect(timer, &QTimer::timeout, this, [finish, sock]() {
        sock->abort();
        finish(false);
    });
    timer->start(900);
    sock->connectToHost(host, static_cast<quint16>(port));
}

void AppController::pumpTcp()
{
    while (m_tcpActive < 128 && !m_tcpQueue.isEmpty()) {
        const QString key = m_tcpQueue.dequeue();
        startTcpCheck(key, m_pingGen);
    }
}

void AppController::finishEndpoint(const QString &key, bool reachable, int gen)
{
    if (gen != m_pingGen)
        return;
    const QVector<int> rows = m_endpointRows.value(key);
    for (int row : rows) {
        if (reachable) {
            m_delayQueue.enqueue(PendingDelay{QStringLiteral("s%1").arg(row), row, gen});
            ++m_delayTotalOutstanding;
        } else {
            setPing(row, ServerModel::Dead, -1);
            ++m_checkedCount;
        }
    }
    if (!rows.isEmpty())
        emit countsChanged();
    pumpTcp();
    pumpDelay();
    checkAllDone();
}

void AppController::pumpDelay()
{
    while (m_delayActive < 32 && !m_delayQueue.isEmpty()) {
        const PendingDelay p = m_delayQueue.dequeue();
        if (p.gen != m_pingGen)
            continue;
        startDelayCheck(p);
    }
}

void AppController::startDelayCheck(const PendingDelay &p)
{
    ++m_delayActive;
    QNetworkReply *reply = m_engine->delayTest(p.tag, 2600);
    m_delayReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, p]() {
        if (p.gen != m_pingGen) {
            reply->deleteLater();
            return;
        }
        --m_delayActive;
        --m_delayTotalOutstanding;
        m_delayReplies.removeAll(reply);
        bool ok = false;
        int ms = -1;
        if (reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            const int d = o.value("delay").toInt(-1);
            if (d > 0) {
                ok = true;
                ms = d;
            }
        }
        reply->deleteLater();
        setPing(p.row, ok ? ServerModel::Ok : ServerModel::Dead, ms);
        ++m_checkedCount;
        if (ok) {
            ++m_aliveCount;
            if (ms < m_bestMs) {
                m_bestMs = ms;
                m_bestRow = p.row;
                if (m_autoSelect && m_state == 0)
                    selectRow(m_bestRow, false);
                else if (m_autoSelect && m_state == 2 && m_currentRow == p.row)
                    emit currentChanged();
            }
            // Current exit died and a fresh ping pass just found a live one:
            // fail over immediately instead of waiting for the whole sweep.
            if (m_seekingAlive && m_state == 2 && m_autoSelect && p.row != m_currentRow) {
                m_seekingAlive = false;
                emit toast(QStringLiteral("Нашёл живой сервер — переключаюсь"));
                selectRow(p.row, false);
            } else if (m_state == 2 && m_autoSelect && m_currentRow >= 0 && m_currentRow != p.row
                       && currentPingState() == ServerModel::Dead) {
                selectRow(p.row, false);
            }
        }
        emit countsChanged();
        pumpDelay();
        if (m_connectWhenReady && m_state == 0 && m_bestRow >= 0) {
            m_connectWhenReady = false;
            connectNow();
            return;
        }
        checkAllDone();
    });
}

void AppController::checkAllDone()
{
    if (!m_pingActive)
        return;
    if (m_tcpActive > 0 || !m_tcpQueue.isEmpty() || m_delayActive > 0 || !m_delayQueue.isEmpty()
        || m_delayTotalOutstanding > 0)
        return;
    m_pingActive = false;
    emit pingStatusChanged();
    if (m_state == 2)
        m_connectWhenReady = false;
    if (m_autoSelect && m_bestRow >= 0 && m_bestRow != m_currentRow
        && (m_state == 0 || m_seekingAlive || currentPingState() == ServerModel::Dead
            || m_connectWhenReady)) {
        m_seekingAlive = false;
        selectRow(m_bestRow, false);
    }
    emit countsChanged();
    emit currentPingChanged();
    if (m_connectWhenReady && m_state == 0 && m_bestRow >= 0) {
        m_connectWhenReady = false;
        connectNow();
    }
}

void AppController::pingOne(int proxyRow)
{
    if (!m_engineReady) {
        emit toast(QStringLiteral("Движок ещё не готов"));
        return;
    }
    const QModelIndex src = m_filter->mapToSource(m_filter->index(proxyRow, 0));
    const int row = src.row();
    const ServerEntry *e = m_model->entryAt(row);
    if (!e)
        return;
    setPing(row, ServerModel::Checking, -1);
    const int gen = m_pingGen;
    QNetworkReply *reply = m_engine->delayTest(QStringLiteral("s%1").arg(row), 2600);
    connect(reply, &QNetworkReply::finished, this, [this, reply, row, gen]() {
        bool ok = false;
        int ms = -1;
        if (reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            const int d = o.value("delay").toInt(-1);
            if (d > 0) {
                ok = true;
                ms = d;
            }
        }
        reply->deleteLater();
        if (gen != m_pingGen)
            return;
        const int wasState = m_model->pingStateAt(row);
        setPing(row, ok ? ServerModel::Ok : ServerModel::Dead, ms);
        if (wasState != ServerModel::Ok && ok)
            ++m_aliveCount;
        emit countsChanged();
    });
}

// ---------------------------------------------------------------- selection / connection

void AppController::selectSourceRow(int row)
{
    selectRow(row, true);
}

void AppController::selectProxyRow(int proxyRow)
{
    const QModelIndex src = m_filter->mapToSource(m_filter->index(proxyRow, 0));
    if (!src.isValid())
        return;
    selectRow(src.row(), true);
}

void AppController::selectRow(int row, bool byUser)
{
    const ServerEntry *e = m_model->entryAt(row);
    if (!e)
        return;
    if (byUser && m_autoSelect) {
        m_autoSelect = false;
        emit settingsChanged();
    }
    if (row == m_currentRow) {
        if (byUser)
            saveSettings();
        return;
    }
    m_model->setSelectedRow(row);
    m_currentRow = row;
    m_selectedRaw = e->raw;
    saveSettings();
    rebuildTop();
    emit currentChanged();
    emit currentPingChanged();
    applySelector(row);
    if (m_state == 2) {
        if (m_mode == 1)
            restartTun();
        else
            probeIp();
    }
}

void AppController::toggleConnection()
{
    if (m_state == 0)
        connectNow();
    else if (m_state == 2 || m_state == 1)
        disconnectNow();
}

void AppController::connectNow()
{
    m_seekingAlive = false;
    if (m_feedPending) {
        m_feedPending = false;
        rebuildEntries();
        m_connectWhenReady = true;
        startEngine();
        emit toast(QStringLiteral("Обновляю список серверов, подключаюсь…"));
        return;
    }
    const ServerEntry *e = m_model->entryAt(m_currentRow);
    if (!e) {
        emit toast(QStringLiteral("Сначала выбери сервер"));
        return;
    }
    if (!m_engineReady) {
        emit toast(QStringLiteral("Движок ещё поднимается"));
        return;
    }
    if (m_autoSelect && m_pingActive && m_bestRow < 0) {
        // No live pick yet: connect to the first server the running ping pass
        // proves alive instead of waiting through the whole list.
        m_connectWhenReady = true;
        emit toast(QStringLiteral("Выбираю лучший сервер, подключаюсь…"));
        return;
    }
    if (m_autoSelect && m_bestRow >= 0 && m_bestRow != m_currentRow)
        selectRow(m_bestRow, false);
    setError(QString());
    setState(1);
    applySelector(m_currentRow);
    if (m_tunEnabled && m_tunAvailable) {
        setMode(1);
        m_pendingTunStart = true;
        m_engine->startTun(buildTunConfig(*e, m_opts));
    } else {
        setMode(2);
        setState(2);
        onConnectedReady();
    }
}

void AppController::disconnectNow()
{
    m_seekingAlive = false;
    m_connectWhenReady = false;
    disarmHealthWatch();
    if (m_state == 0)
        return;
    m_disconnecting = true;
    m_pendingTunStart = false;
    setState(3);
    m_engine->stopTun();
    m_disconnecting = false;
    m_restartingTun = false;
    setMode(0);
    setState(0);
    m_downSpeed = 0;
    m_upSpeed = 0;
    m_totalDown = 0;
    m_totalUp = 0;
    m_haveTrafficBase = false;
    m_exitIp.clear();
    emit trafficChanged();
    emit exitIpChanged();
    if (m_feedPending) {
        m_feedPending = false;
        rebuildEntries();
        startEngine();
    }
    emit toast(QStringLiteral("VPN отключён"));
}

void AppController::onTunStarted()
{
    const bool wasConnecting = m_state == 1;
    const bool wasRestarting = m_restartingTun;
    m_pendingTunStart = false;
    m_restartingTun = false;
    if (wasConnecting) {
        setState(2);
        setMode(1);
        onConnectedReady();
    } else if (wasRestarting && m_state == 2) {
        probeIp();
    }
}

void AppController::onTunFailed(const QString &msg)
{
    m_pendingTunStart = false;
    const bool wasRestarting = m_restartingTun;
    m_restartingTun = false;
    if (m_disconnecting)
        return;
    if (m_state != 1 && m_state != 2)
        return;
    setError(msg);
    if (!msg.isEmpty())
        emit toast(QStringLiteral("TUN не поднялся — перехожу на локальный прокси"));
    m_engine->stopTun();
    setMode(2);
    if (m_state == 1) {
        setState(2);
        armHealthWatch();
    } else if (wasRestarting) {
        onConnectedReady();
    } else {
        probeIp();
    }
}

void AppController::restartTun()
{
    if (m_state != 2 || m_mode != 1)
        return;
    const ServerEntry *e = m_model->entryAt(m_currentRow);
    if (!e)
        return;
    m_restartingTun = true;
    m_engine->stopTun();
    m_engine->startTun(buildTunConfig(*e, m_opts));
}

void AppController::onConnectedReady()
{
    m_haveTrafficBase = false;
    m_downSpeed = 0;
    m_upSpeed = 0;
    m_totalDown = 0;
    m_totalUp = 0;
    m_exitIp.clear();
    emit trafficChanged();
    emit exitIpChanged();
    probeIp();
    armHealthWatch();
    emit toast(m_mode == 1 ? QStringLiteral("Защита включена · TUN-туннель")
                           : QStringLiteral("Защита включена · прокси 127.0.0.1:%1").arg(m_opts.mixedPort));
}

void AppController::armHealthWatch()
{
    m_healthFails = 0;
    m_healthBusy = false;
    if (!m_healthTimer.isActive())
        m_healthTimer.start();
}

void AppController::disarmHealthWatch()
{
    m_healthTimer.stop();
    m_healthBusy = false;
    m_healthFails = 0;
}

void AppController::onHealthTick()
{
    if (m_state != 2 || m_mode == 0 || !m_engineReady || m_healthBusy || m_currentRow < 0)
        return;
    m_healthBusy = true;
    QNetworkReply *reply = m_engine->delayTest(QStringLiteral("s%1").arg(m_currentRow), 4500);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        m_healthBusy = false;
        if (m_state != 2)
            return;
        bool ok = false;
        if (reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            ok = o.value("delay").toInt(-1) > 0;
        }
        if (ok) {
            m_healthFails = 0;
            return;
        }
        // One miss can be a blip; two in a row means the exit is gone.
        if (++m_healthFails >= 2) {
            m_healthFails = 0;
            handleDeadServer();
        }
    });
}

void AppController::handleDeadServer()
{
    const int deadRow = m_currentRow;
    if (deadRow < 0)
        return;
    setPing(deadRow, ServerModel::Dead, -1);
    if (!m_autoSelect) {
        emit toast(QStringLiteral("Текущий сервер не отвечает"));
        return;
    }
    int best = -1;
    int bestMs = 1 << 30;
    for (int i = 0; i < m_model->rowCount(); ++i) {
        if (i == deadRow || m_model->pingStateAt(i) != ServerModel::Ok)
            continue;
        const int ms = m_model->pingAt(i);
        if (ms > 0 && ms < bestMs) {
            bestMs = ms;
            best = i;
        }
    }
    if (best >= 0) {
        emit toast(QStringLiteral("Сервер не отвечает — переключаюсь на резервный"));
        selectRow(best, false);
    } else {
        emit toast(QStringLiteral("Сервер не отвечает — ищу живой"));
        m_seekingAlive = true;
        pingAll();
    }
}

void AppController::tickTraffic()
{
    if (m_state != 2 || m_mode != 1)
        return;
    quint64 rx = 0, tx = 0;
    if (!m_engine->tunBytes(rx, tx))
        return;
    if (!m_haveTrafficBase) {
        m_lastRx = rx;
        m_lastTx = tx;
        m_haveTrafficBase = true;
        return;
    }
    const quint64 dRx = rx >= m_lastRx ? rx - m_lastRx : 0;
    const quint64 dTx = tx >= m_lastTx ? tx - m_lastTx : 0;
    m_lastRx = rx;
    m_lastTx = tx;
    m_downSpeed = static_cast<qreal>(dRx);
    m_upSpeed = static_cast<qreal>(dTx);
    m_totalDown += dRx;
    m_totalUp += dTx;
    emit trafficChanged();
}

void AppController::probeIp()
{
    if (m_state != 2 || !m_engine)
        return;
    m_engine->probeExitIp(m_opts.mixedPort);
}

// ---------------------------------------------------------------- subscriptions

void AppController::fetchSubs(bool force)
{
    if (m_fetching > 0) {
        if (force)
            emit toast(QStringLiteral("Обновление уже идёт"));
        return;
    }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QList<int> todo;
    for (int i = 0; i < m_subs.size(); ++i) {
        const Sub &s = m_subs.at(i);
        if (!s.enabled || s.id == kSeedSubId)
            continue;
        const bool hasCache = QFile::exists(cachePath(s));
        const qint64 maxAge = s.id == kFeedSubId ? kFeedMaxAgeSec : kSubMaxAgeSec;
        const bool stale = hasCache && (now - s.updatedAt > maxAge);
        if (force || !hasCache || stale)
            todo.append(i);
    }
    if (todo.isEmpty()) {
        if (force)
            emit toast(QStringLiteral("Все подписки свежие"));
        return;
    }
    m_fetching = todo.size();
    m_manualRefresh = force;
    m_fetchChanged = false;
    m_fetchOk = 0;
    m_fetchErr = 0;
    for (int idx : todo) {
        m_subs[idx].status = QStringLiteral("loading");
        m_subs[idx].error.clear();
    }
    updateSubsProperty();
    for (int idx : todo) {
        fetchOne(idx, [this]() {
            if (--m_fetching == 0)
                finishFetch();
        });
    }
}

void AppController::fetchOne(int index, const std::function<void()> &done)
{
    const Sub sub = m_subs.at(index);
    QNetworkRequest req{QUrl(sub.url)};
    req.setRawHeader("User-Agent", "ZubyVPN/1.0");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, index, sub, done]() {
        reply->deleteLater();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        bool ok = reply->error() == QNetworkReply::NoError && code == 200 && !body.isEmpty();
        if (ok) {
            const QStringList uris = parseSubBody(QString::fromUtf8(body));
            if (uris.isEmpty())
                ok = false;
        }
        if (index < 0 || index >= m_subs.size() || m_subs.at(index).id != sub.id) {
            done();
            return;
        }
        if (ok) {
            const QString path = cachePath(sub);
            QFile oldF(path);
            QByteArray oldBody;
            if (oldF.open(QIODevice::ReadOnly))
                oldBody = oldF.readAll();
            if (oldBody != body) {
                QFile f(path);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    f.write(body);
                    m_fetchChanged = true;
                }
            }
            m_subs[index].status = QStringLiteral("ok");
            m_subs[index].error.clear();
            m_subs[index].updatedAt = QDateTime::currentSecsSinceEpoch();
            ++m_fetchOk;
        } else {
            m_subs[index].status = QStringLiteral("error");
            m_subs[index].error = reply->errorString();
            ++m_fetchErr;
        }
        updateSubsProperty();
        done();
    });
}

void AppController::finishFetch()
{
    m_fetching = 0;
    saveSettings();
    const bool hadRows = m_model->rowCount() > 0;
    if (m_fetchChanged || !hadRows) {
        if (hadRows && (m_state == 1 || m_state == 2)) {
            // Do not restart the engine under an active connection: cache is
            // already updated, apply the new list on disconnect/reconnect.
            m_feedPending = true;
            updateSubsProperty();
        } else {
            rebuildEntries();
            startEngine();
        }
    } else {
        updateSubsProperty();
    }
    if (m_manualRefresh) {
        if (m_fetchErr == 0)
            emit toast(QStringLiteral("Подписки обновлены"));
        else
            emit toast(QStringLiteral("Часть подписок не скачалась (%1)").arg(m_fetchErr));
    }
    m_manualRefresh = false;
}

void AppController::refreshSubscriptions()
{
    fetchSubs(true);
}

void AppController::addSubscription(const QString &url, const QString &title)
{
    const QString u = url.trimmed();
    const QUrl parsed(u);
    if (!parsed.isValid() || (parsed.scheme() != "http" && parsed.scheme() != "https")
        || parsed.host().isEmpty()) {
        emit toast(QStringLiteral("Нужен http(s)-адрес подписки"));
        return;
    }
    if (m_fetching > 0) {
        emit toast(QStringLiteral("Дождись окончания обновления"));
        return;
    }
    for (const Sub &s : std::as_const(m_subs)) {
        if (s.url == u) {
            emit toast(QStringLiteral("Такая подписка уже есть"));
            return;
        }
    }
    Sub s;
    s.url = u;
    s.id = sha1hex(u).left(12);
    s.title = title.trimmed().isEmpty() ? parsed.host() : title.trimmed();
    s.enabled = true;
    s.builtin = false;
    s.status = QStringLiteral("loading");
    m_subs.append(s);
    updateSubsProperty();
    saveSettings();
    emit toast(QStringLiteral("Подписка добавлена, скачиваю…"));
    fetchSubs(false);
}

void AppController::removeSubscription(const QString &id)
{
    if (id == kSeedSubId || id == kFeedSubId) {
        emit toast(QStringLiteral("Встроенную подписку нельзя удалить"));
        return;
    }
    if (m_fetching > 0) {
        emit toast(QStringLiteral("Дождись окончания обновления"));
        return;
    }
    for (int i = 0; i < m_subs.size(); ++i) {
        if (m_subs.at(i).id == id) {
            m_subs.removeAt(i);
            saveSettings();
            rebuildEntries();
            startEngine();
            emit toast(QStringLiteral("Подписка удалена"));
            return;
        }
    }
}

void AppController::setSubscriptionEnabled(const QString &id, bool on)
{
    if (m_fetching > 0) {
        emit toast(QStringLiteral("Дождись окончания обновления"));
        return;
    }
    bool changed = false;
    for (Sub &s : m_subs) {
        if (s.id == id && s.enabled != on) {
            s.enabled = on;
            changed = true;
        }
    }
    if (!changed)
        return;
    saveSettings();
    rebuildEntries();
    if (m_model->rowCount() > 0) {
        startEngine();
    } else if (m_state != 0) {
        disconnectNow();
    }
    fetchSubs(false);
}

// ---------------------------------------------------------------- misc

void AppController::copyText(const QString &text)
{
    if (auto *cb = QGuiApplication::clipboard()) {
        cb->setText(text);
        emit toast(QStringLiteral("Скопировано"));
    }
}

void AppController::minimizeWindow()
{
    if (auto *w = qobject_cast<QQuickWindow *>(QGuiApplication::focusWindow()))
        w->showMinimized();
}

void AppController::quitApp()
{
    if (m_engine) {
        m_engine->stopTun();
        m_engine->stopMain();
    }
    QCoreApplication::quit();
}

QString AppController::proxyAddress() const
{
    return QStringLiteral("127.0.0.1:%1").arg(m_opts.mixedPort);
}
