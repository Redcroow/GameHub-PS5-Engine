// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "../src/gamehub_decoder_telemetry.h"

#include <cstdio>
#include <initializer_list>
#include <limits>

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

    return ok ? 0 : 1;
}
