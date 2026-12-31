// zuby-feed: harvests public proxy subscriptions, probes every endpoint
// through sing-box (clash delay API) and publishes the live list to a
// subscription feed. Runs headless on the always-on box; the VPN client
// pulls that feed automatically and fails over when an exit dies.

#include "configparser.h"
#include "servermodel.h"
#include "singbox.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPair>
#include <QPointer>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVector>
#include <algorithm>
#include <functional>

namespace {

struct Options {
    QString sourcesPath;
    QString outPath;
    QString singBoxPath;
    QString logPath;
    QString testUrl = QStringLiteral("https://www.gstatic.com/generate_204");
    QString tokenFile;
    QString repo = QStringLiteral("morphhPython/zuby-vpn");
    QString remotePath = QStringLiteral("feed/servers.txt");
    QString branch = QStringLiteral("main");
    bool publish = false;
    int intervalSec = 0;
    int maxCount = 500;
    int timeoutMs = 4000;
    int concurrency = 64;
};

struct HttpResponse {
    int status = 0;
    QByteArray body;
    QString error;
    bool ok() const { return status >= 200 && status < 300; }
};

QString g_logPath;

void logLine(const QString &message)
{
    const QString line = QStringLiteral("[%1] %2")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                  message);
    QTextStream out(stdout);
    out << line << '\n';
    out.flush();
    if (!g_logPath.isEmpty()) {
        QFile f(g_logPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            QTextStream fs(&f);
            fs << line << '\n';
        }
    }
}

QStringList splitSchemes()
{
    return {QStringLiteral("vless://"), QStringLiteral("vmess://"), QStringLiteral("trojan://"),
            QStringLiteral("ss://"),    QStringLiteral("hy2://"),   QStringLiteral("hysteria2://"),
            QStringLiteral("tuic://")};
}

QStringList parseSubBody(const QString &body)
{
    const QStringList schemes = splitSchemes();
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
            if (decoded.contains(QStringLiteral("://")))
                collect(decoded);
        }
    }
    return out;
}

HttpResponse httpGet(QNetworkAccessManager &nam, const QUrl &url,
                     const QList<QPair<QByteArray, QByteArray>> &headers, int timeoutMs)
{
    QNetworkRequest req(url);
    for (const auto &h : headers)
        req.setRawHeader(h.first, h.second);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);
    QNetworkReply *reply = nam.get(req);

    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(timeoutMs + 3000);
    loop.exec();

    HttpResponse r;
    if (!reply->isFinished()) {
        reply->abort();
        r.error = QStringLiteral("timeout");
    } else {
        r.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        r.body = reply->readAll();
        r.error = reply->errorString();
    }
    reply->deleteLater();
    return r;
}

HttpResponse httpSend(QNetworkAccessManager &nam, const QString &method, const QUrl &url,
                      const QList<QPair<QByteArray, QByteArray>> &headers, const QByteArray &body,
                      int timeoutMs)
{
    QNetworkRequest req(url);
    for (const auto &h : headers)
        req.setRawHeader(h.first, h.second);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);
    QNetworkReply *reply = method == QLatin1String("PUT") ? nam.put(req, body) : nam.get(req);

    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(timeoutMs + 3000);
    loop.exec();

    HttpResponse r;
    if (!reply->isFinished()) {
        reply->abort();
        r.error = QStringLiteral("timeout");
    } else {
        r.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        r.body = reply->readAll();
        r.error = reply->errorString();
    }
    reply->deleteLater();
    return r;
}

QStringList fetchSources(QNetworkAccessManager &nam, const QStringList &urls, int timeoutMs)
{
    QStringList bodies;
    if (urls.isEmpty())
        return bodies;
    QList<QPointer<QNetworkReply>> pending;
    QEventLoop loop;
    int left = urls.size();
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    for (const QString &u : urls) {
        QNetworkRequest req{QUrl(u)};
        req.setRawHeader("User-Agent", "ZubyVPN-Feed/1.1");
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(timeoutMs);
        QNetworkReply *reply = nam.get(req);
        pending.append(reply);
        QObject::connect(reply, &QNetworkReply::finished, &loop, [&, reply]() {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
                && reply->error() == QNetworkReply::NoError) {
                const QByteArray body = reply->readAll();
                if (!body.isEmpty())
                    bodies.append(QString::fromUtf8(body));
            }
            reply->deleteLater();
            if (--left == 0)
                loop.quit();
        });
    }
    guard.start(timeoutMs + 8000);
    if (left > 0)
        loop.exec();
    // Abort anything still in flight after the global guard fired.
    for (const QPointer<QNetworkReply> &r : pending) {
        if (r && !r->isFinished())
            r->abort();
    }
    return bodies;
}

