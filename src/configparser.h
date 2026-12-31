#pragma once

#include <QJsonObject>
#include <QString>

struct ParsedConfig {
    bool ok = false;
    QString error;
    QString scheme;      // vless | vmess | trojan | shadowsocks | hysteria2 | tuic
    QJsonObject outbound; // sing-box outbound, without "tag"
    QString name;        // raw display name
    QString flag;        // flag emoji
    QString cc;          // ISO country code parsed from flag
    QString title;       // display name without flag
    QString host;
    int port = 0;
};

ParsedConfig parseConfigUri(const QString &uri);
QString schemeLabel(const QString &scheme);
