// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QJsonObject>
#include <psnremotematching.h>

class Settings;
class PSNToken;

namespace GameHub {
class PsnRemoteDiscovery final : public QObject {
    Q_OBJECT
public:
    explicit PsnRemoteDiscovery(Settings &settings);
    ~PsnRemoteDiscovery() override;
    QString Begin();
    QJsonObject GetStatus() const;
    QString ResolveCandidate(const QString &id) const;
signals:
    void Changed();
private:
    struct Result {
        bool ok = false;
        QList<RemoteDevice> devices;
    };
    static Result ListDevices(const QByteArray &token);
    void Fetch();
    void Finish(const QString &error = {});
    void DisposeToken();
    QMap<QString, QByteArray> CurrentCandidates() const;
    bool SnapshotFresh() const;
    Settings &settings;
    QFutureWatcher<Result> watcher;
    QPointer<PSNToken> refresh;
    QTimer refresh_timeout;
    QElapsedTimer age;
    QList<RemoteDevice> devices;
    quint64 revision = 0;
    bool refresh_succeeded = false;
    QString phase = QStringLiteral("idle");
    QString error;
};
}
