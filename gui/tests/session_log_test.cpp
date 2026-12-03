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

        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "Authorization: Bearer FAKE_ACCESS_TOKEN");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "Authorization: Basic FAKE_BASIC_TOKEN");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "refresh_token=FAKE_REFRESH_TOKEN");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "\"access_token\": \"FAKE_JSON_TOKEN\"");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "RP-RegistKey: FAKE_REGISTRATION_KEY");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "rp_key=FAKE_REMOTE_PLAY_KEY");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "ap_key=FAKE_AP_KEY");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "console_pin=12345678");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "Password: FAKE_PASSWORD");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "Bearer FAKE_BEARER_TOKEN");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "client_secret=FAKE_CLIENT_SECRET");
        CHIAKI_LOGI(log.GetChiakiLog(), "%s", "authorization_code=FAKE_AUTH_CODE");
        CHIAKI_LOGI(log.GetChiakiLog(), "Login PIN incorrect");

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
        && !content.contains("FAKE_ACCESS_TOKEN")
        && content.contains("Authorization: <redacted>")
        && !content.contains("FAKE_BASIC_TOKEN")
        && content.contains("Authorization: <redacted>")
        && !content.contains("FAKE_REFRESH_TOKEN")
        && content.contains("refresh_token=<redacted>")
        && !content.contains("FAKE_JSON_TOKEN")
        && content.contains("\"access_token\": <redacted>")
        && !content.contains("FAKE_REGISTRATION_KEY")
        && content.contains("RP-RegistKey: <redacted>")
        && !content.contains("FAKE_REMOTE_PLAY_KEY")
        && content.contains("rp_key=<redacted>")
        && !content.contains("FAKE_AP_KEY")
        && content.contains("ap_key=<redacted>")
        && !content.contains("12345678")
        && content.contains("console_pin=<redacted>")
        && !content.contains("FAKE_PASSWORD")
        && content.contains("Password: <redacted>")
        && !content.contains("FAKE_BEARER_TOKEN")
        && content.contains("Bearer <redacted>")
        && !content.contains("FAKE_CLIENT_SECRET")
        && content.contains("client_secret=<redacted>")
        && !content.contains("FAKE_AUTH_CODE")
        && content.contains("authorization_code=<redacted>")
        && content.contains("Login PIN incorrect")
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
