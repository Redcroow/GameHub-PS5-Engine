// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_VIDEO_LOSS_H
#define GAMEHUB_VIDEO_LOSS_H

#include <stdint.h>
#include <stdbool.h>

// Independent sequence tracking state for each video receiver.
typedef struct gamehub_video_sequence_tracker_t
{
    bool initialized;
    uint16_t last_observed;
    uint64_t missing_total;
} GameHubVideoSequenceTracker;


// Cumulative reconstruction outcomes for one video receiver.
// These counters describe flush results, not displayed frames.
typedef struct gamehub_video_reconstruction_stats_t
{
    uint64_t complete_without_fec;
    uint64_t fec_recovered;
    uint64_t fec_failed;
    uint64_t flush_failed;
} GameHubVideoReconstructionStats;

// Reference handling outcomes for one video receiver.
// A replaced reference does not guarantee successful decoding.
typedef struct gamehub_video_reference_stats_t
{
    uint64_t reference_replaced;
    uint64_t reference_rejected;
} GameHubVideoReferenceStats;

// IDR waiting-state telemetry for one video receiver.
// Transitions are counted only when the state changes.
typedef struct gamehub_video_idr_stats_t
{
    uint64_t idr_wait_entries;
    uint64_t idr_wait_exits;
    uint64_t idr_wait_frames_skipped;

    // Request attempts include successful and failed sends.
    uint64_t idr_initial_requests;
    uint64_t idr_retry_requests;
    uint64_t idr_request_failures;
} GameHubVideoIdrStats;

#endif // GAMEHUB_VIDEO_LOSS_H
