// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_OWNED_FRAME_H
#define GAMEHUB_OWNED_FRAME_H

#include <chiaki/ffmpegdecoder.h>

#include "gamehub_decoder_telemetry.h"

namespace GameHub
{

// Owns a decoded frame until presentation or cancellation.
class OwnedFrame
{
public:
    OwnedFrame(
        ChiakiFfmpegFrame &source,
        const std::shared_ptr<DecoderTelemetry> &telemetry) noexcept
        : lifecycle(telemetry), value_(source)
    {
        source.frame = nullptr;
    }

    ~OwnedFrame()
    {
        av_frame_free(&value_.frame);
    }

    OwnedFrame(const OwnedFrame &) = delete;
    OwnedFrame &operator=(const OwnedFrame &) = delete;

    OwnedFrame(OwnedFrame &&) = delete;
    OwnedFrame &operator=(OwnedFrame &&) = delete;

    // Transfer frame ownership to the presentation consumer.
    ChiakiFfmpegFrame take() noexcept
    {
        auto result = value_;
        value_.frame = nullptr;
        return result;
    }

    FrameDispatchLifecycle lifecycle;

private:
    ChiakiFfmpegFrame value_;
};

}

#endif