int pickFreePort(int preferred)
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

// Fast parallel TCP reachability prefilter: most subscription entries point
// at dead hosts, and feeding thousands of dead outbounds to sing-box makes
// the delay sweep slow. One socket per unique host:port, bounded fan-out.
QSet<QString> tcpAlive(const QList<QPair<QString, int>> &endpoints, int timeoutMs, int maxParallel)
{
    QSet<QString> alive;
    if (endpoints.isEmpty())
        return alive;
    QEventLoop loop;
    QHash<QTcpSocket *, QString> sockKey;
    int next = 0;
    int active = 0;
    std::function<void()> pump;
    auto finish = [&](QTcpSocket *sock, bool ok) {
        auto it = sockKey.find(sock);
        if (it == sockKey.end())
            return;
        const QString key = it.value();
        sockKey.erase(it);
        if (ok)
            alive.insert(key);
        sock->disconnect();
        sock->abort();
        sock->deleteLater();
        --active;
        pump();
    };
    pump = [&]() {
        while (active < maxParallel && next < endpoints.size()) {
            const auto ep = endpoints.at(next++);
            const QString key = ep.first + QLatin1Char('|') + QString::number(ep.second);
            auto *sock = new QTcpSocket();
            sockKey.insert(sock, key);
            ++active;
            QObject::connect(sock, &QTcpSocket::connected, &loop, [&, sock]() { finish(sock, true); });
            QObject::connect(sock, &QAbstractSocket::errorOccurred, &loop,
                             [&](QAbstractSocket::SocketError) { finish(sock, false); });
            auto *timer = new QTimer(sock);
            timer->setSingleShot(true);
            QObject::connect(timer, &QTimer::timeout, &loop, [&, sock]() { finish(sock, false); });
            timer->start(timeoutMs);
            sock->connectToHost(ep.first, static_cast<quint16>(ep.second));
        }
        if (next >= endpoints.size() && active == 0)
            loop.quit();
    };
    pump();
    if (active > 0)
        loop.exec();
    // Defensive cleanup: sockets that were still pending when the loop exited.
    for (auto it = sockKey.begin(); it != sockKey.end(); ++it) {
        it.key()->disconnect();
        it.key()->abort();
        it.key()->deleteLater();
    }
    return alive;
}

QHash<QString, int> clashDelayBatch(QNetworkAccessManager &nam, int clashPort, const QString &secret,
                                    const QStringList &tags, const QString &testUrl,
                                    int timeoutMs, int maxParallel)
{
    QHash<QString, int> alive;
    if (tags.isEmpty())
        return alive;
    const QString encodedUrl = QString::fromLatin1(QUrl::toPercentEncoding(testUrl));
    QEventLoop loop;
    int next = 0;
    int active = 0;
    int got = 0;
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(std::max(60000, static_cast<int>(tags.size()) * timeoutMs / std::max(1, maxParallel) * 4));

    std::function<void()> pump;
    pump = [&]() {
        while (active < maxParallel && next < tags.size()) {
            const QString tag = tags.at(next++);
            const QString path = QStringLiteral("http://127.0.0.1:%1/proxies/%2/delay?timeout=%3&url=%4")
                                     .arg(clashPort)
                                     .arg(tag)
                                     .arg(timeoutMs)
                                     .arg(encodedUrl);
            QNetworkRequest req{QUrl(path)};
            req.setRawHeader("Authorization", "Bearer " + secret.toLatin1());
            req.setTransferTimeout(timeoutMs + 2500);
            QNetworkReply *reply = nam.get(req);
            ++active;
            QObject::connect(reply, &QNetworkReply::finished, &loop, [&, reply, tag]() {
                if (reply->error() == QNetworkReply::NoError
                    && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
                    const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
                    const int d = o.value("delay").toInt(-1);
                    if (d > 0)
                        alive.insert(tag, d);
                }
                reply->deleteLater();
                --active;
                ++got;
                if (got >= tags.size())
                    loop.quit();
                else
                    pump();
            });
        }
        if (tags.isEmpty())
            loop.quit();
    };
    pump();
    if (got < tags.size())
        loop.exec();
    return alive;
}

