// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/ffmpegdecoder.h>
#include <chiaki/log.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

enum { MAX_SCRIPT_RESULTS = 32 };

typedef struct
{
    int send_results[MAX_SCRIPT_RESULTS];
    int receive_results[MAX_SCRIPT_RESULTS];

    size_t send_count;
    size_t receive_count;

    size_t send_calls;
    size_t receive_calls;

    size_t packet_alloc_calls;
    size_t frame_alloc_calls;

    size_t fail_packet_alloc_at;
    size_t fail_frame_alloc_at;
} MockCodec;

static MockCodec mock;

static void reset_mock(void)
{
    memset(&mock, 0, sizeof(mock));
}

// Only the test-specific decoder object calls these replacements.

int gamehub_test_avcodec_send_packet(
    AVCodecContext *context,
    const AVPacket *packet)
{
    (void)context;
    (void)packet;

    const size_t index = mock.send_calls++;

    if (index < mock.send_count)
        return mock.send_results[index];

    return 0;
}

int gamehub_test_avcodec_receive_frame(
    AVCodecContext *context,
    AVFrame *frame)
{
    (void)context;

    const size_t index = mock.receive_calls++;

    int result = AVERROR(EAGAIN);

    if (index < mock.receive_count)
        result = mock.receive_results[index];

    if (result == 0)
    {
        frame->pts = (int64_t)index * 16667;
        frame->best_effort_timestamp = frame->pts;
        frame->duration = 16667;
    }

    return result;
}

AVPacket *gamehub_test_av_packet_alloc(void)
{
    mock.packet_alloc_calls++;

    if (mock.fail_packet_alloc_at &&
        mock.packet_alloc_calls == mock.fail_packet_alloc_at)
        return NULL;

    return av_packet_alloc();
}

AVFrame *gamehub_test_av_frame_alloc(void)
{
    mock.frame_alloc_calls++;

    if (mock.fail_frame_alloc_at &&
        mock.frame_alloc_calls == mock.fail_frame_alloc_at)
        return NULL;

    return av_frame_alloc();
}

typedef struct
{
    ChiakiFfmpegDecoder decoder;
    ChiakiLog log;
    unsigned notifications;
} DecoderFixture;

static void frame_available(
    ChiakiFfmpegDecoder *decoder,
    void *user)
{
    DecoderFixture *fixture = user;

    if (decoder == &fixture->decoder)
        fixture->notifications++;
}

static bool fixture_init(DecoderFixture *fixture)
{
    memset(fixture, 0, sizeof(*fixture));

    chiaki_log_init(
        &fixture->log, 0, chiaki_log_cb_print, NULL);

    return chiaki_ffmpeg_decoder_init(
        &fixture->decoder,
        &fixture->log,
        CHIAKI_CODEC_H264,
        60,
        NULL,
        NULL,
        frame_available,
        fixture) == CHIAKI_ERR_SUCCESS;
}

static void fixture_fini(DecoderFixture *fixture)
{
    chiaki_ffmpeg_decoder_fini(&fixture->decoder);
}

static bool send_sample(
    DecoderFixture *fixture,
    int32_t frames_lost)
{
    // The test transport does not decode this sample.
    uint8_t sample[32 + AV_INPUT_BUFFER_PADDING_SIZE] = {0};

    return chiaki_ffmpeg_decoder_video_sample_cb(
        sample,
        32,
        frames_lost,
        false,
        &fixture->decoder);
}

static bool stats_are_zero(GameHubFfmpegDecoderStats stats)
{
    return stats.buffer_frames_dropped == 0 &&
           stats.latest_frame_dropped == 0 &&
           stats.upstream_reported_lost_frames == 0 &&
           stats.upstream_negative_loss_reports == 0 &&
           stats.send_errors == 0 &&
           stats.receive_errors == 0 &&
           stats.send_eof == 0 &&
           stats.receive_eof == 0 &&
           stats.packet_allocation_failures == 0 &&
           stats.frame_allocation_failures == 0 &&
           stats.buffer_drain_eagain == 0;
}

static bool stats_match_drops(
    DecoderFixture *fixture,
    uint64_t buffer,
    uint64_t latest)
{
    GameHubFfmpegDecoderStats stats =
        chiaki_ffmpeg_decoder_get_stats(
            &fixture->decoder);

    if (stats.buffer_frames_dropped != buffer ||
        stats.latest_frame_dropped != latest)
        return false;

    stats.buffer_frames_dropped = 0;
    stats.latest_frame_dropped = 0;

    return stats_are_zero(stats);
}

