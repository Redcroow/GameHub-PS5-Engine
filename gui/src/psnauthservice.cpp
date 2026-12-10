// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <psnauthservice.h>
#include <psnauthflow.h>
#include <psnaccountid.h>
#include <settings.h>

#include <chiaki/remote/holepunch.h>

#include <QDateTime>
#include <QUuid>
#include <QUrlQuery>
#include <algorithm>

namespace GameHub
{
PsnAuthService::PsnAuthService(
    Settings &settings,
    QObject *parent)
    : QObject(parent), settings(settings)
{
    redirect_timer.setSingleShot(true);

    connect(&redirect_timer, &QTimer::timeout,
            this, [this] {
        if(!Busy())
            return;

        const bool exchanging =
            phase == QStringLiteral("exchanging");

        expected_state.clear();
        DisposeRequest();
        Settings::EndPsnOperation(this);

        SetPhase(
            QStringLiteral("failed"),
            exchanging
                ? QStringLiteral("exchange_timeout")
                : QStringLiteral("login_timeout"));
    });
}

PsnAuthService::~PsnAuthService()
{
    redirect_timer.stop();
    expected_state.clear();
    DisposeRequest();
    Settings::EndPsnOperation(this);
}

bool PsnAuthService::Busy() const
{
    return phase == QStringLiteral("awaiting_redirect") ||
           phase == QStringLiteral("exchanging");
}

void PsnAuthService::SetPhase(
    const QString &next,
    const QString &next_error)
{
    phase = next;
    error = next_error;

    emit Changed();
}

QUrl PsnAuthService::BeginLogin()
{
    if(Busy() || Settings::HasActivePsnOperation())
        return {};

    char duid[CHIAKI_DUID_STR_SIZE] = {};
    size_t duid_size = sizeof(duid);

    chiaki_holepunch_generate_client_device_uid(
        duid, &duid_size);

    const auto end =
        std::find(duid, duid + sizeof(duid), '\0');

    if(end == duid || end == duid + sizeof(duid))
    {
        SetPhase(
            QStringLiteral("failed"),
            QStringLiteral("device_identity_failed"));

        return {};
    }

    expected_state =
        QUuid::createUuid().toString(QUuid::WithoutBraces);

    QUrl url(PSNAuth::LOGIN_URL);
    QUrlQuery query(url);

    query.removeAllQueryItems(QStringLiteral("duid"));
    query.removeAllQueryItems(QStringLiteral("state"));

    query.addQueryItem(
        QStringLiteral("duid"),
        QString::fromLatin1(
            duid, static_cast<int>(end - duid)));

    query.addQueryItem(
        QStringLiteral("state"),
        expected_state);

    url.setQuery(query);

    if(!url.isValid() ||
       url.scheme() != QStringLiteral("https"))
    {
        expected_state.clear();

        SetPhase(
            QStringLiteral("failed"),
            QStringLiteral("login_url_failed"));

        return {};
    }

    // Reserve the PSN operation during browser authentication.
    if(!Settings::TryBeginPsnOperation(this))
    {
        expected_state.clear();
        return {};
    }

    login_revision = settings.GetPsnCredentialsRevision();

    redirect_timer.start(5 * 60 * 1000);

    SetPhase(QStringLiteral("awaiting_redirect"));

    return url;
}

bool PsnAuthService::SubmitRedirect(
    const QByteArray &redirect)
{
    if(phase != QStringLiteral("awaiting_redirect"))
        return false;

    QString code;

    const auto result = ParsePsnRedirect(
        redirect,
        QUrl(QString::fromStdString(PSNAuth::REDIRECT_PAGE)),
        expected_state,
        code);

    if(result == PsnRedirectResult::Invalid)
        return false;

    redirect_timer.stop();
    expected_state.clear();

    if(result == PsnRedirectResult::Denied)
    {
        Settings::EndPsnOperation(this);

        SetPhase(
            QStringLiteral("failed"),
            QStringLiteral("authorization_denied"));

        return true;
    }

    if(!Settings::IsPsnOperationOwner(this) ||
       login_revision != settings.GetPsnCredentialsRevision())
    {
        Settings::EndPsnOperation(this);

        SetPhase(
            QStringLiteral("failed"),
            QStringLiteral("login_invalidated"));

        return false;
    }

    exchange_succeeded = false;

    auto *account = new PSNAccountID(&settings, this);
    request = account;

    connect(account, &PSNAccountID::AccountIDResponse,
            this, [this](const QString &) {
        exchange_succeeded = true;
    });

    connect(account, &PSNAccountID::Finished,
            this, [this, account] {
        if(request.data() != account)
            return;

        const bool succeeded = exchange_succeeded;

        redirect_timer.stop();
        request.clear();
        account->deleteLater();

        if(succeeded)
            SetPhase(QStringLiteral("succeeded"));
        else
            SetPhase(
                QStringLiteral("failed"),
                QStringLiteral("authentication_failed"));
    });

    SetPhase(QStringLiteral("exchanging"));

    if(request.data() != account)
        return false;

    // Transfer ownership on the same Qt thread.
    // PSNAccountID acquires the native operation lock itself.
    Settings::EndPsnOperation(this);

    redirect_timer.start(60 * 1000);

    account->GetPsnAccountId(code);
    return true;
}

void PsnAuthService::DisposeRequest()
{
    auto *account = request.data();

    request.clear();
    exchange_succeeded = false;

    if(account)
    {
        disconnect(account, nullptr, this, nullptr);

        // Destroy the requester and its network manager.
        // The Settings operation owner is a QPointer.
        delete account;
    }
}

bool PsnAuthService::Cancel()
{
    if(!Busy())
        return false;

    redirect_timer.stop();
    expected_state.clear();
    DisposeRequest();
    Settings::EndPsnOperation(this);

    SetPhase(QStringLiteral("cancelled"));

    return true;
}

QJsonObject PsnAuthService::GetStatus() const
{
    const auto credentials = settings.GetPsnCredentials();

    const bool stored =
        !credentials.accessToken.isEmpty() &&
        !credentials.refreshToken.isEmpty() &&
        !credentials.accountId.isEmpty();

    const auto expiry = QDateTime::fromString(
        credentials.expiry,
        settings.GetTimeFormat());

    return {
        {"phase", phase},
        {"error", error},
        {"credentialsStored", stored},
        {"accessTokenExpired",
            stored &&
            (!expiry.isValid() ||
             expiry <= QDateTime::currentDateTime())}
    };
}
}
