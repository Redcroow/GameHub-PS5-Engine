// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_DECODER_TELEMETRY_H
#define GAMEHUB_DECODER_TELEMETRY_H

#include <cstdint>
#include <atomic>
#include <memory>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>

namespace GameHub
{

// Normalize the native clock value for signed telemetry.
inline std::int64_t normalizeTelemetryClockUs(
    std::uint64_t now_us)
{
    const auto limit = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max());

    if (now_us > limit)
        return 0;

    return static_cast<std::int64_t>(now_us);
}

struct DeliveryWindowSnapshot
{
    std::int64_t start_us = 0;
    std::int64_t end_us = 0;
    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;
    int samples = 0;
    std::int64_t lost_samples = 0;
    std::int64_t recovered_samples = 0;
};

struct DecoderDeliveryStats
{
    std::int64_t last_sample_us = 0;
    std::int64_t last_log_us = 0;
    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;

    int samples = 0;
    std::int64_t lost_samples = 0;
    std::int64_t recovered_samples = 0;

    std::optional<DeliveryWindowSnapshot> completed;

    bool record(
        std::int64_t now_us,
        std::int32_t frames_lost,
        bool recovered)
    {
        // Discard the incomplete window after a clock discontinuity.
        if (now_us <= 0 ||
            (last_sample_us != 0 && now_us < last_sample_us))
        {
            resetWindow(0);
            last_sample_us = 0;

            if (now_us <= 0)
                return false;
        }

        const auto counter_max =
            std::numeric_limits<std::int64_t>::max();

        if (frames_lost > 0)
        {
            if (frames_lost > counter_max - lost_samples)
                lost_samples = counter_max;
            else
                lost_samples += frames_lost;
        }

        if (recovered && recovered_samples < counter_max)
            recovered_samples++;

        if (last_sample_us != 0)
        {
            const std::int64_t interval_us =
                now_us - last_sample_us;

            if (samples < std::numeric_limits<int>::max() &&
                interval_us <= counter_max - sum_interval_us)
            {
                if (samples == 0 ||
                    interval_us < min_interval_us)
                    min_interval_us = interval_us;

                if (samples == 0 ||
                    interval_us > max_interval_us)
                    max_interval_us = interval_us;

                sum_interval_us += interval_us;
                samples++;
            }
        }

        last_sample_us = now_us;

        if (last_log_us == 0)
            last_log_us = now_us;
        else if (now_us - last_log_us >= 1000000 &&
                 samples > 0)
            return true;

        return false;
    }

    void resetWindow(std::int64_t now_us)
    {
        // Preserve the completed window before resetting the worker-owned counters.
        if (now_us > 0 && last_log_us > 0 && now_us >= last_log_us && samples > 0)
            completed = DeliveryWindowSnapshot{
                last_log_us, now_us,
                min_interval_us, max_interval_us, sum_interval_us, samples, lost_samples, recovered_samples};
        else
            completed.reset();

        last_log_us = now_us;
        min_interval_us = 0;
        max_interval_us = 0;
        sum_interval_us = 0;
        samples = 0;
        lost_samples = 0;
        recovered_samples = 0;
    }
};

// Convert non-negative seconds to rounded microseconds safely.
inline bool trySecondsToMicroseconds(
    double seconds,
    std::int64_t &result)
{
    if (!std::isfinite(seconds) || seconds < 0.0)
        return false;

    const double rounded_us = seconds * 1000000.0 + 0.5;

    // 2^63 is the exclusive upper bound for int64_t.
    if (!std::isfinite(rounded_us) ||
        rounded_us >= 0x1p63)
        return false;

    result = static_cast<std::int64_t>(rounded_us);

    return true;
}

struct PtsWindowSnapshot
{
    std::int64_t start_us = 0;
    std::int64_t end_us = 0;
    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;
    std::int64_t min_duration_us = 0;
    std::int64_t max_duration_us = 0;
    std::int64_t sum_duration_us = 0;
    int samples = 0;
    int duration_samples = 0;
};

struct DecoderFramePtsStats
{
    std::int64_t last_log_us = 0;
    std::int64_t last_sample_us = 0;
    double last_pts = -1.0;

    std::int64_t min_interval_us = 0;
    std::int64_t max_interval_us = 0;
    std::int64_t sum_interval_us = 0;

