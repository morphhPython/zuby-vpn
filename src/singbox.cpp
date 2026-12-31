#include "singbox.h"

#include <QJsonArray>

namespace {

void applyOptions(QJsonObject &out, const BuildOptions &opt)
{
    const QString type = out.value("type").toString();
    if (opt.fragment && out.contains("tls")) {
        QJsonObject tls = out.value("tls").toObject();
        const bool reality = tls.value("reality").toObject().value("enabled").toBool();
        if (!reality && tls.value("enabled").toBool()) {
            tls["fragment"] = true;
            tls["record_fragment"] = true;
            out["tls"] = tls;
        }
    }
    if (opt.mux && !out.contains("multiplex")
        && (type == "vless" || type == "vmess" || type == "trojan" || type == "shadowsocks")) {
        out["multiplex"] = QJsonObject{{"enabled", true}, {"protocol", "h2mux"},
                                       {"max_streams", 8}};
    }
}

} // namespace

QJsonObject tunedOutbound(const ServerEntry &entry, const BuildOptions &opt)
{
    QJsonObject ob = entry.cfg.outbound;
    applyOptions(ob, opt);
    return ob;
}

QJsonObject buildEngineConfig(const QVector<ServerEntry> &entries, const BuildOptions &opt,
                              QStringList *tagsOut)
{
    QJsonArray outbounds;
    QJsonArray tags;
    for (int i = 0; i < entries.size(); ++i) {
        QJsonObject ob = tunedOutbound(entries.at(i), opt);
        const QString tag = QStringLiteral("s%1").arg(i);
        ob["tag"] = tag;
        outbounds.append(ob);
        tags.append(tag);
    }
    if (tagsOut)
        *tagsOut = tags.isEmpty() ? QStringList{} : [&] {
            QStringList l;
            for (const QJsonValue &v : tags)
                l.append(v.toString());
            return l;
        }();

    if (!tags.isEmpty()) {
        outbounds.append(QJsonObject{{"type", "selector"}, {"tag", "PROXY"},
                                     {"outbounds", tags}, {"default", tags.first()}});
    }
    outbounds.append(QJsonObject{{"type", "direct"}, {"tag", "direct"}});

    QJsonObject cfg;
    cfg["log"] = QJsonObject{{"level", "warn"}, {"timestamp", false}};
    cfg["inbounds"] = QJsonArray{
        QJsonObject{{"type", "mixed"}, {"tag", "mixed-in"}, {"listen", "127.0.0.1"},
                    {"listen_port", opt.mixedPort}}};
    cfg["outbounds"] = outbounds;
    // No auto_detect_interface here: binding direct sockets to the physical NIC
    // bypasses system VPNs (e.g. Mullvad) and their firewall drops the packets.
    QJsonObject route{{"final", tags.isEmpty() ? QStringLiteral("direct") : QStringLiteral("PROXY")},
                      {"rules", QJsonArray{QJsonObject{{"ip_is_private", true},
                                                      {"outbound", "direct"}}}}};
    cfg["route"] = route;
    cfg["experimental"] = QJsonObject{
        {"clash_api", QJsonObject{{"external_controller",
                                   QStringLiteral("127.0.0.1:%1").arg(opt.clashPort)},
                                  {"secret", opt.secret}}}};
    return cfg;
}

QJsonObject buildTunConfig(const ServerEntry &entry, const BuildOptions &opt)
{
    QJsonObject proxy = tunedOutbound(entry, opt);
    proxy["tag"] = "proxy";
    QJsonObject direct{{"type", "direct"}, {"tag", "direct"}};

    QJsonObject tun{{"type", "tun"}, {"tag", "tun-in"}, {"interface_name", "zuby0"},
                    {"address", QJsonArray{"172.19.0.1/30"}}, {"auto_route", true},
                    {"strict_route", false},
#ifdef Q_OS_WIN
                    {"stack", "gvisor"}
#else
                    {"stack", "mixed"}
#endif
    };

    QJsonObject cfg;
    cfg["log"] = QJsonObject{{"level", "warn"}, {"timestamp", false}};
    cfg["inbounds"] = QJsonArray{tun};
    cfg["outbounds"] = QJsonArray{proxy, direct};
    // hijack-dns must come before ip_is_private: the system resolver usually
    // points at the LAN router, and a private-IP rule first would leak DNS
    // in cleartext instead of sending it through the proxy.
    cfg["route"] = QJsonObject{
        {"final", "proxy"},
        {"auto_detect_interface", true},
        {"default_domain_resolver", "dns-direct"},
        {"rules", QJsonArray{QJsonObject{{"action", "sniff"}},
                             QJsonObject{{"protocol", "dns"}, {"action", "hijack-dns"}},
                             QJsonObject{{"ip_is_private", true}, {"outbound", "direct"}}}}};
    // ipv4_only: the TUN carries no IPv6 address, so AAAA answers would
    // black-hole connections (Discord voice, CDNs) until they time out.
    cfg["dns"] = QJsonObject{
        {"servers", QJsonArray{
                        QJsonObject{{"type", "udp"}, {"tag", "dns-direct"}, {"server", "1.1.1.1"}},
                        QJsonObject{{"type", "udp"}, {"tag", "dns-remote"}, {"server", "1.1.1.1"},
                                    {"detour", "proxy"}}}},
        {"final", "dns-remote"},
        {"strategy", "ipv4_only"}};
    return cfg;
}
