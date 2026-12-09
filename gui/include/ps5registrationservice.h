// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <chiaki/regist.h>

#include <QObject>
#include <QTimer>
#include <QJsonObject>
#include <QString>

class Settings;

namespace GameHub
{
class Ps5RegistrationService final : public QObject
{
    Q_OBJECT

public:
    struct NativeOperations
    {
        decltype(&chiaki_regist_start) start =
            &chiaki_regist_start;

        decltype(&chiaki_regist_stop) stop =
            &chiaki_regist_stop;

        decltype(&chiaki_regist_fini) finish =
            &chiaki_regist_fini;
    };

    explicit Ps5RegistrationService(
        Settings &settings,
        QObject *parent = nullptr);

    Ps5RegistrationService(
        Settings &settings,
        NativeOperations operations,
        QObject *parent = nullptr);

    ~Ps5RegistrationService() override;

    // The address must be resolved from native discovery.
    // It must never be supplied directly by React.
    bool Begin(
        const QString &console_id,
        const QString &address,
        const QString &pin);

    bool Cancel();
    QJsonObject GetStatus() const;

signals:
    void Changed();

private:
    static void NativeCallback(
        ChiakiRegistEvent *event,
        void *user);

    static void NativeLog(
        ChiakiLogLevel,
        const char *,
        void *);

    void Complete(
        quint64 generation,
        ChiakiRegistEventType result,
        bool has_host,
        const ChiakiRegisteredHost &host);

    void SetPhase(
        const QString &phase,
        const QString &error = {});

    void RequestStop(const QString &reason);

    Settings &settings;
    NativeOperations operations;

    ChiakiRegist registration{};
    ChiakiLog log{};

    QTimer timeout;

    bool active = false;
    bool stopping = false;

    quint64 generation = 0;
    quint64 credentials_revision = 0;

    QString console_id;
    QString phase = QStringLiteral("idle");
    QString error;
    QString stop_reason;
};
}