    std::int64_t min_duration_us = 0;
    std::int64_t max_duration_us = 0;
    std::int64_t sum_duration_us = 0;

    int samples = 0;
    int duration_samples = 0;

    std::optional<PtsWindowSnapshot> completed;

    std::int64_t averageIntervalUs() const
    {
        return samples > 0
            ? sum_interval_us / samples
            : 0;
    }

    std::int64_t averageDurationUs() const
    {
        return duration_samples > 0
            ? sum_duration_us / duration_samples
            : 0;
    }

    bool record(
        std::int64_t now_us,
        double pts,
        float duration)
    {
        // Restart the measurement window after a clock discontinuity.
        if (now_us <= 0 ||
            (last_sample_us != 0 && now_us < last_sample_us))
        {
            resetWindow(0);
            last_sample_us = 0;
            last_pts = -1.0;

            if (now_us <= 0)
                return false;
        }

        last_sample_us = now_us;

        // Invalid PTS values must not bridge two valid intervals.
        std::int64_t validated_pts_us = 0;

        if (trySecondsToMicroseconds(pts, validated_pts_us))
        {
            if (last_pts >= 0.0 && pts >= last_pts)
            {
                std::int64_t interval_us = 0;

                if (trySecondsToMicroseconds(
                        pts - last_pts, interval_us) &&
                    samples < std::numeric_limits<int>::max() &&
                    interval_us <=
                        std::numeric_limits<std::int64_t>::max() -
                        sum_interval_us)
                {
                    if (samples == 0 ||
                        interval_us < min_interval_us)
                        min_interval_us = interval_us;

                    if (samples == 0 || interval_us > max_interval_us)
                        max_interval_us = interval_us;

                    sum_interval_us += interval_us;
                    samples++;
                }
            }

            // A backwards PTS becomes the new baseline.
            last_pts = pts;
        }
        else
        {
            last_pts = -1.0;
        }

        // Duration validity is independent of PTS validity.
        std::int64_t duration_us = 0;

        if (trySecondsToMicroseconds(duration, duration_us) &&
            duration_us > 0 &&
            duration_samples < std::numeric_limits<int>::max() &&
            duration_us <=
                std::numeric_limits<std::int64_t>::max() -
                sum_duration_us)
        {
            if (duration_samples == 0 ||
                duration_us < min_duration_us)
                min_duration_us = duration_us;

            if (duration_samples == 0 || duration_us > max_duration_us)
                max_duration_us = duration_us;

            sum_duration_us += duration_us;
            duration_samples++;
        }

        if (last_log_us == 0)
            last_log_us = now_us;
        else if (now_us - last_log_us >= 1000000 &&
                 (samples > 0 || duration_samples > 0))
            return true;

        return false;
    }

    void resetWindow(std::int64_t now_us)
    {
        // Preserve the completed window before resetting the worker-owned counters.
        if (now_us > 0 && last_log_us > 0 && now_us >= last_log_us && (samples > 0 || duration_samples > 0))
            completed = PtsWindowSnapshot{
                last_log_us, now_us,
                min_interval_us, max_interval_us, sum_interval_us, min_duration_us, max_duration_us, sum_duration_us, samples, duration_samples};
        else
            completed.reset();

        last_log_us = now_us;

        min_interval_us = 0;
        max_interval_us = 0;
        sum_interval_us = 0;

        min_duration_us = 0;
        max_duration_us = 0;
        sum_duration_us = 0;

        samples = 0;
        duration_samples = 0;
    }
};

enum class FramePreparationOutcome
{
    SoftwareReady,
    DirectReady,
    TransferReady,
    MissingFrame,
    InvalidFormat,
    SoftwareMissingPlanes,
    DirectMissingPlanes,
    TransferMissingPlanes,
    TransferAllocationFailure,
    TransferFailure
};

// Cumulative per-session statistics.
// Accessed by the frame worker thread only.
struct FramePreparationStats
{
    std::uint64_t software_ready = 0;
    std::uint64_t direct_ready = 0;
    std::uint64_t transfer_ready = 0;
    std::uint64_t missing_frame = 0;
    std::uint64_t invalid_format = 0;
    std::uint64_t software_missing_planes = 0;
    std::uint64_t direct_missing_planes = 0;
    std::uint64_t transfer_missing_planes = 0;
    std::uint64_t transfer_allocation_failures = 0;
    std::uint64_t transfer_failures = 0;

