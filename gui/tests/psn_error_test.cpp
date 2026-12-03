// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "psnaccountid.h"
#include "psntoken.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QNetworkReply>
#include <QString>

#include <iostream>

using NetworkError = QNetworkReply::NetworkError;

static const QString fakeUrl =
    QStringLiteral("https://example.invalid/FAKE_ACCESS_TOKEN");

static const QString fakeError =
    QStringLiteral("FAKE_REFRESH_TOKEN FAKE_ACCESS_TOKEN");

static bool invokeError(QObject *object, NetworkError error)
{
    return QMetaObject::invokeMethod(
        object,
        "handleErrorResponse",
        Qt::DirectConnection,
        Q_ARG(QString, fakeUrl),
        Q_ARG(QString, fakeError),
        Q_ARG(QNetworkReply::NetworkError, error)
    );
}

static bool checkAccountError(NetworkError error)
{
    PSNAccountID account(nullptr);

    int errors = 0;
    int finished = 0;
    int success = 0;
    QString message;

    QObject::connect(
        &account, &PSNAccountID::AccountIDError,
        [&](const QString &value) {
            ++errors;
            message = value;
        });

    QObject::connect(
        &account, &PSNAccountID::Finished,
        [&]() { ++finished; });

    QObject::connect(
        &account, &PSNAccountID::AccountIDResponse,
        [&](const QString &) { ++success; });

    const bool invoked = invokeError(&account, error);

    const QString expected =
        QStringLiteral(
            "PSN authentication failed (network error %1)."
        ).arg(static_cast<int>(error));

    return invoked
        && errors == 1
        && finished == 1
        && success == 0
        && message == expected
        && !message.contains(fakeUrl)
        && !message.contains("FAKE_ACCESS_TOKEN")
        && !message.contains("FAKE_REFRESH_TOKEN");
}

static bool checkTokenError(NetworkError error)
{
    PSNToken token(nullptr);

    int errors = 0;
    int finished = 0;
    int unauthorized = 0;
    int success = 0;
    QString message;

    QObject::connect(
        &token, &PSNToken::PSNTokenError,
        [&](const QString &value) {
            ++errors;
            message = value;
        });

    QObject::connect(
        &token, &PSNToken::Finished,
        [&]() { ++finished; });

    QObject::connect(
        &token, &PSNToken::UnauthorizedError,
        [&]() { ++unauthorized; });

    QObject::connect(
        &token, &PSNToken::PSNTokenSuccess,
        [&]() { ++success; });

    const bool invoked = invokeError(&token, error);

    const QString expected =
        QStringLiteral(
            "PSN token request failed (network error %1)."
        ).arg(static_cast<int>(error));

    const int expectedUnauthorized =
        error == QNetworkReply::ProtocolInvalidOperationError
        ? 1 : 0;

    return invoked
        && errors == 1
        && finished == 1
        && success == 0
        && unauthorized == expectedUnauthorized
        && message == expected
        && !message.contains(fakeUrl)
        && !message.contains("FAKE_ACCESS_TOKEN")
        && !message.contains("FAKE_REFRESH_TOKEN");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    int passed = 0;
    int total = 0;

    auto run = [&](const char *name, bool result) {
        ++total;
        if (result)
            ++passed;

        std::cout << (result ? "[PASS] " : "[FAIL] ")
                  << name << std::endl;
    };

    run("Account: host not found",
        checkAccountError(QNetworkReply::HostNotFoundError));

    run("Account: timeout",
        checkAccountError(QNetworkReply::TimeoutError));

    run("Account: invalid operation",
        checkAccountError(
            QNetworkReply::ProtocolInvalidOperationError));

    run("Token: host not found",
        checkTokenError(QNetworkReply::HostNotFoundError));

    run("Token: timeout",
        checkTokenError(QNetworkReply::TimeoutError));

    run("Token: unauthorized signal",
        checkTokenError(
            QNetworkReply::ProtocolInvalidOperationError));

    std::cout << passed << "/" << total
              << " tests passed" << std::endl;

    return passed == total ? 0 : 1;
}
