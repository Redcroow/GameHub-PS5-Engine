// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "../src/gamehub_decoder_telemetry.h"

#include <cstdio>
#include <initializer_list>
#include <limits>
#include <thread>
#include <vector>

#define CHECK(condition)                                      \
    do {                                                      \
        if (!(condition)) {                                   \
            std::fprintf(stderr, "FAIL: line %d: %s\n",       \
                         __LINE__, #condition);                \
            return false;                                     \
        }                                                     \
    } while (false)

static bool test_initial_state()
{
    GameHub::DecoderTelemetry telemetry;

    CHECK(telemetry.delivery.last_sample_us == 0);
    CHECK(telemetry.delivery.last_log_us == 0);
    CHECK(telemetry.delivery.samples == 0);
    CHECK(telemetry.delivery.lost_samples == 0);
    CHECK(telemetry.delivery.recovered_samples == 0);
    CHECK(telemetry.delivery.sum_interval_us == 0);

    CHECK(telemetry.pts.last_pts == -1.0);
    CHECK(telemetry.pts.last_log_us == 0);
    CHECK(telemetry.pts.samples == 0);
    CHECK(telemetry.pts.sum_interval_us == 0);
    CHECK(telemetry.pts.sum_duration_us == 0);

    return true;
}

static bool test_session_reconnection()
{
    GameHub::DecoderTelemetry first;

    first.delivery.record(1000000, 4, true);
    first.delivery.record(1020000, 2, false);

    first.pts.record(1000000, 4.0, 0.02f);
    first.pts.record(1020000, 4.02, 0.02f);

    CHECK(first.delivery.samples == 1);
    CHECK(first.delivery.lost_samples == 6);
    CHECK(first.delivery.recovered_samples == 1);
    CHECK(first.delivery.sum_interval_us == 20000);
    CHECK(first.pts.samples == 1);

    // A new connection five minutes later.
    GameHub::DecoderTelemetry second;

    CHECK(!second.delivery.record(301020000, 0, false));
    CHECK(!second.pts.record(301020000, 0.0, 0.02f));

    CHECK(second.delivery.samples == 0);
    CHECK(second.delivery.lost_samples == 0);
    CHECK(second.delivery.recovered_samples == 0);
    CHECK(second.delivery.sum_interval_us == 0);

    CHECK(second.pts.samples == 0);
    CHECK(second.pts.sum_interval_us == 0);
    CHECK(second.pts.sum_duration_us == 20000);

    second.delivery.record(301040000, 0, false);
    second.pts.record(301040000, 0.02, 0.02f);

    CHECK(second.delivery.samples == 1);
    CHECK(second.delivery.min_interval_us == 20000);
    CHECK(second.delivery.max_interval_us == 20000);

    CHECK(second.pts.samples == 1);
    CHECK(second.pts.min_interval_us == 20000);
    CHECK(second.pts.max_interval_us == 20000);

    return true;
}

static bool test_independent_instances()
{
    GameHub::DecoderTelemetry first;
    GameHub::DecoderTelemetry second;

    first.delivery.record(1000000, 3, true);
    first.pts.record(1000000, 5.0, 0.02f);

    second.delivery.record(2000000, 0, false);
    second.pts.record(2000000, 0.0, 0.02f);

    first.delivery.record(1020000, 2, false);
    first.pts.record(1020000, 5.02, 0.02f);

    CHECK(first.delivery.lost_samples == 5);
    CHECK(first.delivery.recovered_samples == 1);
    CHECK(first.delivery.samples == 1);
    CHECK(first.pts.samples == 1);

    CHECK(second.delivery.lost_samples == 0);
    CHECK(second.delivery.recovered_samples == 0);
    CHECK(second.delivery.samples == 0);
    CHECK(second.delivery.last_sample_us == 2000000);
    CHECK(second.pts.last_pts == 0.0);
    CHECK(second.pts.samples == 0);

    return true;
}

static bool test_window_reset()
{
    GameHub::DecoderTelemetry telemetry;

    CHECK(!telemetry.delivery.record(1000000, 2, true));
    CHECK(!telemetry.pts.record(1000000, 0.0, 0.02f));

    CHECK(telemetry.delivery.record(2000000, 0, false));
    CHECK(telemetry.pts.record(2000000, 1.0, 0.02f));

    telemetry.delivery.resetWindow(2000000);
    telemetry.pts.resetWindow(2000000);

    CHECK(telemetry.delivery.samples == 0);
    CHECK(telemetry.delivery.lost_samples == 0);
    CHECK(telemetry.delivery.recovered_samples == 0);
    CHECK(telemetry.delivery.sum_interval_us == 0);

    CHECK(telemetry.pts.samples == 0);
    CHECK(telemetry.pts.sum_interval_us == 0);
    CHECK(telemetry.pts.sum_duration_us == 0);

    // Preserve the baseline within the same session.
    CHECK(telemetry.delivery.last_sample_us == 2000000);
    CHECK(telemetry.pts.last_pts == 1.0);

    CHECK(!telemetry.delivery.record(2020000, 0, false));
    CHECK(!telemetry.pts.record(2020000, 1.02, 0.02f));

    CHECK(telemetry.delivery.samples == 1);
    CHECK(telemetry.delivery.sum_interval_us == 20000);

    CHECK(telemetry.pts.samples == 1);
    CHECK(telemetry.pts.sum_interval_us == 20000);

    return true;
}


static bool test_duration_average_empty()
{
    GameHub::DecoderFramePtsStats stats;

    CHECK(stats.duration_samples == 0);
    CHECK(stats.averageDurationUs() == 0);

    return true;
}

static bool test_duration_average_single_frame()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.0, 0.016667f);

    CHECK(stats.samples == 0);
    CHECK(stats.duration_samples == 1);
    CHECK(stats.averageDurationUs() == 16667);

    return true;
}

static bool test_duration_average_constant()
{
    GameHub::DecoderFramePtsStats stats;

    for (int i = 0; i < 4; ++i)
    {
        stats.record(
            1000000 + i * 16667,
            i * 0.016667,
            0.016667f);
    }

    CHECK(stats.samples == 3);
    CHECK(stats.duration_samples == 4);
    CHECK(stats.sum_duration_us == 66668);
    CHECK(stats.averageDurationUs() == 16667);

    return true;
}

static bool test_duration_average_variable()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.0, 0.01f);
    stats.record(1010000, 0.01, 0.02f);
    stats.record(1030000, 0.03, 0.03f);

    CHECK(stats.samples == 2);
    CHECK(stats.duration_samples == 3);
    CHECK(stats.sum_duration_us == 60000);
    CHECK(stats.averageDurationUs() == 20000);

    return true;
}

static bool test_duration_average_window_reset()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.0, 0.016667f);
    stats.record(1016667, 0.016667, 0.016667f);

    stats.resetWindow(1016667);

    CHECK(stats.duration_samples == 0);
    CHECK(stats.sum_duration_us == 0);
    CHECK(stats.averageDurationUs() == 0);

    stats.record(1050000, 0.05, 0.033333f);

    CHECK(stats.samples == 1);
    CHECK(stats.duration_samples == 1);
    CHECK(stats.averageDurationUs() == 33333);

    return true;
}