    bool record(FramePreparationOutcome outcome)
    {
        switch (outcome)
        {
            case FramePreparationOutcome::SoftwareReady:
                return incrementAndReturn(software_ready, true);
            case FramePreparationOutcome::DirectReady:
                return incrementAndReturn(direct_ready, true);
            case FramePreparationOutcome::TransferReady:
                return incrementAndReturn(transfer_ready, true);
            case FramePreparationOutcome::MissingFrame:
                return incrementAndReturn(missing_frame, false);
            case FramePreparationOutcome::InvalidFormat:
                return incrementAndReturn(invalid_format, false);
            case FramePreparationOutcome::SoftwareMissingPlanes:
                return incrementAndReturn(software_missing_planes, false);
            case FramePreparationOutcome::DirectMissingPlanes:
                return incrementAndReturn(direct_missing_planes, false);
            case FramePreparationOutcome::TransferMissingPlanes:
                return incrementAndReturn(transfer_missing_planes, false);
            case FramePreparationOutcome::TransferAllocationFailure:
                return incrementAndReturn(transfer_allocation_failures, false);
            case FramePreparationOutcome::TransferFailure:
                return incrementAndReturn(transfer_failures, false);
        }

        return false;
    }

private:
    static bool incrementAndReturn(
        std::uint64_t &counter, bool ready)
    {
        if (counter < std::numeric_limits<std::uint64_t>::max())
            counter++;

        return ready;
    }
};

// Thread-safe cumulative counter.
// Relaxed ordering is sufficient for independent telemetry.
class SaturatingTelemetryCounter
{
public:
    void add(std::uint64_t amount = 1) noexcept
    {
        if (amount == 0)
            return;

        constexpr auto limit =
            std::numeric_limits<std::uint64_t>::max();

        auto current = value_.load(std::memory_order_relaxed);

        while (current < limit)
        {
            const auto next =
                amount > limit - current
                    ? limit
                    : current + amount;

            if (value_.compare_exchange_weak(
                    current,
                    next,
                    std::memory_order_relaxed,
                    std::memory_order_relaxed))
                return;
        }
    }

    std::uint64_t load() const noexcept
    {
        return value_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<std::uint64_t> value_{0};
};

// Shared by the frame worker and GUI threads.
// Counters describe events, not necessarily unique lost frames.
struct FrameHandoffStats
{
    SaturatingTelemetryCounter missing_decoder_callbacks;
    SaturatingTelemetryCounter empty_pulls;
    SaturatingTelemetryCounter empty_pull_legacy_lost_frames;
    SaturatingTelemetryCounter empty_pull_negative_loss_reports;

    SaturatingTelemetryCounter dispatch_attempts;
    SaturatingTelemetryCounter dispatch_accepted;
    SaturatingTelemetryCounter dispatch_rejected;
    SaturatingTelemetryCounter present_calls;

    // Lifecycle events, separate from technical frame losses.
    SaturatingTelemetryCounter stale_frame_callbacks;
    SaturatingTelemetryCounter stale_dispatch_frames;
    SaturatingTelemetryCounter reveal_refused_frames;
    SaturatingTelemetryCounter dispatch_discarded_before_execution;

    void recordEmptyPull(std::int32_t legacy_lost) noexcept
    {
        empty_pulls.add();

        if (legacy_lost > 0)
            empty_pull_legacy_lost_frames.add(
                static_cast<std::uint64_t>(legacy_lost));
        else if (legacy_lost < 0)
            empty_pull_negative_loss_reports.add();
    }

    void recordDispatchResult(bool accepted) noexcept
    {
        if (accepted)
            dispatch_accepted.add();
        else
            dispatch_rejected.add();
    }
};

// Cumulative rendering telemetry for one streaming session.
// Counters can be updated by the GUI and rendering threads.
// Frame events are attributed to their original session.
struct RenderOperationStats
{
    // Direct rendering path.
    SaturatingTelemetryCounter direct_pending_replaced;

    // Buffered rendering path.
    SaturatingTelemetryCounter pending_stale_dropped;
    SaturatingTelemetryCounter pending_stale_rejected;
    SaturatingTelemetryCounter pending_overflow_dropped;
    SaturatingTelemetryCounter pending_overflow_replaced;
    SaturatingTelemetryCounter pending_overflow_evicted;
    SaturatingTelemetryCounter pending_rollback_pruned;
    SaturatingTelemetryCounter stored_stale_dropped;

