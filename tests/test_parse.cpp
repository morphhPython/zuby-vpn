// Parser + engine-config tests. Runs standalone (ctest) and can additionally
// sweep a directory of real subscription dumps:
//     zuby-test-parse /path/to/seed-dir
#include "configparser.h"
#include "servermodel.h"
#include "singbox.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <cstdio>

namespace {

int g_failed = 0;
int g_checks = 0;

void check(bool cond, const char *what, int line)
{
    ++g_checks;
    if (!cond) {
        ++g_failed;
        std::printf("FAIL line %d: %s\n", line, what);
    }
}

#define CHECK(x) check((x), #x, __LINE__)

void testVless()
{
    const QString reality = QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
        "?encryption=none&flow=xtls-rprx-vision&security=reality&sni=www.microsoft.com"
        "&fp=chrome&pbk=abcdef1234567890&sid=01&type=tcp#%F0%9F%87%A9%F0%9F%87%AA%20Germany%20|%20x");
    const ParsedConfig p = parseConfigUri(reality);
    CHECK(p.ok);
    CHECK(p.scheme == "vless");
    CHECK(p.host == "203.0.113.10");
    CHECK(p.port == 443);
    CHECK(p.outbound.value("type").toString() == "vless");
    CHECK(p.outbound.value("flow").toString() == "xtls-rprx-vision");
    const QJsonObject tls = p.outbound.value("tls").toObject();
    CHECK(tls.value("enabled").toBool());
    CHECK(tls.value("server_name").toString() == "www.microsoft.com");
    CHECK(tls.value("reality").toObject().value("public_key").toString() == "abcdef1234567890");
    CHECK(tls.value("utls").toObject().value("fingerprint").toString() == "chrome");
    CHECK(p.flag == QString::fromUtf8("\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA"));
    CHECK(p.cc == "DE");
    CHECK(p.title == "Germany");

    // Xray alias that sing-box rejects must be normalised, not passed through.
    const QString flowAlias = QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
        "?flow=xtls-rprx-vision-udp443&security=tls&sni=a.example&type=tcp#alias");
    const ParsedConfig a = parseConfigUri(flowAlias);
    CHECK(a.ok);
    CHECK(a.outbound.value("flow").toString() == "xtls-rprx-vision");
    CHECK(a.outbound.value("tls").toObject().value("enabled").toBool());

    // Garbage that used to kill the whole engine config at startup.
    const ParsedConfig badFlow = parseConfigUri(QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
        "?flow=xtls-rprx-vision-udp443-udp443&security=tls&sni=a.example"));
    CHECK(!badFlow.ok);

    const ParsedConfig noKey = parseConfigUri(QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
        "?security=reality&sni=a.example&type=tcp"));
    CHECK(!noKey.ok);

    const ParsedConfig xhttp = parseConfigUri(QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
        "?security=tls&type=xhttp&path=/x"));
    CHECK(!xhttp.ok);

    const ParsedConfig ws = parseConfigUri(QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:8080"
        "?security=tls&sni=cdn.example&type=ws&host=cdn.example&path=%2Fentry#WS"));
    CHECK(ws.ok);
    const QJsonObject tr = ws.outbound.value("transport").toObject();
    CHECK(tr.value("type").toString() == "ws");
    CHECK(tr.value("path").toString() == "/entry");
    CHECK(tr.value("headers").toObject().value("Host").toString() == "cdn.example");

    const ParsedConfig grpc = parseConfigUri(QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
        "?security=tls&sni=g.example&type=grpc&serviceName=svc#gRPC"));
    CHECK(grpc.ok);
    CHECK(grpc.outbound.value("transport").toObject().value("service_name").toString() == "svc");
}

void testVmess()
{
    const QJsonObject vm{{"v", "2"},
                         {"ps", QString::fromUtf8("\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8 US Node")},
                         {"add", "198.51.100.7"},
                         {"port", "443"},
                         {"id", "11111111-2222-3333-4444-555555555555"},
                         {"aid", "0"},
                         {"scy", "auto"},
                         {"net", "ws"},
                         {"type", "none"},
                         {"host", "cdn.example"},
                         {"path", "/ws"},
                         {"tls", "tls"},
                         {"sni", "cdn.example"}};
    const QByteArray json = QJsonDocument(vm).toJson(QJsonDocument::Compact);
    const QString uri = QStringLiteral("vmess://") + QString::fromLatin1(json.toBase64());
    const ParsedConfig p = parseConfigUri(uri);
    CHECK(p.ok);
    CHECK(p.scheme == "vmess");
    CHECK(p.host == "198.51.100.7");
    CHECK(p.port == 443);
    CHECK(p.outbound.value("type").toString() == "vmess");
    CHECK(p.outbound.value("security").toString() == "auto");
    CHECK(p.outbound.value("tls").toObject().value("server_name").toString() == "cdn.example");
    CHECK(p.outbound.value("transport").toObject().value("path").toString() == "/ws");
    CHECK(p.cc == "US");
    CHECK(p.title == "US Node");

    CHECK(!parseConfigUri(QStringLiteral("vmess://not-base64!!!")).ok);
}

