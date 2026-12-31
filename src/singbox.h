#pragma once

#include "servermodel.h"

#include <QJsonObject>
#include <QStringList>

struct BuildOptions {
    int mixedPort = 2080;
    int clashPort = 19091;
    QString secret = QStringLiteral("zuby-local");
    bool fragment = false;
    bool mux = false;
};

QJsonObject buildEngineConfig(const QVector<ServerEntry> &entries, const BuildOptions &opt,
                              QStringList *tagsOut = nullptr);
QJsonObject buildTunConfig(const ServerEntry &entry, const BuildOptions &opt);
QJsonObject tunedOutbound(const ServerEntry &entry, const BuildOptions &opt);
