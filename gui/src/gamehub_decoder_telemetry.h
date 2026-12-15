// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_DECODER_TELEMETRY_H
#define GAMEHUB_DECODER_TELEMETRY_H

#include <cstdint>
#include <cmath>
#include <limits>

namespace GameHub
{

// Normalize the native clock value for signed telemetry.
inline std::int64_t normalizeTelemetryClockUs(
    std::uint64_t now_us)
{
    const auto limit = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max());

    if (now_us > limit)
        return 0;

    return static_cast<std::int64_t>(now_us);
}

struct DecoderDeliveryStats
{
    std::int64_t last_sample_us = 0;
    std::int64_t last_log_us = 0;
    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;

    int samples = 0;
    std::int64_t lost_samples = 0;
    std::int64_t recovered_samples = 0;

    bool record(
        std::int64_t now_us,
        std::int32_t frames_lost,
        bool recovered)
    {
        // Discard the incomplete window after a clock discontinuity.
        if (now_us <= 0 ||
            (last_sample_us != 0 && now_us < last_sample_us))
        {
            resetWindow(0);
            last_sample_us = 0;

            if (now_us <= 0)
                return false;
        }

        const auto counter_max =
            std::numeric_limits<std::int64_t>::max();

        if (frames_lost > 0)
        {
            if (frames_lost > counter_max - lost_samples)
                lost_samples = counter_max;
            else
                lost_samples += frames_lost;
        }

        if (recovered && recovered_samples < counter_max)
            recovered_samples++;

        if (last_sample_us != 0)
        {
            const std::int64_t interval_us =
                now_us - last_sample_us;

            if (samples < std::numeric_limits<int>::max() &&
                interval_us <= counter_max - sum_interval_us)
            {
                if (samples == 0 ||
                    interval_us < min_interval_us)
                    min_interval_us = interval_us;

                if (samples == 0 ||
                    interval_us > max_interval_us)
                    max_interval_us = interval_us;

                sum_interval_us += interval_us;
                samples++;
            }
        }

        last_sample_us = now_us;

        if (last_log_us == 0)
            last_log_us = now_us;
        else if (now_us - last_log_us >= 1000000 &&
                 samples > 0)
            return true;

        return false;
    }

    void resetWindow(std::int64_t now_us)
    {
        last_log_us = now_us;
        min_interval_us = 0;
        max_interval_us = 0;
        sum_interval_us = 0;
        samples = 0;
        lost_samples = 0;
        recovered_samples = 0;
    }
};

// Convert non-negative seconds to rounded microseconds safely.
inline bool trySecondsToMicroseconds(
    double seconds,
    std::int64_t &result)
{
    if (!std::isfinite(seconds) || seconds < 0.0)
        return false;

    const double rounded_us = seconds * 1000000.0 + 0.5;

    // 2^63 is the exclusive upper bound for int64_t.
    if (!std::isfinite(rounded_us) ||
        rounded_us >= 0x1p63)
        return false;

    result = static_cast<std::int64_t>(rounded_us);

    return true;
}

struct DecoderFramePtsStats
{
    std::int64_t last_log_us = 0;
    std::int64_t last_sample_us = 0;
    double last_pts = -1.0;

    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;

    std::int64_t min_duration_us = 0;
    std::int64_t max_duration_us = 0;
    std::int64_t sum_duration_us = 0;

    int samples = 0;
    int duration_samples = 0;

    std::int64_t averageIntervalUs() const
    {
        return samples > 0
            ? sum_interval_us / samples
            : 0;
    }

    std::int64_t averageDurationUs() const
    {
        return duration_samples > 0
            ? sum_duration_us / duration_samples
            : 0;
    }

    bool record(
        std::int64_t now_us,
        double pts,
        float duration)
    {
        // Restart the measurement window after a clock discontinuity.
        if (now_us <= 0 ||
            (last_sample_us != 0 && now_us < last_sample_us))
        {
            resetWindow(0);
            last_sample_us = 0;
            last_pts = -1.0;

            if (now_us <= 0)
                return false;
        }

        last_sample_us = now_us;

        // Invalid PTS values must not bridge two valid intervals.
        std::int64_t validated_pts_us = 0;

        if (trySecondsToMicroseconds(pts, validated_pts_us))
        {
            if (last_pts >= 0.0 && pts >= last_pts)
            {
                std::int64_t interval_us = 0;

                if (trySecondsToMicroseconds(
                        pts - last_pts, interval_us) &&
                    samples < std::numeric_limits<int>::max() &&
                    interval_us <=
                        std::numeric_limits<std::int64_t>::max() -
                        sum_interval_us)
                {
                    if (samples == 0 ||
                        interval_us < min_interval_us)
                        min_interval_us = interval_us;

                    if (samples == 0 || interval_us > max_interval_us)
                        max_interval_us = interval_us;

                    sum_interval_us += interval_us;
                    samples++;
                }
            }

            // A backwards PTS becomes the new baseline.
            last_pts = pts;
        }
        else
        {
            last_pts = -1.0;
        }

        // Duration validity is independent of PTS validity.
        std::int64_t duration_us = 0;

        if (trySecondsToMicroseconds(duration, duration_us) &&
            duration_us > 0 &&
            duration_samples < std::numeric_limits<int>::max() &&
            duration_us <=
                std::numeric_limits<std::int64_t>::max() -
                sum_duration_us)
        {
            if (duration_samples == 0 ||
                duration_us < min_duration_us)
                min_duration_us = duration_us;

            if (duration_samples == 0 || duration_us > max_duration_us)
                max_duration_us = duration_us;

            sum_duration_us += duration_us;
            duration_samples++;
        }

        if (last_log_us == 0)
            last_log_us = now_us;
        else if (now_us - last_log_us >= 1000000 &&
                 (samples > 0 || duration_samples > 0))
            return true;

        return false;
    }

    void resetWindow(std::int64_t now_us)
    {
        last_log_us = now_us;

        min_interval_us = 0;
        max_interval_us = 0;
        sum_interval_us = 0;

        min_duration_us = 0;
        max_duration_us = 0;
        sum_duration_us = 0;

        samples = 0;
        duration_samples = 0;
    }
};

struct DecoderTelemetry
{
    DecoderDeliveryStats delivery;
    DecoderFramePtsStats pts;
};

}

#endif