    // Frames rejected during a session transition.
    SaturatingTelemetryCounter session_transition_rejected;

    // Queued libplacebo mapping operations.
    SaturatingTelemetryCounter queue_map_attempts;
    SaturatingTelemetryCounter queue_map_successes;
    SaturatingTelemetryCounter queue_map_failures;
    SaturatingTelemetryCounter queue_map_no_planes;
    SaturatingTelemetryCounter queue_zero_copy_fallback_requests;

    // Direct rendering mapping operations.
    SaturatingTelemetryCounter direct_map_attempts;
    SaturatingTelemetryCounter direct_map_successes;
    SaturatingTelemetryCounter direct_map_failures;
    SaturatingTelemetryCounter direct_map_no_planes;
    SaturatingTelemetryCounter direct_zero_copy_fallback_requests;

    // Discard callbacks classified by their execution context.
    SaturatingTelemetryCounter queue_discard_update;
    SaturatingTelemetryCounter queue_discard_timeline_reset;
    SaturatingTelemetryCounter queue_discard_requested_reset;
    SaturatingTelemetryCounter queue_discard_session_reset;
    SaturatingTelemetryCounter queue_discard_destroy;
    SaturatingTelemetryCounter queue_discard_unclassified;
};

struct RenderStats : RenderOperationStats
{
    // Metadata attachment outcomes.
    SaturatingTelemetryCounter tag_attached;
    SaturatingTelemetryCounter tag_occupied;
    SaturatingTelemetryCounter tag_unavailable;
    SaturatingTelemetryCounter tag_missing_frame;

    // Derived frame metadata failures.
    SaturatingTelemetryCounter derived_tag_failures;