static bool test_delivery_invalid_clock()
{
    for (const std::int64_t invalid : {0, -1})
    {
        GameHub::DecoderDeliveryStats stats;

        stats.record(1000000, 3, true);
        stats.record(1020000, 2, false);

        CHECK(!stats.record(invalid, 8, true));

        CHECK(stats.last_sample_us == 0);
        CHECK(stats.last_log_us == 0);
        CHECK(stats.samples == 0);
        CHECK(stats.lost_samples == 0);
        CHECK(stats.recovered_samples == 0);
        CHECK(stats.sum_interval_us == 0);

        CHECK(!stats.record(5000000, 0, false));
        CHECK(stats.samples == 0);
        CHECK(stats.last_sample_us == 5000000);
    }

    return true;
}

static bool test_pts_invalid_clock()
{
    for (const std::int64_t invalid : {0, -1})
    {
        GameHub::DecoderFramePtsStats stats;

        stats.record(1000000, 4.0, 0.02f);
        stats.record(1020000, 4.02, 0.02f);

        CHECK(!stats.record(invalid, 4.04, 0.03f));

        CHECK(stats.last_sample_us == 0);
        CHECK(stats.last_log_us == 0);
        CHECK(stats.last_pts == -1.0);
        CHECK(stats.samples == 0);
        CHECK(stats.duration_samples == 0);
        CHECK(stats.sum_interval_us == 0);
        CHECK(stats.sum_duration_us == 0);
        CHECK(stats.averageDurationUs() == 0);

        CHECK(!stats.record(5000000, 8.0, 0.02f));

        CHECK(stats.samples == 0);
        CHECK(stats.duration_samples == 1);
        CHECK(stats.last_pts == 8.0);
        CHECK(stats.averageDurationUs() == 20000);
    }

    return true;
}

static bool test_delivery_clock_backwards()
{
    GameHub::DecoderDeliveryStats stats;

    stats.record(1000000, 3, true);
    stats.record(1020000, 2, false);

    CHECK(!stats.record(900000, 1, false));

    CHECK(stats.last_sample_us == 900000);
    CHECK(stats.last_log_us == 900000);
    CHECK(stats.samples == 0);
    CHECK(stats.sum_interval_us == 0);
    CHECK(stats.lost_samples == 1);
    CHECK(stats.recovered_samples == 0);

    CHECK(!stats.record(920000, 0, false));

    CHECK(stats.samples == 1);
    CHECK(stats.sum_interval_us == 20000);
    CHECK(stats.min_interval_us == 20000);
    CHECK(stats.max_interval_us == 20000);

    return true;
}

static bool test_pts_clock_backwards()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 4.0, 0.02f);
    stats.record(1020000, 4.02, 0.02f);

    CHECK(!stats.record(900000, 4.04, 0.03f));

    CHECK(stats.last_sample_us == 900000);
    CHECK(stats.last_log_us == 900000);
    CHECK(stats.last_pts == 4.04);
    CHECK(stats.samples == 0);
    CHECK(stats.duration_samples == 1);
    CHECK(stats.sum_interval_us == 0);
    CHECK(stats.averageDurationUs() == 30000);

    CHECK(!stats.record(920000, 4.06, 0.03f));

    CHECK(stats.samples == 1);
    CHECK(stats.sum_interval_us == 20000);
    CHECK(stats.duration_samples == 2);
    CHECK(stats.averageDurationUs() == 30000);

    return true;
}

static bool test_equal_clock_samples()
{
    GameHub::DecoderTelemetry telemetry;

    CHECK(!telemetry.delivery.record(1000000, 0, false));
    CHECK(!telemetry.delivery.record(1000000, 0, false));

    CHECK(telemetry.delivery.samples == 1);
    CHECK(telemetry.delivery.sum_interval_us == 0);
    CHECK(telemetry.delivery.last_sample_us == 1000000);

    CHECK(!telemetry.pts.record(1000000, 0.0, 0.02f));
    CHECK(!telemetry.pts.record(1000000, 0.02, 0.02f));

    CHECK(telemetry.pts.samples == 1);
    CHECK(telemetry.pts.duration_samples == 2);
    CHECK(telemetry.pts.sum_interval_us == 20000);

    return true;
}

static bool test_clock_recovery_window()
{
    GameHub::DecoderTelemetry telemetry;

    telemetry.delivery.record(1000000, 4, true);
    telemetry.pts.record(1000000, 4.0, 0.02f);

    CHECK(!telemetry.delivery.record(0, 0, false));
    CHECK(!telemetry.pts.record(0, 4.02, 0.02f));

    CHECK(!telemetry.delivery.record(5000000, 0, false));
    CHECK(!telemetry.pts.record(5000000, 8.0, 0.02f));

    CHECK(!telemetry.delivery.record(5999999, 0, false));
    CHECK(!telemetry.pts.record(5999999, 9.0, 0.02f));

    CHECK(telemetry.delivery.record(6000000, 0, false));
    CHECK(telemetry.pts.record(6000000, 9.02, 0.02f));

    CHECK(telemetry.delivery.samples == 2);
    CHECK(telemetry.delivery.sum_interval_us == 1000000);
    CHECK(telemetry.delivery.lost_samples == 0);
    CHECK(telemetry.delivery.recovered_samples == 0);

    CHECK(telemetry.pts.samples == 2);
    CHECK(telemetry.pts.duration_samples == 3);
    CHECK(telemetry.pts.averageDurationUs() == 20000);

    return true;
}


static bool test_valid_time_conversion()
{
    std::int64_t result = -1;

    CHECK(GameHub::trySecondsToMicroseconds(0.0, result));
    CHECK(result == 0);

    CHECK(GameHub::trySecondsToMicroseconds(0.016667, result));
    CHECK(result == 16667);

    CHECK(GameHub::trySecondsToMicroseconds(0.0000004, result));
    CHECK(result == 0);

    CHECK(GameHub::trySecondsToMicroseconds(0.0000006, result));
    CHECK(result == 1);

    CHECK(GameHub::trySecondsToMicroseconds(1.5, result));
    CHECK(result == 1500000);

    CHECK(GameHub::trySecondsToMicroseconds(9.0e12, result));
    CHECK(result == 9000000000000000000LL);

    return true;
}

static bool test_invalid_time_conversion()
{
    const double invalid_values[] = {
        -1.0,
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(),
        0x1p63 / 1000000.0,
        1.0e13,
        std::numeric_limits<double>::max()
    };

    for (double value : invalid_values)
    {
        std::int64_t result = 12345;

        CHECK(!GameHub::trySecondsToMicroseconds(value, result));

        // A rejected conversion must not modify the output.
        CHECK(result == 12345);
    }

    return true;
}

