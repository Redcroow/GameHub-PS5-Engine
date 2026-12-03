// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/log.h>

#include <stdio.h>
#include <string.h>

static unsigned int filter_calls = 0;
static unsigned int passed = 0;
static unsigned int total = 0;

typedef struct
{
    const char *expected;
    ChiakiLogLevel expected_level;
    unsigned int calls;
    int valid;
} LogCapture;

static void capture_log(
    ChiakiLogLevel level,
    const char *msg,
    void *user
)
{
    LogCapture *capture = user;

    capture->calls++;

    if(!capture->expected
        || level != capture->expected_level
        || strcmp(msg, capture->expected) != 0)
    {
        capture->valid = 0;
    }
}

static void mock_filter(
    ChiakiLogLevel level,
    const char *msg,
    ChiakiLogCb destination,
    void *user
)
{
    filter_calls++;

    // Simulate filtering failure without raw fallback.
    if(strcmp(msg, "DROP_TEST_MESSAGE") == 0)
        return;

    const char *sanitized =
        strstr(msg, "FAKE_NATIVE_SECRET")
            ? "<redacted>"
            : msg;

    destination(level, sanitized, user);
}

static int check_message(
    const char *message,
    const char *expected,
    uint32_t mask,
    unsigned int expected_calls,
    unsigned int expected_filter_calls
)
{
    LogCapture capture = {
        expected,
        CHIAKI_LOG_INFO,
        0,
        1
    };

    ChiakiLog log;

    chiaki_log_init(
        &log, mask, capture_log, &capture
    );

    unsigned int before = filter_calls;

    CHIAKI_LOGI(&log, "%s", message);

    return capture.valid
        && capture.calls == expected_calls
        && filter_calls - before
            == expected_filter_calls;
}

static int check_sniffer(void)
{
    LogCapture capture = {
        "<redacted>",
        CHIAKI_LOG_WARNING,
        0,
        1
    };

    ChiakiLog forward;
    ChiakiLogSniffer sniffer;

    chiaki_log_init(
        &forward,
        CHIAKI_LOG_ALL,
        capture_log,
        &capture
    );

    chiaki_log_sniffer_init(
        &sniffer,
        CHIAKI_LOG_ALL,
        &forward
    );

    CHIAKI_LOGW(
        chiaki_log_sniffer_get_log(&sniffer),
        "Authorization: FAKE_NATIVE_SECRET"
    );

    int valid = capture.valid
        && capture.calls == 1
        && strcmp(
            chiaki_log_sniffer_get_buffer(&sniffer),
            "[W] <redacted>"
        ) == 0;

    chiaki_log_sniffer_fini(&sniffer);

    return valid;
}

static void report(const char *name, int result)
{
    total++;

    if(result)
        passed++;

    printf(
        "[%s] %s\n",
        result ? "PASS" : "FAIL",
        name
    );
}

int main(void)
{
    report(
        "Standalone native logging unchanged",
        check_message(
            "Connection established",
            "Connection established",
            CHIAKI_LOG_ALL, 1, 0
        )
    );

    report(
        "Reject null filter",
        !chiaki_log_install_filter(NULL)
    );

    report(
        "Install native filter",
        chiaki_log_install_filter(mock_filter)
    );

    report(
        "Reject filter replacement",
        !chiaki_log_install_filter(mock_filter)
    );

    report(
        "Reject filter removal",
        !chiaki_log_install_filter(NULL)
    );

    report(
        "Sensitive message filtered before callback",
        check_message(
            "Authorization: FAKE_NATIVE_SECRET",
            "<redacted>",
            CHIAKI_LOG_ALL, 1, 1
        )
    );

    report(
        "Normal message preserved",
        check_message(
            "Connection established",
            "Connection established",
            CHIAKI_LOG_ALL, 1, 1
        )
    );

    report(
        "Disabled log level bypasses filter and callback",
        check_message(
            "FAKE_NATIVE_SECRET",
            NULL,
            CHIAKI_LOG_ERROR, 0, 0
        )
    );

    char long_message[1024];

    memset(long_message, 'X', sizeof(long_message));
    strcpy(
        long_message + 700,
        "FAKE_NATIVE_SECRET"
    );

    report(
        "Long dynamically allocated message filtered",
        check_message(
            long_message,
            "<redacted>",
            CHIAKI_LOG_ALL, 1, 1
        )
    );

    report(
        "Discarded message never falls back to raw output",
        check_message(
            "DROP_TEST_MESSAGE",
            NULL,
            CHIAKI_LOG_ALL, 0, 1
        )
    );

    report(
        "LogSniffer captures only filtered messages",
        check_sniffer()
    );

    unsigned int before = filter_calls;

    CHIAKI_LOGI(
        NULL,
        "Authorization: FAKE_NATIVE_SECRET"
    );

    report(
        "Default stdout destination uses filter",
        filter_calls - before == 1
    );

    printf("%u/%u tests passed\n", passed, total);

    return passed == total ? 0 : 1;
}