static bool stats_match_codec_results(
    DecoderFixture *fixture,
    uint64_t send_errors,
    uint64_t receive_errors,
    uint64_t send_eof,
    uint64_t receive_eof,
    uint64_t buffer_drain_eagain)
{
    GameHubFfmpegDecoderStats stats =
        chiaki_ffmpeg_decoder_get_stats(
            &fixture->decoder);

    if (stats.send_errors != send_errors ||
        stats.receive_errors != receive_errors ||
        stats.send_eof != send_eof ||
        stats.receive_eof != receive_eof ||
        stats.buffer_drain_eagain != buffer_drain_eagain)
        return false;

    stats.send_errors = 0;
    stats.receive_errors = 0;
    stats.send_eof = 0;
    stats.receive_eof = 0;
    stats.buffer_drain_eagain = 0;

    return stats_are_zero(stats);
}

static bool stats_match_allocation_failures(
    DecoderFixture *fixture,
    uint64_t packets,
    uint64_t frames)
{
    GameHubFfmpegDecoderStats stats =
        chiaki_ffmpeg_decoder_get_stats(
            &fixture->decoder);

    if (stats.packet_allocation_failures != packets ||
        stats.frame_allocation_failures != frames)
        return false;

    stats.packet_allocation_failures = 0;
    stats.frame_allocation_failures = 0;

    return stats_are_zero(stats);
}

static bool stats_match_upstream_losses(
    DecoderFixture *fixture,
    uint64_t reported,
    uint64_t negative,
    uint64_t buffer,
    uint64_t latest,
    uint64_t send_errors,
    uint64_t packet_failures)
{
    GameHubFfmpegDecoderStats stats =
        chiaki_ffmpeg_decoder_get_stats(
            &fixture->decoder);

    if (stats.upstream_reported_lost_frames != reported ||
        stats.upstream_negative_loss_reports != negative ||
        stats.buffer_frames_dropped != buffer ||
        stats.latest_frame_dropped != latest ||
        stats.send_errors != send_errors ||
        stats.packet_allocation_failures != packet_failures)
        return false;

    stats.upstream_reported_lost_frames = 0;
    stats.upstream_negative_loss_reports = 0;
    stats.buffer_frames_dropped = 0;
    stats.latest_frame_dropped = 0;
    stats.send_errors = 0;
    stats.packet_allocation_failures = 0;

    return stats_are_zero(stats);
}

static bool stats_equal(
    GameHubFfmpegDecoderStats a,
    GameHubFfmpegDecoderStats b)
{
    return a.buffer_frames_dropped == b.buffer_frames_dropped &&
           a.latest_frame_dropped == b.latest_frame_dropped &&
           a.upstream_reported_lost_frames ==
               b.upstream_reported_lost_frames &&
           a.upstream_negative_loss_reports ==
               b.upstream_negative_loss_reports &&
           a.send_errors == b.send_errors &&
           a.receive_errors == b.receive_errors &&
           a.send_eof == b.send_eof &&
           a.receive_eof == b.receive_eof &&
           a.packet_allocation_failures ==
               b.packet_allocation_failures &&
           a.frame_allocation_failures ==
               b.frame_allocation_failures &&
           a.buffer_drain_eagain == b.buffer_drain_eagain;
}

typedef enum
{
    SAT_BUFFER_DROP,
    SAT_LATEST_DROP,
    SAT_UPSTREAM_POSITIVE,
    SAT_UPSTREAM_NEGATIVE,
    SAT_SEND_ERROR,
    SAT_RECEIVE_ERROR,
    SAT_SEND_EOF,
    SAT_RECEIVE_EOF,
    SAT_PACKET_ALLOC,
    SAT_FRAME_ALLOC,
    SAT_DRAIN_EAGAIN
} SaturationEvent;

