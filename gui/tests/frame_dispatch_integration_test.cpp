// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "../src/gamehub_owned_frame.h"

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

    std::printf(
        "%u/%u Qt frame dispatch scenarios passed\n",
        passed, total);

    return passed == total ? 0 : 1;
}
