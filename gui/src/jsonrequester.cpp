#include "jsonrequester.h"
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QSslConfiguration>
#include <QSslSocket>

namespace {
constexpr int kRequestTimeoutMs = 10000;
}

JsonRequester::JsonRequester(QObject* parent) : QObject(parent), networkManager(new QNetworkAccessManager(this)) {
    connect(networkManager, &QNetworkAccessManager::finished, this, &JsonRequester::onRequestFinished);
}

QString JsonRequester::generateBearerAuthHeader(QString bearerToken) {
    return QString("Bearer %1").arg(bearerToken);
}

QString JsonRequester::generateBasicAuthHeader(QString username, QString password) {
    QString combined = QString("%1:%2").arg(username).arg(password);
    QString authHeader = "Basic " + combined.toUtf8().toBase64();
    return authHeader;
}

void JsonRequester::makePostRequest(const QString& url, const QString& authHeader, const QString contentType,
                                    const QString body) {
    makeRequest(true, url, authHeader, contentType, body);
}

void JsonRequester::makeGetRequest(const QString& url, const QString& authHeader, const QString contentType) {
    makeRequest(false, url, authHeader, contentType, nullptr);
}

void JsonRequester::makeRequest(bool post, const QString& url, const QString& authHeader, const QString contentType,
                                const QString body) {
    const QUrl q_url(url);

    if(!q_url.isValid() ||
       q_url.scheme() != QStringLiteral("https") ||
       q_url.host().isEmpty() ||
       !q_url.userInfo().isEmpty())
    {
        emit requestError(
            url,
            QStringLiteral("Invalid secure request URL."),
            QNetworkReply::ProtocolFailure);

        return;
    }

    QNetworkRequest request(q_url);

    auto ssl = request.sslConfiguration();

    ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);
    ssl.setProtocol(QSsl::TlsV1_2OrLater);

    request.setSslConfiguration(ssl);

    request.setAttribute(
        QNetworkRequest::RedirectPolicyAttribute,
        QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Authorization", authHeader.toUtf8());
    request.setRawHeader("Content-Type", contentType.toUtf8());

    QNetworkReply* reply;
    if (post) {
        QByteArray postData = body.toUtf8();
        reply = networkManager->post(request, postData);
    } else {
        reply = networkManager->get(request);
    }

    QTimer* timeoutTimer = new QTimer(reply);
    timeoutTimer->setSingleShot(true);
    connect(timeoutTimer, &QTimer::timeout, reply, [reply]() {
        if (!reply->isFinished()) {
            reply->setProperty("timed_out", true);
            reply->abort();
        }
    });
    timeoutTimer->start(kRequestTimeoutMs);

    currentReplies.insert(reply, url);
}

void JsonRequester::onRequestFinished(QNetworkReply* reply) {
    const QString url = currentReplies.value(reply);
    currentReplies.remove(reply);

    if (reply->error() == QNetworkReply::NoError) {
        const int status = reply->attribute(
            QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if(status < 200 || status >= 300)
        {
            emit requestError(
                url,
                QStringLiteral("Unexpected HTTP response."),
                QNetworkReply::ProtocolFailure);
        }
        else
        {
            const QByteArray data = reply->readAll();
            const QJsonDocument jsonDocument =
                QJsonDocument::fromJson(data);

            emit requestFinished(url, jsonDocument);
        }
    } else {
        const bool timedOut = reply->property("timed_out").toBool();
        const QString errorString = timedOut ? QStringLiteral("Request timed out") : reply->errorString();
        emit requestError(url, errorString, reply->error());
    }

    reply->deleteLater();
}