void testTrojanAndSs()
{
    const ParsedConfig tr = parseConfigUri(QStringLiteral(
        "trojan://secret%40pass@198.51.100.20:443?sni=t.example&type=tcp&allowInsecure=1#Trojan%20NL"));
    CHECK(tr.ok);
    CHECK(tr.outbound.value("password").toString() == "secret@pass");
    CHECK(tr.outbound.value("tls").toObject().value("insecure").toBool());

    // SIP002 with base64 userinfo
    const QString user = QStringLiteral("aes-256-gcm:pw").toUtf8().toBase64();
    const ParsedConfig ss = parseConfigUri(QStringLiteral("ss://%1@198.51.100.30:8388#SS%20JP").arg(user));
    CHECK(ss.ok);
    CHECK(ss.outbound.value("method").toString() == "aes-256-gcm");
    CHECK(ss.outbound.value("password").toString() == "pw");
    CHECK(ss.port == 8388);

    // Legacy fully base64 form with 2022-blake3 password containing '=' and '/'
    const QString legacy = QStringLiteral("2022-blake3-chacha20-poly1305:qwIky5VjCT9N0Kg0XC2SV/oE4LLmoj2JgA679xSahxI=@43.114.144.204:443");
    const ParsedConfig ss2 = parseConfigUri(QStringLiteral("ss://") + legacy.toUtf8().toBase64());
    CHECK(ss2.ok);
    CHECK(ss2.host == "43.114.144.204");
    CHECK(ss2.outbound.value("method").toString() == "2022-blake3-chacha20-poly1305");
    CHECK(ss2.outbound.value("password").toString() == "qwIky5VjCT9N0Kg0XC2SV/oE4LLmoj2JgA679xSahxI=");
}

void testHy2Tuic()
{
    const ParsedConfig h = parseConfigUri(QStringLiteral(
        "hy2://pass@198.51.100.40:443?sni=h.example&obfs=salamander&obfs-password=op&mport=2000-3000#Hy2%20SG"));
    CHECK(h.ok);
    CHECK(h.scheme == "hysteria2");
    CHECK(h.outbound.value("obfs").toObject().value("type").toString() == "salamander");
    CHECK(h.outbound.value("server_ports").toArray().first().toString() == "2000:3000");

    const ParsedConfig t = parseConfigUri(QStringLiteral(
        "tuic://11111111-2222-3333-4444-555555555555:pass@198.51.100.41:443?sni=t.example&congestion_control=bbr&udp_relay_mode=native#TUIC"));
    CHECK(t.ok);
    CHECK(t.outbound.value("uuid").toString() == "11111111-2222-3333-4444-555555555555");
    CHECK(t.outbound.value("password").toString() == "pass");
    CHECK(t.outbound.value("congestion_control").toString() == "bbr");

    CHECK(schemeLabel("vless") == "VLESS");
    CHECK(schemeLabel("tuic") == "TUIC");
    CHECK(schemeLabel("hysteria2") == "Hy2");
    CHECK(!parseConfigUri("http://example.com").ok);
    CHECK(!parseConfigUri("vless://uuid@host-without-port:abc").ok);
}

void testEngineConfig()
{
    QVector<ServerEntry> entries;
    auto push = [&](const QString &uri, const QString &source) {
        ParsedConfig p = parseConfigUri(uri);
        ServerEntry e;
        e.raw = uri;
        e.sourceId = source;
        e.sourceTitle = source;
        e.cfg = p;
        entries.append(e);
    };
    push(QStringLiteral("vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443"
                        "?security=reality&sni=www.microsoft.com&pbk=key123&sid=aa#A"),
         QStringLiteral("src-a"));
    push(QStringLiteral("trojan://pw@198.51.100.20:443?sni=t.example#B"), QStringLiteral("src-b"));
    push(QStringLiteral("ss://YWVzLTI1Ni1nY206cHc=@198.51.100.30:8388#C"), QStringLiteral("src-b"));

    BuildOptions opt;
    opt.mixedPort = 2080;
    opt.clashPort = 19091;
    opt.secret = "test-secret";
    opt.fragment = true;
    opt.mux = true;

    QStringList tags;
    const QJsonObject cfg = buildEngineConfig(entries, opt, &tags);
    CHECK(tags == QStringList({"s0", "s1", "s2"}));
    const QJsonArray outbounds = cfg.value("outbounds").toArray();
    // 3 proxies + selector + direct
    CHECK(outbounds.size() == 5);
    CHECK(outbounds.first().toObject().value("tag").toString() == "s0");
    // REALITY must not get TLS fragment; plain TLS must.
    const QJsonObject t0 = outbounds.at(0).toObject().value("tls").toObject();
    CHECK(!t0.contains("fragment"));
    CHECK(t0.value("utls").toObject().value("fingerprint").toString() == "chrome");
    const QJsonObject t1 = outbounds.at(1).toObject().value("tls").toObject();
    CHECK(t1.value("fragment").toBool());
    CHECK(t1.value("record_fragment").toBool());
    // Mux on vless/vmess/trojan/ss
    const QJsonObject mux0 = outbounds.at(0).toObject().value("multiplex").toObject();
    CHECK(mux0.value("enabled").toBool());
    CHECK(mux0.value("protocol").toString() == "h2mux");

    QJsonObject selector;
    for (const QJsonValue &v : outbounds) {
        const QJsonObject o = v.toObject();
        if (o.value("type").toString() == "selector")
            selector = o;
    }
    CHECK(selector.value("tag").toString() == "PROXY");
    const QJsonArray selOut = selector.value("outbounds").toArray();
    CHECK(selOut.size() == 3);
    CHECK(selOut.at(0).toString() == "s0");
    CHECK(selector.value("default").toString() == "s0");
    CHECK(cfg.value("route").toObject().value("final").toString() == "PROXY");
    CHECK(cfg.value("experimental").toObject().value("clash_api").toObject().value("secret").toString() == "test-secret");

    // Empty entry list still yields a runnable direct-only config.
    const QJsonObject empty = buildEngineConfig({}, opt, nullptr);
    CHECK(empty.value("route").toObject().value("final").toString() == "direct");

    const QJsonObject tun = buildTunConfig(entries.first(), opt);
    CHECK(tun.value("inbounds").toArray().first().toObject().value("interface_name").toString() == "zuby0");
    CHECK(tun.value("inbounds").toArray().first().toObject().value("auto_route").toBool());
    const QJsonArray rules = tun.value("route").toObject().value("rules").toArray();
    CHECK(rules.size() >= 3);
    CHECK(rules.at(1).toObject().value("action").toString() == "hijack-dns");
    CHECK(rules.at(2).toObject().contains("ip_is_private"));
    CHECK(tun.value("dns").toObject().value("strategy").toString() == "ipv4_only");
    CHECK(tun.value("outbounds").toArray().first().toObject().value("tag").toString() == "proxy");
}