static bool test_invalid_pts()
{
    const double invalid_values[] = {
        -1.0,
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(),
        1.0e13,
        std::numeric_limits<double>::max()
    };

    for (double value : invalid_values)
    {
        GameHub::DecoderFramePtsStats stats;

        stats.record(1000000, 0.0, 0.02f);
        stats.record(1020000, 0.02, 0.02f);

        CHECK(stats.samples == 1);
        CHECK(stats.sum_interval_us == 20000);

        stats.record(1040000, value, 0.02f);

        CHECK(stats.last_pts == -1.0);
        CHECK(stats.samples == 1);
        CHECK(stats.sum_interval_us == 20000);
        CHECK(stats.duration_samples == 3);

        // Establish a fresh PTS baseline.
        stats.record(1060000, 0.06, 0.02f);

        CHECK(stats.samples == 1);
        CHECK(stats.last_pts == 0.06);

        stats.record(1080000, 0.08, 0.02f);

        CHECK(stats.samples == 2);
        CHECK(stats.sum_interval_us == 40000);
        CHECK(stats.duration_samples == 5);
        CHECK(stats.averageDurationUs() == 20000);
    }

    return true;
}

static bool test_pts_backwards()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 4.0, 0.02f);
    stats.record(1020000, 4.02, 0.02f);

    CHECK(stats.samples == 1);

    stats.record(1040000, 1.0, 0.02f);

    CHECK(stats.last_pts == 1.0);
    CHECK(stats.samples == 1);
    CHECK(stats.sum_interval_us == 20000);

    stats.record(1060000, 1.02, 0.02f);

    CHECK(stats.samples == 2);
    CHECK(stats.sum_interval_us == 40000);
    CHECK(stats.min_interval_us == 20000);
    CHECK(stats.max_interval_us == 20000);
    CHECK(stats.duration_samples == 4);

    return true;
}

static bool test_equal_pts()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.0, 0.02f);
    stats.record(1020000, 0.0, 0.02f);

    CHECK(stats.samples == 1);
    CHECK(stats.sum_interval_us == 0);
    CHECK(stats.min_interval_us == 0);
    CHECK(stats.max_interval_us == 0);

    CHECK(stats.duration_samples == 2);
    CHECK(stats.averageDurationUs() == 20000);

    return true;
}

static bool test_invalid_durations()
{
    const float invalid_values[] = {
        0.0f,
        -0.02f,
        0.0000001f,
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::max()
    };

    for (float value : invalid_values)
    {
        GameHub::DecoderFramePtsStats stats;

        stats.record(1000000, 0.0, 0.02f);
        stats.record(1020000, 0.02, value);

        CHECK(stats.samples == 1);
        CHECK(stats.sum_interval_us == 20000);
        CHECK(stats.duration_samples == 1);
        CHECK(stats.sum_duration_us == 20000);
        CHECK(stats.averageDurationUs() == 20000);

        stats.record(1040000, 0.04, 0.04f);

        CHECK(stats.samples == 2);
        CHECK(stats.sum_interval_us == 40000);
        CHECK(stats.duration_samples == 2);
        CHECK(stats.sum_duration_us == 60000);
        CHECK(stats.averageDurationUs() == 30000);
        CHECK(stats.min_duration_us == 20000);
        CHECK(stats.max_duration_us == 40000);
    }

    return true;
}


static bool test_delivery_interval_bounds()
{
    GameHub::DecoderDeliveryStats stats;

    stats.record(1000000, 0, false);
    stats.record(1020000, 0, false);
    stats.record(1020000, 0, false);
    stats.record(1060000, 0, false);

    CHECK(stats.samples == 3);
    CHECK(stats.min_interval_us == 0);
    CHECK(stats.max_interval_us == 40000);
    CHECK(stats.sum_interval_us == 60000);

    // A zero interval must remain the minimum
    // even when it is the first sample in a new window.
    stats.resetWindow(1060000);

    stats.record(1060000, 0, false);
    stats.record(1090000, 0, false);

    CHECK(stats.samples == 2);
    CHECK(stats.min_interval_us == 0);
    CHECK(stats.max_interval_us == 30000);
    CHECK(stats.sum_interval_us == 30000);

    // A new window must initialize its own bounds.
    stats.resetWindow(1090000);
    stats.record(1100000, 0, false);

    CHECK(stats.samples == 1);
    CHECK(stats.min_interval_us == 10000);
    CHECK(stats.max_interval_us == 10000);

    return true;
}

static bool test_pts_interval_bounds()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.00, 0.02f);
    stats.record(1020000, 0.02, 0.02f);
    stats.record(1040000, 0.02, 0.02f);
    stats.record(1080000, 0.06, 0.02f);

    CHECK(stats.samples == 3);
    CHECK(stats.min_interval_us == 0);
    CHECK(stats.max_interval_us == 40000);
    CHECK(stats.sum_interval_us == 60000);

    stats.resetWindow(1080000);

    stats.record(1100000, 0.06, 0.02f);
    stats.record(1130000, 0.09, 0.02f);

    CHECK(stats.samples == 2);
    CHECK(stats.min_interval_us == 0);
    CHECK(stats.max_interval_us == 30000);
    CHECK(stats.sum_interval_us == 30000);

    stats.resetWindow(1130000);
    stats.record(1140000, 0.10, 0.02f);

    CHECK(stats.samples == 1);
    CHECK(stats.min_interval_us == 10000);
    CHECK(stats.max_interval_us == 10000);

    return true;
}

static bool test_duration_bounds()
{
    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.00, 0.04f);
    stats.record(1040000, 0.04, 0.00f);
    stats.record(1050000, 0.05, 0.01f);
    stats.record(1080000, 0.08, 0.03f);

    CHECK(stats.duration_samples == 3);
    CHECK(stats.min_duration_us == 10000);
    CHECK(stats.max_duration_us == 40000);
    CHECK(stats.sum_duration_us == 80000);

    stats.resetWindow(1080000);

    CHECK(stats.duration_samples == 0);
    CHECK(stats.min_duration_us == 0);
    CHECK(stats.max_duration_us == 0);

    stats.record(1100000, 0.10, 0.02f);

    CHECK(stats.duration_samples == 1);
    CHECK(stats.min_duration_us == 20000);
    CHECK(stats.max_duration_us == 20000);
    CHECK(stats.averageDurationUs() == 20000);

    return true;
}


static bool test_delivery_counter_saturation()
{
    const auto limit =
        std::numeric_limits<std::int64_t>::max();

    GameHub::DecoderDeliveryStats stats;

    stats.record(1000000, 0, false);

    stats.lost_samples = limit - 2;
    stats.recovered_samples = limit - 1;

    stats.record(1020000, 5, true);

    CHECK(stats.lost_samples == limit);
    CHECK(stats.recovered_samples == limit);

    stats.record(1040000, 10, true);

    CHECK(stats.lost_samples == limit);
    CHECK(stats.recovered_samples == limit);
    CHECK(stats.samples == 2);

    stats.resetWindow(1040000);

    CHECK(stats.lost_samples == 0);
    CHECK(stats.recovered_samples == 0);

    stats.record(1060000, -5, false);

    CHECK(stats.lost_samples == 0);

    stats.record(1080000, 3, true);

    CHECK(stats.lost_samples == 3);
    CHECK(stats.recovered_samples == 1);

    return true;
}

