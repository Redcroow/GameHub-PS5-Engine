#include "../include/gamehub_session_transition_state.h"
#include <atomic>
#include <QSemaphore>
#include <QThread>
// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "../src/gamehub_owned_frame.h"
#include "../src/gamehub_frame_delivery_guard.h"
#include "../src/gamehub_render_frame_tag.h"
#include "../src/gamehub_session_render_barrier.h"
#include "../src/gamehub_stored_frame_ownership.h"

#include <limits>
#include <thread>

#include <QCoreApplication>
#include <QEvent>
#include <QMetaObject>
#include <QObject>

extern "C"
{
#include <libavutil/buffer.h>
#include <libavutil/mem.h>
}

#include <cstdio>
#include <memory>

#define CHECK(condition)                                      \
    do {                                                      \
        if (!(condition)) {                                   \
            std::fprintf(stderr, "FAIL: line %d: %s\n",       \
                         __LINE__, #condition);                \
            return false;                                     \
        }                                                     \
    } while (false)

// Observe the actual release of an FFmpeg reference-counted buffer.
struct BufferProbe
{
    unsigned releases = 0;
};

static void release_buffer(
    void *opaque,
    std::uint8_t *data)
{
    auto *probe = static_cast<BufferProbe *>(opaque);

    probe->releases++;

    av_free(data);
}

static bool create_test_frame(
    ChiakiFfmpegFrame &source,
    BufferProbe &probe)
{
    source.frame = av_frame_alloc();

    if (!source.frame)
        return false;

    auto *data = static_cast<std::uint8_t *>(
        av_malloc(32));

    if (!data)
    {
        av_frame_free(&source.frame);
        return false;
    }

    AVBufferRef *buffer = av_buffer_create(
        data,
        32,
        release_buffer,
        &probe,
        0);

    if (!buffer)
    {
        av_free(data);
        av_frame_free(&source.frame);
        return false;
    }

    source.frame->buf[0] = buffer;
    source.frame->data[0] = buffer->data;

    source.pts = 1.25;
    source.duration = 0.02f;
    source.recovered = true;

    return true;
}

enum class DispatchScenario
{
    RemoveAfterAcceptance,
    RemoveBeforeAcceptance,
    DestroyContext,
    ExecuteAfterAcceptance,
    ExecuteBeforeAcceptance
};

static bool test_dispatch(DispatchScenario scenario)
{
    BufferProbe probe;

    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto &stats = telemetry->handoff;

    unsigned callback_calls = 0;
    bool callback_ok = false;

    ChiakiFfmpegFrame source{};

    CHECK(create_test_frame(source, probe));

    AVFrame *original_frame = source.frame;

    // The context is destroyed before the captured
    // test variables if the test returns early.
    auto context = std::make_unique<QObject>();

    auto producer =
        std::make_shared<GameHub::OwnedFrame>(
            source, telemetry);

    std::weak_ptr<GameHub::OwnedFrame> weak = producer;

    CHECK(source.frame == nullptr);
    CHECK(probe.releases == 0);

    stats.dispatch_attempts.add();

    const bool accepted = QMetaObject::invokeMethod(
        context.get(),
        [owned = producer,
         telemetry,
         &probe,
         &callback_calls,
         &callback_ok,
         original_frame]()
        {
            owned->lifecycle.beginCallback();

            callback_calls++;

            auto delivery = owned->take();

            callback_ok =
                delivery.frame == original_frame &&
                delivery.frame != nullptr &&
                delivery.pts == 1.25 &&
                delivery.duration == 0.02f &&
                delivery.recovered &&
                probe.releases == 0;

            telemetry->handoff.present_calls.add();

            // Taking ownership twice must not return
            // the same AVFrame a second time.
            auto second = owned->take();

            callback_ok =
                second.frame == nullptr &&
                callback_ok;

            av_frame_free(&second.frame);

            // Simulate the presentation consumer
            // releasing the transferred frame.
            av_frame_free(&delivery.frame);

            callback_ok =
                probe.releases == 1 &&
                callback_ok;
        },
        Qt::QueuedConnection);

    CHECK(accepted);
    CHECK(callback_calls == 0);
    CHECK(probe.releases == 0);

    const bool early_action =
        scenario == DispatchScenario::RemoveBeforeAcceptance ||
        scenario == DispatchScenario::ExecuteBeforeAcceptance;

    if (!early_action)
    {
        producer->lifecycle.recordDispatchResult(accepted);

        producer.reset();

        CHECK(!weak.expired());
        CHECK(probe.releases == 0);
    }

    switch (scenario)
    {
        case DispatchScenario::RemoveAfterAcceptance:
        case DispatchScenario::RemoveBeforeAcceptance:
            QCoreApplication::removePostedEvents(
                context.get(),
                QEvent::MetaCall);
            break;

        case DispatchScenario::DestroyContext:
            context.reset();
            break;

        case DispatchScenario::ExecuteAfterAcceptance:
        case DispatchScenario::ExecuteBeforeAcceptance:
            QCoreApplication::sendPostedEvents(
                context.get(),
                QEvent::MetaCall);
            break;
    }

    if (early_action)
    {
        CHECK(!weak.expired());

        CHECK(stats.dispatch_accepted.load() == 0);

        CHECK(
            stats.dispatch_discarded_before_execution.load()
            == 0);

        if (scenario ==
            DispatchScenario::RemoveBeforeAcceptance)
        {
            // The producer still owns the frame.
            CHECK(probe.releases == 0);
            CHECK(callback_calls == 0);
        }
        else
        {
            // The consumer has already taken and
            // released the frame.
            CHECK(probe.releases == 1);
            CHECK(callback_calls == 1);
            CHECK(callback_ok);
        }

        producer->lifecycle.recordDispatchResult(accepted);

        producer.reset();
    }

    CHECK(weak.expired());
    CHECK(probe.releases == 1);

    CHECK(stats.dispatch_attempts.load() == 1);
    CHECK(stats.dispatch_accepted.load() == 1);
    CHECK(stats.dispatch_rejected.load() == 0);

    const bool executed =
        scenario == DispatchScenario::ExecuteAfterAcceptance ||
        scenario == DispatchScenario::ExecuteBeforeAcceptance;

    if (executed)
    {
        CHECK(callback_calls == 1);
        CHECK(callback_ok);

        CHECK(stats.present_calls.load() == 1);

        CHECK(
            stats.dispatch_discarded_before_execution.load()
            == 0);
    }
    else
    {
        CHECK(callback_calls == 0);
        CHECK(stats.present_calls.load() == 0);

        CHECK(
            stats.dispatch_discarded_before_execution.load()
            == 1);
    }

    CHECK(stats.stale_dispatch_frames.load() == 0);
    CHECK(stats.reveal_refused_frames.load() == 0);

    // Destroy the context and process any remaining
    // events to verify that no duplicate release occurs.
    context.reset();

    QCoreApplication::sendPostedEvents();

    CHECK(probe.releases == 1);
    CHECK(callback_calls == (executed ? 1u : 0u));

    CHECK(
        stats.dispatch_discarded_before_execution.load()
        == (executed ? 0u : 1u));

    return true;
}

using RenderTag = GameHub::RenderFrameTag;
using TagResult = GameHub::RenderFrameTagResult;

struct TestFrameDeleter
{
    void operator()(AVFrame *frame) const noexcept
    {
        av_frame_free(&frame);
    }
};

using TestFrame = std::unique_ptr<AVFrame, TestFrameDeleter>;

static TestFrame make_render_test_frame()
{
    TestFrame frame(av_frame_alloc());

    if (!frame)
        return {};

    frame->format = AV_PIX_FMT_YUV420P;
    frame->width = 32;
    frame->height = 32;

    if (av_frame_get_buffer(frame.get(), 32) < 0)
        return {};

    return frame;
}

static bool test_render_tag_attachment()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto frame = make_render_test_frame();

    CHECK(frame != nullptr);

    int existing_owner = 42;

    frame->opaque = &existing_owner;

    CHECK(!RenderTag::telemetryFor(nullptr));
    CHECK(!RenderTag::telemetryFor(frame.get()));

    CHECK(
        tag.attach(nullptr) ==
        TagResult::MissingFrame);

    CHECK(
        tag.attach(frame.get()) ==
        TagResult::Attached);

    CHECK(frame->opaque_ref != nullptr);
    CHECK(frame->opaque == &existing_owner);

    CHECK(
        RenderTag::telemetryFor(frame.get()) ==
        telemetry);

    AVBufferRef *original = frame->opaque_ref;

    // Attaching twice must preserve the first reference.
    CHECK(
        tag.attach(frame.get()) ==
        TagResult::Occupied);

    CHECK(frame->opaque_ref == original);

    // An unavailable tag must not alter the frame.
    RenderTag unavailable(nullptr);

    CHECK(!unavailable.available());

    auto untagged = make_render_test_frame();

    CHECK(untagged != nullptr);

    CHECK(
        unavailable.attach(untagged.get()) ==
        TagResult::Unavailable);

    CHECK(untagged->opaque_ref == nullptr);

    return true;
}

static bool test_render_tag_foreign_metadata()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto frame = make_render_test_frame();

    CHECK(frame != nullptr);

    // Same size as the existing warmup marker.
    frame->opaque_ref = av_buffer_alloc(1);

    CHECK(frame->opaque_ref != nullptr);

    frame->opaque_ref->data[0] = 123;

    AVBufferRef *original = frame->opaque_ref;
    auto *original_data = original->data;

    CHECK(!RenderTag::telemetryFor(frame.get()));

    CHECK(
        tag.attach(frame.get()) ==
        TagResult::Occupied);

    CHECK(frame->opaque_ref == original);
    CHECK(frame->opaque_ref->data == original_data);
    CHECK(frame->opaque_ref->data[0] == 123);

    CHECK(!RenderTag::telemetryFor(frame.get()));

    return true;
}

