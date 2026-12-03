// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <logsanitizer.h>
#include <qtlogadapter.h>

#include <QCoreApplication>
#include <QDebug>
#include <QLoggingCategory>
#include <QStringList>

#include <cstdio>
#include <thread>
#include <vector>

struct Capture
{
    QStringList messages;
    std::vector<ChiakiLogLevel> levels;
};

static int previous_calls = 0;

static void PreviousHandler(
    QtMsgType, const QMessageLogContext &, const QString &)
{
    ++previous_calls;
}

static void CaptureLog(
    ChiakiLogLevel level, const char *msg, void *user)
{
    auto *capture = static_cast<Capture *>(user);
    capture->messages.append(QString::fromUtf8(msg));
    capture->levels.push_back(level);
}

static void NativeCallback(
    ChiakiLogLevel, const char *, void *)
{
    qWarning("access_token=FAKE_QT_RECURSIVE_TOKEN");
}

int main(int argc, char **argv)
{
    if(!GameHub::InstallNativeLogFilter())
        return 1;

    qInstallMessageHandler(PreviousHandler);
    GameHub::InstallQtLogAdapter();

    qWarning("access_token=FAKE_QT_STARTUP_TOKEN");

    QCoreApplication app(argc, argv);

    Capture capture;
    ChiakiLog log;

    chiaki_log_init(
        &log, CHIAKI_LOG_ALL, CaptureLog, &capture);

    GameHub::SetQtLogDestination(&log);

    qInfo("Technical information");
    qWarning("refresh_token=FAKE_QT_REFRESH_TOKEN");
    qCritical("Connection to 192.0.2.123 failed");

    QLoggingCategory placebo("gamehub.test.placebo");
    qCWarning(placebo).noquote()
        << "[libplacebo] access_token=FAKE_QT_PLACEBO_TOKEN";

    bool ok =
        capture.messages.size() == 4 &&
        capture.levels.size() == 4;

    if(ok)
    {
        ok =
            capture.messages[0] ==
                QStringLiteral("[Qt] Technical information") &&
            capture.messages[1].contains(
                QStringLiteral("refresh_token=<redacted>")) &&
            capture.messages[2].contains(
                QStringLiteral("<redacted-ipv4>")) &&
            capture.messages[3].contains(
                QStringLiteral("[libplacebo] access_token=<redacted>")) &&
            capture.levels[0] == CHIAKI_LOG_INFO &&
            capture.levels[1] == CHIAKI_LOG_WARNING &&
            capture.levels[2] == CHIAKI_LOG_ERROR &&
            capture.levels[3] == CHIAKI_LOG_WARNING;
    }

    // Qt messages produced inside native logging must not
    // recursively enter the active session destination.
    ChiakiLog recursive_log;

    chiaki_log_init(
        &recursive_log, CHIAKI_LOG_ALL, NativeCallback, nullptr);

    const auto before_recursive = capture.messages.size();

    chiaki_log(
        &recursive_log, CHIAKI_LOG_INFO, "Native recursion test");

    ok = ok && capture.messages.size() == before_recursive;

    // Exercise concurrent logging and the protected fallback.
    std::vector<std::thread> threads;

    for(int i = 0; i < 4; ++i)
    {
        threads.emplace_back([] {
            for(int j = 0; j < 20; ++j)
                qWarning("access_token=FAKE_QT_THREAD_TOKEN");
        });
    }

    for(auto &thread : threads)
        thread.join();

    for(const QString &message : capture.messages)
    {
        if(message.contains(QStringLiteral("FAKE_QT_")) ||
           message.contains(QStringLiteral("192.0.2.123")))
            ok = false;
    }

    GameHub::SetQtLogDestination(nullptr);

    const auto before_detach = capture.messages.size();

    qWarning("access_token=FAKE_QT_DETACHED_TOKEN");

    ok = ok &&
        capture.messages.size() == before_detach &&
        previous_calls == 0;

    std::puts(ok
        ? "Qt logging regression checks passed."
        : "Qt logging regression checks failed.");

    return ok ? 0 : 1;
}
