// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#define SDL_MAIN_HANDLED

#include <SDL.h>
#include <sdllogadapter.h>
#include <logsanitizer.h>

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

template<typename Write>
static bool Check(
    const std::string &expected,
    ChiakiLogLevel level,
    Write writeLog
)
{
    Capture capture;
    active_capture = &capture;

    writeLog();

    active_capture = nullptr;

    return capture.calls == 1
        && capture.level == level
        && capture.message == expected;
}

template<typename Write>
static bool CheckSilent(Write writeLog)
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
        SDL_LogPriority sdl;
        ChiakiLogLevel native;
    } levels[] = {
        {SDL_LOG_PRIORITY_VERBOSE, CHIAKI_LOG_VERBOSE},
        {SDL_LOG_PRIORITY_DEBUG, CHIAKI_LOG_DEBUG},
        {SDL_LOG_PRIORITY_INFO, CHIAKI_LOG_INFO},
        {SDL_LOG_PRIORITY_WARN, CHIAKI_LOG_WARNING},
        {SDL_LOG_PRIORITY_ERROR, CHIAKI_LOG_ERROR},
        {SDL_LOG_PRIORITY_CRITICAL, CHIAKI_LOG_ERROR}
    };

    for(const auto &level : levels)
    {
        if(!Check(
            "[SDL category=0] Level test",
            level.native,
            [&]()
            {
                SDL_LogMessage(
                    SDL_LOG_CATEGORY_APPLICATION,
                    level.sdl,
                    "Level test"
                );
            }
        ))
            return false;
    }

    return true;
}