static bool exercise_saturation_event(
    DecoderFixture *fixture,
    SaturationEvent event,
    unsigned iteration)
{
    reset_mock();

    switch (event)
    {
        case SAT_BUFFER_DROP:
            mock.send_results[0] = AVERROR(EAGAIN);
            mock.send_count = 1;
            mock.receive_results[0] = 0;
            mock.receive_count = 1;

            return send_sample(fixture, 0) &&
                   mock.send_calls == 2 &&
                   mock.receive_calls == 1;

        case SAT_UPSTREAM_POSITIVE:
            return send_sample(
                fixture, iteration == 0 ? 1 : 2);

        case SAT_UPSTREAM_NEGATIVE:
            return send_sample(fixture, -1);

        case SAT_SEND_ERROR:
            mock.send_results[0] = AVERROR_INVALIDDATA;
            mock.send_count = 1;
            return !send_sample(fixture, 0);

        case SAT_SEND_EOF:
            mock.send_results[0] = AVERROR_EOF;
            mock.send_count = 1;
            return !send_sample(fixture, 0);

        case SAT_PACKET_ALLOC:
            mock.fail_packet_alloc_at = 1;
            return !send_sample(fixture, 0) &&
                   mock.send_calls == 0;

        case SAT_DRAIN_EAGAIN:
            mock.send_results[0] = AVERROR(EAGAIN);
            mock.send_count = 1;
            mock.receive_results[0] = AVERROR(EAGAIN);
            mock.receive_count = 1;

            return !send_sample(fixture, 0) &&
                   mock.receive_calls == 1;

        case SAT_LATEST_DROP:
            mock.receive_count = 2;
            mock.receive_results[0] = 0;
            mock.receive_results[1] = 0;
            break;

        case SAT_RECEIVE_ERROR:
            mock.receive_count = 1;
            mock.receive_results[0] = AVERROR_INVALIDDATA;
            break;

        case SAT_RECEIVE_EOF:
            mock.receive_count = 1;
            mock.receive_results[0] = AVERROR_EOF;
            break;

        case SAT_FRAME_ALLOC:
            mock.fail_frame_alloc_at = 1;
            break;

        default:
            return false;
    }

    int32_t lost = -1;

    ChiakiFfmpegFrame frame =
        chiaki_ffmpeg_decoder_pull_frame(
            &fixture->decoder, &lost);

    bool ok = lost == 0;

    if (event == SAT_LATEST_DROP)
    {
        ok = frame.frame != NULL &&
             frame.frame->pts == 16667 &&
             mock.receive_calls == 3 &&
             ok;
    }
    else
    {
        ok = frame.frame == NULL &&
             ok;
    }

    av_frame_free(&frame.frame);

    return ok;
}

static unsigned passed;
static unsigned total;

static void report(const char *name, bool ok)
{
    total++;

    if (ok)
        passed++;

    printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}

