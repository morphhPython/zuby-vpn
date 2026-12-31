#include "configparser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QList>
#include <QRegularExpression>
#include <QPair>
#include <QUrl>

namespace {

QString b64decode(const QString &input)
{
    QByteArray s = input.trimmed().toLatin1();
    s.replace('-', '+');
    s.replace('_', '/');
    while (s.size() % 4 != 0)
        s.append('=');
    return QString::fromUtf8(QByteArray::fromBase64(s));
}

struct RawUri {
    QString userinfo;
    QString host;
    int port = 0;
    QList<QPair<QString, QString>> query;
    QString fragment;
    bool ok = false;
};

QString qget(const RawUri &u, const QString &key, const QString &def = {})
{
    for (const auto &kv : u.query)
        if (kv.first.compare(key, Qt::CaseInsensitive) == 0 && !kv.second.isEmpty())
            return kv.second;
    return def;
}

bool qbool(const RawUri &u, const QString &key, bool def = false)
{
    for (const auto &kv : u.query) {
        if (kv.first.compare(key, Qt::CaseInsensitive) == 0) {
            const QString v = kv.second.toLower();
            return v == "1" || v == "true" || v == "yes";
        }
    }
    return def;
}

RawUri splitUri(const QString &uri, const QString &scheme)
{
    RawUri r;
    const QString prefix = scheme + "://";
    if (!uri.startsWith(prefix, Qt::CaseInsensitive))
        return r;
    QString rest = uri.mid(prefix.size());

    int hash = rest.indexOf('#');
    if (hash >= 0) {
        r.fragment = QUrl::fromPercentEncoding(rest.mid(hash + 1).toUtf8());
        rest = rest.left(hash);
    }
    int qm = rest.indexOf('?');
    if (qm >= 0) {
        const QString query = rest.mid(qm + 1);
        rest = rest.left(qm);
        for (const QString &pair : query.split('&', Qt::SkipEmptyParts)) {
            const int eq = pair.indexOf('=');
            const QString k = QUrl::fromPercentEncoding(pair.left(eq).toUtf8());
            const QString v = eq < 0 ? QString()
                                     : QUrl::fromPercentEncoding(pair.mid(eq + 1).toUtf8());
            r.query.append({k, v});
        }
    }

    const int at = rest.lastIndexOf('@');
    QString hostport;
    if (at >= 0) {
        r.userinfo = QUrl::fromPercentEncoding(rest.left(at).toUtf8());
        hostport = rest.mid(at + 1);
    } else {
        hostport = rest;
    }
    while (hostport.endsWith('/'))
        hostport.chop(1);

    if (hostport.startsWith('[')) {
        const int close = hostport.indexOf(']');
        if (close < 0)
            return r;
        r.host = hostport.mid(1, close - 1);
        if (close + 1 < hostport.size() && hostport.at(close + 1) == ':')
            r.port = hostport.mid(close + 2).toInt();
    } else {
        const int colon = hostport.lastIndexOf(':');
        if (colon < 0)
            return r;
        r.host = hostport.left(colon);
        r.port = hostport.mid(colon + 1).toInt();
    }
    r.ok = !r.host.isEmpty() && r.port > 0 && r.port <= 65535;
    return r;
}

QJsonObject makeTransport(const QString &net, const QString &host, const QString &path,
                          const QString &serviceName, bool *supported)
{
    *supported = true;
    const QString n = net.toLower();
    if (n.isEmpty() || n == "tcp" || n == "raw")
        return {};
    if (n == "ws") {
        QJsonObject tr{{"type", "ws"}, {"path", path.isEmpty() ? QStringLiteral("/") : path}};
        if (!host.isEmpty())
            tr["headers"] = QJsonObject{{"Host", host}};
        return tr;
    }
    if (n == "httpupgrade") {
        QJsonObject tr{{"type", "httpupgrade"}, {"path", path.isEmpty() ? QStringLiteral("/") : path}};
        if (!host.isEmpty())
            tr["host"] = host;
        return tr;
    }
    if (n == "grpc") {
        return QJsonObject{{"type", "grpc"},
                           {"service_name", serviceName.isEmpty() ? path : serviceName}};
    }
    if (n == "http" || n == "h2") {
        QJsonObject tr{{"type", "http"}, {"path", path.isEmpty() ? QStringLiteral("/") : path}};
        if (!host.isEmpty()) {
            QJsonArray hosts;
            for (const QString &h : host.split(',', Qt::SkipEmptyParts))
                hosts.append(h.trimmed());
            tr["host"] = hosts;
        }
        return tr;
    }
    *supported = false;
    return {};
}

QString normFingerprint(const QString &fp)
{
    static const QStringList allowed = {"chrome", "firefox", "safari", "ios", "android",
                                        "edge", "360", "qq", "random", "randomized"};
    const QString f = fp.toLower().trimmed();
    if (allowed.contains(f))
        return f == "randomized" ? QStringLiteral("random") : f;
    return {};
}

QJsonObject makeTls(bool enabled, const QString &sni, const QString &fp, bool insecure,
                    const QString &alpn, bool reality, const QString &pbk, const QString &sid,
                    bool defaultFingerprint)
{
    if (!enabled && !reality)
        return {};
    QJsonObject tls{{"enabled", true}};
    if (!sni.isEmpty())
        tls["server_name"] = sni;
    if (insecure)
        tls["insecure"] = true;
    if (!alpn.isEmpty()) {
        QJsonArray list;
        for (const QString &a : alpn.split(',', Qt::SkipEmptyParts))
            list.append(a.trimmed());
        if (!list.isEmpty())
            tls["alpn"] = list;
    }
    QString f = normFingerprint(fp);
    if (f.isEmpty() && (reality || defaultFingerprint))
        f = QStringLiteral("chrome");
    if (!f.isEmpty())
        tls["utls"] = QJsonObject{{"enabled", true}, {"fingerprint", f}};
    if (reality)
        tls["reality"] = QJsonObject{{"enabled", true}, {"public_key", pbk}, {"short_id", sid}};
    return tls;
}

ParsedConfig fromRaw(const QString &scheme, const RawUri &u)
{
    ParsedConfig out;
    if (!u.ok) {
        out.error = QStringLiteral("bad host/port");
        return out;
    }
    out.ok = true;
    out.scheme = scheme;
    out.name = u.fragment;
    out.host = u.host;
    out.port = u.port;
    return out;
}

ParsedConfig parseVless(const QString &uri)
{
    const RawUri u = splitUri(uri, "vless");
    ParsedConfig r = fromRaw("vless", u);
    if (!r.ok)
        return r;
    const QString uuid = u.userinfo;
    if (uuid.isEmpty()) {
        r.ok = false;
        r.error = "empty uuid";
        return r;
    }
    QJsonObject ob{{"type", "vless"},
                   {"server", u.host},
                   {"server_port", u.port},
                   {"uuid", uuid}};
    QString flow = qget(u, "flow");
    if (flow == QStringLiteral("xtls-rprx-vision-udp443")) // Xray alias, sing-box only knows the plain name
        flow = QStringLiteral("xtls-rprx-vision");
    if (!flow.isEmpty()) {
        // A single malformed flow kills the whole sing-box config, so reject
        // it at parse time instead of letting it reach the engine.
        if (flow != QStringLiteral("xtls-rprx-vision")) {
            r.ok = false;
            r.error = "unsupported flow " + flow;
            return r;
        }
        ob["flow"] = flow;
    }
    const QString security = qget(u, "security", "none").toLower();
    const bool reality = security == "reality";
    const bool tls = security == "tls" || reality || security == "xtls";
    if (reality && qget(u, "pbk").isEmpty()) {
        r.ok = false;
        r.error = "reality without public key";
        return r;
    }
    if (tls) {
        const QJsonObject t = makeTls(true, qget(u, "sni", qget(u, "host")), qget(u, "fp"),
                                      qbool(u, "allowinsecure") || qbool(u, "insecure"),
                                      qget(u, "alpn"), reality, qget(u, "pbk"), qget(u, "sid"),
                                      reality);
        if (!t.isEmpty())
            ob["tls"] = t;
    }
    bool supported = true;
    const QString net = qget(u, "type", "tcp");
    const QJsonObject tr = makeTransport(net, qget(u, "host"), qget(u, "path"),
                                         qget(u, "servicename", qget(u, "serviceName")), &supported);
    if (!supported) {
        r.ok = false;
        r.error = "unsupported transport " + net;
        return r;
    }
    if (!tr.isEmpty())
        ob["transport"] = tr;
    const QString pe = qget(u, "packetencoding").toLower();
    if (pe == "xudp" || pe == "packetaddr")
        ob["packet_encoding"] = pe;
    r.outbound = ob;
    return r;
}

ParsedConfig parseVmess(const QString &uri)
{
    ParsedConfig r;
    QString body = uri.mid(QStringLiteral("vmess://").size());
    // Some lists append ?fp=chrome after the base64 payload.
    QString fpSuffix;
    const int qm = body.indexOf('?');
    if (qm >= 0) {
        const QString qs = body.mid(qm + 1);
        body = body.left(qm);
        for (const QString &pair : qs.split('&', Qt::SkipEmptyParts)) {
            const int eq = pair.indexOf('=');
            if (eq > 0 && pair.left(eq).compare("fp", Qt::CaseInsensitive) == 0)
                fpSuffix = pair.mid(eq + 1);
        }
    }
    const int hash = body.indexOf('#');
    if (hash >= 0)
        body = body.left(hash);
    const QString decoded = b64decode(body);
    const QJsonDocument doc = QJsonDocument::fromJson(decoded.toUtf8());
    if (!doc.isObject()) {
        r.error = "bad vmess payload";
        return r;
    }
    const QJsonObject j = doc.object();
    auto s = [&](const char *k) {
        const QJsonValue v = j.value(QLatin1String(k));
        if (v.isString())
            return v.toString();
        if (v.isDouble())
            return QString::number(v.toInt());
        return QString();
    };
    const QString add = s("add");
    const int port = s("port").toInt();
    const QString id = s("id");
    if (add.isEmpty() || port <= 0 || id.isEmpty()) {
        r.error = "vmess missing fields";
        return r;
    }
    QString vmessSec = s("scy").toLower();
    if (vmessSec.isEmpty() || vmessSec == QLatin1String("null")
        || vmessSec == QLatin1String("none"))
        vmessSec = QStringLiteral("auto");
    QJsonObject ob{{"type", "vmess"},
                   {"server", add},
                   {"server_port", port},
                   {"uuid", id},
                   {"security", vmessSec}};
    if (s("aid").toInt() != 0)
        ob["alter_id"] = s("aid").toInt();
    const QString net = s("net").isEmpty() ? QStringLiteral("tcp") : s("net");
    const QString host = s("host");
    const QString path = s("path");
    const QString tlsMode = s("tls").toLower();
    const QString sni = s("sni").isEmpty() ? host : s("sni");
    QString fp = s("fp");
    if (fp.isEmpty())
        fp = fpSuffix;
    if (tlsMode == "reality" && s("pbk").isEmpty()) {
        r.error = "reality without public key";
        return r;
    }
    if (tlsMode == "tls" || tlsMode == "reality") {
        const QJsonObject t = makeTls(true, sni.isEmpty() ? add : sni, fp, false, s("alpn"),
                                      tlsMode == "reality", s("pbk"), s("sid"), false);
        if (!t.isEmpty())
            ob["tls"] = t;
    }
    bool supported = true;
    const QJsonObject tr = makeTransport(net, host, path, path, &supported);
    if (!supported) {
        r.error = "unsupported transport " + net;
        return r;
    }
    if (!tr.isEmpty())
        ob["transport"] = tr;
    r.ok = true;
    r.scheme = "vmess";
    r.host = add;
    r.port = port;
    r.name = s("ps");
    r.outbound = ob;
    return r;
}

ParsedConfig parseTrojan(const QString &uri)
{
    const RawUri u = splitUri(uri, "trojan");
    ParsedConfig r = fromRaw("trojan", u);
    if (!r.ok)
        return r;
    if (u.userinfo.isEmpty()) {
        r.ok = false;
        r.error = "empty password";
        return r;
    }
    QJsonObject ob{{"type", "trojan"}, {"server", u.host}, {"server_port", u.port},
                   {"password", u.userinfo}};
    const QJsonObject t = makeTls(true, qget(u, "sni", qget(u, "peer", qget(u, "host"))),
                                  qget(u, "fp"), qbool(u, "allowinsecure") || qbool(u, "insecure"),
                                  qget(u, "alpn"), false, {}, {}, false);
    if (!t.isEmpty())
        ob["tls"] = t;
    bool supported = true;
    const QString net = qget(u, "type", "tcp");
    const QJsonObject tr = makeTransport(net, qget(u, "host"), qget(u, "path"),
                                         qget(u, "servicename"), &supported);
    if (!supported) {
        r.ok = false;
        r.error = "unsupported transport " + net;
        return r;
    }
    if (!tr.isEmpty())
        ob["transport"] = tr;
    r.outbound = ob;
    return r;
}

ParsedConfig parseShadowsocks(const QString &uri)
{
    ParsedConfig r;
    QString rest = uri.mid(QStringLiteral("ss://").size());
    QString name;
    const int hash = rest.indexOf('#');
    if (hash >= 0) {
        name = QUrl::fromPercentEncoding(rest.mid(hash + 1).toUtf8());
        rest = rest.left(hash);
    }
    QStringList pluginParts;
    const int qm = rest.indexOf('?');
    if (qm >= 0) {
        const QString qs = rest.mid(qm + 1);
        rest = rest.left(qm);
        for (const QString &pair : qs.split('&', Qt::SkipEmptyParts)) {
            const int eq = pair.indexOf('=');
            if (eq > 0 && pair.left(eq) == "plugin") {
                const QString p = QUrl::fromPercentEncoding(pair.mid(eq + 1).toUtf8());
                pluginParts = p.split(';');
            }
        }
    }
    while (rest.endsWith('/'))
        rest.chop(1);

    QString userinfo, hostport;
    if (rest.contains('@')) {
        const int at = rest.lastIndexOf('@');
        userinfo = QUrl::fromPercentEncoding(rest.left(at).toUtf8());
        hostport = rest.mid(at + 1);
        if (!userinfo.contains(':')) {
            const QString dec = b64decode(userinfo);
            if (dec.contains(':'))
                userinfo = QUrl::fromPercentEncoding(dec.toUtf8());
        }
    } else {
        const QString dec = b64decode(rest);
        const int at = dec.lastIndexOf('@');
        if (at < 0) {
            r.error = "bad ss payload";
            return r;
        }
        userinfo = dec.left(at);
        hostport = dec.mid(at + 1);
    }
    const int colon = userinfo.indexOf(':');
    if (colon <= 0 || !hostport.contains(':')) {
        r.error = "bad ss credentials";
        return r;
    }
    const QString method = userinfo.left(colon);
    const QString password = userinfo.mid(colon + 1);
    QString host;
    int port = 0;
    if (hostport.startsWith('[')) {
        const int close = hostport.indexOf(']');
        if (close < 0)
            return r;
        host = hostport.mid(1, close - 1);
        port = hostport.mid(close + 2).toInt();
    } else {
        const int c = hostport.lastIndexOf(':');
        host = hostport.left(c);
        port = hostport.mid(c + 1).toInt();
    }
    if (host.isEmpty() || port <= 0) {
        r.error = "bad ss host";
        return r;
    }
    QJsonObject ob{{"type", "shadowsocks"}, {"server", host}, {"server_port", port},
                   {"method", method}, {"password", password}};
    if (!pluginParts.isEmpty()) {
        // v2ray-plugin with websocket transport folds straight into a WS transport.
        if (!pluginParts.first().startsWith("v2ray-plugin")) {
            r.error = "unsupported ss plugin";
            return r;
        }
        bool tls = false;
        QString hostHeader, path = "/";
        for (int i = 1; i < pluginParts.size(); ++i) {
            const QString &p = pluginParts.at(i);
            if (p == "tls")
                tls = true;
            else if (p.startsWith("host="))
                hostHeader = p.mid(5);
            else if (p.startsWith("path="))
                path = p.mid(5);
            else if (p.startsWith("mode=") && p != "mode=websocket") {
                r.error = "unsupported v2ray-plugin mode";
                return r;
            }
        }
        if (tls)
            ob["tls"] = makeTls(true, hostHeader.isEmpty() ? host : hostHeader, {}, false, {},
                                false, {}, {}, false);
        QJsonObject tr{{"type", "ws"}, {"path", path}};
        if (!hostHeader.isEmpty())
            tr["headers"] = QJsonObject{{"Host", hostHeader}};
        ob["transport"] = tr;
    }
    r.ok = true;
    r.scheme = "shadowsocks";
    r.host = host;
    r.port = port;
    r.name = name;
    r.outbound = ob;
    return r;
}

ParsedConfig parseHysteria2(const QString &uri)
{
    const QString scheme = uri.startsWith("hy2://", Qt::CaseInsensitive) ? "hy2" : "hysteria2";
    const RawUri u = splitUri(uri, scheme);
    ParsedConfig r = fromRaw("hysteria2", u);
    if (!r.ok)
        return r;
    const QString password = u.userinfo;
    QJsonObject ob{{"type", "hysteria2"}, {"server", u.host}, {"server_port", u.port}};
    if (!password.isEmpty())
        ob["password"] = password;
    const QString sni = qget(u, "sni", qget(u, "peer"));
    const QJsonObject t = makeTls(true, sni.isEmpty() ? u.host : sni, {}, qbool(u, "insecure"),
                                  qget(u, "alpn"), false, {}, {}, false);
    if (!t.isEmpty())
        ob["tls"] = t;
    const QString obfs = qget(u, "obfs");
    if (!obfs.isEmpty() && obfs != "none")
        ob["obfs"] = QJsonObject{{"type", obfs}, {"password", qget(u, "obfs-password")}};
    const QString mport = qget(u, "mport");
    if (!mport.isEmpty()) {
        QJsonArray ports;
        for (QString part : mport.split(',', Qt::SkipEmptyParts)) {
            part = part.trimmed();
            part.replace('-', ':');
            ports.append(part);
        }
        if (!ports.isEmpty())
            ob["server_ports"] = ports;
    }
    r.outbound = ob;
    return r;
}

ParsedConfig parseTuic(const QString &uri)
{
    const RawUri u = splitUri(uri, "tuic");
    ParsedConfig r = fromRaw("tuic", u);
    if (!r.ok)
        return r;
    const int colon = u.userinfo.indexOf(':');
    const QString uuid = colon < 0 ? u.userinfo : u.userinfo.left(colon);
    const QString password = colon < 0 ? QString() : u.userinfo.mid(colon + 1);
    QJsonObject ob{{"type", "tuic"}, {"server", u.host}, {"server_port", u.port}, {"uuid", uuid}};
    if (!password.isEmpty())
        ob["password"] = password;
    const QString cc = qget(u, "congestion_control");
    if (!cc.isEmpty())
        ob["congestion_control"] = cc;
    const QString urm = qget(u, "udp_relay_mode");
    if (!urm.isEmpty())
        ob["udp_relay_mode"] = urm;
    const QJsonObject t = makeTls(true, qget(u, "sni"), qget(u, "fp"),
                                  qbool(u, "allow_insecure") || qbool(u, "insecure"),
                                  qget(u, "alpn"), false, {}, {}, false);
    if (!t.isEmpty())
        ob["tls"] = t;
    r.outbound = ob;
    return r;
}

} // namespace