static bool test_render_tag_clone_and_copy()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto original = make_render_test_frame();

    CHECK(original != nullptr);

    CHECK(
        tag.attach(original.get()) ==
        TagResult::Attached);

    TestFrame clone(av_frame_clone(original.get()));

    CHECK(clone != nullptr);
    CHECK(clone->opaque_ref != nullptr);

    CHECK(
        RenderTag::telemetryFor(clone.get()) ==
        telemetry);

    auto copy = make_render_test_frame();

    CHECK(copy != nullptr);

    CHECK(
        av_frame_copy_props(
            copy.get(), original.get()) == 0);

    CHECK(copy->opaque_ref != nullptr);

    CHECK(
        RenderTag::telemetryFor(copy.get()) ==
        telemetry);

    // All three frames reference the same tag buffer.
    CHECK(
        clone->opaque_ref->buffer ==
        original->opaque_ref->buffer);

    CHECK(
        copy->opaque_ref->buffer ==
        original->opaque_ref->buffer);

    original.reset();

    CHECK(
        RenderTag::telemetryFor(clone.get()) ==
        telemetry);

    CHECK(
        RenderTag::telemetryFor(copy.get()) ==
        telemetry);

    clone.reset();

    CHECK(
        RenderTag::telemetryFor(copy.get()) ==
        telemetry);

    return true;
}

static bool test_render_tag_session_lifetime()
{
    std::weak_ptr<GameHub::DecoderTelemetry> weak;

    auto first = make_render_test_frame();
    auto second = make_render_test_frame();

    CHECK(first != nullptr);
    CHECK(second != nullptr);

    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        weak = telemetry;

        RenderTag tag(telemetry);

        CHECK(tag.available());

        CHECK(
            tag.attach(first.get()) ==
            TagResult::Attached);

        CHECK(
            tag.attach(second.get()) ==
            TagResult::Attached);

        telemetry->handoff.present_calls.add(7);

        CHECK(
            first->opaque_ref->buffer ==
            second->opaque_ref->buffer);
    }

    // The initial telemetry owner and tag are gone.
    CHECK(!weak.expired());

    {
        auto retained = RenderTag::telemetryFor(first.get());
        CHECK(retained != nullptr);
        CHECK(retained->handoff.present_calls.load() == 7);
    }

    first.reset();

    CHECK(!weak.expired());

    {
        auto retained = RenderTag::telemetryFor(second.get());
        CHECK(retained != nullptr);
        CHECK(retained->handoff.present_calls.load() == 7);
    }

    second.reset();

    // No metadata buffer or ownership cycle remains.
    CHECK(weak.expired());

    return true;
}

static bool test_render_tag_session_isolation()
{
    auto first =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto second =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag first_tag(first);
    RenderTag second_tag(second);

    CHECK(first_tag.available());
    CHECK(second_tag.available());

    auto first_frame = make_render_test_frame();
    auto second_frame = make_render_test_frame();

    CHECK(first_frame != nullptr);
    CHECK(second_frame != nullptr);

    CHECK(
        first_tag.attach(first_frame.get()) ==
        TagResult::Attached);

    CHECK(
        second_tag.attach(second_frame.get()) ==
        TagResult::Attached);

    CHECK(
        first_frame->opaque_ref->buffer !=
        second_frame->opaque_ref->buffer);

    // Session B must never replace session A's tag.
    CHECK(
        second_tag.attach(first_frame.get()) ==
        TagResult::Occupied);

    TestFrame old_clone(
        av_frame_clone(first_frame.get()));

    CHECK(old_clone != nullptr);

    auto old_stats =
        RenderTag::telemetryFor(old_clone.get());

    auto new_stats =
        RenderTag::telemetryFor(second_frame.get());

    CHECK(old_stats == first);
    CHECK(new_stats == second);

    old_stats->handoff.present_calls.add(11);
    new_stats->handoff.present_calls.add(3);

    CHECK(first->handoff.present_calls.load() == 11);
    CHECK(second->handoff.present_calls.load() == 3);

    first_frame.reset();
    old_clone.reset();

    CHECK(
        RenderTag::telemetryFor(second_frame.get()) ==
        second);

    CHECK(second->handoff.present_calls.load() == 3);

    return true;
}

static bool test_render_tag_attachment_counters()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);
    RenderTag unavailable(nullptr);

    CHECK(tag.available());
    CHECK(!unavailable.available());

    auto frame = make_render_test_frame();
    auto untagged = make_render_test_frame();
    auto foreign = make_render_test_frame();

    CHECK(frame != nullptr);
    CHECK(untagged != nullptr);
    CHECK(foreign != nullptr);

    auto &stats = telemetry->render;

    auto matches = [&](std::uint64_t attached,
                       std::uint64_t occupied,
                       std::uint64_t unavailable_count,
                       std::uint64_t missing)
    {
        return
            stats.tag_attached.load() == attached &&
            stats.tag_occupied.load() == occupied &&
            stats.tag_unavailable.load() == unavailable_count &&
            stats.tag_missing_frame.load() == missing;
    };

    CHECK(matches(0, 0, 0, 0));

    CHECK(
        GameHub::attachRenderFrameTag(
            &tag, frame.get(), stats) ==
        TagResult::Attached);

    CHECK(matches(1, 0, 0, 0));

    AVBufferRef *original = frame->opaque_ref;

    CHECK(
        GameHub::attachRenderFrameTag(
            &tag, frame.get(), stats) ==
        TagResult::Occupied);

    CHECK(frame->opaque_ref == original);
    CHECK(matches(1, 1, 0, 0));

    CHECK(
        GameHub::attachRenderFrameTag(
            nullptr, untagged.get(), stats) ==
        TagResult::Unavailable);

    CHECK(untagged->opaque_ref == nullptr);
    CHECK(matches(1, 1, 1, 0));

    CHECK(
        GameHub::attachRenderFrameTag(
            &unavailable, untagged.get(), stats) ==
        TagResult::Unavailable);

    CHECK(untagged->opaque_ref == nullptr);
    CHECK(matches(1, 1, 2, 0));

    CHECK(
        GameHub::attachRenderFrameTag(
            &tag, nullptr, stats) ==
        TagResult::MissingFrame);

    CHECK(matches(1, 1, 2, 1));

    CHECK(
        GameHub::attachRenderFrameTag(
            nullptr, nullptr, stats) ==
        TagResult::MissingFrame);

    CHECK(matches(1, 1, 2, 2));

    // Foreign metadata must remain untouched.
    foreign->opaque_ref = av_buffer_alloc(1);

    CHECK(foreign->opaque_ref != nullptr);

    AVBufferRef *foreign_ref = foreign->opaque_ref;

    CHECK(
        GameHub::attachRenderFrameTag(
            &tag, foreign.get(), stats) ==
        TagResult::Occupied);

    CHECK(foreign->opaque_ref == foreign_ref);
    CHECK(!RenderTag::telemetryFor(foreign.get()));
    CHECK(matches(1, 2, 2, 2));

    // Occupied metadata takes priority over an unavailable tag.
    CHECK(
        GameHub::attachRenderFrameTag(
            nullptr, foreign.get(), stats) ==
        TagResult::Occupied);

    CHECK(foreign->opaque_ref == foreign_ref);
    CHECK(matches(1, 3, 2, 2));

    // A new session cannot overwrite an old session's tag.
    auto second =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag second_tag(second);

    CHECK(second_tag.available());

    CHECK(
        GameHub::attachRenderFrameTag(
            &second_tag, frame.get(), second->render) ==
        TagResult::Occupied);

    CHECK(frame->opaque_ref == original);

    CHECK(
        RenderTag::telemetryFor(frame.get()) ==
        telemetry);

    CHECK(second->render.tag_occupied.load() == 1);
    CHECK(second->render.tag_attached.load() == 0);
    CHECK(second->render.tag_unavailable.load() == 0);
    CHECK(second->render.tag_missing_frame.load() == 0);

    CHECK(matches(1, 3, 2, 2));

    // Attachment must not affect queue statistics.
    using RenderCounter =
        GameHub::SaturatingTelemetryCounter
        GameHub::RenderOperationStats::*;

    constexpr RenderCounter queue_counters[] = {
        &GameHub::RenderStats::direct_pending_replaced,
        &GameHub::RenderStats::pending_stale_dropped,
        &GameHub::RenderStats::pending_stale_rejected,
        &GameHub::RenderStats::pending_overflow_dropped,
        &GameHub::RenderStats::pending_overflow_replaced,
        &GameHub::RenderStats::pending_overflow_evicted,
        &GameHub::RenderStats::pending_rollback_pruned,
        &GameHub::RenderStats::stored_stale_dropped
    };

    for (const auto counter : queue_counters)
    {
        CHECK((stats.*counter).load() == 0);
        CHECK((second->render.*counter).load() == 0);
    }

    return true;
}

