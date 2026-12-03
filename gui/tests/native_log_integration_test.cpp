// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <logsanitizer.h>
#include <chiaki/log.h>

#include <QCoreApplication>
#include <QByteArray>

#include <array>
#include <cstdio>
#include <thread>

struct Capture
{
    unsigned int calls = 0;
    ChiakiLogLevel level = CHIAKI_LOG_DEBUG;
    QByteArray message;
};

static unsigned int passed = 0;
static unsigned int total = 0;

static void CaptureLog(
    ChiakiLogLevel level,
    const char *msg,
    void *user
)
{
    auto *capture = static_cast<Capture *>(user);

    capture->calls++;
    capture->level = level;
    capture->message = QByteArray(msg);
}

static bool CheckMessage(
    const QByteArray &message,
    const QByteArray &expected
)
{
    Capture capture;
    ChiakiLog log;

    chiaki_log_init(
        &log,
        CHIAKI_LOG_ALL,
        CaptureLog,
        &capture
    );

    CHIAKI_LOGI(&log, "%s", message.constData());

    return capture.calls == 1
        && capture.level == CHIAKI_LOG_INFO
        && capture.message == expected;
}

static bool CheckSniffer()
{
    Capture capture;
    ChiakiLog forward;
    ChiakiLogSniffer sniffer;

    chiaki_log_init(
        &forward,
        CHIAKI_LOG_ALL,
        CaptureLog,
        &capture
    );

    chiaki_log_sniffer_init(
        &sniffer,
        CHIAKI_LOG_ALL,
        &forward
    );

    CHIAKI_LOGW(
        chiaki_log_sniffer_get_log(&sniffer),
        "Authorization: Bearer FAKE_BRIDGE_SNIFFER"
    );

    const bool valid =
        capture.calls == 1
        && capture.level == CHIAKI_LOG_WARNING
        && capture.message == "Authorization: <redacted>"
        && QByteArray(
            chiaki_log_sniffer_get_buffer(&sniffer)
        ) == "[W] Authorization: <redacted>";

    chiaki_log_sniffer_fini(&sniffer);

    return valid;
}

static bool CheckRepeatedSanitization()
{
    const QString messages[] = {
        QStringLiteral(
            "Authorization: Bearer FAKE_BRIDGE_TOKEN"
        ),
        QStringLiteral(
            "refresh_token=FAKE_BRIDGE_REFRESH"
        ),
        QStringLiteral(
            "rp_key=FAKE_BRIDGE_KEY"
        ),
        QStringLiteral(
            "console_pin=87654321"
        ),
        QStringLiteral(
            "Connection at 192.0.2.123"
        ),
        QStringLiteral(
            "Host IP: 192.0.2.123"
        ),
        QStringLiteral(
            "Connection at 2001:db8:0:0:0:0:0:42"
        ),
        QStringLiteral(
            "Key: 0123456789abcdef0123456789abcdef"
        ),
        QStringLiteral(
            "Connexion \u00e9tablie"
        )
    };

    for(const auto &message : messages)
    {
        const QString once =
            GameHub::SanitizeLogMessage(message);

        const QString twice =
            GameHub::SanitizeLogMessage(once);

        if(once != twice)
            return false;
    }

    return true;
}

static bool CheckConcurrentLogging()
{
    constexpr size_t thread_count = 8;
    constexpr int messages_per_thread = 100;

    std::array<std::thread, thread_count> workers;
    std::array<int, thread_count> results{};

    for(size_t i = 0; i < thread_count; ++i)
    {
        workers[i] = std::thread([i, &results]()
        {
            const QByteArray prefix =
                QByteArray("Worker ")
                + QByteArray::number(
                    static_cast<unsigned int>(i)
                );

            for(int j = 0; j < messages_per_thread; ++j)
            {
                if(!CheckMessage(
                    prefix + " token: Authorization: "
                             "Bearer FAKE_BRIDGE_THREAD",
                    prefix + " token: Authorization: "
                             "<redacted>"
                ))
                {
                    return;
                }
            }

            results[i] = 1;
        });
    }

    for(auto &worker : workers)
        worker.join();

    for(int result : results)
    {
        if(result != 1)
            return false;
    }

    return true;
}

static void Report(const char *name, bool result)
{
    total++;

    if(result)
        passed++;

    std::printf(
        "[%s] %s\n",
        result ? "PASS" : "FAIL",
        name
    );
}

int main(int argc, char *argv[])
{
    const bool installed =
        GameHub::InstallNativeLogFilter();

    Report(
        "Install real filter before Qt application",
        installed
    );

    if(!installed)
        return 1;

    Report(
        "Native message filtered before Qt application",
        CheckMessage(
            "Authorization: Bearer FAKE_BRIDGE_TOKEN",
            "Authorization: <redacted>"
        )
    );

    QCoreApplication app(argc, argv);

    Report(
        "Reject repeated installation",
        !GameHub::InstallNativeLogFilter()
    );

    Report(
        "PSN refresh token redacted",
        CheckMessage(
            "refresh_token=FAKE_BRIDGE_REFRESH",
            "refresh_token=<redacted>"
        )
    );

    Report(
        "Remote Play key redacted",
        CheckMessage(
            "rp_key=FAKE_BRIDGE_KEY",
            "rp_key=<redacted>"
        )
    );

    Report(
        "Console PIN redacted",
        CheckMessage(
            "console_pin=87654321",
            "console_pin=<redacted>"
        )
    );

    Report(
        "IPv4 address redacted",
        CheckMessage(
            "Connection at 192.0.2.123",
            "Connection at <redacted-ipv4>"
        )
    );

    Report(
        "IPv6 address redacted",
        CheckMessage(
            "Connection at 2001:db8:0:0:0:0:0:42",
            "Connection at <redacted-ipv6>"
        )
    );

    const QByteArray unicode =
        QStringLiteral(
            "Connexion \u00e9tablie \u65e5\u672c"
        ).toUtf8();

    Report(
        "Unicode preserved",
        CheckMessage(unicode, unicode)
    );

    const QByteArray long_prefix =
        QByteArray(1024, 'X');

    Report(
        "Long message filtered",
        CheckMessage(
            long_prefix
                + " Authorization: FAKE_BRIDGE_LONG",
            long_prefix
                + " Authorization: <redacted>"
        )
    );

    Report(
        "Real LogSniffer capture and forwarding",
        CheckSniffer()
    );

    Report(
        "Repeated sanitization is idempotent",
        CheckRepeatedSanitization()
    );

    Report(
        "Concurrent logging: 8 threads / 800 messages",
        CheckConcurrentLogging()
    );

    Report(
        "Normal technical message preserved",
        CheckMessage(
            "Connection established",
            "Connection established"
        )
    );

    // CTest also checks the actual stdout output.
    CHIAKI_LOGI(
        nullptr,
        "Authorization: Bearer FAKE_BRIDGE_STDOUT"
    );

    std::printf(
        "%u/%u tests passed\n",
        passed,
        total
    );

    return passed == total ? 0 : 1;
}
