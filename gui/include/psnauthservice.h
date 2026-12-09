// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QJsonObject>

class Settings;
class PSNAccountID;

namespace GameHub
{
class PsnAuthService final : public QObject
{
    Q_OBJECT

public:
    explicit PsnAuthService(
        Settings &settings,
        QObject *parent = nullptr);

    ~PsnAuthService() override;

    QUrl BeginLogin();
    bool SubmitRedirect(const QByteArray &redirect);
    bool Cancel();
    QJsonObject GetStatus() const;

signals:
    void Changed();

private:
    bool Busy() const;

    void SetPhase(
        const QString &phase,
        const QString &error = {});

    void DisposeRequest();

    Settings &settings;
    QTimer redirect_timer;
    QPointer<PSNAccountID> request;

    QString phase = QStringLiteral("idle");
    QString error;
    QString expected_state;

    quint64 login_revision = 0;
    bool exchange_succeeded = false;
};
}