int main(void)
{
    // Validate the test fixture, the real decoder lifecycle,
    // a successful packet send and a normal empty pull.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            ok = stats_are_zero(
                     chiaki_ffmpeg_decoder_get_stats(
                         &fixture.decoder)) &&
                 fixture.notifications == 0;

            ok = send_sample(&fixture, 0) && ok;

            ok = fixture.notifications == 1 &&
                 mock.send_calls == 1 &&
                 mock.receive_calls == 0 &&
                 mock.packet_alloc_calls == 1 &&
                 stats_are_zero(
                     chiaki_ffmpeg_decoder_get_stats(
                         &fixture.decoder)) &&
                 ok;

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 0 &&
                 !frame.recovered &&
                 mock.receive_calls == 1 &&
                 mock.frame_alloc_calls == 1 &&
                 stats_are_zero(
                     chiaki_ffmpeg_decoder_get_stats(
                         &fixture.decoder)) &&
                 ok;

            av_frame_free(&frame.frame);

            // Repeated snapshots must not modify statistics.
            ok = stats_are_zero(
                     chiaki_ffmpeg_decoder_get_stats(
                         &fixture.decoder)) &&
                 ok;

            fixture_fini(&fixture);
        }

        report("decoder telemetry baseline and normal EAGAIN", ok);
    }

    // Two decoded frames are discarded to free codec buffer
    // space before the packet can finally be accepted.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            mock.send_results[0] = AVERROR(EAGAIN);
            mock.send_results[1] = AVERROR(EAGAIN);
            mock.send_results[2] = 0;
            mock.send_count = 3;

            mock.receive_results[0] = 0;
            mock.receive_results[1] = 0;
            mock.receive_count = 2;

            ok = send_sample(&fixture, 0) && ok;

            ok = stats_match_drops(&fixture, 2, 0) &&
                 mock.send_calls == 3 &&
                 mock.receive_calls == 2 &&
                 mock.packet_alloc_calls == 1 &&
                 mock.frame_alloc_calls == 2 &&
                 fixture.notifications == 1 &&
                 ok;

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            // The historical counter still includes buffer drops.
            ok = frame.frame == NULL &&
                 lost == 2 &&
                 stats_match_drops(&fixture, 2, 0) &&
                 mock.receive_calls == 3 &&
                 mock.frame_alloc_calls == 3 &&
                 ok;

            av_frame_free(&frame.frame);

            // Pulling again resets only the historical counter.
            frame = chiaki_ffmpeg_decoder_pull_frame(
                &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 0 &&
                 stats_match_drops(&fixture, 2, 0) &&
                 ok;

            av_frame_free(&frame.frame);

            fixture_fini(&fixture);
        }

        report("decoder buffer frame drops", ok);
    }

    // Verify that selecting the most recent decoded frame
    // counts only successfully superseded frames.
    {
        const size_t frame_counts[] = {1, 3};

        for (size_t i = 0;
             i < sizeof(frame_counts) / sizeof(frame_counts[0]);
             i++)
        {
            DecoderFixture fixture;

            reset_mock();

            bool initialized = fixture_init(&fixture);
            bool ok = initialized;

            const size_t count = frame_counts[i];

            if (initialized)
            {
                mock.receive_count = count;

                for (size_t j = 0; j < count; j++)
                    mock.receive_results[j] = 0;

                ok = send_sample(&fixture, 0) && ok;

                int32_t lost = -1;

                ChiakiFfmpegFrame frame =
                    chiaki_ffmpeg_decoder_pull_frame(
                        &fixture.decoder, &lost);

                // The actual latest frame must be returned.
                ok = frame.frame != NULL &&
                     frame.frame->pts ==
                         (int64_t)(count - 1) * 16667 &&
                     frame.frame->duration == 16667 &&
                     !frame.recovered &&
                     lost == 0 &&
                     stats_match_drops(
                         &fixture, 0, count - 1) &&
                     mock.send_calls == 1 &&
                     mock.receive_calls == count + 1 &&
                     mock.frame_alloc_calls == 2 &&
                     fixture.notifications == 1 &&
                     ok;

                av_frame_free(&frame.frame);

                // An empty pull must not count another drop.
                frame = chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

                ok = frame.frame == NULL &&
                     lost == 0 &&
                     stats_match_drops(
                         &fixture, 0, count - 1) &&
                     mock.receive_calls == count + 2 &&
                     mock.frame_alloc_calls == 3 &&
                     ok;

                av_frame_free(&frame.frame);

                fixture_fini(&fixture);
            }

            report(
                count == 1
                    ? "single decoded frame without drops"
                    : "latest decoded frame selection",
                ok);
        }
    }

    // Classify terminal packet send outcomes.
    {
        const struct
        {
            const char *name;
            int result;
            uint64_t errors;
            uint64_t eof;
        } cases[] = {
            {
                "decoder packet send error",
                AVERROR_INVALIDDATA, 1, 0
            },
            {
                "decoder packet send EOF",
                AVERROR_EOF, 0, 1
            }
        };

        for (size_t i = 0;
             i < sizeof(cases) / sizeof(cases[0]);
             i++)
        {
            DecoderFixture fixture;

            reset_mock();

            bool initialized = fixture_init(&fixture);
            bool ok = initialized;

            if (initialized)
            {
                mock.send_results[0] = cases[i].result;
                mock.send_count = 1;

                ok = !send_sample(&fixture, 0) && ok;

                ok = stats_match_codec_results(
                         &fixture,
                         cases[i].errors, 0,
                         cases[i].eof, 0, 0) &&
                     mock.send_calls == 1 &&
                     mock.receive_calls == 0 &&
                     mock.packet_alloc_calls == 1 &&
                     fixture.notifications == 0 &&
                     ok;

                // Verify that the failed send released
                // the mutex and preserved telemetry.
                ok = send_sample(&fixture, 0) && ok;

                ok = stats_match_codec_results(
                         &fixture,
                         cases[i].errors, 0,
                         cases[i].eof, 0, 0) &&
                     mock.send_calls == 2 &&
                     fixture.notifications == 1 &&
                     ok;

                fixture_fini(&fixture);
            }

            report(cases[i].name, ok);
        }
    }

    // Classify failures while draining a full codec buffer.
    {
        const struct
        {
            const char *name;
            int result;
            uint64_t errors;
            uint64_t eof;
            uint64_t eagain;
        } cases[] = {
            {
                "decoder buffer drain EAGAIN",
                AVERROR(EAGAIN), 0, 0, 1
            },
            {
                "decoder buffer drain error",
                AVERROR_INVALIDDATA, 1, 0, 0
            },
            {
                "decoder buffer drain EOF",
                AVERROR_EOF, 0, 1, 0
            }
        };

        for (size_t i = 0;
             i < sizeof(cases) / sizeof(cases[0]);
             i++)
        {
            DecoderFixture fixture;

            reset_mock();

            bool initialized = fixture_init(&fixture);
            bool ok = initialized;

            if (initialized)
            {
                mock.send_results[0] = AVERROR(EAGAIN);
                mock.send_count = 1;

                mock.receive_results[0] = cases[i].result;
                mock.receive_count = 1;

                ok = !send_sample(&fixture, 0) && ok;

                ok = stats_match_codec_results(
                         &fixture,
                         0, cases[i].errors,
                         0, cases[i].eof,
                         cases[i].eagain) &&
                     mock.send_calls == 1 &&
                     mock.receive_calls == 1 &&
                     mock.packet_alloc_calls == 1 &&
                     mock.frame_alloc_calls == 1 &&
                     fixture.notifications == 0 &&
                     ok;

                int32_t lost = -1;

                ChiakiFfmpegFrame frame =
                    chiaki_ffmpeg_decoder_pull_frame(
                        &fixture.decoder, &lost);

                // A failed drain did not discard
                // any successfully decoded frame.
                ok = frame.frame == NULL &&
                     lost == 0 &&
                     stats_match_codec_results(
                         &fixture,
                         0, cases[i].errors,
                         0, cases[i].eof,
                         cases[i].eagain) &&
                     mock.receive_calls == 2 &&
                     ok;

                av_frame_free(&frame.frame);

                // The decoder mutex remains usable.
                ok = send_sample(&fixture, 0) && ok;

                ok = fixture.notifications == 1 &&
                     mock.send_calls == 2 &&
                     stats_match_codec_results(
                         &fixture,
                         0, cases[i].errors,
                         0, cases[i].eof,
                         cases[i].eagain) &&
                     ok;

                fixture_fini(&fixture);
            }

            report(cases[i].name, ok);
        }
    }

    // Verify receive errors and EOF both before and after
    // successfully retrieving a decoded frame.
    {
        const struct
        {
            const char *name;
            int result;
            bool available_frame;
            uint64_t errors;
            uint64_t eof;
        } cases[] = {
            {
                "decoder receive error without frame",
                AVERROR_INVALIDDATA, false, 1, 0
            },
            {
                "decoder receive EOF without frame",
                AVERROR_EOF, false, 0, 1
            },
            {
                "decoder receive error preserves last frame",
                AVERROR_INVALIDDATA, true, 1, 0
            },
            {
                "decoder receive EOF preserves last frame",
                AVERROR_EOF, true, 0, 1
            }
        };

        for (size_t i = 0;
             i < sizeof(cases) / sizeof(cases[0]);
             i++)
        {
            DecoderFixture fixture;

            reset_mock();

            bool initialized = fixture_init(&fixture);
            bool ok = initialized;

            if (initialized)
            {
                size_t successful =
                    cases[i].available_frame ? 1 : 0;

                mock.receive_count = successful + 1;

                if (successful)
                    mock.receive_results[0] = 0;

                mock.receive_results[successful] =
                    cases[i].result;

                ok = send_sample(&fixture, 0) && ok;

                int32_t lost = -1;

                ChiakiFfmpegFrame frame =
                    chiaki_ffmpeg_decoder_pull_frame(
                        &fixture.decoder, &lost);

                bool frame_ok;

                if (successful)
                {
                    frame_ok =
                        frame.frame != NULL &&
                        frame.frame->pts == 0 &&
                        frame.frame->duration == 16667;
                }
                else
                {
                    frame_ok = frame.frame == NULL;
                }

                ok = frame_ok &&
                     !frame.recovered &&
                     lost == 0 &&
                     stats_match_codec_results(
                         &fixture,
                         0, cases[i].errors,
                         0, cases[i].eof, 0) &&
                     mock.receive_calls == successful + 1 &&
                     mock.frame_alloc_calls == successful + 1 &&
                     fixture.notifications == 1 &&
                     ok;

                av_frame_free(&frame.frame);

                // A subsequent normal EAGAIN must
                // not increment any error counter.
                frame = chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

                ok = frame.frame == NULL &&
                     lost == 0 &&
                     mock.receive_calls == successful + 2 &&
                     stats_match_codec_results(
                         &fixture,
                         0, cases[i].errors,
                         0, cases[i].eof, 0) &&
                     ok;

                av_frame_free(&frame.frame);

                fixture_fini(&fixture);
            }

            report(cases[i].name, ok);
        }
    }

    // Packet allocation failure must return safely
    // without calling the codec or notifying the consumer.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            mock.fail_packet_alloc_at = 1;

            ok = !send_sample(&fixture, 0) && ok;

            ok = stats_match_allocation_failures(
                     &fixture, 1, 0) &&
                 mock.packet_alloc_calls == 1 &&
                 mock.frame_alloc_calls == 0 &&
                 mock.send_calls == 0 &&
                 mock.receive_calls == 0 &&
                 fixture.notifications == 0 &&
                 ok;

            // Allocation succeeds on the next attempt.
            // Verify that the decoder mutex was released.
            ok = send_sample(&fixture, 0) && ok;

            ok = stats_match_allocation_failures(
                     &fixture, 1, 0) &&
                 mock.packet_alloc_calls == 2 &&
                 mock.send_calls == 1 &&
                 fixture.notifications == 1 &&
                 ok;

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 0 &&
                 stats_match_allocation_failures(
                     &fixture, 1, 0) &&
                 ok;

            av_frame_free(&frame.frame);

            fixture_fini(&fixture);
        }

        report("decoder packet allocation failure", ok);
    }

    // Frame allocation failure while draining a full buffer
    // must not be counted as a discarded decoded frame.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            mock.send_results[0] = AVERROR(EAGAIN);
            mock.send_count = 1;

            mock.fail_frame_alloc_at = 1;

            ok = !send_sample(&fixture, 0) && ok;

            ok = stats_match_allocation_failures(
                     &fixture, 0, 1) &&
                 mock.packet_alloc_calls == 1 &&
                 mock.frame_alloc_calls == 1 &&
                 mock.send_calls == 1 &&
                 mock.receive_calls == 0 &&
                 fixture.notifications == 0 &&
                 ok;

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 0 &&
                 mock.receive_calls == 1 &&
                 mock.frame_alloc_calls == 2 &&
                 stats_match_allocation_failures(
                     &fixture, 0, 1) &&
                 ok;

            av_frame_free(&frame.frame);

            // The decoder remains usable.
            ok = send_sample(&fixture, 0) && ok;

            ok = mock.send_calls == 2 &&
                 fixture.notifications == 1 &&
                 stats_match_allocation_failures(
                     &fixture, 0, 1) &&
                 ok;

            fixture_fini(&fixture);
        }

        report("decoder buffer drain allocation failure", ok);
    }

    // Allocation may fail before receiving any frame,
    // or after one valid frame has already been received.
    {
        const size_t allocation_attempts[] = {1, 2};

        for (size_t i = 0;
             i < sizeof(allocation_attempts) /
                 sizeof(allocation_attempts[0]);
             i++)
        {
            DecoderFixture fixture;

            reset_mock();

            bool initialized = fixture_init(&fixture);
            bool ok = initialized;

            const size_t failure_at =
                allocation_attempts[i];

            if (initialized)
            {
                mock.fail_frame_alloc_at = failure_at;

                // Only the second scenario receives a frame
                // before the next allocation fails.
                mock.receive_count = failure_at - 1;

                if (mock.receive_count)
                    mock.receive_results[0] = 0;

                ok = send_sample(&fixture, 0) && ok;

                int32_t lost = -1;

                ChiakiFfmpegFrame frame =
                    chiaki_ffmpeg_decoder_pull_frame(
                        &fixture.decoder, &lost);

                bool frame_ok;

                if (failure_at == 1)
                {
                    frame_ok = frame.frame == NULL;
                }
                else
                {
                    frame_ok =
                        frame.frame != NULL &&
                        frame.frame->pts == 0 &&
                        frame.frame->duration == 16667;
                }

                ok = frame_ok &&
                     lost == 0 &&
                     !frame.recovered &&
                     mock.frame_alloc_calls == failure_at &&
                     mock.receive_calls == failure_at - 1 &&
                     stats_match_allocation_failures(
                         &fixture, 0, 1) &&
                     ok;

                av_frame_free(&frame.frame);

                // The next pull can allocate normally.
                mock.receive_results[failure_at - 1] = 0;
                mock.receive_count = failure_at;

                frame = chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

                ok = frame.frame != NULL &&
                     frame.frame->pts ==
                         (int64_t)(failure_at - 1) * 16667 &&
                     lost == 0 &&
                     !frame.recovered &&
                     mock.receive_calls == failure_at + 1 &&
                     mock.frame_alloc_calls == failure_at + 2 &&
                     stats_match_allocation_failures(
                         &fixture, 0, 1) &&
                     ok;

                av_frame_free(&frame.frame);

                fixture_fini(&fixture);
            }

            report(
                failure_at == 1
                    ? "decoder pull initial allocation failure"
                    : "decoder pull allocation failure preserves frame",
                ok);
        }
    }

    // Positive reports accumulate; negative reports are
    // counted separately without reducing the cumulative total.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            const struct
            {
                int32_t reported;
                uint64_t expected_total;
                uint64_t expected_negative;
            } cases[] = {
                {3, 3, 0},
                {0, 3, 0},
                {-2, 3, 1},
                {5, 8, 1},
                {-1, 8, 2},
                {0, 8, 2}
            };

            for (size_t i = 0;
                 i < sizeof(cases) / sizeof(cases[0]);
                 i++)
            {
                ok = send_sample(
                         &fixture, cases[i].reported) &&
                     ok;

                ok = stats_match_upstream_losses(
                         &fixture,
                         cases[i].expected_total,
                         cases[i].expected_negative,
                         0, 0, 0, 0) &&
                     fixture.notifications == i + 1 &&
                     mock.send_calls == i + 1 &&
                     ok;
            }

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            // The legacy signed counter is unchanged:
            // 3 - 2 + 5 - 1 = 5.
            ok = frame.frame == NULL &&
                 lost == 5 &&
                 stats_match_upstream_losses(
                     &fixture, 8, 2, 0, 0, 0, 0) &&
                 ok;

            av_frame_free(&frame.frame);

            // A second pull resets only the legacy counter.
            frame = chiaki_ffmpeg_decoder_pull_frame(
                &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 0 &&
                 stats_match_upstream_losses(
                     &fixture, 8, 2, 0, 0, 0, 0) &&
                 ok;

            av_frame_free(&frame.frame);

            fixture_fini(&fixture);
        }

        report("decoder upstream loss report classification", ok);
    }

    // Upstream losses, buffer drops and latest-frame drops
    // must remain independently measurable.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            mock.send_results[0] = AVERROR(EAGAIN);
            mock.send_results[1] = 0;
            mock.send_count = 2;

            // One decoded frame is discarded to free
            // the codec buffer.
            mock.receive_results[0] = 0;
            mock.receive_count = 1;

            ok = send_sample(&fixture, 5) && ok;

            ok = stats_match_upstream_losses(
                     &fixture, 5, 0, 1, 0, 0, 0) &&
                 mock.send_calls == 2 &&
                 mock.receive_calls == 1 &&
                 fixture.notifications == 1 &&
                 ok;

            // Three further decoded frames are available.
            // Only the most recent must be returned.
            mock.receive_results[1] = 0;
            mock.receive_results[2] = 0;
            mock.receive_results[3] = 0;
            mock.receive_count = 4;

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            ok = frame.frame != NULL &&
                 frame.frame->pts == 3 * 16667 &&
                 lost == 6 &&
                 !frame.recovered &&
                 stats_match_upstream_losses(
                     &fixture, 5, 0, 1, 2, 0, 0) &&
                 mock.receive_calls == 5 &&
                 ok;

            av_frame_free(&frame.frame);

            frame = chiaki_ffmpeg_decoder_pull_frame(
                &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 0 &&
                 stats_match_upstream_losses(
                     &fixture, 5, 0, 1, 2, 0, 0) &&
                 ok;

            av_frame_free(&frame.frame);

            fixture_fini(&fixture);
        }

        report("decoder independent loss categories", ok);
    }

    // Upstream reports describe events that already occurred,
    // regardless of the outcome of the current packet.
    {
        DecoderFixture fixture;

        reset_mock();

        bool initialized = fixture_init(&fixture);
        bool ok = initialized;

        if (initialized)
        {
            mock.send_results[0] = AVERROR_INVALIDDATA;
            mock.send_count = 1;

            // The packet reaches FFmpeg but is rejected.
            ok = !send_sample(&fixture, 4) && ok;

            ok = stats_match_upstream_losses(
                     &fixture, 4, 0, 0, 0, 1, 0) &&
                 fixture.notifications == 0 &&
                 mock.send_calls == 1 &&
                 ok;

            // The next packet cannot even be allocated.
            mock.fail_packet_alloc_at = 2;

            ok = !send_sample(&fixture, 3) && ok;

            ok = stats_match_upstream_losses(
                     &fixture, 7, 0, 0, 0, 1, 1) &&
                 mock.send_calls == 1 &&
                 mock.packet_alloc_calls == 2 &&
                 fixture.notifications == 0 &&
                 ok;

            // The following packet succeeds, but carries
            // an invalid negative upstream loss report.
            ok = send_sample(&fixture, -2) && ok;

            ok = stats_match_upstream_losses(
                     &fixture, 7, 1, 0, 0, 1, 1) &&
                 mock.send_calls == 2 &&
                 mock.packet_alloc_calls == 3 &&
                 fixture.notifications == 1 &&
                 ok;

            int32_t lost = -1;

            ChiakiFfmpegFrame frame =
                chiaki_ffmpeg_decoder_pull_frame(
                    &fixture.decoder, &lost);

            ok = frame.frame == NULL &&
                 lost == 5 &&
                 stats_match_upstream_losses(
                     &fixture, 7, 1, 0, 0, 1, 1) &&
                 ok;

            av_frame_free(&frame.frame);

            fixture_fini(&fixture);
        }

        report("decoder upstream reports survive packet failures", ok);
    }

    // Verify that decoder telemetry belongs to each instance
    // and is reset by the real decoder initialization.
    {
        DecoderFixture first;
        DecoderFixture second;

        reset_mock();

        bool first_initialized = fixture_init(&first);
        bool second_initialized = fixture_init(&second);

        bool ok = first_initialized && second_initialized;

        if (ok)
        {
            reset_mock();

            mock.send_results[0] = AVERROR(EAGAIN);
            mock.send_count = 1;
            mock.receive_results[0] = 0;
            mock.receive_count = 1;

            ok = send_sample(&first, 4) && ok;

            ok = stats_match_upstream_losses(
                     &first, 4, 0, 1, 0, 0, 0) &&
                 stats_are_zero(
                     chiaki_ffmpeg_decoder_get_stats(
                         &second.decoder)) &&
                 ok;

            reset_mock();

            mock.send_results[0] = AVERROR_INVALIDDATA;
            mock.send_count = 1;

            ok = !send_sample(&second, -2) && ok;

            ok = stats_match_upstream_losses(
                     &first, 4, 0, 1, 0, 0, 0) &&
                 stats_match_upstream_losses(
                     &second, 0, 1, 0, 0, 1, 0) &&
                 first.notifications == 1 &&
                 second.notifications == 0 &&
                 ok;

            // Reinitialize the same decoder storage.
            // Do not clear the structure with memset:
            // production initialization must reset telemetry.
            fixture_fini(&first);
            reset_mock();

            first.notifications = 0;

            first_initialized =
                chiaki_ffmpeg_decoder_init(
                    &first.decoder,
                    &first.log,
                    CHIAKI_CODEC_H264,
                    60,
                    NULL,
                    NULL,
                    frame_available,
                    &first) == CHIAKI_ERR_SUCCESS;

            ok = first_initialized && ok;

            if (first_initialized)
            {
                ok = stats_are_zero(
                         chiaki_ffmpeg_decoder_get_stats(
                             &first.decoder)) &&
                     stats_match_upstream_losses(
                         &second, 0, 1, 0, 0, 1, 0) &&
                     first.notifications == 0 &&
                     ok;

                ok = send_sample(&first, 1) && ok;

                ok = stats_match_upstream_losses(
                         &first, 1, 0, 0, 0, 0, 0) &&
                     stats_match_upstream_losses(
                         &second, 0, 1, 0, 0, 1, 0) &&
                     first.notifications == 1 &&
                     ok;
            }
        }

        if (first_initialized)
            fixture_fini(&first);

        if (second_initialized)
            fixture_fini(&second);

        report("decoder telemetry isolation and reinitialization", ok);
    }

    // Exercise every cumulative counter at its numeric limit.
    // All non-target counters must remain unchanged.
    {
#define SATURATION_CASE(field, event) \
        { \
            "decoder saturation: " #field, \
            event, \
            { .field = UINT64_MAX - 1 }, \
            { .field = UINT64_MAX } \
        }

        const struct
        {
            const char *name;
            SaturationEvent event;
            GameHubFfmpegDecoderStats initial;
            GameHubFfmpegDecoderStats expected;
        } cases[] = {
            SATURATION_CASE(
                buffer_frames_dropped, SAT_BUFFER_DROP),
            SATURATION_CASE(
                latest_frame_dropped, SAT_LATEST_DROP),
            SATURATION_CASE(
                upstream_reported_lost_frames, SAT_UPSTREAM_POSITIVE),
            SATURATION_CASE(
                upstream_negative_loss_reports, SAT_UPSTREAM_NEGATIVE),
            SATURATION_CASE(
                send_errors, SAT_SEND_ERROR),
            SATURATION_CASE(
                receive_errors, SAT_RECEIVE_ERROR),
            SATURATION_CASE(
                send_eof, SAT_SEND_EOF),
            SATURATION_CASE(
                receive_eof, SAT_RECEIVE_EOF),
            SATURATION_CASE(
                packet_allocation_failures, SAT_PACKET_ALLOC),
            SATURATION_CASE(
                frame_allocation_failures, SAT_FRAME_ALLOC),
            SATURATION_CASE(
                buffer_drain_eagain, SAT_DRAIN_EAGAIN)
        };

#undef SATURATION_CASE

        for (size_t i = 0;
             i < sizeof(cases) / sizeof(cases[0]);
             i++)
        {
            DecoderFixture fixture;

            reset_mock();

            bool initialized = fixture_init(&fixture);
            bool ok = initialized;

            if (initialized)
            {
                // Test-only seeding. No concurrent access.
                fixture.decoder.telemetry = cases[i].initial;

                ok = stats_equal(
                         chiaki_ffmpeg_decoder_get_stats(
                             &fixture.decoder),
                         cases[i].initial) &&
                     ok;

                for (unsigned iteration = 0;
                     iteration < 2;
                     iteration++)
                {
                    ok = exercise_saturation_event(
                             &fixture,
                             cases[i].event,
                             iteration) &&
                         ok;

                    ok = stats_equal(
                             chiaki_ffmpeg_decoder_get_stats(
                                 &fixture.decoder),
                             cases[i].expected) &&
                         ok;
                }

                fixture_fini(&fixture);
            }

            report(cases[i].name, ok);
        }
    }

    printf("%u/%u decoder telemetry scenarios passed\n",
           passed, total);

    return passed == total ? 0 : 1;
}