static bool CheckConcurrentLogging()
{
    constexpr std::size_t count = 8;

    std::array<std::thread, count> workers;
    std::array<int, count> results{};

    for(std::size_t i = 0; i < count; ++i)
    {
        workers[i] = std::thread([i, &results]()
        {
            for(int j = 0; j < 100; ++j)
            {
                if(!Check(
                    "[SDL category=0] Authorization: <redacted>",
                    CHIAKI_LOG_INFO,
                    []()
                    {
                        SDL_Log(
                            "Authorization: %s",
                            "FAKE_SDL_THREAD"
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

    GameHub::InstallSdlLogAdapter(&log);

    QCoreApplication app(argc, argv);

    SDL_LogSetPriority(
        SDL_LOG_CATEGORY_APPLICATION,
        SDL_LOG_PRIORITY_VERBOSE
    );

    SDL_LogOutputFunction callback = nullptr;
    void *userdata = nullptr;

    SDL_LogGetOutputFunction(
        &callback,
        &userdata
    );

    Report(
        "Callback installed before SDL_Init",
        callback != nullptr && userdata == &log
    );

    if(!callback || userdata != &log)
        return 1;

    Report(
        "Pre-initialization log protected",
        Check(
            "[SDL category=0] Authorization: <redacted>",
            CHIAKI_LOG_INFO,
            []()
            {
                SDL_Log(
                    "Authorization: %s",
                    "FAKE_SDL_STARTUP"
                );
            }
        )
    );

    // No audio, video or controller initialization.
    // Test only the SDL library lifecycle.
    SDL_SetMainReady();

    const bool initialized = SDL_Init(0) == 0;

    Report("SDL initialization successful", initialized);

    if(!initialized)
        return 1;

    SDL_LogOutputFunction current = nullptr;
    void *current_data = nullptr;

    SDL_LogGetOutputFunction(
        &current,
        &current_data
    );

    const bool retained =
        current == callback && current_data == &log;

    Report(
        "Callback retained after SDL_Init",
        retained
    );

    if(!retained)
        return 1;

    SDL_LogSetAllPriority(SDL_LOG_PRIORITY_VERBOSE);

    Report(
        "Normal diagnostic preserved",
        Check(
            "[SDL category=0] Audio initialized",
            CHIAKI_LOG_INFO,
            []()
            {
                SDL_Log("Audio initialized");
            }
        )
    );

    Report(
        "Credential redacted",
        Check(
            "[SDL category=0] Authorization: <redacted>",
            CHIAKI_LOG_INFO,
            []()
            {
                SDL_Log(
                    "Authorization: Bearer %s",
                    "FAKE_SDL_TOKEN"
                );
            }
        )
    );

    Report(
        "IP address redacted",
        Check(
            "[SDL category=0] Connection at <redacted-ipv4>",
            CHIAKI_LOG_INFO,
            []()
            {
                SDL_Log("Connection at 192.0.2.124");
            }
        )
    );

    Report(
        "Formatted arguments preserved",
        Check(
            "[SDL category=0] Buffer 512 samples",
            CHIAKI_LOG_INFO,
            []()
            {
                SDL_Log("Buffer %d %s", 512, "samples");
            }
        )
    );

    Report(
        "Audio category preserved",
        Check(
            "[SDL category=4] Audio diagnostic",
            CHIAKI_LOG_WARNING,
            []()
            {
                SDL_LogWarn(
                    SDL_LOG_CATEGORY_AUDIO,
                    "Audio diagnostic"
                );
            }
        )
    );

    Report(
        "Six SDL log priorities mapped",
        CheckLevels()
    );

    SDL_LogSetPriority(
        SDL_LOG_CATEGORY_APPLICATION,
        SDL_LOG_PRIORITY_WARN
    );

    Report(
        "Disabled priority respected",
        CheckSilent([]()
        {
            SDL_LogDebug(
                SDL_LOG_CATEGORY_APPLICATION,
                "FAKE_SDL_DISABLED"
            );
        })
    );

    SDL_LogSetPriority(
        SDL_LOG_CATEGORY_APPLICATION,
        SDL_LOG_PRIORITY_VERBOSE
    );

    const std::string max_allowed(4094, 'X');

    Report(
        "Maximum accepted message preserved",
        Check(
            "[SDL category=0] " + max_allowed,
            CHIAKI_LOG_INFO,
            [&]()
            {
                SDL_Log("%s", max_allowed.c_str());
            }
        )
    );

    const std::string boundary(4095, 'X');

    Report(
        "Historical truncation boundary suppressed",
        CheckSilent([&]()
        {
            SDL_Log("%s", boundary.c_str());
        })
    );

    const std::string oversized(8192, 'X');

    Report(
        "Oversized sensitive message suppressed",
        CheckSilent([&]()
        {
            SDL_Log(
                "Authorization: FAKE_SDL_LONG %s",
                oversized.c_str()
            );
        })
    );

    Report(
        "Multiline sensitive message suppressed",
        CheckSilent([]()
        {
            SDL_Log(
                "Authorization:\nFAKE_SDL_MULTILINE"
            );
        })
    );

    Report(
        "Control characters suppressed",
        CheckSilent([]()
        {
            SDL_Log(
                "Diagnostic %c FAKE_SDL_CONTROL",
                27
            );
        })
    );

    Report(
        "Empty message suppressed",
        CheckSilent([]()
        {
            SDL_Log("%s", "");
        })
    );

    Report(
        "Concurrent SDL logging: 800 messages",
        CheckConcurrentLogging()
    );

    SDL_Quit();

    current = nullptr;
    current_data = nullptr;

    SDL_LogGetOutputFunction(
        &current,
        &current_data
    );

    const bool retained_after_quit =
        current == callback && current_data == &log;

    Report(
        "Callback retained after SDL_Quit",
        retained_after_quit
    );

    if(!retained_after_quit)
        return 1;

    SDL_LogSetPriority(
        SDL_LOG_CATEGORY_APPLICATION,
        SDL_LOG_PRIORITY_INFO
    );

    Report(
        "Post-shutdown logging protected",
        Check(
            "[SDL category=0] Authorization: <redacted>",
            CHIAKI_LOG_INFO,
            []()
            {
                SDL_Log(
                    "Authorization: %s",
                    "FAKE_SDL_SHUTDOWN"
                );
            }
        )
    );

    std::printf(
        "%u/%u tests passed\n",
        passed, total
    );

    return passed == total ? 0 : 1;
}
