// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "../src/gamehub_telemetry_json.h"
#include <QJsonDocument>
#include <cstdio>
#include <cstdlib>
#include <limits>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr, "CHECK failed at %d: %s\n", __LINE__, #x); std::abort(); } } while(0)
using namespace GameHub;
int main()
{
    {
        PresentationTelemetry p;
        p.reset(true);
        auto s = telemetryJson(p.snapshot().value());
        CHECK(s.value("last_completion_us").isNull());
        CHECK(s.value("timing").toObject().value("swap").isNull());
        p.completion(PresentationKind::DirectNewMapping, false, 100, 200, 500, 16667);
        p.completion(PresentationKind::DirectRetainedMapping, true, 1000, 2000, 55000, 16667);
        s = telemetryJson(p.snapshot().value());
        CHECK(s.value("immediate_completions").toString() == "1");
        CHECK(s.value("deferred_completions").toString() == "1");
        CHECK(s.value("direct_new_mapping").toString() == "1");
        CHECK(s.value("direct_retained_mapping").toString() == "1");
        CHECK(s.value("last_completion_us").toString() == "55000");
        CHECK(s.value("target_interval_us").toString() == "16667");
        auto interval = s.value("timing").toObject().value("completion_interval").toObject();
        CHECK(interval.value("samples").toString() == "1");
        CHECK(interval.value("sum_us").toString() == "54500");
        CHECK(interval.value("over_50ms").toString() == "1");
        CHECK(s.value("timing").toObject().value("fresh_direct_interval").isNull());
        PresentationTiming big; big.add(UINT64_MAX);
        CHECK(presentationTimingJson(big).toObject().value("sum_us").toString() == "18446744073709551615");
        CHECK(QJsonDocument(telemetryEnvelope(QJsonObject{{"presentation", s}})).toJson(QJsonDocument::Compact).size() < 64 * 1024);
    }
    {
        DeliveryWindowSnapshot v{};
        v.start_us = 1;
        v.end_us = 2;
        v.min_interval_us = 3;
        v.max_interval_us = 4;
        v.sum_interval_us = 5;
        v.samples = 6;
        v.lost_samples = 7;
        v.recovered_samples = 8;
        auto o = telemetryJson(v);
        CHECK(o.size() == 8);
        CHECK(o.value("start_us").toString() == "1");
        CHECK(o.value("end_us").toString() == "2");
        CHECK(o.value("min_interval_us").toString() == "3");
        CHECK(o.value("max_interval_us").toString() == "4");
        CHECK(o.value("sum_interval_us").toString() == "5");
        CHECK(o.value("samples").toInt() == 6);
        CHECK(o.value("lost_samples").toString() == "7");
        CHECK(o.value("recovered_samples").toString() == "8");
    }
    {
        PtsWindowSnapshot v{};
        v.start_us = 1;
        v.end_us = 2;
        v.min_interval_us = 3;
        v.max_interval_us = 4;
        v.sum_interval_us = 5;
        v.min_duration_us = 6;
        v.max_duration_us = 7;
        v.sum_duration_us = 8;
        v.samples = 9;
        v.duration_samples = 10;
        auto o = telemetryJson(v);
        CHECK(o.size() == 10);
        CHECK(o.value("start_us").toString() == "1");
        CHECK(o.value("end_us").toString() == "2");
        CHECK(o.value("min_interval_us").toString() == "3");
        CHECK(o.value("max_interval_us").toString() == "4");
        CHECK(o.value("sum_interval_us").toString() == "5");
        CHECK(o.value("min_duration_us").toString() == "6");
        CHECK(o.value("max_duration_us").toString() == "7");
        CHECK(o.value("sum_duration_us").toString() == "8");
        CHECK(o.value("samples").toInt() == 9);
        CHECK(o.value("duration_samples").toInt() == 10);
    }
    {
        FramePreparationStats v{};
        v.software_ready = 1;
        v.direct_ready = 2;
        v.transfer_ready = 3;
        v.missing_frame = 4;
        v.invalid_format = 5;
        v.software_missing_planes = 6;
        v.direct_missing_planes = 7;
        v.transfer_missing_planes = 8;
        v.transfer_allocation_failures = 9;
        v.transfer_failures = 10;
        auto o = telemetryJson(v);
        CHECK(o.size() == 10);
        CHECK(o.value("software_ready").toString() == "1");
        CHECK(o.value("direct_ready").toString() == "2");
        CHECK(o.value("transfer_ready").toString() == "3");
        CHECK(o.value("missing_frame").toString() == "4");
        CHECK(o.value("invalid_format").toString() == "5");
        CHECK(o.value("software_missing_planes").toString() == "6");
        CHECK(o.value("direct_missing_planes").toString() == "7");
        CHECK(o.value("transfer_missing_planes").toString() == "8");
        CHECK(o.value("transfer_allocation_failures").toString() == "9");
        CHECK(o.value("transfer_failures").toString() == "10");
    }
    {
        FrameHandoffSnapshot v{};
        v.missing_decoder_callbacks = 1;
        v.empty_pulls = 2;
        v.empty_pull_legacy_lost_frames = 3;
        v.empty_pull_negative_loss_reports = 4;
        v.dispatch_attempts = 5;
        v.dispatch_accepted = 6;
        v.dispatch_rejected = 7;
        v.present_calls = 8;
        v.stale_frame_callbacks = 9;
        v.stale_dispatch_frames = 10;
        v.reveal_refused_frames = 11;
        v.dispatch_discarded_before_execution = 12;
        auto o = telemetryJson(v);
        CHECK(o.size() == 12);
        CHECK(o.value("missing_decoder_callbacks").toString() == "1");
        CHECK(o.value("empty_pulls").toString() == "2");
        CHECK(o.value("empty_pull_legacy_lost_frames").toString() == "3");
        CHECK(o.value("empty_pull_negative_loss_reports").toString() == "4");
        CHECK(o.value("dispatch_attempts").toString() == "5");
        CHECK(o.value("dispatch_accepted").toString() == "6");
        CHECK(o.value("dispatch_rejected").toString() == "7");
        CHECK(o.value("present_calls").toString() == "8");
        CHECK(o.value("stale_frame_callbacks").toString() == "9");
        CHECK(o.value("stale_dispatch_frames").toString() == "10");
        CHECK(o.value("reveal_refused_frames").toString() == "11");
        CHECK(o.value("dispatch_discarded_before_execution").toString() == "12");
    }
    {
        RenderOperationSnapshot v{};
        v.direct_pending_replaced = 1;
        v.pending_stale_dropped = 2;
        v.pending_stale_rejected = 3;
        v.pending_overflow_dropped = 4;
        v.pending_overflow_replaced = 5;
        v.pending_overflow_evicted = 6;
        v.pending_rollback_pruned = 7;
        v.stored_stale_dropped = 8;
        v.session_transition_rejected = 9;
        v.queue_map_attempts = 10;
        v.queue_map_successes = 11;
        v.queue_map_failures = 12;
        v.queue_map_no_planes = 13;
        v.queue_zero_copy_fallback_requests = 14;
        v.direct_map_attempts = 15;
        v.direct_map_successes = 16;
        v.direct_map_failures = 17;
        v.direct_map_no_planes = 18;
        v.direct_zero_copy_fallback_requests = 19;
        v.queue_discard_update = 20;
        v.queue_discard_timeline_reset = 21;
        v.queue_discard_requested_reset = 22;
        v.queue_discard_session_reset = 23;
        v.queue_discard_destroy = 24;
        v.queue_discard_unclassified = 25;
        auto o = telemetryJson(v);
        CHECK(o.size() == 25);
        CHECK(o.value("direct_pending_replaced").toString() == "1");
        CHECK(o.value("pending_stale_dropped").toString() == "2");
        CHECK(o.value("pending_stale_rejected").toString() == "3");
        CHECK(o.value("pending_overflow_dropped").toString() == "4");
        CHECK(o.value("pending_overflow_replaced").toString() == "5");
        CHECK(o.value("pending_overflow_evicted").toString() == "6");
        CHECK(o.value("pending_rollback_pruned").toString() == "7");
        CHECK(o.value("stored_stale_dropped").toString() == "8");
        CHECK(o.value("session_transition_rejected").toString() == "9");
        CHECK(o.value("queue_map_attempts").toString() == "10");
        CHECK(o.value("queue_map_successes").toString() == "11");
        CHECK(o.value("queue_map_failures").toString() == "12");
        CHECK(o.value("queue_map_no_planes").toString() == "13");
        CHECK(o.value("queue_zero_copy_fallback_requests").toString() == "14");
        CHECK(o.value("direct_map_attempts").toString() == "15");
        CHECK(o.value("direct_map_successes").toString() == "16");
        CHECK(o.value("direct_map_failures").toString() == "17");
        CHECK(o.value("direct_map_no_planes").toString() == "18");
        CHECK(o.value("direct_zero_copy_fallback_requests").toString() == "19");
        CHECK(o.value("queue_discard_update").toString() == "20");
        CHECK(o.value("queue_discard_timeline_reset").toString() == "21");
        CHECK(o.value("queue_discard_requested_reset").toString() == "22");
        CHECK(o.value("queue_discard_session_reset").toString() == "23");
        CHECK(o.value("queue_discard_destroy").toString() == "24");
        CHECK(o.value("queue_discard_unclassified").toString() == "25");
    }
    {
        GameHubVideoReconstructionStats v{};
        v.complete_without_fec = 1;
        v.fec_recovered = 2;
        v.fec_failed = 3;
        v.flush_failed = 4;
        auto o = telemetryJson(v);
        CHECK(o.size() == 4);
        CHECK(o.value("complete_without_fec").toString() == "1");
        CHECK(o.value("fec_recovered").toString() == "2");
        CHECK(o.value("fec_failed").toString() == "3");
        CHECK(o.value("flush_failed").toString() == "4");
    }
    {
        GameHubVideoReferenceStats v{};
        v.reference_replaced = 1;
        v.reference_rejected = 2;
        auto o = telemetryJson(v);
        CHECK(o.size() == 2);
        CHECK(o.value("reference_replaced").toString() == "1");
        CHECK(o.value("reference_rejected").toString() == "2");
    }
    {
        GameHubVideoIdrStats v{};
        v.idr_wait_entries = 1;
        v.idr_wait_exits = 2;
        v.idr_wait_frames_skipped = 3;
        v.idr_initial_requests = 4;
        v.idr_retry_requests = 5;
        v.idr_request_failures = 6;
        auto o = telemetryJson(v);
        CHECK(o.size() == 6);
        CHECK(o.value("idr_wait_entries").toString() == "1");
        CHECK(o.value("idr_wait_exits").toString() == "2");
        CHECK(o.value("idr_wait_frames_skipped").toString() == "3");
        CHECK(o.value("idr_initial_requests").toString() == "4");
        CHECK(o.value("idr_retry_requests").toString() == "5");
        CHECK(o.value("idr_request_failures").toString() == "6");
    }
    {
        GameHubPacketTelemetry v{};
        v.generation_received_total = 1;
        v.generation_lost_total = 2;
        v.sequence_received_total = 3;
        v.completed_windows = 4;
        v.legacy_window_received = 5;
        v.legacy_window_lost = 6;
        auto o = telemetryJson(v);
        CHECK(o.size() == 6);
        CHECK(o.value("generation_received_total").toString() == "1");
        CHECK(o.value("generation_lost_total").toString() == "2");
        CHECK(o.value("sequence_received_total").toString() == "3");
        CHECK(o.value("completed_windows").toString() == "4");
        CHECK(o.value("legacy_window_received").toString() == "5");
        CHECK(o.value("legacy_window_lost").toString() == "6");
    }
    {
        GameHubFfmpegDecoderStats v{};
        v.buffer_frames_dropped = 1;
        v.latest_frame_dropped = 2;
        v.upstream_reported_lost_frames = 3;
        v.upstream_negative_loss_reports = 4;
        v.send_errors = 5;
        v.receive_errors = 6;
        v.send_eof = 7;
        v.receive_eof = 8;
        v.packet_allocation_failures = 9;
        v.frame_allocation_failures = 10;
        v.buffer_drain_eagain = 11;
        auto o = telemetryJson(v);
        CHECK(o.size() == 11);
        CHECK(o.value("buffer_frames_dropped").toString() == "1");
        CHECK(o.value("latest_frame_dropped").toString() == "2");
        CHECK(o.value("upstream_reported_lost_frames").toString() == "3");
        CHECK(o.value("upstream_negative_loss_reports").toString() == "4");
        CHECK(o.value("send_errors").toString() == "5");
        CHECK(o.value("receive_errors").toString() == "6");
        CHECK(o.value("send_eof").toString() == "7");
        CHECK(o.value("receive_eof").toString() == "8");
        CHECK(o.value("packet_allocation_failures").toString() == "9");
        CHECK(o.value("frame_allocation_failures").toString() == "10");
        CHECK(o.value("buffer_drain_eagain").toString() == "11");
    }
    CHECK(telemetryUnsigned(UINT64_MAX).toString() == "18446744073709551615");
    CHECK(telemetrySigned(INT64_MIN).toString() == "-9223372036854775808");
    PipelineTelemetrySnapshot graphics{};
    CHECK(telemetryJson(graphics).value("worker").isNull());
    graphics.worker = WorkerTelemetrySnapshot{};
    auto worker = telemetryJson(graphics).value("worker").toObject();
    CHECK(worker.value("delivery").isNull() && worker.value("pts").isNull());
    graphics.worker->delivery = DeliveryWindowSnapshot{};
    graphics.worker->pts = PtsWindowSnapshot{};
    CHECK(telemetryJson(graphics).value("worker").toObject().value("delivery").isObject());
    CHECK(telemetryJson(graphics).value("worker").toObject().value("pts").isObject());
    graphics.render.replay.direct_map_attempts = 7;
    graphics.render.reset_seed.direct_map_attempts = 9;
    graphics.render.tag_attached = UINT64_MAX;
    auto render = telemetryJson(graphics.render);
    CHECK(render.value("direct_map_attempts").toString() == "0");
    CHECK(render.value("replay").toObject().value("direct_map_attempts").toString() == "7");
    CHECK(render.value("reset_seed").toObject().value("direct_map_attempts").toString() == "9");
    CHECK(render.value("tag_attached").toString() == "18446744073709551615");
    GameHubStreamTelemetry stream{};
    auto s = telemetryJson(stream);
    CHECK(s.value("video").isNull() && s.value("video_final").isNull());
    CHECK(s.value("packets").isNull() && s.value("measured_bitrate_mbps").isNull());
    stream.video_available = stream.video_final = stream.packets_available = stream.bitrate_available = true;
    stream.video.waiting_for_idr = true;
    stream.video.legacy_frames_lost = -3;
    stream.measured_bitrate_mbps = 17.5;
    s = telemetryJson(stream);
    CHECK(s.value("video_final").toBool());
    CHECK(s.value("video").toObject().value("waiting_for_idr").toBool());
    CHECK(s.value("video").toObject().value("legacy_frames_lost").toInt() == -3);
    CHECK(s.value("measured_bitrate_mbps").toDouble() == 17.5);
    stream.measured_bitrate_mbps = std::numeric_limits<double>::infinity();
    CHECK(telemetryJson(stream).value("measured_bitrate_mbps").isNull());
    CHECK(telemetryEnvelope().value("sample").isNull());
    auto payload = telemetryEnvelope(QJsonObject{{"graphics", telemetryJson(graphics)}, {"stream", s}});
    CHECK(QJsonDocument(payload).toJson(QJsonDocument::Compact).size() < 64 * 1024);
    std::puts("[PASS] Telemetry JSON field mapping, precision, availability and response size");
}
