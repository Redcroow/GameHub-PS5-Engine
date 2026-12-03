// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/log.h>

#include <stdio.h>
#include <string.h>

typedef void (*DumpFunction)(
    ChiakiLog *,
    ChiakiLogLevel,
    const uint8_t *,
    size_t
);

typedef struct
{
    unsigned int calls;
    ChiakiLogLevel expected_level;
    const char *expected_message;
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

    if(level != capture->expected_level
        || strcmp(msg, capture->expected_message) != 0)
    {
        capture->valid = 0;
    }
}

static int check_dump(
    DumpFunction dump,
    ChiakiLogLevel level,
    int enabled,
    int empty
)
{
    uint8_t payload[] = "FAKE_BINARY_SECRET_ABC";
    uint8_t original[sizeof(payload)];

    memcpy(original, payload, sizeof(payload));

    size_t size = empty ? 0 : sizeof(payload) - 1;

    char expected[128];

    snprintf(
        expected,
        sizeof(expected),
        "Binary data redacted (%zu bytes)",
        size
    );

    LogCapture capture = {
        0, level, expected, 1
    };

    ChiakiLog log;

    uint32_t mask = enabled
        ? (uint32_t)level
        : CHIAKI_LOG_ALL & ~(uint32_t)level;

    chiaki_log_init(
        &log, mask, capture_log, &capture
    );

    dump(
        &log,
        level,
        empty ? NULL : payload,
        size
    );

    return capture.valid
        && capture.calls == (enabled ? 1u : 0u)
        && memcmp(
            original, payload, sizeof(payload)
        ) == 0;
}

static int check_sniffer(DumpFunction dump)
{
    const uint8_t payload[] = "FAKE_SECRET";

    const char *expected =
        "Binary data redacted (11 bytes)";

    LogCapture capture = {
        0, CHIAKI_LOG_INFO, expected, 1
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

    dump(
        chiaki_log_sniffer_get_log(&sniffer),
        CHIAKI_LOG_INFO,
        payload,
        sizeof(payload) - 1
    );

    int valid =
        capture.valid
        && capture.calls == 1
        && strcmp(
            chiaki_log_sniffer_get_buffer(&sniffer),
            "[I] Binary data redacted (11 bytes)"
        ) == 0;

    chiaki_log_sniffer_fini(&sniffer);

    return valid;
}

static int check_normal_log(void)
{
    LogCapture capture = {
        0,
        CHIAKI_LOG_INFO,
        "Connection established",
        1
    };

    ChiakiLog log;

    chiaki_log_init(
        &log,
        CHIAKI_LOG_ALL,
        capture_log,
        &capture
    );

    CHIAKI_LOGI(&log, "Connection established");

    return capture.valid && capture.calls == 1;
}

static unsigned int passed = 0;
static unsigned int total = 0;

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
    const ChiakiLogLevel levels[] = {
        CHIAKI_LOG_DEBUG,
        CHIAKI_LOG_VERBOSE,
        CHIAKI_LOG_INFO,
        CHIAKI_LOG_WARNING,
        CHIAKI_LOG_ERROR
    };

    const DumpFunction functions[] = {
        chiaki_log_hexdump,
        chiaki_log_hexdump_raw
    };

    const char *names[] = {
        "hexdump",
        "hexdump_raw"
    };

    for(size_t f = 0; f < 2; f++)
    {
        char name[128];

        for(size_t i = 0; i < 5; i++)
        {
            for(int enabled = 0; enabled <= 1; enabled++)
            {
                snprintf(
                    name, sizeof(name),
                    "%s level=%c enabled=%d",
                    names[f],
                    chiaki_log_level_char(levels[i]),
                    enabled
                );

                report(
                    name,
                    check_dump(
                        functions[f],
                        levels[i],
                        enabled,
                        0
                    )
                );
            }
        }

        snprintf(
            name, sizeof(name),
            "%s empty buffer", names[f]
        );

        report(
            name,
            check_dump(
                functions[f],
                CHIAKI_LOG_INFO,
                1,
                1
            )
        );

        snprintf(
            name, sizeof(name),
            "%s sniffer and forwarding", names[f]
        );

        report(
            name,
            check_sniffer(functions[f])
        );
    }

    report(
        "Normal log remains unchanged",
        check_normal_log()
    );

    printf("%u/%u tests passed\n", passed, total);

    return passed == total ? 0 : 1;
}
