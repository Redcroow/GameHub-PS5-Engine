// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_DECODER_TELEMETRY_H
#define GAMEHUB_DECODER_TELEMETRY_H

#include <cstdint>

namespace GameHub
{

struct DecoderDeliveryStats
{
    std::int64_t last_sample_us = 0;
    std::int64_t last_log_us = 0;
    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;

    int samples = 0;
    int lost_samples = 0;
    int recovered_samples = 0;

    bool record(
        std::int64_t now_us,
        std::int32_t frames_lost,
        bool recovered)
    {
        if (frames_lost > 0)
            lost_samples += frames_lost;

        if (recovered)
            recovered_samples++;

        if (last_sample_us != 0)
        {
            const std::int64_t interval_us =
                now_us - last_sample_us;

            if (min_interval_us == 0 ||
                interval_us < min_interval_us)
                min_interval_us = interval_us;

            if (interval_us > max_interval_us)
                max_interval_us = interval_us;

            sum_interval_us += interval_us;
            samples++;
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

struct DecoderFramePtsStats
{
    std::int64_t last_log_us = 0;
    double last_pts = -1.0;

    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;

    std::int64_t min_duration_us = 0;
    std::int64_t max_duration_us = 0;
    std::int64_t sum_duration_us = 0;

    int samples = 0;

    bool record(
        std::int64_t now_us,
        double pts,
        float duration)
    {
        if (last_pts >= 0.0)
        {
            const std::int64_t interval_us =
                static_cast<std::int64_t>(
                    (pts - last_pts) * 1000000.0 + 0.5);

            if (min_interval_us == 0 ||
                interval_us < min_interval_us)
                min_interval_us = interval_us;

            if (interval_us > max_interval_us)
                max_interval_us = interval_us;

            sum_interval_us += interval_us;
            samples++;
        }

        last_pts = pts;

        const std::int64_t duration_us =
            static_cast<std::int64_t>(
                duration * 1000000.0 + 0.5);

        if (min_duration_us == 0 ||
            duration_us < min_duration_us)
            min_duration_us = duration_us;

        if (duration_us > max_duration_us)
            max_duration_us = duration_us;

        sum_duration_us += duration_us;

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

        min_duration_us = 0;
        max_duration_us = 0;
        sum_duration_us = 0;

        samples = 0;
    }
};

struct DecoderTelemetry
{
    DecoderDeliveryStats delivery;
    DecoderFramePtsStats pts;
};

}

#endif