static bool test_render_frame_event_attribution()
{
    auto first =
        std::make_shared<GameHub::DecoderTelemetry>();

    auto second =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag first_tag(first);
    RenderTag second_tag(second);

    CHECK(first_tag.available());
    CHECK(second_tag.available());

    auto old_frame = make_render_test_frame();
    auto new_frame = make_render_test_frame();
    auto untagged = make_render_test_frame();
    auto synthetic = make_render_test_frame();

    CHECK(old_frame != nullptr);
    CHECK(new_frame != nullptr);
    CHECK(untagged != nullptr);
    CHECK(synthetic != nullptr);

    CHECK(
        first_tag.attach(old_frame.get()) ==
        TagResult::Attached);

    CHECK(
        second_tag.attach(new_frame.get()) ==
        TagResult::Attached);

    // Simulate foreign metadata such as the warmup marker.
    synthetic->opaque_ref = av_buffer_alloc(1);

    CHECK(synthetic->opaque_ref != nullptr);

    constexpr auto counter =
        &GameHub::RenderStats::direct_pending_replaced;

    CHECK(first->render.direct_pending_replaced.load() == 0);
    CHECK(second->render.direct_pending_replaced.load() == 0);

    // A replacement belongs to the old frame's session.
    CHECK(
        GameHub::recordRenderFrameEvent(
            old_frame.get(), counter));

    CHECK(first->render.direct_pending_replaced.load() == 1);
    CHECK(second->render.direct_pending_replaced.load() == 0);

    old_frame.reset();

    CHECK(first->render.direct_pending_replaced.load() == 1);

    // Missing, untagged and synthetic frames are excluded.
    CHECK(
        !GameHub::recordRenderFrameEvent(
            nullptr, counter));

    CHECK(
        !GameHub::recordRenderFrameEvent(
            untagged.get(), counter));

    CHECK(
        !GameHub::recordRenderFrameEvent(
            synthetic.get(), counter));

    CHECK(
        !GameHub::recordRenderFrameEvent(
            new_frame.get(), nullptr));

    CHECK(first->render.direct_pending_replaced.load() == 1);
    CHECK(second->render.direct_pending_replaced.load() == 0);

    // The new session remains independently measurable.
    CHECK(
        GameHub::recordRenderFrameEvent(
            new_frame.get(), counter));

    CHECK(
        GameHub::recordRenderFrameEvent(
            new_frame.get(), counter));

    CHECK(first->render.direct_pending_replaced.load() == 1);
    CHECK(second->render.direct_pending_replaced.load() == 2);

    // Recording a replacement must not affect
    // unrelated rendering or delivery counters.
    for (const auto &telemetry : {first, second})
    {
        const auto &stats = telemetry->render;

        CHECK(stats.tag_attached.load() == 0);
        CHECK(stats.tag_occupied.load() == 0);
        CHECK(stats.tag_unavailable.load() == 0);
        CHECK(stats.tag_missing_frame.load() == 0);

        CHECK(stats.pending_stale_dropped.load() == 0);
        CHECK(stats.pending_stale_rejected.load() == 0);
        CHECK(stats.pending_overflow_dropped.load() == 0);
        CHECK(stats.pending_overflow_replaced.load() == 0);
        CHECK(stats.pending_overflow_evicted.load() == 0);
        CHECK(stats.pending_rollback_pruned.load() == 0);
        CHECK(stats.stored_stale_dropped.load() == 0);

        CHECK(telemetry->handoff.present_calls.load() == 0);
    }

    return true;
}

using QueueRenderCounter =
    GameHub::SaturatingTelemetryCounter
    GameHub::RenderOperationStats::*;

static constexpr QueueRenderCounter render_queue_counters[] = {
    &GameHub::RenderStats::direct_pending_replaced,
    &GameHub::RenderStats::pending_stale_dropped,
    &GameHub::RenderStats::pending_stale_rejected,
    &GameHub::RenderStats::pending_overflow_dropped,
    &GameHub::RenderStats::pending_overflow_replaced,
    &GameHub::RenderStats::pending_overflow_evicted,
    &GameHub::RenderStats::pending_rollback_pruned,
    &GameHub::RenderStats::stored_stale_dropped,
    &GameHub::RenderOperationStats::session_transition_rejected
};

static bool test_render_queue_counter_isolation()
{
    for (const auto selected : render_queue_counters)
    {
        auto first =
            std::make_shared<GameHub::DecoderTelemetry>();

        auto second =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag first_tag(first);
        RenderTag second_tag(second);

        CHECK(first_tag.available());
        CHECK(second_tag.available());

        auto old_frame = make_render_test_frame();
        auto new_frame = make_render_test_frame();

        CHECK(old_frame != nullptr);
        CHECK(new_frame != nullptr);

        CHECK(
            first_tag.attach(old_frame.get()) ==
            TagResult::Attached);

        CHECK(
            second_tag.attach(new_frame.get()) ==
            TagResult::Attached);

        for (const auto counter : render_queue_counters)
        {
            CHECK((first->render.*counter).load() == 0);
            CHECK((second->render.*counter).load() == 0);
        }

        // Record an event for the previous session.
        CHECK(
            GameHub::recordRenderFrameEvent(
                old_frame.get(), selected));

        for (const auto counter : render_queue_counters)
        {
            CHECK(
                (first->render.*counter).load() ==
                (counter == selected ? 1u : 0u));

            CHECK((second->render.*counter).load() == 0);
        }

        old_frame.reset();

        // Record a separate event for the new session.
        CHECK(
            GameHub::recordRenderFrameEvent(
                new_frame.get(), selected));

        new_frame.reset();

        for (const auto counter : render_queue_counters)
        {
            const std::uint64_t expected =
                counter == selected ? 1u : 0u;

            CHECK(
                (first->render.*counter).load() ==
                expected);

            CHECK(
                (second->render.*counter).load() ==
                expected);
        }

        for (const auto &telemetry : {first, second})
        {
            CHECK(telemetry->render.tag_attached.load() == 0);
            CHECK(telemetry->render.tag_occupied.load() == 0);
            CHECK(telemetry->render.tag_unavailable.load() == 0);
            CHECK(telemetry->render.tag_missing_frame.load() == 0);

            CHECK(telemetry->handoff.present_calls.load() == 0);
        }
    }

    return true;
}

static bool test_render_queue_excluded_frames()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto real = make_render_test_frame();
    auto untagged = make_render_test_frame();
    auto synthetic = make_render_test_frame();

    CHECK(real != nullptr);
    CHECK(untagged != nullptr);
    CHECK(synthetic != nullptr);

    CHECK(
        tag.attach(real.get()) ==
        TagResult::Attached);

    // Simulate the foreign one-byte warmup metadata.
    synthetic->opaque_ref = av_buffer_alloc(1);

    CHECK(synthetic->opaque_ref != nullptr);

    TestFrame synthetic_clone(
        av_frame_clone(synthetic.get()));

    CHECK(synthetic_clone != nullptr);

    for (const auto counter : render_queue_counters)
    {
        // Establish a non-zero baseline.
        CHECK(
            GameHub::recordRenderFrameEvent(
                real.get(), counter));

        CHECK((telemetry->render.*counter).load() == 1);

        CHECK(
            !GameHub::recordRenderFrameEvent(
                nullptr, counter));

        CHECK(
            !GameHub::recordRenderFrameEvent(
                untagged.get(), counter));

        CHECK(
            !GameHub::recordRenderFrameEvent(
                synthetic.get(), counter));

        CHECK(
            !GameHub::recordRenderFrameEvent(
                synthetic_clone.get(), counter));

        CHECK((telemetry->render.*counter).load() == 1);
    }

    for (const auto counter : render_queue_counters)
    {
        CHECK((telemetry->render.*counter).load() == 1);
    }

    return true;
}

static bool test_render_queue_counter_saturation()
{
    constexpr auto maximum =
        std::numeric_limits<std::uint64_t>::max();

    for (const auto selected : render_queue_counters)
    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag tag(telemetry);

        CHECK(tag.available());

        auto frame = make_render_test_frame();

        CHECK(frame != nullptr);

        CHECK(
            tag.attach(frame.get()) ==
            TagResult::Attached);

        auto &counter = telemetry->render.*selected;

        counter.add(maximum - 1);

        CHECK(counter.load() == maximum - 1);

        CHECK(
            GameHub::recordRenderFrameEvent(
                frame.get(), selected));

        CHECK(counter.load() == maximum);

        for (int i = 0; i < 10; ++i)
        {
            CHECK(
                GameHub::recordRenderFrameEvent(
                    frame.get(), selected));

            CHECK(counter.load() == maximum);
        }

        // Saturation must not change unrelated counters.
        for (const auto other : render_queue_counters)
        {
            CHECK(
                (telemetry->render.*other).load() ==
                (other == selected ? maximum : 0));
        }

        CHECK(telemetry->handoff.present_calls.load() == 0);
    }

    return true;
}

using MappingPath = GameHub::RenderMappingPath;

static bool test_render_mapping_outcomes()
{
    struct MappingCase
    {
        bool mapped;
        int planes;
        std::uint64_t successes;
        std::uint64_t failures;
        std::uint64_t no_planes;
    };

    constexpr MappingCase cases[] = {
        {true,  3, 1, 0, 0},
        {true,  0, 0, 0, 1},
        {true, -1, 0, 0, 1},
        {false, 3, 0, 1, 0}
    };

    for (const auto path : {
        MappingPath::Queued,
        MappingPath::Direct
    })
    {
        for (const auto &test : cases)
        {
            GameHub::DecoderTelemetry telemetry;
            auto &stats = telemetry.render;

            GameHub::recordRenderMappingAttempt(
                stats, path);

            GameHub::recordRenderMappingOutcome(
                stats, path, test.mapped, test.planes);

            const bool direct =
                path == MappingPath::Direct;

            CHECK(stats.queue_map_attempts.load() ==
                  (direct ? 0u : 1u));

            CHECK(stats.direct_map_attempts.load() ==
                  (direct ? 1u : 0u));

            CHECK(stats.queue_map_successes.load() ==
                  (direct ? 0u : test.successes));

            CHECK(stats.direct_map_successes.load() ==
                  (direct ? test.successes : 0u));

            CHECK(stats.queue_map_failures.load() ==
                  (direct ? 0u : test.failures));

            CHECK(stats.direct_map_failures.load() ==
                  (direct ? test.failures : 0u));

            CHECK(stats.queue_map_no_planes.load() ==
                  (direct ? 0u : test.no_planes));

            CHECK(stats.direct_map_no_planes.load() ==
                  (direct ? test.no_planes : 0u));

            CHECK(stats.queue_zero_copy_fallback_requests.load() == 0);
            CHECK(stats.direct_zero_copy_fallback_requests.load() == 0);
        }
    }

    return true;
}

