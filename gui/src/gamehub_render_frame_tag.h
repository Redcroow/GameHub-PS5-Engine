// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_RENDER_FRAME_TAG_H
#define GAMEHUB_RENDER_FRAME_TAG_H

#include "gamehub_decoder_telemetry.h"

extern "C"
{
#include <libavutil/frame.h>
#include <libavutil/buffer.h>
}

#include <new>

namespace GameHub
{

enum class RenderFrameRole
{
    Unknown,
    Live,
    Replay,
    ResetSeed
};

enum class RenderFrameTagResult
{
    Attached,
    MissingFrame,
    Occupied,
    Unavailable
};

// One shared metadata buffer for live frames per session.
// Derived frames can carry independent role metadata.
// Does not own or copy any video pixels.
class RenderFrameTag
{
public:
    explicit RenderFrameTag(
        const std::shared_ptr<DecoderTelemetry> &telemetry) noexcept
        : buffer_(createBuffer(
              telemetry, RenderFrameRole::Live))
    {
    }

    ~RenderFrameTag()
    {
        av_buffer_unref(&buffer_);
    }

    RenderFrameTag(const RenderFrameTag &) = delete;
    RenderFrameTag &operator=(const RenderFrameTag &) = delete;

    RenderFrameTag(RenderFrameTag &&) = delete;
    RenderFrameTag &operator=(RenderFrameTag &&) = delete;

    bool available() const noexcept
    {
        return buffer_ != nullptr;
    }

    RenderFrameTagResult attach(AVFrame *frame) const noexcept
    {
        if (!frame)
            return RenderFrameTagResult::MissingFrame;

        // Preserve warmup markers and any foreign metadata.
        if (frame->opaque_ref)
            return RenderFrameTagResult::Occupied;

        if (!buffer_)
            return RenderFrameTagResult::Unavailable;

        AVBufferRef *reference = av_buffer_ref(buffer_);

        if (!reference)
            return RenderFrameTagResult::Unavailable;

        frame->opaque_ref = reference;

        return RenderFrameTagResult::Attached;
    }

    static RenderFrameRole roleFor(
        const AVFrame *frame) noexcept
    {
        if (!frame || !frame->opaque_ref)
            return RenderFrameRole::Unknown;

        const AVBufferRef *reference = frame->opaque_ref;

        if (reference->size != 1)
            return RenderFrameRole::Unknown;

        if (reference->data == markerData(RenderFrameRole::Live))
            return RenderFrameRole::Live;

        if (reference->data == markerData(RenderFrameRole::Replay))
            return RenderFrameRole::Replay;

        if (reference->data == markerData(RenderFrameRole::ResetSeed))
            return RenderFrameRole::ResetSeed;

        return RenderFrameRole::Unknown;
    }

    static std::shared_ptr<DecoderTelemetry> telemetryFor(
        const AVFrame *frame) noexcept
    {
        if (roleFor(frame) == RenderFrameRole::Unknown)
            return {};

        const auto *payload =
            static_cast<const std::shared_ptr<DecoderTelemetry> *>(
                av_buffer_get_opaque(frame->opaque_ref));

        return payload ? *payload : nullptr;
    }

    // Change the role of one derived frame without modifying
    // other frames sharing the original session metadata.
    static bool markDerivedRole(
        AVFrame *frame,
        RenderFrameRole role) noexcept
    {
        if (role != RenderFrameRole::Replay &&
            role != RenderFrameRole::ResetSeed)
            return false;

        auto telemetry = telemetryFor(frame);

        if (!telemetry)
            return false;

        if (roleFor(frame) == role)
            return true;

        AVBufferRef *replacement =
            createBuffer(telemetry, role);

        if (!replacement)
        {
            telemetry->render.derived_tag_failures.add();

            // Fail closed: never report a derived frame
            // as a new live frame after a tagging failure.
            av_buffer_unref(&frame->opaque_ref);

            return false;
        }

        av_buffer_unref(&frame->opaque_ref);
        frame->opaque_ref = replacement;

        return true;
    }

private:
    // Each role has a distinct stable marker identity.
    // Marker bytes are static and never freed by FFmpeg.
    static std::uint8_t *markerData(
        RenderFrameRole role) noexcept
    {
        static std::uint8_t live_marker = 0;
        static std::uint8_t replay_marker = 0;
        static std::uint8_t reset_seed_marker = 0;

        switch (role)
        {
            case RenderFrameRole::Live:
                return &live_marker;

            case RenderFrameRole::Replay:
                return &replay_marker;

            case RenderFrameRole::ResetSeed:
                return &reset_seed_marker;

            case RenderFrameRole::Unknown:
                return nullptr;
        }

        return nullptr;
    }