    // Separate operation counters for derived frames.
    RenderOperationStats replay;
    RenderOperationStats reset_seed;
};

enum class RenderMappingPath
{
    Queued,
    Direct
};

inline void recordRenderMappingAttempt(
    RenderOperationStats &stats,
    RenderMappingPath path) noexcept
{
    if (path == RenderMappingPath::Direct)
        stats.direct_map_attempts.add();
    else
        stats.queue_map_attempts.add();
}

inline void recordRenderMappingOutcome(
    RenderOperationStats &stats,
    RenderMappingPath path,
    bool mapped,
    int planes) noexcept
{
    if (path == RenderMappingPath::Direct)
    {
        if (!mapped)
            stats.direct_map_failures.add();
        else if (planes <= 0)
            stats.direct_map_no_planes.add();
        else
            stats.direct_map_successes.add();
    }
    else
    {
        if (!mapped)
            stats.queue_map_failures.add();
        else if (planes <= 0)
            stats.queue_map_no_planes.add();
        else
            stats.queue_map_successes.add();
    }
}

inline void recordRenderMappingFallback(
    RenderOperationStats &stats,
    RenderMappingPath path) noexcept
{
    if (path == RenderMappingPath::Direct)
        stats.direct_zero_copy_fallback_requests.add();
    else
        stats.queue_zero_copy_fallback_requests.add();
}

// Values copied by the frame worker; never read its mutable measurements
// directly from another thread. Missing or contended samples stay unavailable.
struct WorkerTelemetrySnapshot
{
    std::int64_t captured_us = 0;
    FramePreparationStats preparation;
    std::optional<DeliveryWindowSnapshot> delivery;
    std::optional<PtsWindowSnapshot> pts;
};

struct FrameHandoffSnapshot
{
    std::uint64_t missing_decoder_callbacks = 0;
    std::uint64_t empty_pulls = 0;
    std::uint64_t empty_pull_legacy_lost_frames = 0;
    std::uint64_t empty_pull_negative_loss_reports = 0;
    std::uint64_t dispatch_attempts = 0;
    std::uint64_t dispatch_accepted = 0;
    std::uint64_t dispatch_rejected = 0;
    std::uint64_t present_calls = 0;
    std::uint64_t stale_frame_callbacks = 0;
    std::uint64_t stale_dispatch_frames = 0;
    std::uint64_t reveal_refused_frames = 0;
    std::uint64_t dispatch_discarded_before_execution = 0;
};

inline FrameHandoffSnapshot snapshotFrameHandoffStats(const FrameHandoffStats &source) noexcept
{
    FrameHandoffSnapshot out;
    out.missing_decoder_callbacks = source.missing_decoder_callbacks.load();
    out.empty_pulls = source.empty_pulls.load();
    out.empty_pull_legacy_lost_frames = source.empty_pull_legacy_lost_frames.load();
    out.empty_pull_negative_loss_reports = source.empty_pull_negative_loss_reports.load();
    out.dispatch_attempts = source.dispatch_attempts.load();
    out.dispatch_accepted = source.dispatch_accepted.load();
    out.dispatch_rejected = source.dispatch_rejected.load();
    out.present_calls = source.present_calls.load();
    out.stale_frame_callbacks = source.stale_frame_callbacks.load();
    out.stale_dispatch_frames = source.stale_dispatch_frames.load();
    out.reveal_refused_frames = source.reveal_refused_frames.load();
    out.dispatch_discarded_before_execution = source.dispatch_discarded_before_execution.load();
    return out;
}

struct RenderOperationSnapshot
{
    std::uint64_t direct_pending_replaced = 0;
    std::uint64_t pending_stale_dropped = 0;
    std::uint64_t pending_stale_rejected = 0;
    std::uint64_t pending_overflow_dropped = 0;
    std::uint64_t pending_overflow_replaced = 0;
    std::uint64_t pending_overflow_evicted = 0;
    std::uint64_t pending_rollback_pruned = 0;
    std::uint64_t stored_stale_dropped = 0;
    std::uint64_t session_transition_rejected = 0;
    std::uint64_t queue_map_attempts = 0;
    std::uint64_t queue_map_successes = 0;
    std::uint64_t queue_map_failures = 0;
    std::uint64_t queue_map_no_planes = 0;
    std::uint64_t queue_zero_copy_fallback_requests = 0;
    std::uint64_t direct_map_attempts = 0;
    std::uint64_t direct_map_successes = 0;
    std::uint64_t direct_map_failures = 0;
    std::uint64_t direct_map_no_planes = 0;
    std::uint64_t direct_zero_copy_fallback_requests = 0;
    std::uint64_t queue_discard_update = 0;
    std::uint64_t queue_discard_timeline_reset = 0;
    std::uint64_t queue_discard_requested_reset = 0;
    std::uint64_t queue_discard_session_reset = 0;
    std::uint64_t queue_discard_destroy = 0;
    std::uint64_t queue_discard_unclassified = 0;
};

inline RenderOperationSnapshot snapshotRenderOperationStats(const RenderOperationStats &source) noexcept
{
    RenderOperationSnapshot out;
    out.direct_pending_replaced = source.direct_pending_replaced.load();
    out.pending_stale_dropped = source.pending_stale_dropped.load();
    out.pending_stale_rejected = source.pending_stale_rejected.load();
    out.pending_overflow_dropped = source.pending_overflow_dropped.load();
    out.pending_overflow_replaced = source.pending_overflow_replaced.load();
    out.pending_overflow_evicted = source.pending_overflow_evicted.load();
    out.pending_rollback_pruned = source.pending_rollback_pruned.load();
    out.stored_stale_dropped = source.stored_stale_dropped.load();
    out.session_transition_rejected = source.session_transition_rejected.load();
    out.queue_map_attempts = source.queue_map_attempts.load();
    out.queue_map_successes = source.queue_map_successes.load();
    out.queue_map_failures = source.queue_map_failures.load();
    out.queue_map_no_planes = source.queue_map_no_planes.load();
    out.queue_zero_copy_fallback_requests = source.queue_zero_copy_fallback_requests.load();
    out.direct_map_attempts = source.direct_map_attempts.load();
    out.direct_map_successes = source.direct_map_successes.load();
    out.direct_map_failures = source.direct_map_failures.load();
    out.direct_map_no_planes = source.direct_map_no_planes.load();
    out.direct_zero_copy_fallback_requests = source.direct_zero_copy_fallback_requests.load();
    out.queue_discard_update = source.queue_discard_update.load();
    out.queue_discard_timeline_reset = source.queue_discard_timeline_reset.load();
    out.queue_discard_requested_reset = source.queue_discard_requested_reset.load();
    out.queue_discard_session_reset = source.queue_discard_session_reset.load();
    out.queue_discard_destroy = source.queue_discard_destroy.load();
    out.queue_discard_unclassified = source.queue_discard_unclassified.load();
    return out;
}

struct RenderSnapshot
    : RenderOperationSnapshot
{
    std::uint64_t tag_attached = 0;
    std::uint64_t tag_occupied = 0;
    std::uint64_t tag_unavailable = 0;
    std::uint64_t tag_missing_frame = 0;
    std::uint64_t derived_tag_failures = 0;
    RenderOperationSnapshot replay;
    RenderOperationSnapshot reset_seed;
};

inline RenderSnapshot snapshotRenderStats(const RenderStats &source) noexcept
{
    RenderSnapshot out;
    static_cast<RenderOperationSnapshot &>(out) = snapshotRenderOperationStats(source);
    out.tag_attached = source.tag_attached.load();
    out.tag_occupied = source.tag_occupied.load();
    out.tag_unavailable = source.tag_unavailable.load();
    out.tag_missing_frame = source.tag_missing_frame.load();
    out.derived_tag_failures = source.derived_tag_failures.load();
    out.replay = snapshotRenderOperationStats(source.replay);
    out.reset_seed = snapshotRenderOperationStats(source.reset_seed);
    return out;
}

// Each group is a best-effort observation, not an atomic pipeline transaction.
struct PipelineTelemetrySnapshot
{
    std::optional<WorkerTelemetrySnapshot> worker;
    FrameHandoffSnapshot handoff;
    RenderSnapshot render;
};

struct DecoderTelemetry
{
    DecoderDeliveryStats delivery;
    DecoderFramePtsStats pts;
    FramePreparationStats preparation;
    FrameHandoffStats handoff;
    RenderStats render;