static bool test_render_mapping_session_isolation()
{
    GameHub::DecoderTelemetry first;
    GameHub::DecoderTelemetry second;

    auto &a = first.render;
    auto &b = second.render;

    GameHub::recordRenderMappingAttempt(
        a, MappingPath::Queued);

    GameHub::recordRenderMappingOutcome(
        a, MappingPath::Queued, false, 0);

    GameHub::recordRenderMappingFallback(
        a, MappingPath::Queued);

    GameHub::recordRenderMappingAttempt(
        b, MappingPath::Direct);

    GameHub::recordRenderMappingOutcome(
        b, MappingPath::Direct, true, 3);

    CHECK(a.queue_map_attempts.load() == 1);
    CHECK(a.queue_map_failures.load() == 1);
    CHECK(a.queue_zero_copy_fallback_requests.load() == 1);

    CHECK(a.direct_map_attempts.load() == 0);
    CHECK(a.direct_map_successes.load() == 0);
    CHECK(a.direct_map_failures.load() == 0);
    CHECK(a.direct_zero_copy_fallback_requests.load() == 0);

    CHECK(b.direct_map_attempts.load() == 1);
    CHECK(b.direct_map_successes.load() == 1);
    CHECK(b.direct_map_failures.load() == 0);
    CHECK(b.direct_zero_copy_fallback_requests.load() == 0);

    CHECK(b.queue_map_attempts.load() == 0);
    CHECK(b.queue_map_failures.load() == 0);
    CHECK(b.queue_zero_copy_fallback_requests.load() == 0);

    GameHub::recordRenderMappingAttempt(
        b, MappingPath::Direct);

    GameHub::recordRenderMappingOutcome(
        b, MappingPath::Direct, false, 0);

    GameHub::recordRenderMappingFallback(
        b, MappingPath::Direct);

    CHECK(b.direct_map_attempts.load() == 2);
    CHECK(b.direct_map_successes.load() == 1);
    CHECK(b.direct_map_failures.load() == 1);
    CHECK(b.direct_zero_copy_fallback_requests.load() == 1);

    CHECK(a.direct_map_attempts.load() == 0);
    CHECK(a.direct_zero_copy_fallback_requests.load() == 0);

    return true;
}

static bool test_render_mapping_saturation()
{
    constexpr auto maximum =
        std::numeric_limits<std::uint64_t>::max();

    GameHub::DecoderTelemetry telemetry;
    auto &stats = telemetry.render;

    constexpr QueueRenderCounter counters[] = {
        &GameHub::RenderStats::queue_map_attempts,
        &GameHub::RenderStats::queue_map_successes,
        &GameHub::RenderStats::queue_map_failures,
        &GameHub::RenderStats::queue_map_no_planes,
        &GameHub::RenderStats::queue_zero_copy_fallback_requests,
        &GameHub::RenderStats::direct_map_attempts,
        &GameHub::RenderStats::direct_map_successes,
        &GameHub::RenderStats::direct_map_failures,
        &GameHub::RenderStats::direct_map_no_planes,
        &GameHub::RenderStats::direct_zero_copy_fallback_requests
    };

    for (const auto counter : counters)
        (stats.*counter).add(maximum - 1);

    for (int i = 0; i < 10; ++i)
    {
        for (const auto path : {
            MappingPath::Queued,
            MappingPath::Direct
        })
        {
            GameHub::recordRenderMappingAttempt(
                stats, path);

            GameHub::recordRenderMappingOutcome(
                stats, path, true, 3);

            GameHub::recordRenderMappingOutcome(
                stats, path, false, 0);

            GameHub::recordRenderMappingOutcome(
                stats, path, true, 0);

            GameHub::recordRenderMappingFallback(
                stats, path);
        }
    }

    for (const auto counter : counters)
        CHECK((stats.*counter).load() == maximum);

    for (const auto counter : render_queue_counters)
        CHECK((stats.*counter).load() == 0);

    return true;
}

using DiscardContext = GameHub::PlaceboDiscardContext;
using DiscardScope = GameHub::ScopedPlaceboDiscardContext;

struct DiscardTestCase
{
    DiscardContext context;
    QueueRenderCounter counter;
};

static constexpr DiscardTestCase discard_cases[] = {
    {
        DiscardContext::Update,
        &GameHub::RenderStats::queue_discard_update
    },
    {
        DiscardContext::TimelineReset,
        &GameHub::RenderStats::queue_discard_timeline_reset
    },
    {
        DiscardContext::RequestedReset,
        &GameHub::RenderStats::queue_discard_requested_reset
    },
    {
        DiscardContext::SessionReset,
        &GameHub::RenderStats::queue_discard_session_reset
    },
    {
        DiscardContext::Destroy,
        &GameHub::RenderStats::queue_discard_destroy
    },
    {
        DiscardContext::Unclassified,
        &GameHub::RenderStats::queue_discard_unclassified
    }
};

static bool test_placebo_discard_classification()
{
    int owner = 0;

    for (const auto &selected : discard_cases)
    {
        auto first =
            std::make_shared<GameHub::DecoderTelemetry>();

        auto second =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag first_tag(first);
        RenderTag second_tag(second);

        CHECK(first_tag.available());
        CHECK(second_tag.available());

        auto old_frame = make_render_test_frame();
        auto new_frame = make_render_test_frame();

        CHECK(old_frame != nullptr);
        CHECK(new_frame != nullptr);

        CHECK(first_tag.attach(old_frame.get()) ==
              TagResult::Attached);

        CHECK(second_tag.attach(new_frame.get()) ==
              TagResult::Attached);

        {
            DiscardScope scope(&owner, selected.context);

            CHECK(
                GameHub::recordPlaceboDiscard(
                    old_frame.get(), &owner));

            for (const auto &test : discard_cases)
            {
                CHECK(
                    (first->render.*test.counter).load() ==
                    (test.counter == selected.counter ? 1u : 0u));

                CHECK(
                    (second->render.*test.counter).load() == 0);
            }

            old_frame.reset();

            CHECK(
                GameHub::recordPlaceboDiscard(
                    new_frame.get(), &owner));
        }

        for (const auto &test : discard_cases)
        {
            const std::uint64_t expected =
                test.counter == selected.counter ? 1u : 0u;

            CHECK(
                (first->render.*test.counter).load() ==
                expected);

            CHECK(
                (second->render.*test.counter).load() ==
                expected);
        }

        for (const auto counter : render_queue_counters)
        {
            CHECK((first->render.*counter).load() == 0);
            CHECK((second->render.*counter).load() == 0);
        }

        CHECK(DiscardScope::current(&owner) ==
              DiscardContext::Unclassified);
    }

    return true;
}

static bool test_placebo_discard_nested_contexts()
{
    int owner = 0;
    int other_owner = 0;

    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto frame = make_render_test_frame();

    CHECK(frame != nullptr);
    CHECK(tag.attach(frame.get()) == TagResult::Attached);

    CHECK(DiscardScope::current(&owner) ==
          DiscardContext::Unclassified);

    {
        DiscardScope outer(&owner, DiscardContext::Update);

        CHECK(DiscardScope::current(&owner) ==
              DiscardContext::Update);

        CHECK(GameHub::recordPlaceboDiscard(frame.get(), &owner));

        {
            DiscardScope inner(
                &owner, DiscardContext::TimelineReset);

            CHECK(DiscardScope::current(&owner) ==
                  DiscardContext::TimelineReset);

            CHECK(
                GameHub::recordPlaceboDiscard(
                    frame.get(), &owner));
        }

        CHECK(DiscardScope::current(&owner) ==
              DiscardContext::Update);

        CHECK(GameHub::recordPlaceboDiscard(frame.get(), &owner));

        {
            DiscardScope foreign(
                &other_owner, DiscardContext::Destroy);

            CHECK(DiscardScope::current(&owner) ==
                  DiscardContext::Unclassified);

            CHECK(DiscardScope::current(&other_owner) ==
                  DiscardContext::Destroy);

            CHECK(
                GameHub::recordPlaceboDiscard(
                    frame.get(), &owner));
        }

        CHECK(DiscardScope::current(&owner) ==
              DiscardContext::Update);

        CHECK(DiscardScope::current(nullptr) ==
              DiscardContext::Unclassified);
    }

    CHECK(DiscardScope::current(&owner) ==
          DiscardContext::Unclassified);

    CHECK(GameHub::recordPlaceboDiscard(frame.get(), &owner));
    CHECK(GameHub::recordPlaceboDiscard(frame.get(), nullptr));

    auto &stats = telemetry->render;

    CHECK(stats.queue_discard_update.load() == 2);
    CHECK(stats.queue_discard_timeline_reset.load() == 1);
    CHECK(stats.queue_discard_unclassified.load() == 3);

    CHECK(stats.queue_discard_requested_reset.load() == 0);
    CHECK(stats.queue_discard_session_reset.load() == 0);
    CHECK(stats.queue_discard_destroy.load() == 0);

    return true;
}

