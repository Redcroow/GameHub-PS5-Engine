#include "psnaccountid.h"
#include "jsonrequester.h"
#include <psnauthflow.h>

#include <qjsonobject.h>
#include <QObject>
#include <QDebug>
PSNAccountID::PSNAccountID(Settings *settings, QObject *parent)
    : QObject(parent)
    , settings(settings)
{
    bound_to_settings = settings != nullptr;
    connect(this, &PSNAccountID::Finished, this, [this]() {
        Settings::EndPsnOperation(this);
    });
    if(settings)
        request_revision = settings->GetPsnCredentialsRevision();
    basicAuthHeader = JsonRequester::generateBasicAuthHeader(PSNAuth::CLIENT_ID, PSNAuth::CLIENT_SECRET);
}

void PSNAccountID::GetPsnAccountId(QString redirectCode) {
    // Do not finish the original request on a repeated call to this object.
    if(Settings::IsPsnOperationOwner(this))
        return;

    if(!Settings::TryBeginPsnOperation(this))
    {
        emit AccountIDError(QStringLiteral("Another PSN operation is already in progress."));
        emit Finished();
        return;
    }

    if(!settings)
    {
        emit Finished();
        return;
    }

    pending = {};
    request_revision = settings->GetPsnCredentialsRevision();
    QString body = GameHub::EncodePsnForm({
        {"grant_type", "authorization_code"},
        {"code", redirectCode},
        {"scope", "psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update"},
        {"redirect_uri",
          QString::fromStdString(PSNAuth::REDIRECT_PAGE)}
    });
    JsonRequester* requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNAccountID::handleAccessTokenResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNAccountID::handleErrorResponse);
    requester->makePostRequest(PSNAuth::TOKEN_URL, basicAuthHeader, "application/x-www-form-urlencoded", std::move(body));
}

void PSNAccountID::handleAccessTokenResponse(const QString& /*url*/, const QJsonDocument& jsonDocument) {
    if(!settings ||
       request_revision != settings->GetPsnCredentialsRevision())
    {
        pending = {};
        emit Finished();
        return;
    }

    QJsonObject object = jsonDocument.object();
    QString access_token = object.value("access_token").toString();
    QString refresh_token = object.value("refresh_token").toString();
    QDateTime currentTime = QDateTime::currentDateTime();
    auto secondsLeft = object.value("expires_in").toInt();
    QDateTime expiry = currentTime.addSecs(secondsLeft);
    QString access_token_expiry = expiry.toString(settings->GetTimeFormat());
    if(access_token.trimmed().isEmpty() ||
       refresh_token.trimmed().isEmpty() ||
       secondsLeft <= 0 ||
       !expiry.isValid())
    {
        emit AccountIDError(QStringLiteral("Invalid PSN token response."));
        emit Finished();
        return;
    }

    pending.accessToken = access_token;
    pending.refreshToken = refresh_token;
    pending.expiry = access_token_expiry;

    QString accountInfoUrl = QString("%1/%2").arg(PSNAuth::TOKEN_URL).arg(access_token);
    JsonRequester* requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNAccountID::handUserIDResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNAccountID::handleErrorResponse);
    requester->makeGetRequest(accountInfoUrl, basicAuthHeader, "application/json");
}

void PSNAccountID::handUserIDResponse(const QString& /*url*/, const QJsonDocument& jsonDocument) {
    if(!settings ||
       request_revision != settings->GetPsnCredentialsRevision())
    {
        pending = {};
        emit Finished();
        return;
    }

    QJsonObject object = jsonDocument.object();
    QString user_id = object.value("user_id").toString();
    bool valid = false;
    quint64 id = user_id.toULongLong(&valid, 10);

    if(!valid || id == 0 || user_id != QString::number(id))
    {
        pending = {};
        emit AccountIDError(QStringLiteral("Invalid PSN account ID."));
        emit Finished();
        return;
    }

    QByteArray bytes(8, '\0');

    for(int i = 0; i < 8; ++i)
    {
        bytes[i] = static_cast<char>(id & 0xff);
        id >>= 8;
    }

    pending.accountId = QString::fromLatin1(bytes.toBase64());

    if(!settings->StorePsnCredentials(pending))
    {
        pending = {};
        emit AccountIDError(QStringLiteral("Failed to store PSN credentials securely."));
        emit Finished();
        return;
    }

    const QString account_id = pending.accountId;
    pending = {};

    emit AccountIDResponse(account_id);
    emit Finished();
}

void PSNAccountID::handleErrorResponse(const QString& /*url*/, const QString& /*error*/, const QNetworkReply::NetworkError& err) {
    pending = {};

    if(bound_to_settings &&
       (!settings ||
        request_revision != settings->GetPsnCredentialsRevision()))
    {
        emit Finished();
        return;
    }

    emit AccountIDError(QStringLiteral("PSN authentication failed (network error %1).").arg(static_cast<int>(err)));
    emit Finished();
}