QString findSingBox(const QString &explicitPath)
{
    if (!explicitPath.isEmpty())
        return explicitPath;
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
#ifdef Q_OS_WIN
        appDir + QStringLiteral("/bin/sing-box.exe"),
        appDir + QStringLiteral("/sing-box.exe"),
#else
        appDir + QStringLiteral("/bin/sing-box"),
        appDir + QStringLiteral("/sing-box"),
#endif
        appDir + QStringLiteral("/../bin/sing-box"),
        QDir::current().filePath(QStringLiteral("bin/sing-box")),
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c))
            return QFileInfo(c).canonicalFilePath();
    }
    return QString();
}

QByteArray base64Clean(QByteArray s)
{
    s.replace('\n', "");
    s.replace('\r', "");
    return QByteArray::fromBase64(s);
}

bool publishGithub(QNetworkAccessManager &nam, const Options &opt, const QByteArray &content,
                   int count)
{
    const QString token = []() {
        QByteArray t = qgetenv("ZUBY_GITHUB_TOKEN");
        if (t.isEmpty())
            t = qgetenv("GITHUB_TOKEN");
        return QString::fromUtf8(t).trimmed();
    }();
    QString authToken = token;
    if (authToken.isEmpty() && !opt.tokenFile.isEmpty()) {
        QFile f(opt.tokenFile);
        if (f.open(QIODevice::ReadOnly))
            authToken = QString::fromUtf8(f.readAll()).trimmed();
    }
    if (authToken.isEmpty()) {
        logLine(QStringLiteral("publish: no GitHub token (ZUBY_GITHUB_TOKEN or --token-file)"));
        return false;
    }
    const QList<QPair<QByteArray, QByteArray>> headers = {
        {"Authorization", "Bearer " + authToken.toLatin1()},
        {"Accept", "application/vnd.github+json"},
        {"X-GitHub-Api-Version", "2022-11-28"},
        {"User-Agent", "ZubyVPN-Feed/1.1"},
    };
    const QUrl contentsUrl(QStringLiteral("https://api.github.com/repos/%1/contents/%2?ref=%3")
                               .arg(opt.repo, opt.remotePath, opt.branch));
    const HttpResponse cur = httpGet(nam, contentsUrl, headers, 20000);
    QString sha;
    if (cur.status == 200) {
        const QJsonObject o = QJsonDocument::fromJson(cur.body).object();
        sha = o.value("sha").toString();
        const QByteArray remote = base64Clean(o.value("content").toString().toLatin1());
        if (remote == content) {
            logLine(QStringLiteral("publish: feed unchanged (%1 servers), skip").arg(count));
            return true;
        }
    } else if (cur.status != 404) {
        logLine(QStringLiteral("publish: GET contents failed: HTTP %1 %2").arg(cur.status).arg(cur.error));
        return false;
    }

    QJsonObject payload{
        {"message", QStringLiteral("feed: %1 живых серверов").arg(count)},
        {"content", QString::fromLatin1(content.toBase64())},
        {"branch", opt.branch},
    };
    if (!sha.isEmpty())
        payload.insert("sha", sha);
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    const HttpResponse put = httpSend(nam, QStringLiteral("PUT"), contentsUrl, headers, body, 30000);
    if (!put.ok()) {
        logLine(QStringLiteral("publish: PUT failed: HTTP %1 %2 %3")
                    .arg(put.status)
                    .arg(put.error, QString::fromUtf8(put.body.left(240))));
        return false;
    }
    logLine(QStringLiteral("publish: pushed %1 servers to %2@%3 (%4)")
                .arg(count)
                .arg(opt.repo, opt.remotePath, opt.branch));
    return true;
}