static bool test_placebo_discard_thread_isolation()
{
    int owner = 0;

    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto main_frame = make_render_test_frame();
    auto worker_frame = make_render_test_frame();

    CHECK(main_frame != nullptr);
    CHECK(worker_frame != nullptr);

    CHECK(tag.attach(main_frame.get()) == TagResult::Attached);
    CHECK(tag.attach(worker_frame.get()) == TagResult::Attached);

    bool worker_ok = false;

    {
        DiscardScope main_scope(
            &owner, DiscardContext::Update);

        std::thread worker([&]() {
            bool valid =
                DiscardScope::current(&owner) ==
                DiscardContext::Unclassified;

            valid = GameHub::recordPlaceboDiscard(
                worker_frame.get(), &owner) && valid;

            {
                DiscardScope worker_scope(
                    &owner, DiscardContext::SessionReset);

                valid =
                    (DiscardScope::current(&owner) ==
                     DiscardContext::SessionReset) && valid;

                valid = GameHub::recordPlaceboDiscard(
                    worker_frame.get(), &owner) && valid;
            }

            worker_ok =
                (DiscardScope::current(&owner) ==
                 DiscardContext::Unclassified) && valid;
        });

        worker.join();

        CHECK(worker_ok);

        CHECK(DiscardScope::current(&owner) ==
              DiscardContext::Update);

        CHECK(
            GameHub::recordPlaceboDiscard(
                main_frame.get(), &owner));
    }

    CHECK(DiscardScope::current(&owner) ==
          DiscardContext::Unclassified);

    auto &stats = telemetry->render;

    CHECK(stats.queue_discard_update.load() == 1);
    CHECK(stats.queue_discard_session_reset.load() == 1);
    CHECK(stats.queue_discard_unclassified.load() == 1);

    CHECK(stats.queue_discard_timeline_reset.load() == 0);
    CHECK(stats.queue_discard_requested_reset.load() == 0);
    CHECK(stats.queue_discard_destroy.load() == 0);

    return true;
}

static bool test_placebo_discard_excluded_frames()
{
    int owner = 0;

    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto real = make_render_test_frame();
    auto untagged = make_render_test_frame();
    auto synthetic = make_render_test_frame();

    CHECK(real != nullptr);
    CHECK(untagged != nullptr);
    CHECK(synthetic != nullptr);

    CHECK(tag.attach(real.get()) == TagResult::Attached);

    synthetic->opaque_ref = av_buffer_alloc(1);

    CHECK(synthetic->opaque_ref != nullptr);

    TestFrame synthetic_clone(
        av_frame_clone(synthetic.get()));

    CHECK(synthetic_clone != nullptr);

    for (const auto &test : discard_cases)
    {
        DiscardScope scope(&owner, test.context);

        CHECK(GameHub::recordPlaceboDiscard(real.get(), &owner));

        CHECK(!GameHub::recordPlaceboDiscard(nullptr, &owner));

        CHECK(
            !GameHub::recordPlaceboDiscard(
                untagged.get(), &owner));

        CHECK(
            !GameHub::recordPlaceboDiscard(
                synthetic.get(), &owner));

        CHECK(
            !GameHub::recordPlaceboDiscard(
                synthetic_clone.get(), &owner));

        CHECK((telemetry->render.*test.counter).load() == 1);
    }

    for (const auto &test : discard_cases)
        CHECK((telemetry->render.*test.counter).load() == 1);

    return true;
}

static bool test_placebo_discard_saturation()
{
    constexpr auto maximum =
        std::numeric_limits<std::uint64_t>::max();

    int owner = 0;

    for (const auto &selected : discard_cases)
    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag tag(telemetry);

        CHECK(tag.available());

        auto frame = make_render_test_frame();

        CHECK(frame != nullptr);
        CHECK(tag.attach(frame.get()) == TagResult::Attached);

        auto &counter = telemetry->render.*selected.counter;

        counter.add(maximum - 1);

        {
            DiscardScope scope(&owner, selected.context);

            CHECK(
                GameHub::recordPlaceboDiscard(
                    frame.get(), &owner));

            CHECK(counter.load() == maximum);

            for (int i = 0; i < 10; ++i)
            {
                CHECK(
                    GameHub::recordPlaceboDiscard(
                        frame.get(), &owner));

                CHECK(counter.load() == maximum);
            }
        }

        for (const auto &test : discard_cases)
        {
            CHECK(
                (telemetry->render.*test.counter).load() ==
                (test.counter == selected.counter ? maximum : 0));
        }

        CHECK(telemetry->handoff.present_calls.load() == 0);
    }

    return true;
}

using FrameRole = GameHub::RenderFrameRole;

static bool test_render_role_isolation()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto original = make_render_test_frame();

    CHECK(original != nullptr);
    CHECK(tag.attach(original.get()) == TagResult::Attached);

    CHECK(RenderTag::roleFor(original.get()) == FrameRole::Live);

    TestFrame replay(av_frame_clone(original.get()));
    TestFrame seed(av_frame_clone(original.get()));

    CHECK(replay != nullptr);
    CHECK(seed != nullptr);

    CHECK(RenderTag::markDerivedRole(
        replay.get(), FrameRole::Replay));

    CHECK(RenderTag::markDerivedRole(
        seed.get(), FrameRole::ResetSeed));

    CHECK(RenderTag::roleFor(original.get()) == FrameRole::Live);
    CHECK(RenderTag::roleFor(replay.get()) == FrameRole::Replay);
    CHECK(RenderTag::roleFor(seed.get()) == FrameRole::ResetSeed);

    CHECK(RenderTag::telemetryFor(original.get()) == telemetry);
    CHECK(RenderTag::telemetryFor(replay.get()) == telemetry);
    CHECK(RenderTag::telemetryFor(seed.get()) == telemetry);

    // Reapplying the same role must not allocate new metadata.
    auto *reference = replay->opaque_ref;

    CHECK(RenderTag::markDerivedRole(
        replay.get(), FrameRole::Replay));

    CHECK(replay->opaque_ref == reference);

    // Changing one derived frame must not affect its siblings.
    CHECK(RenderTag::markDerivedRole(
        replay.get(), FrameRole::ResetSeed));

    CHECK(RenderTag::roleFor(replay.get()) == FrameRole::ResetSeed);
    CHECK(RenderTag::roleFor(original.get()) == FrameRole::Live);
    CHECK(RenderTag::roleFor(seed.get()) == FrameRole::ResetSeed);

    CHECK(telemetry->render.derived_tag_failures.load() == 0);

    return true;
}

static bool test_render_role_propagation()
{
    for (const auto role : {
        FrameRole::Live,
        FrameRole::Replay,
        FrameRole::ResetSeed
    })
    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag tag(telemetry);

        CHECK(tag.available());

        auto frame = make_render_test_frame();

        CHECK(frame != nullptr);
        CHECK(tag.attach(frame.get()) == TagResult::Attached);

        if (role != FrameRole::Live)
            CHECK(RenderTag::markDerivedRole(frame.get(), role));

        TestFrame clone(av_frame_clone(frame.get()));
        auto copy = make_render_test_frame();

        CHECK(clone != nullptr);
        CHECK(copy != nullptr);

        CHECK(av_frame_copy_props(copy.get(), frame.get()) == 0);

        frame.reset();

        CHECK(RenderTag::roleFor(clone.get()) == role);
        CHECK(RenderTag::roleFor(copy.get()) == role);

        CHECK(RenderTag::telemetryFor(clone.get()) == telemetry);
        CHECK(RenderTag::telemetryFor(copy.get()) == telemetry);

        clone.reset();

        CHECK(RenderTag::roleFor(copy.get()) == role);
        CHECK(RenderTag::telemetryFor(copy.get()) == telemetry);

        CHECK(telemetry->render.derived_tag_failures.load() == 0);
    }

    return true;
}

static bool test_render_role_protection()
{
    auto telemetry =
        std::make_shared<GameHub::DecoderTelemetry>();

    RenderTag tag(telemetry);

    CHECK(tag.available());

    auto original = make_render_test_frame();
    auto foreign = make_render_test_frame();
    auto untagged = make_render_test_frame();

    CHECK(original != nullptr);
    CHECK(foreign != nullptr);
    CHECK(untagged != nullptr);

    CHECK(tag.attach(original.get()) == TagResult::Attached);

    foreign->opaque_ref = av_buffer_alloc(1);

    CHECK(foreign->opaque_ref != nullptr);

    auto *foreign_reference = foreign->opaque_ref;
    auto *original_reference = original->opaque_ref;

    for (const auto role : {
        FrameRole::Replay,
        FrameRole::ResetSeed
    })
    {
        CHECK(!RenderTag::markDerivedRole(nullptr, role));

        CHECK(!RenderTag::markDerivedRole(
            untagged.get(), role));

        CHECK(!RenderTag::markDerivedRole(
            foreign.get(), role));

        CHECK(foreign->opaque_ref == foreign_reference);
        CHECK(untagged->opaque_ref == nullptr);
    }

    CHECK(!RenderTag::markDerivedRole(
        original.get(), FrameRole::Unknown));

    CHECK(!RenderTag::markDerivedRole(
        original.get(), FrameRole::Live));

    CHECK(original->opaque_ref == original_reference);

    CHECK(RenderTag::roleFor(original.get()) == FrameRole::Live);
    CHECK(RenderTag::roleFor(foreign.get()) == FrameRole::Unknown);
    CHECK(RenderTag::roleFor(untagged.get()) == FrameRole::Unknown);
    CHECK(RenderTag::roleFor(nullptr) == FrameRole::Unknown);

    CHECK(!RenderTag::telemetryFor(foreign.get()));
    CHECK(!RenderTag::telemetryFor(untagged.get()));

    CHECK(telemetry->render.derived_tag_failures.load() == 0);

    return true;
}