void testModelFilter()
{
    ServerModel model;
    ServerFilterModel filter;
    filter.setSourceModel(&model);

    ServerEntry a;
    a.raw = "a";
    a.sourceId = "s1";
    a.sourceTitle = "Source One";
    a.cfg = parseConfigUri(QStringLiteral(
        "vless://11111111-2222-3333-4444-555555555555@203.0.113.10:443?security=tls#%F0%9F%87%A9%F0%9F%87%AA%20Berlin"));
    ServerEntry b;
    b.raw = "b";
    b.sourceId = "s2";
    b.sourceTitle = "Source Two";
    b.cfg = parseConfigUri(QStringLiteral("trojan://pw@198.51.100.20:443?sni=t.example#Amsterdam"));
    model.setEntries({a, b});
    CHECK(model.rowCount() == 2);
    CHECK(model.entryAt(0)->cfg.cc == "DE");
    filter.setFilterText("berlin");
    CHECK(filter.rowCount() == 1);
    filter.setFilterText("");
    filter.setSourceId("s2");
    CHECK(filter.rowCount() == 1);
    CHECK(filter.index(0, 0).data(ServerModel::TitleRole).toString() == "Amsterdam");
    filter.setSourceId("");
    filter.setFilterText("zzz");
    CHECK(filter.rowCount() == 0);

    model.setPing(1, ServerModel::Ok, 120);
    CHECK(model.pingAt(1) == 120);
    CHECK(model.pingStateAt(1) == ServerModel::Ok);
    model.resetPings();
    CHECK(model.pingStateAt(1) == ServerModel::Unknown);
    CHECK(model.rowForRaw("b") == 1);
    CHECK(model.entryAt(99) == nullptr);
}

// Optional: sweep a directory of real subscription dumps and verify every
// parsed outbound keeps its structural shape.
void sweepSeedDir(const QString &dir)
{
    QDir d(dir);
    int total = 0, ok = 0, rejected = 0;
    QSet<QString> schemes;
    for (const QString &name : d.entryList({"*.txt"}, QDir::Files)) {
        QFile f(d.filePath(name));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        for (const QString &line : QString::fromUtf8(f.readAll()).split('\n')) {
            const QString l = line.trimmed();
            if (!l.contains("://") || l.startsWith('#'))
                continue;
            ++total;
            const ParsedConfig p = parseConfigUri(l);
            if (!p.ok) {
                ++rejected;
                continue;
            }
            ++ok;
            schemes.insert(p.scheme);
            CHECK(p.port > 0 && p.port <= 65535);
            CHECK(!p.host.isEmpty());
            CHECK(!p.outbound.isEmpty());
            const QJsonObject tls = p.outbound.value("tls").toObject();
            if (tls.value("enabled").toBool() && tls.value("reality").toObject().value("enabled").toBool())
                CHECK(!tls.value("reality").toObject().value("public_key").toString().isEmpty());
        }
    }
    std::printf("sweep %s: total=%d ok=%d rejected=%d\n", dir.toUtf8().constData(), total, ok, rejected);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testVless();
    testVmess();
    testTrojanAndSs();
    testHy2Tuic();
    testEngineConfig();
    testModelFilter();
    if (argc > 1)
        sweepSeedDir(QString::fromLocal8Bit(argv[1]));
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "OK", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