static bool test_delivery_interval_overflow()
{
    const auto sum_limit =
        std::numeric_limits<std::int64_t>::max();

    const auto count_limit =
        std::numeric_limits<int>::max();

    // Exercise the accumulator limit.
    GameHub::DecoderDeliveryStats sum_stats;

    sum_stats.record(1000000, 0, false);

    sum_stats.samples = 2;
    sum_stats.sum_interval_us = sum_limit - 20000;
    sum_stats.min_interval_us = 10000;
    sum_stats.max_interval_us = sum_limit - 30000;

    sum_stats.record(1020000, 0, false);

    CHECK(sum_stats.sum_interval_us == sum_limit);
    CHECK(sum_stats.samples == 3);

    sum_stats.record(1040000, 0, false);

    CHECK(sum_stats.sum_interval_us == sum_limit);
    CHECK(sum_stats.samples == 3);
    CHECK(sum_stats.last_sample_us == 1040000);
    CHECK(sum_stats.min_interval_us == 10000);
    CHECK(sum_stats.max_interval_us == sum_limit - 30000);

    // Exercise the sample counter limit independently.
    GameHub::DecoderDeliveryStats count_stats;

    count_stats.record(1000000, 0, false);

    count_stats.samples = count_limit - 1;
    count_stats.sum_interval_us = 0;

    count_stats.record(1020000, 0, false);

    CHECK(count_stats.samples == count_limit);
    CHECK(count_stats.sum_interval_us == 20000);

    count_stats.record(1040000, 0, false);

    CHECK(count_stats.samples == count_limit);
    CHECK(count_stats.sum_interval_us == 20000);
    CHECK(count_stats.last_sample_us == 1040000);

    return true;
}

static bool test_pts_accumulator_overflow()
{
    const auto limit =
        std::numeric_limits<std::int64_t>::max();

    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.0, 0.02f);

    stats.samples = 2;
    stats.duration_samples = 2;
    stats.sum_interval_us = limit - 20000;
    stats.sum_duration_us = limit - 20000;

    stats.record(1020000, 0.02, 0.02f);

    CHECK(stats.sum_interval_us == limit);
    CHECK(stats.sum_duration_us == limit);
    CHECK(stats.samples == 3);
    CHECK(stats.duration_samples == 3);

    stats.record(1040000, 0.04, 0.02f);

    CHECK(stats.sum_interval_us == limit);
    CHECK(stats.sum_duration_us == limit);
    CHECK(stats.samples == 3);
    CHECK(stats.duration_samples == 3);
    CHECK(stats.last_pts == 0.04);

    return true;
}

static bool test_pts_sample_counter_overflow()
{
    const auto limit =
        std::numeric_limits<int>::max();

    GameHub::DecoderFramePtsStats stats;

    stats.record(1000000, 0.0, 0.02f);

    stats.samples = limit - 1;
    stats.duration_samples = limit - 1;

    stats.record(1020000, 0.02, 0.02f);

    CHECK(stats.samples == limit);
    CHECK(stats.duration_samples == limit);
    CHECK(stats.sum_interval_us == 20000);
    CHECK(stats.sum_duration_us == 40000);

    stats.record(1040000, 0.04, 0.02f);

    CHECK(stats.samples == limit);
    CHECK(stats.duration_samples == limit);
    CHECK(stats.sum_interval_us == 20000);
    CHECK(stats.sum_duration_us == 40000);

    stats.resetWindow(1040000);

    stats.record(1060000, 0.06, 0.02f);

    CHECK(stats.samples == 1);
    CHECK(stats.duration_samples == 1);
    CHECK(stats.sum_interval_us == 20000);
    CHECK(stats.sum_duration_us == 20000);

    return true;
}


static bool test_telemetry_clock_normalization()
{
    const auto signed_limit =
        std::numeric_limits<std::int64_t>::max();

    const auto limit =
        static_cast<std::uint64_t>(signed_limit);

    CHECK(GameHub::normalizeTelemetryClockUs(0) == 0);

    CHECK(
        GameHub::normalizeTelemetryClockUs(1000000)
        == 1000000);

    CHECK(
        GameHub::normalizeTelemetryClockUs(limit)
        == signed_limit);

    CHECK(
        GameHub::normalizeTelemetryClockUs(limit + 1)
        == 0);

    CHECK(
        GameHub::normalizeTelemetryClockUs(
            std::numeric_limits<std::uint64_t>::max())
        == 0);

    return true;
}


static bool test_duration_only_publication()
{
    GameHub::DecoderFramePtsStats stats;

    const double invalid_pts =
        std::numeric_limits<double>::quiet_NaN();

    CHECK(!stats.record(1000000, invalid_pts, 0.02f));
    CHECK(!stats.record(1999999, invalid_pts, 0.03f));
    CHECK(stats.record(2000000, invalid_pts, 0.04f));

    CHECK(stats.samples == 0);
    CHECK(stats.averageIntervalUs() == 0);

    CHECK(stats.duration_samples == 3);
    CHECK(stats.min_duration_us == 20000);
    CHECK(stats.max_duration_us == 40000);
    CHECK(stats.averageDurationUs() == 30000);

    return true;
}

static bool test_interval_only_publication()
{
    GameHub::DecoderFramePtsStats stats;

    CHECK(!stats.record(1000000, 0.00, 0.0f));
    CHECK(!stats.record(1999999, 0.02, 0.0f));
    CHECK(stats.record(2000000, 0.06, 0.0f));

    CHECK(stats.samples == 2);
    CHECK(stats.min_interval_us == 20000);
    CHECK(stats.max_interval_us == 40000);
    CHECK(stats.averageIntervalUs() == 30000);

    CHECK(stats.duration_samples == 0);
    CHECK(stats.averageDurationUs() == 0);

    return true;
}

static bool test_empty_window_publication()
{
    GameHub::DecoderFramePtsStats stats;

    const double invalid_pts =
        std::numeric_limits<double>::quiet_NaN();

    CHECK(!stats.record(1000000, invalid_pts, 0.0f));
    CHECK(!stats.record(2000000, invalid_pts, 0.0f));
    CHECK(!stats.record(3000000, invalid_pts, 0.0f));

    CHECK(stats.samples == 0);
    CHECK(stats.duration_samples == 0);
    CHECK(stats.averageIntervalUs() == 0);
    CHECK(stats.averageDurationUs() == 0);

    return true;
}