QStringList readSources(const Options &opt)
{
    QStringList urls;
    QFile f(opt.sourcesPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        logLine(QStringLiteral("cannot read sources: %1").arg(opt.sourcesPath));
        return urls;
    }
    const QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
    for (QString l : lines) {
        l = l.trimmed();
        if (l.isEmpty() || l.startsWith('#'))
            continue;
        urls.append(l);
    }
    return urls;
}

int runOnce(const Options &opt)
{
    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
    QNetworkAccessManager nam;
    const QStringList sources = readSources(opt);
    if (sources.isEmpty())
        return 1;
    logLine(QStringLiteral("fetching %1 sources").arg(sources.size()));
    const QStringList bodies = fetchSources(nam, sources, 15000);
    logLine(QStringLiteral("got %1/%2 source bodies").arg(bodies.size()).arg(sources.size()));

    QVector<ServerEntry> candidates;
    QSet<QString> seenRaw;
    for (const QString &body : bodies) {
        for (const QString &uri : parseSubBody(body)) {
            if (seenRaw.contains(uri))
                continue;
            ParsedConfig pc = parseConfigUri(uri);
            if (!pc.ok)
                continue;
            seenRaw.insert(uri);
            ServerEntry e;
            e.raw = uri;
            e.sourceId = QStringLiteral("feed");
            e.sourceTitle = QStringLiteral("feed");
            e.cfg = pc;
            candidates.append(e);
        }
    }
    logLine(QStringLiteral("parsed %1 valid unique configs").arg(candidates.size()));
    if (candidates.isEmpty())
        return 1;

    // TCP prefilter over unique endpoints.
    QList<QPair<QString, int>> endpoints;
    QSet<QString> seenEp;
    for (const ServerEntry &e : std::as_const(candidates)) {
        const QString key = e.cfg.host + QLatin1Char('|') + QString::number(e.cfg.port);
        if (seenEp.contains(key))
            continue;
        seenEp.insert(key);
        endpoints.append({e.cfg.host, e.cfg.port});
    }
    // Keep fan-out gentle: a 400-way SYN burst from a home line trips router/ISP
    // DoS protection and blocks TCP for the whole host.
    const QSet<QString> tcpOk = tcpAlive(endpoints, 1500, 12);
    logLine(QStringLiteral("tcp reachable %1/%2 endpoints").arg(tcpOk.size()).arg(endpoints.size()));

    QVector<ServerEntry> probeEntries;
    for (const ServerEntry &e : std::as_const(candidates)) {
        const QString key = e.cfg.host + QLatin1Char('|') + QString::number(e.cfg.port);
        if (tcpOk.contains(key))
            probeEntries.append(e);
    }
    if (probeEntries.isEmpty()) {
        logLine(QStringLiteral("no TCP-reachable endpoints, feed left unchanged"));
        return 1;
    }

    const QString singbox = findSingBox(opt.singBoxPath);
    if (singbox.isEmpty() || !QFileInfo::exists(singbox)) {
        logLine(QStringLiteral("sing-box binary not found (use --sing-box)"));
        return 1;
    }

    QTemporaryDir tmp(QDir::tempPath() + QStringLiteral("/zuby-feed-XXXXXX"));
    if (!tmp.isValid()) {
        logLine(QStringLiteral("cannot create temp dir"));
        return 1;
    }
    BuildOptions bopt;
    bopt.mixedPort = pickFreePort(2181);
    bopt.clashPort = pickFreePort(19192);
    bopt.secret = QString::number(QRandomGenerator::global()->generate64(), 16);
    bopt.fragment = false;
    bopt.mux = false;
    QStringList tags;
    const QJsonObject cfg = buildEngineConfig(probeEntries, bopt, &tags);
    const QString cfgPath = tmp.filePath(QStringLiteral("engine.json"));
    {
        QFile f(cfgPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            logLine(QStringLiteral("cannot write probe config"));
            return 1;
        }
        f.write(QJsonDocument(cfg).toJson(QJsonDocument::Compact));
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(singbox, {QStringLiteral("run"), QStringLiteral("-c"), cfgPath});
    if (!proc.waitForStarted(5000)) {
        logLine(QStringLiteral("sing-box failed to start: %1").arg(proc.errorString()));
        return 1;
    }

    const QList<QPair<QByteArray, QByteArray>> auth = {
        {"Authorization", "Bearer " + bopt.secret.toLatin1()},
    };
    bool ready = false;
    for (int i = 0; i < 60; ++i) {
        if (proc.state() != QProcess::Running)
            break;
        const HttpResponse v = httpGet(nam, QUrl(QStringLiteral("http://127.0.0.1:%1/version").arg(bopt.clashPort)),
                                        auth, 1000);
        if (v.status == 200) {
            ready = true;
            break;
        }
        QThread::msleep(200);
    }
    if (!ready) {
        logLine(QStringLiteral("probe engine did not become ready: %1")
                    .arg(QString::fromUtf8(proc.readAll()).left(300)));
        proc.kill();
        proc.waitForFinished(3000);
        return 1;
    }
    logLine(QStringLiteral("probe engine up: %1 outbounds on :%2").arg(tags.size()).arg(bopt.clashPort));

    const int timeout = std::clamp(opt.timeoutMs, 1500, 10000);
    const QHash<QString, int> pass1 = clashDelayBatch(nam, bopt.clashPort, bopt.secret, tags,
                                                      opt.testUrl, timeout, opt.concurrency);
    QStringList aliveTags;
    for (const QString &t : tags)
        if (pass1.contains(t))
            aliveTags.append(t);
    logLine(QStringLiteral("delay pass 1 (gstatic): %1/%2 alive").arg(aliveTags.size()).arg(tags.size()));

    // Second pass: only endpoints that answered; filters blips and yields a
    // stable latency estimate to sort by.
    QHash<QString, int> pass2 = clashDelayBatch(nam, bopt.clashPort, bopt.secret, aliveTags,
                                                opt.testUrl, timeout, opt.concurrency);
    logLine(QStringLiteral("delay pass 2 (stability): %1/%2 stable").arg(pass2.size()).arg(aliveTags.size()));

    proc.terminate();
    if (!proc.waitForFinished(3000)) {
        proc.kill();
        proc.waitForFinished(3000);
    }

    struct Ranked {
        int delay = 0;
        int idx = -1;
    };
    QVector<Ranked> ranked;
    for (int i = 0; i < probeEntries.size(); ++i) {
        const QString tag = QStringLiteral("s%1").arg(i);
        if (pass2.contains(tag))
            ranked.append({pass2.value(tag), i});
    }
    if (ranked.isEmpty()) {
        logLine(QStringLiteral("no stable servers found, feed left unchanged"));
        return 1;
    }
    std::sort(ranked.begin(), ranked.end(), [](const Ranked &a, const Ranked &b) {
        return a.delay < b.delay;
    });
    const int limit = std::clamp(opt.maxCount, 10, static_cast<int>(probeEntries.size()));
    if (ranked.size() > limit)
        ranked.resize(limit);

    QByteArray out;
    for (const Ranked &r : std::as_const(ranked)) {
        out += probeEntries.at(r.idx).raw.toUtf8();
        out += '\n';
    }
    // Atomic local write.
    const QString outTmp = opt.outPath + QStringLiteral(".tmp");
    {
        QFile f(outTmp);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            logLine(QStringLiteral("cannot write out file: %1").arg(opt.outPath));
            return 1;
        }
        f.write(out);
    }
    QFile::remove(opt.outPath);
    if (!QFile::rename(outTmp, opt.outPath)) {
        logLine(QStringLiteral("cannot move feed into place: %1").arg(opt.outPath));
        return 1;
    }
    logLine(QStringLiteral("feed ready: %1 servers (best %2 ms, worst %3 ms) in %4s -> %5")
                .arg(ranked.size())
                .arg(ranked.first().delay)
                .arg(ranked.last().delay)
                .arg((QDateTime::currentMSecsSinceEpoch() - t0) / 1000.0, 0, 'f', 1)
                .arg(opt.outPath));

    if (opt.publish) {
        if (!publishGithub(nam, opt, out, ranked.size()))
            return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("zuby-feed"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Zuby VPN feed harvester: probe subscriptions, publish live servers."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QList<QCommandLineOption> opts = {
        {QStringLiteral("sources"), QStringLiteral("Source URL list (one per line)."),
         QStringLiteral("file")},
        {QStringLiteral("out"), QStringLiteral("Output feed file."), QStringLiteral("file")},
        {QStringLiteral("sing-box"), QStringLiteral("Path to sing-box binary."), QStringLiteral("file")},
        {QStringLiteral("publish"), QStringLiteral("Push the feed to GitHub.")},
        {QStringLiteral("token-file"), QStringLiteral("File with GitHub token."), QStringLiteral("file")},
        {QStringLiteral("repo"), QStringLiteral("GitHub repo owner/name."), QStringLiteral("repo")},
        {QStringLiteral("path"), QStringLiteral("Repo path for the feed."), QStringLiteral("path")},
        {QStringLiteral("branch"), QStringLiteral("Target branch."), QStringLiteral("branch")},
        {QStringLiteral("interval"), QStringLiteral("Loop interval in seconds (0 = once)."),
         QStringLiteral("sec")},
        {QStringLiteral("max"), QStringLiteral("Max servers in feed."), QStringLiteral("n")},
        {QStringLiteral("timeout"), QStringLiteral("Per-server delay timeout in ms."),
         QStringLiteral("ms")},
        {QStringLiteral("concurrency"), QStringLiteral("Delay test parallelism."), QStringLiteral("n")},
        {QStringLiteral("test-url"), QStringLiteral("URL used for the delay test."), QStringLiteral("url")},
        {QStringLiteral("log"), QStringLiteral("Append log lines to this file."), QStringLiteral("file")},
    };
    parser.addOptions(opts);
    parser.process(app);

    Options opt;
    const QString appDir = QCoreApplication::applicationDirPath();
    opt.sourcesPath = parser.value(QStringLiteral("sources"));
    if (opt.sourcesPath.isEmpty()) {
        for (const QString &c : {appDir + QStringLiteral("/feed_sources.txt"),
                                 QDir::current().filePath(QStringLiteral("feed_sources.txt")),
                                 appDir + QStringLiteral("/../feed_sources.txt")}) {
            if (QFileInfo::exists(c)) {
                opt.sourcesPath = c;
                break;
            }
        }
    }
    opt.outPath = parser.value(QStringLiteral("out"));
    if (opt.outPath.isEmpty())
        opt.outPath = QDir::current().filePath(QStringLiteral("feed_servers.txt"));
    opt.singBoxPath = parser.value(QStringLiteral("sing-box"));
    opt.logPath = parser.value(QStringLiteral("log"));
    g_logPath = opt.logPath;
    opt.publish = parser.isSet(QStringLiteral("publish"));
    opt.tokenFile = parser.value(QStringLiteral("token-file"));
    if (parser.isSet(QStringLiteral("repo")))
        opt.repo = parser.value(QStringLiteral("repo"));
    if (parser.isSet(QStringLiteral("path")))
        opt.remotePath = parser.value(QStringLiteral("path"));
    if (parser.isSet(QStringLiteral("branch")))
        opt.branch = parser.value(QStringLiteral("branch"));
    if (parser.isSet(QStringLiteral("interval")))
        opt.intervalSec = parser.value(QStringLiteral("interval")).toInt();
    if (parser.isSet(QStringLiteral("max")))
        opt.maxCount = parser.value(QStringLiteral("max")).toInt();
    if (parser.isSet(QStringLiteral("timeout")))
        opt.timeoutMs = parser.value(QStringLiteral("timeout")).toInt();
    if (parser.isSet(QStringLiteral("concurrency")))
        opt.concurrency = parser.value(QStringLiteral("concurrency")).toInt();
    if (parser.isSet(QStringLiteral("test-url")))
        opt.testUrl = parser.value(QStringLiteral("test-url"));

    if (opt.sourcesPath.isEmpty()) {
        logLine(QStringLiteral("sources file not found (use --sources feed_sources.txt)"));
        return 2;
    }

    for (;;) {
        const int rc = runOnce(opt);
        if (opt.intervalSec <= 0)
            return rc;
        logLine(QStringLiteral("next run in %1 s").arg(opt.intervalSec));
        for (int slept = 0; slept < opt.intervalSec; slept += 5)
            QThread::sleep(static_cast<unsigned long>(std::min(5, opt.intervalSec - slept)));
    }
}
