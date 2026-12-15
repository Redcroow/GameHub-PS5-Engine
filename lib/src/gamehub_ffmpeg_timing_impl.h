// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_FFMPEG_TIMING_IMPL_H
#define GAMEHUB_FFMPEG_TIMING_IMPL_H

#include <chiaki/ffmpegdecoder.h>
#include <math.h>

static inline void gamehub_ffmpeg_update_sample_timing(
    ChiakiFfmpegDecoder *decoder,
    uint64_t sample_time_us,
    int32_t frames_lost,
    double default_duration_us)
{
    if(sample_time_us != 0 &&
        decoder->synthetic_last_sample_time_us != 0 &&
        sample_time_us >= decoder->synthetic_last_sample_time_us)
    {
        double observed_duration_us = (double)(
            sample_time_us - decoder->synthetic_last_sample_time_us);
        int64_t delivered_frames = (int64_t)frames_lost + 1;

        if(delivered_frames > 1)
            observed_duration_us /= (double)delivered_frames;
        if(observed_duration_us < default_duration_us)
            observed_duration_us = default_duration_us;
        else if(observed_duration_us > 1000000.0 / 15.0)
            observed_duration_us = 1000000.0 / 15.0;

        double candidate_diff = decoder->synthetic_candidate_duration_us > 0.0
            ? fabs(observed_duration_us - decoder->synthetic_candidate_duration_us) / decoder->synthetic_candidate_duration_us
            : 1.0;
        double current_diff = decoder->synthetic_frame_duration_us > 0.0
            ? fabs(observed_duration_us - decoder->synthetic_frame_duration_us) / decoder->synthetic_frame_duration_us
            : 1.0;
        if(current_diff >= 0.20)
        {
            if(candidate_diff <= 0.10)
                decoder->synthetic_candidate_count++;
            else
            {
                decoder->synthetic_candidate_duration_us = observed_duration_us;
                decoder->synthetic_candidate_count = 1;
            }
            if(decoder->synthetic_candidate_count >= 3)
            {
                decoder->synthetic_frame_duration_us = decoder->synthetic_candidate_duration_us;
                decoder->synthetic_candidate_count = 0;
            }
        }
        else
        {
            decoder->synthetic_candidate_duration_us = decoder->synthetic_frame_duration_us;
            decoder->synthetic_candidate_count = 0;
        }
    }
    else
    {
        decoder->synthetic_candidate_duration_us = decoder->synthetic_frame_duration_us;
        decoder->synthetic_candidate_count = 0;
    }
    decoder->synthetic_last_sample_time_us = sample_time_us;
}

#endif
