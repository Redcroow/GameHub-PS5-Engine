// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <ffmpeglogadapter.h>
#include <logsanitizer.h>

extern "C"
{
#include <libavutil/log.h>
}

#include <QCoreApplication>

#include <array>
#include <cstdio>
#include <string>
#include <thread>

struct Capture
{
    unsigned int calls = 0;
    ChiakiLogLevel level = CHIAKI_LOG_DEBUG;
    std::string message;
};

static thread_local Capture *active_capture = nullptr;

static unsigned int total = 0;
static unsigned int passed = 0;

static void CaptureLog(
    ChiakiLogLevel level,
    const char *message,
    void *
)
{
    if(!active_capture)
        return;

    active_capture->calls++;
    active_capture->level = level;
    active_capture->message = message;
}

template<typename Emit>
static bool Check(
    const std::string &expected,
    ChiakiLogLevel expected_level,
    Emit writeLog
)
{
    Capture capture;
    active_capture = &capture;

    writeLog();

    active_capture = nullptr;

    return capture.calls == 1
        && capture.level == expected_level
        && capture.message == expected;
}

template<typename Emit>
static bool CheckSilent(Emit writeLog)
{
    Capture capture;
    active_capture = &capture;

    writeLog();

    active_capture = nullptr;

    return capture.calls == 0;
}

static void Report(const char *name, bool result)
{
    ++total;

    if(result)
        ++passed;

    std::printf(
        "[%s] %s\n",
        result ? "PASS" : "FAIL",
        name
    );
}

static bool CheckLevels()
{
    const struct
    {
        int ffmpeg;
        ChiakiLogLevel native;
    } levels[] = {
        {AV_LOG_PANIC, CHIAKI_LOG_ERROR},
        {AV_LOG_FATAL, CHIAKI_LOG_ERROR},
        {AV_LOG_ERROR, CHIAKI_LOG_ERROR},
        {AV_LOG_WARNING, CHIAKI_LOG_WARNING},
        {AV_LOG_INFO, CHIAKI_LOG_INFO},
        {AV_LOG_VERBOSE, CHIAKI_LOG_VERBOSE},
        {AV_LOG_DEBUG, CHIAKI_LOG_DEBUG},
        {AV_LOG_TRACE, CHIAKI_LOG_DEBUG}
    };

    for(const auto &level : levels)
    {
        if(!Check(
            "[FFmpeg] Level test",
            level.native,
            [&]()
            {
                av_log(
                    nullptr,
                    level.ffmpeg,
                    "Level test\n"
                );
            }
        ))
            return false;
    }

    return true;
}

static bool CheckConcurrentLogging()
{
    constexpr size_t count = 8;

    std::array<std::thread, count> workers;
    std::array<int, count> results{};

    for(size_t i = 0; i < count; ++i)
    {
        workers[i] = std::thread([i, &results]()
        {
            for(int j = 0; j < 100; ++j)
            {
                if(!Check(
                    "[FFmpeg] Authorization: <redacted>",
                    CHIAKI_LOG_INFO,
                    []()
                    {
                        av_log(
                            nullptr,
                            AV_LOG_INFO,
                            "Authorization: %s\n",
                            "FAKE_FFMPEG_THREAD"
                        );
                    }
                ))
                    return;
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

int main(int argc, char *argv[])
{
    const bool installed =
        GameHub::InstallNativeLogFilter();

    Report("Native filter installed", installed);

    if(!installed)
        return 1;

    static ChiakiLog log;

    chiaki_log_init(
        &log,
        CHIAKI_LOG_ALL,
        CaptureLog,
        nullptr
    );

    GameHub::InstallFfmpegLogAdapter(&log);

    QCoreApplication app(argc, argv);

    const int original_level = av_log_get_level();

    av_log_set_level(AV_LOG_TRACE);

    Report(
        "Normal FFmpeg diagnostic preserved",
        Check(
            "[FFmpeg] Decoder initialized",
            CHIAKI_LOG_INFO,
            []()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "Decoder initialized\n");
            }
        )
    );

    Report(
        "Sensitive FFmpeg credential redacted",
        Check(
            "[FFmpeg] Authorization: <redacted>",
            CHIAKI_LOG_INFO,
            []()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "Authorization: Bearer %s\n",
                       "FAKE_FFMPEG_TOKEN");
            }
        )
    );

    Report(
        "IP address redacted",
        Check(
            "[FFmpeg] Connection at <redacted-ipv4>",
            CHIAKI_LOG_INFO,
            []()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "Connection at 192.0.2.123\n");
            }
        )
    );

    Report(
        "Variadic arguments formatted correctly",
        Check(
            "[FFmpeg] Frame 42 codec HEVC",
            CHIAKI_LOG_INFO,
            []()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "Frame %d codec %s\n",
                       42, "HEVC");
            }
        )
    );

    const std::string long_prefix(8192, 'X');

    Report(
        "Long complete message redacted",
        Check(
            "[FFmpeg] " + long_prefix
                + " Authorization: <redacted>",
            CHIAKI_LOG_INFO,
            [&]()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "%s Authorization: %s\n",
                       long_prefix.c_str(),
                       "FAKE_FFMPEG_LONG");
            }
        )
    );

    Report(
        "All eight FFmpeg log levels mapped",
        CheckLevels()
    );

    av_log_set_level(AV_LOG_WARNING);

    Report(
        "Disabled FFmpeg level respected",
        CheckSilent([]()
        {
            av_log(nullptr, AV_LOG_DEBUG,
                   "FAKE_FFMPEG_DISABLED\n");
        })
    );

    av_log_set_level(AV_LOG_TRACE);

    Report(
        "Fragmented credentials suppressed",
        CheckSilent([]()
        {
            av_log(nullptr, AV_LOG_INFO,
                   "Authorization: ");

            av_log(nullptr, AV_LOG_INFO,
                   "FAKE_FFMPEG_FRAGMENT\n");
        })
    );

    Report(
        "Logging resumes after fragmented sequence",
        Check(
            "[FFmpeg] Decoder ready",
            CHIAKI_LOG_INFO,
            []()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "Decoder ready\n");
            }
        )
    );

    Report(
        "Multiline sensitive message suppressed",
        CheckSilent([]()
        {
            av_log(nullptr, AV_LOG_INFO,
                   "Authorization:\nFAKE_FFMPEG_MULTILINE\n");
        })
    );

    const std::string oversized(20000, 'X');

    Report(
        "Oversized message and continuation suppressed",
        CheckSilent([&]()
        {
            av_log(nullptr, AV_LOG_INFO,
                   "%s FAKE_FFMPEG_OVERSIZED\n",
                   oversized.c_str());

            av_log(nullptr, AV_LOG_INFO,
                   "FAKE_FFMPEG_CONTINUATION\n");
        })
    );

    Report(
        "Logging resumes after oversized sequence",
        Check(
            "[FFmpeg] Decoder recovered",
            CHIAKI_LOG_INFO,
            []()
            {
                av_log(nullptr, AV_LOG_INFO,
                       "Decoder recovered\n");
            }
        )
    );

    Report(
        "Concurrent FFmpeg logging: 800 messages",
        CheckConcurrentLogging()
    );

    av_log_set_level(original_level);

    std::printf(
        "%u/%u tests passed\n",
        passed, total
    );

    return passed == total ? 0 : 1;
}