static bool test_zero_interval_publication()
{
    GameHub::DecoderFramePtsStats stats;

    CHECK(!stats.record(1000000, 0.0, 0.0f));
    CHECK(stats.record(2000000, 0.0, 0.0f));

    CHECK(stats.samples == 1);
    CHECK(stats.min_interval_us == 0);
    CHECK(stats.max_interval_us == 0);
    CHECK(stats.averageIntervalUs() == 0);

    CHECK(stats.duration_samples == 0);

    return true;
}

static bool test_publication_window_reset()
{
    GameHub::DecoderFramePtsStats stats;

    CHECK(!stats.record(1000000, 0.00, 0.02f));
    CHECK(stats.record(2000000, 0.02, 0.02f));

    CHECK(stats.samples == 1);
    CHECK(stats.duration_samples == 2);
    CHECK(stats.averageIntervalUs() == 20000);
    CHECK(stats.averageDurationUs() == 20000);

    stats.resetWindow(2000000);

    CHECK(stats.last_log_us == 2000000);
    CHECK(stats.samples == 0);
    CHECK(stats.duration_samples == 0);
    CHECK(stats.averageIntervalUs() == 0);
    CHECK(stats.averageDurationUs() == 0);

    CHECK(!stats.record(2020000, 0.04, 0.02f));
    CHECK(!stats.record(2999999, 0.06, 0.02f));
    CHECK(stats.record(3000000, 0.08, 0.02f));

    CHECK(stats.samples == 3);
    CHECK(stats.duration_samples == 3);
    CHECK(stats.averageIntervalUs() == 20000);
    CHECK(stats.averageDurationUs() == 20000);

    return true;
}

using PreparationOutcome = GameHub::FramePreparationOutcome;
using PreparationStats = GameHub::FramePreparationStats;

struct PreparationCase
{
    PreparationOutcome outcome;
    std::uint64_t PreparationStats::*counter;
    bool ready;
};

static constexpr PreparationCase preparation_cases[] = {
    {
        PreparationOutcome::SoftwareReady,
        &PreparationStats::software_ready,
        true
    },
    {
        PreparationOutcome::DirectReady,
        &PreparationStats::direct_ready,
        true
    },
    {
        PreparationOutcome::TransferReady,
        &PreparationStats::transfer_ready,
        true
    },
    {
        PreparationOutcome::MissingFrame,
        &PreparationStats::missing_frame,
        false
    },
    {
        PreparationOutcome::InvalidFormat,
        &PreparationStats::invalid_format,
        false
    },
    {
        PreparationOutcome::SoftwareMissingPlanes,
        &PreparationStats::software_missing_planes,
        false
    },
    {
        PreparationOutcome::DirectMissingPlanes,
        &PreparationStats::direct_missing_planes,
        false
    },
    {
        PreparationOutcome::TransferMissingPlanes,
        &PreparationStats::transfer_missing_planes,
        false
    },
    {
        PreparationOutcome::TransferAllocationFailure,
        &PreparationStats::transfer_allocation_failures,
        false
    },
    {
        PreparationOutcome::TransferFailure,
        &PreparationStats::transfer_failures,
        false
    }
};

static bool test_preparation_initial_state()
{
    GameHub::DecoderTelemetry telemetry;

    for (const auto &entry : preparation_cases)
    {
        CHECK((telemetry.preparation.*entry.counter) == 0);
    }

    return true;
}

static bool check_preparation_outcomes(bool ready)
{
    for (const auto &selected : preparation_cases)
    {
        if (selected.ready != ready)
            continue;

        GameHub::DecoderTelemetry telemetry;

        // Record the same outcome three times.
        // Only its associated counter may change.
        for (std::uint64_t expected = 1;
             expected <= 3;
             expected++)
        {
            CHECK(
                telemetry.preparation.record(
                    selected.outcome) == selected.ready);

            for (const auto &entry : preparation_cases)
            {
                const auto expected_count =
                    entry.outcome == selected.outcome
                        ? expected
                        : 0;

                CHECK(
                    (telemetry.preparation.*entry.counter) ==
                    expected_count);
            }
        }
    }

    return true;
}

static bool test_preparation_success_outcomes()
{
    return check_preparation_outcomes(true);
}

static bool test_preparation_failure_outcomes()
{
    return check_preparation_outcomes(false);
}

using HandoffStats = GameHub::FrameHandoffStats;
using AtomicCounter = GameHub::SaturatingTelemetryCounter;
using HandoffCounter = AtomicCounter HandoffStats::*;

static constexpr HandoffCounter handoff_counters[] = {
    &HandoffStats::missing_decoder_callbacks,
    &HandoffStats::empty_pulls,
    &HandoffStats::empty_pull_legacy_lost_frames,
    &HandoffStats::empty_pull_negative_loss_reports,
    &HandoffStats::dispatch_attempts,
    &HandoffStats::dispatch_accepted,
    &HandoffStats::dispatch_rejected,
    &HandoffStats::present_calls,
    &HandoffStats::stale_frame_callbacks,
    &HandoffStats::stale_dispatch_frames,
    &HandoffStats::reveal_refused_frames,
    &HandoffStats::dispatch_discarded_before_execution
};

static bool test_handoff_initial_state()
{
    GameHub::DecoderTelemetry telemetry;

    for (const auto counter : handoff_counters)
    {
        CHECK((telemetry.handoff.*counter).load() == 0);
    }

    return true;
}

static bool test_handoff_missing_decoder()
{
    GameHub::DecoderTelemetry telemetry;
    auto &stats = telemetry.handoff;

    stats.missing_decoder_callbacks.add();
    stats.missing_decoder_callbacks.add();
    stats.missing_decoder_callbacks.add();

    for (const auto counter : handoff_counters)
    {
        const auto expected =
            counter == &HandoffStats::missing_decoder_callbacks
                ? 3u
                : 0u;

        CHECK((stats.*counter).load() == expected);
    }

    return true;
}

static bool test_handoff_empty_pull_reports()
{
    GameHub::DecoderTelemetry telemetry;
    auto &stats = telemetry.handoff;

    constexpr auto max_report =
        std::numeric_limits<std::int32_t>::max();

    constexpr auto min_report =
        std::numeric_limits<std::int32_t>::min();

    const struct
    {
        std::int32_t reported;
        std::uint64_t total;
        std::uint64_t negative;
    } cases[] = {
        {0, 0, 0},
        {5, 5, 0},
        {-2, 5, 1},
        {3, 8, 1},
        {min_report, 8, 2},
        {max_report,
         8u + static_cast<std::uint64_t>(max_report), 2},
        {max_report,
         8u + 2u * static_cast<std::uint64_t>(max_report), 2},
        {0,
         8u + 2u * static_cast<std::uint64_t>(max_report), 2}
    };

    std::uint64_t pulls = 0;

    for (const auto &entry : cases)
    {
        stats.recordEmptyPull(entry.reported);
        pulls++;

        CHECK(stats.empty_pulls.load() == pulls);

        CHECK(
            stats.empty_pull_legacy_lost_frames.load() ==
            entry.total);

        CHECK(
            stats.empty_pull_negative_loss_reports.load() ==
            entry.negative);

        // Empty pulls must not affect unrelated counters.
        for (const auto counter : handoff_counters)
        {
            if (counter == &HandoffStats::empty_pulls ||
                counter ==
                    &HandoffStats::empty_pull_legacy_lost_frames ||
                counter ==
                    &HandoffStats::empty_pull_negative_loss_reports)
                continue;

            CHECK((stats.*counter).load() == 0);
        }
    }

    return true;
}

