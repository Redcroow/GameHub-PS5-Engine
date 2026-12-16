#ifndef CHIAKI_FFMPEG_DECODER_H
#define CHIAKI_FFMPEG_DECODER_H

#include <chiaki/config.h>
#include <chiaki/log.h>
#include <chiaki/thread.h>

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#include <libavcodec/avcodec.h>
#include <libavutil/rational.h>

typedef struct chiaki_ffmpeg_decoder_t ChiakiFfmpegDecoder;

typedef struct chiaki_ffmpeg_frame_t ChiakiFfmpegFrame;

typedef void (*ChiakiFfmpegFrameAvailable)(ChiakiFfmpegDecoder *decover, void *user);

struct chiaki_ffmpeg_frame_t
{
	AVFrame *frame;
	double pts;
	double duration;
	bool recovered;
};

// Cumulative decoder telemetry.
// Intentional frame drops are not decoding errors.
typedef struct gamehub_ffmpeg_decoder_stats_t
{
    uint64_t buffer_frames_dropped;
    uint64_t latest_frame_dropped;

    // Losses reported by the upstream video receiver.
    // These are not independently verified network losses.
    uint64_t upstream_reported_lost_frames;
    uint64_t upstream_negative_loss_reports;

    // Codec operation outcomes.
    uint64_t send_errors;
    uint64_t receive_errors;
    uint64_t send_eof;
    uint64_t receive_eof;

    // Resource allocation failures.
    uint64_t packet_allocation_failures;
    uint64_t frame_allocation_failures;

    // Unexpected EAGAIN while draining a full buffer.
    uint64_t buffer_drain_eagain;
} GameHubFfmpegDecoderStats;

struct chiaki_ffmpeg_decoder_t
{
	ChiakiLog *log;
	ChiakiMutex mutex;
	const AVCodec *av_codec;
	AVCodecContext *codec_context;
	enum AVPixelFormat hw_pix_fmt;
	AVBufferRef *hw_device_ctx;
	bool hdr_enabled;
	ChiakiMutex cb_mutex;
	ChiakiFfmpegFrameAvailable frame_available_cb;
	void *frame_available_cb_user;
	int32_t frames_lost;
	GameHubFfmpegDecoderStats telemetry;
	bool frame_recovered;
	int32_t session_bitrate_kbps;
	int64_t synthetic_packet_pts;
	AVRational synthetic_time_base;
	AVRational synthetic_framerate;
	double synthetic_frame_duration_us;
	double synthetic_candidate_duration_us;
	uint64_t synthetic_last_sample_time_us;
	uint8_t synthetic_candidate_count;
};

CHIAKI_EXPORT bool chiaki_ffmpeg_decoder_supports_hw_device(
        ChiakiCodec codec, const char *hw_decoder_name);

CHIAKI_EXPORT ChiakiErrorCode chiaki_ffmpeg_decoder_init(ChiakiFfmpegDecoder *decoder, ChiakiLog *log,
		ChiakiCodec codec, unsigned int max_fps, const char *hw_decoder_name, AVBufferRef *hw_device_ctx,
		ChiakiFfmpegFrameAvailable frame_available_cb, void *frame_available_cb_user);
// Candidates are ordered hardware preferences. Software is attempted once, last.
// A failed attempt releases its resources before the next initialization.
typedef struct chiaki_ffmpeg_decoder_candidate_t
{
    const char *name;
    AVBufferRef *device_ctx;
} ChiakiFfmpegDecoderCandidate;

CHIAKI_EXPORT ChiakiErrorCode chiaki_ffmpeg_decoder_init_candidates(
    ChiakiFfmpegDecoder *decoder, ChiakiLog *log, ChiakiCodec codec,
    unsigned int max_fps, const ChiakiFfmpegDecoderCandidate *candidates,
    size_t candidate_count, ChiakiFfmpegFrameAvailable frame_available_cb,
    void *frame_available_cb_user);

CHIAKI_EXPORT void chiaki_ffmpeg_decoder_fini(ChiakiFfmpegDecoder *decoder);
CHIAKI_EXPORT bool chiaki_ffmpeg_decoder_video_sample_cb(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user);
CHIAKI_EXPORT GameHubFfmpegDecoderStats chiaki_ffmpeg_decoder_get_stats(ChiakiFfmpegDecoder *decoder);
// Non-blocking, non-destructive; caller owns the decoder lifetime.
CHIAKI_EXPORT bool chiaki_ffmpeg_decoder_try_get_stats(ChiakiFfmpegDecoder *decoder, GameHubFfmpegDecoderStats *out);
CHIAKI_EXPORT ChiakiFfmpegFrame chiaki_ffmpeg_decoder_pull_frame(ChiakiFfmpegDecoder *decoder, int32_t *frames_lost);
CHIAKI_EXPORT enum AVPixelFormat chiaki_ffmpeg_decoder_get_pixel_format(ChiakiFfmpegDecoder *decoder);

/**
 * Compute the wall-clock pts (seconds) and frame duration (seconds) from raw
 * AVFrame timestamp fields and codec context timing metadata.  Exposed for
 * unit testing; normally called internally by chiaki_ffmpeg_decoder_pull_frame.
 *
 * Fallback chain for time_base: pkt_timebase → ctx_timebase → {1,1000000}.
 * Fallback chain for pts:       best_effort_timestamp → pts → 0.
 * Fallback for fps:             framerate or 60.0.
 */
CHIAKI_EXPORT void chiaki_ffmpeg_frame_get_timing(
	AVFrame *frame,
	AVRational pkt_timebase,
	AVRational ctx_timebase,
	AVRational framerate,
	double *out_pts,
	double *out_duration);

#ifdef __cplusplus
}
#endif

#endif // CHIAKI_FFMPEG_DECODER_H
