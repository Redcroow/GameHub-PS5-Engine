// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>

namespace GameHub {
// CPU monotonic wall-clock observations, not GPU timestamps or scanout feedback.
enum class PresentationMetric : std::size_t {
    Acquire, RenderImage, AcquireToSubmitReady, PacingWait, DeferredQueueWait,
    Submit, Swap, RequestToCompletion, CompletionInterval, FreshDirectInterval, Count
};
enum class PresentationKind : std::size_t { NoVideoMix, DirectNewMapping, DirectRetainedMapping, QueuedVideoMix, Count };
enum class PresentationEvent : std::size_t { AcquireFailed, RenderFailed, SubmitFailed, Count };
struct PresentationTiming {
    std::uint64_t samples = 0, sum_us = 0, min_us = 0, max_us = 0, last_us = 0;
    std::uint64_t over_20ms = 0, over_25ms = 0, over_33ms = 0, over_50ms = 0;
    bool saturated = false;
    void add(std::uint64_t us) noexcept {
        constexpr auto max = std::numeric_limits<std::uint64_t>::max();
        if (samples == max || us > max - sum_us) { saturated = true; return; }
        if (!samples || us < min_us) min_us = us;
        if (!samples || us > max_us) max_us = us;
        sum_us += us; ++samples; last_us = us;
        over_20ms += us > 20000; over_25ms += us > 25000;
        over_33ms += us > 33333; over_50ms += us > 50000;
    }
};
struct PresentationSnapshot {
    std::array<PresentationTiming, static_cast<std::size_t>(PresentationMetric::Count)> timing{};
    std::array<std::uint64_t, static_cast<std::size_t>(PresentationKind::Count)> kinds{};
    std::array<std::uint64_t, static_cast<std::size_t>(PresentationEvent::Count)> errors{};
    std::uint64_t immediate = 0, deferred = 0;
    std::uint64_t missed_records = 0, missed_completions = 0, clock_discontinuities = 0;
    std::int64_t last_completion_us = 0, target_interval_us = 0;
};
class PresentationTelemetry {
public:
    // Only the GUI owner may reset, after the session render barrier and
    // deferred swap worker are drained. No producer may overlap this call.
    void reset(bool enabled) {
        std::lock_guard<std::mutex> lock(mutex_);
        data_ = {}; last_fresh_us_ = 0; seen_missed_completions_ = 0;
        missed_.store(0, std::memory_order_relaxed);
        missed_completions_.store(0, std::memory_order_relaxed);
        active_.store(enabled, std::memory_order_release);
    }
    void duration(PresentationMetric metric, std::int64_t begin, std::int64_t end) {
        if (!active_.load(std::memory_order_acquire) || begin <= 0 || end < begin) return;
        const auto i = static_cast<std::size_t>(metric);
        if (i >= static_cast<std::size_t>(PresentationMetric::Count)) return;
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { missed_.fetch_add(1, std::memory_order_relaxed); return; }
        data_.timing[i].add(static_cast<std::uint64_t>(end - begin));
    }
    void event(PresentationEvent event) {
        if (!active_.load(std::memory_order_acquire)) return;
        const auto i = static_cast<std::size_t>(event);
        if (i >= static_cast<std::size_t>(PresentationEvent::Count)) return;
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { missed_.fetch_add(1, std::memory_order_relaxed); return; }
        ++data_.errors[i];
    }
    // A successful submission followed by return from swap_buffers. The two
    // production paths serialize their successful swaps. No display feedback.
    void completion(PresentationKind kind, bool deferred, std::int64_t request,
                    std::int64_t swap_begin, std::int64_t complete, std::int64_t target) {
        if (!active_.load(std::memory_order_acquire)) return;
        const auto i = static_cast<std::size_t>(kind);
        if (i >= static_cast<std::size_t>(PresentationKind::Count)) return;
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            missed_completions_.fetch_add(1, std::memory_order_release);
            return;
        }
        ++data_.kinds[i];
        if (deferred) ++data_.deferred; else ++data_.immediate;
        const auto missed = missed_completions_.load(std::memory_order_acquire);
        if (missed != seen_missed_completions_) {
            data_.last_completion_us = 0; last_fresh_us_ = 0;
            seen_missed_completions_ = missed;
        }
        if (complete <= 0 || (data_.last_completion_us && complete < data_.last_completion_us)) {
            ++data_.clock_discontinuities;
            data_.last_completion_us = 0; last_fresh_us_ = 0;
            if (complete <= 0) return;
        }
        if (request > 0 && complete >= request)
            timing(PresentationMetric::RequestToCompletion).add(complete - request);
        if (swap_begin > 0 && complete >= swap_begin)
            timing(PresentationMetric::Swap).add(complete - swap_begin);
        if (data_.last_completion_us > 0)
            timing(PresentationMetric::CompletionInterval).add(complete - data_.last_completion_us);
        data_.last_completion_us = complete;
        data_.target_interval_us = target > 0 ? target : 0;
        if (kind == PresentationKind::DirectNewMapping) {
            if (last_fresh_us_ > 0 && complete >= last_fresh_us_)
                timing(PresentationMetric::FreshDirectInterval).add(complete - last_fresh_us_);
            last_fresh_us_ = complete;
        } else if (kind != PresentationKind::DirectRetainedMapping) {
            last_fresh_us_ = 0;
        }
    }
    std::optional<PresentationSnapshot> snapshot() const {
        if (!active_.load(std::memory_order_acquire)) return {};
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) return {};
        auto out = data_;
        out.missed_records = missed_.load(std::memory_order_relaxed);
        out.missed_completions = missed_completions_.load(std::memory_order_acquire);
        return out;
    }
private:
    PresentationTiming &timing(PresentationMetric metric) noexcept {
        return data_.timing[static_cast<std::size_t>(metric)];
    }
    mutable std::mutex mutex_;
    std::atomic<bool> active_{false};
    std::atomic<std::uint64_t> missed_{0}, missed_completions_{0};
    PresentationSnapshot data_{};
    std::int64_t last_fresh_us_ = 0;
    std::uint64_t seen_missed_completions_ = 0;
};
} // namespace GameHub