static bool test_handoff_dispatch_results()
{
    GameHub::DecoderTelemetry telemetry;
    auto &stats = telemetry.handoff;

    // First invocation accepted, but not yet executed.
    stats.dispatch_attempts.add();
    stats.recordDispatchResult(true);

    CHECK(stats.dispatch_attempts.load() == 1);
    CHECK(stats.dispatch_accepted.load() == 1);
    CHECK(stats.dispatch_rejected.load() == 0);
    CHECK(stats.present_calls.load() == 0);

    // Second invocation rejected.
    stats.dispatch_attempts.add();
    stats.recordDispatchResult(false);

    CHECK(stats.dispatch_attempts.load() == 2);
    CHECK(stats.dispatch_accepted.load() == 1);
    CHECK(stats.dispatch_rejected.load() == 1);
    CHECK(stats.present_calls.load() == 0);

    // Third invocation accepted and executed before
    // the producer records the invocation result.
    stats.dispatch_attempts.add();
    stats.present_calls.add();
    stats.recordDispatchResult(true);

    CHECK(stats.dispatch_attempts.load() == 3);
    CHECK(stats.dispatch_accepted.load() == 2);
    CHECK(stats.dispatch_rejected.load() == 1);
    CHECK(stats.present_calls.load() == 1);

    // The first accepted invocation is finally executed.
    stats.present_calls.add();

    CHECK(stats.present_calls.load() == 2);

    CHECK(
        stats.dispatch_attempts.load() ==
        stats.dispatch_accepted.load() +
        stats.dispatch_rejected.load());

    for (const auto counter : handoff_counters)
    {
        if (counter == &HandoffStats::dispatch_attempts ||
            counter == &HandoffStats::dispatch_accepted ||
            counter == &HandoffStats::dispatch_rejected ||
            counter == &HandoffStats::present_calls)
            continue;

        CHECK((stats.*counter).load() == 0);
    }

    return true;
}

using DispatchLifecycle = GameHub::FrameDispatchLifecycle;

static bool test_lifecycle_execution_after_acceptance()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    {
        DispatchLifecycle lifecycle(telemetry);

        stats.dispatch_attempts.add();
        lifecycle.recordDispatchResult(true);

        CHECK(stats.dispatch_accepted.load() == 1);
        CHECK(stats.present_calls.load() == 0);

        lifecycle.beginCallback();
        stats.present_calls.add();
    }

    CHECK(stats.dispatch_attempts.load() == 1);
    CHECK(stats.dispatch_accepted.load() == 1);
    CHECK(stats.dispatch_rejected.load() == 0);
    CHECK(stats.present_calls.load() == 1);
    CHECK(stats.dispatch_discarded_before_execution.load() == 0);

    return true;
}

static bool test_lifecycle_execution_before_acceptance()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    {
        DispatchLifecycle lifecycle(telemetry);

        stats.dispatch_attempts.add();

        // The callback executes before the producer
        // records the invocation result.
        lifecycle.beginCallback();
        stats.present_calls.add();

        CHECK(stats.dispatch_accepted.load() == 0);
        CHECK(stats.present_calls.load() == 1);

        lifecycle.recordDispatchResult(true);
    }

    CHECK(stats.dispatch_attempts.load() == 1);
    CHECK(stats.dispatch_accepted.load() == 1);
    CHECK(stats.present_calls.load() == 1);
    CHECK(stats.dispatch_discarded_before_execution.load() == 0);

    return true;
}

static bool test_lifecycle_rejected_or_unsubmitted()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    {
        DispatchLifecycle lifecycle(telemetry);

        stats.dispatch_attempts.add();
        lifecycle.recordDispatchResult(false);
    }

    CHECK(stats.dispatch_attempts.load() == 1);
    CHECK(stats.dispatch_accepted.load() == 0);
    CHECK(stats.dispatch_rejected.load() == 1);
    CHECK(stats.dispatch_discarded_before_execution.load() == 0);

    {
        // Constructed but never submitted.
        DispatchLifecycle lifecycle(telemetry);
    }

    CHECK(stats.dispatch_attempts.load() == 1);
    CHECK(stats.dispatch_rejected.load() == 1);
    CHECK(stats.present_calls.load() == 0);
    CHECK(stats.dispatch_discarded_before_execution.load() == 0);

    return true;
}

static bool test_lifecycle_discarded_invocations()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    // Simulate the references owned by the producer
    // and the queued Qt invocation.
    for (bool queue_released_first : {false, true})
    {
        const auto previous =
            stats.dispatch_discarded_before_execution.load();

        auto producer =
            std::make_shared<DispatchLifecycle>(telemetry);

        auto queued = producer;

        stats.dispatch_attempts.add();

        if (queue_released_first)
        {
            // The queued invocation is destroyed before
            // the producer records the acceptance.
            queued.reset();

            CHECK(
                stats.dispatch_discarded_before_execution.load()
                == previous);

            producer->recordDispatchResult(true);

            CHECK(
                stats.dispatch_discarded_before_execution.load()
                == previous);

            producer.reset();
        }
        else
        {
            producer->recordDispatchResult(true);
            producer.reset();

            CHECK(
                stats.dispatch_discarded_before_execution.load()
                == previous);

            queued.reset();
        }

        CHECK(
            stats.dispatch_discarded_before_execution.load()
            == previous + 1);
    }

    CHECK(stats.dispatch_attempts.load() == 2);
    CHECK(stats.dispatch_accepted.load() == 2);
    CHECK(stats.dispatch_rejected.load() == 0);
    CHECK(stats.present_calls.load() == 0);
    CHECK(stats.dispatch_discarded_before_execution.load() == 2);

    return true;
}

static bool test_lifecycle_explicit_abandonment()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    // A stale notification does not represent
    // an already dispatched frame.
    stats.stale_frame_callbacks.add();

    {
        DispatchLifecycle lifecycle(telemetry);

        stats.dispatch_attempts.add();
        lifecycle.recordDispatchResult(true);

        lifecycle.beginCallback();
        stats.stale_dispatch_frames.add();
    }

    {
        DispatchLifecycle lifecycle(telemetry);

        stats.dispatch_attempts.add();
        lifecycle.recordDispatchResult(true);

        lifecycle.beginCallback();
        stats.reveal_refused_frames.add();
    }

    CHECK(stats.stale_frame_callbacks.load() == 1);
    CHECK(stats.stale_dispatch_frames.load() == 1);
    CHECK(stats.reveal_refused_frames.load() == 1);

    CHECK(stats.dispatch_attempts.load() == 2);
    CHECK(stats.dispatch_accepted.load() == 2);
    CHECK(stats.dispatch_rejected.load() == 0);
    CHECK(stats.present_calls.load() == 0);

    // Both callbacks executed, so neither may be
    // classified as discarded before execution.
    CHECK(stats.dispatch_discarded_before_execution.load() == 0);

    return true;
}

