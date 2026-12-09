#include "psntoken.h"
#include "psnaccountid.h"
#include <qjsonobject.h>
#include "jsonrequester.h"
#include <psnauthflow.h>

#include <QObject>
#include <QDateTime>
#include <QDebug>

PSNToken::PSNToken(Settings *settings, QObject *parent)
    : QObject(parent)
    , settings(settings)
{
    bound_to_settings = settings != nullptr;
    connect(this, &PSNToken::Finished, this, [this]() {
        Settings::EndPsnOperation(this);
    });
    if(settings)
        request_revision = settings->GetPsnCredentialsRevision();
    basicAuthHeader = JsonRequester::generateBasicAuthHeader(PSNAuth::CLIENT_ID, PSNAuth::CLIENT_SECRET);
}


void PSNToken::RefreshPsnToken(QString refreshToken) {
    // Do not finish the original request on a repeated call to this object.
    if(Settings::IsPsnOperationOwner(this))
        return;

    if(!Settings::TryBeginPsnOperation(this))
    {
        emit PSNTokenError(QStringLiteral("Another PSN operation is already in progress."));
        emit Finished();
        return;
    }

    if(!settings ||
       refreshToken.isEmpty() ||
       refreshToken != settings->GetPsnRefreshToken())
    {
        emit PSNTokenError(QStringLiteral("No valid PSN credentials."));
        emit Finished();
        return;
    }

    request_revision = settings->GetPsnCredentialsRevision();
    QString body = GameHub::EncodePsnForm({
        {"grant_type", "refresh_token"},
        {"refresh_token", refreshToken},
        {"scope", "psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update"},
        {"redirect_uri",
          QString::fromStdString(PSNAuth::REDIRECT_PAGE)}
    });
    JsonRequester* requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNToken::handleAccessTokenResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNToken::handleErrorResponse);
    requester->makePostRequest(PSNAuth::TOKEN_URL, basicAuthHeader, "application/x-www-form-urlencoded", std::move(body));
}

void PSNToken::handleAccessTokenResponse(const QString& /*url*/, const QJsonDocument& jsonDocument) {
    if(!settings ||
       request_revision != settings->GetPsnCredentialsRevision())
    {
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
    PsnCredentials credentials = settings->GetPsnCredentials();

    if(!object.contains("refresh_token"))
        refresh_token = credentials.refreshToken;

    if(access_token.trimmed().isEmpty() ||
       refresh_token.trimmed().isEmpty() ||
       credentials.accountId.isEmpty() ||
       secondsLeft <= 0 ||
       !expiry.isValid())
    {
        emit PSNTokenError(QStringLiteral("Invalid PSN token refresh response."));
        emit Finished();
        return;
    }

    credentials.accessToken = access_token;
    credentials.refreshToken = refresh_token;
    credentials.expiry = access_token_expiry;

    if(!settings->StorePsnCredentials(credentials))
    {
        emit PSNTokenError(QStringLiteral("Failed to store refreshed PSN credentials securely."));
        emit Finished();
        return;
    }
    emit PSNTokenSuccess();
    emit Finished();
}

void PSNToken::handleErrorResponse(const QString& /*url*/, const QString& /*error*/, const QNetworkReply::NetworkError& err) {
    if(bound_to_settings &&
       (!settings ||
        request_revision != settings->GetPsnCredentialsRevision()))
    {
        emit Finished();
        return;
    }

    emit PSNTokenError(QStringLiteral("PSN token request failed (network error %1).").arg(static_cast<int>(err)));
    if(err == QNetworkReply::ProtocolInvalidOperationError)
        emit UnauthorizedError();
    emit Finished();
}