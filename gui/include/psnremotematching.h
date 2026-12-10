// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QRegularExpression>

namespace GameHub {
struct RemoteDevice {
    QByteArray uid;
    QString name;
    bool enabled;
};
struct LocalConsoleIdentity {
    QString id;
    QString name;
};

// A name is a hint, not proof of identity. Never persist these candidates or
// use them as authorization to stream. Confirm the console identity separately.
inline QMap<QString, QByteArray> RemoteCandidates(
    const QList<LocalConsoleIdentity> &local, const QList<RemoteDevice> &remote)
{
    QMap<QString, QByteArray> matches;
    QMap<QString, int> local_names, remote_names;
    QSet<QString> ids;
    QSet<QByteArray> uids;
    static const QRegularExpression id_pattern(QStringLiteral("\\A[0-9a-f]{12}\\z"));
    for(const auto &row : local) {
        if(!id_pattern.match(row.id).hasMatch() || row.id == "000000000000" || ids.contains(row.id))
            return {};
        ids.insert(row.id);
        ++local_names[row.name];
    }
    for(const auto &row : remote) {
        if(row.uid.size() != 32 || row.uid == QByteArray(32, '\0') || uids.contains(row.uid))
            return {};
        uids.insert(row.uid);
        // Disabled devices still count toward ambiguity.
        ++remote_names[row.name];
    }
    for(const auto &row : local) {
        if(row.name.trimmed().isEmpty() || local_names.value(row.name) != 1 ||
           remote_names.value(row.name) != 1)
            continue;
        for(const auto &device : remote)
            if(device.enabled && device.name == row.name)
                matches.insert(row.id, device.uid);
    }
    return matches;
}
}