static bool test_lifecycle_telemetry_ownership()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    std::weak_ptr<GameHub::DecoderTelemetry> weak = telemetry;

    auto lifecycle =
        std::make_shared<DispatchLifecycle>(telemetry);

    telemetry->handoff.dispatch_attempts.add();
    lifecycle->recordDispatchResult(true);

    // Release the original session reference.
    telemetry.reset();

    CHECK(!weak.expired());

    auto retained = weak.lock();

    CHECK(retained != nullptr);
    CHECK(retained->handoff.dispatch_accepted.load() == 1);

    lifecycle.reset();

    CHECK(
        retained->handoff
            .dispatch_discarded_before_execution.load() == 1);

    retained.reset();

    // No lifecycle reference or ownership cycle remains.
    CHECK(weak.expired());

    return true;
}

static bool test_preparation_saturation()
{
    constexpr auto limit =
        std::numeric_limits<std::uint64_t>::max();

    for (const auto &selected : preparation_cases)
    {
        GameHub::DecoderTelemetry telemetry;

        auto &counter =
            telemetry.preparation.*selected.counter;

        counter = limit - 1;

        for (unsigned iteration = 0;
             iteration < 3;
             iteration++)
        {
            CHECK(
                telemetry.preparation.record(
                    selected.outcome) == selected.ready);

            CHECK(counter == limit);

            for (const auto &entry : preparation_cases)
            {
                const auto expected =
                    entry.outcome == selected.outcome
                        ? limit
                        : 0;

                CHECK(
                    (telemetry.preparation.*entry.counter)
                    == expected);
            }
        }
    }

    return true;
}

static bool test_handoff_saturation()
{
    constexpr auto limit =
        std::numeric_limits<std::uint64_t>::max();

    for (const auto selected : handoff_counters)
    {
        GameHub::DecoderTelemetry telemetry;

        auto &counter = telemetry.handoff.*selected;

        counter.add(0);
        CHECK(counter.load() == 0);

        counter.add(limit - 2);
        CHECK(counter.load() == limit - 2);

        counter.add();
        CHECK(counter.load() == limit - 1);

        // Deliberately exceed the remaining capacity.
        counter.add(10);
        CHECK(counter.load() == limit);

        counter.add();
        counter.add(limit);
        counter.add(0);

        CHECK(counter.load() == limit);

        for (const auto entry : handoff_counters)
        {
            const auto expected =
                entry == selected ? limit : 0;

            CHECK(
                (telemetry.handoff.*entry).load()
                == expected);
        }
    }

    return true;
}

static bool test_pipeline_session_isolation()
{
    GameHub::DecoderTelemetry first;

    for (const auto &entry : preparation_cases)
    {
        CHECK(
            first.preparation.record(entry.outcome)
            == entry.ready);
    }

    for (const auto counter : handoff_counters)
    {
        (first.handoff.*counter).add(5);
    }

    // Create a second session while the first still exists.
    GameHub::DecoderTelemetry second;

    for (const auto &entry : preparation_cases)
    {
        CHECK((second.preparation.*entry.counter) == 0);
    }

    for (const auto counter : handoff_counters)
    {
        CHECK((second.handoff.*counter).load() == 0);
    }

    for (const auto &entry : preparation_cases)
    {
        CHECK(
            second.preparation.record(entry.outcome)
            == entry.ready);

        CHECK(
            second.preparation.record(entry.outcome)
            == entry.ready);
    }

    for (const auto counter : handoff_counters)
    {
        (second.handoff.*counter).add(3);
    }

    // Periodic statistical windows must not reset
    // cumulative preparation or handoff counters.
    first.delivery.resetWindow(1000000);
    first.pts.resetWindow(1000000);

    for (const auto &entry : preparation_cases)
    {
        CHECK((first.preparation.*entry.counter) == 1);
        CHECK((second.preparation.*entry.counter) == 2);
    }

    for (const auto counter : handoff_counters)
    {
        CHECK((first.handoff.*counter).load() == 5);
        CHECK((second.handoff.*counter).load() == 3);
    }

    return true;
}

static bool test_handoff_concurrent_updates()
{
    GameHub::DecoderTelemetry telemetry;

    auto &stats = telemetry.handoff;

    constexpr unsigned thread_count = 4;
    constexpr unsigned iterations = 25000;

    constexpr std::uint64_t expected =
        static_cast<std::uint64_t>(thread_count) *
        iterations;

    std::atomic<bool> start{false};

    std::vector<std::thread> workers;
    workers.reserve(thread_count);

    for (unsigned i = 0; i < thread_count; i++)
    {
        workers.emplace_back([&]()
        {
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();

            for (unsigned j = 0; j < iterations; j++)
            {
                stats.recordEmptyPull(3);
                stats.recordEmptyPull(-1);
                stats.recordEmptyPull(0);

                stats.dispatch_attempts.add();
                stats.recordDispatchResult(true);
                stats.present_calls.add();

                stats.dispatch_attempts.add();
                stats.recordDispatchResult(false);
            }
        });
    }

    start.store(true, std::memory_order_release);

    for (auto &worker : workers)
        worker.join();

    CHECK(stats.empty_pulls.load() == expected * 3);

    CHECK(
        stats.empty_pull_legacy_lost_frames.load()
        == expected * 3);

    CHECK(
        stats.empty_pull_negative_loss_reports.load()
        == expected);

    CHECK(stats.dispatch_attempts.load() == expected * 2);
    CHECK(stats.dispatch_accepted.load() == expected);
    CHECK(stats.dispatch_rejected.load() == expected);
    CHECK(stats.present_calls.load() == expected);

    CHECK(stats.missing_decoder_callbacks.load() == 0);
    CHECK(stats.stale_frame_callbacks.load() == 0);
    CHECK(stats.stale_dispatch_frames.load() == 0);
    CHECK(stats.reveal_refused_frames.load() == 0);

    CHECK(
        stats.dispatch_discarded_before_execution.load()
        == 0);

    return true;
}

static bool test_atomic_concurrent_saturation()
{
    AtomicCounter counter;

    constexpr auto limit =
        std::numeric_limits<std::uint64_t>::max();

    counter.add(limit - 1000);

    std::atomic<bool> start{false};

    std::vector<std::thread> workers;
    workers.reserve(4);

    for (unsigned i = 0; i < 4; i++)
    {
        workers.emplace_back([&]()
        {
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();

            for (unsigned j = 0; j < 1000; j++)
                counter.add(3);
        });
    }

    start.store(true, std::memory_order_release);

    for (auto &worker : workers)
        worker.join();

    CHECK(counter.load() == limit);

    counter.add(limit);

    CHECK(counter.load() == limit);

    return true;
}