    // Called only by the frame worker after recording preparation. No waiting
    // for a consumer, no per-frame allocation, at most one copy per second
    // in the normal monotonic-clock case.
    void publishWorkerSnapshot(std::int64_t now_us)
    {
        if (now_us > 0 && last_worker_publication_us_ > 0 &&
            now_us >= last_worker_publication_us_ &&
            now_us - last_worker_publication_us_ < 1000000)
            return;

        std::unique_lock<std::mutex> lock(worker_mutex_, std::try_to_lock);
        if (!lock.owns_lock())
            return;

        if (now_us <= 0)
        {
            worker_snapshot_.reset();
            last_worker_publication_us_ = 0;
            return;
        }
        worker_snapshot_ = WorkerTelemetrySnapshot{
            now_us, preparation, delivery.completed, pts.completed};
        last_worker_publication_us_ = now_us;
    }

    // Safe for a consumer holding a shared owner of this session's telemetry.
    // Missing worker samples are not converted into zero-valued measurements.
    PipelineTelemetrySnapshot snapshot() const
    {
        PipelineTelemetrySnapshot out;
        {
            std::unique_lock<std::mutex> lock(worker_mutex_, std::try_to_lock);
            if (lock.owns_lock())
                out.worker = worker_snapshot_;
        }
        out.handoff = snapshotFrameHandoffStats(handoff);
        out.render = snapshotRenderStats(render);
        return out;
    }

private:
    // Only the frame worker accesses the publication timestamp.
    std::int64_t last_worker_publication_us_ = 0;
    mutable std::mutex worker_mutex_;
    std::optional<WorkerTelemetrySnapshot> worker_snapshot_;
};

// One lifecycle per dispatched frame.
// The producer retains ownership until the invocation result is recorded.
class FrameDispatchLifecycle
{
public:
    explicit FrameDispatchLifecycle(
        const std::shared_ptr<DecoderTelemetry> &telemetry)
        : telemetry_(telemetry)
    {
    }

    ~FrameDispatchLifecycle()
    {
        if (accepted_.load(std::memory_order_relaxed) &&
            !started_.load(std::memory_order_relaxed))
        {
            telemetry_->handoff
                .dispatch_discarded_before_execution.add();
        }
    }

    void recordDispatchResult(bool accepted) noexcept
    {
        accepted_.store(
            accepted, std::memory_order_relaxed);

        telemetry_->handoff.recordDispatchResult(accepted);
    }

    void beginCallback() noexcept
    {
        started_.store(
            true, std::memory_order_relaxed);
    }

private:
    std::shared_ptr<DecoderTelemetry> telemetry_;
    std::atomic<bool> accepted_{false};
    std::atomic<bool> started_{false};
};

}

#endif