static bool test_render_role_session_lifetime()
{
    for (const auto role : {
        FrameRole::Replay,
        FrameRole::ResetSeed
    })
    {
        std::weak_ptr<GameHub::DecoderTelemetry> weak;
        TestFrame derived(nullptr);

        {
            auto telemetry =
                std::make_shared<GameHub::DecoderTelemetry>();

            weak = telemetry;

            RenderTag tag(telemetry);

            CHECK(tag.available());

            auto original = make_render_test_frame();

            CHECK(original != nullptr);

            CHECK(tag.attach(original.get()) ==
                  TagResult::Attached);

            derived.reset(av_frame_clone(original.get()));

            CHECK(derived != nullptr);

            CHECK(RenderTag::markDerivedRole(
                derived.get(), role));
        }

        CHECK(!weak.expired());
        CHECK(RenderTag::roleFor(derived.get()) == role);

        {
            auto retained = RenderTag::telemetryFor(derived.get());

            CHECK(retained != nullptr);
            CHECK(retained == weak.lock());

            // A new session must remain independent.
            auto next =
                std::make_shared<GameHub::DecoderTelemetry>();

            RenderTag next_tag(next);

            CHECK(next_tag.available());

            auto next_frame = make_render_test_frame();

            CHECK(next_frame != nullptr);

            CHECK(next_tag.attach(next_frame.get()) ==
                  TagResult::Attached);

            CHECK(RenderTag::telemetryFor(next_frame.get()) == next);
            CHECK(RenderTag::telemetryFor(derived.get()) == retained);
            CHECK(retained != next);
        }

        derived.reset();

        CHECK(weak.expired());
    }

    return true;
}

static constexpr FrameRole operation_roles[] = {
    FrameRole::Live,
    FrameRole::Replay,
    FrameRole::ResetSeed
};

static bool test_render_role_event_routing()
{
    for (const auto role : operation_roles)
    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        auto other_session =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag tag(telemetry);

        CHECK(tag.available());

        auto frame = make_render_test_frame();

        CHECK(frame != nullptr);
        CHECK(tag.attach(frame.get()) == TagResult::Attached);

        if (role != FrameRole::Live)
            CHECK(RenderTag::markDerivedRole(frame.get(), role));

        for (const auto counter : render_queue_counters)
        {
            CHECK(GameHub::recordRenderFrameEvent(
                frame.get(), counter));

            CHECK(GameHub::recordRenderFrameEvent(
                frame.get(), counter));
        }

        for (const auto group : operation_roles)
        {
            auto *operations =
                GameHub::renderOperationsForRole(
                    telemetry->render, group);

            auto *other_operations =
                GameHub::renderOperationsForRole(
                    other_session->render, group);

            CHECK(operations != nullptr);
            CHECK(other_operations != nullptr);

            for (const auto counter : render_queue_counters)
            {
                CHECK((operations->*counter).load() ==
                      (group == role ? 2u : 0u));

                CHECK((other_operations->*counter).load() == 0);
            }
        }

        CHECK(GameHub::renderOperationsForRole(
            telemetry->render, FrameRole::Unknown) == nullptr);
    }

    return true;
}

static bool test_render_role_mapping_routing()
{
    constexpr QueueRenderCounter counters[] = {
        &GameHub::RenderOperationStats::queue_map_attempts,
        &GameHub::RenderOperationStats::queue_map_successes,
        &GameHub::RenderOperationStats::queue_map_failures,
        &GameHub::RenderOperationStats::queue_map_no_planes,
        &GameHub::RenderOperationStats::queue_zero_copy_fallback_requests,

        &GameHub::RenderOperationStats::direct_map_attempts,
        &GameHub::RenderOperationStats::direct_map_successes,
        &GameHub::RenderOperationStats::direct_map_failures,
        &GameHub::RenderOperationStats::direct_map_no_planes,
        &GameHub::RenderOperationStats::direct_zero_copy_fallback_requests
    };

    for (const auto role : operation_roles)
    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag tag(telemetry);

        CHECK(tag.available());

        auto frame = make_render_test_frame();

        CHECK(frame != nullptr);
        CHECK(tag.attach(frame.get()) == TagResult::Attached);

        if (role != FrameRole::Live)
            CHECK(RenderTag::markDerivedRole(frame.get(), role));

        auto retained = RenderTag::telemetryFor(frame.get());

        CHECK(retained == telemetry);

        auto *operations =
            GameHub::renderOperationsForRole(
                retained->render,
                RenderTag::roleFor(frame.get()));

        CHECK(operations != nullptr);

        for (const auto path : {
            MappingPath::Queued,
            MappingPath::Direct
        })
        {
            GameHub::recordRenderMappingAttempt(*operations, path);
            GameHub::recordRenderMappingOutcome(
                *operations, path, true, 3);

            GameHub::recordRenderMappingAttempt(*operations, path);
            GameHub::recordRenderMappingOutcome(
                *operations, path, false, 0);

            GameHub::recordRenderMappingFallback(*operations, path);

            GameHub::recordRenderMappingAttempt(*operations, path);
            GameHub::recordRenderMappingOutcome(
                *operations, path, true, 0);
        }

        for (const auto group : operation_roles)
        {
            auto *stats = GameHub::renderOperationsForRole(
                telemetry->render, group);

            CHECK(stats != nullptr);

            for (const auto counter : counters)
            {
                const bool attempt =
                    counter == &GameHub::RenderOperationStats::queue_map_attempts ||
                    counter == &GameHub::RenderOperationStats::direct_map_attempts;

                const std::uint64_t expected =
                    group == role ? (attempt ? 3u : 1u) : 0u;

                CHECK((stats->*counter).load() == expected);
            }

            for (const auto counter : render_queue_counters)
                CHECK((stats->*counter).load() == 0);
        }
    }

    return true;
}

static bool test_render_role_discard_routing()
{
    int owner = 0;

    for (const auto role : operation_roles)
    {
        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        RenderTag tag(telemetry);

        CHECK(tag.available());

        auto frame = make_render_test_frame();

        CHECK(frame != nullptr);
        CHECK(tag.attach(frame.get()) == TagResult::Attached);

        if (role != FrameRole::Live)
            CHECK(RenderTag::markDerivedRole(frame.get(), role));

        for (const auto &test : discard_cases)
        {
            DiscardScope scope(&owner, test.context);

            CHECK(GameHub::recordPlaceboDiscard(
                frame.get(), &owner));
        }

        for (const auto group : operation_roles)
        {
            auto *operations =
                GameHub::renderOperationsForRole(
                    telemetry->render, group);

            CHECK(operations != nullptr);

            for (const auto &test : discard_cases)
            {
                CHECK((operations->*test.counter).load() ==
                      (group == role ? 1u : 0u));
            }

            for (const auto counter : render_queue_counters)
                CHECK((operations->*counter).load() == 0);
        }
    }

    return true;
}


static bool test_session_barrier_cross_thread()
{
    QObject gui_context;
    QThread render_thread;

    auto *render_context = new QObject;
    render_context->moveToThread(&render_thread);

    QObject::connect(
        &render_thread,
        &QThread::finished,
        render_context,
        &QObject::deleteLater);

    QSemaphore release_render;
    std::atomic<bool> render_finished{false};

    bool completion_called = false;
    bool correct_order = false;
    bool correct_thread = false;

    render_thread.start();

    const bool render_accepted = QMetaObject::invokeMethod(
        render_context,
        [&]() {
            if (release_render.tryAcquire(1, 3000))
                render_finished.store(
                    true, std::memory_order_release);
        },
        Qt::QueuedConnection);

    const bool barrier_accepted =
        GameHub::postSessionRenderBarrier(
            render_context,
            &gui_context,
            [&]() {
                completion_called = true;
                correct_order = render_finished.load(
                    std::memory_order_acquire);
                correct_thread =
                    QThread::currentThread() ==
                    gui_context.thread();
            });

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    const bool premature_completion = completion_called;

    release_render.release();

    const bool flushed = QMetaObject::invokeMethod(
        render_context,
        []() {},
        Qt::BlockingQueuedConnection);

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    render_thread.quit();
    render_thread.wait();

    CHECK(render_accepted);
    CHECK(barrier_accepted);
    CHECK(flushed);
    CHECK(!premature_completion);
    CHECK(completion_called);
    CHECK(correct_order);
    CHECK(correct_thread);

    return true;
}

static bool test_session_barrier_same_thread()
{
    QObject render_context;
    QObject gui_context;

    bool render_finished = false;
    bool completion_called = false;
    bool correct_order = false;

    CHECK(QMetaObject::invokeMethod(
        &render_context,
        [&]() { render_finished = true; },
        Qt::QueuedConnection));

    CHECK(GameHub::postSessionRenderBarrier(
        &render_context,
        &gui_context,
        [&]() {
            completion_called = true;
            correct_order = render_finished;
        }));

    CHECK(!completion_called);

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(!completion_called);

    QCoreApplication::sendPostedEvents(
        &render_context, QEvent::MetaCall);

    CHECK(render_finished);
    CHECK(!completion_called);

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(completion_called);
    CHECK(correct_order);

    return true;
}


