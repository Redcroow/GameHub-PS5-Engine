// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "sessionlog.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QByteArray>

#include <iostream>

static bool checkSessionLog(bool requestedSanitization)
{
    QTemporaryDir directory;

    if (!directory.isValid())
        return false;

    const QString filename =
        directory.filePath("session-test.log");

    {
        SessionLog log(
            nullptr,
            CHIAKI_LOG_ALL,
            filename,
            requestedSanitization
        );

        CHIAKI_LOGI(
            log.GetChiakiLog(),
            "Connection established at 192.0.2.123"
        );

        CHIAKI_LOGI(
            log.GetChiakiLog(),
            "account_id=FAKE_ACCOUNT_ABC"
        );

        CHIAKI_LOGI(
            log.GetChiakiLog(),
            "Key: 0123456789abcdef0123456789abcdef"
        );

        log.PrepareShutdown();

        CHIAKI_LOGI(
            log.GetChiakiLog(),
            "After shutdown: 192.0.2.123"
        );
    }

    QFile file(filename);

    if (!file.open(QIODevice::ReadOnly))
        return false;

    const QByteArray content = file.readAll();

    return
        !content.contains("192.0.2.123")
        && !content.contains("FAKE_ACCOUNT_ABC")
        && !content.contains(
            "0123456789abcdef0123456789abcdef")
        && content.contains("<redacted-ipv4>")
        && content.contains("account_id=<redacted>")
        && content.contains("<redacted-hex>")
        && content.contains("Connection established")
        && !content.contains("After shutdown");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const bool enabled = checkSessionLog(true);
    const bool disabled = checkSessionLog(false);

    std::cout
        << (enabled ? "[PASS]" : "[FAIL]")
        << " Session log with sanitize=true"
        << std::endl;

    std::cout
        << (disabled ? "[PASS]" : "[FAIL]")
        << " Session log with sanitize=false"
        << std::endl;

    const int passed =
        static_cast<int>(enabled)
        + static_cast<int>(disabled);

    std::cout << passed << "/2 tests passed"
              << std::endl;

    return enabled && disabled ? 0 : 1;
}
