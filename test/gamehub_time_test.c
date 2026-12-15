// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/time.h>
#include "../lib/src/gamehub_time_impl.h"

#include <inttypes.h>
#include <stdio.h>

static int expect_us(
    const char *name,
    uint64_t ticks,
    uint64_t frequency,
    uint64_t expected)
{
    const uint64_t actual =
        gamehub_time_ticks_to_us(ticks, frequency);

    if(actual != expected)
    {
        fprintf(stderr,
            "FAIL: %s: expected %" PRIu64
            ", got %" PRIu64 "\n",
            name, expected, actual);
        return 0;
    }

    printf("PASS: %s\n", name);
    return 1;
}

static int test_live_clock(void)
{
    const uint64_t initial = chiaki_time_now_monotonic_us();
    uint64_t previous = initial;

    if(initial == 0)
    {
        fprintf(stderr, "FAIL: invalid initial clock\n");
        return 0;
    }

    for(int i = 0; i < 10000; ++i)
    {
        const uint64_t current =
            chiaki_time_now_monotonic_us();

        if(current == 0 || current < previous)
        {
            fprintf(stderr, "FAIL: clock moved backwards\n");
            return 0;
        }

        previous = current;
    }

    if(previous == initial)
    {
        fprintf(stderr, "FAIL: clock did not progress\n");
        return 0;
    }

    printf("PASS: live monotonic clock\n");
    return 1;
}

int main(void)
{
    int ok = 1;

    const uint64_t frequency = UINT64_C(10000000);
    const uint64_t old_limit =
        (uint64_t)INT64_MAX / UINT64_C(1000000);

    ok &= expect_us("zero ticks", 0, frequency, 0);
    ok &= expect_us("invalid frequency", 100, 0, 0);
    ok &= expect_us("one microsecond", 10, frequency, 1);
    ok &= expect_us("one second", frequency, frequency, 1000000);
    ok &= expect_us("fractional conversion", 1, 3, 333333);
    ok &= expect_us("fractional truncation", 2, 3, 666666);

    ok &= expect_us("before legacy overflow",
        old_limit - 1, frequency, (old_limit - 1) / 10);

    ok &= expect_us("at legacy overflow boundary",
        old_limit, frequency, old_limit / 10);

    ok &= expect_us("after legacy overflow",
        old_limit + 1, frequency, (old_limit + 1) / 10);

    ok &= expect_us("30 days of uptime",
        UINT64_C(25920000000000),
        frequency,
        UINT64_C(2592000000000));

    ok &= expect_us("365 days of uptime",
        UINT64_C(315360000000000),
        frequency,
        UINT64_C(31536000000000));

    ok &= expect_us("maximum signed counter",
        (uint64_t)INT64_MAX,
        frequency,
        (uint64_t)INT64_MAX / 10);

    ok &= expect_us("extreme fractional conversion",
        UINT64_MAX - 1, UINT64_MAX, 999999);

    ok &= expect_us("extreme half fraction",
        UINT64_MAX / 2, UINT64_MAX, 499999);

    ok &= expect_us("maximum representable result",
        UINT64_MAX, 1000000, UINT64_MAX);

    ok &= expect_us("unrepresentable result",
        UINT64_MAX, 1, 0);

    ok &= expect_us("fractional result overflow",
        10 * (UINT64_MAX / 1000000) + 6, 10, 0);

    ok &= test_live_clock();

    return ok ? 0 : 1;
}
