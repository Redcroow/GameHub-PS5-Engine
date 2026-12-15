// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_VIDEO_LOSS_IMPL_H
#define GAMEHUB_VIDEO_LOSS_IMPL_H

#include <stdint.h>
#include <stdbool.h>
#include <chiaki/gamehub_video_loss.h>

// Count missing frame indices between two observed frames.
// Duplicate, older and ambiguous sequence numbers are ignored.
// The caller must establish the initial sequence baseline.
static inline uint32_t gamehub_video_missing_between(
    uint16_t previous,
    uint16_t current)
{
    const uint16_t distance =
        (uint16_t)(current - previous);

    if (distance == 0 || distance >= 32768u)
        return 0;

    return (uint32_t)distance - 1u;
}



static inline void gamehub_video_sequence_reset(
    GameHubVideoSequenceTracker *tracker)
{
    tracker->initialized = false;
    tracker->last_observed = 0;
    tracker->missing_total = 0;
}

// Observe a frame index and return the newly detected missing frames.
static inline uint32_t gamehub_video_sequence_observe(
    GameHubVideoSequenceTracker *tracker,
    uint16_t current)
{
    if (!tracker->initialized)
    {
        tracker->initialized = true;
        tracker->last_observed = current;
        return 0;
    }

    const uint16_t distance =
        (uint16_t)(current - tracker->last_observed);

    // Never move the baseline on duplicates, older or ambiguous indices.
    if (distance == 0 || distance >= 32768u)
        return 0;

    const uint32_t missing = gamehub_video_missing_between(
        tracker->last_observed, current);

    tracker->last_observed = current;

    // Saturate instead of overflowing the session counter.
    if (missing > UINT64_MAX - tracker->missing_total)
        tracker->missing_total = UINT64_MAX;
    else
        tracker->missing_total += missing;

    return missing;
}

#endif // GAMEHUB_VIDEO_LOSS_IMPL_H