ParsedConfig parseConfigUri(const QString &uri)
{
    const QString s = uri.trimmed();
    ParsedConfig r;
    if (s.startsWith("vless://", Qt::CaseInsensitive))
        r = parseVless(s);
    else if (s.startsWith("vmess://", Qt::CaseInsensitive))
        r = parseVmess(s);
    else if (s.startsWith("trojan://", Qt::CaseInsensitive))
        r = parseTrojan(s);
    else if (s.startsWith("ss://", Qt::CaseInsensitive))
        r = parseShadowsocks(s);
    else if (s.startsWith("hy2://", Qt::CaseInsensitive)
             || s.startsWith("hysteria2://", Qt::CaseInsensitive))
        r = parseHysteria2(s);
    else if (s.startsWith("tuic://", Qt::CaseInsensitive))
        r = parseTuic(s);
    else {
        r.error = "unsupported scheme";
        return r;
    }
    if (!r.ok)
        return r;

    // Split flag emoji out of the display name. Flags live outside the BMP,
    // so walk UTF-32 code points instead of UTF-16 QChars.
    const QList<uint> cps = r.name.toUcs4();
    QString rest;
    QString flag;
    QString cc;
    for (int i = 0; i < cps.size(); ++i) {
        const uint cp = cps.at(i);
        if (cp >= 0x1F1E6 && cp <= 0x1F1FF && i + 1 < cps.size()
            && cps.at(i + 1) >= 0x1F1E6 && cps.at(i + 1) <= 0x1F1FF) {
            if (flag.isEmpty()) {
                const char32_t pair[2] = {static_cast<char32_t>(cp), static_cast<char32_t>(cps.at(i + 1))};
                flag = QString::fromUcs4(pair, 2);
                cc = QString(QChar('A' + static_cast<int>(cp - 0x1F1E6)))
                     + QString(QChar('A' + static_cast<int>(cps.at(i + 1) - 0x1F1E6)));
            }
            ++i;
            continue;
        }
        if (cp == 0xFE0F || cp == 0x200D || cp == 0x200B)
            continue;
        const char32_t single[1] = {static_cast<char32_t>(cp)};
        rest += QString::fromUcs4(single, 1);
    }
    rest.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    r.title = rest.trimmed();
    while (r.title.startsWith('|') || r.title.startsWith('-') || r.title.startsWith(QChar(0x00B7)))
        r.title = r.title.mid(1).trimmed();
    while (r.title.endsWith('|') || r.title.endsWith('-'))
        r.title = r.title.left(r.title.size() - 1).trimmed();
    {
        // Trailing "| 🌐 | [BL]" style metadata: keep the human part only.
        const int bar = r.title.indexOf('|');
        if (bar > 0)
            r.title = r.title.left(bar).trimmed();
    }
    if (r.title.isEmpty())
        r.title = r.host;
    r.flag = flag;
    r.cc = cc;
    return r;
}

QString schemeLabel(const QString &scheme)
{
    if (scheme == "vless") return "VLESS";
    if (scheme == "vmess") return "VMess";
    if (scheme == "trojan") return "Trojan";
    if (scheme == "shadowsocks") return "SS";
    if (scheme == "hysteria2") return "Hy2";
    if (scheme == "tuic") return "TUIC";
    return scheme.toUpper();
}