static bool test_session_transition_state()
{
    GameHub::SessionTransitionState state;

    CHECK(!state.ready());
    CHECK(!state.acknowledge(0));
    CHECK(!state.finish(0));

    const auto generation = state.begin();

    CHECK(!state.ready());
    CHECK(!state.finish(generation));
    CHECK(state.acknowledge(generation));
    CHECK(state.ready());
    CHECK(!state.acknowledge(generation));
    CHECK(state.finish(generation));
    CHECK(!state.ready());
    CHECK(!state.finish(generation));
    CHECK(!state.acknowledge(generation));

    return true;
}

static bool test_session_transition_superseded_completion()
{
    GameHub::SessionTransitionState state;

    const auto first = state.begin();

    CHECK(state.acknowledge(first));
    CHECK(state.ready());

    // A newer transition starts before cleanup finishes.
    const auto second = state.begin();

    CHECK(first != second);
    CHECK(!state.ready());
    CHECK(!state.finish(first));
    CHECK(!state.acknowledge(first));
    CHECK(state.currentGeneration() == second);

    CHECK(state.acknowledge(second));
    CHECK(state.ready());

    CHECK(!state.finish(first));
    CHECK(state.ready());

    CHECK(state.finish(second));
    CHECK(!state.ready());

    return true;
}

static bool test_session_transition_overlapping_barriers()
{
    QObject render_context;
    QObject gui_context;

    GameHub::SessionTransitionState state;

    unsigned accepted = 0;
    unsigned rejected = 0;

    const auto first = state.begin();

    CHECK(GameHub::postSessionRenderBarrier(
        &render_context,
        &gui_context,
        [&, first]() {
            if (state.acknowledge(first))
                accepted++;
            else
                rejected++;
        }));

    const auto second = state.begin();

    CHECK(GameHub::postSessionRenderBarrier(
        &render_context,
        &gui_context,
        [&, second]() {
            if (state.acknowledge(second))
                accepted++;
            else
                rejected++;
        }));

    CHECK(!state.ready());
    CHECK(accepted == 0);
    CHECK(rejected == 0);

    QCoreApplication::sendPostedEvents(
        &render_context, QEvent::MetaCall);

    CHECK(!state.ready());

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(accepted == 1);
    CHECK(rejected == 1);
    CHECK(state.ready());

    CHECK(!state.finish(first));
    CHECK(state.finish(second));

    return true;
}


static bool test_session_barrier_render_destroyed()
{
    QObject gui_context;
    auto render_context = std::make_unique<QObject>();

    bool completion_called = false;

    auto payload = std::make_shared<int>(42);
    std::weak_ptr<int> lifetime = payload;

    CHECK(GameHub::postSessionRenderBarrier(
        render_context.get(),
        &gui_context,
        [&, payload]() {
            completion_called = true;
        }));

    payload.reset();

    CHECK(!lifetime.expired());

    // Destroy the render context before it forwards the barrier.
    render_context.reset();

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(!completion_called);
    CHECK(lifetime.expired());

    return true;
}

static bool test_session_barrier_gui_destroyed_after_forward()
{
    QObject render_context;
    auto gui_context = std::make_unique<QObject>();

    bool completion_called = false;

    auto payload = std::make_shared<int>(42);
    std::weak_ptr<int> lifetime = payload;

    CHECK(GameHub::postSessionRenderBarrier(
        &render_context,
        gui_context.get(),
        [&, payload]() {
            completion_called = true;
        }));

    payload.reset();

    // Forward the notification, but do not execute it yet.
    QCoreApplication::sendPostedEvents(
        &render_context, QEvent::MetaCall);

    CHECK(!completion_called);
    CHECK(!lifetime.expired());

    // Destroy the target before the application notification.
    gui_context.reset();

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(!completion_called);
    CHECK(lifetime.expired());

    return true;
}

static bool test_session_barrier_invalid_arguments()
{
    QObject render_context;
    QObject gui_context;

    bool completion_called = false;

    auto completion = [&]() {
        completion_called = true;
    };

    CHECK(!GameHub::postSessionRenderBarrier(
        nullptr,
        &gui_context,
        completion));

    CHECK(!GameHub::postSessionRenderBarrier(
        &render_context,
        nullptr,
        completion));

    CHECK(!GameHub::postSessionRenderBarrier(
        &render_context,
        &gui_context,
        {}));

    QCoreApplication::sendPostedEvents(
        &render_context, QEvent::MetaCall);

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(!completion_called);

    return true;
}


static bool test_session_barrier_gui_destroyed_before_forward()
{
    QObject render_context;
    auto gui_context = std::make_unique<QObject>();

    bool completion_called = false;

    auto payload = std::make_shared<int>(42);
    std::weak_ptr<int> lifetime = payload;

    CHECK(GameHub::postSessionRenderBarrier(
        &render_context,
        gui_context.get(),
        [&, payload]() {
            completion_called = true;
        }));

    payload.reset();
    gui_context.reset();

    QCoreApplication::sendPostedEvents(
        &render_context, QEvent::MetaCall);

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    CHECK(!completion_called);
    CHECK(lifetime.expired());

    return true;
}

static bool test_session_barrier_cross_thread_gui_destroyed()
{
    QThread render_thread;

    auto *render_context = new QObject;
    render_context->moveToThread(&render_thread);

    QObject::connect(
        &render_thread,
        &QThread::finished,
        render_context,
        &QObject::deleteLater);

    auto gui_context = std::make_unique<QObject>();

    bool completion_called = false;

    auto payload = std::make_shared<int>(42);
    std::weak_ptr<int> lifetime = payload;

    // Queue the barrier before starting the render worker.
    const bool accepted = GameHub::postSessionRenderBarrier(
        render_context,
        gui_context.get(),
        [&, payload]() {
            completion_called = true;
        });

    payload.reset();

    // The target is destroyed before forwarding can occur.
    gui_context.reset();

    render_thread.start();

    const bool flushed = QMetaObject::invokeMethod(
        render_context,
        []() {},
        Qt::BlockingQueuedConnection);

    QCoreApplication::sendPostedEvents(
        QCoreApplication::instance(), QEvent::MetaCall);

    render_thread.quit();
    render_thread.wait();

    CHECK(accepted);
    CHECK(flushed);
    CHECK(!completion_called);
    CHECK(lifetime.expired());

    return true;
}


static bool test_stored_frame_transfer_success()
{
    auto input = make_render_test_frame();
    CHECK(input != nullptr);

    AVFrame *frame = input.release();
    AVFrame *received = nullptr;

    bool metadata_valid = false;

    const bool stored = GameHub::transferStoredFrameToPending(
        frame, 1.5, 0.025f,
        [&](ChiakiFfmpegFrame &deferred) {
            metadata_valid =
                deferred.pts == 1.5 &&
                deferred.duration == 0.025f &&
                !deferred.recovered;

            received = deferred.frame;
            deferred.frame = nullptr;
            return true;
        });

    const bool valid =
        stored && !frame && received && metadata_valid;

    av_frame_free(&received);
    av_frame_free(&frame);

    CHECK(valid);

    return true;
}

static bool test_stored_frame_rejection_cleanup()
{
    for (const bool consumed : {false, true})
    {
        auto input = make_render_test_frame();
        CHECK(input != nullptr);
        CHECK(input->buf[0] != nullptr);

        AVBufferRef *buffer = av_buffer_ref(input->buf[0]);
        CHECK(buffer != nullptr);

        const int initial_refs = av_buffer_get_ref_count(buffer);

        AVFrame *frame = input.release();

        const bool stored = GameHub::transferStoredFrameToPending(
            frame, 1.5, 0.025f,
            [consumed](ChiakiFfmpegFrame &deferred) {
                if (consumed)
                    av_frame_free(&deferred.frame);

                return false;
            });

        const bool released =
            av_buffer_get_ref_count(buffer) == initial_refs - 1;

        const bool valid = !stored && !frame && released;

        av_buffer_unref(&buffer);
        av_frame_free(&frame);

        CHECK(valid);
    }

    return true;
}

static bool test_stored_frame_deferral_policy()
{
    for (const bool warmup : {false, true})
    {
        for (const bool busy : {false, true})
        {
            CHECK(
                GameHub::shouldDeferStoredFrame(
                    1, 3, warmup, busy)
                == (warmup && busy));

            CHECK(GameHub::shouldDeferStoredFrame(
                3, 3, warmup, busy));

            CHECK(GameHub::shouldDeferStoredFrame(
                4, 3, warmup, busy));
        }
    }

    return true;
}


struct FrameDeliveryTestBackend : QObject
{
    QAtomicInteger<quint64> generation{0};
};

static bool test_frame_delivery_generation_guard()
{
    auto backend = std::make_unique<FrameDeliveryTestBackend>();

    QPointer<FrameDeliveryTestBackend> guarded(backend.get());

    const quint64 first = backend->generation.loadAcquire();

    CHECK(GameHub::isCurrentFrameDelivery(
        guarded,
        &FrameDeliveryTestBackend::generation,
        first));

    backend->generation.fetchAndAddOrdered(1);

    CHECK(!GameHub::isCurrentFrameDelivery(
        guarded,
        &FrameDeliveryTestBackend::generation,
        first));

    const quint64 second = backend->generation.loadAcquire();

    CHECK(GameHub::isCurrentFrameDelivery(
        guarded,
        &FrameDeliveryTestBackend::generation,
        second));

    backend.reset();

    CHECK(!GameHub::isCurrentFrameDelivery(
        guarded,
        &FrameDeliveryTestBackend::generation,
        second));

    return true;
}