    static AVBufferRef *createBuffer(
        const std::shared_ptr<DecoderTelemetry> &telemetry,
        RenderFrameRole role) noexcept
    {
        auto *marker = markerData(role);

        if (!telemetry || !marker)
            return nullptr;

        auto *payload = new (std::nothrow)
            std::shared_ptr<DecoderTelemetry>(telemetry);

        if (!payload)
            return nullptr;

        AVBufferRef *buffer = av_buffer_create(
            marker,
            1,
            releasePayload,
            payload,
            AV_BUFFER_FLAG_READONLY);

        if (!buffer)
            delete payload;

        return buffer;
    }

    static void releasePayload(
        void *opaque,
        std::uint8_t *) noexcept
    {
        delete static_cast<
            std::shared_ptr<DecoderTelemetry> *>(opaque);
    }

    AVBufferRef *buffer_ = nullptr;
};

// Attach session metadata without changing frame ownership.
// Record exactly one attachment outcome.
inline RenderFrameTagResult attachRenderFrameTag(
    const RenderFrameTag *tag,
    AVFrame *frame,
    RenderStats &stats) noexcept
{
    RenderFrameTagResult result;

    if (!frame)
        result = RenderFrameTagResult::MissingFrame;
    else if (frame->opaque_ref)
        result = RenderFrameTagResult::Occupied;
    else if (!tag)
        result = RenderFrameTagResult::Unavailable;
    else
        result = tag->attach(frame);

    switch (result)
    {
        case RenderFrameTagResult::Attached:
            stats.tag_attached.add();
            break;

        case RenderFrameTagResult::Occupied:
            stats.tag_occupied.add();
            break;

        case RenderFrameTagResult::Unavailable:
            stats.tag_unavailable.add();
            break;

        case RenderFrameTagResult::MissingFrame:
            stats.tag_missing_frame.add();
            break;
    }

    return result;
}

inline RenderOperationStats *renderOperationsForRole(
    RenderStats &stats,
    RenderFrameRole role) noexcept
{
    switch (role)
    {
        case RenderFrameRole::Live:
            return &stats;

        case RenderFrameRole::Replay:
            return &stats.replay;

        case RenderFrameRole::ResetSeed:
            return &stats.reset_seed;

        case RenderFrameRole::Unknown:
            return nullptr;
    }

    return nullptr;
}

// Attribute a rendering event to the frame's original session.
// Untagged frames, including synthetic startup frames,
// must not contribute to real video frame counters.
inline bool recordRenderFrameEvent(
    const AVFrame *frame,
    SaturatingTelemetryCounter RenderOperationStats::*counter) noexcept
{
    auto telemetry = RenderFrameTag::telemetryFor(frame);

    if (!telemetry || !counter)
        return false;

    auto *operations = renderOperationsForRole(
        telemetry->render,
        RenderFrameTag::roleFor(frame));

    if (!operations)
        return false;

    (operations->*counter).add();

    return true;
}

enum class PlaceboDiscardContext
{
    Unclassified,
    Update,
    TimelineReset,
    RequestedReset,
    SessionReset,
    Destroy
};

// Observe callbacks executed synchronously inside a queue operation.
// Never infer a context from the current streaming session.
class ScopedPlaceboDiscardContext
{
public:
    ScopedPlaceboDiscardContext(
        const void *owner,
        PlaceboDiscardContext context) noexcept
        : owner_(owner),
          context_(context),
          previous_(active_)
    {
        active_ = this;
    }

    ~ScopedPlaceboDiscardContext() noexcept
    {
        active_ = previous_;
    }

    ScopedPlaceboDiscardContext(
        const ScopedPlaceboDiscardContext &) = delete;

    ScopedPlaceboDiscardContext &operator=(
        const ScopedPlaceboDiscardContext &) = delete;

    static PlaceboDiscardContext current(
        const void *owner) noexcept
    {
        if (!owner || !active_ || active_->owner_ != owner)
            return PlaceboDiscardContext::Unclassified;

        return active_->context_;
    }

private:
    const void *owner_;
    PlaceboDiscardContext context_;
    const ScopedPlaceboDiscardContext *previous_;

    inline static thread_local
        const ScopedPlaceboDiscardContext *active_ = nullptr;
};

inline bool recordPlaceboDiscard(
    const AVFrame *frame,
    const void *owner) noexcept
{
    using Context = PlaceboDiscardContext;

    switch (ScopedPlaceboDiscardContext::current(owner))
    {
        case Context::Update:
            return recordRenderFrameEvent(
                frame, &RenderStats::queue_discard_update);

        case Context::TimelineReset:
            return recordRenderFrameEvent(
                frame, &RenderStats::queue_discard_timeline_reset);

        case Context::RequestedReset:
            return recordRenderFrameEvent(
                frame, &RenderStats::queue_discard_requested_reset);

        case Context::SessionReset:
            return recordRenderFrameEvent(
                frame, &RenderStats::queue_discard_session_reset);

        case Context::Destroy:
            return recordRenderFrameEvent(
                frame, &RenderStats::queue_discard_destroy);

        case Context::Unclassified:
            return recordRenderFrameEvent(
                frame, &RenderStats::queue_discard_unclassified);
    }

    return false;
}

}

#endif