static bool test_lifecycle_concurrent_ownership()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    constexpr unsigned count = 1000;

    std::vector<std::shared_ptr<DispatchLifecycle>>
        producer_refs;

    std::vector<std::shared_ptr<DispatchLifecycle>>
        consumer_refs;

    producer_refs.reserve(count);
    consumer_refs.reserve(count);

    for (unsigned i = 0; i < count; i++)
    {
        auto lifecycle =
            std::make_shared<DispatchLifecycle>(telemetry);

        producer_refs.push_back(lifecycle);
        consumer_refs.push_back(lifecycle);

        stats.dispatch_attempts.add();
    }

    std::atomic<bool> start{false};

    std::thread producer([&]()
    {
        while (!start.load(std::memory_order_acquire))
            std::this_thread::yield();

        for (auto &lifecycle : producer_refs)
        {
            lifecycle->recordDispatchResult(true);
            lifecycle.reset();
        }
    });

    std::thread consumer([&]()
    {
        while (!start.load(std::memory_order_acquire))
            std::this_thread::yield();

        for (unsigned i = 0; i < count; i++)
        {
            auto &lifecycle = consumer_refs[i];

            // Half of the callbacks execute.
            // The other half are discarded.
            if (i % 2 == 0)
            {
                lifecycle->beginCallback();
                stats.present_calls.add();
            }

            lifecycle.reset();
        }
    });

    start.store(true, std::memory_order_release);

    producer.join();
    consumer.join();

    CHECK(stats.dispatch_attempts.load() == count);
    CHECK(stats.dispatch_accepted.load() == count);
    CHECK(stats.dispatch_rejected.load() == 0);
    CHECK(stats.present_calls.load() == count / 2);

    CHECK(
        stats.dispatch_discarded_before_execution.load()
        == count / 2);

    CHECK(stats.stale_dispatch_frames.load() == 0);
    CHECK(stats.reveal_refused_frames.load() == 0);

    for (const auto &reference : producer_refs)
        CHECK(reference == nullptr);

    for (const auto &reference : consumer_refs)
        CHECK(reference == nullptr);

    CHECK(telemetry.use_count() == 1);

    return true;
}

static bool run_test(const char *name, bool (*test)())
{
    const bool success = test();

    std::printf("%s: %s\n",
                success ? "PASS" : "FAIL",
                name);

    return success;
}

int main()
{
    bool ok = true;

    ok &= run_test("initial state", test_initial_state);
    ok &= run_test("session reconnection", test_session_reconnection);
    ok &= run_test("independent instances", test_independent_instances);
    ok &= run_test("window reset", test_window_reset);
    ok &= run_test("empty duration average",
                   test_duration_average_empty);
    ok &= run_test("single frame duration average",
                   test_duration_average_single_frame);
    ok &= run_test("constant duration average",
                   test_duration_average_constant);
    ok &= run_test("variable duration average",
                   test_duration_average_variable);
    ok &= run_test("duration average window reset",
                   test_duration_average_window_reset);
    ok &= run_test("delivery invalid clock",
                   test_delivery_invalid_clock);
    ok &= run_test("PTS invalid clock",
                   test_pts_invalid_clock);
    ok &= run_test("delivery clock backwards",
                   test_delivery_clock_backwards);
    ok &= run_test("PTS clock backwards",
                   test_pts_clock_backwards);
    ok &= run_test("equal clock samples",
                   test_equal_clock_samples);
    ok &= run_test("clock recovery window",
                   test_clock_recovery_window);
    ok &= run_test("valid time conversion",
                   test_valid_time_conversion);
    ok &= run_test("invalid time conversion",
                   test_invalid_time_conversion);
    ok &= run_test("invalid PTS",
                   test_invalid_pts);
    ok &= run_test("PTS backwards",
                   test_pts_backwards);
    ok &= run_test("equal PTS",
                   test_equal_pts);
    ok &= run_test("invalid durations",
                   test_invalid_durations);
    ok &= run_test("delivery interval bounds",
                   test_delivery_interval_bounds);
    ok &= run_test("PTS interval bounds",
                   test_pts_interval_bounds);
    ok &= run_test("duration bounds",
                   test_duration_bounds);
    ok &= run_test("delivery counter saturation",
                   test_delivery_counter_saturation);
    ok &= run_test("delivery interval overflow",
                   test_delivery_interval_overflow);
    ok &= run_test("PTS accumulator overflow",
                   test_pts_accumulator_overflow);
    ok &= run_test("PTS sample counter overflow",
                   test_pts_sample_counter_overflow);
    ok &= run_test("telemetry clock normalization",
                   test_telemetry_clock_normalization);
    ok &= run_test("duration only publication",
                   test_duration_only_publication);
    ok &= run_test("interval only publication",
                   test_interval_only_publication);
    ok &= run_test("empty window publication",
                   test_empty_window_publication);
    ok &= run_test("zero interval publication",
                   test_zero_interval_publication);
    ok &= run_test("publication window reset",
                   test_publication_window_reset);

    ok &= run_test("preparation initial state",
                   test_preparation_initial_state);
    ok &= run_test("preparation success outcomes",
                   test_preparation_success_outcomes);
    ok &= run_test("preparation failure outcomes",
                   test_preparation_failure_outcomes);

    ok &= run_test("handoff initial state",
                   test_handoff_initial_state);
    ok &= run_test("handoff missing decoder",
                   test_handoff_missing_decoder);
    ok &= run_test("handoff empty pull reports",
                   test_handoff_empty_pull_reports);
    ok &= run_test("handoff dispatch results",
                   test_handoff_dispatch_results);

    ok &= run_test("lifecycle execution after acceptance",
                   test_lifecycle_execution_after_acceptance);
    ok &= run_test("lifecycle execution before acceptance",
                   test_lifecycle_execution_before_acceptance);
    ok &= run_test("lifecycle rejected or unsubmitted",
                   test_lifecycle_rejected_or_unsubmitted);
    ok &= run_test("lifecycle discarded invocations",
                   test_lifecycle_discarded_invocations);
    ok &= run_test("lifecycle explicit abandonment",
                   test_lifecycle_explicit_abandonment);
    ok &= run_test("lifecycle telemetry ownership",
                   test_lifecycle_telemetry_ownership);

    ok &= run_test("preparation saturation",
                   test_preparation_saturation);
    ok &= run_test("handoff saturation",
                   test_handoff_saturation);
    ok &= run_test("pipeline session isolation",
                   test_pipeline_session_isolation);
    ok &= run_test("handoff concurrent updates",
                   test_handoff_concurrent_updates);
    ok &= run_test("atomic concurrent saturation",
                   test_atomic_concurrent_saturation);
    ok &= run_test("lifecycle concurrent ownership",
                   test_lifecycle_concurrent_ownership);

    return ok ? 0 : 1;
}
