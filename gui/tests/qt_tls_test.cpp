// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <jsonrequester.h>

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QSslSocket>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QNetworkProxy>
#include <QJsonObject>

#include <cstdio>

static bool Run(
    const char *description,
    const QString &url,
    bool post,
    QNetworkReply::NetworkError expected)
{
    JsonRequester requester;
    QEventLoop loop;

    int successes = 0;
    int errors = 0;

    bool valid_json = false;
    bool finished = false;

    auto actual = QNetworkReply::NoError;

    QObject::connect(
        &requester, &JsonRequester::requestFinished,
        &loop,
        [&](const QString &, const QJsonDocument &document)
        {
            ++successes;
            valid_json = document.object().value("ok").toBool();
            finished = true;
            loop.quit();
        });

    QObject::connect(
        &requester, &JsonRequester::requestError,
        &loop,
        [&](const QString &, const QString &,
            QNetworkReply::NetworkError error)
        {
            ++errors;
            actual = error;
            finished = true;
            loop.quit();
        });

    const QString auth = QStringLiteral(
        "Bearer FAKE_TLS_TEST_TOKEN");

    QTimer::singleShot(15000, &loop, &QEventLoop::quit);

    if(post)
        requester.makePostRequest(
            url, auth,
            QStringLiteral("application/json"),
            QStringLiteral("{\"test\":true}"));
    else
        requester.makeGetRequest(url, auth);

    if(!finished)
        loop.exec();

    const bool ok =
        finished &&
        (expected == QNetworkReply::NoError
            ? successes == 1 && errors == 0 && valid_json
            : successes == 0 && errors == 1 &&
              actual == expected);

    std::printf(
        "[%s] %s (network error=%d)\n",
        ok ? "OK" : "FAIL",
        description,
        static_cast<int>(actual));

    return ok;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const auto args = app.arguments();

    if(args.size() != 5)
        return 2;

    if(!QSslSocket::supportsSsl())
    {
        std::puts("[FAIL] Qt TLS backend unavailable");
        return 1;
    }

    std::printf(
        "Qt TLS backend: %s\n",
        QSslSocket::activeBackend().toUtf8().constData());

    // Trust the temporary test CA in this process only.
    const auto certificates =
        QSslCertificate::fromPath(args.at(1));

    if(certificates.size() != 1)
    {
        std::puts("[FAIL] Test CA unavailable");
        return 1;
    }

    auto config = QSslConfiguration::defaultConfiguration();

    config.setCaCertificates(certificates);

    QSslConfiguration::setDefaultConfiguration(config);

    QNetworkProxy::setApplicationProxy(
        QNetworkProxy(QNetworkProxy::NoProxy));

    const QString good =
        "https://127.0.0.1:" + args.at(2);

    const QString wrong_host =
        "https://127.0.0.1:" + args.at(3);

    const QString untrusted =
        "https://127.0.0.1:" + args.at(4);

    bool ok = true;

    ok &= Run(
        "Trusted HTTPS GET accepted",
        good + "/valid",
        false,
        QNetworkReply::NoError);

    ok &= Run(
        "Trusted HTTPS POST accepted",
        good + "/valid",
        true,
        QNetworkReply::NoError);

    ok &= Run(
        "Untrusted certificate rejected",
        untrusted + "/valid",
        true,
        QNetworkReply::SslHandshakeFailedError);

    ok &= Run(
        "Wrong certificate hostname rejected",
        wrong_host + "/valid",
        true,
        QNetworkReply::SslHandshakeFailedError);

    ok &= Run(
        "Plain HTTP rejected",
        "http://127.0.0.1:" + args.at(2) + "/valid",
        true,
        QNetworkReply::ProtocolFailure);

    ok &= Run(
        "Redirect rejected",
        good + "/redirect",
        true,
        QNetworkReply::ProtocolFailure);

    return ok ? 0 : 1;
}
