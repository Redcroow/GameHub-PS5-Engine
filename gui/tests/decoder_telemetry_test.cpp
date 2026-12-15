// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "../src/gamehub_decoder_telemetry.h"

#include <cstdio>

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

    return ok ? 0 : 1;
}
