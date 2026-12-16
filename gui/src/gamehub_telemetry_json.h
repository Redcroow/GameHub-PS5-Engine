// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once
#include "gamehub_decoder_telemetry.h"
#include "../include/gamehub_presentation_telemetry.h"
#include <chiaki/streamconnection.h>
#include <chiaki/ffmpegdecoder.h>
#include <QJsonObject>
#include <QString>
#include <cmath>

namespace GameHub {
// Decimal strings preserve every bit across Qt JSON and JavaScript.
inline QJsonValue telemetryUnsigned(uint64_t value)
{
    return QString::number(static_cast<qulonglong>(value));
}
inline QJsonValue telemetrySigned(int64_t value)
{
    return QString::number(static_cast<qlonglong>(value));
}
inline QJsonValue telemetryNull() { return QJsonValue(QJsonValue::Null); }

inline QJsonObject telemetryJson(const DeliveryWindowSnapshot &s)
{
    return {
        {"start_us", telemetrySigned(s.start_us)},
        {"end_us", telemetrySigned(s.end_us)},
        {"min_interval_us", telemetrySigned(s.min_interval_us)},
        {"max_interval_us", telemetrySigned(s.max_interval_us)},
        {"sum_interval_us", telemetrySigned(s.sum_interval_us)},
        {"samples", s.samples},
        {"lost_samples", telemetrySigned(s.lost_samples)},
        {"recovered_samples", telemetrySigned(s.recovered_samples)}
    };
}

inline QJsonObject telemetryJson(const PtsWindowSnapshot &s)
{
    return {
        {"start_us", telemetrySigned(s.start_us)},
        {"end_us", telemetrySigned(s.end_us)},
        {"min_interval_us", telemetrySigned(s.min_interval_us)},
        {"max_interval_us", telemetrySigned(s.max_interval_us)},
        {"sum_interval_us", telemetrySigned(s.sum_interval_us)},
        {"min_duration_us", telemetrySigned(s.min_duration_us)},
        {"max_duration_us", telemetrySigned(s.max_duration_us)},
        {"sum_duration_us", telemetrySigned(s.sum_duration_us)},
        {"samples", s.samples},
        {"duration_samples", s.duration_samples}
    };
}

inline QJsonObject telemetryJson(const FramePreparationStats &s)
{
    return {
        {"software_ready", telemetryUnsigned(s.software_ready)},
        {"direct_ready", telemetryUnsigned(s.direct_ready)},
        {"transfer_ready", telemetryUnsigned(s.transfer_ready)},
        {"missing_frame", telemetryUnsigned(s.missing_frame)},
        {"invalid_format", telemetryUnsigned(s.invalid_format)},
        {"software_missing_planes", telemetryUnsigned(s.software_missing_planes)},
        {"direct_missing_planes", telemetryUnsigned(s.direct_missing_planes)},
        {"transfer_missing_planes", telemetryUnsigned(s.transfer_missing_planes)},
        {"transfer_allocation_failures", telemetryUnsigned(s.transfer_allocation_failures)},
        {"transfer_failures", telemetryUnsigned(s.transfer_failures)}
    };
}

inline QJsonObject telemetryJson(const FrameHandoffSnapshot &s)
{
    return {
        {"missing_decoder_callbacks", telemetryUnsigned(s.missing_decoder_callbacks)},
        {"empty_pulls", telemetryUnsigned(s.empty_pulls)},
        {"empty_pull_legacy_lost_frames", telemetryUnsigned(s.empty_pull_legacy_lost_frames)},
        {"empty_pull_negative_loss_reports", telemetryUnsigned(s.empty_pull_negative_loss_reports)},
        {"dispatch_attempts", telemetryUnsigned(s.dispatch_attempts)},
        {"dispatch_accepted", telemetryUnsigned(s.dispatch_accepted)},
        {"dispatch_rejected", telemetryUnsigned(s.dispatch_rejected)},
        {"present_calls", telemetryUnsigned(s.present_calls)},
        {"stale_frame_callbacks", telemetryUnsigned(s.stale_frame_callbacks)},
        {"stale_dispatch_frames", telemetryUnsigned(s.stale_dispatch_frames)},
        {"reveal_refused_frames", telemetryUnsigned(s.reveal_refused_frames)},
        {"dispatch_discarded_before_execution", telemetryUnsigned(s.dispatch_discarded_before_execution)}
    };
}

inline QJsonObject telemetryJson(const RenderOperationSnapshot &s)
{
    return {
        {"direct_pending_replaced", telemetryUnsigned(s.direct_pending_replaced)},
        {"pending_stale_dropped", telemetryUnsigned(s.pending_stale_dropped)},
        {"pending_stale_rejected", telemetryUnsigned(s.pending_stale_rejected)},
        {"pending_overflow_dropped", telemetryUnsigned(s.pending_overflow_dropped)},
        {"pending_overflow_replaced", telemetryUnsigned(s.pending_overflow_replaced)},
        {"pending_overflow_evicted", telemetryUnsigned(s.pending_overflow_evicted)},
        {"pending_rollback_pruned", telemetryUnsigned(s.pending_rollback_pruned)},
        {"stored_stale_dropped", telemetryUnsigned(s.stored_stale_dropped)},
        {"session_transition_rejected", telemetryUnsigned(s.session_transition_rejected)},
        {"queue_map_attempts", telemetryUnsigned(s.queue_map_attempts)},
        {"queue_map_successes", telemetryUnsigned(s.queue_map_successes)},
        {"queue_map_failures", telemetryUnsigned(s.queue_map_failures)},
        {"queue_map_no_planes", telemetryUnsigned(s.queue_map_no_planes)},
        {"queue_zero_copy_fallback_requests", telemetryUnsigned(s.queue_zero_copy_fallback_requests)},
        {"direct_map_attempts", telemetryUnsigned(s.direct_map_attempts)},
        {"direct_map_successes", telemetryUnsigned(s.direct_map_successes)},
        {"direct_map_failures", telemetryUnsigned(s.direct_map_failures)},
        {"direct_map_no_planes", telemetryUnsigned(s.direct_map_no_planes)},
        {"direct_zero_copy_fallback_requests", telemetryUnsigned(s.direct_zero_copy_fallback_requests)},
        {"queue_discard_update", telemetryUnsigned(s.queue_discard_update)},
        {"queue_discard_timeline_reset", telemetryUnsigned(s.queue_discard_timeline_reset)},
        {"queue_discard_requested_reset", telemetryUnsigned(s.queue_discard_requested_reset)},
        {"queue_discard_session_reset", telemetryUnsigned(s.queue_discard_session_reset)},
        {"queue_discard_destroy", telemetryUnsigned(s.queue_discard_destroy)},
        {"queue_discard_unclassified", telemetryUnsigned(s.queue_discard_unclassified)}
    };
}

inline QJsonObject telemetryJson(const GameHubVideoReconstructionStats &s)
{
    return {
        {"complete_without_fec", telemetryUnsigned(s.complete_without_fec)},
        {"fec_recovered", telemetryUnsigned(s.fec_recovered)},
        {"fec_failed", telemetryUnsigned(s.fec_failed)},
        {"flush_failed", telemetryUnsigned(s.flush_failed)}
    };
}

inline QJsonObject telemetryJson(const GameHubVideoReferenceStats &s)
{
    return {
        {"reference_replaced", telemetryUnsigned(s.reference_replaced)},
        {"reference_rejected", telemetryUnsigned(s.reference_rejected)}
    };
}

inline QJsonObject telemetryJson(const GameHubVideoIdrStats &s)
{
    return {
        {"idr_wait_entries", telemetryUnsigned(s.idr_wait_entries)},
        {"idr_wait_exits", telemetryUnsigned(s.idr_wait_exits)},
        {"idr_wait_frames_skipped", telemetryUnsigned(s.idr_wait_frames_skipped)},
        {"idr_initial_requests", telemetryUnsigned(s.idr_initial_requests)},
        {"idr_retry_requests", telemetryUnsigned(s.idr_retry_requests)},
        {"idr_request_failures", telemetryUnsigned(s.idr_request_failures)}
    };
}

inline QJsonObject telemetryJson(const GameHubPacketTelemetry &s)
{
    return {
        {"generation_received_total", telemetryUnsigned(s.generation_received_total)},
        {"generation_lost_total", telemetryUnsigned(s.generation_lost_total)},
        {"sequence_received_total", telemetryUnsigned(s.sequence_received_total)},
        {"completed_windows", telemetryUnsigned(s.completed_windows)},
        {"legacy_window_received", telemetryUnsigned(s.legacy_window_received)},
        {"legacy_window_lost", telemetryUnsigned(s.legacy_window_lost)}
    };
}

inline QJsonObject telemetryJson(const GameHubFfmpegDecoderStats &s)
{
    return {
        {"buffer_frames_dropped", telemetryUnsigned(s.buffer_frames_dropped)},
        {"latest_frame_dropped", telemetryUnsigned(s.latest_frame_dropped)},
        {"upstream_reported_lost_frames", telemetryUnsigned(s.upstream_reported_lost_frames)},
        {"upstream_negative_loss_reports", telemetryUnsigned(s.upstream_negative_loss_reports)},
        {"send_errors", telemetryUnsigned(s.send_errors)},
        {"receive_errors", telemetryUnsigned(s.receive_errors)},
        {"send_eof", telemetryUnsigned(s.send_eof)},
        {"receive_eof", telemetryUnsigned(s.receive_eof)},
        {"packet_allocation_failures", telemetryUnsigned(s.packet_allocation_failures)},
        {"frame_allocation_failures", telemetryUnsigned(s.frame_allocation_failures)},
        {"buffer_drain_eagain", telemetryUnsigned(s.buffer_drain_eagain)}
    };
}

inline QJsonObject telemetryJson(const RenderSnapshot &s)
{
    auto out = telemetryJson(static_cast<const RenderOperationSnapshot &>(s));
    out.insert("tag_attached", telemetryUnsigned(s.tag_attached));
    out.insert("tag_occupied", telemetryUnsigned(s.tag_occupied));
    out.insert("tag_unavailable", telemetryUnsigned(s.tag_unavailable));
    out.insert("tag_missing_frame", telemetryUnsigned(s.tag_missing_frame));
    out.insert("derived_tag_failures", telemetryUnsigned(s.derived_tag_failures));
    out.insert("replay", telemetryJson(s.replay));
    out.insert("reset_seed", telemetryJson(s.reset_seed));
    return out;
}
inline QJsonObject telemetryJson(const WorkerTelemetrySnapshot &s)
{
    return {{"captured_us", telemetrySigned(s.captured_us)},
            {"preparation", telemetryJson(s.preparation)},
            {"delivery", s.delivery ? QJsonValue(telemetryJson(*s.delivery)) : telemetryNull()},
            {"pts", s.pts ? QJsonValue(telemetryJson(*s.pts)) : telemetryNull()}};
}
inline QJsonObject telemetryJson(const PipelineTelemetrySnapshot &s)
{
    return {{"worker", s.worker ? QJsonValue(telemetryJson(*s.worker)) : telemetryNull()},
            {"handoff", telemetryJson(s.handoff)}, {"render", telemetryJson(s.render)}};
}
inline QJsonObject telemetryJson(const GameHubVideoReceiverSnapshot &s)
{
    return {{"legacy_frames_lost", s.legacy_frames_lost},
            {"sequence_missing_total", telemetryUnsigned(s.sequence_missing_total)},
            {"reconstruction", telemetryJson(s.reconstruction)},
            {"reference", telemetryJson(s.reference)},
            {"idr", telemetryJson(s.idr)}, {"waiting_for_idr", s.waiting_for_idr}};
}
inline QJsonObject telemetryJson(const GameHubStreamTelemetry &s)
{
    const bool bitrate_valid = s.bitrate_available && std::isfinite(s.measured_bitrate_mbps)
        && s.measured_bitrate_mbps >= 0;
    return {{"receiver_epoch", telemetryUnsigned(s.receiver_epoch)},
            {"video", s.video_available ? QJsonValue(telemetryJson(s.video)) : telemetryNull()},
            {"video_final", s.video_available ? QJsonValue(s.video_final) : telemetryNull()},
            {"packets", s.packets_available ? QJsonValue(telemetryJson(s.packets)) : telemetryNull()},
            {"measured_bitrate_mbps", bitrate_valid ? QJsonValue(s.measured_bitrate_mbps) : telemetryNull()}};
}
inline QJsonValue presentationTimingJson(const PresentationTiming &t)
{
    if (!t.samples) return telemetryNull();
    return QJsonObject{{"samples", telemetryUnsigned(t.samples)},
        {"sum_us", telemetryUnsigned(t.sum_us)}, {"min_us", telemetryUnsigned(t.min_us)},
        {"max_us", telemetryUnsigned(t.max_us)}, {"last_us", telemetryUnsigned(t.last_us)},
        {"over_20ms", telemetryUnsigned(t.over_20ms)}, {"over_25ms", telemetryUnsigned(t.over_25ms)},
        {"over_33ms", telemetryUnsigned(t.over_33ms)}, {"over_50ms", telemetryUnsigned(t.over_50ms)},
        {"saturated", t.saturated}};
}
inline QJsonObject telemetryJson(const PresentationSnapshot &s)
{
    const auto t = [&s](PresentationMetric m) {
        return presentationTimingJson(s.timing[static_cast<std::size_t>(m)]);
    };
    const auto k = [&s](PresentationKind kind) {
        return telemetryUnsigned(s.kinds[static_cast<std::size_t>(kind)]);
    };
    const auto e = [&s](PresentationEvent event) {
        return telemetryUnsigned(s.errors[static_cast<std::size_t>(event)]);
    };
    return {{"immediate_completions", telemetryUnsigned(s.immediate)},
        {"deferred_completions", telemetryUnsigned(s.deferred)},
        {"no_video_mix", k(PresentationKind::NoVideoMix)},
        {"direct_new_mapping", k(PresentationKind::DirectNewMapping)},
        {"direct_retained_mapping", k(PresentationKind::DirectRetainedMapping)},
        {"queued_video_mix", k(PresentationKind::QueuedVideoMix)},
        {"acquire_failed", e(PresentationEvent::AcquireFailed)},
        {"render_failed", e(PresentationEvent::RenderFailed)},
        {"submit_failed", e(PresentationEvent::SubmitFailed)},
        {"missed_records", telemetryUnsigned(s.missed_records)},
        {"missed_completions", telemetryUnsigned(s.missed_completions)},
        {"clock_discontinuities", telemetryUnsigned(s.clock_discontinuities)},
        {"last_completion_us", s.last_completion_us > 0 ? telemetrySigned(s.last_completion_us) : telemetryNull()},
        {"target_interval_us", s.target_interval_us > 0 ? telemetrySigned(s.target_interval_us) : telemetryNull()},
        {"timing", QJsonObject{{"acquire", t(PresentationMetric::Acquire)},
            {"render_image", t(PresentationMetric::RenderImage)},
            {"acquire_to_submit_ready", t(PresentationMetric::AcquireToSubmitReady)},
            {"pacing_wait", t(PresentationMetric::PacingWait)},
            {"deferred_queue_wait", t(PresentationMetric::DeferredQueueWait)},
            {"submit", t(PresentationMetric::Submit)}, {"swap", t(PresentationMetric::Swap)},
            {"request_to_completion", t(PresentationMetric::RequestToCompletion)},
            {"completion_interval", t(PresentationMetric::CompletionInterval)},
            {"fresh_direct_interval", t(PresentationMetric::FreshDirectInterval)}}}};
}
inline QJsonObject telemetryEnvelope(const QJsonValue &sample = telemetryNull())
{
    return {{"schemaVersion", 1}, {"sample", sample}};
}
} // namespace GameHub