static bool test_frame_delivery_queued_generation_guard()
{
    enum class Scenario
    {
        Current,
        StaleBeforeDelivery,
        DestroyedBeforeDelivery,
        InvalidatedDuringReveal
    };

    for (const auto scenario : {
        Scenario::Current,
        Scenario::StaleBeforeDelivery,
        Scenario::DestroyedBeforeDelivery,
        Scenario::InvalidatedDuringReveal})
    {
        QObject context;

        auto backend =
            std::make_unique<FrameDeliveryTestBackend>();

        QPointer<FrameDeliveryTestBackend> guarded(
            backend.get());

        const quint64 generation =
            backend->generation.loadAcquire();

        auto telemetry =
            std::make_shared<GameHub::DecoderTelemetry>();

        auto input = make_render_test_frame();

        CHECK(input != nullptr);
        CHECK(input->buf[0] != nullptr);

        AVBufferRef *buffer =
            av_buffer_ref(input->buf[0]);

        CHECK(buffer != nullptr);

        const int initial_refs =
            av_buffer_get_ref_count(buffer);

        ChiakiFfmpegFrame source_frame{};
        source_frame.frame = input.release();

        auto owned = std::make_shared<GameHub::OwnedFrame>(
            source_frame, telemetry);

        bool delivered = false;
        bool rejected = false;

        const bool accepted = QMetaObject::invokeMethod(
            &context,
            [&, owned, guarded, generation]() {
                owned->lifecycle.beginCallback();

                auto current = [&]() {
                    return GameHub::isCurrentFrameDelivery(
                        guarded,
                        &FrameDeliveryTestBackend::generation,
                        generation);
                };

                if (!current()) {
                    rejected = true;
                    telemetry->handoff.stale_dispatch_frames.add();
                    return;
                }

                // Simulate synchronous session invalidation
                // during the managed reveal signal.
                if (scenario == Scenario::InvalidatedDuringReveal)
                    backend->generation.fetchAndAddOrdered(1);

                if (!current()) {
                    rejected = true;
                    telemetry->handoff.stale_dispatch_frames.add();
                    return;
                }

                auto delivery = owned->take();

                delivered = delivery.frame != nullptr;

                telemetry->handoff.present_calls.add();

                av_frame_free(&delivery.frame);
            },
            Qt::QueuedConnection);

        owned->lifecycle.recordDispatchResult(accepted);
        owned.reset();

        if (scenario == Scenario::StaleBeforeDelivery)
            backend->generation.fetchAndAddOrdered(1);

        if (scenario == Scenario::DestroyedBeforeDelivery)
            backend.reset();

        QCoreApplication::sendPostedEvents(
            &context, QEvent::MetaCall);

        const bool expected_delivery =
            scenario == Scenario::Current;

        const bool released =
            av_buffer_get_ref_count(buffer) ==
            initial_refs - 1;

        av_buffer_unref(&buffer);

        CHECK(accepted);
        CHECK(delivered == expected_delivery);
        CHECK(rejected == !expected_delivery);
        CHECK(released);

        CHECK(telemetry->handoff.present_calls.load() ==
              (expected_delivery ? 1u : 0u));

        CHECK(telemetry->handoff.stale_dispatch_frames.load() ==
              (expected_delivery ? 0u : 1u));
    }

    return true;
}


static bool test_session_transition_recovery_once()
{
    GameHub::SessionTransitionState state;

    CHECK(!state.requestRecovery(0));

    const auto generation = state.begin();

    CHECK(state.requestRecovery(generation));
    CHECK(!state.requestRecovery(generation));

    // Recovery must not acknowledge or finish the barrier.
    CHECK(!state.ready());
    CHECK(!state.finish(generation));

    // Only a genuine barrier can authorize completion.
    CHECK(state.acknowledge(generation));
    CHECK(state.ready());
    CHECK(state.finish(generation));

    CHECK(!state.requestRecovery(generation));

    return true;
}

static bool test_session_transition_recovery_isolation()
{
    GameHub::SessionTransitionState state;

    const auto first = state.begin();

    CHECK(state.requestRecovery(first));

    const auto second = state.begin();

    CHECK(first != second);
    CHECK(!state.requestRecovery(first));
    CHECK(!state.acknowledge(first));
    CHECK(!state.finish(first));

    CHECK(state.requestRecovery(second));
    CHECK(!state.requestRecovery(second));

    CHECK(!state.ready());

    CHECK(state.acknowledge(second));
    CHECK(state.finish(second));

    const auto third = state.begin();

    CHECK(state.acknowledge(third));
    CHECK(state.finish(third));

    // A delayed watchdog must ignore a completed transition.
    CHECK(!state.requestRecovery(third));

    return true;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const struct
    {
        const char *name;
        DispatchScenario scenario;
    } cases[] = {
        {
            "Qt remove accepted invocation",
            DispatchScenario::RemoveAfterAcceptance
        },
        {
            "Qt remove invocation before acceptance is recorded",
            DispatchScenario::RemoveBeforeAcceptance
        },
        {
            "Qt context destruction",
            DispatchScenario::DestroyContext
        },
        {
            "Qt normal frame delivery",
            DispatchScenario::ExecuteAfterAcceptance
        },
        {
            "Qt delivery before acceptance is recorded",
            DispatchScenario::ExecuteBeforeAcceptance
        }
    };

    unsigned passed = 0;
    unsigned total = 0;

    for (const auto &entry : cases)
    {
        const bool ok = test_dispatch(entry.scenario);

        std::printf(
            "%s: %s\n",
            ok ? "PASS" : "FAIL",
            entry.name);

        total++;

        if (ok)
            passed++;
    }

    const struct
    {
        const char *name;
        bool (*test)();
    } tag_cases[] = {
        {
            "render tag attachment",
            test_render_tag_attachment
        },
        {
            "render tag foreign metadata",
            test_render_tag_foreign_metadata
        },
        {
            "render tag clone and copy",
            test_render_tag_clone_and_copy
        },
        {
            "render tag session lifetime",
            test_render_tag_session_lifetime
        },
        {
            "render tag session isolation",
            test_render_tag_session_isolation
        },
        {
            "render tag attachment counters",
            test_render_tag_attachment_counters
        },
        {
            "render frame event attribution",
            test_render_frame_event_attribution
        },
        {
            "render queue counter isolation",
            test_render_queue_counter_isolation
        },
        {
            "render queue excluded frames",
            test_render_queue_excluded_frames
        },
        {
            "render queue counter saturation",
            test_render_queue_counter_saturation
        },
        {
            "render mapping outcomes",
            test_render_mapping_outcomes
        },
        {
            "render mapping session isolation",
            test_render_mapping_session_isolation
        },
        {
            "render mapping saturation",
            test_render_mapping_saturation
        },
        {
            "placebo discard classification",
            test_placebo_discard_classification
        },
        {
            "placebo discard nested contexts",
            test_placebo_discard_nested_contexts
        },
        {
            "placebo discard thread isolation",
            test_placebo_discard_thread_isolation
        },
        {
            "placebo discard excluded frames",
            test_placebo_discard_excluded_frames
        },
        {
            "placebo discard saturation",
            test_placebo_discard_saturation
        },
        {
            "render role isolation",
            test_render_role_isolation
        },
        {
            "render role propagation",
            test_render_role_propagation
        },
        {
            "render role protection",
            test_render_role_protection
        },
        {
            "render role session lifetime",
            test_render_role_session_lifetime
        },
        {
            "render role event routing",
            test_render_role_event_routing
        },
        {
            "render role mapping routing",
            test_render_role_mapping_routing
        },
        {
            "render role discard routing",
            test_render_role_discard_routing
        },
        {
            "session barrier cross-thread ordering",
            test_session_barrier_cross_thread
        },
        {
            "session barrier same-thread ordering",
            test_session_barrier_same_thread
        },
        {
            "session transition state lifecycle",
            test_session_transition_state
        },
        {
            "session transition superseded completion",
            test_session_transition_superseded_completion
        },
        {
            "session transition overlapping barriers",
            test_session_transition_overlapping_barriers
        },
        {
            "session barrier render context destruction",
            test_session_barrier_render_destroyed
        },
        {
            "session barrier GUI context destruction after forwarding",
            test_session_barrier_gui_destroyed_after_forward
        },
        {
            "session barrier invalid arguments",
            test_session_barrier_invalid_arguments
        },
        {
            "session barrier GUI destroyed before forwarding",
            test_session_barrier_gui_destroyed_before_forward
        },
        {
            "session barrier cross-thread GUI destruction",
            test_session_barrier_cross_thread_gui_destroyed
        },
        {
            "stored frame ownership transfer",
            test_stored_frame_transfer_success
        },
        {
            "stored frame rejection cleanup",
            test_stored_frame_rejection_cleanup
        },
        {
            "stored frame deferral policy",
            test_stored_frame_deferral_policy
        },
        {
            "frame delivery generation guard",
            test_frame_delivery_generation_guard
        },
        {
            "queued frame delivery generation guard",
            test_frame_delivery_queued_generation_guard
        },
        {
            "session transition recovery once",
            test_session_transition_recovery_once
        },
        {
            "session transition recovery isolation",
            test_session_transition_recovery_isolation
        }
    };

    for (const auto &entry : tag_cases)
    {
        const bool ok = entry.test();

        std::printf(
            "%s: %s\n",
            ok ? "PASS" : "FAIL",
            entry.name);

        total++;

        if (ok)
            passed++;
    }

    std::printf(
        "%u/%u Qt and FFmpeg integration scenarios passed\n",
        passed, total);

    return passed == total ? 0 : 1;
}
