#include <chiaki/ffmpegdecoder.h>
#include <libavutil/hwcontext.h>
#include <libavutil/buffer.h>
#include <stdio.h>
#include <string.h>

// Release builds define NDEBUG, so do not use assert().
#define CHECK(expr) do { if(!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; \
} } while(0)

static int check_software(ChiakiFfmpegDecoder *decoder, ChiakiCodec codec)
{
    CHECK(decoder->codec_context != NULL);
    CHECK(decoder->hw_device_ctx == NULL);
    CHECK(decoder->codec_context->hw_device_ctx == NULL);
    CHECK(decoder->hw_pix_fmt == AV_PIX_FMT_NONE);
    CHECK(decoder->av_codec->id == (codec == CHIAKI_CODEC_H264 ? AV_CODEC_ID_H264 : AV_CODEC_ID_HEVC));
    CHECK(decoder->hdr_enabled == (codec == CHIAKI_CODEC_H265_HDR));
    CHECK(chiaki_ffmpeg_decoder_get_pixel_format(decoder) ==
        (codec == CHIAKI_CODEC_H265_HDR ? AV_PIX_FMT_YUV420P10LE : AV_PIX_FMT_YUV420P));
    CHECK(decoder->synthetic_framerate.num == 60);
    return 0;
}

static int test_codec(ChiakiLog *log, ChiakiCodec codec)
{
    ChiakiFfmpegDecoder decoder = {0};
    CHECK(!chiaki_ffmpeg_decoder_supports_hw_device(codec, NULL));
    CHECK(!chiaki_ffmpeg_decoder_supports_hw_device(codec, ""));
    CHECK(!chiaki_ffmpeg_decoder_supports_hw_device(codec, "gamehub-invalid-decoder"));

    // Deliberately incompatible buffer. It is rejected by our validation
    // before being passed to any FFmpeg hardware initialization function.
    AVBufferRef *wrong = av_buffer_allocz(sizeof(AVHWDeviceContext));
    CHECK(wrong != NULL);
    ((AVHWDeviceContext *)wrong->data)->type = AV_HWDEVICE_TYPE_NONE;
    CHECK(av_buffer_get_ref_count(wrong) == 1);

    const char *supported = NULL;
    enum AVHWDeviceType type = AV_HWDEVICE_TYPE_NONE;
    while((type = av_hwdevice_iterate_types(type)) != AV_HWDEVICE_TYPE_NONE)
    {
        const char *name = av_hwdevice_get_type_name(type);
        if(chiaki_ffmpeg_decoder_supports_hw_device(codec, name))
        {
            supported = name;
            break;
        }
    }

    for(int repeat = 0; repeat < 8; repeat++)
    {
        CHECK(chiaki_ffmpeg_decoder_init(&decoder, log, codec, 60,
            "gamehub-invalid-decoder", wrong, NULL, NULL) != CHIAKI_ERR_SUCCESS);
        CHECK(decoder.codec_context == NULL && decoder.hw_device_ctx == NULL);
        CHECK(av_buffer_get_ref_count(wrong) == 1);
        CHECK(chiaki_ffmpeg_decoder_init(&decoder, log, codec, 60,
            NULL, wrong, NULL, NULL) != CHIAKI_ERR_SUCCESS);
        CHECK(decoder.codec_context == NULL && decoder.hw_device_ctx == NULL);
        CHECK(av_buffer_get_ref_count(wrong) == 1);

        if(supported)
        {
            CHECK(chiaki_ffmpeg_decoder_init(&decoder, log, codec, 60,
                supported, wrong, NULL, NULL) != CHIAKI_ERR_SUCCESS);
            CHECK(decoder.codec_context == NULL && decoder.hw_device_ctx == NULL);
            CHECK(av_buffer_get_ref_count(wrong) == 1);
        }

        const ChiakiFfmpegDecoderCandidate candidates[] = {
            {"gamehub-invalid-decoder", NULL},
            {supported, wrong},
            {"", NULL},
            {"none", NULL},
            {"auto", NULL}
        };
        ChiakiLogSniffer trace;
        chiaki_log_sniffer_init(&trace, CHIAKI_LOG_ALL, log);
        CHECK(chiaki_ffmpeg_decoder_init_candidates(&decoder,
            chiaki_log_sniffer_get_log(&trace), codec, 60,
            candidates, sizeof(candidates) / sizeof(candidates[0]), NULL, NULL) == CHIAKI_ERR_SUCCESS);
        const char *messages = chiaki_log_sniffer_get_buffer(&trace);
        CHECK(messages != NULL);
        const char *skipped = strstr(messages, "Skipping incompatible hardware decoder gamehub-invalid-decoder");
        const char *selected = strstr(messages, "Selected video decoder: software");
        CHECK(skipped && selected && skipped < selected);
        if(supported)
        {
            const char *failed = strstr(messages, "Hardware context type does not match decoder");
            const char *retry = strstr(messages, "Video decoder initialization failed:");
            CHECK(failed && retry && skipped < failed && failed < retry && retry < selected);
        }
        decoder.log = log;
        chiaki_log_sniffer_fini(&trace);
        CHECK(check_software(&decoder, codec) == 0);
        CHECK(av_buffer_get_ref_count(wrong) == 1);
        chiaki_ffmpeg_decoder_fini(&decoder);
        CHECK(decoder.codec_context == NULL && decoder.hw_device_ctx == NULL);
    }

    // Explicit software: no hardware candidates and no GPU required.
    CHECK(chiaki_ffmpeg_decoder_init_candidates(&decoder, log, codec, 60,
        NULL, 0, NULL, NULL) == CHIAKI_ERR_SUCCESS);
    CHECK(check_software(&decoder, codec) == 0);
    chiaki_ffmpeg_decoder_fini(&decoder);
    av_buffer_unref(&wrong);
    printf("PASS %s: repeated cleanup, ordered fallback, explicit software; supported hardware config: %s\n",
        chiaki_codec_name(codec), supported ? supported : "none (hardware failure path not exercised)");
    return 0;
}

int main(void)
{
    ChiakiLog log;
    chiaki_log_init(&log, 0, NULL, NULL);
    CHECK(test_codec(&log, CHIAKI_CODEC_H264) == 0);
    CHECK(test_codec(&log, CHIAKI_CODEC_H265) == 0);
    CHECK(test_codec(&log, CHIAKI_CODEC_H265_HDR) == 0);
    puts("PASS all decoder fallback tests");
    return 0;
}
